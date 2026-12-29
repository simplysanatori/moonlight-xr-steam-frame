// Moonlight XR Native: one streaming session over moonlight-common-c. GPLv3.
#pragma once
#include <Limelight.h>
#include <stdint.h>

#include "frame_slot.h"

typedef struct StreamOptions {
    int width, height, fps;
    int bitrateKbps;
    int allowHevc;          // offer HEVC 8-bit as well as H.264
    int audioConfiguration; // AUDIO_CONFIGURATION_* (stereo for now)
    int remote;             // STREAM_CFG_LOCAL / REMOTE / AUTO
} StreamOptions;

// Fills a STREAM_CONFIGURATION, including a fresh remote-input AES key and IV
// (the launch request sends them to the host as rikey / rikeyid).
void stream_make_config(const StreamOptions* opt, STREAM_CONFIGURATION* cfg);

typedef struct StreamHost {
    const char* address;
    const char* appVersion;   // serverinfo appversion
    const char* gfeVersion;   // may be NULL
    const char* rtspUrl;      // from the launch/resume response, may be NULL
    int codecModeSupport;     // serverinfo ServerCodecModeSupport
} StreamHost;

// Starts the stream; decoded video goes to `video`. audio may be NULL (no sound).
// Returns 0 on success.
int stream_start(const StreamHost* host, STREAM_CONFIGURATION* cfg, FrameSlot* video,
                 PAUDIO_RENDERER_CALLBACKS audio, void* audioContext);
void stream_stop(void);
// Native (1.6.0): breaks off a stream_start that is still connecting (any thread); it then fails, or the stop that has
// to follow ends what came up. Nothing when none is.
void stream_start_break_off(void);
// Native (lane flat-input): where the bitrate in the next stream_start's configuration came from, for its "starting
// stream" log line ("the flat launcher's Video bitrate (--bitrate)"); NULL or "" leaves it out
void stream_set_bitrate_source(const char* why);
// Native (lane streaming-160): the next streams run at a lowered bitrate (lower_rate.h); the stats say so
void stream_set_bitrate_lowered(int on);
// Native (lane av1): the video formats a stream offers. settingsCodec is the [stream] codec (0 auto, 1 AV1, 2 HEVC,
// 3 H.264); the --h264 / --hevc flags force the same. H.264 is always in; HEVC unless H.264 is forced; AV1 only when
// nothing is forced, software decoding is off and the headset's decoder lists AV1 (the bundled FFmpeg cannot decode it).
int stream_offer_formats(int settingsCodec, int argH264, int argHevc, int swDecode, int hwHasAv1);
// Native (lane hdr10): whether a stream asks for 10-bit: 0 no, 1 10-bit (SDR unless the PC's display is in HDR),
// 2 10-bit and HDR (hdrMode=1 at launch). env is MLXR_TEN_BIT ("0", "1" or "2" overrides the two settings; NULL
// or anything else leaves them). Never with software decoding, without the GPU's 10-bit check passed, or after a
// 10-bit failure this run.
int stream_ten_bit_mode(int settingTenBit, int settingHdr, const char* env, int swDecode, int gpuReady, int failed);
// The formats with the 10-bit ones added for a mode above 0: HEVC Main10 with HEVC, AV1 Main10 only with AV1
// Main8 (NVENC: HEVC Main10 from Pascal on, AV1 10-bit from Ada on).
int stream_offer_ten_bit(int formats, int mode);
// The decoder (an mlxr_codec value, video/v4l2_decoder.h) for the videoFormat the host negotiated.
int stream_codec_for_format(int videoFormat);
// Hardware (V4L2) decode on by default; off = FFmpeg software decode.
void stream_set_hw_decode(int on);
// Artemis/Apollo-compatible microphone passthrough (call before stream_start;
// runtime mute/unmute safe from any thread).
void stream_set_mic_enabled(int on);
void stream_set_mic_muted(int muted);
// Closes the hardware decoder; call after xr_app_run returned and after stream_stop.
void stream_close_video(void);
int stream_running(void);   // 1 while connected
int stream_failed(void);    // 1 once the connection has terminated or failed
// Native (lane wave3-session): the code moonlight-common-c ended the connection with (ML_ERROR_*, an errno
// for a socket failure, 0 for the host's graceful end); 0 until it has terminated. Reset by stream_start.
int stream_termination_code(void);

// Native (lane wave4-apollo): runs Apollo's server command number `index` (its place in the host's
// <ServerCommand> list, backend.h mlxr_server_cmd_resolve) over the control stream. 1 if the request
// went to the host, 0 if there is no stream or the host's control stream cannot carry it. The host gives
// no answer; whether it ran is for the host to say (its permission and its command list decide).
int stream_exec_server_cmd(int index);

// Input from the frame loop (no-ops when not connected).
void stream_pointer(int x, int y, int w, int h);
void stream_button(int button, int down);
void stream_scroll(int amount);
void stream_hscroll(int amount); // high-res horizontal wheel, 120 per notch
// Relative mouse motion (head aim)
void stream_mouse_move(int dx, int dy);
void stream_stats(char* buf, int len);
// Native (lane av-latency): per-window video latency parts the host and the
// network add (host encode as Sunshine reports it, time to receive a frame,
// wait in common-c's queue) and the RTT variance; resets the window.
void stream_latency_line(char* buf, int len);
// Native (lane netpath-quality): the figures of the stream so far (all windows): frames received and
// lost on the network, arrival jitter and the last RTT. Call before stream_stop. 0 when no frame was seen.
typedef struct StreamNetFigures {
    uint64_t framesReceived, framesLost;
    double jitterMs;
    uint32_t rttMs;
} StreamNetFigures;
int stream_network_figures(StreamNetFigures* out);
// Native (lane wave1-failover): what the path failover (stream/failover.h) reads. The monotonic millisecond
// (CLOCK_MONOTONIC) at which the running stream connected, 0 when none is.
uint64_t stream_connected_ms(void);
// The loss bursts of the last windowMs, closed ones and the one still open (backend/failover.h). 1 while a stream
// runs, else 0.
struct mlxr_failover_window;
int stream_loss_window(uint64_t windowMs, struct mlxr_failover_window* out);
// The stream is about to move from one network path to another: the burst still open is written to the log now,
// with the move named at its end ("... ; network path switched from Wi-Fi to the USB cable"), and not again.
void stream_note_path_switch(const char* from, const char* to);
// Native (lane wave3-hud): the stream's running totals for the in-headset HUD and the slow connection badge
// (xr_hud.h). Unlike stream_latency_line it resets nothing, so any number of readers can take windows of it.
// 1 with *out filled while connected, else 0 (udpDrops is left for the caller: it is the kernel's counter).
struct MlxrHudCum;
int stream_hud(struct MlxrHudCum* out);
