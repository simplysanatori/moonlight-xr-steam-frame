// Moonlight XR Native (lane streamtest-160): see stream_test_run.h. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "stream_test_run.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <libavutil/frame.h>

#include "../backend/backend_limelight.h"
#include "../backend/hotspot.h"
#include "../backend/netdiag.h"
#include "../backend/netpath.h"
#include "../stream/commonc_ext.h"
#include "../stream/hw_video.h"
#include "../stream/pacer.h"
#include "../stream/session.h"
#include "../stream/stream_test.h"
#include "../xr/core/xr_abr.h"
#include "../xr/core/xr_hud.h"
#include "../xr/mlxr_log.h"

#define FIRST_FRAME_MS 6000     // the stream is up and no picture came
#define CONNECT_MS 12000        // then the connection is broken off
#define LATE_OPEN_MS 15000      // a Desktop asked for with no answer may still come up this long after
#define CLOSE_MS 60000          // how long a PC that stopped answering is asked to close the Desktop
#define CHILD_GRACE_MS 25000    // from a cancel, or past the longest run, until the child is killed

void xrLogFlush(void);   // xr/xr_log.c (its header, xr_renderer.h, is the headset's)

// What both processes know. The child writes `app` and `opened` before it asks the PC to open anything.
enum { OPENED_NOT = 0, OPENED_ASKED, OPENED };   // ASKED: no answer (yet)
typedef struct Shared {
    atomic_int app;
    atomic_int opened;
    atomic_int why;    // StreamTestWhy the child ended with
} Shared;

static Shared* g_shared;
static atomic_int g_cancel;
static volatile sig_atomic_t g_child;
static int g_warmMs = 1500, g_measureMs = 6000, g_budgetMs = 90000;

static int64_t nowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint64_t nowNs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void sleepMs(int ms) {
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

// One write for the line, so the log's own (a terminal's) never lands inside it. A reader that is gone is a cancel.
static void say(const char* fmt, ...) {
    char line[640] = "MLXR_TEST ";
    size_t at = strlen(line);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + at, sizeof(line) - at - 1, fmt, ap);
    va_end(ap);
    if (strncmp(line + at, "tick", 4) != 0) MLOG_I("stream test: %s", line + at);
    strcat(line, "\n");
    size_t len = strlen(line), done = 0;
    while (done < len) {
        ssize_t w = write(STDOUT_FILENO, line + done, len - done);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            atomic_store(&g_cancel, 1);
            return;
        }
        done += (size_t)w;
    }
}

static const char* whyWord(int why) {
    static const char* const words[] = { "ok",     "no_host", "unreachable", "busy",      "no_desktop", "launch",
                                         "lost",   "taken",   "cancelled",   "decoder",   "crashed" };
    return why >= 0 && why < (int)(sizeof(words) / sizeof(*words)) ? words[why] : "crashed";
}

static const char* pathWord(int kind) {
    switch (kind) {
    case MLXR_ABR_WIFI: return "wifi";
    case MLXR_ABR_ADAPTER: return "adapter";
    case MLXR_ABR_WIRED: return "wired";
    case MLXR_ABR_USB: return "usb";
    default: return "unknown";
    }
}

// ---- the child: one try after another -------------------------------------------------

typedef struct Child {
    const StreamTestSetup* s;
    StreamTestLink link;
    FrameSlot slot;
    MlxrStPlan plan;
    int64_t startMs;
    int pct;
} Child;

static void tick(Child* c) {
    int pct = (int)((nowMs() - c->startMs) * 100 / g_budgetMs);
    if (pct > 99) pct = 99;
    if (pct <= c->pct) return;
    c->pct = pct;
    say("tick pct=%d", pct);
}

// LiStartConnection blocks: this breaks it off on a cancel, or when it has taken too long
typedef struct Watch {
    pthread_t thread;
    atomic_int done;
} Watch;

static void* watchMain(void* arg) {
    Watch* w = arg;
    int64_t start = nowMs();
    while (!atomic_load(&w->done)) {
        if (atomic_load(&g_cancel) || nowMs() - start > CONNECT_MS) {
            LiInterruptConnection();
            break;
        }
        sleepMs(50);
    }
    return NULL;
}

