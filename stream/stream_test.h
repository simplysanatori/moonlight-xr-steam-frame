// Moonlight XR Native (lane streamtest-160): the stream test's plan, measuring and ranking. Which settings to try
// next, what the counters of one try say, and which three of the tries to offer. No network, no decoder, no headset
// and no clock of its own, so a test drives all of it; app/stream_test_run.c does the streaming. The measures, the
// limits' order and the three scores are after Moonlight XR's Calibration.java. GPLv3.
//
// A still desktop sends little video. A try on one says nothing about the bitrate or the frame rate, so each result
// carries what was not proven, a rate is only raised after one that was, and an unproven try is only offered when
// there is no proven one.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The codecs, by xr/core/xr_hud.h's MLXR_HUD_CODEC_* numbers
#define MLXR_ST_H264 1
#define MLXR_ST_HEVC 2
#define MLXR_ST_AV1 3
#define MLXR_ST_BIT(codec) (1u << (codec))

#define MLXR_ST_MAX_SIZES 3
#define MLXR_ST_MAX_TRIES 12
#define MLXR_ST_WISHES 9

// Shares and limits (see the .c for where each is used)
#define MLXR_ST_RATE_SHARE 0.85      // received fps that proves the frame rate
#define MLXR_ST_BITRATE_SHARE 0.35   // of the asked bitrate that proves it (Calibration.java's)
#define MLXR_ST_MIN_FRAMES 30        // fewer in one try: too little video to judge it

typedef struct MlxrStMode {
    int width, height, fps;
    int codec;   // MLXR_ST_*
    int kbps;
} MlxrStMode;

typedef enum {
    MLXR_ST_GOOD = 0,
    MLXR_ST_NETWORK,   // loss, jitter or round trip
    MLXR_ST_DECODER,   // the headset's decoder did not keep up
    MLXR_ST_PC,        // the PC took longer than a frame to capture and encode one
    MLXR_ST_LITTLE,    // the PC sent too few frames to judge
    MLXR_ST_CHANGED,   // the PC sent another codec than the one asked for
    MLXR_ST_FAILED,    // no stream, or no video in it
} MlxrStVerdict;

// ---- measuring ------------------------------------------------------------------------

// Running totals since the try's stream started, as the stream's counters give them
typedef struct MlxrStCounters {
    int64_t ms;                  // a steady clock
    uint64_t received;           // whole frames that arrived
    uint64_t lost;               // frames given up
    uint64_t decoded;            // pictures the decoder put out
    uint64_t bytes;              // video received
    uint64_t packetsExpected;    // video packets by their sequence numbers
    uint64_t packetsReceived;
    double decodeMsSum;          // over decodeN decoded pictures
    uint64_t decodeN;
    double hostMsSum;            // the PC's capture and encode time, over hostN frames that carried it
    uint64_t hostN;
    double rttMs, jitterMs;      // now; below 0: not known
    int codec;                   // MLXR_ST_* the PC sends, 0 before the first frame
} MlxrStCounters;

typedef struct MlxrStMeter {
    MlxrStCounters first, last, window;
    int have;
    int windows;                 // whole seconds measured
    double worstFps;             // received, the worst of them
    double rttSum, jitterSum;
    int rttN;
} MlxrStMeter;

typedef struct MlxrStMeasure {
    int ms;
    uint64_t frames;
    double receivedFps, decodedFps, worstFps;
    double frameLoss, packetLoss;   // percent
    double rttMs, jitterMs;         // -1: not known
    double decodeMs, hostMs;        // -1: not known
    int kbps;                       // reached
    int codec;
} MlxrStMeasure;

// The first call is the start of the measuring (after the warm-up), the later ones add to it, a few a second
void mlxr_st_meter_reset(MlxrStMeter* m);
void mlxr_st_meter_add(MlxrStMeter* m, const MlxrStCounters* c);
void mlxr_st_meter_read(const MlxrStMeter* m, MlxrStMeasure* out);
// Bad enough after two seconds or more that the rest of the try would not change it
int mlxr_st_clearly_bad(const MlxrStMode* asked, const MlxrStMeasure* m);

typedef struct MlxrStResult {
    MlxrStMode mode;
    MlxrStMeasure m;
    MlxrStVerdict verdict;
    int wish;            // the plan's own number
    int raised;          // a higher bitrate than this size's usual one
    int rateProven;      // the frame rate was reached
    int bitrateProven;   // enough video came to stand for the bitrate
} MlxrStResult;

// What the measure says about the mode; `connected` 0: there was no stream or no video
void mlxr_st_judge(MlxrStResult* r, int connected);

// ---- the plan -------------------------------------------------------------------------

typedef struct MlxrStSetup {
    int hz;                                // the headset's refresh rate
    int nSizes;                            // the picked aspect's, smallest first
    int width[MLXR_ST_MAX_SIZES], height[MLXR_ST_MAX_SIZES];
    unsigned codecs;                       // MLXR_ST_BIT()s the headset decodes and the PC sends
    int capKbps;                           // mlxr_st_cap_kbps()
    int (*usualKbps)(int w, int h, int fps);
    int budgetMs, tryMs;                   // the whole run; one full try with its connection
} MlxrStSetup;

typedef struct MlxrStPlan {
    MlxrStSetup s;
    int lowHz;
    int linkKbps;                          // what the network allowed so far, 0: no limit seen
    int n;
    MlxrStResult r[MLXR_ST_MAX_TRIES];
    int tries[MLXR_ST_WISHES];
} MlxrStPlan;

// The most a test asks of a connection (an MLXR_ABR_* kind)
int mlxr_st_cap_kbps(int kind);
// The slower rate tried beside the headset's: one that divides evenly where there is one, never under 60
int mlxr_st_low_hz(int hz);
// Up to MLXR_ST_MAX_SIZES of the aspect's sizes nearest 1080, 1440 and 2160 high; `w` and `h` are smallest first
int mlxr_st_pick_sizes(const int* w, const int* h, int n, int outW[MLXR_ST_MAX_SIZES], int outH[MLXR_ST_MAX_SIZES]);
void mlxr_st_plan_init(MlxrStPlan* p, const MlxrStSetup* s);
// The next try, given the results so far and the time gone; 0 when done. The result goes back with plan_add.
int mlxr_st_plan_next(const MlxrStPlan* p, int elapsedMs, MlxrStResult* out);
void mlxr_st_plan_add(MlxrStPlan* p, const MlxrStResult* r);

// ---- the answer -----------------------------------------------------------------------

typedef struct MlxrStPicks {
    int latency, balanced, picture;   // into MlxrStPlan.r, -1 for none
    MlxrStVerdict limit;              // with none: what stood in the way
} MlxrStPicks;

void mlxr_st_pick(const MlxrStPlan* p, MlxrStPicks* out);

// ---- lines ----------------------------------------------------------------------------

const char* mlxr_st_codec_name(int codec);      // "h264", "hevc", "av1", "none"
const char* mlxr_st_verdict_name(MlxrStVerdict v);
// "size=2560x1440 fps=90 codec=hevc kbps=80000"
void mlxr_st_mode_text(const MlxrStMode* m, char* buf, size_t cap);
// mode_text, then limit=, the measures, rate_proven= and bitrate_proven=
void mlxr_st_result_text(const MlxrStResult* r, char* buf, size_t cap);
