// Lane streamtest-160: the stream test's plan, measuring and ranking (stream/stream_test.h), driven by made-up PCs,
// links and decoders. No network.
#include <string.h>

#include "../../stream/stream_test.h"
#include "../../xr/core/xr_abr.h"
#include "../../xr/core/xr_hud.h"
#include "../xrcore/check.h"

static int usual(int w, int h, int fps) {   // the app's own curve, near enough
    double k = 80000.0 * ((double)w * h) / (2560.0 * 1440.0) * (fps > 90 ? 1.2 : 1.0);
    if (k > 150000) k = 150000;
    return (int)(k / 500) * 500;
}

// A PC, its link and the headset
typedef struct World {
    double linkMbps;           // loses frames above it
    double decodeMpix;         // million pixels a second the decoder does
    double encodeMpix;
    double screenFps;          // new pictures a second on the PC, 0: as many as asked
    double fill;               // share of the asked bitrate that comes
    int sends;                 // codecs the PC really sends (others: H.264 comes)
    int dead;                  // no stream at all
} World;

static void run(const World* w, MlxrStResult* r) {
    const MlxrStMode* a = &r->mode;
    double mpix = (double)a->width * a->height * a->fps / 1e6;
    double fps = w->screenFps > 0 && w->screenFps < a->fps ? w->screenFps : a->fps;
    if (mpix > w->encodeMpix) fps = fps * w->encodeMpix / mpix;
    double perFrame = (double)a->width * a->height / 1e6;
    double dec = fps * perFrame > w->decodeMpix ? w->decodeMpix / perFrame : fps;
    double kbps = a->kbps * w->fill * fps / a->fps;
    double lossShare = kbps > w->linkMbps * 1000 ? .06 : 0;
    MlxrStMeter m;
    mlxr_st_meter_reset(&m);
    for (int t = 0; t <= 6000; t += 250) {
        MlxrStCounters c = { .ms = 1000 + t };
        double s = t / 1000.0;
        c.received = (uint64_t)(fps * (1 - lossShare) * s);
        c.lost = (uint64_t)(fps * lossShare * s);
        c.decoded = (uint64_t)(dec * (1 - lossShare) * s);
        c.bytes = (uint64_t)(kbps * 125 * s);
        c.packetsExpected = (uint64_t)(kbps * 125 / 1400 * s);
        c.packetsReceived = (uint64_t)((double)c.packetsExpected * (1 - lossShare));
        c.decodeN = c.decoded;
        c.decodeMsSum = (double)c.decoded * 1000.0 * perFrame / w->decodeMpix;
        c.hostN = c.received;
        c.hostMsSum = (double)c.received * 1000.0 * perFrame / w->encodeMpix;
        c.rttMs = 4;
        c.jitterMs = 1;
        c.codec = (w->sends & MLXR_ST_BIT(a->codec)) ? a->codec : MLXR_ST_H264;
        mlxr_st_meter_add(&m, &c);
    }
    mlxr_st_meter_read(&m, &r->m);
    mlxr_st_judge(r, !w->dead);
}

#define ALL (MLXR_ST_BIT(MLXR_ST_H264) | MLXR_ST_BIT(MLXR_ST_HEVC) | MLXR_ST_BIT(MLXR_ST_AV1))

static MlxrStSetup wide(int hz) {
    MlxrStSetup s = { .hz = hz, .nSizes = 3, .width = { 2560, 3440, 5120 }, .height = { 1080, 1440, 2160 },
                      .codecs = ALL, .capKbps = 200000, .usualKbps = usual, .budgetMs = 90000, .tryMs = 9500 };
    return s;
}

static MlxrStPicks go(const MlxrStSetup* s, const World* w, MlxrStPlan* p) {
    MlxrStResult r;
    int t = 0;
    mlxr_st_plan_init(p, s);
    while (mlxr_st_plan_next(p, t, &r)) {
        run(w, &r);
        mlxr_st_plan_add(p, &r);
        t += s->tryMs;
        CHECK(r.mode.kbps <= s->capKbps);
        CHECK(s->codecs & MLXR_ST_BIT(r.mode.codec));
        CHECK(r.mode.codec != MLXR_ST_H264 || r.mode.width <= 4096);
        for (int i = 0; i + 1 < p->n; i++) CHECK(memcmp(&p->r[i].mode, &r.mode, sizeof(r.mode)) != 0);
    }
    CHECK(t <= s->budgetMs);
    MlxrStPicks k;
    mlxr_st_pick(p, &k);
    return k;
}

