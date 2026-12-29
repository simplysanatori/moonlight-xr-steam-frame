// Moonlight XR Native: entry point and the launcher's network side. GPLv3.
//
//   moonlight-xr                                     the PC list, then the app list, in the headset
//   moonlight-xr --host NAME|ADDR [--app NAME|ID]    straight into that app (Desktop by default)
//                [--mode WxHxFPS] [--bitrate KBPS] [--h264|--hevc] [--wake] [--sw-decode] [--seconds N]
//   moonlight-xr --stream-test --host NAME|ADDR [--mode WxHxFPS] [--headset-rate HZ] [--network ...] [--sw-decode]
//                                                    finds good video settings, no headset session (stream_test_run.h)
//   moonlight-xr --file clip.mp4 [--seconds N] [--sw-decode]   local test video, no host
//
// Hand-off from the flat launcher (launcher/, a patched moonlight-qt) adds:
//   --exit-to-caller   the stream's end (the bar's exit, SteamVR quit) ends the host's
//                      session and then the process, instead of showing the VR app list.
//                      Exit code 0 is normal; otherwise the last stderr line starting
//                      "MLXR_ERROR: " is the message (codes below, EXIT_*). 11 = left with
//                      the disconnect chord (host session kept): not an error.
//   --packet-size N    video packet size (bytes, local network), 0/absent = 1392
//   --audio stereo|51|71   the audio channel layout to ask the host for
// Native (lane artemis-settings): the flat launcher's Artemis-style Settings page adds
//   --virtual-display  ask Apollo for a virtual display made for this client (virtualDisplay=1)
//   --scale-factor N   Apollo: the virtual display is N percent (20..200) of the stream's size
//   --refresh-rate R   Artemis's custom refresh rate (e.g. 59.94; capped at the display's rate)
//   --fps match        the flat page's "Match headset": the rate SteamVR reports for the display
//                      (72, 90, 120 or 144; 90 when unknown) instead of --mode's
//   --no-sops          no "Optimize game settings" (sops=0)
//   --local-audio      "Play audio on PC" too (localAudioPlayMode=1)
//   --pacing latency|balanced|smoothness   frame pacing (sets MLXR_VIDEO_PACING 0/2/1 unless set)
//   --video-priority off|nice|rt   receive/decode threads (sets MLXR_VIDEO_PRIORITY unless set)
//   --full-range       ask for full range video (hardware decoding only)
//   --no-rumble        drop the host's rumble (physical gamepads and the controllers)
//   --deadzone N       analog stick dead zone in percent, -20..20 (negative: compensation)
//   --no-mouse-nav-buttons   a physical mouse's back/forward buttons are not sent
//   --clipboard-sync   Artemis's Smart Clipboard Sync with Apollo: once the stream is up the text
//                      in <config dir>/clipboard-to-host.sealed (the launcher wrote it) goes to the PC;
//                      before the stream stops the PC's clipboard goes to clipboard-from-host.sealed.
//                      Both are encrypted (backend/clipseal.h) with the key from --clipboard-key-stdin;
//                      without a key the sync is off, and no clipboard text is ever written in the clear
//   --clipboard-key-stdin   the launcher writes this stream's clipboard key on stdin (one line)
//   --network auto|home|adapter|usb   which link reaches the PC (Wi-Fi, the Steam Frame Wireless
//                      Adapter or a USB cable); overrides config.ini's network_path, MLXR_NETWORK overrides both
//
// Hosts and the client identity live in ~/.config/moonlight-xr (pair with
// mlxr-cli, or import Moonlight Qt's pairing with backend/seed-from-moonlight-qt.sh);
// the settings in ~/.config/moonlight-xr/config.ini; the log in
// ~/Games/MoonlightXRNative/moonlight.log.
//
// One OpenXR session for the life of the app (xr_session.c). The frame loop
// presses the lists and the bar's exit; a worker thread here does what that
// asks of the network (serverinfo, applist, launch, quit) and starts and
// stops the stream. Leaving a stream ends the host's session (the owner's
// rule) and comes back to the app list; quitting the app does the same first.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE // sched_getaffinity, CPU_SET
#endif
#include <arpa/inet.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>

#include "../audio/opus_out.h"
#include "../backend/backend.h"
#include "../backend/backend_limelight.h"
#include "../backend/clipseal.h"
#include "../backend/netdiag.h"
#include "../backend/hotspot.h"
#include "../backend/netpath.h"
#include "../backend/opentrack.h"
#include "../stream/evdev_keyboard.h"
#include "../stream/failover.h"
#include "../stream/host_app.h"
#include "../input/evmouse.h"
#include "../input/gamepads.h"
#include "../stream/file_source.h"
#include "../stream/frame_slot.h"
#include "../stream/hw_video.h"
#include "../video/v4l2_decoder.h"
#include "../video/vk_import.h"
#include "../xr/xr_vk.h"
#include "../stream/reconnect.h"
#include "../stream/lower_rate.h"
#include "../stream/session.h"
#include "../stream/vr_keyboard.h"
#include "../xr/core/xr_presence.h"
#include "../xr/core/xr_rate.h"
#include "../xr/mlxr_log.h"
#include "../xr/xr_pad_bridge.h"
#include "../xr/xr_renderer.h"
#include "../xr/xr_native.h"
#include "../xr/xr_session.h"
#include "../xr/xr_stream_prefs.h"
#include "flat_spike.h"
#include "stream_test_run.h"
#include "ten_bit_start.h"
#include "../ui/flatvr_mode.h"
#include "../ui/flat_ui.h"
#include "launcher.h"
#include "cpu_cores.h"
#include "../xr/xr_report.h"
#include "collect.h"
#include "crash.h"
#include "sentry.h"
#include "panels.h"
#include "settings.h"

static FrameSlot g_slot;
static Settings g_settings;
static atomic_int g_streaming;
static int g_fileHw;
static int g_focused;
static VrKeyboard g_vrkb;
// Native (lane wave3-session): the headset is off (XR_EXT_user_presence), and the timers behind the
// headset-off and idle disconnects (xr/core/xr_presence.h; the lock is for the event on the frame loop
// and the tick on the worker)
static atomic_int g_doffed;
static PresenceState g_pres;
static pthread_mutex_t g_presLock = PTHREAD_MUTEX_INITIALIZER;
// Native (lane wave3-session): auto-reconnect (stream/reconnect.h). g_linkDown is set while the stream is
// torn down for a retry: the scene, the screen placement and g_streaming stay, the connection is gone.
static MlxrReconnect g_rc;      // worker thread only
static MlxrFailover g_fo;       // Native (lane wave1-failover): worker thread only
// Native (1.3.4): what is known of the stream's PC and app (stream/host_app.h: kept, or seen ended so many times
// after the client left), why and when (monoMs) the client left the session a reconnect is resuming, whether that
// resume found the app ended (the launcher's notice says so), the look due after the timers' and the user's
// disconnects, and why the next LCMD_STOP leaves (the timers say; else the user's Disconnect). Worker thread only.
static int g_hostKnown;
static mlxr_hostapp_why g_leaveWhy;
static int64_t g_leftMs;
static int g_endedSay;
static struct {
    int pc, app;
    mlxr_hostapp_why why;
    int64_t atMs;
} g_hostLook = { -1, 0, MLXR_HOSTAPP_WHY_NONE, 0 };
// Native (1.3.4): an early sighting of the app still running (mlxr_hostapp_confirm_later), counted once the stream
// is still up MLXR_HOSTAPP_KEPT_AFTER_MS after the leave (atMs); the stream leaving first drops it
static struct {
    int pc, app;
    mlxr_hostapp_why why;
    int64_t atMs;
} g_hostKept = { -1, 0, MLXR_HOSTAPP_WHY_NONE, 0 };
static mlxr_hostapp_why g_stopWhy;
static int64_t monoMs(void);
// Native (1.3.4): a stream to start in a fresh client process (launcher_wants_fresh_process): its PC and app,
// set by the worker before it asks the XR loop to end; main() then starts the process over with them
static struct {
    int want;
    char host[128];
    char app[16];
    char pcName[UI_STR_MAX], appName[UI_STR_MAX];   // native (lane perapp-160)
} g_fresh;
static atomic_int g_linkDown;
// Native (lane streaming-160): the lower bitrate offer after a failed reconnect series (stream/lower_rate.h): the
// offer up (kbps 0: none), the frame loop's answer, the rate this stream is held to (0: not lowered) and the rate it
// started with, and what the series came to. All the worker's but the answer.
static MlxrLowerOffer g_lower;
static atomic_int g_lowerAnswer;
static int g_loweredKbps;
static int g_lowerAsked;        // native (1.6.0): the offer was up in this stream: once is enough
static int g_streamKbps;
static int g_goneCode;
static MlxrReconnectOutcome g_goneLast;
static int g_rcFatal;           // the last try was refused for a reason a retry does not change (worker only)
static int g_rcAnswered;        // native (1.6.0): the PC answered the last try, with the app still running (worker only)
static atomic_int g_rcSaying;   // native (1.6.0): the longer series' notice up, try << 8 | tries, 0 none: uiHook repeats it
// Native (lane rate-match): the fps the running stream asked the host for and the one wanted before the
// headset's cap, the restarts for the rate since the user started it, and the headset rate a mismatch or a
// set rate the headset is under was last said for (worker thread only)
static int g_streamFps;
static int g_wantFps;
static int g_rematchSaid;
// Native (lane vrrate): the restart at VR's rate after a switch from Flat (backend/fps_cap.h). The presenter's hook
// asks for it (g_vrRateAsk, the frame loop's thread); the worker arms g_vrRate from it and decides
static atomic_int g_vrRateAsk;
static MlxrVrRate g_vrRate;
static int g_underSaid;

// ---- --exit-to-caller: how the process ends for the flat launcher ----
// The exit codes are the hand-off contract (docs/dev/reports/launcher.md).
enum {
    EXIT_OK = 0,
    EXIT_FAILED = 1,         // the VR session could not start, or an unclassified failure
    EXIT_USAGE = 2,          // bad command line
    EXIT_HOST_UNREACHABLE = 3,
    EXIT_NO_HOST = 4,        // no such host in hosts.ini, or not paired here
    EXIT_NO_APP = 5,
    EXIT_LAUNCH_FAILED = 6,  // the host refused the launch/resume, or the stream would not connect
    EXIT_STREAM_ENDED = 10,  // the stream ended by itself (the host closed it, or the network dropped)
    EXIT_DISCONNECTED = 11   // left with the disconnect chord: not an error, the host's session still runs
};
static atomic_int g_exitCode;
static char g_exitMsg[256];
static atomic_int g_exitSet;
static pthread_mutex_t g_exitLock = PTHREAD_MUTEX_INITIALIZER;
static char g_lastError[256]; // the worker's latest launch failure, for the message
// Native (lane sentry-reports, 1.4.0): the headset slept during the stream that ended (the launcher's notice
// says so: a line "MLXR_SLEPT: ..." on stderr), from report/crash.h's suspend count
static atomic_long g_sleptAtLaunch;
static atomic_int g_streamSlept;

// The launcher and the worker's wake-up, under one lock
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_wake = PTHREAD_COND_INITIALIZER;
static Launcher g_launch;
static atomic_int g_workerQuit;

// ---- command line choices that override config.ini for this run ----
static struct {
    const char* file;
    const char* host;
    const char* app;
    const char* mode;
    const char* network;
    int bitrate, h264Only, hevcOnly, wake, swDecode;
    int exitToCaller, packetSize, audio; // audio: 0 stereo (default), 1 5.1, 2 7.1
    double seconds;
    // Native (lane artemis-settings): the flat launcher's Artemis-style settings
    int virtualDisplay, scaleFactor, refreshX1000, noSops, localAudio, fullRange, clipboardSync, fpsMatch;
    int clipboardKeyStdin; // native (lane clipseal)
    // Native (lane flat-vr): the dev-only window check (app/flat_spike.c), kept out of the usage text
    int flatSpike, spikeResize;
    double spikeVr;
    // Native (lane flatvr-140): --flat-vr (the launcher's: this run may show the flat window and switch, as
    // flatvr.ini says), --start vr|flat (this stream only), --mode-stdin (the launcher answers MLXR_MODE lines on
    // stdin, which then stays open)
    int flatVr, modeStdin;
    int startOnce; // -1 none, 0 VR, 1 flat
    int startProfile; // native (1.6.0): --start-profile, the stream profile's choice, the same values
    // Native (lane streamtest-160): --stream-test, --stream-test-close ID (its clean-up alone, the launcher's, kept
    // out of the usage text) and the headset's refresh rate, which a run with no headset session cannot ask for
    int streamTest, streamTestClose, headsetHz;
} g_args;

// Native (lane flatvr-140): VR and the flat window
static MlxrFlatVrPrefs g_fv;
static char g_fvPath[1024], g_fvMarker[1024];
static MlxrFlatVrRun g_fvRun;     // native (1.6.0): the presenter now running, for presenterShownHook
static int g_fvCapable;           // this run may switch (fixed at start; the VR presenter may turn it off)
static atomic_int g_fvFlat;       // the presenter now running is the flat window
static atomic_int g_fvLeaveAsked; // "MLXR_MODE to-vr" lines said so far (the launcher numbers its answers the same)
static atomic_int g_fvLeaveDone;  // the switch the launcher last said the window's frame is back in the dashboard for

// Native (lane artemis-settings): headset display rate cap for Artemis's custom refresh rate.
// Native (lane refresh): the 144 ceiling here; the launch caps it again at the display's rate.
#define MLXR_MAX_REFRESH_X1000 (MLXR_FPS_CAP * 1000)
// The network path (Wi-Fi or the Steam Frame Wireless Adapter) chosen for the session
static pthread_mutex_t g_netLock = PTHREAD_MUTEX_INITIALIZER;
// Native (lane wave1-net): Wi-Fi power save turned off for the stream (netdiag.h), and the kernel UDP
// counters at the last latency line (under g_netLock)
static mlxr_wifi_ps_guard g_psGuard;
// Native (lane flatfix2): the Wi-Fi adapter hotspot turned off for the stream ([network] hotspot_off, hotspot.h)
static mlxr_hotspot_guard g_hotspotGuard;
static void hotspotAtExit(void) { mlxr_hotspot_end(&g_hotspotGuard); }
static mlxr_udp_counters g_udpPrev;
static char g_netSummary[200]; // the stats line says which link carried the session
// Native (lane wave4c-usb): the last choice was the USB cable, and what the 10 s rescan saw of it (worker thread only)
static int g_streamOnUsb;
static mlxr_usb_watch g_usbWatch;
static char g_netToast[160];   // for the toast once the stream is up

// With --exit-to-caller: remember why the process ends (the first reason wins) and
// make the frame loop leave. The message goes to stderr at exit as "MLXR_ERROR: ...".
static void endForCaller(int code, const char* fmt, ...) {
    pthread_mutex_lock(&g_exitLock);
    if (!atomic_load(&g_exitSet)) {
        atomic_store(&g_exitSet, 1);
        atomic_store(&g_exitCode, code);
        if (code != EXIT_OK && fmt) {
            va_list ap;
            va_start(ap, fmt);
            vsnprintf(g_exitMsg, sizeof(g_exitMsg), fmt, ap);
            va_end(ap);
            MLOG_E("exit to caller (%d): %s", code, g_exitMsg);
        }
    }
    pthread_mutex_unlock(&g_exitLock);
    xr_app_request_quit();
}

static void setLastError(const char* msg) {
    snprintf(g_lastError, sizeof(g_lastError), "%s", msg ? msg : "");
}

// ---- the input the frame loop hands over -------------------------------------------

static void updateKeyboard(void) {
    int active = atomic_load(&g_streaming) && g_focused && !atomic_load(&g_doffed) && stream_running();
    evkbd_set_active(active);
    gamepadsSetActive(active); // Native: physical gamepads follow the keyboard's gating
    evmouse_set_active(active); // and a physical mouse
    // Native (1.6.0): Ctrl+Alt+Shift+Q still stops a stream that is reconnecting
    evkbd_set_quit_only(atomic_load(&g_streaming) && atomic_load(&g_linkDown) && g_focused && !atomic_load(&g_doffed));
}

// Sound follows the session: quiet while the dashboard or a system menu is up (not focused) and while the
// headset is off. Native (lane wave3-session): the headset-off half comes from XR_EXT_user_presence.
static void applyMute(void) {
    int muted = !g_focused || atomic_load(&g_doffed);
    mlxr_opus_out_set_muted(muted);
    stream_set_mic_muted(muted);
}

static void statsHook(void* user, char* buf, int len) {
    (void)user;
    char s[320] = "", a[128] = "";
    if (g_fileHw && hw_video_current()) {
        HwVideoStats h;
        hw_video_stats(hw_video_current(), &h);
        // Native (lane au-scatter): the largest AU, as the stream's line
        snprintf(s, sizeof(s),
                 "HW decode %.1f ms (last %.1f), frames %llu, taken %llu, skipped %llu, errors %llu, largest AU %llu B "
                 "in %llu parts",
                 h.avgDecodeMs, h.lastDecodeMs, (unsigned long long)h.frames, (unsigned long long)h.taken,
                 (unsigned long long)h.skipped, (unsigned long long)h.errors, (unsigned long long)h.largestAuBytes,
                 (unsigned long long)h.largestAuParts);
    }
    if (atomic_load(&g_streaming) && !atomic_load(&g_linkDown) && !g_args.file) {
        stream_stats(s, sizeof(s));
        MlxrOpusOutStats st;
        mlxr_opus_out_stats(&st);
        // Native (lane beam-streak): "Audio: No stream from PC" until a packet comes, not "0ch 0 ms"
        mlxr_stats_audio_text(st.packets, st.channels, st.bufferedMs, st.underruns, st.lostPackets, a, sizeof(a));
    }
    // Native (lane beam-streak): the decoder that is decoding. The software decoder's frame slot was
    // read alone, and the hardware decoder (every stream on the Frame) never fills it, so the line said
    // "decoded 0, dropped 0, decode 0.0 ms" all through a stream.
    MlxrDecodeTally dec = { g_slot.produced, g_slot.dropped, g_slot.lastDecodeMs };
    HwVideo* hv = hw_video_current();
    if (hv != NULL) {
        HwVideoStats h;
        hw_video_stats(hv, &h);
        dec.decoded = h.frames;
        dec.dropped = h.skipped;
        dec.decodeMs = h.avgDecodeMs;
    }
    char d[96];
    mlxr_stats_decode_text(&dec, d, sizeof(d));
    snprintf(buf, (size_t)len, "%s; %s%s%s", d, s, a[0] ? "; " : "", a);
}

// Native (lane wave3-hud): the HUD's and the slow connection badge's figures, about once a second
static int hudHook(void* user, MlxrHudCum* out) {
    (void)user;
    if (g_args.file || !stream_hud(out)) return 0;
    mlxr_udp_counters udp;
    if (mlxr_udp_read(&udp) && udp.valid) out->udpDrops = udp.rcvbuf_errors;
    return 1;
}

// Native (lane av-latency): every 5 s from the log while streaming. What the
// host and network add to the picture (and so to the host cursor), and the
// audio per window: underruns split by cause (late data vs the host going
// quiet), the cushion, the longest gap between packets, and how long the
// audio receive thread waited for a CPU (starvation) vs network gaps
static void latencyHook(void* user, char* buf, int len) {
    (void)user;
    buf[0] = 0;
    if (g_args.file || !atomic_load(&g_streaming) || atomic_load(&g_linkDown)) return;
    char v[1024]; // Native (lane perf): room for the RFI watchdog and host cadence parts
    stream_latency_line(v, sizeof(v));
    static MlxrOpusOutStats prev;
    static int64_t prevNs;
    static int saidPriority;
    MlxrOpusOutStats st;
    mlxr_opus_out_stats(&st);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t now = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
    if (st.packets < prev.packets || st.underruns < prev.underruns || st.threadCpuNs < prev.threadCpuNs) {
        memset(&prev, 0, sizeof(prev)); // a new stream
        saidPriority = 0;
    }
    double secs = prevNs > 0 ? (now - prevNs) / 1e9 : 5.0;
    if (!saidPriority && st.threadPriority[0]) {
        MLOG_I("audio: receive thread %s", st.threadPriority);
        saidPriority = 1;
    }
    double waitMs = (st.threadWaitNs - prev.threadWaitNs) / 1e6;
    // The host's audio clock against ours, from every packet since the first
    // (a steady excess shows as regular trims; host silences skew it low)
    double hostPpm = 0.0;
    if (st.packets > 1 && st.lastPacketNs > st.firstPacketNs + 10000000000LL && st.samplesPerFrame > 0) {
        double sent = (double)(st.packets - 1) * st.samplesPerFrame / 48000.0;
        hostPpm = (sent / ((st.lastPacketNs - st.firstPacketNs) / 1e9) - 1.0) * 1e6;
    }
    double sinkHz = secs > 0.0 ? (st.sinkFrames - prev.sinkFrames) / secs : 0.0;
    double cpuPct = secs > 0.0 ? (st.threadCpuNs - prev.threadCpuNs) / 1e7 / secs : 0.0;
    char net[200];
    char udp[160];
    mlxr_udp_counters udpNow;
    mlxr_udp_read(&udpNow); // Native (lane wave1-net): the kernel's receive-buffer overflows in this window
    pthread_mutex_lock(&g_netLock);
    snprintf(net, sizeof(net), "%s", g_netSummary[0] ? g_netSummary : "unknown");
    mlxr_udp_delta_text(&g_udpPrev, &udpNow, udp, sizeof(udp));
    g_udpPrev = udpNow;
    pthread_mutex_unlock(&g_netLock);
    // Native (lane beam-streak): with no packet in the window there was nothing to decode: n/a, where it
    // said "decode 0.00 ms avg (max 0.00)" (131 of the reports in one log, the PC sending no sound)
    char adec[64];
    if (st.packets > prev.packets) {
        snprintf(adec, sizeof(adec), "%.2f ms avg (max %.2f)", st.processUs / 1000.0, st.processMaxUs / 1000.0);
    }
    else {
        snprintf(adec, sizeof(adec), "n/a (no audio packets)");
    }
    snprintf(buf, (size_t)len,
             "net %s; %s; %s; audio cushion %.0f ms, %.0f ms buffered, underruns +%u (%u late of which %u outages, %u after "
             "silence), lost +%u, dropped %.0f ms, trimmed %.0f ms, longest packet gap %d ms, sink took %.0f Hz, "
             "host clock %+.0f ppm, receive thread waited %.1f ms for a CPU (%.1f%% busy), decode %s",
             net, udp, v, st.jitterTargetMs, st.bufferedMs, st.underruns - prev.underruns,
             st.lateUnderruns - prev.lateUnderruns, st.outages - prev.outages,
             st.silenceUnderruns - prev.silenceUnderruns,
             st.lostPackets - prev.lostPackets, (st.droppedFrames - prev.droppedFrames) / 48.0,
             (st.trimmedFrames - prev.trimmedFrames) / 48.0, mlxr_opus_out_take_gap_max(), sinkHz, hostPpm, waitMs,
             cpuPct, adec);
    prev = st;
    prevNs = now;
}

static void pointerHook(void* user, int x, int y, int w, int h) {
    (void)user;
    presenceNoteActivity();
    // A physical mouse used a moment ago owns the host cursor: the ray's absolute update waits
    if (!evmouse_abs_filter(x, y, w, h, evmouse_now_ns())) stream_pointer(x, y, w, h);
    updateKeyboard(); // picks up the moment the stream connects
}

static void mouseMoveHook(void* user, int dx, int dy) {
    (void)user;
    presenceNoteActivity();
    stream_mouse_move(dx, dy);
}

static void buttonHook(void* user, int button, int down) {
    (void)user;
    presenceNoteActivity();
    if (atomic_load(&g_streaming)) stream_button(button, down);
    else MLOG_I("button %d %s", button, down ? "down" : "up");
}

static void scrollHook(void* user, int amount) {
    (void)user;
    presenceNoteActivity();
    stream_scroll(amount);
}

static void focusHook(void* user, int focused) {
    (void)user;
    g_focused = focused;
    // Native (lane sentry-reports): VR is up; a crash from now on is offered in the headset, and one from
    // the last run may be offered now
    // Native (lane flatvr-140): the flat presenter says focused for the sound only; no headset is up to offer it
    if (focused && !atomic_load(&g_fvFlat)) {
        mlxr_crash_note_vr(1);
        xrReportFocused();
#ifdef MLXR_REPORT_TEST_HOOKS
        const char* tc = getenv("MLXR_TEST_CRASH");
        if (tc && !strcmp(tc, "vr")) mlxr_crash_test_crash();
#endif
    }
    updateKeyboard();
    // Headset off, or the dashboard or a system menu up over the app: the session
    // is no longer focused, and the stream's sound stays quiet until it is again
    // (Native, lane wave3-session: and while XR_EXT_user_presence says the headset is off)
    applyMute();
    if (focused) presenceNoteActivity(); // back from the dashboard: the idle clock starts over
}

