// The last minutes, their advice, the keys and their press, and the streams before in their file
// (xr/core/xr_diag.h), and the graphs made of them (xr_statsgraph.h). GPLv3.
#define _GNU_SOURCE
#include "check.h"
#include "xr_statsgraph.h"
#include "xr_hud.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SEC 1000000000LL

// A good second of a 144 fps stream on a 144 Hz display
static DiagSample good(int64_t at) {
    DiagSample s;
    diagSampleNone(&s);
    s.load.atNs = at;
    s.load.gpuPct = 97;   // busy, but nothing missed
    s.load.cpuPct = 40;
    s.load.cpuC = 90;
    s.load.gpuC = 92;
    s.load.lossPct = 0;
    s.load.fps = 144;
    s.frames = 144;
    s.frameMs = s.targetMs = 6.94f;
    s.worstMs = 7.1f;
    s.low1Fps = 141;
    s.recvFps = s.askedFps = 144;
    s.rttMs = 4;
    s.jitterMs = 1;
    s.decodeMs = 3;
    s.slowed = 0;
    return s;
}

static void testRing(void) {
    static DiagRing r;
    CHECK(diagRingAt(&r, 0) == NULL && diagRingAge(&r, 0) == 0.0f);
    for (int i = 1; i <= DIAG_SAMPLES + 20; i++) {
        DiagSample s = good(i * SEC);
        diagRingAdd(&r, &s);
    }
    CHECK(r.count == DIAG_SAMPLES);
    CHECK(diagRingAt(&r, 0)->load.atNs == (DIAG_SAMPLES + 20) * SEC);
    CHECK(diagRingAt(&r, DIAG_SAMPLES - 1)->load.atNs == 21 * SEC);
    CHECK(diagRingAt(&r, DIAG_SAMPLES) == NULL && diagRingAt(&r, -1) == NULL);
    CHECK_NEAR(diagRingAge(&r, 60), 60.0, 1e-3);
}

static void testJudge(void) {
    DiagSample g = good(SEC), s = g;
    CHECK(diagJudge(&g) == DIAG_CLEAR);
    diagSampleNone(&s);
    CHECK(diagJudge(&s) == DIAG_NO_DATA);
    // Nothing known is never a fault
    s.frames = 100;
    CHECK(diagJudge(&s) == DIAG_CLEAR);
    s = g; s.askedFps = SYS_NONE; s.recvFps = 60; s.decodeMs = 40;
    CHECK(diagJudge(&s) == DIAG_CLEAR);
    // Either side of each threshold
    s = g; s.load.lossPct = 0.9f; CHECK(diagJudge(&s) == DIAG_CLEAR);
    s.load.lossPct = 1.0f; CHECK(diagJudge(&s) == DIAG_LOSS);
    s = g; s.jitterMs = 10.0f; CHECK(diagJudge(&s) == DIAG_CLEAR);
    s.jitterMs = 11.0f; CHECK(diagJudge(&s) == DIAG_JITTER);
    s = g; s.recvFps = 9; CHECK(diagJudge(&s) == DIAG_STALL);
    s.missed = 5; CHECK(diagJudge(&s) == DIAG_GPU);   // a still picture hides nothing the headset did
    s = g; s.recvFps = 10; CHECK(diagJudge(&s) == DIAG_SOURCE);
    s = g; s.recvFps = 116; CHECK(diagJudge(&s) == DIAG_CLEAR);
    s.recvFps = 115; CHECK(diagJudge(&s) == DIAG_SOURCE);
    // Lost ones were sent
    s = g; s.recvFps = 115; s.load.lossPct = 0.9f; CHECK(diagJudge(&s) == DIAG_CLEAR);
    s = g; s.decodeMs = 10.4f; CHECK(diagJudge(&s) == DIAG_CLEAR);
    s.decodeMs = 10.5f; CHECK(diagJudge(&s) == DIAG_DECODER);
    // The headset only when it missed frames: one in 144 is under 1 %
    s = g; s.missed = 1; CHECK(diagJudge(&s) == DIAG_CLEAR);
    s.missed = 2; s.frames = 142; CHECK(diagJudge(&s) == DIAG_GPU);
    s.load.gpuPct = 89; CHECK(diagJudge(&s) == DIAG_MISSED);
    s.load.gpuPct = SYS_NONE; CHECK(diagJudge(&s) == DIAG_MISSED);
    s.slowed = DIAG_SLOWED_GPU; CHECK(diagJudge(&s) == DIAG_HEAT);
    s.slowed = -1; s.load.gpuC = 98; CHECK(diagJudge(&s) == DIAG_HEAT);
    s.missed = 0; CHECK(diagJudge(&s) == DIAG_CLEAR);
}