static void testMeter(void) {
    MlxrStMeter m;
    MlxrStMeasure o;
    mlxr_st_meter_reset(&m);
    mlxr_st_meter_read(&m, &o);
    CHECK(o.ms == 0 && o.frames == 0 && o.rttMs < 0 && o.decodeMs < 0);
    // the totals from before the measuring do not count
    MlxrStCounters c = { .ms = 5000, .received = 1000, .lost = 50, .decoded = 990, .bytes = 1000000, .packetsExpected = 9000,
                         .packetsReceived = 8000, .decodeMsSum = 500, .decodeN = 100, .hostMsSum = 400, .hostN = 100,
                         .rttMs = 5, .jitterMs = 1, .codec = MLXR_ST_HEVC };
    mlxr_st_meter_add(&m, &c);
    c.ms += 1000; c.received += 90; c.decoded += 90; c.bytes += 1000000; c.packetsExpected += 1000; c.packetsReceived += 1000;
    c.decodeMsSum += 360; c.decodeN += 90; c.hostMsSum += 270; c.hostN += 90;
    mlxr_st_meter_add(&m, &c);
    c.ms += 1000; c.received += 45; c.lost += 45; c.decoded += 45; c.bytes += 500000; c.packetsExpected += 1000;
    c.packetsReceived += 500; c.rttMs = 7; c.jitterMs = 3;
    mlxr_st_meter_add(&m, &c);
    mlxr_st_meter_read(&m, &o);
    CHECK(o.ms == 2000 && o.frames == 135);
    CHECK_NEAR(o.receivedFps, 67.5, .01);
    CHECK_NEAR(o.worstFps, 45, .01);
    CHECK_NEAR(o.frameLoss, 25, .01);
    CHECK_NEAR(o.packetLoss, 25, .01);
    CHECK_NEAR(o.rttMs, 6, .01);
    CHECK_NEAR(o.jitterMs, 2, .01);
    CHECK_NEAR(o.decodeMs, 4, .01);
    CHECK_NEAR(o.hostMs, 3, .01);
    CHECK(o.kbps == 6000);
    CHECK(o.codec == MLXR_ST_HEVC);
    // late packets filled in after the start are no negative loss
    c.ms += 1000; c.packetsReceived += 5000;
    mlxr_st_meter_add(&m, &c);
    mlxr_st_meter_read(&m, &o);
    CHECK_NEAR(o.packetLoss, 0, .001);
    // what is not known stays unknown
    mlxr_st_meter_reset(&m);
    MlxrStCounters u = { .ms = 1, .rttMs = -1, .jitterMs = -1 };
    mlxr_st_meter_add(&m, &u);
    u.ms = 1501; u.received = 3;
    mlxr_st_meter_add(&m, &u);
    mlxr_st_meter_read(&m, &o);
    CHECK(o.rttMs < 0 && o.jitterMs < 0 && o.decodeMs < 0 && o.hostMs < 0);
}

static MlxrStResult one(int fps, double rx, double dec, double decMs, double hostMs, int got) {
    MlxrStResult r = { .mode = { 2560, 1440, fps, MLXR_ST_HEVC, 80000 } };
    r.m = (MlxrStMeasure){ .ms = 6000, .frames = (uint64_t)(rx * 6), .receivedFps = rx, .decodedFps = dec, .worstFps = rx,
                           .rttMs = 4, .jitterMs = 1, .decodeMs = decMs, .hostMs = hostMs, .kbps = got, .codec = MLXR_ST_HEVC };
    return r;
}