// Native (lane wave3-session): everything held on the host is let go: the headset keyboard's keys, the
// controllers' mouse buttons and the Frame pad (the physical keyboard, mouse and pads let go when
// updateKeyboard turns them off). Frame loop.
static void releaseAllInput(void) {
    vrkb_release_all(&g_vrkb);
    for (int b = 1; b <= 3; b++) stream_button(b, 0);
    xrPadBridgeRest();
}

// XR_EXT_user_presence: the headset came off or went back on (frame loop)
static void presenceHook(void* user, int present) {
    (void)user;
    int64_t now = presenceNowNs();
    pthread_mutex_lock(&g_presLock);
    double offFor = presenceOffSeconds(&g_pres, now);
    int ev = presenceEvent(&g_pres, present, now);
    int limit = g_pres.doffSeconds;
    pthread_mutex_unlock(&g_presLock);
    if (ev == PRESENCE_DOFF) {
        atomic_store(&g_doffed, 1);
        applyMute();
        releaseAllInput();
        updateKeyboard();
        if (limit > 0)
            MLOG_I("presence: headset off: audio muted, input released; disconnecting in %d s if it stays off", limit);
        else
            MLOG_I("presence: headset off: audio muted, input released; staying connected (doff_disconnect 0)");
    }
    else if (ev == PRESENCE_DON) {
        atomic_store(&g_doffed, 0);
        applyMute();
        updateKeyboard();
        MLOG_I("presence: headset back on after %.1f s: audio %s", offFor,
               g_focused ? "unmuted" : "stays muted until the app has focus");
    }
}

// The head's yaw against the picture, every frame (frame loop). With the virtual
// surround on, its speakers are held to the screen as the head turns; with it off
// the pose is not used, so it is not sent.
static void headYawHook(void* user, float yaw) {
    (void)user;
    if (g_settings.virtual_surround) mlxr_opus_out_set_pose(yaw, 0.0f);
}

// The on-screen keyboard (VrKeyboard): keys and text to the host
// Windows virtual keys that are always extended keys (E0 scan codes): the
// arrows and navigation cluster (distinct from the numpad's VKs), right
// Ctrl/Alt, Win, Menu, PrtSc. Hosts tell them from numpad keys by this flag.
static int vkExtended(int vk) {
    switch (vk) {
    case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: // PgUp..Down
    case 0x2C: case 0x2D: case 0x2E:                                                         // PrtSc Ins Del
    case 0x5B: case 0x5C: case 0x5D:                                                         // Win Win Menu
    case 0xA3: case 0xA5:                                                                    // RCtrl RAlt
    case 0x6F: case 0x90:                                                                    // Divide NumLock
    case 0xA6: case 0xA7: case 0xA8: case 0xA9: case 0xAA: case 0xAB: case 0xAC:             // Browser keys
    case 0xAD: case 0xAE: case 0xAF:                                                         // Mute Vol- Vol+
    case 0xB0: case 0xB1: case 0xB2: case 0xB3:                                              // Next Prev Stop Play
        return 1;
    default:
        return 0;
    }
}

// Native (lane hosttext-160): the browser, media and volume keys have no place on the US layout, so they are not
// called normalized to it. Called so, a Windows host looks up a scan code without the E0 of these keys and types a
// letter (Mute is D). This way it still does with its Always Send Scancodes on, and presses the key with that off.
static char vkFlags(int vk) {
    return vk >= 0xA6 && vk <= 0xB3 ? SS_KBE_FLAG_NON_NORMALIZED : 0;
}

static void vrkbKey(void* user, short keyCode, char action, char modifiers) {
    (void)user;
    int vk = (unsigned short)keyCode & 0xff;
    if (vkExtended(vk)) modifiers |= MODIFIER_EXTENDED;
    if (stream_running()) LiSendKeyboardEvent2((short)(0x8000 | (unsigned short)keyCode), action, modifiers, vkFlags(vk));
}

static void vrkbText(void* user, const char* utf8) {
    (void)user;
    if (stream_running()) LiSendUtf8TextEvent(utf8, (unsigned)strlen(utf8));
}

// Native (1.4.0): the flat window's keys that type nothing and its text: SteamVR's keyboard through gamescope's input
// method (characters as text, ui/flat_ui.h). Gated as the physical keyboard is; not at all while a physical keyboard
// is forwarded without its grab (its keys reach the window too, and would go twice).
static int g_steamKb;   // native (lane steamkb-160): what is typed comes from Steam's keyboard, not through the window
static int flatKeysOn(void) {
    static atomic_int warned;
    if (!g_steamKb && !flatui_window_keys_wanted(evkbd_ungrabbed())) {
        if (!atomic_exchange(&warned, 1))
            MLOG_W("flat: the window's keys are not sent: a physical keyboard could not be grabbed, so its keys reach "
                   "the window as well as the PC");
        return 0;
    }
    atomic_store(&warned, 0);
    // Native (1.4.0, lane fullkb): not gated on the app's focus: in VR the session is not focused while SteamVR's
    // dashboard is up, and Full Keyboard types from over the dashboard (the flat presenter always says focused)
    return atomic_load(&g_streaming) && !atomic_load(&g_doffed) && stream_running();
}

// Why the window's keys don't go to the PC now (NULL: they go), for the log
static const char* flatKeysOffWhy(void) {
    if (!g_steamKb && !flatui_window_keys_wanted(evkbd_ungrabbed())) return "a physical keyboard is not grabbed";
    if (!stream_running()) return "no stream";
    if (!atomic_load(&g_streaming)) return "not streaming";
    if (atomic_load(&g_doffed)) return "the headset is off";
    return NULL;
}

// Native (1.4.0, lane fullkb): a window key as the PC's key events (flatui_key_plan: Ctrl, Alt and Win held as keys,
// Shift and a modifier not held pressed around the key), from the flat thread only. Dev build: every planned event
// is logged, also one not sent (with why), so a mock run without a stream shows what the PC would get.
static FlatUiKeys g_flatKeys;

static void flatKeyHook(void* user, int vk, int down, int mods) {
    (void)user;
    const char* off = flatKeysOn() ? NULL : flatKeysOffWhy();
    // a key up always goes when there is a stream: nothing stays held on the PC
    int send = down ? off == NULL : stream_running();
    // MLXR_TEST_FLAT_KEYS=1 (tests): planned as if sent, so a run without a stream logs what the PC would get
    static int dryRun = -1;
    if (dryRun < 0) {
        const char* t = getenv("MLXR_TEST_FLAT_KEYS");
        dryRun = t && t[0] == '1';
    }
    int planned = send || dryRun;
    FlatUiKeys scratch;
    FlatUiKeys* k = &g_flatKeys;
    if (!planned && down) {   // a press not sent is planned on a copy; a release always lets go here
        scratch = g_flatKeys;
        k = &scratch;
    }
    FlatUiKeyOut out[FLATUI_KEY_OUT];
    int n = flatui_key_plan(k, vk, down, mods, out);
    char line[256];
    size_t len = 0;
    line[0] = 0;
    for (int i = 0; i < n && len + 40 < sizeof(line); i++) {
        char name[16];
        len += (size_t)snprintf(line + len, sizeof(line) - len, "%s%s %s (mods 0x%x)", i ? ", " : "",
                                flatui_vk_name(out[i].vk, name, sizeof(name)), out[i].down ? "down" : "up",
                                (unsigned)(out[i].mods | (vkExtended(out[i].vk & 0xff) ? MODIFIER_EXTENDED : 0)));
    }
    if (n == 0) MLOG_I("flat keys to the PC: nothing (Shift rides on the keys)");
    else MLOG_I("flat keys to the PC: %s%s%s%s", line, send ? "" : dryRun ? " (test, not sent: " : " (not sent: ",
                send ? "" : off ? off : "no stream", send ? "" : ")");
    if (!send) return;
    if (down) presenceNoteActivity();
    for (int i = 0; i < n; i++) {
        char m = (char)(out[i].mods & (MODIFIER_SHIFT | MODIFIER_CTRL | MODIFIER_ALT | MODIFIER_META));
        if (vkExtended(out[i].vk & 0xff)) m |= MODIFIER_EXTENDED;
        LiSendKeyboardEvent((short)(0x8000 | (out[i].vk & 0xff)), out[i].down ? KEY_ACTION_DOWN : KEY_ACTION_UP, m);
    }
}

// What no US key types. Native (1.6.0): with [vr] accent_keys = compose the way the headset keyboard's goes
static void sendTextRun(const char* text, size_t n) {
    if (!g_vrkb.single) {
        LiSendUtf8TextEvent(text, (unsigned)n);
        return;
    }
    char run[256];
    while (n > 0) {
        size_t part = n < sizeof(run) ? n : sizeof(run) - 1;
        while (part < n && part > 1 && ((unsigned char)text[part] & 0xC0) == 0x80) part--;   // whole characters
        memcpy(run, text, part);
        run[part] = 0;
        vrkb_type_text(&g_vrkb, run, part);
        text += part;
        n -= part;
    }
}

static void flatTextHook(void* user, const char* utf8) {
    (void)user;
    if (!utf8 || !*utf8) return;
    if (!flatKeysOn()) {
        const char* off = flatKeysOffWhy();
        MLOG_I("flat keys to the PC: text of %zu bytes not sent (%s)", strlen(utf8), off ? off : "no stream");
        return;
    }
    presenceNoteActivity();
    // Native (1.4.0): plain characters as key presses (Windows' sign-in screen and many games ignore text); only
    // what no US key types goes as text, in runs
    const unsigned char* p = (const unsigned char*)utf8;
    const unsigned char* textFrom = NULL;
    int asText = g_steamKb && kbTypesText(g_settings.type_text, g_settings.accent_keys, g_settings.keyboard_keymap,
                                          g_settings.mouse_mode == MOUSE_MODE_RELATIVE || g_settings.motion_aim);
    for (; *p; p++) {
        int vk, shift;
        // (1.6.0) Steam's keyboard too with [vr] type_text: all it types but spaces and line ends
        if ((asText && *p > ' ') || !flatui_char_key(*p, &vk, &shift)) {
            if (!textFrom) textFrom = p;
            continue;
        }
        if (textFrom) {
            sendTextRun((const char*)textFrom, (size_t)(p - textFrom));
            textFrom = NULL;
        }
        char m = shift ? MODIFIER_SHIFT : 0;
        if (shift) LiSendKeyboardEvent((short)(0x8000 | 0xA0), KEY_ACTION_DOWN, m); // left Shift
        LiSendKeyboardEvent((short)(0x8000 | vk), KEY_ACTION_DOWN, m);
        LiSendKeyboardEvent((short)(0x8000 | vk), KEY_ACTION_UP, m);
        if (shift) LiSendKeyboardEvent((short)(0x8000 | 0xA0), KEY_ACTION_UP, 0);
    }
    if (textFrom) sendTextRun((const char*)textFrom, (size_t)(p - textFrom));
}

// Native (lane steamkb-160): Steam's keyboard (xr/xr_steamkb.h), as the window's keys and text but for the rule above:
// it has a channel of its own, so nothing comes twice. The frame loop, as the window's in VR
static void steamKeyHook(void* user, int vk, int down, int mods) {
    g_steamKb = 1;
    flatKeyHook(user, vk, down, mods);
    g_steamKb = 0;
}
static void steamTextHook(void* user, const char* utf8) {
    g_steamKb = 1;
    flatTextHook(user, utf8);
    g_steamKb = 0;
}

static void keyHook(void* user, int code, int mods) {
    (void)user;
    presenceNoteActivity();
    vrkb_type(&g_vrkb, code, mods);
}

static void modifiersHook(void* user, int mods) {
    (void)user;
    presenceNoteActivity();
    vrkb_hold(&g_vrkb, mods);
}

// The evdev mouse (a real mouse in the room): relative motion, buttons, wheels
static void mouseLog(char level, const char* line) { mlxr_logf(level, "%s", line); }
static void emMove(int dx, int dy, void* u) { (void)u; presenceNoteActivity(); stream_mouse_move(dx, dy); }
static void emButton(int b, int down, void* u) { (void)u; presenceNoteActivity(); stream_button(b, down); }
static void emScroll(int a, void* u) { (void)u; presenceNoteActivity(); stream_scroll(a); }
static void emHScroll(int a, void* u) { (void)u; presenceNoteActivity(); stream_hscroll(a); }
// Native (lane laser-mouse): free pointer mode. The notice rides the toast path, so the Notices setting
// decides whether it is said.
static void emUsed(void* u) { (void)u; presenceNoteActivity(); }
static void emMode(int freeMode, void* u) {
    (void)u;
    presenceNoteActivity();
    xr_app_notice(freeMode ? "Mouse: Free pointer. Hold middle click to pin it"
                           : "Mouse: Pinned to the PC. Hold middle click to free it");
}

// The evdev keyboard (a real keyboard in the room)
static void sendKey(short vk, int down, char modifiers, void* user) {
    (void)user;
    presenceNoteActivity();
    if (stream_running())
        LiSendKeyboardEvent2((short)(0x8000 | vk), down ? KEY_ACTION_DOWN : KEY_ACTION_UP, modifiers, vkFlags(vk & 0xff));
}
static void pmKey(void* u, int vk, int down) { sendKey((short)vk, down, 0, u); }

// Native (lane wave2b-padmouse): a physical gamepad as the host's mouse (xr/core/xr_padmouse.h), from the
// gamepad thread. Its motion parks the controller ray like a real mouse's does.
static void pmMove(void* u, int dx, int dy) {
    (void)u;
    evmouse_note_use_at(evmouse_now_ns());
    presenceNoteActivity(); // native (1.6.0): a trackpad sends no pad state, so its mouse counts here
    stream_mouse_move(dx, dy);
}
static void pmButton(void* u, int b, int down) { (void)u; if (down) presenceNoteActivity(); stream_button(b, down); }
static void pmScroll(void* u, int a) { (void)u; presenceNoteActivity(); stream_scroll(a); }
static void pmHScroll(void* u, int a) { (void)u; presenceNoteActivity(); stream_hscroll(a); }
// Y in mouse mode: the keyboard, toggled by the frame loop on its next frame. Each window's own: the other's loop isn't
// running, and its keyboard came up by itself after the next switch, however long ago Y was pressed
static void pmKeyboard(void* u) {
    (void)u;
    if (atomic_load(&g_fvFlat)) xr_app_flat_toggle_keyboard();
    else xr_app_toggle_keyboard();
}
// The notice rides the toast path, so the Notices setting decides whether it is said
static void pmMode(void* u, int on) {
    (void)u;
    xr_app_notice(padMouseNoticeText(on, g_settings.pad_mouse_chord));
}

// Native (lane wave2-bind-wire): the controllers' bindings. The sideways wheel,
// and a key: action held for as long as its control: its modifiers go down
// first (the left Ctrl, Shift, Alt and Win keys) and come up last.
static void hscrollHook(void* user, int amount) {
    (void)user;
    stream_hscroll(amount);
}

static void bindKeyHook(void* user, int vk, int mods, int down) {
    (void)user;
    static const struct { int bit; short vk; } MODS[] = {
        { MODIFIER_CTRL, 0xA2 }, { MODIFIER_SHIFT, 0xA0 }, { MODIFIER_ALT, 0xA4 }, { MODIFIER_META, 0x5B },
    };
    const int n = (int)(sizeof(MODS) / sizeof(MODS[0]));
    if (!stream_running()) return;
    char held = 0;
    if (down) {
        for (int i = 0; i < n; i++) {
            if (!(mods & MODS[i].bit)) continue;
            held |= (char)MODS[i].bit;
            sendKey(MODS[i].vk, 1, held, NULL);
        }
        char m = held;
        if (vkExtended(vk & 0xff)) m |= MODIFIER_EXTENDED;
        LiSendKeyboardEvent2((short)(0x8000 | (vk & 0xff)), KEY_ACTION_DOWN, m, vkFlags(vk & 0xff));
        return;
    }
    held = (char)(mods & (MODIFIER_CTRL | MODIFIER_SHIFT | MODIFIER_ALT | MODIFIER_META));
    char m = held;
    if (vkExtended(vk & 0xff)) m |= MODIFIER_EXTENDED;
    LiSendKeyboardEvent2((short)(0x8000 | (vk & 0xff)), KEY_ACTION_UP, m, vkFlags(vk & 0xff));
    for (int i = n - 1; i >= 0; i--) {
        if (!(mods & MODS[i].bit)) continue;
        held &= (char)~MODS[i].bit;
        sendKey(MODS[i].vk, 0, held, NULL);
    }
}

// Every frame: the lists' presses and the exit to the launcher, its view back
static void uiHook(void* user, const XrUiEvents* ev, XrUiLauncher* show) {
    (void)user;
    // Native (1.6.0): no stream has a gamepad's buttons while it reconnects, so its disconnect chord is looked for here
    // (gamepad mode's is the pad bridge's; in Flat it opens the Quick Menu)
    static int chordHeld;
    int linkDown = atomic_load(&g_linkDown);
    int chord = linkDown && !atomic_load(&g_fvFlat) && g_focused && gpIsChord(gamepadsButtonsHeld());
    int chordNow = chord && !chordHeld;
    chordHeld = chord;
    xrPadBridgeSetWaiting(linkDown);
    pthread_mutex_lock(&g_lock);
    int poke = 0;
    if (chordNow) {
        MLOG_I("disconnect chord while reconnecting: leaving the stream, the host's session stays");
        launcher_disconnect(&g_launch);
        poke = 1;
    }
    if (ev->exitConfirmed) {
        MLOG_I("exit confirmed in %s", launcher_state_name(g_launch.state));
        launcher_exit(&g_launch);
        poke = 1;
    }
    if (ev->disconnectConfirmed) {
        // The exit prompt's Disconnect: the stream stops and the host's session stays, as the gamepad chord does
        MLOG_I("disconnect confirmed in %s: leaving the stream, the host's session stays", launcher_state_name(g_launch.state));
        launcher_disconnect_bar(&g_launch);
        poke = 1;
    }
    if (ev->lowerChoice != MLXR_LOWER_WAIT) { // native (lane streaming-160)
        atomic_store(&g_lowerAnswer, ev->lowerChoice);
        poke = 1;
    }
    if (ev->listKind != 0) {
        launcher_press(&g_launch, ev->listKind, ev->listA, ev->listB);
        poke = 1;
    }
    // Native (1.6.0): VR has its "Reconnecting..." up while the link is down; Flat has only the notice
    static MlxrReconnectSay say;
    int saying = linkDown && !launcher_start_given_up(&g_launch, 1) ? atomic_load(&g_rcSaying) : 0;
    if (mlxr_reconnect_say_again(&say, saying, atomic_load(&g_fvFlat), monoMs())) {
        char msg[160];
        snprintf(msg, sizeof(msg), ui_str(UIS_NATIVE_RECONNECTING), saying >> 8, saying & 0xff);
        xr_app_notice(msg);
    }
    if (g_launch.notice[0] != '\0') {
        xr_app_notice(g_launch.notice);
        g_launch.notice[0] = '\0';
    }
    // Started by the flat Moonlight UI: it shows "Starting <app>..." itself and hides its
    // window when told the headset has the picture, so nothing here shows the lists or
    // their loading state
    static int saidStreaming;
    if (g_args.exitToCaller && ev->pictureShown && !saidStreaming) {
        saidStreaming = 1;
        MLOG_I("picture up in the headset: the flat UI hides its window");
        printf("MLXR_STREAMING\n");
        fflush(stdout);
    }
    LaunchView v;
    launcher_view(&g_launch, &v);
    if (g_args.exitToCaller) v.mode = 0;
    show->mode = v.mode;
    show->pcs = v.pcs;
    show->pcCount = v.pcCount;
    show->pcName = v.pcName;
    show->apps = v.apps;
    show->appCount = v.appCount;
    show->page = v.page;
    show->loading = v.loading;
    show->failed = v.failed;
    if (poke || g_launch.ncmd > 0) pthread_cond_signal(&g_wake);
    if (linkDown && launcher_start_given_up(&g_launch, 1)) stream_start_break_off(); // native (1.6.0)
    pthread_mutex_unlock(&g_lock);
}

// ---- the network side (the worker) ------------------------------------------------

static void backendLog(int level, const char* msg, void* ud) {
    (void)ud;
    if (level <= 1) mlxr_logf(level == 0 ? 'E' : 'I', "backend: %s", msg);
}

typedef struct Net {
    char* dir;
    mlxr_identity id;
    int haveId;
    mlxr_hosts hosts;
    mlxr_server* srv[LAUNCH_MAX_PCS];
    mlxr_computer comp[LAUNCH_MAX_PCS];
    char address[LAUNCH_MAX_PCS][128];
    int streamPc;
    int streamApp;  // Native (lane wave3-session): the app the stream is of, for a reconnect
    char* rtsp;
} Net;

// ---- Native (lane artemis-settings): Artemis's Smart Clipboard Sync (Apollo actions/clipboard) ----
// Apollo answers only while this client streams, so the upload follows stream_start and the download
// comes before stream_stop. The flat launcher owns the desktop clipboard; the files are the hand-off.
// Native (lane clipseal): the files are sealed with AES-256-GCM under a key the launcher made for this
// stream and gave us on stdin (backend/clipseal.h). The key lives only in this process's memory and the
// launcher's; each file is deleted as soon as it is read; plaintext buffers are wiped after use.
static uint8_t g_clipKey[MLXR_CLIPSEAL_KEY_BYTES];
static int g_clipKeyOk;

static void clipboardPath(const Net* n, const char* name, char* out, size_t cap) {
    snprintf(out, cap, "%s/%s", n->dir ? n->dir : ".", name);
}