static void testAdvice(void) {
    static DiagRing r;
    char t[160];
    CHECK(diagAdvice(&r, 0, 5, 0, t, sizeof(t)) == DIAG_NO_DATA && t[0] == '\0');
    for (int i = 1; i <= 60; i++) {
        DiagSample s = good(i * SEC);
        if (i == 30) { s.missed = 20; s.load.gpuPct = 99; }
        if (i == 31) s.load.lossPct = 3.5f;
        diagRingAdd(&r, &s);
    }
    CHECK(diagAdvice(&r, 0, DIAG_LIVE_S, 0, t, sizeof(t)) == DIAG_CLEAR && strcmp(t, "Nothing stands out.") == 0);
    // Second 31 is 29 ago; 30 is beside it, and what the network did comes first
    CHECK(diagAdvice(&r, 29, DIAG_MOMENT_S, DIAG_MOMENT_S, t, sizeof(t)) == DIAG_LOSS && strstr(t, "3.5 %") != NULL);
    CHECK(diagAdvice(&r, 30, DIAG_MOMENT_S, DIAG_MOMENT_S, t, sizeof(t)) == DIAG_LOSS);
    CHECK(diagAdvice(&r, 31, DIAG_MOMENT_S, DIAG_MOMENT_S, t, sizeof(t)) == DIAG_GPU && strstr(t, "99 %") != NULL);
    CHECK(diagAdvice(&r, 32, DIAG_MOMENT_S, DIAG_MOMENT_S, t, sizeof(t)) == DIAG_CLEAR);
    // Live, it stays five seconds
    static DiagRing l;
    for (int i = 1; i <= 7; i++) {
        DiagSample s = good(i * SEC);
        if (i == 2) s.jitterMs = 25;
        diagRingAdd(&l, &s);
        CHECK(diagAdvice(&l, 0, DIAG_LIVE_S, 0, t, sizeof(t)) == (i >= 2 && i <= 6 ? DIAG_JITTER : DIAG_CLEAR));
    }
    // Every line fits what the drawing has room for, whole
    for (int k = 0; k < 9; k++) {
        static DiagRing one;
        memset(&one, 0, sizeof(one));
        DiagSample s = good(SEC);
        if (k == 0) s.load.lossPct = 100;
        if (k == 1) s.jitterMs = 999;
        if (k == 2) s.recvFps = 0;
        if (k == 3) s.decodeMs = 999;
        if (k >= 4) { s.missed = 9999; }
        if (k == 4) s.slowed = 3;
        if (k == 5) s.load.cpuC = 105;
        if (k == 7) s.load.gpuPct = 10;
        if (k == 8) { s.missed = 0; s.recvFps = 100; }
        diagRingAdd(&one, &s);
        diagAdvice(&one, 0, 5, 0, t, sizeof(t));
        CHECK(strlen(t) > 20 && strlen(t) <= 102 && strchr(t, '.') != NULL);
    }
}

