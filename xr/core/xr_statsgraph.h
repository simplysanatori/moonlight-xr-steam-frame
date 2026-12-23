// What the Graphs stats show, worked out from the sampler's history and the frame ring (xr_sysload.h):
// the frame time by column over the last seconds, four histories over two minutes, and the plain figures.
// Pure arithmetic (tests/xrcore/test_statsgraph.c); ui/panel_stats.c draws it, on the panels' thread.
//
// GPLv3.
#ifndef XR_STATSGRAPH_H
#define XR_STATSGRAPH_H

#include "xr_diag.h"
#include "xr_sysload.h"

#define STATS_GRAPH_COLS 392              // the frame graph's width, a column a pixel
#define STATS_GRAPH_SPAN_MS 5000.0f       // what it covers
#define STATS_GRAPH_PERIODS 3.0f          // its height, in display periods; a longer frame is cut there
#define STATS_GRAPH_HISTORY_S 120.0f
#define STATS_GRAPH_GAP_S 2.6f            // samples further apart are not joined

enum { STATS_LANE_GPU, STATS_LANE_CPU, STATS_LANE_GPU_MEM, STATS_LANE_HEAT, STATS_LANES };
// Native (lane diag-160): the same four places with the network's figures
enum { STATS_NET_RTT, STATS_NET_JITTER, STATS_NET_LOSS, STATS_NET_RECEIVED };

typedef struct StatsLane {
    int on;                    // something of it was read in the two minutes
    float now;                 // SYS_NONE when the newest sample has none
    float lo, hi;              // the scale: fixed but the GPU memory's (statsMemTop)
    float v[SYS_HISTORY];      // oldest first, SYS_NONE where it was not read
} StatsLane;

typedef struct StatsGraph {
    // the frame graph: the shortest and longest frame over each column, SYS_NONE where there was none
    int frames;                // that are in it
    float colLo[STATS_GRAPH_COLS], colHi[STATS_GRAPH_COLS];
    float topMs;               // its scale, from 0
    float targetMs;            // the guide line, SYS_NONE without one
    float frameMs;             // the average of the last second
    // the histories
    int samples;
    float age[SYS_HISTORY];    // seconds before the newest, oldest first
    StatsLane lane[STATS_LANES];
    // the plain figures, each SYS_NONE when it was not read
    float fps, low1Fps, missed, latencyMs, mbps, watts, gpuMhz;
    // Native (lane streaming-160): the Video figure's name and value, "" name none; the bitrate was lowered
    char videoName[8], video[16];
    int lowered;
    // Native (lane diag-160): the lanes are the network's; paused on a second, how long before the lanes' right
    // edge it was (SYS_NONE when not paused), its worst frame and its time of day; the advice; and the keys along
    // the bottom that do something now (DIAG_KEY_BITs), 0 for no row of them
    int network;
    float cursorAge, worstMs;
    char when[16];
    char advice[160];
    int keys;
} StatsGraph;

// Whether a figure was read: SYS_NONE, any other negative and a NaN were not
int statsRead(float v);
// The GPU memory's scale (MB): the power of two over the most seen, up at once and down only when well clear
// of it, so it does not flip back and forth. top is the last one, 0 for none.
float statsMemTop(float top, float mostMb);
// The frame graph alone
void statsGraphFrames(StatsGraph* g, const FrameRing* r);
// All of it. memTop is kept from one to the next. Either may be NULL or empty.
void statsGraphBuild(StatsGraph* g, const SysHistory* h, const FrameRing* r, float* memTop);
// Native (lane diag-160): after it, what the last minutes (d, the ones held while paused) change: the network's
// lanes, and paused, everything as it was at the sample ago places back. The two minutes shown are then the ones
// it is in, counted back from the newest, and the frame graph is of those, from each second's average to its worst.
void statsGraphDiag(StatsGraph* g, const DiagRing* d, int paused, int ago, int network);

#endif