// The launcher's key line, read once at start (it is written the moment this process starts). stdin is then
// pointed at /dev/null, and the line's buffer wiped. Without a key the sync stays off.
static void clipboardReadKey(void) {
    if (!g_args.clipboardSync) return;
    if (!g_args.clipboardKeyStdin) {
        MLOG_W("clipboard: sync is off: no key from the launcher (clipboard text is never handed over unencrypted)");
        return;
    }
    char line[MLXR_CLIPSEAL_KEY_LINE_BYTES + 8];
    size_t got = 0;
    struct pollfd pf = { STDIN_FILENO, POLLIN, 0 };
    while (got < MLXR_CLIPSEAL_KEY_LINE_BYTES && poll(&pf, 1, 3000) > 0) {
        ssize_t r = read(STDIN_FILENO, line + got, MLXR_CLIPSEAL_KEY_LINE_BYTES - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    g_clipKeyOk = mlxr_clipseal_parse_key_line(line, got, g_clipKey) == 0;
    OPENSSL_cleanse(line, sizeof(line));
    int devnull = g_args.modeStdin ? -1 : open("/dev/null", O_RDONLY | O_CLOEXEC); // native (lane flatvr-140)
    if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        close(devnull);
    }
    if (g_clipKeyOk) MLOG_I("clipboard: sync on, sealed with this stream's key");
    else MLOG_W("clipboard: sync is off: the launcher's key did not arrive");
}

// Plaintext files of 1.2.0 and before, wherever they are left
static void clipboardRemoveLegacy(const Net* n) {
    char path[600];
    clipboardPath(n, MLXR_CLIPSEAL_LEGACY_TO_HOST_FILE, path, sizeof(path));
    if (unlink(path) == 0) MLOG_I("clipboard: removed an unencrypted %s left by an older version", MLXR_CLIPSEAL_LEGACY_TO_HOST_FILE);
    clipboardPath(n, MLXR_CLIPSEAL_LEGACY_FROM_HOST_FILE, path, sizeof(path));
    if (unlink(path) == 0) MLOG_I("clipboard: removed an unencrypted %s left by an older version", MLXR_CLIPSEAL_LEGACY_FROM_HOST_FILE);
}

static void clipboardToHost(Net* n, mlxr_server* s) {
    if (!g_clipKeyOk) return;
    char path[600];
    clipboardPath(n, MLXR_CLIPSEAL_TO_HOST_FILE, path, sizeof(path));
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return;
    size_t cap = MLXR_CLIPSEAL_MAX_TEXT + MLXR_CLIPSEAL_OVERHEAD + 1, len = 0;
    uint8_t* sealed = malloc(cap);
    char* text = malloc(MLXR_CLIPSEAL_MAX_TEXT + 1);
    if (sealed && text) {
        ssize_t r;
        while (len < cap && (r = read(fd, sealed + len, cap - len)) > 0) len += (size_t)r;
    }
    close(fd);
    unlink(path); // read once; the launcher removes it too
    size_t tlen = 0;
    if (!sealed || !text || len >= cap) {
        MLOG_W("clipboard: not sent: %s", !sealed || !text ? "no memory" : "the clipboard is too large");
    }
    else if (mlxr_clipseal_open(g_clipKey, MLXR_CLIPSEAL_TO_HOST, sealed, len, text, MLXR_CLIPSEAL_MAX_TEXT + 1, &tlen) != 0) {
        MLOG_W("clipboard: not sent: the hand-off file did not open with this stream's key");
    }
    else if (tlen > 0) {
        mlxr_error err = { 0 };
        if (mlxr_server_set_clipboard(s, text, &err) == MLXR_OK) MLOG_I("clipboard: %zu bytes sent to the host", tlen);
        else MLOG_W("clipboard: not sent: %s", err.msg);
    }
    if (text) OPENSSL_cleanse(text, tlen + 1);
    free(text);
    free(sealed);
}

static void clipboardFromHost(Net* n, mlxr_server* s) {
    if (!g_clipKeyOk) return;
    char path[600], tmp[620];
    clipboardPath(n, MLXR_CLIPSEAL_FROM_HOST_FILE, path, sizeof(path));
    char* text = NULL;
    mlxr_error err = { 0 };
    if (mlxr_server_get_clipboard(s, &text, &err) != MLXR_OK) {
        MLOG_W("clipboard: not read from the host: %s", err.msg);
        return;
    }
    size_t len = strlen(text), slen = 0;
    if (len > MLXR_CLIPSEAL_MAX_TEXT) {
        MLOG_W("clipboard: the host's clipboard (%zu bytes) is larger than %u; not kept", len, MLXR_CLIPSEAL_MAX_TEXT);
        OPENSSL_cleanse(text, len);
        free(text);
        return;
    }
    uint8_t* sealed = malloc(len + MLXR_CLIPSEAL_OVERHEAD);
    int ok = sealed && mlxr_clipseal_seal(g_clipKey, MLXR_CLIPSEAL_FROM_HOST, text, len, sealed, len + MLXR_CLIPSEAL_OVERHEAD,
                                          &slen) == 0;
    OPENSSL_cleanse(text, len);
    free(text);
    if (ok) {
        // created 0600 from the start (no window at the umask's mode), then renamed into place
        snprintf(tmp, sizeof(tmp), "%s.tmp", path);
        unlink(tmp);
        int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        ok = fd >= 0 && write(fd, sealed, slen) == (ssize_t)slen;
        if (fd >= 0) ok = close(fd) == 0 && ok;
        ok = ok && rename(tmp, path) == 0;
        if (!ok) unlink(tmp);
    }
    free(sealed);
    if (ok) MLOG_I("clipboard: %zu bytes read from the host (sealed for the launcher)", len);
    else MLOG_W("clipboard: the host's clipboard could not be handed to the launcher");
}

// ---- Native (lane wave4-apollo): the Host sheet's PC page (PLAN 4.6, 4b.4, 4b.5) ----
// Apollo's clipboard (the same actions/clipboard Smart Clipboard Sync uses) and its server commands.
// A command is one packet on the control stream and goes at once. The clipboard calls are HTTPS and
// block, so each runs on a thread of its own, one at a time, over a copy of the stream's server handle
// (the stream's own is left to the stream's thread). What the host offers is read from serverinfo when
// the stream starts and gates the entries; the host's own permission has the last word.
static pthread_mutex_t g_hostLinkLock = PTHREAD_MUTEX_INITIALIZER;
static mlxr_server* g_hostLinkSrv;
static mlxr_computer g_hostLinkComp;
static atomic_int g_hostActBusy;

// A longer clipboard is typed up to here: typing is slow, and a paste is for a line or a few
#define HOST_PASTE_MAX_BYTES 4096

static void hostInfoFrom(const mlxr_computer* c, XrHostInfo* out) {
    memset(out, 0, sizeof(*out));
    out->apollo = mlxr_computer_is_apollo(c) || c->n_server_cmds > 0;
    out->clipRead = mlxr_clipboard_gate(c, false) == MLXR_HOSTFEAT_OK;
    out->clipSet = mlxr_clipboard_gate(c, true) == MLXR_HOSTFEAT_OK;
    mlxr_hostfeat f = mlxr_server_cmd_gate(c, -1);
    out->cmdWhy = f == MLXR_HOSTFEAT_OK ? XR_HOSTINFO_OK
                : f == MLXR_HOSTFEAT_NOT_APOLLO ? XR_HOSTINFO_NOT_APOLLO
                : f == MLXR_HOSTFEAT_NO_PERMISSION ? XR_HOSTINFO_NO_PERMISSION : XR_HOSTINFO_NONE_SET;
    if (f == MLXR_HOSTFEAT_OK) {
        for (int i = 0; i < c->n_server_cmds && i < XR_HOST_CMD_SLOTS; i++) {
            snprintf(out->cmd[out->cmdCount++], XR_HOST_CMD_NAME, "%s", c->server_cmds[i]);
        }
    }
}

// The stream is up on PC `pc`: keep a copy of its server handle and what the host said, and tell the sheet
static void hostLinkSet(Net* n, int pc) {
    mlxr_server* copy = n->srv[pc] ? mlxr_server_clone(n->srv[pc]) : NULL;
    pthread_mutex_lock(&g_hostLinkLock);
    mlxr_server_free(g_hostLinkSrv);
    g_hostLinkSrv = copy;
    g_hostLinkComp = n->comp[pc];
    pthread_mutex_unlock(&g_hostLinkLock);
    xrReportSetPcName(n->comp[pc].name);   // native (lane sentry-reports): masked in every report
    XrHostInfo info;
    hostInfoFrom(&n->comp[pc], &info);
    xr_app_set_host_info(&info);
    MLOG_I("host sheet: %s, %d server commands, clipboard read %d set %d", info.apollo ? "Apollo" : "not Apollo",
           info.cmdCount, info.clipRead, info.clipSet);
}

static void hostLinkClear(void) {
    pthread_mutex_lock(&g_hostLinkLock);
    mlxr_server_free(g_hostLinkSrv);
    g_hostLinkSrv = NULL;
    memset(&g_hostLinkComp, 0, sizeof(g_hostLinkComp));
    pthread_mutex_unlock(&g_hostLinkLock);
    xr_app_set_host_info(NULL);
}

// Characters in a UTF-8 text (not bytes), for the toast
static int utf8Chars(const char* s) {
    int n = 0;
    for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

// Why a clipboard call failed, as the toast says it
static const char* clipboardWhy(const mlxr_error* e) {
    if (e->code == MLXR_E_HTTP) {
        const char* t = mlxr_hostfeat_http_text(e->status);
        if (t) return t;
    }
    if (e->code == MLXR_E_TIMEOUT || e->code == MLXR_E_NET) return "The PC did not answer";
    return "The PC clipboard could not be reached";
}

typedef struct HostAct {
    int action;
    char* text;   // COPY: the text to set
} HostAct;

static void* hostActThread(void* arg) {
    HostAct* a = arg;
    mlxr_server* srv = NULL;
    mlxr_computer comp;
    pthread_mutex_lock(&g_hostLinkLock);
    srv = g_hostLinkSrv ? mlxr_server_clone(g_hostLinkSrv) : NULL;
    comp = g_hostLinkComp;
    pthread_mutex_unlock(&g_hostLinkLock);
    mlxr_error err = { 0 };
    char note[160];
    note[0] = '\0';
    if (!srv) {
        snprintf(note, sizeof(note), "Not streaming");
    }
    else if (a->action == XR_HOSTACT_PASTE) {
        mlxr_hostfeat f = mlxr_clipboard_gate(&comp, false);
        char* text = NULL;
        if (f != MLXR_HOSTFEAT_OK) {
            snprintf(note, sizeof(note), "%s", mlxr_hostfeat_text(f));
        }
        else if (mlxr_server_get_clipboard(srv, &text, &err) != MLXR_OK) {
            MLOG_W("host sheet: PC clipboard not read: %s", err.msg);
            snprintf(note, sizeof(note), "%s", clipboardWhy(&err));
        }
        else if (!text[0]) {
            snprintf(note, sizeof(note), "The PC clipboard is empty");
        }
        else if (!stream_running()) {
            snprintf(note, sizeof(note), "Not streaming");
        }
        else {
            // typed on the PC through the keyboard's own text path (a local keyboard: nothing of g_vrkb is shared)
            VrKeyboard kb;
            VrKeyboardSink sink = { NULL, vrkbKey, vrkbText };
            vrkb_init(&kb, sink);
            size_t total = strlen(text);
            size_t used = vrkb_type_text(&kb, text, HOST_PASTE_MAX_BYTES);
            MLOG_I("host sheet: %zu of %zu bytes of the PC clipboard typed", used, total);
            if (used < total) {
                snprintf(note, sizeof(note), "Typed the first %d characters of the PC clipboard", utf8Chars(text) - utf8Chars(text + used));
            }
            else {
                snprintf(note, sizeof(note), "Typed %d characters from the PC clipboard", utf8Chars(text));
            }
        }
        if (text) OPENSSL_cleanse(text, strlen(text)); // native (lane clipseal): no clipboard text left in freed memory
        free(text);
    }
    else if (a->action == XR_HOSTACT_COPY) {
        mlxr_hostfeat f = mlxr_clipboard_gate(&comp, true);
        if (f != MLXR_HOSTFEAT_OK) {
            snprintf(note, sizeof(note), "%s", mlxr_hostfeat_text(f));
        }
        else if (mlxr_server_set_clipboard(srv, a->text, &err) != MLXR_OK) {
            MLOG_W("host sheet: PC clipboard not set: %s", err.msg);
            snprintf(note, sizeof(note), "%s", clipboardWhy(&err));
        }
        else {
            MLOG_I("host sheet: %zu bytes sent to the PC clipboard", strlen(a->text));
            snprintf(note, sizeof(note), "Sent %d characters to the PC clipboard", utf8Chars(a->text));
        }
    }
    if (note[0]) xr_app_notice(note);
    mlxr_server_free(srv);
    if (a->text) OPENSSL_cleanse(a->text, strlen(a->text)); // native (lane clipseal)
    free(a->text);
    free(a);
    atomic_store(&g_hostActBusy, 0);
    return NULL;
}

// On the frame loop: the Host sheet's PC page asked for something. Must not block.
static void hostActionHook(void* user, int action, int arg, const char* text) {
    (void)user;
    presenceNoteActivity();
    if (action == XR_HOSTACT_CMD) {
        mlxr_computer comp;
        pthread_mutex_lock(&g_hostLinkLock);
        comp = g_hostLinkComp;
        pthread_mutex_unlock(&g_hostLinkLock);
        mlxr_hostfeat f = mlxr_server_cmd_gate(&comp, arg);
        char note[160];
        if (f != MLXR_HOSTFEAT_OK) {
            snprintf(note, sizeof(note), "%s", mlxr_hostfeat_text(f));
        }
        else if (stream_exec_server_cmd(arg)) {
            MLOG_I("host sheet: server command %d (%s) sent", arg, comp.server_cmds[arg]);
            snprintf(note, sizeof(note), "Sent \"%.60s\" to the PC", comp.server_cmds[arg]);
        }
        else {
            snprintf(note, sizeof(note), "The command could not be sent");
        }
        xr_app_notice(note);
        return;
    }
    if (action == XR_HOSTACT_TYPE) {
        // Native (1.6.0): what the Japanese layout composed, all of it as text: as keys its Latin letters would
        // go through an input method that is on at the PC
        if (text) vrkb_type_text(&g_vrkb, text, strlen(text));
        return;
    }
    if (action != XR_HOSTACT_PASTE && action != XR_HOSTACT_COPY) return;
    if (!stream_running()) {
        xr_app_notice("Not streaming");
        return;
    }
    int idle = 0;
    if (!atomic_compare_exchange_strong(&g_hostActBusy, &idle, 1)) {
        xr_app_notice("Still busy with the last request");
        return;
    }
    HostAct* a = calloc(1, sizeof(*a));
    pthread_t th;
    if (a) {
        a->action = action;
        a->text = action == XR_HOSTACT_COPY ? strdup(text ? text : "") : NULL;
    }
    if (!a || (action == XR_HOSTACT_COPY && !a->text) || pthread_create(&th, NULL, hostActThread, a) != 0) {
        if (a) free(a->text);
        free(a);
        atomic_store(&g_hostActBusy, 0);
        xr_app_notice("Could not start");
        return;
    }
    pthread_detach(th);
}

static Net g_net;

// Wake-on-LAN magic packet to the LAN broadcast address.
static void wake(const mlxr_host_record* h) {
    if (!h->has_mac) {
        MLOG_W("wake: no MAC stored for %s", h->name);
        return;
    }
    uint8_t pkt[102];
    memset(pkt, 0xff, 6);
    for (int i = 0; i < 16; i++) memcpy(pkt + 6 + i * 6, h->mac, 6);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    for (int port = 7; port <= 9; port += 2) {
        a.sin_port = htons((uint16_t)port);
        sendto(s, pkt, sizeof(pkt), 0, (struct sockaddr*)&a, sizeof(a));
    }
    close(s);
    MLOG_I("wake: magic packet sent to %s", h->name);
}

// Native (lane wave4c-usb): the nearest guess of the PC's address on an up USB cable (worked out from the
// interface's own address and prefix), 0 when there is no cable. The PC list's online check uses it, so a
// Frame with only the cable plugged in sees the PC.
static int usbPeerAddress(char* out, size_t cap) {
    mlxr_netifs t;
    mlxr_netifs_read(&t);
    for (int k = 0; k < t.n; k++) {
        const mlxr_netif* f = &t.v[k];
        uint32_t peer;
        if (!f->usb || !f->up || f->loopback) continue;
        if (mlxr_net_subnet_peers(f->addr, f->mask, &peer, 1) < 1) continue;
        struct in_addr ia = { .s_addr = htonl(peer) };
        return inet_ntop(AF_INET, &ia, out, (socklen_t)cap) != NULL;
    }
    return 0;
}

// Native (lane wave4c-usb): hot-plug. Called every MLXR_USB_WATCH_PERIOD_S seconds by the worker (menus
// and stream alike), and once more when a stream over the cable drops. Only logs; the stream's own drop
// path returns to the launcher, an automatic reconnect is a later item.
static void usbWatchTick(int streaming) {
    mlxr_netifs t;
    mlxr_netifs_read(&t);
    mlxr_usb_info u;
    mlxr_usb_event ev = mlxr_usb_watch_poll(&g_usbWatch, &t, &u);
    if (ev == MLXR_USB_EVENT_UP) MLOG_I("USB cable link up: %s", u.reason);
    else if (ev == MLXR_USB_EVENT_LOST)
        MLOG_W("USB cable link lost%s: %s", streaming && g_streamOnUsb ? " while streaming over it" : "", u.reason);
}

// Disconnect or Exit during a start, or (reconnect) since the drop of a running stream; or the app is quitting
static int startGone(int reconnect) {
    pthread_mutex_lock(&g_lock);
    int gone = launcher_start_given_up(&g_launch, reconnect) || atomic_load(&g_workerQuit);
    pthread_mutex_unlock(&g_lock);
    return gone;
}

// Native (1.6.0): the user left while the stream's connection is down: a try still asking for the PC, which takes seconds
// on one that is gone, is broken off (the worker's; a stop has g_linkDown at 0 again before it asks the PC to quit the app)
static bool leftWhileDown(void) { return atomic_load(&g_linkDown) && startGone(1); }

// Tries the stored address, then the extra ones; keeps the server on the first that answers as this PC.
static mlxr_server* connectHost(Net* n, int i, const char* override) {
    mlxr_host_record* rec = &n->hosts.v[i];
    char cands[8][128];
    int nc = 0;
    if (override) snprintf(cands[nc++], 128, "%s", override);
    if (rec->address[0]) snprintf(cands[nc++], 128, "%s", rec->address);
    char extra[256];
    snprintf(extra, sizeof(extra), "%s", rec->extra_addresses);
    char* save = NULL;
    for (char* t = strtok_r(extra, ",", &save); t && nc < 8; t = strtok_r(NULL, ",", &save))
        snprintf(cands[nc++], 128, "%s", t);
    // Native (lane wave4c-usb): last, the PC on the USB cable when one is up (it costs nothing without a cable)
    {
        char usb[128];
        int dup = 0;
        if (nc < 8 && usbPeerAddress(usb, sizeof(usb))) {
            for (int c = 0; c < nc; c++) dup |= !strcmp(cands[c], usb);
            if (!dup) snprintf(cands[nc++], 128, "%s", usb);
        }
    }
    char* pem = NULL;
    mlxr_error err = { 0 };
    if (mlxr_host_cert_load(n->dir, rec, &pem, &err) != MLXR_OK) {
        MLOG_W("%s is not paired here (%s): pair with mlxr-cli pair", rec->name, err.msg);
        return NULL;
    }
    for (int c = 0; c < nc && !leftWhileDown(); c++) {
        mlxr_server* s = mlxr_server_new(&n->id, cands[c], rec->http_port ? rec->http_port : MLXR_DEFAULT_HTTP_PORT);
        mlxr_server_set_stop(s, leftWhileDown);
        mlxr_server_set_https_port(s, rec->https_port ? rec->https_port : MLXR_DEFAULT_HTTPS_PORT);
        mlxr_server_set_pinned_cert(s, pem, &err);
        mlxr_computer got;
        if (mlxr_server_get_info(s, true, &got, NULL, &err) == MLXR_OK) {
            // The probe's check too: a PC with another certificate still answers, unpaired, over plain HTTP
            if (mlxr_uuid_other_pc(rec->uuid, got.uuid)) {
                MLOG_W("host %s: %s answers as another PC (%s)", rec->name, cands[c], got.uuid);
                mlxr_server_free(s);
                continue;
            }
            n->comp[i] = got;
            MLOG_I("host %s answers at %s: %s, app version %s, codecs 0x%x, %s, current game %d", rec->name,
                   cands[c], n->comp[i].state, n->comp[i].app_version, n->comp[i].server_codec_mode_support,
                   n->comp[i].paired ? "paired" : "NOT paired", n->comp[i].current_game);
            snprintf(n->address[i], sizeof(n->address[i]), "%s", cands[c]);
            free(pem);
            if (n->srv[i]) mlxr_server_free(n->srv[i]);
            n->srv[i] = s;
            return s;
        }
        MLOG_W("host %s not reachable at %s: %s", rec->name, cands[c], err.msg);
        mlxr_server_free(s);
    }
    free(pem);
    return NULL;
}

// ---- the network path: Wi-Fi or the Steam Frame Wireless Adapter (backend/netpath.h) ----
static int64_t g_choiceAt[LAUNCH_MAX_PCS];

static int64_t monoSeconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

// Every direct address that answered as this PC (and serverinfo's LocalIP) goes into hosts.ini, so the
// next choice has every path from the start even when the flat launcher only knew one. Native (lane
// vpn-fallback): the rule is mlxr_net_learn_addresses (no VPN, loopback or USB cable addresses; nothing removed)
static void rememberAddresses(Net* n, int i, const mlxr_net_plan* plan, const mlxr_computer* comp) {
    mlxr_host_record* rec = &n->hosts.v[i];
    char list[sizeof(rec->extra_addresses)], learned[sizeof(rec->extra_addresses)];
    snprintf(list, sizeof(list), "%s", rec->extra_addresses);
    if (mlxr_net_learn_addresses(plan, rec->address, comp->local_ip, list, sizeof(list), learned, sizeof(learned)) > 0) {
        MLOG_I("network path: learned address %s of %s", learned, rec->name);
        snprintf(rec->extra_addresses, sizeof(rec->extra_addresses), "%s", list);
        mlxr_error err = { 0 };
        if (mlxr_hosts_save(n->dir, &n->hosts, &err) != MLXR_OK) MLOG_W("hosts.ini not saved: %s", err.msg);
    }
}

// Gathers every known address of the PC (hosts.ini, the one named on the command line), probes
// them and connects to the chosen one; keeps the server on it for the whole session. If the
// probe finds nothing it falls back to connectHost's sequential try.
static mlxr_server* connectChosen(Net* n, int i, const char* override) {
    mlxr_host_record* rec = &n->hosts.v[i];
    static const char* const names[] = { "auto", "home", "adapter", "usb" };
    int cfg = g_settings.network_path;
    const char *source = NULL, *warn = NULL;
    mlxr_net_pref pref = mlxr_net_pref_resolve(g_args.network, getenv("MLXR_NETWORK"),
                                               cfg >= 0 && cfg < 4 ? names[cfg] : NULL, &source, &warn);
    if (warn) MLOG_W("network: %s", warn);
    mlxr_net_plan* plan = calloc(1, sizeof(*plan));
    if (!plan) return connectHost(n, i, override);
    mlxr_net_plan_init(plan, pref, source, rec->http_port, rec->uuid, n->id.unique_id);
    snprintf(plan->history_dir, sizeof(plan->history_dir), "%s", n->dir); // Native (lane netpath-quality)
    plan->bitrate_kbps = g_args.bitrate > 0 ? g_args.bitrate : settings_bitrate_kbps(&g_settings);
    plan->vpn_only_away = g_settings.vpn_only_away != 0; // Native (lane vpn-fallback)
    snprintf(plan->hostname, sizeof(plan->hostname), "%s", rec->name);
    if (rec->has_mac) {
        memcpy(plan->mac, rec->mac, 6);
        plan->has_mac = true;
    }
    if (override) mlxr_net_plan_add_src(plan, override, 0, "launcher");
    mlxr_net_plan_add_record(plan, rec->address, rec->extra_addresses);
    plan->stop = leftWhileDown;
    mlxr_server* s = NULL;
    int pick = mlxr_net_select(plan, NULL);
    // Native (lane adapter-detect): the adapter was asked for, none is there, Wi-Fi is used (the toast
    // g_netToast below says so in the headset)
    if (plan->adapter_absent_fallback) MLOG_W("network path: %s", plan->toast);
    // Native (lane wave4c-usb): the same for the cable, and the 10 s rescan's idea of "streaming over it"
    if (plan->usb_absent_fallback) MLOG_W("network path: %s", plan->toast);
    g_streamOnUsb = pick >= 0 && plan->chosen_path == MLXR_PATH_USB;
    if (g_streamOnUsb) { // the watch knows the cable is there, so pulling it out is an edge even before the next scan
        g_usbWatch.known = g_usbWatch.present = true;
        snprintf(g_usbWatch.ifname, sizeof(g_usbWatch.ifname), "%s", plan->c[pick].ifname);
    }
    if (pick >= 0) {
        char* pem = NULL;
        mlxr_error err = { 0 };
        if (mlxr_host_cert_load(n->dir, rec, &pem, &err) == MLXR_OK) {
            const char* addr = plan->c[pick].address;
            uint16_t port = plan->c[pick].port ? plan->c[pick].port : plan->default_port;
            s = mlxr_server_new(&n->id, addr, port);
            mlxr_server_set_stop(s, leftWhileDown);
            mlxr_server_set_https_port(s, rec->https_port ? rec->https_port : MLXR_DEFAULT_HTTPS_PORT);
            mlxr_server_set_pinned_cert(s, pem, &err);
            if (mlxr_server_get_info(s, true, &n->comp[i], NULL, &err) == MLXR_OK) {
                MLOG_I("host %s answers at %s (network path %s): %s, app version %s, codecs 0x%x, %s, current game %d",
                       rec->name, addr, plan->chosen_desc, n->comp[i].state, n->comp[i].app_version,
                       n->comp[i].server_codec_mode_support, n->comp[i].paired ? "paired" : "NOT paired",
                       n->comp[i].current_game);
                snprintf(n->address[i], sizeof(n->address[i]), "%s", addr);
                rememberAddresses(n, i, plan, &n->comp[i]);
                if (n->srv[i]) mlxr_server_free(n->srv[i]);
                n->srv[i] = s;
                g_choiceAt[i] = monoSeconds();
                pthread_mutex_lock(&g_netLock);
                snprintf(g_netSummary, sizeof(g_netSummary), "%s rtt %.1f ms", plan->summary, plan->c[pick].median_ms);
                snprintf(g_netToast, sizeof(g_netToast), "%s", plan->fell_back ? plan->toast
                                                                : pref == MLXR_NET_AUTO ? plan->connected : "");
                pthread_mutex_unlock(&g_netLock);
            }
            else {
                MLOG_W("host %s chosen at %s but serverinfo over HTTPS failed: %s; trying the addresses in turn", rec->name,
                       addr, err.msg);
                mlxr_server_free(s);
                s = NULL;
            }
            free(pem);
        }
    }
    free(plan);
    return s ? s : connectHost(n, i, override);
}

static int hasCert(Net* n, int i) {
    char* pem = NULL;
    mlxr_error err = { 0 };
    int ok = mlxr_host_cert_load(n->dir, &n->hosts.v[i], &pem, &err) == MLXR_OK;
    free(pem);
    return ok;
}

static void loadHosts(Net* n) {
    mlxr_error err = { 0 };
    mlxr_hosts_load(n->dir, &n->hosts, &err);
    LaunchPc pcs[LAUNCH_MAX_PCS];
    int count = (int)n->hosts.n < LAUNCH_MAX_PCS ? (int)n->hosts.n : LAUNCH_MAX_PCS;
    for (int i = 0; i < count; i++) {
        memset(&pcs[i], 0, sizeof(pcs[i]));
        snprintf(pcs[i].name, sizeof(pcs[i].name), "%s", n->hosts.v[i].name);
        pcs[i].online = UI_PC_REFRESHING;
        pcs[i].paired = hasCert(n, i);
        pcs[i].canWake = n->hosts.v[i].has_mac;
    }
    pthread_mutex_lock(&g_lock);
    launcher_hosts(&g_launch, pcs, count);
    pthread_mutex_unlock(&g_lock);
    MLOG_I("launcher: %d computers in hosts.ini", count);
}

static void refreshPcs(Net* n) {
    int count = (int)n->hosts.n < LAUNCH_MAX_PCS ? (int)n->hosts.n : LAUNCH_MAX_PCS;
    for (int i = 0; i < count && !atomic_load(&g_workerQuit); i++) {
        mlxr_server* s = hasCert(n, i) ? connectHost(n, i, NULL) : NULL;
        pthread_mutex_lock(&g_lock);
        launcher_pc_status(&g_launch, i, s ? UI_PC_ONLINE : UI_PC_OFFLINE, hasCert(n, i) && (!s || n->comp[i].paired),
                           s ? n->comp[i].current_game : 0);
        pthread_mutex_unlock(&g_lock);
    }
}

static int fetchApps(Net* n, int pc, LaunchApp* out, int cap) {
    if (pc < 0 || pc >= (int)n->hosts.n) return -1;
    mlxr_server* s = n->srv[pc] ? n->srv[pc] : connectHost(n, pc, NULL);
    mlxr_app* apps = NULL;
    size_t na = 0;
    mlxr_error err = { 0 };
    if (!s || mlxr_server_get_apps(s, &apps, &na, &err) != MLXR_OK) {
        // The server may have gone stale: connect again once
        s = connectHost(n, pc, NULL);
        if (!s || mlxr_server_get_apps(s, &apps, &na, &err) != MLXR_OK) {
            MLOG_W("app list of %s: %s", n->hosts.v[pc].name, err.msg);
            return -1;
        }
    }
    int count = (int)na < cap ? (int)na : cap;
    for (int i = 0; i < count; i++) {
        snprintf(out[i].name, sizeof(out[i].name), "%s", apps[i].name ? apps[i].name : "");
        out[i].id = apps[i].id;
    }
    mlxr_apps_free(apps, na);
    // The host's current game, for the Running pill
    mlxr_computer c;
    if (mlxr_server_get_info(s, true, &c, NULL, &err) == MLXR_OK) n->comp[pc] = c;
    MLOG_I("app list of %s: %d apps, current game %d", n->hosts.v[pc].name, count, n->comp[pc].current_game);
    return count;
}

typedef struct StreamJob {
    STREAM_CONFIGURATION cfg;
    AUDIO_RENDERER_CALLBACKS audio;
    MlxrOpusOutConfig audioCfg; // read by the audio init callback; lives as long as the job
    SERVER_INFORMATION si;
} StreamJob;
static StreamJob g_job;

// Native (lane wave3-session): a refusal a retry will not change: the host does not know this client
// (pairing, the certificate), or another client owns the session
static int refusalIsFinal(const mlxr_error* err) {
    switch (err->code) {
    case MLXR_E_NOT_PAIRED:
    case MLXR_E_TLS:
    case MLXR_E_PIN_WRONG:
    case MLXR_E_PAIR_BUSY:
    case MLXR_E_PAIR_FAILED:
    case MLXR_E_MITM:
    case MLXR_E_BUSY_OTHER:
        return 1;
    case MLXR_E_HTTP:
        return err->status == 401 || err->status == 403;
    default:
        return 0;
    }
}

// Native (1.3.4): the stream's PC and app as known, for the failover's hold and the notices
static void hostAppStart(Net* n, int pc, int appId) {
    g_hostKnown = pc >= 0 && pc < (int)n->hosts.n ? mlxr_hostapp_load(n->dir, n->hosts.v[pc].uuid, appId) : MLXR_HOSTAPP_UNKNOWN;
    mlxr_failover_set_may_leave(mlxr_hostapp_failover_answer(g_hostKnown));
    char k[24];
    if (g_hostKnown != MLXR_HOSTAPP_UNKNOWN)
        MLOG_I("host app: %s app %d after the client left before (host-apps.ini): %s%s", n->hosts.v[pc].name, appId,
               mlxr_hostapp_known_name(g_hostKnown, k, sizeof k),
               mlxr_hostapp_may_leave(g_hostKnown, MLXR_HOSTAPP_WHY_FAILOVER) ? "" : ": the network failover will not switch links");
}

// Native (1.3.4): what a look after the client left found, learnt (when it counts) and kept. stream: the look is
// at the running stream's PC and app (a reconnect's resume), whose failover answer follows.
static void hostAppLearn(Net* n, int pc, int appId, mlxr_hostapp_why why, int64_t sinceMs, mlxr_hostapp_outcome o, int stream) {
    if (pc < 0 || pc >= (int)n->hosts.n || appId <= 0) return;
    mlxr_hostapp_outcome c = mlxr_hostapp_counted(why, sinceMs, o);
    int before = mlxr_hostapp_load(n->dir, n->hosts.v[pc].uuid, appId);
    int k = mlxr_hostapp_learn(before, c);
    static const char* const SAID[] = { "the app still runs", "no app runs any more", "another app runs now", "could not tell" };
    char kn[24];
    MLOG_I("host app: %lld ms after %s, %s on %s (app %d)%s: %s", (long long)sinceMs, mlxr_hostapp_why_name(why), SAID[o],
           n->hosts.v[pc].name, appId, c == o || o == MLXR_HOSTAPP_UNSURE ? "" : " (does not count)",
           mlxr_hostapp_known_name(k, kn, sizeof kn));
    if (k != before && mlxr_hostapp_save(n->dir, n->hosts.v[pc].uuid, appId, k) != 0)
        MLOG_W("host app: could not write host-apps.ini");
    if (stream) {
        g_hostKnown = k;
        mlxr_failover_set_may_leave(mlxr_hostapp_failover_answer(k));
    }
}

// Native (1.3.4): an early sighting of the app running, to count if the stream is still up later
static void hostAppKeptLater(int pc, int appId, mlxr_hostapp_why why, int64_t leftMs, mlxr_hostapp_outcome o) {
    if (!mlxr_hostapp_confirm_later(why, monoMs() - leftMs, o)) return;
    g_hostKept.pc = pc;
    g_hostKept.app = appId;
    g_hostKept.why = why;
    g_hostKept.atMs = leftMs;
    MLOG_I("host app: the app still runs; it counts if the stream is still up %d s after the client left",
           MLXR_HOSTAPP_KEPT_AFTER_MS / 1000);
}

// Native (1.3.4): a reconnect's resume
static void hostAppOutcome(Net* n, int pc, int appId, mlxr_hostapp_outcome o) {
    hostAppKeptLater(pc, appId, g_leaveWhy, g_leftMs, o);
    hostAppLearn(n, pc, appId, g_leaveWhy, monoMs() - g_leftMs, o, 1);
    if (mlxr_hostapp_notice_after(g_leaveWhy, o) == MLXR_HOSTAPP_NOTICE_ENDED) g_endedSay = 1;
}

// Native (1.3.4): /serverinfo's currentgame for a PC (-1 not read), for the look after the timers' and the
// user's disconnects. A launch of that app before then looks with the launch's own read.
static void hostAppLookAt(Net* n, int pc, int appId, int currentGame) {
    if (g_hostLook.pc < 0) return;
    if (g_hostLook.pc == pc && g_hostLook.app == appId) {
        mlxr_hostapp_outcome o = mlxr_hostapp_outcome_seen(appId, currentGame);
        hostAppKeptLater(pc, appId, g_hostLook.why, g_hostLook.atMs, o);
        hostAppLearn(n, pc, appId, g_hostLook.why, monoMs() - g_hostLook.atMs, o, 0);
    }
    g_hostLook.pc = -1;
}

// Native (lane vrrate): an app's name in the launcher's list, for the log ("" when not listed)
static const char* vrRateAppName(int appId) {
    static char name[96];
    name[0] = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_launch.appCount; i++)
        if (g_launch.apps[i].id == appId) snprintf(name, sizeof(name), "%s", g_launch.apps[i].name);
    pthread_mutex_unlock(&g_lock);
    return name;
}

// Disconnect or Exit before the PC is asked for the app: its stop is queued. Or the app is quitting
// reconnect: the same during a try after a drop (launchStream's)
static int startCancelled(int reconnect) {
    int gone = startGone(reconnect);
    if (gone) MLOG_I("%s", reconnect ? "reconnect: stopped by the user during the try"
                                     : "the start was cancelled before the app was asked for: not starting it");
    return gone;
}

// reconnect: the same app again after a drop (stream/reconnect.h): the host's running session is resumed
// and never launched anew, the net toast stays quiet, and a refusal sets g_rcFatal
// 0 the stream is up, -1 it failed, 1 the user left meanwhile (the queued stop does the rest)
static int launchStream(Net* n, int pc, int appId, int quitFirst, int reconnect) {
    atomic_store(&g_sleptAtLaunch, mlxr_crash_slept_seconds());
    mlxr_error err = { 0 };
    // The network path is chosen when the stream starts (and held for the stream); a choice made a
    // moment ago, by --host's connect, stands
    int fresh = n->srv[pc] && monoSeconds() - g_choiceAt[pc] < 30;
    mlxr_server* s = fresh ? n->srv[pc] : connectChosen(n, pc, NULL);
    if (!s || mlxr_server_get_info(s, true, &n->comp[pc], NULL, &err) != MLXR_OK) {
        if (reconnect && startCancelled(1)) return 1;
        // Native (1.6.0): a try of the longer reconnect asks a PC that is gone once: the next one is not far
        s = !s && reconnect && g_rc.longer && mlxr_reconnect_active(&g_rc) ? NULL : connectChosen(n, pc, NULL);
        if (!s) {
            setLastError("The host stopped answering before the stream could start");
            if (reconnect) hostAppOutcome(n, pc, appId, MLXR_HOSTAPP_UNSURE);
            return -1;
        }
    }
    mlxr_computer* comp = &n->comp[pc];
    if (!reconnect) hostAppLookAt(n, pc, appId, comp->current_game); // native (1.3.4)
    if (reconnect && comp->current_game != appId) {
        hostAppOutcome(n, pc, appId, mlxr_hostapp_outcome_of(appId, comp->current_game, 0, NULL)); // native (1.3.4)
        // The app ended on the PC while the link was down (or another one runs): resuming would start it anew
        MLOG_W("reconnect: the host's current app is %d, not %d: not starting it again", comp->current_game, appId);
        // Native (lane vrrate): which PCs and apps end the app on a disconnect, from the restart at VR's rate
        if (g_leaveWhy == MLXR_HOSTAPP_WHY_RATE)
            MLOG_W("vr rate: after the restart at VR's rate %s reports %s (current game %d, app %d \"%s\"): this PC "
                   "ends the app when its client leaves (Apollo/Vibepollo Terminate on Pause, or the like); the next "
                   "switch to VR does not restart there", n->hosts.v[pc].name,
                   comp->current_game == 0 ? "no app running" : "another app running", comp->current_game, appId,
                   vrRateAppName(appId));
        setLastError("The app is no longer running on the host");
        g_rcFatal = 1;
        return -1;
    }
    g_rcAnswered = 1;
    mlxr_launch_params lp;
    mlxr_launch_params_init_ll(&lp);
    int w = 0, h = 0, fps = 0;
    settings_resolution(&g_settings, &w, &h);
    fps = settings_fps_value(&g_settings);
    if (g_args.mode && mlxr_parse_mode(g_args.mode, &w, &h, &fps) != MLXR_OK) {
        MLOG_W("bad --mode %s, using config.ini's", g_args.mode);
        settings_resolution(&g_settings, &w, &h);
    }
    // Never ask the host for more than the headset shows: the rate SteamVR runs the display at
    // (72, 90, 120 or 144), 144 at most. A higher Moonlight setting or --mode is clamped, here and
    // for the stream. Native (lane refresh): the ceiling was 90. SteamVR reports the rate about a
    // second after the session starts, before a stream normally begins; a launch that comes
    // sooner waits for it up to 3 s, and without it the cap is 90 (fps_cap.h). In Flat nothing reports a
    // rate, so neither wait below is made; a switch to VR settles its rate then (rateRematch).
    int displayHz = xrReportedDisplayHz();
    for (int i = 0; displayHz <= 0 && i < 30 && !atomic_load(&g_fvFlat) && !atomic_load(&g_workerQuit); i++) {
        struct timespec ts = { 0, 100000000L };
        nanosleep(&ts, NULL);
        displayHz = xrReportedDisplayHz();
    }
    // Native (lane rate-match): SteamVR's XR_FB_display_refresh_rate can stay on a stale rate for a whole
    // session (90 with the display on 144). A rate measured from the frame timing is the truth; before one
    // is, xrWaitFrame's own period (the session's first frames come a moment after this point, waited for
    // up to 1.5 s) stands in where it is higher, and rateRematch says when the stream is off the measured rate.
    int steadyHz = xrSteadyDisplayHz(), fromPace = 0;
    if (steadyHz > 0) {
        if (steadyHz != displayHz)
            MLOG_I("display rate: %d Hz measured from the frame timing, SteamVR reports %d", steadyHz, displayHz);
        displayHz = steadyHz;
    }
    else {
        int pacedHz = xrPacedDisplayHz();
        for (int i = 0; pacedHz <= 0 && i < 15 && !atomic_load(&g_fvFlat) && !atomic_load(&g_workerQuit); i++) {
            struct timespec ts = { 0, 100000000L };
            nanosleep(&ts, NULL);
            pacedHz = xrPacedDisplayHz();
        }
        // Native (1.3.3 final): only above SteamVR's word. A slower pace is SteamVR running the app at half rate
        // while its first frames are late (a room loading), not the display: 72 there streamed 72 fps on a 144 Hz
        // headset (headset check 2026-11-14 14:15:54, 14:17:19).
        if (pacedHz >= MLXR_FPS_CAP_FLOOR && pacedHz > displayHz + 3) {
            MLOG_I("display rate: xrWaitFrame paces at %d Hz, SteamVR reports %d; the stream starts at the paced "
                   "rate until the frame timing has been measured", pacedHz, displayHz);
            displayHz = pacedHz;
            fromPace = 1;
        }
        // Native (1.6.0): 72 under a reported 90 is neither's half: the display is on the rate the launcher set for
        // the app, its first frames late. Capped at the 90, the stream had to be started again.
        else if (!g_args.fpsMatch && rateSetHolds((float)displayHz, (float)pacedHz, mlxr_fps_clamp(fps, 0))) {
            MLOG_I("display rate: xrWaitFrame paces at %d Hz, SteamVR reports a stale %d; the display is taken as on "
                   "the %d Hz set for the app", pacedHz, displayHz, mlxr_fps_clamp(fps, 0));
            displayHz = mlxr_fps_clamp(fps, 0);
            fromPace = 1;
        }
    }
    // Native (1.6.0): in Flat nothing reports the headset's rate: a rate picked is asked for as it is, and Match headset
    // takes the window's, once it is open and has kept to one (fps_cap.h's mlxr_window_rate_step)
    int fromWindow = 0;
    if (displayHz <= 0 && atomic_load(&g_fvFlat)) {
        MlxrWindowRate wr = { 0 };
        while (!mlxr_window_rate_step(&wr, g_args.fpsMatch, flatwin_reported_hz()) && atomic_load(&g_fvFlat) &&
               !atomic_load(&g_workerQuit)) {
            struct timespec ts = { 0, MLXR_WINDOW_RATE_POLL_MS * 1000000L };
            nanosleep(&ts, NULL);
        }
        displayHz = mlxr_fps_flat_display(displayHz, wr.hz, g_args.fpsMatch);
        fromWindow = 1;
    }
    int fpsCap = mlxr_fps_cap_for_display(displayHz);
    int wantFps = fps; // Native (lane rate-match): before the cap, for a restart once the real rate is known
    if (fps > fpsCap) {
        MLOG_W("requested %d fps is above the headset's %d (display %s): asking the host for %d fps",
               fps, fpsCap,
               displayHz <= 0                              ? "rate unknown"
               : fromWindow && g_args.fpsMatch            ? "rate the flat window reports"
               : fromWindow                               ? "not reported in Flat: the ceiling"
               : xrDisplayHzMeasured() || steadyHz > 0    ? "rate measured from the frame timing"
               : fromPace                                 ? "rate xrWaitFrame paces at"
                                                          : "rate reported by SteamVR; SteamVR's per-app setting picks it",
               fpsCap);
        fps = fpsCap;
    }
    // Native (lane artemis-settings): "Match headset" asks the host for the display's own rate
    if (g_args.fpsMatch) {
        fps = mlxr_fps_for_request(fps, displayHz, 1);
        MLOG_I("frame rate matches the headset: %d fps (display %s)", fps,
               displayHz <= 0 && fromWindow            ? "rate unknown, the flat window gave none"
               : displayHz <= 0                        ? "rate unknown, 90 until SteamVR reports it"
               : fromWindow                            ? "rate the flat window reports"
               : xrDisplayHzMeasured() || steadyHz > 0 ? "rate measured from the frame timing"
               : fromPace                              ? "rate xrWaitFrame paces at"
                                                       : "rate reported by SteamVR");
    }
    lp.width = w;
    lp.height = h;
    lp.fps = fps;
    lp.max_fps = fpsCap;
    lp.audio_configuration = g_args.audio == 2 ? MLXR_AUDIO_71 : g_args.audio == 1 ? MLXR_AUDIO_51 : MLXR_AUDIO_STEREO;
    lp.is_gfe = comp->is_nvidia;
    // Native (lane artemis-settings): host options and Apollo's launch extensions (Artemis NvHTTP.launchApp)
    lp.sops = !g_args.noSops;
    lp.local_audio = g_args.localAudio != 0;
    lp.virtual_display = g_args.virtualDisplay != 0;
    lp.scale_factor = g_args.scaleFactor;
    if (g_args.refreshX1000 > 0) {
        // the headset's cap (lane hz-cap) holds for a custom rate too
        lp.fps_x1000 = g_args.refreshX1000 > fpsCap * 1000 ? fpsCap * 1000 : g_args.refreshX1000;
        lp.fps = (lp.fps_x1000 + 500) / 1000;
    }
    if ((lp.virtual_display || lp.scale_factor || lp.fps_x1000 % 1000) && !mlxr_computer_is_apollo(comp))
        MLOG_W("Apollo options asked (virtual display %d, scale %d%%, rate %d/1000) but %s does not report Apollo's "
               "fields; sent anyway (other hosts ignore them)", lp.virtual_display, lp.scale_factor, lp.fps_x1000,
               n->hosts.v[pc].name);
    else if (lp.virtual_display && !comp->vdisplay_ready)
        MLOG_W("virtual display asked but %s reports its virtual display driver not ready", n->hosts.v[pc].name);
    // Native (lane hdr10): 10-bit asked for (the settings or MLXR_TEN_BIT, the GPU's check passed, hardware decoding,
    // no 10-bit failure this run); HDR also asks the PC to turn its display's HDR on (hdrMode), only when the PC can
    // send 10-bit and the codec is not forced to H.264
    static const TenBitGpu tenBitGpu = { mlxr_vkimp_ten_bit_wait, mlxr_vkimp_ten_bit_ready, mlxr_vkimp_ten_bit_has_failed };
    int pcHas10 = (comp->server_codec_mode_support & SCM_MASK_10BIT) != 0;
    int can10 = pcHas10 && !(g_args.h264Only || g_settings.codec == 3);
    int tenBitMode = tenBitAtLaunch(&tenBitGpu, g_settings.ten_bit, g_settings.hdr, getenv("MLXR_TEN_BIT"),
                                    g_args.swDecode, can10, &g_workerQuit);
    lp.hdr = tenBitMode == 2 && can10;
    if (g_settings.ten_bit || g_settings.hdr || getenv("MLXR_TEN_BIT"))
        MLOG_I("stream: 10-bit %s (settings %d/%d, GPU %s%s, %s decoding, the PC %s 10-bit)%s",
               tenBitMode ? "asked for" : "not asked for", g_settings.ten_bit, g_settings.hdr,
               mlxr_vkimp_ten_bit_ready() ? "ready" : "not ready",
               mlxr_vkimp_ten_bit_has_failed() ? ", failed earlier this run" : "", g_args.swDecode ? "software" : "hardware",
               pcHas10 ? "lists" : "does not list", lp.hdr ? "; HDR asked for (hdrMode=1)" : "");
    if (startCancelled(reconnect)) return 1; // while the waits above ran
    if (quitFirst && comp->current_game != 0 && comp->current_game != appId) {
        MLOG_I("ending app %d on %s before starting %d", comp->current_game, n->hosts.v[pc].name, appId);
        mlxr_server_quit_app(s, &err);
        mlxr_server_get_info(s, true, comp, NULL, &err);
        if (startCancelled(reconnect)) return 1; // the PC can take seconds to end it
    }
    free(n->rtsp);
    n->rtsp = NULL;
    if (mlxr_server_launch_or_resume(s, comp, appId, &lp, &n->rtsp, &err) != MLXR_OK) {
        MLOG_E("launch: %s", err.msg);
        if (reconnect && refusalIsFinal(&err)) g_rcFatal = 1;
        if (reconnect) {
            // Native (1.3.4): Apollo's and Vibepollo's /resume with the app ended says 503 "No running app to resume"
            // (err.msg carries the host's status_message; another 503 is the stream limit, tried again)
            mlxr_hostapp_outcome o = mlxr_hostapp_outcome_of(appId, comp->current_game, err.code == MLXR_E_HTTP ? err.status : 0,
                                                             err.code == MLXR_E_HTTP ? err.msg : NULL);
            hostAppOutcome(n, pc, appId, o);
            if (o == MLXR_HOSTAPP_ENDED) g_rcFatal = 1;   // nothing to resume: the next try would launch it anew
        }
        char why[200];
        snprintf(why, sizeof(why), "The host refused to start the stream: %s", err.msg);
        setLastError(why);
        return -1;
    }
    MLOG_I("%s app %d on %s, rtsp %s", comp->current_game ? "resumed" : "launched", appId, n->hosts.v[pc].name,
           n->rtsp ? n->rtsp : "(none)");
    if (reconnect) hostAppOutcome(n, pc, appId, MLXR_HOSTAPP_RESUMED); // native (1.3.4)
    {
        // The PC and app this stream is of, which the Screen tab keys the layout it remembers by
        char appName[96] = "";
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < g_launch.appCount; i++) {
            if (g_launch.apps[i].id == appId) {
                snprintf(appName, sizeof(appName), "%s", g_launch.apps[i].name);
                break;
            }
        }
        pthread_mutex_unlock(&g_lock);
        xrSetStreamIdentity(n->hosts.v[pc].name, appName);
        // Native (lane sbs-ipd): a tag such as [SBS] in the name starts the stream in 3D from the PC's own pair,
        // unless the flat launcher says its settings profile has the 3D source. A reconnect is the same stream.
        const char* from = getenv("MLXR_3D_SOURCE_FROM");
        if (!reconnect) xrStream3dStart(&g_settings, appName, g_args.exitToCaller && from && !strcmp(from, "profile"));
    }
    memset(&g_job, 0, sizeof(g_job));
    mlxr_fill_server_info(&g_job.si, n->address[pc], comp, n->rtsp);
    StreamHost host = { g_job.si.address, g_job.si.serverInfoAppVersion, g_job.si.serverInfoGfeVersion,
                        g_job.si.rtspSessionUrl, g_job.si.serverCodecModeSupport };
    mlxr_fill_stream_config(&g_job.cfg, &lp);
    // Native (lane wave4b-abr, flat-input): the network path's own bitrate, else --bitrate, else [stream] bitrate_kbps,
    // else the default; logged with where it came from, which the stream's start line repeats
    char bitrateWhy[128];
    g_job.cfg.bitrate = xrStreamBitrate(&g_settings, mlxr_net_kind_for_address(n->address[pc]), g_args.bitrate, w, h, fps,
                                        bitrateWhy, sizeof(bitrateWhy));
    // Native (lane streaming-160): a lowered rate holds through this stream's reconnects, whatever path they take; a
    // stream the user starts is at the normal rate again. Nothing is saved.
    if (!reconnect) g_loweredKbps = g_lowerAsked = 0;
    if (mlxr_lower_apply(g_job.cfg.bitrate, g_loweredKbps) != g_job.cfg.bitrate) {
        g_job.cfg.bitrate = g_loweredKbps;
        snprintf(bitrateWhy, sizeof(bitrateWhy), "lowered after a failed reconnect");
    }
    stream_set_bitrate_source(bitrateWhy);
    stream_set_bitrate_lowered(g_loweredKbps > 0 && g_job.cfg.bitrate == g_loweredKbps);
    g_job.cfg.packetSize = 1392;
    g_job.cfg.streamingRemotely = STREAM_CFG_AUTO;
    if (g_args.packetSize > 0) {
        // Moonlight's custom packet size: it also means "treat the host as local"
        g_job.cfg.packetSize = g_args.packetSize;
        g_job.cfg.streamingRemotely = STREAM_CFG_LOCAL;
    }
    int h264Only = g_args.h264Only || g_settings.codec == 3;
    int hevcOnly = g_args.hevcOnly || g_settings.codec == 2;
    // Native (lane av1): AV1 (8-bit main) is offered when the codec is not forced to HEVC or H.264, software
    // decoding is off (the bundled FFmpeg has no AV1 decoder) and the headset's decoder lists AV1 (SteamOS 0.5.10+)
    int hwAv1 = !g_args.swDecode && mlxr_vdec_supports(MLXR_CODEC_AV1);
    g_job.cfg.supportedVideoFormats = stream_offer_formats(g_settings.codec, g_args.h264Only, g_args.hevcOnly, g_args.swDecode, hwAv1);
    g_job.cfg.supportedVideoFormats = stream_offer_ten_bit(g_job.cfg.supportedVideoFormats, tenBitMode); // native (lane hdr10)
    int av1Offer = (g_job.cfg.supportedVideoFormats & VIDEO_FORMAT_MASK_AV1) != 0;
    if (!h264Only && !hevcOnly && !av1Offer)
        MLOG_I("stream: AV1 not offered (%s)", g_args.swDecode ? "software decoding" : "the headset's decoder has no AV1");
    // Native (lane artemis-settings): a custom (Apollo) rate stays under the same cap
    g_job.cfg.clientRefreshRateX100 = lp.fps_x1000 > 0 ? lp.fps_x1000 / 10 : mlxr_launch_fps(&lp) * 100;
    g_job.cfg.colorSpace = COLORSPACE_REC_709;
    // Native (lane artemis-settings): Artemis's "Force full range video"; the hardware path converts in the range
    // asked for (XrAppConfig.videoFullRange, and hwColour in 10-bit), the software shader is limited range only
    g_job.cfg.colorRange = g_args.fullRange && !g_args.swDecode ? COLOR_RANGE_FULL : COLOR_RANGE_LIMITED;
    g_job.cfg.encryptionFlags = ENCFLG_ALL;
    mlxr_opus_out_callbacks(&g_job.audio);
    mlxr_opus_out_config_default(&g_job.audioCfg);
    g_job.audioCfg.hrtfDir = access("assets/hrtf/kemar", R_OK) == 0 ? "assets/hrtf/kemar"
                                                                     : MLXR_SOURCE_ASSETS "/hrtf/kemar";
    g_job.audioCfg.surround = g_settings.virtual_surround != 0;
    stream_set_mic_enabled(g_settings.microphone != 0);
    stream_set_hw_decode(!g_args.swDecode);
    n->streamPc = pc;
    n->streamApp = appId;
    MLOG_I("stream: %dx%d %d fps, %d kbps, %s", w, h, fps, g_job.cfg.bitrate, h264Only ? "H.264" : av1Offer ? "H.264/HEVC/AV1" : "H.264/HEVC");
    // Native (lane aspect-ratio): what the lists grey out, said in the log when a Custom size or --mode asks for it
    int sizeLimit = settings_resolution_limit(w, h, h264Only);
    if (sizeLimit == SETTINGS_SIZE_H264_WIDTH)
        MLOG_W("stream: %dx%d is wider than H.264's %d; the PC may refuse it or stream it smaller", w, h, MLXR_H264_MAX_WIDTH);
    else if (sizeLimit == SETTINGS_SIZE_DECODER)
        MLOG_W("stream: %dx%d is past the Frame decoder's %dx%d", w, h, MLXR_DECODE_MAX_WIDTH, MLXR_DECODE_MAX_HEIGHT);
    // Native (lane artemis-settings)
    MLOG_I("stream options: sops %d, audio on PC %d, %s range, virtual display %d, scale factor %d, rate x1000 %d%s",
           lp.sops, lp.local_audio, g_job.cfg.colorRange == COLOR_RANGE_FULL ? "full" : "limited", lp.virtual_display,
           lp.scale_factor, lp.fps_x1000, mlxr_computer_is_apollo(comp) ? " (Apollo host)" : "");
    if (reconnect && startCancelled(1)) return 1; // native (1.6.0): the PC can take seconds to resume it
    gamepadsSetFlipFaceButtons(g_settings.flip_face_buttons);
    // Native (lane wave1-net): Wi-Fi power save read, and turned off if the user may; rmem_max and the kernel's
    // UDP receive-buffer overflow counter at the start (the latency line reports the change per window)
    mlxr_wifi_ps_begin(&g_psGuard, n->address[pc]);
    mlxr_hotspot_begin(&g_hotspotGuard, n->address[pc], g_settings.hotspot_off != 0); // native (lane flatfix2)
    long long rmemMax = mlxr_rmem_max_read();
    if (rmemMax >= 0)
        MLOG_I("net: net.core.rmem_max is %lld bytes (the stream's UDP receive buffer request is clamped to it)", rmemMax);
    else
        MLOG_I("net: net.core.rmem_max could not be read");
    pthread_mutex_lock(&g_netLock);
    mlxr_udp_read(&g_udpPrev);
    pthread_mutex_unlock(&g_netLock);
    if (stream_start(&host, &g_job.cfg, &g_slot, &g_job.audio, &g_job.audioCfg) != 0) {
        mlxr_wifi_ps_end(&g_psGuard);
        mlxr_hotspot_end(&g_hotspotGuard);
        stream_stop();
        xr_app_release_video();
        stream_close_video();
        if (!reconnect) xrStream3dEnd();
        setLastError("The stream could not connect (check the host's firewall and ports)");
        return -1;
    }
    if (!reconnect) evmouse_pin(); // native (lane laser-mouse): a stream starts with the mouse pinned
    atomic_store(&g_streaming, 1);
    xr_app_set_streaming(1);
    g_streamFps = lp.fps; // Native (lane rate-match)
    g_streamKbps = g_job.cfg.bitrate; // native (lane streaming-160)
    g_wantFps = wantFps;
    // Native (lane headinput-finish, PLAN 4.5): opentrack_host's default target is the streaming PC
    mlxr_opentrack_set_stream_host(n->address[pc]);
    // Native (lane wave2-bind-wire): the app's name, for its own lines in bindings.ini
    {
        char appName[96] = "";
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < g_launch.appCount; i++)
            if (g_launch.apps[i].id == appId) snprintf(appName, sizeof(appName), "%s", g_launch.apps[i].name);
        pthread_mutex_unlock(&g_lock);
        if (!appName[0] && g_args.app) {
            char* end = NULL;
            strtol(g_args.app, &end, 10);
            if (!end || *end) snprintf(appName, sizeof(appName), "%s", g_args.app); // a name, not an id
        }
        MLOG_I("bindings: host app \"%s\"", appName);
        xr_app_set_host_app(appName);
    }
    hostLinkSet(n, pc);   // Native (lane wave4-apollo): the Host sheet's PC page
    updateKeyboard();
    if (g_args.clipboardSync) clipboardToHost(n, s); // Native (lane artemis-settings)
    char toast[160];
    pthread_mutex_lock(&g_netLock);
    snprintf(toast, sizeof(toast), "%s", g_netToast);
    g_netToast[0] = 0;
    pthread_mutex_unlock(&g_netLock);
    if (toast[0] && !reconnect) xr_app_notice(toast); // a reconnect continues silently
    return 0;
}