// The decoder's pictures are taken and let go, as fast as they come
typedef struct Taken {
    uint64_t n;
    double msSum;
} Taken;

static void takePictures(Child* c, Taken* t) {
    HwVideo* hw = hw_video_current();
    if (hw) {
        if (hw_video_format_change_pending(hw)) hw_video_format_change_done(hw);   // nothing here holds its frames
        mlxr_vframe f;
        while (hw_video_take_refresh(hw, MLXR_PACE_NEWEST, 0, nowNs(), &f)) hw_video_release(hw, &f);
        return;
    }
    AVFrame* f = frame_slot_take(&c->slot);
    if (!f) return;
    pthread_mutex_lock(&c->slot.lock);
    t->msSum += c->slot.lastDecodeMs;
    pthread_mutex_unlock(&c->slot.lock);
    t->n++;
    av_frame_free(&f);
}

static void readCounters(Child* c, const Taken* t, uint64_t slotStart, MlxrStCounters* out) {
    MlxrHudCum h;
    memset(out, 0, sizeof(*out));
    stream_hud(&h);
    out->ms = nowMs();
    out->received = h.frames;
    out->lost = h.lost;
    out->bytes = h.bytes;
    out->hostMsSum = h.hostMsSum;
    out->hostN = h.hostN;
    out->rttMs = h.rttMs ? h.rttMs : -1;
    out->jitterMs = h.rttMs ? h.rttVarMs : -1;
    out->codec = h.codec;
    mlxrVideoPacketCounts(&out->packetsExpected, &out->packetsReceived);
    HwVideo* hw = hw_video_current();
    if (hw) {
        HwVideoStats st;
        hw_video_stats(hw, &st);
        out->decoded = st.frames;
        out->decodeN = st.takenTimed;
        out->decodeMsSum = (double)st.decodeNsSum / 1e6;
    }
    else {
        pthread_mutex_lock(&c->slot.lock);
        out->decoded = c->slot.produced - slotStart;
        pthread_mutex_unlock(&c->slot.lock);
        out->decodeN = t->n;
        out->decodeMsSum = t->msSum;
    }
}