static void testKeys(void) {
    static DiagRing live;
    DiagView v;
    memset(&v, 0, sizeof(v));
    CHECK(diagViewKeys(&v, &live, 1) == DIAG_KEY_BIT(DIAG_KEY_HISTORY));
    CHECK(diagViewKeys(&v, &live, 0) == 0);
    for (int i = 1; i <= 3; i++) {
        DiagSample s = good(i * SEC);
        diagRingAdd(&live, &s);
    }
    CHECK(!(diagViewKeys(&v, &live, 1) & DIAG_KEY_BIT(DIAG_KEY_FORWARD)));
    // Back while they come: paused, one second back; the clock is that of the newest second
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_BACK, 5 * SEC, 1000));
    CHECK(v.paused && v.ago == 1 && v.wallS == 998 && v.serial == 1);
    // Held as they were
    DiagSample more = good(4 * SEC);
    diagRingAdd(&live, &more);
    CHECK(v.held.count == 3 && diagRingAt(&v.held, 1)->load.atNs == 2 * SEC);
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_BACK, 5 * SEC, 1000) && v.ago == 2);
    CHECK(!diagViewPress(&v, &live, 1, DIAG_KEY_BACK, 5 * SEC, 1000) && v.ago == 2 && v.serial == 2);
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_FORWARD, 5 * SEC, 1000) && diagViewPress(&v, &live, 1, DIAG_KEY_FORWARD, 5 * SEC, 1000));
    CHECK(v.ago == 0 && !diagViewPress(&v, &live, 1, DIAG_KEY_FORWARD, 5 * SEC, 1000) && v.paused);
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_NETWORK, 5 * SEC, 1000) && v.network && v.paused);
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_HISTORY, 5 * SEC, 1000) && v.history);
    CHECK(diagViewKeys(&v, &live, 1) == DIAG_KEY_BIT(DIAG_KEY_HISTORY));
    CHECK(!diagViewPress(&v, &live, 1, DIAG_KEY_PAUSE, 5 * SEC, 1000));
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_HISTORY, 5 * SEC, 1000) && !v.history && v.paused);
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_PAUSE, 5 * SEC, 1000) && !v.paused);
    CHECK(diagViewPress(&v, &live, 1, DIAG_KEY_PAUSE, 5 * SEC, 1000) && v.paused && v.ago == 0 && v.held.count == 4);
    unsigned was = v.serial;
    diagViewLive(&v);
    diagViewLive(&v);
    CHECK(!v.paused && v.network && v.serial == was + 1);
    // Where they are: apart, inside the drawing, and only those that are on
    float end = 0.0f;
    for (int k = DIAG_KEY_BACK; k < DIAG_KEYS; k++) {
        float x, w;
        diagKeyRect(k, &x, &w);
        CHECK(x >= end && x + w <= 404.0f && w >= 44.0f);
        end = x + w;
        CHECK(diagKeyAt(x + w * 0.5f, 110, 100, ~0) == k);
        CHECK(diagKeyAt(x + w * 0.5f, 110, 100, ~DIAG_KEY_BIT(k)) == DIAG_KEY_NONE);
        CHECK(diagKeyAt(x + w * 0.5f, 99, 100, ~0) == 0 && diagKeyAt(x + w * 0.5f, 100 + DIAG_KEY_H, 100, ~0) == 0);
    }
}

static void testPress(void) {
    DiagPress p;
    memset(&p, 0, sizeof(p));
    int64_t t = SEC;
    // Down and up on it
    CHECK(diagPressStep(&p, 1, DIAG_KEY_PAUSE, 1, 1, t) == 0 && p.src == 2);
    CHECK(diagPressStep(&p, 1, DIAG_KEY_PAUSE, 1, 0, t + SEC) == 0);
    CHECK(diagPressStep(&p, 1, DIAG_KEY_PAUSE, 0, 0, t + 2 * SEC) == DIAG_KEY_PAUSE && p.src == 0);
    // Let go elsewhere, or pulled elsewhere
    diagPressStep(&p, 1, DIAG_KEY_PAUSE, 1, 1, t);
    CHECK(diagPressStep(&p, 1, DIAG_KEY_NONE, 0, 0, t) == 0 && p.src == 0);
    CHECK(diagPressStep(&p, 1, DIAG_KEY_PAUSE, 1, 0, t) == 0 && p.src == 0);
    CHECK(diagPressStep(&p, 1, DIAG_KEY_PAUSE, 0, 0, t) == 0);
    // The pointer goes to another ray
    diagPressStep(&p, 1, DIAG_KEY_PAUSE, 1, 1, t);
    CHECK(diagPressStep(&p, 0, DIAG_KEY_PAUSE, 0, 0, t) == 0 && p.src == 0);
    // A step held: one at once as it is let go, or after 0.4 s ten a second and none as it is let go
    int n = 0;
    diagPressStep(&p, 1, DIAG_KEY_BACK, 1, 1, t);
    for (int ms = 10; ms <= 1000; ms += 10) n += diagPressStep(&p, 1, DIAG_KEY_BACK, 1, 0, t + ms * 1000000LL) == DIAG_KEY_BACK;
    CHECK(n == 7);
    CHECK(diagPressStep(&p, 1, DIAG_KEY_BACK, 0, 0, t + 2 * SEC) == 0);
}