// Leaving ends the session on the host too (Moonlight's "Quit session"),
// so the game or desktop stream does not keep running there
static void quitHostApp(Net* n, int pc) {
    mlxr_error qerr = { 0 };
    mlxr_status qs = mlxr_server_quit_app(n->srv[pc], &qerr);
    if (qs == MLXR_OK) MLOG_I("host session ended on %s", n->hosts.v[pc].name);
    else MLOG_W("could not end the host session: %s (%s)", mlxr_status_name(qs), qerr.msg);
}

// The stream down: input let go, the decoder closed after the renderer let go
// of its frames, and the host's session ended when asked
static void stopStream(Net* n, int quitHost) {
    // Native (lane wave3-session): the user leaving (exit, disconnect, quit) or the end of a failed series
    // ends any retry
    if (mlxr_reconnect_active(&g_rc)) MLOG_I("reconnect: cancelled");
    mlxr_reconnect_cancel(&g_rc);
    atomic_store(&g_rcSaying, 0);
    if (g_lower.kbps) { // native (lane streaming-160): the user leaving answers the offer too
        g_lower.kbps = 0;
        xr_app_offer_lower_bitrate(0);
    }
    g_loweredKbps = g_lowerAsked = 0;
    g_hostKept.pc = -1; // native (1.3.4): the stream did not stay up
    if (!atomic_load(&g_streaming)) return;
    int linkDown = atomic_load(&g_linkDown); // the connection is already torn down (a retry was waiting)
    MLOG_I("stopping stream%s%s", quitHost ? " and ending the host's session" : "",
           linkDown ? " (the connection was already down)" : "");
    // Native (lane artemis-settings): Artemis takes the PC's clipboard when leaving the stream
    if (!linkDown && g_args.clipboardSync && n->streamPc >= 0 && n->srv[n->streamPc])
        clipboardFromHost(n, n->srv[n->streamPc]);
    vrkb_release_all(&g_vrkb);
    atomic_store(&g_streaming, 0);
    xr_app_set_streaming(0);
    mlxr_opentrack_set_stream_host(""); // native (lane headinput-finish): no stream, no default target
    xr_app_set_host_app(""); // native (lane wave2-bind-wire)
    hostLinkClear();         // native (lane wave4-apollo)
    updateKeyboard();
    if (!linkDown) {
        // Native (lane netpath-quality): remember how this stream went on its network path
        StreamNetFigures nf;
        if (n->streamPc >= 0 && stream_network_figures(&nf))
            mlxr_nethist_record_stream(n->dir, n->address[n->streamPc], nf.framesReceived, nf.framesLost,
                                       nf.jitterMs, nf.rttMs, 0);
        stream_stop();
        mlxr_wifi_ps_end(&g_psGuard); // Native (lane wave1-net)
        xr_app_release_video();
        stream_close_video();
    }
    // Native (lane sbs-ipd): after its last picture; a client about to exit has nothing to put back
    if (!g_args.exitToCaller) {
        xrStream3dEnd();
        xrStreamIdentityEnd();   // native (lane perapp-160): the app's look goes with its last picture
    }
    // Always restore the hotspot if this stream turned it off (even when ending after linkDown)
    mlxr_hotspot_end(&g_hotspotGuard);
    atomic_store(&g_linkDown, 0);
    int pc = n->streamPc;
    if (!quitHost || pc < 0 || !n->srv[pc]) return;
    // Native (1.6.0): a PC that is gone is found out first, in 2 s at most: the quit itself waits longer
    mlxr_error err = { 0 };
    mlxr_computer c;
    if (linkDown && mlxr_server_get_info(n->srv[pc], true, &c, NULL, &err) != MLXR_OK)
        MLOG_W("the host's session is not ended: %s does not answer (%s)", n->hosts.v[pc].name, err.msg);
    else quitHostApp(n, pc);
}