// Streams one mode with what the PC answered, and measures it
static void measure(Child* c, MlxrStResult* r, const mlxr_launch_params* lp, const char* rtsp, int* closedThere) {
    SERVER_INFORMATION si;
    STREAM_CONFIGURATION cfg;
    mlxr_fill_server_info(&si, c->link.address, &c->link.comp, rtsp);
    mlxr_fill_stream_config(&cfg, lp);
    cfg.bitrate = r->mode.kbps;   // this try's own, not the connection's row (xrStreamBitrate)
    cfg.packetSize = 1392;
    cfg.streamingRemotely = STREAM_CFG_AUTO;
    // H.264 is always offered: every PC sends it, and one that sends it when asked for another shows in the result
    cfg.supportedVideoFormats = VIDEO_FORMAT_H264 | (r->mode.codec == MLXR_ST_HEVC  ? VIDEO_FORMAT_H265
                                                     : r->mode.codec == MLXR_ST_AV1 ? VIDEO_FORMAT_AV1_MAIN8
                                                                                    : 0);
    cfg.colorSpace = COLORSPACE_REC_709;
    cfg.colorRange = COLOR_RANGE_LIMITED;
    cfg.encryptionFlags = ENCFLG_ALL;
    StreamHost host = { si.address, si.serverInfoAppVersion, si.serverInfoGfeVersion, si.rtspSessionUrl,
                        si.serverCodecModeSupport };
    stream_set_bitrate_source("the stream test");
    stream_set_hw_decode(!c->s->swDecode);
    mlxrVideoPacketCount(1);

    pthread_mutex_lock(&c->slot.lock);
    uint64_t slotStart = c->slot.produced;
    pthread_mutex_unlock(&c->slot.lock);
    Watch w;
    atomic_init(&w.done, 0);
    int watching = pthread_create(&w.thread, NULL, watchMain, &w) == 0;
    int up = stream_start(&host, &cfg, &c->slot, NULL, NULL) == 0;
    atomic_store(&w.done, 1);
    if (watching) pthread_join(w.thread, NULL);
    // Without the headset's own decoder the numbers would be the software decoder's
    if (up && !c->s->swDecode && hw_video_current() == NULL) {
        MLOG_W("stream test: no hardware decoder for %s", mlxr_st_codec_name(r->mode.codec));
        up = 0;
    }

    MlxrStMeter meter;
    MlxrStCounters now;
    Taken taken = { 0, 0 };
    mlxr_st_meter_reset(&meter);
    int64_t began = nowMs(), firstMs = 0, nextRead = 0;
    int ended = 0, changed = 0;
    while (up && !atomic_load(&g_cancel)) {
        takePictures(c, &taken);
        int64_t t = nowMs();
        if (stream_failed() || !stream_running()) {
            ended = 1;
            break;
        }
        if (t >= nextRead) {
            nextRead = t + 250;
            tick(c);
            readCounters(c, &taken, slotStart, &now);
            if (now.codec && now.codec != r->mode.codec) {   // settled before the video starts
                changed = 1;
                break;
            }
            if (!firstMs) {
                // packets, not whole frames: a link may lose some of every one
                if (now.packetsReceived > 0) firstMs = t;
                else if (t - began > FIRST_FRAME_MS) break;
            }
            else if (t - firstMs >= g_warmMs) {
                mlxr_st_meter_add(&meter, &now);
                mlxr_st_meter_read(&meter, &r->m);
                if (r->m.ms >= g_measureMs || mlxr_st_clearly_bad(&r->mode, &r->m)) break;
            }
        }
        sleepMs(1);
    }
    *closedThere = ended && stream_termination_code() == ML_ERROR_GRACEFUL_TERMINATION;
    stream_stop();
    stream_close_video();
    mlxrVideoPacketCount(0);
    AVFrame* left = frame_slot_take(&c->slot);
    if (left) av_frame_free(&left);
    mlxr_st_judge(r, up && !ended && firstMs != 0);
    // the connection was there and broke under this much video
    if (ended && firstMs && !*closedThere) r->verdict = MLXR_ST_NETWORK;
    if (changed) r->verdict = MLXR_ST_CHANGED;
}

// Asks the PC what it runs; it gets a few seconds to answer
static int lookAgain(Child* c) {
    mlxr_error err = { 0 };
    for (int i = 0; i < 4 && !atomic_load(&g_cancel); i++) {
        if (i) sleepMs(1000);
        // only over HTTPS: the plain answer is for a client the PC does not know, and may not say what runs
        if (mlxr_server_get_info(c->link.server, true, &c->link.comp, NULL, &err) == MLXR_OK && c->link.comp.via_https) return 1;
        MLOG_W("stream test: the PC did not answer: %s", err.msg);
    }
    return 0;
}

static int busy(const mlxr_computer* comp) {
    size_t n = strlen(comp->state);
    return comp->current_game != 0 || (n >= 12 && !strcmp(comp->state + n - 12, "_SERVER_BUSY"));
}

// The Desktop opened, or taken up again for the next try, with this try's mode
static StreamTestWhy openDesktop(Child* c, int app, const mlxr_launch_params* lp, char** rtsp) {
    mlxr_error err = { 0 };
    for (int i = 0; i < 4; i++) {
        if (i) sleepMs(1000);
        if (atomic_load(&g_cancel)) return STREAM_TEST_CANCELLED;
        if (!lookAgain(c)) return atomic_load(&g_cancel) ? STREAM_TEST_CANCELLED : STREAM_TEST_LOST;
        int opened = atomic_load(&g_shared->opened);
        if (c->link.comp.current_game != 0 && (!opened || c->link.comp.current_game != app)) {
            atomic_store(&g_shared->opened, OPENED_NOT);   // what we opened is gone, and what runs is not ours
            return opened ? STREAM_TEST_TAKEN : STREAM_TEST_BUSY;
        }
        if (c->link.comp.current_game == app) {
            if (mlxr_server_start_app(c->link.server, true, app, lp, rtsp, &err) == MLXR_OK) return STREAM_TEST_OK;
            // the last try's stream may not be gone yet on the PC
            MLOG_W("stream test: resume refused: %s", err.msg);
            continue;
        }
        // Nothing runs: the first time, or a PC that ends the app when its client leaves. Never /resume here, which
        // would take up something started since.
        atomic_store(&g_shared->app, app);
        atomic_store(&g_shared->opened, OPENED_ASKED);
        say("opening app=%d", app);
        if (mlxr_server_start_app(c->link.server, false, app, lp, rtsp, &err) == MLXR_OK) {
            atomic_store(&g_shared->opened, OPENED);
            return STREAM_TEST_OK;
        }
        MLOG_W("stream test: launch refused: %s", err.msg);
        // An answer that says no: nothing was opened. No answer: it may have been, and is closed at the end.
        if (err.code == MLXR_E_HTTP) atomic_store(&g_shared->opened, OPENED_NOT);
        return STREAM_TEST_LAUNCH;
    }
    return STREAM_TEST_LAUNCH;
}

