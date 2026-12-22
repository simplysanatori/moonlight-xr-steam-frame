// What the Graphs stats show (xr_statsgraph.h): frames by column, spikes kept and cut, the histories with
// what was not read left out, and scales that keep still. GPLv3.
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "xr_statsgraph.h"

static StatsGraph g;
static FrameRing ring;
static SysHistory hist;

static void frames(int n, float ms, float target) {
    memset(&ring, 0, sizeof(ring));
    ring.targetMs = target;
    for (int i = 0; i < n; i++) frameRingAdd(&ring, ms);
}

static int columns(void) {
    int n = 0;
    for (int c = 0; c < STATS_GRAPH_COLS; c++) n += g.colHi[c] >= 0.0f;
    return n;
}

static SysSample none(int64_t s) {
    SysSample o;
    sysSampleNone(&o);
    o.atNs = s * 1000000000LL;
    return o;
}

int main(void) {
    // Nothing at all
    float top = 0.0f;
    statsGraphBuild(&g, NULL, NULL, &top);
    CHECK(g.frames == 0 && g.samples == 0 && columns() == 0 && top == 0.0f);
    CHECK(!statsRead(g.fps) && !statsRead(g.missed) && !statsRead(g.low1Fps) && !statsRead(g.frameMs));
    for (int l = 0; l < STATS_LANES; l++) CHECK(!g.lane[l].on && !statsRead(g.lane[l].now));
    statsGraphBuild(&g, &hist, &ring, &top);
    CHECK(g.frames == 0 && g.samples == 0 && !statsRead(g.missed));
    CHECK(!statsRead(NAN) && !statsRead(INFINITY) && !statsRead(-3.0f) && statsRead(0.0f));

    // Steady at each rate: every column filled, no holes where a frame is wider than a column
    static const float HZ[] = { 72, 90, 120, 144 };
    for (int i = 0; i < 4; i++) {
        frames(FRAME_RING, 1000.0f / HZ[i], 1000.0f / HZ[i]);
        statsGraphBuild(&g, NULL, &ring, &top);
        CHECK(columns() == STATS_GRAPH_COLS);
        CHECK_NEAR(g.frameMs, 1000.0f / HZ[i], 0.01);
        CHECK_NEAR(g.topMs, 3000.0f / HZ[i], 0.01);
        CHECK_NEAR(g.low1Fps, HZ[i], 0.5);
        CHECK(g.missed == 0.0f && abs(g.frames - (int)(5.0f * HZ[i])) <= 1);
    }
    // One long frame in 720 is in its column, and counted
    ring.ms[(ring.next - 1 - 360 + FRAME_RING) % FRAME_RING] = 40.0f;
    statsGraphBuild(&g, NULL, &ring, &top);
    float most = 0.0f;
    int at = -1;
    for (int c = 0; c < STATS_GRAPH_COLS; c++) if (g.colHi[c] > most) { most = g.colHi[c]; at = c; }
    CHECK(most == 40.0f && at > 190 && at < 200 && g.missed == 5.0f);
    CHECK_NEAR(g.topMs, 3000.0f / 144.0f, 0.01);   // the scale stays
    // Just started: the right end only. One frame as long as the graph; no target; nonsense in the ring
    frames(10, 6.94f, 6.94f);
    statsGraphFrames(&g, &ring);
    CHECK(columns() >= 5 && columns() <= 7 && g.colHi[STATS_GRAPH_COLS - 1] > 0.0f && g.colHi[0] < 0.0f);
    frames(1, 90000.0f, 11.1f);
    statsGraphFrames(&g, &ring);
    CHECK(columns() == STATS_GRAPH_COLS && g.frames == 1);
    frames(300, 11.1f, 0.0f);
    ring.ms[5] = NAN;
    ring.ms[6] = -1.0f;
    statsGraphFrames(&g, &ring);
    CHECK(!statsRead(g.targetMs) && g.topMs > 33.0f && g.frames == 298);

    // The histories: a full two minutes
    for (int i = 0; i < 200; i++) {
        SysSample s = none(100 + i);
        s.cpuPct = 40; s.gpuPct = 90; s.gpuMemMb = 1500; s.cpuC = 61; s.gpuC = 58;
        s.fps = 144; s.latencyMs = 21; s.mbps = 150; s.watts = 14; s.gpuMhz = 680;
        sysHistoryAdd(&hist, &s);
    }
    statsGraphBuild(&g, &hist, NULL, &top);
    CHECK(g.samples == SYS_HISTORY && g.age[SYS_HISTORY - 1] == 0.0f && g.age[0] == 119.0f);
    CHECK(g.lane[STATS_LANE_HEAT].now == 61.0f && g.lane[STATS_LANE_GPU].now == 90.0f && g.fps == 144.0f);
    CHECK(top == 2048.0f && g.lane[STATS_LANE_GPU_MEM].hi == 2048.0f);
    // Partly missing: no GPU use and no sensor on this one, the CPU not read this second
    memset(&hist, 0, sizeof(hist));
    for (int i = 0; i < 5; i++) {
        SysSample s = none(100 + i);
        s.cpuPct = i == 4 ? NAN : 10.0f * (float)i;
        s.gpuC = 50;
        sysHistoryAdd(&hist, &s);
    }
    statsGraphBuild(&g, &hist, NULL, &top);
    CHECK(g.samples == 5 && !g.lane[STATS_LANE_GPU].on && !g.lane[STATS_LANE_GPU_MEM].on);
    CHECK(g.lane[STATS_LANE_CPU].on && !statsRead(g.lane[STATS_LANE_CPU].now) && g.lane[STATS_LANE_CPU].v[0] == 0.0f);
    CHECK(g.lane[STATS_LANE_HEAT].now == 50.0f && !statsRead(g.fps) && !statsRead(g.watts));
    CHECK(top == 2048.0f);   // kept while there is nothing to go by
    // A sampler that stopped for longer than the graph: only what is inside it
    SysSample late = none(1000);
    late.cpuPct = 5;
    sysHistoryAdd(&hist, &late);
    statsGraphBuild(&g, &hist, NULL, &top);
    CHECK(g.samples == 1 && g.age[0] == 0.0f);

    // The memory's scale goes up at once, and down only when clear of the edge
    CHECK(statsMemTop(0.0f, 0.0f) == 1024.0f && statsMemTop(1024.0f, 1025.0f) == 2048.0f);
    CHECK(statsMemTop(2048.0f, 1000.0f) == 2048.0f && statsMemTop(2048.0f, 700.0f) == 1024.0f);
    CHECK(statsMemTop(8192.0f, 1500.0f) == 2048.0f && statsMemTop(4096.0f, 1900.0f) == 4096.0f);
    CHECK(statsMemTop(0.0f, 1e12f) > 0.0f);
    return checksDone("statsgraph");
}