// ---- Native (lane wave3-session): auto-reconnect (stream/reconnect.h) ----

static int64_t monoMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// The connection is gone but the scene stays: the picture, decoder and pad are let go like a stop, while
// g_streaming, the launcher's state and the room, screen and 3D state are left alone
// why: the leave, for what the resume finds on the PC (stream/host_app.h); NONE when it never counts
static void teardownForRetry(Net* n, mlxr_hostapp_why why) {
    atomic_store(&g_linkDown, 1);
    g_hostKept.pc = -1; // native (1.3.4): the stream did not stay up
    g_leaveWhy = why;
    g_leftMs = monoMs();
    vrkb_release_all(&g_vrkb);
    updateKeyboard();
    StreamNetFigures nf;
    if (n->streamPc >= 0 && stream_network_figures(&nf))
        mlxr_nethist_record_stream(n->dir, n->address[n->streamPc], nf.framesReceived, nf.framesLost, nf.jitterMs,
                                   nf.rttMs, 0);
    stream_stop();
    updateKeyboard(); // not connected now: the gamepads are off, so the next connection announces them once it is up
    mlxr_wifi_ps_end(&g_psGuard);
    // Keep the hotspot off across a drop/rate reconnect so the radio does not flap; restore on failover
    if (why == MLXR_HOSTAPP_WHY_FAILOVER) mlxr_hotspot_end(&g_hotspotGuard);
    xr_app_release_video();
    stream_close_video();
}

static void rcScheduled(void* user, int attempt, int max, int code) {
    (void)user;
    int64_t in = g_rc.dueMs - monoMs();
    MLOG_W("reconnect: connection lost (code %d), try %d of %d in %d s", code, attempt, max, (int)((in + 500) / 1000));
    char msg[160];
    snprintf(msg, sizeof(msg), ui_str(UIS_NATIVE_RECONNECTING), attempt, max);
    atomic_store(&g_rcSaying, g_rc.longer ? attempt << 8 | max : 0);
    xr_app_notice(msg); // a text notice: the toast's Notices level decides (All and Important say it)
    // Native (1.6.0): a PC that did not answer the try may be asleep: its wake packet, once
    if (g_settings.reconnect_wake && !g_rcAnswered && mlxr_reconnect_take_wake(&g_rc)) wake(&g_net.hosts.v[g_net.streamPc]);
}

static MlxrReconnectOutcome rcAttempt(void* user, int attempt) {
    Net* n = user;
    int pc = n->streamPc, app = n->streamApp;
    MLOG_I("reconnect: try %d of %d: resuming app %d on %s", attempt, mlxr_reconnect_tries(&g_rc), app,
           pc >= 0 && pc < (int)n->hosts.n ? n->hosts.v[pc].name : "?");
    if (pc < 0 || app <= 0 || !n->haveId) {
        g_rcFatal = 1;
        return MLXR_RC_FATAL;
    }
    g_rcFatal = 0;
    g_rcAnswered = 0;
    g_choiceAt[pc] = 0; // choose the network path again: the other link may be the one that is up
    int res = launchStream(n, pc, app, 0, 1);
    if (res == 0) {
        atomic_store(&g_linkDown, 0);
        return MLXR_RC_OK;
    }
    if (res > 0 || startCancelled(1)) return MLXR_RC_STOPPED;
    MLOG_W("reconnect: try %d failed: %s", attempt, g_lastError[0] ? g_lastError : "the stream did not start");
    return g_rcFatal ? MLXR_RC_FATAL : g_rcAnswered ? MLXR_RC_FAILED : MLXR_RC_NO_ANSWER;
}

static void rcResumed(void* user, int attempt) {
    (void)user;
    atomic_store(&g_rcSaying, 0);
    MLOG_I("reconnect: the stream is back after try %d", attempt);
}

static void rcGaveUp(void* user, int code, MlxrReconnectOutcome last) {
    (void)user;
    g_goneCode = code; // native (lane streaming-160): for the lower bitrate offer
    g_goneLast = last;
    MLOG_W("reconnect: not trying again (code %d%s)", code,
           last == MLXR_RC_FATAL ? ", the host refused or the app is gone" : "");
}

static int64_t rcNow(void* user) {
    (void)user;
    return monoMs();
}

// Native (1.6.0): the longer series asks for the offer where the two tries alone would make it (reconnect.h); a PC that
// did not answer the last try is not asked again
static int offerLowerRate(Net* n);
static int rcOffer(void* user, int code) {
    if (!g_rcAnswered) return 0;
    g_goneCode = code;
    g_goneLast = MLXR_RC_FAILED;
    return offerLowerRate(user);
}

static const MlxrReconnectOps g_rcOps = { &g_net, rcScheduled, rcAttempt, rcResumed, rcGaveUp, rcNow, rcOffer };

// Native (lane rate-match): the stream keeps to the rate the headset really runs at. SteamVR can report a
// stale rate when the session starts (90 Hz with the display already on the app's 144: Match headset then
// asked for 90, and a fixed 144 was capped at 90) and can move the rate mid session; once the XR side has
// measured the display after either, a stream off the launch's own rule for that rate (Match headset: the
// display's; a set rate: that rate under the display's) is said on a notice once, with how to match it (start
// the stream again). A set rate the headset really runs under is said once too. Returns 0: it never restarts.
static int rateRematch(void) {
    int hz = xrSteadyDisplayHz();
    // Native (lane vrrate): once a switch from Flat to VR, a stream slower than VR's measured rate (the window
    // streamed 90, the headset runs 144) is started again at it when [display] vr_rate_restart is on and the rate
    // picked allows more: disconnected without a quit and resumed, as the network failover's switch is. Only on a
    // PC and app seen keeping the app when its client leaves (stream/host_app.h); what the PC did is learnt from the
    // resume (MLXR_HOSTAPP_WHY_RATE).
    if (atomic_exchange(&g_vrRateAsk, 0)) {
        mlxr_vrrate_arm(&g_vrRate);
        MLOG_I("vr rate: switched from Flat to VR with the stream at %d fps; deciding once the display rate is measured",
               g_streamFps);
    }
    if (g_vrRate.armed) {
        int why = MLXR_VRRATE_IDLE;
        int want = mlxr_vrrate_step(&g_vrRate, g_settings.vr_rate_restart, g_args.refreshX1000 > 0, g_hostKnown,
                                    g_args.fpsMatch, g_wantFps, g_streamFps, hz, &why);
        if (want > 0 && !mlxr_reconnect_switch(&g_rc, monoMs())) {
            mlxr_vrrate_arm(&g_vrRate); // a reconnect is under way: asked again on a later turn
            want = 0;
        }
        else if (want > 0) {
            g_rematchSaid = hz; // the notice below for this rate is not said as well
            char k[24];
            MLOG_W("vr rate: the headset runs at %d Hz%s, the stream at %d fps: restarting the stream at %d fps (%s; "
                   "the PC's app is resumed, not quit; this PC and app: %s)", hz,
                   xrDisplayHzMeasured() ? " (measured; SteamVR reports another)" : "", g_streamFps, want,
                   g_args.fpsMatch ? "Match headset" : "the rate picked, under the headset's",
                   mlxr_hostapp_known_name(g_hostKnown, k, sizeof k));
            char msg[160];
            snprintf(msg, sizeof(msg), "Headset at %d Hz: reconnecting at %d fps", hz, want);
            xr_app_notice(msg);
            return 1;
        }
        else if (why != MLXR_VRRATE_MEASURING) {
            static const char* const WHY[] = { "", "", "", "Match rate in VR is off", "a custom (Apollo) rate",
                                               "this PC was seen ending the app when the client leaves",
                                               "the stream is at what the rate picked gives there",
                                               "this PC and app aren't known to keep the app when the client leaves" };
            MLOG_I("vr rate: the headset runs at %d Hz, the stream at %d fps: not restarting (%s)", hz, g_streamFps,
                   why >= 0 && why < (int)(sizeof WHY / sizeof WHY[0]) ? WHY[why] : "?");
        }
    }
    if (g_args.refreshX1000 > 0) return 0; // a custom (Apollo) rate keeps its own cap
    int picked = mlxr_fps_clamp(g_wantFps, 0);
    if (hz >= MLXR_FPS_CAP_FLOOR && !g_args.fpsMatch && picked > hz && g_streamFps == mlxr_fps_cap_for_display(hz)
        && g_underSaid != hz) {
        // The launcher wrote the rate as SteamVR's per-app one, which SteamVR may only apply from the next start
        g_underSaid = hz;
        MLOG_W("frame rate: %d fps was picked but the headset runs at %d Hz (measured), so the stream is at %d fps; "
               "SteamVR applies a per-app rate the launcher just set from the app's next start, or at once when "
               "set in SteamVR's own settings", picked, hz, g_streamFps);
        char msg[160];
        snprintf(msg, sizeof(msg), "Headset at %d Hz, not %d: set %d Hz for this app in SteamVR", hz, picked, picked);
        xr_app_notice(msg);
    }
    int want = mlxr_fps_rematch(g_args.fpsMatch, g_wantFps, g_streamFps, hz);
    if (!want || g_rematchSaid == hz) return 0;
    // Native (1.3.3 final): said, never restarted. A restart disconnects, and a host set to end the app when its
    // last client leaves (Apollo and Vibepollo can be) ends the game with it: the resume then finds no app and the
    // stream is over (headset check 2026-11-14 14:15-14:17, every restart ended that way).
    g_rematchSaid = hz;
    MLOG_W("frame rate: the headset runs at %d Hz%s, the stream at %d fps (%s %d fps); not restarting it (a restart "
           "can end the app on the host): starting the stream again matches it", hz,
           xrDisplayHzMeasured() ? " (measured; SteamVR reports another)" : "", g_streamFps,
           g_args.fpsMatch ? "Match headset would stream" : "the rate picked streams at", want);
    char msg[160];
    snprintf(msg, sizeof(msg), "Headset at %d Hz, stream at %d fps: start the stream again to match", hz, g_streamFps);
    xr_app_notice(msg);
    return 0;
}

// The stream ended by itself (the host closed it, or the network dropped and the retries are over, or
// were never going to help): the way out it always had
static void streamEnded(Net* n) {
    if (mlxr_crash_slept_seconds() > atomic_load(&g_sleptAtLaunch)) {
        atomic_store(&g_streamSlept, 1);
        MLOG_I("the stream ended after the headset slept");
    }
    stopStream(n, 0);
    pthread_mutex_lock(&g_lock);
    launcher_stream_ended(&g_launch, 1);
    // Native (1.3.4): the resume after the drop or the switch found the app ended by the PC
    if (g_endedSay)
        snprintf(g_launch.notice, sizeof(g_launch.notice), "%s",
                 g_leaveWhy == MLXR_HOSTAPP_WHY_RATE ? MLXR_HOSTAPP_TEXT_ENDED_RATE : MLXR_HOSTAPP_TEXT_ENDED);
    pthread_mutex_unlock(&g_lock);
    int endedSay = g_endedSay;
    g_endedSay = 0;
    if (g_args.exitToCaller)
        endForCaller(EXIT_STREAM_ENDED, "%s", endedSay ? MLXR_HOSTAPP_TEXT_ENDED
                                                       : "The stream ended: the host closed the session or the connection was lost");
}

// Native (lane streaming-160): the reconnect series is over (the longer one, 1.6.0, may only wait). When the PC still
// answers with the same app running, the headset offers one more try at half the bitrate; the stream is held as it is while the offer is up (scene
// kept, g_streaming and the launcher's state left alone, nothing said to --exit-to-caller's flat window). 1 when the
// offer is up or the user has left, 0 for the old way out.
static int offerLowerRate(Net* n) {
    MlxrLowerCase c = { .enabled = g_settings.lower_bitrate_offer, .lowered = g_loweredKbps > 0 || g_lowerAsked,
                        .flat = atomic_load(&g_fvFlat),
                        .kbps = g_streamKbps, .termCode = g_goneCode, .last = g_goneLast };
    int kbps = mlxr_lower_may_offer(&c);
    int pc = n->streamPc, app = n->streamApp;
    if (!kbps || g_args.file || !n->haveId || pc < 0 || pc >= (int)n->hosts.n || app <= 0) return 0;
    mlxr_error err = { 0 };
    g_choiceAt[pc] = 0;
    mlxr_server* s = connectChosen(n, pc, NULL);
    int answered = s != NULL && mlxr_server_get_info(s, true, &n->comp[pc], NULL, &err) == MLXR_OK;
    if (startCancelled(1)) return 1; // native (1.6.0): the user left meanwhile: the queued stop does the rest
    if (!mlxr_lower_pc_ready(answered, answered ? n->comp[pc].current_game : 0, app)) {
        MLOG_I("lower bitrate: not offered (%s)", answered ? "the app is not running on the PC" : "the PC does not answer");
        return 0;
    }
    if (!atomic_load(&g_linkDown)) { // a flapping link's drop: the stream was not torn down yet
        if (g_args.clipboardSync) clipboardFromHost(n, s); // as stopStream would have
        teardownForRetry(n, MLXR_HOSTAPP_WHY_DROP);
    }
    MLOG_W("lower bitrate: offering %d kbps (the stream was at %d)", kbps, g_streamKbps);
    atomic_store(&g_lowerAnswer, MLXR_LOWER_WAIT);
    g_lowerAsked = 1;
    mlxr_lower_open(&g_lower, kbps, monoMs());
    xr_app_offer_lower_bitrate(kbps);
    return 1;
}

