// See xr_statsgraph.h. GPLv3.
#include "xr_statsgraph.h"

#include <math.h>
#include <string.h>

int statsRead(float v) {
    return v >= 0.0f && v < 1e9f;
}

static float readOr(float v) {
    return statsRead(v) ? v : SYS_NONE;
}

float statsMemTop(float top, float mostMb) {
    float want = 1024.0f;
    while (want < mostMb && want < 1048576.0f) {
        want *= 2.0f;
    }
    // A quarter clear of the smaller scale before it is taken
    return want < top && mostMb > want * 0.75f ? want * 2.0f : want;
}

void statsGraphFrames(StatsGraph* g, const FrameRing* r) {
    for (int c = 0; c < STATS_GRAPH_COLS; c++) {
        g->colLo[c] = g->colHi[c] = SYS_NONE;
    }
    g->frames = 0;
    g->frameMs = SYS_NONE;
    g->targetMs = r != NULL && r->targetMs > 0.0f ? readOr(r->targetMs) : SYS_NONE;
    g->topMs = g->targetMs > 0.0f ? g->targetMs * STATS_GRAPH_PERIODS : 1000.0f / 30.0f;
    if (r == NULL) {
        return;
    }
    const float perMs = (float)STATS_GRAPH_COLS / STATS_GRAPH_SPAN_MS;
    float back = 0.0f, lastSecond = 0.0f;   // ms before the newest frame's end
    int lastFrames = 0;
    for (int ago = 0; ago < r->count && back < STATS_GRAPH_SPAN_MS; ago++) {
        float ms = frameRingAt(r, ago);
        if (!statsRead(ms)) {
            continue;
        }
        if (back < 1000.0f) {
            lastSecond += ms;
            lastFrames++;
        }
        // A frame stands over the columns it lasted
        int c1 = STATS_GRAPH_COLS - 1 - (int)(back * perMs);
        back += ms;
        int c0 = STATS_GRAPH_COLS - 1 - (int)fminf(back * perMs, (float)STATS_GRAPH_COLS);
        g->frames++;
        for (int c = c1; c >= 0 && (c > c0 || c == c1); c--) {
            if (g->colHi[c] < 0.0f || ms > g->colHi[c]) g->colHi[c] = ms;
            if (g->colLo[c] < 0.0f || ms < g->colLo[c]) g->colLo[c] = ms;
        }
    }
    if (lastFrames > 0) {
        g->frameMs = lastSecond / (float)lastFrames;
    }
}

static float laneOf(const SysSample* s, int lane) {
    switch (lane) {
    case STATS_LANE_GPU: return readOr(s->gpuPct);
    case STATS_LANE_CPU: return readOr(s->cpuPct);
    case STATS_LANE_GPU_MEM: return readOr(s->gpuMemMb);
    default: {   // the hotter of the two
        float c = readOr(s->cpuC), g = readOr(s->gpuC);
        return c > g ? c : g;
    }
    }
}

void statsGraphBuild(StatsGraph* g, const SysHistory* h, const FrameRing* r, float* memTop) {
    static const float LO[STATS_LANES] = { 0.0f, 0.0f, 0.0f, 20.0f };
    static const float HI[STATS_LANES] = { 100.0f, 100.0f, 0.0f, 100.0f };
    memset(g, 0, sizeof(*g));
    statsGraphFrames(g, r);
    g->fps = g->low1Fps = g->missed = g->latencyMs = g->mbps = g->watts = g->gpuMhz = SYS_NONE;
    if (g->frames > 0) {
        FrameFigures f;
        frameRingFigures(r, g->frames, &f);
        g->low1Fps = readOr(f.low1Fps);
        g->missed = (float)f.missed;
    }
    for (int l = 0; l < STATS_LANES; l++) {
        g->lane[l].now = SYS_NONE;
        g->lane[l].lo = LO[l];
        g->lane[l].hi = HI[l];
    }
    const SysSample* newest = h != NULL ? sysHistoryAt(h, 0) : NULL;
    float mostMem = 0.0f;
    for (int ago = SYS_HISTORY - 1; newest != NULL && ago >= 0; ago--) {
        const SysSample* s = sysHistoryAt(h, ago);
        float age = s != NULL ? (float)((double)(newest->atNs - s->atNs) / 1e9) : -1.0f;
        if (s == NULL || s->atNs == 0 || age < 0.0f || age > STATS_GRAPH_HISTORY_S) {
            continue;
        }
        g->age[g->samples] = age;
        for (int l = 0; l < STATS_LANES; l++) {
            float v = laneOf(s, l);
            g->lane[l].v[g->samples] = v;
            g->lane[l].on |= statsRead(v);
            if (ago == 0) g->lane[l].now = v;
            if (l == STATS_LANE_GPU_MEM && v > mostMem) mostMem = v;
        }
        g->samples++;
    }
    float top = statsMemTop(memTop != NULL ? *memTop : 0.0f, mostMem);
    if (memTop != NULL && g->lane[STATS_LANE_GPU_MEM].on) *memTop = top;
    g->lane[STATS_LANE_GPU_MEM].hi = top;
    if (newest != NULL && newest->atNs != 0) {
        g->fps = readOr(newest->fps);
        g->latencyMs = readOr(newest->latencyMs);
        g->mbps = readOr(newest->mbps);
        g->watts = readOr(newest->watts);
        g->gpuMhz = readOr(newest->gpuMhz);
    }
}