static int findDesktop(Child* c) {
    mlxr_app* apps = NULL;
    size_t n = 0;
    mlxr_error err = { 0 };
    int id = 0;
    if (mlxr_server_get_apps(c->link.server, &apps, &n, &err) != MLXR_OK) return -1;
    for (size_t i = 0; i < n && !id; i++) {
        const char* a = apps[i].name ? apps[i].name : "";
        while (*a == ' ') a++;
        size_t len = strlen(a);
        while (len && a[len - 1] == ' ') len--;
        if (len == 7 && !strncasecmp(a, "Desktop", 7)) id = apps[i].id;
    }
    mlxr_apps_free(apps, n);
    return id;
}

static void setupPlan(Child* c, int kind) {
    const StreamTestSetup* s = c->s;
    MlxrStSetup ps;
    memset(&ps, 0, sizeof(ps));
    ps.hz = s->hz > 0 ? s->hz : 90;
    ps.capKbps = mlxr_st_cap_kbps(kind);
    ps.usualKbps = settings_default_bitrate_kbps;
    ps.budgetMs = g_budgetMs;
    ps.tryMs = g_warmMs + g_measureMs + 1500;
    int scm = c->link.comp.server_codec_mode_support;
    if ((scm & SCM_MASK_H264) || !scm) ps.codecs |= MLXR_ST_BIT(MLXR_ST_H264);
    if (scm & SCM_HEVC) ps.codecs |= MLXR_ST_BIT(MLXR_ST_HEVC);
    if (scm & SCM_AV1_MAIN8) ps.codecs |= MLXR_ST_BIT(MLXR_ST_AV1);
    if (s->swDecode) ps.codecs &= ~MLXR_ST_BIT(MLXR_ST_AV1);
    else {
        if (!mlxr_vdec_supports(MLXR_CODEC_H264)) ps.codecs &= ~MLXR_ST_BIT(MLXR_ST_H264);
        if (!mlxr_vdec_supports(MLXR_CODEC_HEVC)) ps.codecs &= ~MLXR_ST_BIT(MLXR_ST_HEVC);
        if (!mlxr_vdec_supports(MLXR_CODEC_AV1)) ps.codecs &= ~MLXR_ST_BIT(MLXR_ST_AV1);
    }
    int list[32], w[32], h[32], n = 0;
    int have = settings_aspect_presets(s->settings->aspect, list, 32);
    for (int i = 0; i < have && i < 32; i++) {
        const SettingsResolution* r = &SETTINGS_RESOLUTION_PRESETS[list[i]];
        if (settings_resolution_limit(r->width, r->height, 0) != SETTINGS_SIZE_OK) continue;
        w[n] = r->width;
        h[n++] = r->height;
    }
    ps.nSizes = mlxr_st_pick_sizes(w, h, n, ps.width, ps.height);
    mlxr_st_plan_init(&c->plan, &ps);
}

static void sayPick(const MlxrStPlan* p, const char* kind, int i) {
    if (i < 0) return;
    char text[512];
    mlxr_st_result_text(&p->r[i], text, sizeof(text));
    say("pick kind=%s n=%d %s", kind, i + 1, text);
}