// The offer's answer, or its 20 seconds running out. Native (1.6.0): only Close ends the stream while the longer series
// has tries left; without an answer, or when the try at the lower rate fails, it goes on with them
static void lowerOfferTick(Net* n) {
    MlxrLowerChoice choice = (MlxrLowerChoice)atomic_exchange(&g_lowerAnswer, MLXR_LOWER_WAIT);
    // The flat window took over: it has no offer
    if (atomic_load(&g_fvFlat) && choice != MLXR_LOWER_CLOSE) choice = MLXR_LOWER_NO_ANSWER;
    int kbps = g_lower.kbps;
    choice = mlxr_lower_step(&g_lower, choice, monoMs());
    if (choice == MLXR_LOWER_WAIT) return;
    xr_app_offer_lower_bitrate(0);
    if (choice == MLXR_LOWER_NO_ANSWER && mlxr_reconnect_go_on(&g_rc, &g_rcOps, monoMs()) == MLXR_RC_EV_SCHEDULED) {
        MLOG_I("lower bitrate: no answer, the tries go on");
        return;
    }
    if (choice != MLXR_LOWER_TRY) {
        MLOG_I("lower bitrate: closed");
        streamEnded(n);
        return;
    }
    char msg[160];
    snprintf(msg, sizeof(msg), ui_str(UIS_NATIVE_LOWER_TRYING), (kbps + 500) / 1000);
    xr_app_notice(msg);
    int pc = n->streamPc;
    g_loweredKbps = kbps;
    g_choiceAt[pc] = 0;
    g_rcFatal = 0;
    g_rcAnswered = 0;
    int res = launchStream(n, pc, n->streamApp, 0, 1);
    if (res == 0) {
        MLOG_I("lower bitrate: the stream is back at %d kbps", g_streamKbps);
        atomic_store(&g_linkDown, 0);
        mlxr_reconnect_init(&g_rc); // a new connection: a later drop gets its tries
        atomic_store(&g_rcSaying, 0);
    }
    else if (res < 0 && !startCancelled(1)) {
        MLOG_W("lower bitrate: the try failed: %s", g_lastError[0] ? g_lastError : "the stream did not start");
        if (g_rcFatal || mlxr_reconnect_go_on(&g_rc, &g_rcOps, monoMs()) != MLXR_RC_EV_SCHEDULED) streamEnded(n);
    }
}

// The headset-off and idle timers, once a turn of the worker's loop
static void presenceTickWorker(int streaming) {
    int64_t now = presenceNowNs();
    pthread_mutex_lock(&g_presLock);
    presenceSetLimits(&g_pres, g_settings.doff_disconnect, g_settings.idle_disconnect);
    int64_t last = presenceActivityNs();
    if (last > g_pres.lastInputNs) presenceInput(&g_pres, last);
    int act = presenceTick(&g_pres, now, streaming);
    int doffS = g_pres.doffSeconds, idleM = g_pres.idleMinutes;
    pthread_mutex_unlock(&g_presLock);
    if (act == PRESENCE_DISCONNECT_DOFF) {
        // Native (1.3.4): on a PC seen ending the app when its client leaves, it may not keep running
        int mayEnd = mlxr_hostapp_notice_before(g_hostKnown, MLXR_HOSTAPP_WHY_DOFF) == MLXR_HOSTAPP_NOTICE_MAY_END;
        MLOG_I("presence: headset off for %d s (doff_disconnect): disconnecting, %s", doffS,
               mayEnd ? "this PC was seen ending its app when the client left"
                      : "the host's app keeps running unless the PC ends it when the client leaves");
        g_stopWhy = MLXR_HOSTAPP_WHY_DOFF;
        pthread_mutex_lock(&g_lock);
        launcher_disconnect_doff(&g_launch);
        if (mayEnd) snprintf(g_launch.notice, sizeof(g_launch.notice), MLXR_HOSTAPP_TEXT_DOFF, doffS);
        pthread_cond_signal(&g_wake);
        pthread_mutex_unlock(&g_lock);
    }
    else if (act == PRESENCE_DISCONNECT_IDLE) {
        int mayEnd = mlxr_hostapp_notice_before(g_hostKnown, MLXR_HOSTAPP_WHY_IDLE) == MLXR_HOSTAPP_NOTICE_MAY_END;
        MLOG_I("presence: no input for %d min (idle_disconnect): disconnecting, %s", idleM,
               mayEnd ? "this PC was seen ending its app when the client left"
                      : "the host's app keeps running unless the PC ends it when the client leaves");
        g_stopWhy = MLXR_HOSTAPP_WHY_IDLE;
        pthread_mutex_lock(&g_lock);
        launcher_disconnect_idle(&g_launch);
        if (mayEnd) snprintf(g_launch.notice, sizeof(g_launch.notice), MLXR_HOSTAPP_TEXT_IDLE, idleM);
        pthread_cond_signal(&g_wake);
        pthread_mutex_unlock(&g_lock);
    }
}

// --host/--app: the PC and app the command line named. 1 when the app is about to start.
static int autostart(Net* n) {
    int pc = -1;
    for (size_t i = 0; i < n->hosts.n && pc < 0; i++) {
        mlxr_host_record* r = &n->hosts.v[i];
        if (!strcasecmp(g_args.host, r->name) || !strcasecmp(g_args.host, r->uuid) || !strcmp(g_args.host, r->address))
            pc = (int)i;
    }
    const char* override = NULL;
    if (pc < 0 && n->hosts.n > 0 && !g_args.exitToCaller) {
        pc = 0; // an address: the first paired host, reached there
        override = g_args.host;
    }
    if (pc < 0) {
        MLOG_E("no paired host matching %s in %s/hosts.ini", g_args.host, n->dir);
        xr_app_notice("No paired host: pair with mlxr-cli");
        if (g_args.exitToCaller) endForCaller(EXIT_NO_HOST, "No paired host matches %s", g_args.host);
        return 0;
    }
    if (g_args.exitToCaller && !hasCert(n, pc)) {
        endForCaller(EXIT_NO_HOST, "%s is not paired with the VR client (no server certificate)", n->hosts.v[pc].name);
        return 0;
    }
    if (g_args.wake) {
        wake(&n->hosts.v[pc]);
        sleep(1);
    }
    mlxr_server* s = NULL;
    for (int attempt = 0; !s && attempt < (g_args.wake ? 12 : 1) && !atomic_load(&g_workerQuit); attempt++) {
        if (attempt) {
            sleep(5);
            if (startCancelled(0)) return 0;
        }
        s = connectChosen(n, pc, override);
    }
    if (startCancelled(0)) return 0;
    if (!s) {
        MLOG_E("host %s is unreachable (is the PC on? try --wake)", n->hosts.v[pc].name);
        pthread_mutex_lock(&g_lock);
        launcher_pc_status(&g_launch, pc, UI_PC_OFFLINE, 1, 0);
        pthread_mutex_unlock(&g_lock);
        if (g_args.exitToCaller) endForCaller(EXIT_HOST_UNREACHABLE, "%s is unreachable (is the PC on?)", n->hosts.v[pc].name);
        return 0;
    }
    LaunchApp apps[LAUNCH_MAX_APPS];
    int na = fetchApps(n, pc, apps, LAUNCH_MAX_APPS);
    if (startCancelled(0)) return 0;
    const char* want = g_args.app ? g_args.app : "Desktop";
    char* end = NULL;
    long asNum = strtol(want, &end, 10);
    int appId = -1;
    for (int i = 0; i < na && appId < 0; i++)
        if ((end && !*end && apps[i].id == asNum) || !strcasecmp(apps[i].name, want)) appId = apps[i].id;
    int started = 0;
    pthread_mutex_lock(&g_lock);
    launcher_pc_status(&g_launch, pc, UI_PC_ONLINE, 1, n->comp[pc].current_game);
    g_launch.pc = pc;
    launcher_apps(&g_launch, pc, apps, na < 0 ? 0 : na, na >= 0);
    if (appId >= 0) {
        MLOG_I("app \"%s\" id %d", want, appId);
        started = launcher_autostart(&g_launch, pc, appId);
    }
    else {
        MLOG_E("no app \"%s\" on %s", want, n->hosts.v[pc].name);
        if (g_launch.state == LAUNCH_STARTING) g_launch.state = LAUNCH_APPS;
    }
    pthread_mutex_unlock(&g_lock);
    if (appId < 0 && g_args.exitToCaller) {
        if (na < 0) endForCaller(EXIT_FAILED, "Could not get the app list of %s", n->hosts.v[pc].name);
        else endForCaller(EXIT_NO_APP, "%s has no app \"%s\"", n->hosts.v[pc].name, want);
    }
    return started;
}

static void* worker(void* arg) {
    (void)arg;
    mlxr_crash_thread_start();   // native (lane sentry-reports, 1.4.0): its own stack for the crash handler
    Net* n = &g_net;
    n->streamPc = -1;
    if (!g_args.file) {
        mlxr_set_log(backendLog, NULL);
        mlxr_error err = { 0 };
        n->dir = mlxr_config_dir(&err);
        if (n->dir) clipboardRemoveLegacy(n); // native (lane clipseal)
        if (!n->dir || mlxr_identity_load_or_create(n->dir, &n->id, NULL, &err) != MLXR_OK) {
            MLOG_E("identity: %s", err.msg);
        }
        else {
            n->haveId = 1;
            loadHosts(n);
            // native (lane perapp-160): no stream after all, so no look of its app's (xrLookStart)
            if (g_args.host && !autostart(n)) xrStreamIdentityEnd();
        }
    }
    int64_t lastRefresh = 0, lastUsbScan = 0;
    int unstartedPc = -1, unstartedApp = 0; // the start given up before its app was asked for, until its stop is taken
    while (!atomic_load(&g_workerQuit)) {
        LaunchCmd c;
        memset(&c, 0, sizeof(c));
        pthread_mutex_lock(&g_lock);
        if (!launcher_take_cmd(&g_launch, &c)) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            // Native (lane wave3-session): a waiting retry is looked at four times a second
            if (mlxr_reconnect_active(&g_rc) || g_lower.kbps) ts.tv_nsec += 250000000L;
            else ts.tv_sec += 1;
            if (ts.tv_nsec >= 1000000000L) {
                ts.tv_sec++;
                ts.tv_nsec -= 1000000000L;
            }
            pthread_cond_timedwait(&g_wake, &g_lock, &ts);
            if (!launcher_take_cmd(&g_launch, &c)) c.kind = LCMD_NONE;
        }
        LaunchState state = g_launch.state;
        pthread_mutex_unlock(&g_lock);
        // --exit-to-caller: a quit asked before the XR loop started is forgotten by it; ask again
        if (g_args.exitToCaller && atomic_load(&g_exitSet)) xr_app_request_quit();

        int64_t now = time(NULL);
        switch (c.kind) {
        case LCMD_REFRESH_PCS:
            if (n->haveId) refreshPcs(n);
            lastRefresh = now;
            break;
        case LCMD_FETCH_APPS: {
            static LaunchApp apps[LAUNCH_MAX_APPS];
            int na = n->haveId ? fetchApps(n, c.pc, apps, LAUNCH_MAX_APPS) : -1;
            pthread_mutex_lock(&g_lock);
            launcher_apps(&g_launch, c.pc, apps, na < 0 ? 0 : na, na >= 0);
            if (na >= 0) launcher_pc_status(&g_launch, c.pc, UI_PC_ONLINE, 1, n->comp[c.pc].current_game);
            pthread_mutex_unlock(&g_lock);
            break;
        }
        case LCMD_LAUNCH: {
            // Native (1.3.4): Foveated rendering applies from the next stream, and its layer is read when the
            // OpenXR instance is made: a stream asking for it otherwise starts in a fresh process
            int fdmByEnv = 0, fdmApplied = xr_app_fdm_layer_off(&fdmByEnv);
            int fdmWant = fdmByEnv || settings_fdm_layer_off(&g_settings, getenv("MLXR_FDM_LAYER"), NULL);
            if (n->haveId && c.pc >= 0 && c.pc < (int)n->hosts.n && c.appId > 0
                && launcher_wants_fresh_process(fdmApplied, fdmWant, g_args.exitToCaller, g_args.file != NULL)) {
                mlxr_host_record* r = &n->hosts.v[c.pc];
                snprintf(g_fresh.host, sizeof(g_fresh.host), "%s", r->uuid[0] ? r->uuid : r->name);
                snprintf(g_fresh.app, sizeof(g_fresh.app), "%d", c.appId);
                g_fresh.want = 1;
                // native (lane perapp-160): the names too, for its look from the first frame (xrLookStart)
                snprintf(g_fresh.pcName, sizeof(g_fresh.pcName), "%s", r->name);
                g_fresh.appName[0] = 0;
                pthread_mutex_lock(&g_lock);
                for (int i = 0; i < g_launch.appCount; i++) {
                    if (g_launch.apps[i].id == c.appId) snprintf(g_fresh.appName, sizeof(g_fresh.appName), "%s", g_launch.apps[i].name);
                }
                pthread_mutex_unlock(&g_lock);
                MLOG_I("foveated rendering: Valve's layer is %s in this process and the setting has it %s: app %d on %s "
                       "starts in a fresh process", fdmApplied ? "off" : "on", fdmWant ? "off" : "on", c.appId, r->name);
                xr_app_request_quit();
                break;
            }
            g_rematchSaid = 0; // Native (lane rate-match): a stream the user starts gets its notices afresh
            mlxr_vrrate_disarm(&g_vrRate); // native (lane vrrate): a new stream starts at the rate of where it shows
            atomic_store(&g_vrRateAsk, 0);
            g_underSaid = 0;
            g_endedSay = 0;
            int res = n->haveId ? launchStream(n, c.pc, c.appId, c.quitFirst, 0) : -1;
            int ok = res == 0;
            unstartedPc = c.pc;
            unstartedApp = res > 0 ? c.appId : 0;
            if (ok) hostAppStart(n, c.pc, c.appId); // native (1.3.4)
            else xrStreamIdentityEnd();   // native (lane perapp-160): back in the list, whose look is the general one
            if (res > 0) break;           // cancelled: the queued stop does the rest
            if (ok) {
                // A stream begun by the user: the idle clock starts now
                pthread_mutex_lock(&g_presLock);
                presenceReset(&g_pres, presenceNowNs());
                pthread_mutex_unlock(&g_presLock);
                presenceNoteActivity();
            }
            pthread_mutex_lock(&g_lock);
            if (ok) launcher_stream_started(&g_launch);
            else launcher_stream_failed(&g_launch, NULL);
            pthread_mutex_unlock(&g_lock);
            if (!ok && g_args.exitToCaller)
                endForCaller(EXIT_LAUNCH_FAILED, "%s", g_lastError[0] ? g_lastError : "The stream could not start");
            break;
        }
        case LCMD_STOP: {
            // Native (1.3.4): the timers and the user's Disconnect leave the app on the PC, so whether the PC ended
            // it is looked at later (stream/host_app.h); the bar's Exit quits it, which says nothing
            mlxr_hostapp_why why = c.quitHost ? MLXR_HOSTAPP_WHY_NONE : g_stopWhy != MLXR_HOSTAPP_WHY_NONE ? g_stopWhy
                                                                                                           : MLXR_HOSTAPP_WHY_DISCONNECT;
            g_stopWhy = MLXR_HOSTAPP_WHY_NONE;
            if (why != MLXR_HOSTAPP_WHY_NONE && atomic_load(&g_streaming) && !g_args.file && n->streamPc >= 0 && n->streamApp > 0) {
                g_hostLook.pc = n->streamPc;
                g_hostLook.app = n->streamApp;
                g_hostLook.why = why;
                g_hostLook.atMs = monoMs();
            }
            stopStream(n, c.quitHost);
            if (unstartedApp > 0 && n->srv[unstartedPc]
                && launcher_stop_quits_unstarted(&c, unstartedPc, unstartedApp, n->comp[unstartedPc].current_game))
                quitHostApp(n, unstartedPc);
            unstartedApp = 0;
            pthread_mutex_lock(&g_lock);
            launcher_stream_ended(&g_launch, 0);
            pthread_mutex_unlock(&g_lock);
            // The bar's exit (the host's session is ended) or the disconnect chord (it stays, so the
            // caller shows the app as running, as Moonlight does after a disconnect)
            if (g_args.exitToCaller) endForCaller(c.quitHost ? EXIT_OK : EXIT_DISCONNECTED, NULL);
            break;
        }
        case LCMD_WAKE:
            if (c.pc >= 0 && c.pc < (int)n->hosts.n) {
                wake(&n->hosts.v[c.pc]);
                sleep(3);
                refreshPcs(n);
            }
            break;
        case LCMD_EXIT:
            stopStream(n, 1);
            xr_app_request_quit();
            break;
        default:
            break;
        }
        // Native (lane wave4c-usb): the USB cable is rescanned every 10 s, so one plugged in after the app
        // started is noticed (the next stream's choice reads the interfaces afresh anyway) and a cable
        // pulled out mid-stream is logged
        if (!g_args.file && now - lastUsbScan >= MLXR_USB_WATCH_PERIOD_S) {
            usbWatchTick(state == LAUNCH_STREAMING);
            lastUsbScan = now;
        }
        mlxr_reconnect_set_longer(&g_rc, g_settings.reconnect_longer); // native (1.6.0)
        // Native (lane streaming-160): the lower bitrate offer is up, the stream's connection down behind it
        if (g_lower.kbps && state == LAUNCH_STREAMING) {
            lowerOfferTick(n);
        }
        // The host ended the stream (or the network did)
        else if (state == LAUNCH_STREAMING && atomic_load(&g_streaming) && !atomic_load(&g_linkDown) && stream_failed()) {
            if (g_streamOnUsb) usbWatchTick(1); // was it the cable? log it now, not at the next scan
            // Native (lane wave3-session): a dropped link is retried on the same app with the scene kept
            // (stream/reconnect.h); the host ending the stream, or the retries running out, take the old way out
            int code = stream_termination_code();
            MlxrReconnectEvent ev = MLXR_RC_EV_GAVE_UP;
            g_goneCode = code;
            g_goneLast = MLXR_RC_FAILED;
            g_rcAnswered = 1; // the stream was up
            if (!g_args.file && n->streamPc >= 0 && n->streamApp > 0)
                ev = mlxr_reconnect_on_drop(&g_rc, &g_rcOps, code, monoMs());
            if (ev == MLXR_RC_EV_SCHEDULED) {
                teardownForRetry(n, MLXR_HOSTAPP_WHY_DROP);
            }
            else if (ev != MLXR_RC_EV_OFFERED && !offerLowerRate(n)) streamEnded(n);
        }
        else if (mlxr_reconnect_active(&g_rc) && state == LAUNCH_STREAMING) {
            MlxrReconnectEvent ev = mlxr_reconnect_poll(&g_rc, &g_rcOps, monoMs());
            if (ev == MLXR_RC_EV_GAVE_UP && !offerLowerRate(n)) streamEnded(n);
        }
        // Native (lane wave1-failover): a stream that keeps losing video on its link moves to a better one
        else if (state == LAUNCH_STREAMING && atomic_load(&g_streaming) && !atomic_load(&g_linkDown) && !g_args.file &&
                 n->streamPc >= 0 && n->streamApp > 0 && mlxr_failover_poll(&g_fo, &g_rc, monoMs(), xr_app_notice)) {
            // Native (1.3.4): the switch disconnects (its notice says when the app may end with it)
            teardownForRetry(n, MLXR_HOSTAPP_WHY_FAILOVER);
        }
        // Native (lane rate-match): a Match headset stream off the rate the headset really runs at
        else if (state == LAUNCH_STREAMING && atomic_load(&g_streaming) && !atomic_load(&g_linkDown) && !g_args.file &&
                 n->streamPc >= 0 && n->streamApp > 0 && rateRematch())
            teardownForRetry(n, MLXR_HOSTAPP_WHY_RATE); // native (lane vrrate): counted, as the failover's switch is
        // Native (1.3.4): the stream resumed or started with the app still running is still up once the PC has had
        // time to end it: the PC keeps the app
        if (g_hostKept.pc >= 0 && monoMs() - g_hostKept.atMs >= MLXR_HOSTAPP_KEPT_AFTER_MS) {
            int up = state == LAUNCH_STREAMING && atomic_load(&g_streaming) && !atomic_load(&g_linkDown)
                  && n->streamPc == g_hostKept.pc && n->streamApp == g_hostKept.app;
            int pc = g_hostKept.pc;
            g_hostKept.pc = -1;
            if (up) hostAppLearn(n, pc, n->streamApp, g_hostKept.why, monoMs() - g_hostKept.atMs, MLXR_HOSTAPP_RESUMED, 1);
        }
        // Native (1.3.4): the look after the timers' and the user's disconnects, once the PC has had time to end
        // the app (a launch of it before then looked already)
        if (g_hostLook.pc >= 0 && monoMs() - g_hostLook.atMs >= MLXR_HOSTAPP_LOOK_AFTER_MS && state != LAUNCH_STREAMING
            && state != LAUNCH_STARTING && n->haveId) {
            int pc = g_hostLook.pc;
            mlxr_server* s = pc < (int)n->hosts.n && hasCert(n, pc) ? connectHost(n, pc, NULL) : NULL;
            hostAppLookAt(n, pc, g_hostLook.app, s ? n->comp[pc].current_game : -1);
        }
        // Native (lane wave3-session): headset off and idle timers
        if (!g_args.file) presenceTickWorker(state == LAUNCH_STREAMING && atomic_load(&g_streaming));
        // The PC list keeps its online states fresh
        if (state == LAUNCH_PCS && n->haveId && now - lastRefresh >= 10) {
            refreshPcs(n);
            lastRefresh = now;
        }
    }
    return NULL;
}

// Gamepad mode's Start+Select+L1+R1: leave the stream, the host's session stays
// (the bar's Exit ends it). Called by the pad bridge outside its lock.
static void padDisconnectHook(void* user) {
    (void)user;
    // Native (1.4.0): in the flat window the chord opens the Quick Menu (Disconnect chosen; the chord again
    // disconnects): the flat loop sees it on the pad itself, the host has had the pad at rest
    if (atomic_load(&g_fvFlat)) {
        MLOG_I("disconnect chord in the flat window: it opens the Quick Menu there");
        return;
    }
    pthread_mutex_lock(&g_lock);
    MLOG_I("disconnect chord in %s: leaving the stream, the host's session stays", launcher_state_name(g_launch.state));
    launcher_disconnect(&g_launch);
    pthread_cond_signal(&g_wake);
    pthread_mutex_unlock(&g_lock);
}

// A physical keyboard's Ctrl+Alt+Shift+Q, Moonlight's own: the same, from the
// keyboard thread
static void keyDisconnectHook(void* user) {
    (void)user;
    pthread_mutex_lock(&g_lock);
    MLOG_I("disconnect keys in %s: leaving the stream, the host's session stays", launcher_state_name(g_launch.state));
    launcher_disconnect_keys(&g_launch);
    pthread_cond_signal(&g_wake);
    pthread_mutex_unlock(&g_lock);
}

// ---- native (lane flatvr-140): VR and the flat window -------------------------------------

// One line on stdout for the launcher: MLXR_MODE vr|flat (shown), to-vr|to-flat (a switch starts)
static void fvSay(const char* what) {
    printf("MLXR_MODE %s\n", what);
    fflush(stdout);
    MLOG_I("flatvr: MLXR_MODE %s", what);
}

// The presenter showed: Last Used follows it, and the crash marker is there only while the flat window is
static void presenterShownHook(void* user, int flat) {
    (void)user;
    if (!g_fvCapable) return; // a 1.3.4 run says nothing new
    // Native (lane vrrate): VR shown after the flat window in this run: the worker decides the restart at VR's rate
    static int shownFlat = -1;
    if (!flat && shownFlat == 1 && atomic_load(&g_streaming)) atomic_store(&g_vrRateAsk, 1);
    if (flat) atomic_store(&g_vrRateAsk, 0);
    shownFlat = flat;
    fvSay(flat ? "flat" : "vr");
    // A crash in the flat window is offered by the flat launcher, one in VR in the headset (focusHook says 1)
    mlxr_crash_note_vr(!flat);
    int last = flatvr_last_used(g_fv.lastFlat, flat, g_args.startOnce < 0 && g_args.startProfile >= 0, &g_fvRun);
    if (g_fv.lastFlat != last) {
        g_fv.lastFlat = last;
        if (flatvr_prefs_save(g_fvPath, &g_fv) != 0) MLOG_W("flatvr: could not write %s", g_fvPath);
        else MLOG_I("flatvr: Last Used is now %s", last ? "Flat" : "VR");
    }
    if (flat) {
        FILE* f = fopen(g_fvMarker, "w");
        if (f) {
            fprintf(f, "%d\n", (int)getpid());
            fclose(f);
        }
    }
    else {
        unlink(g_fvMarker);
    }
}