static void testGraph(void) {
    static DiagRing r;
    static StatsGraph g;
    for (int i = 1; i <= DIAG_SAMPLES; i++) {
        DiagSample s = good(i * SEC);
        s.load.cpuPct = (float)(i % 100);
        if (i == 150) { s.worstMs = 90; s.missed = 12; s.rttMs = 55; }
        diagRingAdd(&r, &s);
    }
    float mem = 0;
    // As they come: the headset's lanes are left to statsGraphBuild, the network's are made here
    statsGraphBuild(&g, NULL, NULL, &mem);
    statsGraphDiag(&g, &r, 0, 0, 0);
    CHECK(g.samples == 0 && g.cursorAge < 0);
    statsGraphDiag(&g, &r, 0, 0, 1);
    CHECK(g.samples == SYS_HISTORY && g.network && g.lane[STATS_NET_RTT].on && g.lane[STATS_NET_RTT].hi == 20.0f);
    CHECK_NEAR(g.lane[STATS_NET_RECEIVED].hi, 144 * 1.1, 0.01);
    // Paused on second 150, 150 before the newest: the second page of two minutes, 30 s in from its right
    statsGraphBuild(&g, NULL, NULL, &mem);
    statsGraphDiag(&g, &r, 1, DIAG_SAMPLES - 150, 0);
    CHECK_NEAR(g.cursorAge, 30.0, 1e-3);
    CHECK(g.missed == 12 && g.worstMs == 90 && g.frameMs == 6.94f && g.low1Fps == 141);
    CHECK(g.lane[STATS_LANE_CPU].now == 50 && g.samples == SYS_HISTORY && g.age[g.samples - 1] <= 0.001f + 1.0f);
    int c = STATS_GRAPH_COLS - 1 - (int)(30.0f * STATS_GRAPH_COLS / STATS_GRAPH_HISTORY_S);
    CHECK(g.colHi[c] == 90 && g.colLo[c] == 6.94f && g.colHi[c + 8] < 8);
    int empty = 0;
    for (int i = 0; i < STATS_GRAPH_COLS; i++) empty += g.colHi[i] < 0;
    CHECK(empty <= 4);
    statsGraphDiag(&g, &r, 1, DIAG_SAMPLES - 150, 1);
    CHECK(g.lane[STATS_NET_RTT].now == 55 && g.lane[STATS_NET_RTT].hi == 80.0f);
    // The oldest page is half full
    statsGraphDiag(&g, &r, 1, DIAG_SAMPLES - 1, 0);
    CHECK(g.samples == 60 && g.lane[STATS_LANE_CPU].now == 1);
    // A second without a frame has none of their figures
    DiagSample s;
    diagSampleNone(&s);
    s.load.atNs = (DIAG_SAMPLES + 1) * SEC;
    diagRingAdd(&r, &s);
    statsGraphDiag(&g, &r, 1, 0, 0);
    CHECK(g.missed < 0 && g.frameMs < 0 && g.fps < 0 && g.frames > 0);
}

static void testSession(void) {
    static DiagSession s;
    static SysSummary a;
    DiagStream d;
    memset(&s, 0, sizeof(s));
    sysSummaryReset(&a);
    s.key = 7;
    CHECK(!diagSessionStream(&s, &d));
    for (int i = 0; i < 300; i++) sysSummaryFrame(&a, i == 9 ? 30.0f : 10.0f, 10.0f);
    SysSample x;
    sysSampleNone(&x);
    x.fps = 90; x.cpuC = 80; x.gpuC = 85;
    for (int i = 0; i < 5; i++) sysSummaryAdd(&a, &x);
    diagSessionAdd(&s, &a, 6.0);
    CHECK(!diagSessionStream(&s, &d));   // too short yet
    // The second stretch, after the flat window
    sysSummaryReset(&a);
    x.fps = 60; x.gpuC = 91;
    for (int i = 0; i < 15; i++) sysSummaryAdd(&a, &x);
    diagSessionAdd(&s, &a, 60.0);
    // 1000 frames with 10 lost, then a reconnect's 500 with 5
    diagSessionCount(&s, 400, 2);
    diagSessionCount(&s, 990, 10);
    diagSessionCount(&s, 495, 5);
    CHECK(s.received == 1485 && s.lost == 15);
    CHECK(diagSessionStream(&s, &d) && d.secs == 66 && d.missed == 2);
    CHECK_NEAR(d.fps, 67.5, 1e-3);
    CHECK_NEAR(d.lossPct, 1.0, 1e-3);
    CHECK(d.peakC == 91 && d.low1Fps > 0);
    s.key = 0;
    CHECK(!diagSessionStream(&s, &d));
}