static void testJudge(void) {
    MlxrStResult r = one(90, 90, 90, 4, 5, 79000);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_GOOD && r.rateProven && r.bitrateProven);
    CHECK(!mlxr_st_clearly_bad(&r.mode, &r.m));
    // a still desktop: nothing wrong, nothing proven, not ended early
    r = one(90, 20, 20, 4, 3, 900);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_GOOD && !r.rateProven && !r.bitrateProven);
    CHECK(!mlxr_st_clearly_bad(&r.mode, &r.m));
    // just under and at the 35 %
    r = one(90, 90, 90, 4, 5, 27999);
    mlxr_st_judge(&r, 1);
    CHECK(!r.bitrateProven);
    r.m.kbps = 28000;
    mlxr_st_judge(&r, 1);
    CHECK(r.bitrateProven);
    // next to nothing sent
    r = one(90, 2, 2, 4, 3, 100);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_LITTLE);
    r = one(90, 0, 0, -1, -1, 0);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_FAILED);
    r.m.packetLoss = 3;   // packets came and not one whole frame
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_NETWORK);
    // the decoder behind, and too slow a frame; a frame longer than its turn alone is not (it works on several)
    r = one(90, 90, 70, 9, 5, 79000);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_DECODER);
    r = one(90, 90, 90, 18, 5, 79000);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_DECODER);
    r = one(90, 90, 90, 13, 5, 79000);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_GOOD);
    // the PC's encoder is what holds the rate down; a 60 Hz monitor on the PC is not a slow PC
    r = one(144, 100, 100, 4, 10, 50000);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_PC);
    r = one(144, 60, 60, 4, 4, 33000);
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_GOOD && !r.rateProven);
    // the network goes before the decoder: lost frames slow both
    r = one(90, 80, 60, 9, 5, 60000);
    r.m.frameLoss = 1.5;
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_NETWORK);
    r = one(90, 90, 90, 4, 5, 79000);
    r.m.jitterMs = 13;
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_NETWORK);
    r.m.codec = MLXR_ST_H264;
    mlxr_st_judge(&r, 1);
    CHECK(r.verdict == MLXR_ST_CHANGED && !r.bitrateProven);
    mlxr_st_judge(&r, 0);
    CHECK(r.verdict == MLXR_ST_FAILED);
    // ending early
    r = one(90, 85, 85, 4, 5, 79000);
    r.m.frameLoss = 6;
    CHECK(mlxr_st_clearly_bad(&r.mode, &r.m));
    r.m.ms = 1500;
    CHECK(!mlxr_st_clearly_bad(&r.mode, &r.m));
    r = one(90, 90, 50, 20, 5, 79000);
    CHECK(mlxr_st_clearly_bad(&r.mode, &r.m));
}

static void testSizes(void) {
    int w[3], h[3];
    const int w169[] = { 1280, 1920, 2560, 3840 }, h169[] = { 720, 1080, 1440, 2160 };
    CHECK(mlxr_st_pick_sizes(w169, h169, 4, w, h) == 3 && w[0] == 1920 && w[1] == 2560 && w[2] == 3840);
    const int w219[] = { 2560, 3440, 3840, 5120 }, h219[] = { 1080, 1440, 1600, 2160 };
    CHECK(mlxr_st_pick_sizes(w219, h219, 4, w, h) == 3 && w[1] == 3440 && w[2] == 5120);
    CHECK(mlxr_st_pick_sizes(w219, h219, 3, w, h) == 3 && w[2] == 3840);
    CHECK(mlxr_st_pick_sizes(w169, h169, 2, w, h) == 1 && w[0] == 1920);
    CHECK(mlxr_st_pick_sizes(w169, h169, 0, w, h) == 0);
    CHECK(mlxr_st_low_hz(144) == 72 && mlxr_st_low_hz(120) == 60 && mlxr_st_low_hz(90) == 72 && mlxr_st_low_hz(72) == 60);
    CHECK(mlxr_st_cap_kbps(MLXR_ABR_USB) > mlxr_st_cap_kbps(MLXR_ABR_ADAPTER));
    CHECK(mlxr_st_cap_kbps(MLXR_ABR_UNKNOWN) <= MLXR_ABR_CAP_KBPS);
    CHECK(MLXR_ST_H264 == MLXR_HUD_CODEC_H264 && MLXR_ST_HEVC == MLXR_HUD_CODEC_HEVC && MLXR_ST_AV1 == MLXR_HUD_CODEC_AV1);
}