// The Picture tab's Start streams in and Flat window rows: flatvr.ini, from the next stream
static void flatVrPrefsHook(void* user, int start, int window) {
    (void)user;
    g_fv.start = start == 1 ? MLXR_START_VR : start == 2 ? MLXR_START_FLAT : MLXR_START_LAST;
    g_fv.flatWindow = window != 0;
    if (flatvr_prefs_save(g_fvPath, &g_fv) != 0) MLOG_W("flatvr: could not write %s", g_fvPath);
    else MLOG_I("flatvr: from the headset: Start streams in %s, flat window %s", flatvr_start_name(g_fv.start),
                g_fv.flatWindow ? "on" : "off");
}

// The launcher's answers (--mode-stdin): "MLXR_MODE_OK leave-flat" once the window's frame is back in the dashboard
static void* fvStdinThread(void* arg) {
    (void)arg;
    char line[256];
    size_t got = 0;
    for (;;) {
        ssize_t r = read(STDIN_FILENO, line + got, sizeof(line) - 1 - got);
        if (r <= 0) break;
        got += (size_t)r;
        line[got] = 0;
        char* nl;
        while ((nl = strchr(line, '\n')) != NULL) {
            *nl = 0;
            int ack = flatvr_leave_ack(line, atomic_load(&g_fvLeaveAsked));
            if (ack >= 0) {
                atomic_store(&g_fvLeaveDone, ack);
                if (ack != atomic_load(&g_fvLeaveAsked)) MLOG_I("flatvr: a late answer for switch %d, ignored", ack);
            }
            else if (line[0]) MLOG_I("flatvr: launcher said \"%.80s\"", line);
            size_t rest = got - (size_t)(nl + 1 - line);
            memmove(line, nl + 1, rest);
            got = rest;
            line[got] = 0;
        }
        if (got >= sizeof(line) - 1) got = 0;
    }
    MLOG_I("flatvr: the launcher's channel closed");
    return NULL;
}

// Tests: MLXR_TEST_SWITCH=SECONDSxCOUNT switches every SECONDS, COUNT times, both ways
static void* fvTestThread(void* arg) {
    (void)arg;
    double every = 0;
    int count = 0;
    if (sscanf(getenv("MLXR_TEST_SWITCH"), "%lfx%d", &every, &count) != 2 || every <= 0) return NULL;
    MLOG_I("flatvr: test: a switch every %.1f s, %d times", every, count);
    for (int i = 0; i < count && !atomic_load(&g_workerQuit); i++) {
        for (int t = 0; t < (int)(every * 10) && !atomic_load(&g_workerQuit); t++) usleep(100000);
        if (atomic_load(&g_workerQuit)) break;
        if (getenv("MLXR_TEST_VPAD")) {
            // A physical pad still reaches the pad thread in this presenter (MLXR_TEST_VPAD's virtual one)
            int inFlat = atomic_load(&g_fvFlat);
            int ms = gamepadsSdlTestProbe(1000);
            if (ms >= 0) MLOG_I("flatvr: test: pad button seen in %s in %d ms", inFlat ? "Flat" : "VR", ms);
            else MLOG_W("flatvr: test: pad button NOT seen in %s within 1 s%s", inFlat ? "Flat" : "VR",
                        ms == -2 ? " (no virtual pad)" : "");
        }
        int toFlat = !atomic_load(&g_fvFlat);
        MLOG_I("flatvr: test: switch %d to %s", i + 1, toFlat ? "Flat" : "VR");
        xr_app_request_switch(toFlat ? XR_APP_SWITCH_FLAT : XR_APP_SWITCH_VR);
    }
    return NULL;
}

// Tests (MLXR_TEST_PAD="SECONDS:ACTION,..." with MLXR_TEST_VPAD): the virtual pad pressed at those times from the start
// (each held 250 ms): chord (Start+Select+L1+R1), a, b, x, y, up, down, left, right
static void* padScriptThread(void* arg) {
    (void)arg;
    char script[256];
    snprintf(script, sizeof(script), "%s", getenv("MLXR_TEST_PAD"));
    int64_t t0 = monoMs();
    for (char* save = NULL, *tok = strtok_r(script, ",", &save); tok && !atomic_load(&g_workerQuit);
         tok = strtok_r(NULL, ",", &save)) {
        double at = 0;
        char what[16] = "";
        if (sscanf(tok, "%lf:%15s", &at, what) != 2) continue;
        unsigned b = !strcmp(what, "chord") ? FLATUI_CHORD
                   : !strcmp(what, "a")     ? 1u << FLATUI_BTN_A
                   : !strcmp(what, "b")     ? 1u << FLATUI_BTN_B
                   : !strcmp(what, "up")    ? 1u << FLATUI_BTN_UP
                   : !strcmp(what, "down")  ? 1u << FLATUI_BTN_DOWN
                   : !strcmp(what, "left")  ? 1u << FLATUI_BTN_LEFT
                   : !strcmp(what, "right") ? 1u << FLATUI_BTN_RIGHT
                   : !strcmp(what, "x")     ? 1u << 2   // SDL_CONTROLLER_BUTTON_X (native 1.4.0: the keyboard button tests)
                   : !strcmp(what, "y")     ? 1u << 3 : 0; // SDL_CONTROLLER_BUTTON_Y
        while (monoMs() - t0 < (int64_t)(at * 1000) && !atomic_load(&g_workerQuit)) usleep(20000);
        MLOG_I("test: pad %s at %.1f s (%s)", what, (monoMs() - t0) / 1000.0, atomic_load(&g_fvFlat) ? "Flat" : "VR");
        gamepadsSdlTestHold(b);
        usleep(250000);
        gamepadsSdlTestHold(0);
    }
    return NULL;
}

static const char* fvNoticeText(MlxrFlatVrNotice n) {
    // PROPOSED text (the owner approves it before release)
    switch (n) {
    case MLXR_FV_NOTICE_FLAT_FAILED: return "Couldn't switch to Flat: staying in VR";
    case MLXR_FV_NOTICE_VR_FAILED: return "Couldn't switch to VR: staying in Flat";
    default: return NULL;
    }
}

// Tests (MLXR_TEST_RELEASE_IN_GAP=1): a stop of the stream asked while the switch waits for the launcher, as the
// decoder's stop asks it; how long it waited says whether the gap answered it
static void* fvReleaseTestThread(void* arg) {
    (void)arg;
    int64_t t0 = monoMs();
    xr_app_release_video();
    MLOG_I("flatvr: test: a video release in the switch's gap answered in %lld ms", (long long)(monoMs() - t0));
    return NULL;
}

// Between two presenters: the Steam side. Before VR the launcher moves the window's frame back into the dashboard
// (Azahar for Frame's LeaveFlat, 5 s at the most, then VR anyway); a stop of the stream meanwhile is answered.
static void fvBetween(int toFlat) {
    // the number of this switch to VR first, so its answer (and no late one for the switch before) is waited for
    int asked = toFlat ? 0 : atomic_fetch_add(&g_fvLeaveAsked, 1) + 1;
    fvSay(toFlat ? "to-flat" : "to-vr");
    xr_core_service();
    if (toFlat || !g_args.modeStdin) return;
    const char* rt = getenv("MLXR_TEST_RELEASE_IN_GAP");
    if (rt && rt[0] == '1') {
        pthread_t th;
        if (pthread_create(&th, NULL, fvReleaseTestThread, NULL) == 0) pthread_detach(th);
    }
    int64_t until = monoMs() + 5000;
    while (atomic_load(&g_fvLeaveDone) != asked && monoMs() < until && !atomic_load(&g_workerQuit)) {
        xr_core_service();
        usleep(20000);
    }
    MLOG_I("flatvr: the window's frame %s (switch %d)",
           atomic_load(&g_fvLeaveDone) == asked ? "is back in the dashboard" : "not confirmed back in 5 s: VR anyway", asked);
}

// ---- main ---------------------------------------------------------------------------

// Native (1.3.4): the client started over, with g_fresh's PC and app (the XR session and the streams are down,
// the input devices let go): the descriptors past stderr are closed so the new process opens its own
static void freshProcess(int argc, char** argv) {
    char* args[96];
    int n = launcher_fresh_argv(argc, argv, g_fresh.host, g_fresh.app, args, (int)(sizeof(args) / sizeof(args[0])));
    char exe[512];
    ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n < 0 || len <= 0) {
        MLOG_E("foveated rendering: could not start a fresh process (%s)", n < 0 ? "too many arguments" : "no /proc/self/exe");
        xrLogFlush();
        return;
    }
    exe[len] = 0;
    MLOG_I("== moonlight-xr starts again for app %s on %s (Foveated rendering)", g_fresh.app, g_fresh.host);
    xrLogFlush();
    fflush(stdout);
    fflush(stderr);
    // Native (lane sentry-reports, 1.4.0): this run ends here, cleanly: its marker goes (before the descriptors, while
    // the crash watch's thread may still write it), so the fresh process (the same pid) finds no run to report; the
    // fresh one writes its own
    mlxr_crash_clean_exit();
    long maxFd = sysconf(_SC_OPEN_MAX);
    if (maxFd < 0 || maxFd > 65536) maxFd = 65536;
    for (int fd = 3; fd < (int)maxFd; fd++) close(fd);
    // native (lane perapp-160): xrLookStart
    setenv("MLXR_STREAM_PC", g_fresh.pcName, 1);
    setenv("MLXR_STREAM_APP", g_fresh.appName, 1);
    execv(exe, args);
    MLOG_E("foveated rendering: could not start a fresh process: %s", strerror(errno));
    xrLogFlush();
}

// Native (lane sentry-reports): the main settings a report holds ("Label: value" lines), from the frame loop
static int g_reportHz;
static void reportSettings(char* buf, size_t cap) {
    static const char* const CODEC[] = { "Automatic", "AV1", "HEVC", "H.264" };
    static const char* const ENV[] = { "Automatic", "Passthrough", "Void", "Home Theater", "Grand Cinema", "Synthwave" };
    static const char* const SRC[] = { "2D to 3D", "Side by side", "Top-bottom" };
    int w = 0, h = 0, fps = settings_fps_value(&g_settings);
    settings_resolution(&g_settings, &w, &h);
    int mw = 0, mh = 0, mfps = 0;
    if (g_args.mode && mlxr_parse_mode(g_args.mode, &mw, &mh, &mfps) == MLXR_OK) { w = mw; h = mh; fps = mfps; }
    int codec = g_settings.codec >= 0 && g_settings.codec < 4 ? g_settings.codec : 0;
    int env = g_settings.environment >= 0 && g_settings.environment < 6 ? g_settings.environment : 0;
    int src, stereo;
    xrStream3dInForce(&g_settings, &src, &stereo); // native (lane sbs-ipd): or a tag's in the app's name
    if (src < 0 || src >= STEREO_SOURCE_COUNT) src = 0;
    char hz[32];
    if (g_args.fpsMatch || g_reportHz <= 0) snprintf(hz, sizeof(hz), "Match headset");
    else snprintf(hz, sizeof(hz), "%d Hz", g_reportHz);
    snprintf(buf, cap,
             "Resolution: %dx%d\nFrame rate: %d fps\nRefresh rate: %s\nBitrate: %d kbps\nCodec: %s%s\nGlow: %s\n"
             "Environment: %s\nPassthrough: %s\n3D: %s%s%s\n",
             w, h, fps, hz, g_args.bitrate > 0 ? g_args.bitrate : g_settings.bitrate_kbps, CODEC[codec], g_args.h264Only ? " (H.264 asked)" : g_args.hevcOnly ? " (HEVC asked)" : "",
             g_settings.glow ? "On" : "Off", ENV[env], g_settings.passthrough ? "On" : "Off", stereo ? "On" : "Off",
             stereo ? ", " : "", stereo ? SRC[src] : "");
}

static void openLog(void) {
    const char* dir = getenv("MLXR_LOG_DIR");
    char path[512];
    if (dir && *dir) snprintf(path, sizeof(path), "%s/moonlight.log", dir);
    else snprintf(path, sizeof(path), "%s/Games/MoonlightXRNative/moonlight.log", getenv("HOME") ? getenv("HOME") : ".");
    // The log level is config.ini's (off, basic = warnings, errors and the
    // session's story, verbose = everything)
    xrSetFileLog(path, g_settings.file_log);
}


// Native (1.4.0): SteamOS starts every Steam app on some CPUs only (systemd CPUAffinity: 0-4 under 0.5.11, 3-7 on a
// later Frame). It is only an inherited mask (no cpuset), so the client widens it to the session's CPUs and the fast
// ones it left out (never the chip's slowest cluster, app/cpu_cores.h cpuCoresFastSet), or keeps the session's: the
// Picture tab's Use all CPU cores ([display] cpu_all_cores, on by default), at once when the row changes;
// MLXR_CPU_AFFINITY=keep or =all overrides it. Native (lane flat-perf): applied again at each change of presenter;
// MLXR_CPU_FLAT=session (a trial) keeps Flat on the session's CPUs whatever the setting. Threads with CPUs of their own (the depth model's, 3-6 by default) are left alone.
static cpu_set_t g_cpuSession;   // the CPUs the session gave, recorded at the start
static cpu_set_t g_cpuWide;      // the session's and the fast CPUs it left out
static int g_cpuOnline;          // 0: unknown, nothing is moved
static int g_cpuSetting;         // Use all CPU cores as last set
static int g_cpuFlat = -1;       // the presenter: 1 Flat, 0 VR, -1 not yet running

static void applyCpuCores(const char* when) {
    if (g_cpuOnline <= 0 || CPU_EQUAL(&g_cpuWide, &g_cpuSession)) return; // said at the start
    char text[64], wide[64];
    cpuCoresText(&g_cpuSession, g_cpuOnline, text, sizeof text);
    cpuCoresText(&g_cpuWide, g_cpuOnline, wide, sizeof wide);
    const char* env = getenv("MLXR_CPU_AFFINITY");
    const char* why = "";
    int all = cpuCoresWantAll(env, g_cpuSetting, &why);
    // Native (lane flat-perf): MLXR_CPU_FLAT=session keeps Flat on the session's CPUs (SteamVR's theater and
    // gamescope draw the window on the rest), the setting then VR's alone; toggle (the default): the setting in both
    const char* flatEnv = getenv("MLXR_CPU_FLAT");
    if (g_cpuFlat == 1 && flatEnv && strcmp(flatEnv, "session") == 0
        && !(env && (strcmp(env, "all") == 0 || strcmp(env, "keep") == 0))) {
        all = 0;
        why = "Flat (MLXR_CPU_FLAT=session)";
    }
    int changed = 0, own = 0, failed = 0;
    cpuCoresApply(all, &g_cpuSession, &g_cpuWide, &changed, &own, &failed);
    MLOG_I("cpu: %s: %s %s, by %s (the session allowed CPUs %s of %d); %d threads moved, %d with CPUs of their own left, %d failed",
           when, all ? "the session's and the fast CPUs," : "the session's CPUs,", all ? wide : text, why, text,
           g_cpuOnline, changed, own, failed);
}

// "0-1 2265, 2-4 3149, ..." from the speeds (MHz from kHz, or the capacities as they are)
static void cpuSpeedsText(const long* speed, int online, int kind, char* out, size_t cap) {
    size_t n = 0;
    out[0] = 0;
    for (int c = 0; c < online && n < cap; c++) {
        int e = c;
        while (e + 1 < online && speed[e + 1] == speed[c]) e++;
        long v = kind == CPU_SPEED_FREQ ? (speed[c] + 500) / 1000 : speed[c];
        int w = e > c ? snprintf(out + n, cap - n, "%s%d-%d %ld", n ? ", " : "", c, e, v)
                      : snprintf(out + n, cap - n, "%s%d %ld", n ? ", " : "", c, v);
        if (w < 0) break;
        n += (size_t)w;
        c = e;
    }
}

// Before any thread of the stream: the session's CPUs (carried over the client's own restart in MLXR_SESSION_CPUS,
// since this process may have widened them), the CPUs' speeds and the widened set, whether the row shows, then the
// setting (VR's, until a presenter says otherwise)
static void startCpuCores(int settingOn) {
    cpu_set_t now;
    CPU_ZERO(&now);
    g_cpuSetting = settingOn;
    long online = sysconf(_SC_NPROCESSORS_ONLN);
    if (sched_getaffinity(0, sizeof now, &now) != 0 || online <= 0 || online > CPU_SETSIZE) {
        MLOG_W("cpu: the CPUs allowed could not be read; left as they are");
        xr_app_set_cpu_all_already(1);
        return;
    }
    g_cpuOnline = (int)online;
    int carried = cpuCoresSession(getenv(CPU_CORES_SESSION_ENV), &now, g_cpuOnline, &g_cpuSession);
    char text[64], wide[64], speeds[256];
    cpuCoresText(&g_cpuSession, g_cpuOnline, text, sizeof text);
    long speed[CPU_SETSIZE];
    int kind = cpuCoresReadSpeeds(NULL, g_cpuOnline, speed);
    int added = cpuCoresFastSet(&g_cpuSession, speed, g_cpuOnline, &g_cpuWide);
    cpuCoresText(&g_cpuWide, g_cpuOnline, wide, sizeof wide);
    cpuSpeedsText(speed, g_cpuOnline, kind, speeds, sizeof speeds);
    if (added < 0)
        MLOG_I("cpu: the CPUs' speeds unknown (no cpuinfo_max_freq or cpu_capacity): widened is every CPU, %s", wide);
    else if (added == 0)
        MLOG_I("cpu: %s %s; the session's CPUs %s hold every fast one already: Use all CPU cores changes nothing",
               kind == CPU_SPEED_FREQ ? "highest clocks (MHz)" : "capacities", speeds, text);
    else
        MLOG_I("cpu: %s %s; widened: %s (the session's %s and %d at least as fast as its slowest, never the slowest "
               "cluster)", kind == CPU_SPEED_FREQ ? "highest clocks (MHz)" : "capacities", speeds, wide, text, added);
    int limited = !CPU_EQUAL(&g_cpuWide, &g_cpuSession);
    if (carried) MLOG_I("cpu: the session's CPUs %s, carried over the restart (" CPU_CORES_SESSION_ENV ")", text);
    else if (cpuCoresLimited(&g_cpuSession, g_cpuOnline)) setenv(CPU_CORES_SESSION_ENV, text, 1);
    if (!limited) MLOG_I("cpu: CPUs %s of %d kept (nothing to widen to)", text, g_cpuOnline);
    xr_app_set_cpu_all_already(!limited);   // the Picture tab's row only where the session left fast CPUs out
    applyCpuCores("at the start");
}

// The Picture tab's row changed (config.ini already has it)
static void cpuCoresHook(void* user, int allCores) {
    (void)user;
    g_cpuSetting = allCores;
    applyCpuCores("from the headset");
}

// Native (lane flat-perf): a presenter starts: its CPUs (the setting's, or with MLXR_CPU_FLAT=session the session's
// in Flat); said each time, so one log compares both
static void cpuCoresPresenter(int flat) {
    if (g_cpuFlat == flat) return;
    g_cpuFlat = flat;
    applyCpuCores(flat ? "for Flat" : "for VR");
}

// ---- Native (lane streamtest-160): --stream-test (app/stream_test_run.h) ----

static StreamTestWhy streamTestConnect(StreamTestLink* link) {
    Net* n = &g_net;
    mlxr_error err = { 0 };
    if (!n->haveId) {
        mlxr_set_log(backendLog, NULL);
        n->dir = mlxr_config_dir(&err);
        if (!n->dir || mlxr_identity_load_or_create(n->dir, &n->id, NULL, &err) != MLXR_OK) {
            MLOG_E("identity: %s", err.msg);
            return STREAM_TEST_NO_HOST;
        }
        n->haveId = 1;
        mlxr_hosts_load(n->dir, &n->hosts, &err);
    }
    int pc = -1;
    for (size_t i = 0; i < n->hosts.n && i < LAUNCH_MAX_PCS && pc < 0; i++) {
        mlxr_host_record* r = &n->hosts.v[i];
        if (!strcasecmp(g_args.host, r->name) || !strcasecmp(g_args.host, r->uuid) || !strcmp(g_args.host, r->address)) pc = (int)i;
    }
    if (pc < 0 || !hasCert(n, pc)) return STREAM_TEST_NO_HOST;
    link->server = connectChosen(n, pc, NULL);
    if (!link->server) return STREAM_TEST_UNREACHABLE;
    link->comp = n->comp[pc];
    snprintf(link->address, sizeof(link->address), "%s", n->address[pc]);
    return STREAM_TEST_OK;
}

static void streamTestPrepare(void) {
    openLog();
    startCpuCores(g_settings.cpu_all_cores);
}

static int streamTest(void) {
    int w = 0, h = 0, fps = 0;
    if (g_args.mode && mlxr_parse_mode(g_args.mode, &w, &h, &fps) == MLXR_OK) {
        settings_set_resolution_size(&g_settings, w, h);   // this run's copy: the file stays as it is
        if (g_settings.resolution == SETTINGS_RESOLUTION_CUSTOM) g_settings.aspect = settings_aspect_nearest(w, h);
    }
    StreamTestSetup s = { &g_settings, g_args.headsetHz, g_args.swDecode, streamTestConnect, streamTestPrepare };
    return g_args.streamTestClose ? stream_test_close(&s, g_args.streamTestClose) : stream_test_run(&s);
}