static StreamTestWhy runTries(Child* c) {
    StreamTestWhy why = c->s->connect(&c->link);
    if (why != STREAM_TEST_OK) return why;
    if (!c->link.comp.paired || !c->link.comp.via_https) return STREAM_TEST_NO_HOST;
    if (busy(&c->link.comp)) return STREAM_TEST_BUSY;
    int app = findDesktop(c);
    if (app < 0) return STREAM_TEST_UNREACHABLE;
    if (app == 0) return STREAM_TEST_NO_DESKTOP;
    int kind = mlxr_net_kind_for_address(c->link.address);
    setupPlan(c, kind);
    if (!c->plan.s.codecs || !c->plan.s.nSizes) return STREAM_TEST_NO_DECODER;
    say("start path=%s hz=%d seconds=%d", pathWord(kind), c->plan.s.hz, g_budgetMs / 1000);

    // As around a stream, once for the whole run
    mlxr_wifi_ps_guard ps;
    static mlxr_hotspot_guard hotspot;
    memset(&ps, 0, sizeof(ps));
    mlxr_wifi_ps_begin(&ps, c->link.address);
    mlxr_hotspot_begin(&hotspot, c->link.address, c->s->settings->hotspot_off != 0);
    c->startMs = nowMs();
    say("tick pct=0");
    MlxrStResult r;
    while (!atomic_load(&g_cancel) && mlxr_st_plan_next(&c->plan, (int)(nowMs() - c->startMs), &r)) {
        char text[128];
        mlxr_st_mode_text(&r.mode, text, sizeof(text));
        mlxr_launch_params lp;
        mlxr_launch_params_init_ll(&lp);
        lp.width = r.mode.width;
        lp.height = r.mode.height;
        lp.fps = r.mode.fps;
        lp.max_fps = MLXR_FPS_CAP;
        lp.is_gfe = c->link.comp.is_nvidia;
        lp.sops = false;          // the PC's display and its sound stay as they are
        lp.local_audio = true;
        char* rtsp = NULL;
        why = openDesktop(c, app, &lp, &rtsp);
        if (why != STREAM_TEST_OK) {
            free(rtsp);
            break;
        }
        say("try n=%d %s", c->plan.n + 1, text);
        int closedThere = 0;
        measure(c, &r, &lp, rtsp, &closedThere);
        free(rtsp);
        if (atomic_load(&g_cancel)) break;
        if (closedThere) {   // somebody closed it on the PC: it is not opened again
            why = STREAM_TEST_TAKEN;
            break;
        }
        mlxr_st_plan_add(&c->plan, &r);
        char full[512];
        mlxr_st_result_text(&r, full, sizeof(full));
        say("result n=%d %s", c->plan.n, full);
    }
    mlxr_wifi_ps_end(&ps);
    mlxr_hotspot_end(&hotspot);
    if (atomic_load(&g_cancel)) return STREAM_TEST_CANCELLED;
    if (why != STREAM_TEST_OK) return why;
    MlxrStPicks k;
    mlxr_st_pick(&c->plan, &k);
    if (k.balanced < 0) {
        say("none limit=%s", mlxr_st_verdict_name(k.limit));
        return STREAM_TEST_OK;
    }
    sayPick(&c->plan, "latency", k.latency);
    sayPick(&c->plan, "balanced", k.balanced);
    sayPick(&c->plan, "picture", k.picture);
    return STREAM_TEST_OK;
}

// ---- both: signals, and the Desktop closed again --------------------------------------

static void onStop(int sig) {
    (void)sig;
    atomic_store(&g_cancel, 1);
    if (g_child > 0) kill((pid_t)g_child, SIGTERM);
}

// A crash of the child: the hotspot comes back (async-signal-safe), then the signal does what it does
static void onCrash(int sig) {
    mlxr_hotspot_fatal_restore();
    raise(sig);   // SA_RESETHAND: the default now
}

static void catchStops(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = onStop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
}