static void testRuns(void) {
    MlxrStPlan p;
    MlxrStSetup s = wide(144);
    // everything is fast and the PC's picture moves: the largest size for the picture, the headset's rate for latency
    World w = { 1000, 4000, 4000, 0, 1, ALL, 0 };
    MlxrStPicks k = go(&s, &w, &p);
    CHECK(k.latency >= 0 && k.balanced >= 0 && k.picture >= 0);
    CHECK(p.r[k.picture].mode.height == 2160);
    CHECK(p.r[k.latency].mode.fps == 144);
    CHECK(p.r[k.balanced].mode.height == 1440);
    int raised = 0;
    for (int i = 0; i < p.n; i++) raised += p.r[i].raised;
    CHECK(raised == 1);
    CHECK(p.n >= 4 && p.n <= 9);

    // a link of 60 Mbps: no pick above it, and all three proven
    w = (World){ 60, 4000, 4000, 0, 1, ALL, 0 };
    k = go(&s, &w, &p);
    CHECK(k.latency >= 0 && k.balanced >= 0 && k.picture >= 0);
    CHECK(p.r[k.picture].mode.kbps <= 60000 && p.r[k.latency].mode.kbps <= 60000);
    CHECK(p.r[k.balanced].bitrateProven);

    // a decoder good for 3440x1440 at 90: that size runs slower, and the small one at the headset's rate
    w = (World){ 1000, 500, 4000, 0, 1, ALL, 0 };
    k = go(&s, &w, &p);
    CHECK(k.picture >= 0 && p.r[k.picture].mode.height == 1440 && p.r[k.picture].mode.fps == 72);
    CHECK(k.latency >= 0 && p.r[k.latency].mode.fps == 144 && p.r[k.latency].mode.height == 1080);

    // a still desktop: answers, none claimed as proven, and the bitrate never raised
    w = (World){ 1000, 4000, 4000, 20, .1, ALL, 0 };
    k = go(&s, &w, &p);
    CHECK(k.balanced >= 0 && !p.r[k.balanced].bitrateProven && !p.r[k.balanced].rateProven);
    for (int i = 0; i < p.n; i++) CHECK(!p.r[i].raised);

    // nothing good, and what stood in the way
    w = (World){ 1, 4000, 4000, 0, 1, ALL, 0 };
    k = go(&s, &w, &p);
    CHECK(k.latency < 0 && k.balanced < 0 && k.picture < 0 && k.limit == MLXR_ST_NETWORK);
    w = (World){ 1000, 50, 4000, 0, 1, ALL, 0 };
    k = go(&s, &w, &p);
    CHECK(k.balanced < 0 && k.limit == MLXR_ST_DECODER);
    w = (World){ 1000, 4000, 50, 0, 1, ALL, 0 };
    k = go(&s, &w, &p);
    CHECK(k.balanced < 0 && k.limit == MLXR_ST_PC);
    w = (World){ 1000, 4000, 4000, 2, .1, ALL, 0 };
    k = go(&s, &w, &p);
    CHECK(k.balanced < 0 && k.limit == MLXR_ST_LITTLE && p.n == 3);
    w = (World){ 1000, 4000, 4000, 0, 1, ALL, 1 };
    k = go(&s, &w, &p);
    CHECK(k.balanced < 0 && k.limit == MLXR_ST_FAILED && p.n == 2);

    // a PC that says AV1 and sends H.264 does not get AV1 asked for again
    w = (World){ 1000, 4000, 4000, 0, 1, MLXR_ST_BIT(MLXR_ST_H264) | MLXR_ST_BIT(MLXR_ST_HEVC), 0 };
    k = go(&s, &w, &p);
    int av1 = 0;
    for (int i = 0; i < p.n; i++) av1 += p.r[i].mode.codec == MLXR_ST_AV1;
    CHECK(av1 == 1 && k.balanced >= 0 && p.r[k.balanced].mode.codec == MLXR_ST_HEVC);

    // H.264 only, one size, 60 Hz: still ends, still answers; and one bad connection does not end it
    MlxrStSetup small = { .hz = 60, .nSizes = 2, .width = { 1920, 2560 }, .height = { 1080, 1440 },
                          .codecs = MLXR_ST_BIT(MLXR_ST_H264), .capKbps = 150000, .usualKbps = usual, .budgetMs = 90000, .tryMs = 9500 };
    w = (World){ 1000, 4000, 4000, 0, 1, MLXR_ST_BIT(MLXR_ST_H264), 0 };
    k = go(&small, &w, &p);
    CHECK(k.latency >= 0 && k.picture >= 0);
    MlxrStResult r;
    mlxr_st_plan_init(&p, &small);
    CHECK(mlxr_st_plan_next(&p, 0, &r));
    mlxr_st_judge(&r, 0);
    mlxr_st_plan_add(&p, &r);
    CHECK(mlxr_st_plan_next(&p, 9000, &r) && r.mode.codec == MLXR_ST_H264);
    // no time for another whole try
    CHECK(!mlxr_st_plan_next(&p, 80501, &r));
    small.nSizes = 0;
    mlxr_st_plan_init(&p, &small);
    CHECK(!mlxr_st_plan_next(&p, 0, &r));
}

static void testLines(void) {
    char b[512];
    MlxrStResult r = one(90, 89.96, 90, 4, -1, 79000);
    mlxr_st_judge(&r, 1);
    mlxr_st_result_text(&r, b, sizeof(b));
    CHECK(strstr(b, "size=2560x1440 fps=90 codec=hevc kbps=80000 limit=good rx=90.0 ") == b);
    CHECK(strstr(b, " hostms=-1.0 got=79000 rate_proven=1 bitrate_proven=1") != NULL);
    CHECK(!strcmp(mlxr_st_verdict_name((MlxrStVerdict)99), "failed"));
}

int main(void) {
    testMeter();
    testJudge();
    testSizes();
    testRuns();
    testLines();
    return checksDone("stream_test");
}