int main(int argc, char** argv) {
    // Native (lane flatfix2): the flat launcher's wrapper set SteamDeck=0 for its own SDL and passes Steam's value
    // here; it goes back before anything reads it (the flat window sets 0 only while its SDL starts)
    const char* deckWas = getenv("MLXR_STEAMDECK_WAS");
    if (deckWas) {
        if (*deckWas) setenv("SteamDeck", deckWas, 1);
        unsetenv("MLXR_STEAMDECK_WAS");
    }
    memset(&g_args, 0, sizeof(g_args));
    g_args.startOnce = -1;
    g_args.startProfile = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--file") && i + 1 < argc) g_args.file = argv[++i];
        else if (!strcmp(argv[i], "--host") && i + 1 < argc) g_args.host = argv[++i];
        else if (!strcmp(argv[i], "--app") && i + 1 < argc) g_args.app = argv[++i];
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc) g_args.mode = argv[++i];
        else if (!strcmp(argv[i], "--bitrate") && i + 1 < argc) g_args.bitrate = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) g_args.seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--h264")) g_args.h264Only = 1;
        else if (!strcmp(argv[i], "--hevc")) g_args.hevcOnly = 1;
        else if (!strcmp(argv[i], "--wake")) g_args.wake = 1;
        else if (!strcmp(argv[i], "--sw-decode")) g_args.swDecode = 1;
        else if (!strcmp(argv[i], "--exit-to-caller")) g_args.exitToCaller = 1;
        else if (!strcmp(argv[i], "--flat-spike")) g_args.flatSpike = 1;
        else if (!strcmp(argv[i], "--flat-vr")) g_args.flatVr = 1;
        else if (!strcmp(argv[i], "--mode-stdin")) g_args.modeStdin = 1;
        else if (!strcmp(argv[i], "--start") && i + 1 < argc) {
            const char* v = argv[++i];
            if (strcmp(v, "vr") && strcmp(v, "flat")) {
                fprintf(stderr, "MLXR_ERROR: --start takes vr or flat\n");
                return EXIT_USAGE;
            }
            g_args.startOnce = !strcmp(v, "flat");
        }
        else if (!strcmp(argv[i], "--start-profile") && i + 1 < argc) {
            const char* v = argv[++i];
            if (strcmp(v, "vr") != 0 && strcmp(v, "flat") != 0) {
                fprintf(stderr, "MLXR_ERROR: --start-profile takes vr or flat\n");
                return EXIT_USAGE;
            }
            g_args.startProfile = !strcmp(v, "flat");
        }
        else if (!strcmp(argv[i], "--spike-vr") && i + 1 < argc) g_args.spikeVr = atof(argv[++i]);
        else if (!strcmp(argv[i], "--spike-resize")) g_args.spikeResize = 1;
        else if (!strcmp(argv[i], "--stream-test")) g_args.streamTest = 1;
        else if (!strcmp(argv[i], "--stream-test-close") && i + 1 < argc) g_args.streamTestClose = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--headset-rate") && i + 1 < argc) g_args.headsetHz = mlxr_fps_clamp(atoi(argv[++i]), MLXR_FPS_CAP);
        else if (!strcmp(argv[i], "--packet-size") && i + 1 < argc) g_args.packetSize = atoi(argv[++i]);
        // Native (lane artemis-settings): the flat launcher's Artemis-style settings
        else if (!strcmp(argv[i], "--virtual-display")) g_args.virtualDisplay = 1;
        else if (!strcmp(argv[i], "--scale-factor") && i + 1 < argc) {
            int v = atoi(argv[++i]);
            g_args.scaleFactor = v < 20 ? 20 : v > 200 ? 200 : v;
        }
        else if (!strcmp(argv[i], "--refresh-rate") && i + 1 < argc) {
            double r = atof(argv[++i]);
            int x = (int)(r * 1000.0 + 0.5);
            if (x > MLXR_MAX_REFRESH_X1000) x = MLXR_MAX_REFRESH_X1000; // the headset's display rate
            g_args.refreshX1000 = x >= 10000 ? x : 0;
        }
        else if (!strcmp(argv[i], "--no-sops")) g_args.noSops = 1;
        else if (!strcmp(argv[i], "--local-audio")) g_args.localAudio = 1;
        else if (!strcmp(argv[i], "--full-range")) g_args.fullRange = 1;
        else if (!strcmp(argv[i], "--clipboard-sync")) g_args.clipboardSync = 1;
        else if (!strcmp(argv[i], "--clipboard-key-stdin")) g_args.clipboardKeyStdin = 1;
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) {
            const char* v = argv[++i];
            if (strcmp(v, "match")) {
                fprintf(stderr, "MLXR_ERROR: --fps takes match (a number goes in --mode)\n");
                return EXIT_USAGE;
            }
            g_args.fpsMatch = 1;
        }
        else if (!strcmp(argv[i], "--no-rumble")) gamepadsSetRumbleEnabled(0);
        else if (!strcmp(argv[i], "--deadzone") && i + 1 < argc) gamepadsSetDeadzone(atoi(argv[++i]));
        else if (!strcmp(argv[i], "--no-mouse-nav-buttons")) evmouse_set_nav_buttons(0);
        else if (!strcmp(argv[i], "--pacing") && i + 1 < argc) {
            const char* v = argv[++i];
            const char* m = !strcmp(v, "latency") ? "0" : !strcmp(v, "smoothness") ? "1" : !strcmp(v, "balanced") ? "2" : NULL;
            if (!m) {
                fprintf(stderr, "MLXR_ERROR: --pacing takes latency, balanced or smoothness\n");
                return EXIT_USAGE;
            }
            setenv("MLXR_VIDEO_PACING", m, 0); // an explicit MLXR_VIDEO_PACING (debugging) wins
        }
        else if (!strcmp(argv[i], "--video-priority") && i + 1 < argc) {
            const char* v = argv[++i];
            if (strcmp(v, "off") && strcmp(v, "nice") && strcmp(v, "rt")) {
                fprintf(stderr, "MLXR_ERROR: --video-priority takes off, nice or rt\n");
                return EXIT_USAGE;
            }
            setenv("MLXR_VIDEO_PRIORITY", v, 0);
        }
        else if (!strcmp(argv[i], "--network") && i + 1 < argc) {
            mlxr_net_pref np;
            g_args.network = argv[++i];
            if (!mlxr_net_pref_parse(g_args.network, &np)) {
                fprintf(stderr, "MLXR_ERROR: --network takes auto, home, adapter or usb\n");
                return EXIT_USAGE;
            }
        }
        else if (!strcmp(argv[i], "--audio") && i + 1 < argc) {
            const char* a = argv[++i];
            if (!strcmp(a, "stereo")) g_args.audio = 0;
            else if (!strcmp(a, "51") || !strcmp(a, "5.1")) g_args.audio = 1;
            else if (!strcmp(a, "71") || !strcmp(a, "7.1")) g_args.audio = 2;
            else {
                fprintf(stderr, "MLXR_ERROR: --audio takes stereo, 51 or 71\n");
                return EXIT_USAGE;
            }
        }
        else {
            fprintf(stderr,
                    "usage: %s                      PC list and app list in the headset\n"
                    "       %s --host NAME|ADDR [--app NAME|ID] [--mode WxHxFPS] [--bitrate KBPS] [--h264|--hevc] [--wake] "
                    "[--sw-decode] [--seconds N]\n"
                    "                  [--exit-to-caller] [--packet-size BYTES] [--audio stereo|51|71]\n"
                    "                  [--virtual-display] [--scale-factor PCT] [--refresh-rate HZ] [--no-sops] [--local-audio]\n"
                    "                  [--pacing latency|balanced|smoothness] [--video-priority off|nice|rt] [--full-range]\n"
                    "                  [--no-rumble] [--deadzone PCT] [--no-mouse-nav-buttons] [--clipboard-sync]\n"
                    "                  [--fps match]\n"
                    "                  [--network auto|home|adapter|usb]\n"
                    "       %s --stream-test --host NAME|ADDR [--mode WxHxFPS] [--headset-rate HZ] [--network ...] [--sw-decode]\n"
                    "       %s --file VIDEO [--sw-decode] [--seconds N]\n",
                    argv[0], argv[0], argv[0], argv[0]);
            return EXIT_USAGE;
        }
    }
    if (g_args.app && !g_args.host) {
        fprintf(stderr, "MLXR_ERROR: --app needs --host\n");
        return EXIT_USAGE;
    }
    if ((g_args.streamTest || g_args.streamTestClose) && (!g_args.host || g_args.file)) {
        fprintf(stderr, "MLXR_ERROR: --stream-test needs --host (and no --file)\n");
        return EXIT_USAGE;
    }
    if (g_args.exitToCaller && (!g_args.host || g_args.file)) {
        fprintf(stderr, "MLXR_ERROR: --exit-to-caller needs --host (and no --file)\n");
        return EXIT_USAGE;
    }
    settings_defaults(&g_settings);
    SettingsLoadInfo info = { 0 };
    int lr = settings_load(&g_settings, NULL, &info);
    xrStreamPrefsFromSettings(&g_settings); // before any stream: one that stays in Flat has no other call of it
    // Native (lane streamtest-160): before the crash marker (a killed test is no crash to offer a report for) and
    // before any thread, since it forks
    if (g_args.streamTest || g_args.streamTestClose) return streamTest();
    // Native (lane sentry-reports): a run that did not end cleanly becomes a crash report (offered in the headset
    // once VR is up, or by the flat launcher when that run never reached VR), then this run's marker and the
    // fatal-signal handler (report/crash.h). Nothing is sent without a press.
    {
        const char* ld = getenv("MLXR_LOG_DIR");
        char logp[512], ver[64];
        if (ld && *ld) snprintf(logp, sizeof(logp), "%s/moonlight.log", ld);
        else snprintf(logp, sizeof(logp), "%s/Games/MoonlightXRNative/moonlight.log", getenv("HOME") ? getenv("HOME") : ".");
        mlxr_crash_take(NULL, "vr", logp);
        mlxr_report_version(ver, sizeof(ver));
        mlxr_crash_start(NULL, "vr", ver);
        mlxr_report_global_init();   // 1.4.0: curl's global setup once, before any thread could send
        xrReportConfigure(g_args.exitToCaller, reportSettings);
#ifdef MLXR_REPORT_TEST_HOOKS
        const char* tc = getenv("MLXR_TEST_CRASH");
        if (tc && !strcmp(tc, "start")) mlxr_crash_test_crash();
#endif
    }
    openLog();
    char cfgPath[512];
    settings_default_path(cfgPath, sizeof(cfgPath));
    MLOG_I("== moonlight-xr starting; config %s: %s (%d set, %d unknown, %d unreadable, %d from config.keep.ini)", cfgPath,
           lr == 0 ? "read" : lr == 1 ? "not there yet, defaults" : "read error", info.applied, info.unknown, info.bad,
           info.kept);
    startCpuCores(g_settings.cpu_all_cores);
    // Native (lane flatfix2): a marker a killed run left is logged and goes (nothing is kept to create that hotspot
    // from); this run's is created again at any exit, and on a fatal signal from the crash handler
    mlxr_hotspot_recover();
    atexit(hotspotAtExit);
    mlxr_crash_in_handler = mlxr_hotspot_fatal_restore;
    // Native (lane hdr10): the GPU device gets what 10-bit needs (VK_EXT_descriptor_buffer) only when a 10-bit setting
    // or MLXR_TEN_BIT asks at the start; a setting turned on later takes effect at the next start
    xr_vk_want_ten_bit(stream_ten_bit_mode(g_settings.ten_bit, g_settings.hdr, getenv("MLXR_TEN_BIT"), 0, 1, 0) > 0);
    if (lr == 1) settings_save(&g_settings, NULL); // a file to edit, every setting commented with its default
    {
        char args[512] = "";
        for (int i = 1; i < argc; i++) {
            strncat(args, " ", sizeof(args) - strlen(args) - 1);
            strncat(args, argv[i], sizeof(args) - strlen(args) - 1);
        }
        MLOG_I("args:%s (SteamAppId %s)", args[0] ? args : " none", getenv("SteamAppId") ? getenv("SteamAppId") : "none");
    }
    if (g_args.flatSpike) {
        int spikeRc = flat_spike_run(g_args.seconds, g_args.spikeVr, g_args.spikeResize);
        xrLogFlush();
        return spikeRc;
    }
    clipboardReadKey(); // native (lane clipseal)
    // Native (lane flatvr-140): flatvr.ini, where this stream starts, whether it can switch
    int fvStartFlat = 0;
    {
        flatvr_prefs_path(g_fvPath, sizeof(g_fvPath));
        flatvr_marker_path(g_fvMarker, sizeof(g_fvMarker));
        int lr2 = flatvr_prefs_load(g_fvPath, &g_fv);
        g_settings.flatvr_start = (int)g_fv.start;   // the Picture tab's rows
        g_settings.flatvr_window = g_fv.flatWindow;
        const char* we = getenv("MLXR_VK_WINDOW_EXTS");
        int asked = g_args.flatVr || g_args.startOnce >= 0 || (we && we[0] == '1');
        g_fvCapable = asked && g_fv.flatWindow;
        if (g_fvCapable) {
            int crashed = access(g_fvMarker, F_OK) == 0;
            const char* why = "";
            fvStartFlat = flatvr_resolve_start(&g_fv, g_args.startOnce, g_args.startProfile, crashed, &why);
            MLOG_I("flatvr: %s (%s; Start Streams In %s, Last Used %s)", fvStartFlat ? "starts in the flat window" : "starts in VR",
                   why, flatvr_start_name(g_fv.start), g_fv.lastFlat ? "Flat" : "VR");
            if (crashed) {
                unlink(g_fvMarker);
                // PROPOSED text
                if (flatvr_crash_start(&g_fv, g_args.startOnce, g_args.startProfile, crashed))
                    xr_app_notice("Started in VR: the last Flat session didn't close properly");
            }
        }
        else {
            MLOG_I("flatvr: VR only (%s)", !asked ? "no --flat-vr: as 1.3.4" : "flat_window = 0 in flatvr.ini");
        }
        if (lr2 < 0) MLOG_W("flatvr: %s unreadable, defaults", g_fvPath);
        xr_app_set_flat_capable(g_fvCapable);
    }
    // The panels' pictures (room thumbnails, the Ko-fi code, the gear) from the
    // installed tree when there is one, else the source tree's
    if (access("assets/images", R_OK) == 0) ui_panels_set_assets_dir("assets");

    frame_slot_init(&g_slot);
    mlxr_reconnect_init(&g_rc);
    presenceInit(&g_pres, g_settings.doff_disconnect, g_settings.idle_disconnect, presenceNowNs());
    VrKeyboardSink sink = { NULL, vrkbKey, vrkbText };
    vrkb_init(&g_vrkb, sink);
    // Native (lane hosttext-160): the keys are the US layout's, so only with the QWERTY letters
    g_vrkb.compose = g_settings.accent_keys && g_settings.keyboard_keymap == KB_MAP_QWERTY;
    g_vrkb.single = g_settings.accent_keys;
    xrPadBridgeSetDisconnectHook(padDisconnectHook, NULL);

    XrAppConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.video = &g_slot;
    cfg.settings = &g_settings;
    cfg.seconds = g_args.seconds;
    cfg.videoFullRange = g_args.fullRange && !g_args.swDecode && !g_args.file;
    settings_resolution(&g_settings, &cfg.videoWidth, &cfg.videoHeight);
    cfg.fps = mlxr_fps_clamp(settings_fps_value(&g_settings), MLXR_FPS_CAP); // the display rate is chosen for a stream we may ask for
    // Native (lane refresh): the display rate is asked for the stream's own rate: --mode's (the flat
    // launcher's choice) or the custom rate; "Match headset" asks for none, so the display stays on
    // the rate SteamVR's per-app setting gave it and the stream follows that
    {
        int mw = 0, mh = 0, mfps = 0;
        if (!g_args.file && g_args.mode && mlxr_parse_mode(g_args.mode, &mw, &mh, &mfps) == MLXR_OK) {
            cfg.fps = mlxr_fps_clamp(mfps, 0);
            // Native (lane aspect-ratio): the picture's shape before the first frame is the size asked for,
            // so the screen restored from config.ini comes up in the stream's own shape
            cfg.videoWidth = mw;
            cfg.videoHeight = mh;
        }
        if (!g_args.file && g_args.refreshX1000 > 0) cfg.fps = mlxr_fps_clamp((g_args.refreshX1000 + 500) / 1000, 0);
        // Native (lane rate-match): --file too, so the desktop mock runs show the display measured
        if (g_args.fpsMatch) cfg.fps = 0;
    }
    // Native (lane aspect-ratio): config.ini's widths are the picture's real width, as older versions keep them; the
    // Size from them, at the picture this stream shows (one eye's of a full-size pair). Nothing is written here, so
    // a version before 1.3.3 finds the file as it left it.
    // native (lane perapp-160): before anything reads the picture or the room, the look of the app about to stream
    xrLookStart(&g_settings);
    {
        int pw, ph;
        // native (lane picture-160): with the 3D off too, when the whole pair is shown (xrPictureShape)
        pictureShownSize(g_settings.screen_shape, g_settings.stereo_source, g_settings.sbs_full, 0, cfg.videoWidth,
                         cfg.videoHeight, &pw, &ph);
        int was = g_settings.screen_width_cm;
        int derived = settings_screen_picture(&g_settings, pw, ph);
        MLOG_I("config: screen %d cm wide at %dx%d, Size %d cm%s", was, pw, ph, g_settings.screen_width_cm,
               derived ? " (from the width: no size_cm that agrees with it)" : "");
    }
    g_reportHz = cfg.fps;   // native (lane sentry-reports)
    {
        char summary[1024];
        reportSettings(summary, sizeof(summary));
        mlxr_crash_note_settings(summary);
    }
    char reportDir[512];
    snprintf(reportDir, sizeof(reportDir), "%s/Games/MoonlightXRNative/reports", getenv("HOME") ? getenv("HOME") : ".");
    mkdir(reportDir, 0755);
    cfg.reportDir = reportDir;
    cfg.hooks = (XrAppHooks){ NULL, pointerHook, mouseMoveHook, buttonHook, scrollHook, keyHook, modifiersHook,
                              statsHook, focusHook, uiHook };
    cfg.hooks.latency = latencyHook;
    cfg.hooks.hud = hudHook;
    cfg.hooks.headYaw = headYawHook;
    cfg.hooks.hscroll = hscrollHook;
    cfg.hooks.bindKey = bindKeyHook;
    cfg.hooks.presence = presenceHook;
    cfg.hooks.hostAction = hostActionHook;   // Native (lane wave4-apollo)
    cfg.hooks.presenterShown = presenterShownHook; // native (lane flatvr-140)
    cfg.hooks.flatVrPrefs = flatVrPrefsHook;
    cfg.hooks.cpuCores = cpuCoresHook;   // native (1.4.0)
    cfg.hooks.flatKey = flatKeyHook;   // native (1.4.0)
    cfg.hooks.flatText = flatTextHook;
    cfg.hooks.steamKey = steamKeyHook;   // native (lane steamkb-160)
    cfg.hooks.steamText = steamTextHook;

    FileSource* src = NULL;
    if (g_args.file) {
        launcher_init_file(&g_launch);
        src = file_source_start(g_args.file, &g_slot, !g_args.swDecode);
        if (!src) {
            mlxr_crash_clean_exit();   // a file that did not open is not a crash
            return 1;
        }
        g_fileHw = !g_args.swDecode;
        atomic_store(&g_streaming, 1);
        if (getenv("MLXR_TEST_VPAD")) gamepadsStart(NULL, NULL); // tests: the pad thread with a virtual pad
        cfg.startStreaming = 1;
    }
    else {
        launcher_init(&g_launch);
        if (g_args.host) {
            g_launch.state = LAUNCH_STARTING; // the worker's autostart decides
            g_launch.ncmd = 0;
        }
        evkbd_set_disconnect_hook(keyDisconnectHook, NULL);
        evkbd_start(sendKey, NULL);
        evmouse_set_log(mouseLog);
        {
            static const EvMouseSink ms = {emMove, emButton, emScroll, emHScroll, emUsed, emMode};
            evmouse_start(&ms, NULL);
        }
        // Native: physical gamepads (SDL2), Start+Select+L1+R1 leaves the stream like gamepad mode's chord
        // Native (lane wave2b-padmouse): a pad as the mouse, its settings, and pad arbitration. The Y button's
        // keyboard hook stays empty until the frame loop has something to toggle the VR keyboard with.
        {
            PadMouseSink pms = { pmMove, pmButton, pmScroll, pmHScroll, pmKey, pmKeyboard, pmMode, NULL };
            gamepadsSetPadMouseSink(&pms);
            gamepadsSetPadMouse(g_settings.pad_mouse_chord, g_settings.pad_mouse_scroll);
            gamepadsSetArbitration(g_settings.pad_arbitration);
            gamepadsSetPadTrackpad(g_settings.pad_trackpad); // native (1.6.0)
            // Native (lane mouse-160): here too, for a run that starts in Flat and never applies VR's settings
            evmouse_set_reverse_scroll(g_settings.reverse_scroll_mouse);
            evmouse_set_swap_buttons(g_settings.swap_mouse_buttons);
            gamepadsSetReverseScroll(g_settings.reverse_scroll_mouse, g_settings.reverse_scroll_sticks);
        }
        gamepadsStart(padDisconnectHook, NULL);
    }
    pthread_t th;
    atomic_store(&g_fvFlat, fvStartFlat != 0); // before the worker, which reads it at the launch
    pthread_create(&th, NULL, worker, NULL);
    // Native (lane flatvr-140): VR and the flat window take turns; a 1.3.4 run is the one VR presenter
    if (g_args.modeStdin) {
        pthread_t st;
        if (pthread_create(&st, NULL, fvStdinThread, NULL) == 0) pthread_detach(st);
    }
    if (getenv("MLXR_TEST_PAD") && getenv("MLXR_TEST_VPAD")) {
        pthread_t pt;
        if (pthread_create(&pt, NULL, padScriptThread, NULL) == 0) pthread_detach(pt);
    }
    if (g_fvCapable && getenv("MLXR_TEST_SWITCH")) {
        pthread_t tt;
        if (pthread_create(&tt, NULL, fvTestThread, NULL) == 0) pthread_detach(tt);
    }
    MlxrFlatVrRun fvRun;
    flatvr_run_init(&fvRun, fvStartFlat);
    int rc;
    for (;;) {
        g_fvRun = fvRun;
        atomic_store(&g_fvFlat, fvRun.flat);
        // Native (lane laser-mouse): the flat window has no free pointer to show: the mouse is the PC's there
        evmouse_pin_hold(fvRun.flat);
        MLOG_I("flatvr: mouse %s", fvRun.flat ? "held pinned to the PC (flat window)" : "pin hold released (VR)");
        if (fvRun.flat) fvSay("to-flat");
        cpuCoresPresenter(fvRun.flat);
        rc = fvRun.flat ? xr_flat_run(&cfg) : xr_app_run(&cfg);
        if (!fvRun.flat) releaseAllInput(); // a macro's key or a lit Ctrl: the stream goes on in Flat, which has neither
        g_fvCapable = g_fvCapable && xr_app_flat_capable();
        if (!g_fvCapable && !fvRun.flat) break;
        MlxrFlatVrNotice fvn = MLXR_FV_NOTICE_NONE;
        MlxrFlatVrNext next = flatvr_run_ended(&fvRun, rc, &fvn);
        xr_app_switch_clear();
        MLOG_I("flatvr: presenter ended (%d): %s", rc,
               next == MLXR_NEXT_QUIT ? "quit" : next == MLXR_NEXT_FAILED ? "failed" : next == MLXR_NEXT_VR ? "VR next" : "Flat next");
        if (next == MLXR_NEXT_QUIT) {
            rc = 0;
            break;
        }
        if (next == MLXR_NEXT_FAILED || atomic_load(&g_workerQuit)) {
            rc = rc == 0 ? 0 : 1;
            break;
        }
        if (fvNoticeText(fvn)) xr_app_notice(fvNoticeText(fvn));
        // The headset-off state is VR's: never carried into the other presenter (sound must not stay muted)
        atomic_store(&g_doffed, 0);
        if (next == MLXR_NEXT_VR) fvBetween(0);
    }
    if (g_fvCapable && rc == 0) unlink(g_fvMarker); // a clean quit
    // Native (lane flatvr-140): from here on only shutting down (the device, the worker, the stream's stop): a
    // force-close of a slow shutdown is not a crash to offer (a fatal signal still is)
    if (rc == 0) mlxr_crash_quitting();
    // Native (lane flatvr-140): the imports let go and the device of the run and the flat window gone before the
    // stream stops below (the decoder must not close under imports; the window before the pad thread's SDL_Quit)
    evmouse_pin_hold(0);
    xr_core_shutdown();

    // Quitting the app ends the stream and the host's session first
    atomic_store(&g_workerQuit, 1);
    if (atomic_load(&g_linkDown)) stream_start_break_off(); // native (1.6.0): a try after a drop may be connecting
    pthread_mutex_lock(&g_lock);
    pthread_cond_signal(&g_wake);
    pthread_mutex_unlock(&g_lock);
    pthread_join(th, NULL);
    if (src) {
        file_source_stop(src);
        atomic_store(&g_streaming, 0);
        gamepadsStop(); // started only for MLXR_TEST_VPAD
    }
    else {
        stopStream(&g_net, 1);
        evkbd_set_active(0);
        evkbd_stop();
        evmouse_set_active(0);
        evmouse_stop();
        gamepadsSetActive(0);
        gamepadsStop();
    }
    for (int i = 0; i < LAUNCH_MAX_PCS; i++)
        if (g_net.srv[i]) mlxr_server_free(g_net.srv[i]);
    free(g_net.rtsp);
    mlxr_hosts_free(&g_net.hosts);
    if (g_net.haveId) mlxr_identity_free(&g_net.id);
    OPENSSL_cleanse(g_clipKey, sizeof(g_clipKey)); // native (lane clipseal)
    free(g_net.dir);
    frame_slot_destroy(&g_slot);
    if (g_fresh.want) freshProcess(argc, argv); // native (1.3.4): returns only when it could not
    if (g_args.exitToCaller) {
        // What the flat launcher is told: 0 for a normal end (the bar's exit, SteamVR quitting),
        // else a code and, on stderr, one "MLXR_ERROR: message" line
        pthread_mutex_lock(&g_exitLock);
        if (atomic_load(&g_exitSet)) {
            rc = atomic_load(&g_exitCode);
        }
        else if (rc != 0) {
            rc = EXIT_FAILED;
            snprintf(g_exitMsg, sizeof(g_exitMsg), "%s",
                     "The VR session could not start (is SteamVR running with the headset on? see moonlight.log)");
        }
        pthread_mutex_unlock(&g_exitLock);
        MLOG_I("== moonlight-xr exits to its caller (%d%s%s)", rc, g_exitMsg[0] ? ": " : "", g_exitMsg);
        xrLogFlush();
        if (rc != 0 && g_exitMsg[0]) fprintf(stderr, "MLXR_ERROR: %s\n", g_exitMsg);
        if (atomic_load(&g_doffed)) fprintf(stderr, "MLXR_HEADSET_OFF\n"); // the launcher doesn't judge its window by it
        if (rc == EXIT_STREAM_ENDED && atomic_load(&g_streamSlept)) fprintf(stderr, "MLXR_SLEPT: the headset slept during the stream\n");
        fflush(stderr);
        mlxr_crash_clean_exit();   // native (lane sentry-reports)
        return rc;
    }
    MLOG_I("== moonlight-xr exits (%d)", rc);
    xrLogFlush();
    mlxr_crash_clean_exit();   // native (lane sentry-reports)
    return rc;
}
