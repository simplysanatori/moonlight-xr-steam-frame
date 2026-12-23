// Finding out why a game stuttered: the last five minutes a second at a time, pausing the Graphs stats on one
// of those seconds, a line of advice for it, and a short history of streams kept in a file. The samples are
// the figures the stats already gather, taken once a second by the frame loop. Pure logic and one small file,
// no OpenXR calls (tests/xrcore/test_diag.c); xr_statsgraph.h works the graphs out and ui/panel_stats.c draws.
//
// The idea, the advice's order and most of its thresholds are Moonlight XR's (its Diagnostics: StreamHealth
// and DiagnosticPanel).
//
// Native (lane diag-160). GPLv3.
#ifndef XR_DIAG_H
#define XR_DIAG_H

#include <stddef.h>
#include <stdint.h>

#include "xr_sysload.h"

// ---- the last minutes

#define DIAG_SAMPLES 300       // five minutes, one a second

#define DIAG_SLOWED_CPU 1
#define DIAG_SLOWED_GPU 2

typedef struct DiagSample {
    SysSample load;            // its atNs is the sample's, 0 for an empty place
    // The frames displayed since the sample before; frames 0 for none, and then the rest are SYS_NONE
    int frames, missed;
    float frameMs, worstMs, low1Fps;
    float targetMs;
    // The stream's last whole second. SYS_NONE where nothing said: no stream, or its first second
    float recvFps;             // video frames that came from the PC
    float askedFps;            // asked of it
    float rttMs, jitterMs;     // the control stream's round trip, and how much that varies
    float decodeMs;
    int slowed;                // DIAG_SLOWED_ bits: the kernel slows the chip down for heat. -1 not read
} DiagSample;

typedef struct DiagRing {
    DiagSample s[DIAG_SAMPLES];
    int count, next;
} DiagRing;

// Every figure not read
void diagSampleNone(DiagSample* s);
void diagRingAdd(DiagRing* r, const DiagSample* s);
// The sample ago places back, 0 the newest; NULL past the oldest
const DiagSample* diagRingAt(const DiagRing* r, int ago);
// Seconds between the newest sample and the one ago places back
float diagRingAge(const DiagRing* r, int ago);

// ---- advice

// What a second says, the later ones first when several seconds are looked at together: a stream that loses
// frames also shows fewer of them, so what comes first on the way from the PC to the eyes is said first.
typedef enum {
    DIAG_NO_DATA,              // nothing was measured
    DIAG_CLEAR,                // nothing stands out
    DIAG_MISSED,               // the headset missed frames, and nothing measured says why
    DIAG_SOURCE,               // the PC sent too few frames
    DIAG_STALL,                // almost no video came. A still picture does that too, so it hides nothing else
    DIAG_GPU,
    DIAG_HEAT,
    DIAG_DECODER,
    DIAG_JITTER,
    DIAG_LOSS,
} DiagFinding;

// Frames lost on the network, percent of a second's. Moonlight XR's 1 %: at 144 fps that is two frames gone,
// a hitch that can be seen. (The slow connection badge asks for 1.5 % over 5 s: it is about the connection,
// this is about one moment.)
#define DIAG_LOSS_PCT 1.0f
// How much the round trip varies, ms. Moonlight XR's 10: longer than a frame lasts at 144 (6.9 ms) or 120 Hz,
// so frames come too late for the refresh they were for.
#define DIAG_JITTER_MS 10.0f
// Under this many frames a second there is next to no video. Moonlight XR's 10: a still desktop sends very
// few, and so does a link that has stopped, which nothing measured here tells apart.
#define DIAG_STALL_FPS 10.0f
// The decoder's time for a frame, in the stream's frame periods. Moonlight XR's 1.5: decoders work on more
// than one frame at once, so one period is still in time, but well over it frames pile up.
#define DIAG_DECODE_PERIODS 1.5f
// Missed refreshes, percent of a second's: the bar the benchmark has (tools/perf-report.py, 99 % of refreshes
// with a new frame). Heat and the GPU are only blamed when the headset did miss frames.
#define DIAG_MISSED_PCT 1.0f
// The GPU's use over the second, percent. It is an average, and frames are not all as heavy: from about 90
// the heavier ones no longer fit in their refresh.
#define DIAG_GPU_PCT 90.0f
// Frames that left the PC, percent of those asked for. Moonlight XR's 80: a game capped a little under the
// stream's rate is no fault.
#define DIAG_SOURCE_PCT 80.0f
// Heat has no level here: the Frame runs at 86 to 97 C for whole sessions without slowing (HEAT_WARN_C in
// xr_heat.h), so what counts is the kernel slowing a chip down, or that warn level.