// 1: the PC does not run `app` (any more); 0: it could not be told to close it
static int closeDesktop(const StreamTestSetup* s, int app, int answered) {
    int64_t began = nowMs(), until = began + CLOSE_MS;
    for (;;) {
        StreamTestLink link;
        memset(&link, 0, sizeof(link));
        if (s->connect(&link) == STREAM_TEST_OK && link.comp.via_https) {
            mlxr_error err = { 0 };
            int runs = link.comp.current_game;
            if (runs != app && (answered || runs != 0 || nowMs() - began >= LATE_OPEN_MS)) {
                return 1;   // gone, or another app: that one is not ours to close
            }
            if (runs == app && mlxr_server_quit_app(link.server, &err) == MLXR_OK) return 1;
            if (runs == app) MLOG_W("stream test: the PC did not close the Desktop: %s", err.msg);
        }
        if (nowMs() >= until) return 0;
        sleepMs(2000);
    }
}

static int closeOurs(const StreamTestSetup* s) {
    return closeDesktop(s, atomic_load(&g_shared->app), atomic_load(&g_shared->opened) == OPENED);
}

static int childMain(const StreamTestSetup* s, pid_t parent) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    if (getppid() != parent) atomic_store(&g_cancel, 1);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = onCrash;
    sa.sa_flags = SA_RESETHAND | SA_NODEFER;
    static const int fatal[] = { SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL };
    for (unsigned i = 0; i < sizeof(fatal) / sizeof(*fatal); i++) sigaction(fatal[i], &sa, NULL);
    s->prepare();
    mlxr_hotspot_recover();
    static Child c;
    c.s = s;
    frame_slot_init(&c.slot);
    StreamTestWhy why = runTries(&c);
    atomic_store(&g_shared->why, why);
    // The parent closes the Desktop; without one (killed) it is up to this process
    if (getppid() != parent && atomic_load(&g_shared->opened)) closeOurs(s);
    xrLogFlush();
    return 0;
}

static int exitCode(int why) {
    return why == STREAM_TEST_OK ? 0 : why == STREAM_TEST_UNREACHABLE ? 3 : why == STREAM_TEST_NO_HOST ? 4 : 1;
}

int stream_test_run(const StreamTestSetup* s) {
    const char* ms = getenv("MLXR_STREAM_TEST_MS");   // tests: "warm-up,measuring,whole run"
    if (ms && *ms && (sscanf(ms, "%d,%d,%d", &g_warmMs, &g_measureMs, &g_budgetMs) != 3 || g_budgetMs < 1)) {
        g_warmMs = 1500;
        g_measureMs = 6000;
        g_budgetMs = 90000;
    }
    g_shared = mmap(NULL, sizeof(*g_shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (g_shared == MAP_FAILED) return 1;
    atomic_store(&g_shared->why, STREAM_TEST_CRASHED);
    catchStops();
    pid_t self = getpid(), child = fork();
    if (child < 0) return 1;
    if (child == 0) _exit(childMain(s, self));
    g_child = child;
    if (atomic_load(&g_cancel)) kill(child, SIGTERM);   // one that came before g_child was set

    int64_t killAt = nowMs() + g_budgetMs + CHILD_GRACE_MS + 60000;
    int status = 0, cancelSeen = 0;
    while (waitpid(child, &status, WNOHANG) == 0) {
        if (atomic_load(&g_cancel) && !cancelSeen) {
            cancelSeen = 1;
            kill(child, SIGTERM);
            killAt = nowMs() + CHILD_GRACE_MS;
        }
        if (nowMs() > killAt) kill(child, SIGKILL);
        sleepMs(50);
    }
    g_child = 0;
    int why = atomic_load(&g_shared->why);
    int asked = atomic_load(&g_cancel);
    if (why == STREAM_TEST_CRASHED && asked) why = STREAM_TEST_CANCELLED;
    if (why != STREAM_TEST_OK) say("error why=%s", whyWord(why));
    if (WIFSIGNALED(status)) say("child signal=%d", WTERMSIG(status));
    const char* closed = "none";
    if (atomic_load(&g_shared->opened)) {
        say("closing");
        s->prepare();
        closed = closeOurs(s) ? "yes" : "no";
    }
    say("end closed=%s", closed);
    xrLogFlush();
    return exitCode(why);
}

int stream_test_close(const StreamTestSetup* s, int appId) {
    catchStops();
    s->prepare();
    int ok = closeDesktop(s, appId, 0);
    say("end closed=%s", ok ? "yes" : "no");
    xrLogFlush();
    return ok ? 0 : 1;
}