static void testFile(void) {
    char dir[] = "/tmp/mlxr-diag-XXXXXX", path[128], config[128], small[8];
    CHECK(mkdtemp(dir) != NULL);
    snprintf(config, sizeof(config), "%s/config.ini", dir);
    CHECK(diagHistoryPath(config, path, sizeof(path)) && strncmp(path, dir, strlen(dir)) == 0 && strstr(path, "/" DIAG_HISTORY_FILE));
    CHECK(!diagHistoryPath(config, small, sizeof(small)));
    uint64_t desk = diagStreamKey("Desk PC", "Desktop"), game = diagStreamKey("Desk PC", "Portal 2");
    CHECK(desk != game && desk != diagStreamKey("Desk PCD", "esktop") && desk != diagStreamKey("Other", "Desktop"));
    CHECK(diagStreamKey("Desk PC", "") == 0 && diagStreamKey("Desk PC", NULL) == 0);
    DiagStream got[DIAG_HISTORY];
    CHECK(diagHistoryLoad(path, desk, got, DIAG_HISTORY) == 0);
    DiagStream d = { game, 1, 60, 1920, 1080, 90, MLXR_HUD_CODEC_AV1, 1, 1, SYS_NONE, SYS_NONE, 3, SYS_NONE, SYS_NONE };
    CHECK(diagHistoryAdd(path, &d) == 0);
    d = (DiagStream){ desk, 0, 3600, 2560, 1440, 144, MLXR_HUD_CODEC_HEVC, 1, 0, 143.4f, 118.2f, 512, 0.12f, 93 };
    for (int i = 1; i <= 11; i++) {
        d.startS = 1700000000 + i;
        CHECK(diagHistoryAdd(path, &d) == 0);
    }
    // The last eight, the newest first; the other app's still there, with what it did not know unknown
    CHECK(diagHistoryLoad(path, desk, got, DIAG_HISTORY) == 8 && got[0].startS == 1700000011 && got[7].startS == 1700000004);
    CHECK(got[0].secs == 3600 && got[0].width == 2560 && got[0].rate == 144 && got[0].codec == MLXR_HUD_CODEC_HEVC
          && got[0].tenBit && !got[0].hdr && got[0].missed == 512 && got[0].peakC == 93);
    CHECK_NEAR(got[0].fps, 143.4, 0.01);
    CHECK_NEAR(got[0].low1Fps, 118.2, 0.01);
    CHECK_NEAR(got[0].lossPct, 0.12, 0.001);
    CHECK(diagHistoryLoad(path, game, got, DIAG_HISTORY) == 1 && got[0].fps < 0 && got[0].lossPct < 0 && got[0].peakC < 0);
    // No name in it
    FILE* f = fopen(path, "r");
    CHECK(f != NULL);
    char text[8192];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    text[n] = '\0';
    fclose(f);
    CHECK(strstr(text, "Desk") == NULL && strstr(text, "Portal") == NULL);
    // Damaged lines are passed over, and gone with the next stream
    f = fopen(path, "a");
    fprintf(f, "nonsense\n%016llx 12 13\n", (unsigned long long)desk);
    fclose(f);
    CHECK(diagHistoryLoad(path, desk, got, DIAG_HISTORY) == 8);
    // All of them together stay under their own limit, the oldest first to go
    for (int i = 0; i < DIAG_HISTORY_ALL + 5; i++) {
        d.key = 1000 + (uint64_t)i;
        CHECK(diagHistoryAdd(path, &d) == 0);
    }
    CHECK(diagHistoryLoad(path, desk, got, DIAG_HISTORY) == 0 && diagHistoryLoad(path, 1004, got, DIAG_HISTORY) == 0);
    CHECK(diagHistoryLoad(path, 1005, got, DIAG_HISTORY) == 1);
    char gone[160];
    snprintf(gone, sizeof(gone), "%s/none/x", dir);
    CHECK(diagHistoryAdd(gone, &d) < 0);
    unlink(path);
    CHECK(rmdir(dir) == 0);   // no .tmp left
}

int main(void) {
    testRing();
    testJudge();
    testAdvice();
    testKeys();
    testPress();
    testGraph();
    testSession();
    testFile();
    return checksDone("diag");
}