// One second on its own
DiagFinding diagJudge(const DiagSample* s);
// The most telling second from beforeS seconds before the sample ago places back to afterS after it, that
// sample itself first among equals, and its line of advice ("" with nothing measured at all)
DiagFinding diagAdvice(const DiagRing* r, int ago, float beforeS, float afterS, char* buf, size_t cap);
// The stream's figures and the headset's are read up to a second apart, so a moment is judged with the
// seconds either side of it
#define DIAG_MOMENT_S 1.5f
// As they come, the last five, so that the line can be read before it goes
#define DIAG_LIVE_S 4.5f

// ---- the Graphs stats' controls

// A row of keys along the bottom of the drawing, in front only: on the wrist the window is the frame's last
// layer, over the pointer's dot, so there would be nothing to aim with
enum { DIAG_KEY_NONE, DIAG_KEY_BACK, DIAG_KEY_PAUSE, DIAG_KEY_FORWARD, DIAG_KEY_NETWORK, DIAG_KEY_HISTORY, DIAG_KEYS };
#define DIAG_KEY_BIT(k) (1 << (k))

// In the drawing's pixels (416 wide): x and width by key, and the height
#define DIAG_KEY_H 32
void diagKeyRect(int key, float* x, float* w);
// The key at a point of the drawing, with the row's top at rowY; only one of those in keys (DIAG_KEY_BITs)
int diagKeyAt(float x, float y, float rowY, int keys);

typedef struct DiagView {
    int history;               // the streams before are up, not the graphs
    int network;               // the four small graphs are the network's, not the headset's
    int paused;
    int ago;                   // the sample picked, in held
    int64_t wallS;             // the clock at held's newest sample, seconds
    unsigned serial;           // changes whenever the drawing does
    DiagRing held;             // the minutes as they were when paused
} DiagView;

// The keys that do something now. canHistory: a history is kept.
int diagViewKeys(const DiagView* v, const DiagRing* live, int canHistory);
// A key pressed at nowNs, wallS on the clock. Returns whether it did anything.
int diagViewPress(DiagView* v, const DiagRing* live, int canHistory, int key, int64_t nowNs, int64_t wallS);
// Back to the graphs as they come
void diagViewLive(DiagView* v);

// A press is the same ray down and up on the same key (as xr_wristkeys.h). A step key held repeats.
#define DIAG_REPEAT_AFTER_NS 400000000LL
#define DIAG_REPEAT_NS 100000000LL
typedef struct DiagPress {
    int src;                   // whose trigger it is, plus 1; 0 none
    int key;                   // it went down on
    int repeated;
    int64_t nextNs;            // the next repeat
} DiagPress;

// A frame: source src's ray on key (DIAG_KEY_NONE off them), its trigger down, and whether it went down this
// frame. src -1 for no ray. Returns the key to act on, or DIAG_KEY_NONE.
int diagPressStep(DiagPress* p, int src, int key, int down, int edge, int64_t nowNs);

// ---- the streams before

#define DIAG_HISTORY 8             // kept for each PC and app
#define DIAG_HISTORY_ALL 256       // and of all of them together
#define DIAG_HISTORY_FILE "session-history.txt"
// A shorter stream says nothing, and would push one out that does
#define DIAG_HISTORY_MIN_S 10

typedef struct DiagStream {
    uint64_t key;              // the PC and app, diagStreamKey
    int64_t startS;            // the clock when it began
    int secs;
    int width, height, rate;   // rate 0 not known
    int codec;                 // MLXR_HUD_CODEC_*
    int tenBit, hdr;
    float fps, low1Fps;        // each SYS_NONE when it was not read, as the last two
    uint64_t missed;
    float lossPct, peakC;
} DiagStream;

// A stream as it runs, in one or more stretches: the flat window has it between two in VR
typedef struct DiagSession {
    uint64_t key;              // 0: not to be kept
    int64_t startS;
    double secs;
    int width, height, rate, codec, tenBit, hdr;
    uint64_t received, lost;
    uint64_t atReceived, atLost;   // the stream's own totals, as last seen
    SysSummary sum;
} DiagSession;

// The stream's totals now. Totals that went down are a reconnect's, which counts from 0.
void diagSessionCount(DiagSession* s, uint64_t received, uint64_t lost);
// A stretch's summary, secs long, onto the stream's
void diagSessionAdd(DiagSession* s, const SysSummary* run, double secs);
// The line for the history. 0: nothing to keep.
int diagSessionStream(const DiagSession* s, DiagStream* out);

// The PC and app as one number, which is all the file says of them (no name, no address). 0 with no app.
uint64_t diagStreamKey(const char* pc, const char* app);
// DIAG_HISTORY_FILE next to config.ini. 0 when it does not fit.
int diagHistoryPath(const char* configPath, char* out, size_t cap);
// The newest first, max of them at most, of one PC and app. Returns how many.
int diagHistoryLoad(const char* path, uint64_t key, DiagStream* out, int max);
// One more stream into the file, the ones too many left out. 0, or a negative errno.
int diagHistoryAdd(const char* path, const DiagStream* one);

#endif
