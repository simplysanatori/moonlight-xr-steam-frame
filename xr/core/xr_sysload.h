// What the headset is doing, for the stats window's graphs and the logs: the
// CPU's and the GPU's use, the GPU's memory, power and heat once a second, and
// every frame's time. Read from /proc and /sys without root, on a thread of its
// own at low priority, so the frame loop only copies a finished sample.
//
// The Frame has one memory for the CPU and the GPU: there is no VRAM to read,
// only how much of the memory the GPU's buffers hold.
//
// GPLv3.
#ifndef XR_SYSLOAD_H
#define XR_SYSLOAD_H

#include <stddef.h>
#include <stdint.h>

// ---- once a second

// A figure that was not read is SYS_NONE (a desktop without the sensor)
#define SYS_NONE (-1.0f)

typedef struct SysSample {
    int64_t atNs;              // the frame clock, 0 for an empty place
    float cpuPct;              // every core together, 0..100
    float cpuTopPct;           // the busiest core, 0..100
    float cpuAppPct;           // ours, of every core together, 0..100
    float gpuPct;              // every process we may read, 0..100
    float gpuAppPct;           // ours, 0..100
    float gpuMemMb;            // GPU buffers in memory, every process we may read
    float gpuMemAppMb;         // ours
    float ramUsedMb, ramTotalMb;
    float gpuMhz;
    float cpuC, gpuC;          // the hottest zone of each
    float watts;               // the headset's whole draw
    float fps;                 // pictures of the stream shown a second
    float displayHz;
    float latencyMs, mbps, lossPct;   // MlxrHudFigures', SYS_NONE without a stream
} SysSample;

#define SYS_HISTORY 120        // two minutes

typedef struct SysHistory {
    SysSample s[SYS_HISTORY];  // a ring
    int count;                 // filled places
    int next;                  // where the next one goes
} SysHistory;

// Every figure SYS_NONE, atNs 0 (a zeroed sample would read as real noughts)
void sysSampleNone(SysSample* s);

void sysHistoryAdd(SysHistory* h, const SysSample* s);
// The sample ago places back, 0 the newest; NULL past the oldest
const SysSample* sysHistoryAt(const SysHistory* h, int ago);

// ---- every frame

#define FRAME_RING 1024        // 7 s at 144 Hz

typedef struct FrameRing {
    float ms[FRAME_RING];      // from one displayed frame to the next
    int count, next;
    float targetMs;            // the display's period
} FrameRing;

void frameRingAdd(FrameRing* r, float ms);
float frameRingAt(const FrameRing* r, int ago);   // SYS_NONE past the oldest

typedef struct FrameFigures {
    int frames;
    float avgMs, p95Ms, p99Ms, maxMs;
    float low1Fps;             // the frame rate of the slowest 1 % of the frames
    int missed;                // display periods with no new frame of ours
} FrameFigures;

// Over the newest n frames (all of them when n is 0 or more than there are). With no frames the times
// and low1Fps are SYS_NONE. Sorts a copy of them: for once a redraw of the graphs, not once a frame.
void frameRingFigures(const FrameRing* r, int n, FrameFigures* out);

// ---- a whole stream, for the log's summary and the benchmark

// The stream's frame times counted in 0.05 ms steps, the last step 100 ms and more
#define SYS_HIST_STEPS 2001

typedef struct SysSummary {
    int samples;
    double secs;
    float cpuAvg, cpuMax, gpuAvg, gpuMax;
    float gpuMemMaxMb;
    float cpuCMax, gpuCMax;
    float wattsAvg, wattsMax;
    float fpsAvg, fpsMin;
    uint64_t frames, missed;
    float worstMs;
    float gpuMhzAvg;
    // how many samples had each figure, and the last sample's time
    int cpuN, gpuN, wattsN, fpsN, mhzN;
    int64_t lastNs;
    uint32_t hist[SYS_HIST_STEPS];
} SysSummary;

void sysSummaryReset(SysSummary* s);
void sysSummaryAdd(SysSummary* s, const SysSample* one);
void sysSummaryFrame(SysSummary* s, float ms, float targetMs);
// The frame rate of the slowest 1 % of the stream's frames, SYS_NONE with none
float sysSummaryLow1Fps(const SysSummary* s);
// "perf summary: 12:30, 3440x1440 at 144, 3D off, 142.1 fps, ...": what was not read is left out.
// secs is the stream's length; mode3d "off", "depth", "sbs" or "top-bottom".
void sysSummaryLine(const SysSummary* s, double secs, int width, int height, int rate, const char* mode3d,
                    char* buf, size_t cap);

// The once-a-5-s log line's words: the newest sample and those frames' figures
void sysLoadLine(const SysSample* s, const FrameFigures* f, char* buf, size_t cap);

#endif
