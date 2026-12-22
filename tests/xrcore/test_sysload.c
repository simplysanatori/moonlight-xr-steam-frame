// The stats' history, frame ring, figures and a stream's summary (xr_sysload.c)
#include "check.h"
#include "xr_sysload.h"

#include <math.h>
#include <string.h>

#define SEC 1000000000LL

static void testHistory(void) {
    static SysHistory h;
    CHECK(sysHistoryAt(&h, 0) == NULL);
    SysSample s;
    sysSampleNone(&s);
    CHECK(s.cpuPct == SYS_NONE && s.watts == SYS_NONE && s.lossPct == SYS_NONE && s.atNs == 0);
    for (int i = 1; i <= SYS_HISTORY + 5; i++) {
        s.atNs = i;
        sysHistoryAdd(&h, &s);
    }
    CHECK(h.count == SYS_HISTORY);
    CHECK(sysHistoryAt(&h, 0)->atNs == SYS_HISTORY + 5);
    CHECK(sysHistoryAt(&h, SYS_HISTORY - 1)->atNs == 6);
    CHECK(sysHistoryAt(&h, SYS_HISTORY) == NULL && sysHistoryAt(&h, -1) == NULL);
}

static void testRing(void) {
    static FrameRing r;
    FrameFigures f;
    frameRingFigures(&r, 0, &f);
    CHECK(f.frames == 0 && f.avgMs == SYS_NONE && f.low1Fps == SYS_NONE && f.missed == 0);
    CHECK(frameRingAt(&r, 0) == SYS_NONE);
    r.targetMs = 1000.0f / 144.0f;
    frameRingAdd(&r, 0.0f);
    frameRingAdd(&r, -3.0f);
    CHECK(r.count == 0);
    // 196 on time, 3 that missed one refresh, 1 that missed three
    for (int i = 0; i < 196; i++) frameRingAdd(&r, r.targetMs);
    for (int i = 0; i < 3; i++) frameRingAdd(&r, 2 * r.targetMs);
    frameRingAdd(&r, 4 * r.targetMs);
    frameRingFigures(&r, 0, &f);
    CHECK(f.frames == 200 && f.missed == 6);
    CHECK(fabsf(f.p95Ms - r.targetMs) < 1e-4f);
    CHECK(fabsf(f.p99Ms - 2 * r.targetMs) < 1e-4f);
    CHECK(fabsf(f.maxMs - 4 * r.targetMs) < 1e-4f);
    CHECK(fabsf(f.avgMs - 206 * r.targetMs / 200) < 1e-3f);
    // the slowest 2: 4 and 2 periods, so 3 on average
    CHECK(fabsf(f.low1Fps - 48.0f) < 0.01f);
    // only the newest one
    frameRingFigures(&r, 1, &f);
    CHECK(f.frames == 1 && f.missed == 3);
    CHECK(fabsf(frameRingAt(&r, 0) - 4 * r.targetMs) < 1e-4f);
    // the ring wraps
    for (int i = 0; i < FRAME_RING + 7; i++) frameRingAdd(&r, 5.0f);
    CHECK(r.count == FRAME_RING && frameRingAt(&r, FRAME_RING - 1) == 5.0f);
    CHECK(frameRingAt(&r, FRAME_RING) == SYS_NONE);
}

static void testSummary(void) {
    static SysSummary s;
    char line[400];
    sysSummaryReset(&s);
    CHECK(s.cpuAvg == SYS_NONE && s.fpsMin == SYS_NONE && sysSummaryLow1Fps(&s) == SYS_NONE);
    sysSummaryLine(&s, 5.0, 1920, 1080, 90, "off", line, sizeof(line));
    CHECK(strcmp(line, "perf summary: 0:05, 1920x1080 at 90, 3D off") == 0);

    SysSample a;
    sysSampleNone(&a);
    a.atNs = SEC;
    a.cpuPct = 20.0f;
    a.gpuPct = 30.0f;
    a.gpuMhz = 903.0f;
    a.gpuMemMb = 600.0f;
    a.cpuC = 80.0f;
    a.gpuC = 82.0f;
    a.watts = 10.0f;
    a.fps = 144.0f;
    sysSummaryAdd(&s, &a);
    a.atNs = 2 * SEC;
    a.cpuPct = 48.0f;
    a.gpuPct = 52.0f;
    a.gpuMemMb = 610.0f;
    a.cpuC = 84.0f;
    a.watts = 12.4f;
    a.fps = 140.0f;
    sysSummaryAdd(&s, &a);
    // a sample with nothing read counts for no average
    sysSampleNone(&a);
    a.atNs = 100 * SEC;
    sysSummaryAdd(&s, &a);
    CHECK(s.samples == 3 && fabs(s.secs - 3.0) < 1e-9);
    CHECK(s.cpuAvg == 34.0f && s.cpuMax == 48.0f && s.fpsMin == 140.0f && s.fpsAvg == 142.0f);
    for (int i = 0; i < 990; i++) sysSummaryFrame(&s, 1000.0f / 144.0f, 1000.0f / 144.0f);
    for (int i = 0; i < 10; i++) sysSummaryFrame(&s, 2000.0f / 144.0f, 1000.0f / 144.0f);
    CHECK(s.frames == 1000 && s.missed == 10);
    CHECK(fabsf(sysSummaryLow1Fps(&s) - 72.0f) < 0.5f);
    sysSummaryLine(&s, 750.0, 3440, 1440, 144, "off", line, sizeof(line));
    CHECK(strcmp(line, "perf summary: 12:30, 3440x1440 at 144, 3D off, 142.0 fps, 1 % low 72, 10 missed, "
                       "CPU 34 % (48 max), GPU 41 % (52 max) at 903 MHz, GPU memory 610 MB, 84 C CPU, 82 C GPU, "
                       "11.2 W") == 0);
    sysSummaryFrame(&s, 5000.0f, 7.0f);
    CHECK(s.worstMs == 5000.0f && s.hist[SYS_HIST_STEPS - 1] == 1);
    sysSummaryLine(&s, 3725.0, 1280, 720, 60, "sbs", line, sizeof(line));
    CHECK(strstr(line, "perf summary: 1:02:05, ") == line);
    char small[20];
    sysSummaryLine(&s, 1.0, 1280, 720, 60, "sbs", small, sizeof(small));
    CHECK(strlen(small) == sizeof(small) - 1);
}

static void testLoadLine(void) {
    SysSample s;
    sysSampleNone(&s);
    FrameFigures f;
    memset(&f, 0, sizeof(f));
    char line[400];
    sysLoadLine(&s, &f, line, sizeof(line));
    CHECK(strstr(line, "CPU n/a %") == line && strstr(line, "frame ") == NULL);
    s.cpuPct = 34.0f;
    s.watts = 3.7f;
    f.frames = 10;
    f.avgMs = 6.94f;
    f.missed = 2;
    sysLoadLine(&s, &f, line, sizeof(line));
    CHECK(strstr(line, "CPU 34 %") == line && strstr(line, ", 3.7 W; frame 6.94 ms avg") != NULL);
    CHECK(strstr(line, ", 2 missed") != NULL);
}

int main(void) {
    testHistory();
    testRing();
    testSummary();
    testLoadLine();
    return checksDone("sysload");
}
