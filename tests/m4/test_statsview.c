// Moonlight XR Native, tests/m4: the Graphs stats and the stats on the wrist (lane stats-view). Drawn with full,
// empty and partly missing data and with extremes; how often they are drawn, and that the frame graph goes up
// alone between; the wrist through the same seams the input code reads: where it is, that nothing hovers or
// grabs it, and that it is the last of the frame's layers, its coming and going moving no other. GPLv3.
//   test_m4_statsview DIR      also saves pictures of each style into DIR
//   test_m4_statsview bench    also times the two drawings
#include "check.h"
#include "scene.h"
#include "xr_fitres.h"

#include "stb_image_write.h"

#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define FAKE(n) ((uintptr_t)(n))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define SEC 1000000000LL

static XrPosef aims[2];
static unsigned aimFlags[2];
static int locates;
#define leftAim aims[HAND_LEFT]
#define leftFlags aimFlags[HAND_LEFT]

static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    (void)ctx; (void)time;
    CHECK((space == LEFT_AIM || space == RIGHT_AIM) && base == LOCAL);
    locates++;
    int h = space == RIGHT_AIM;
    out->locationFlags = aimFlags[h];
    out->pose = aims[h];
    return XR_SUCCESS;
}
static int fakeActive(XrCtx* ctx, XrAction a, int hand) {
    (void)ctx; (void)a;
    return hand == HAND_LEFT || hand == HAND_RIGHT;
}

static void seams(XrCtx* c) {
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[HAND_LEFT] = LEFT_AIM;
    c->aimSpaces[HAND_RIGHT] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x401);
    c->locateSpace = fakeLocate;
    c->poseActive = fakeActive;
    c->profileKind[0] = c->profileKind[1] = PROFILE_CONTROLLER;
    c->headPose.orientation.w = 1.0f;
    c->headPoseValid = 1;
}

static void slotPng(Scene* s, const char* dir, const char* name) {
    if (dir == NULL) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    UiRectPx r = xrAtlasRect(ATLAS_OVERLAY);
    const uint8_t* px = xrAtlasPixels(s->ctx);
    int w = r.w, h = s->ctx->overlayH;
    uint8_t* out = malloc((size_t)w * h * 3 + 1);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            // Over a mid grey and blue picture
            const uint8_t* p = px + ((size_t)(r.y + y) * UI_ATLAS_W + (size_t)(r.x + x)) * 4;
            static const int UNDER[3] = { 70, 90, 120 };
            for (int k = 0; k < 3; k++) out[(y * w + x) * 3 + k] = (uint8_t)(p[k] + UNDER[k] * (255 - p[3]) / 255);
        }
    }
    if (h > 0) stbi_write_png(path, w, h, 3, out, w * 3);
    free(out);
}

static void frameAt(Scene* s, const char* text, int64_t now) {
    XrCtx* c = s->ctx;
    s->live = s->settings;
    xrSettingsFromCtx(c, &s->live);
    xrStatsWristFrame(c, now);
    xrPanelsUpdate(c, &s->live, &s->launcher, text, "10:42", now);
    XrFrameIn in;
    memset(&in, 0, sizeof(in));
    xrDefaultPlacement(&in.distance, &in.quadWidth, &in.curvature);
    in.headLocked = s->settings.head_locked;
    memset(&s->out, 0, sizeof(s->out));
    xrBuildLayers(c, &in, &s->out);
}

static int drawsOf(Scene* s) {
    int n;
    double ms;
    xrPanelsStats(s->ctx, &n, &ms);
    return n;
}

// A hand so that the window on it faces the head, turned away by deg
static XrPosef wristLocal(XrCtx* c, int h) {
    XrPosef local = statsWristLocal(c->statsWristSide);
    return h == HAND_RIGHT ? wristKeysMirror(local) : local;
}
static void turnHand(XrCtx* c, int h, float deg) {
    XrPosef local = wristLocal(c, h);
    Vec3 up = { 0, 1, 0 };
    aims[h].orientation = quatNorm(quatMul(axisAngleQuat(up, deg * (float)M_PI / 180.0f), quatConj(local.orientation)));
    Vec3 l = { local.position.x, local.position.y, local.position.z };
    Vec3 o = quatRotate(aims[h].orientation, l);
    aims[h].position = (XrVector3f){ c->headPose.position.x - o.x, c->headPose.position.y - o.y,
                                     c->headPose.position.z - 0.42f - o.z };
    aimFlags[h] = 0xF;
}
static void turnWrist(XrCtx* c, float deg) { turnHand(c, HAND_LEFT, deg); }

static uint32_t slotSum(XrCtx* c, int strip) {
    UiRectPx r = xrAtlasRect(ATLAS_OVERLAY), q = xrAtlasRect(ATLAS_STATS_STRIP);
    const uint8_t* px = xrAtlasPixels(c);
    uint32_t sum = 2166136261u;
    for (int y = r.y; y < r.y + r.h; y++) {
        if ((y >= q.y && y < q.y + q.h) != strip) continue;
        const uint8_t* row = px + ((size_t)y * UI_ATLAS_W + (size_t)r.x) * 4;
        for (int x = 0; x < r.w * 4; x++) sum = (sum ^ row[x]) * 16777619u;
    }
    return sum;
}

static const XrCompositionLayerQuad* wristQuad(Scene* s) {
    const XrCompositionLayerQuad* last = (const XrCompositionLayerQuad*)s->out.order[s->out.count - 1];
    return last->type == XR_TYPE_COMPOSITION_LAYER_QUAD && last->size.width == STATS_WRIST_W ? last : NULL;
}

static void testDrawing(Scene* s, const char* dir) {
    XrCtx* c = s->ctx;
    int64_t t = 1000 * SEC;
    c->overlayVisible = 1;
    c->statsStyle = STATS_STYLE_GRAPHS;
    // Nothing read yet: nothing up
    frameAt(s, "", t);
    CHECK(!statsShown(c) && c->overlayH == 0);
    // Everything
    scene_fake_load(c, 144);
    frameAt(s, "", t += SEC);
    CHECK(statsShown(c) && c->overlayStrip && c->overlayH > 340 && c->overlayH <= ATLAS_OVERLAY_H);
    int full = c->overlayH;
    slotPng(s, dir, "graphs-full");
    // The frame graph alone draws the same strip the whole drawing has, and touches nothing else
    uint32_t strip = slotSum(c, 1), rest = slotSum(c, 0);
    frameAt(s, "", t += SEC / 4);
    CHECK(slotSum(c, 1) == strip);
    CHECK(slotSum(c, 0) == rest);
    frameRingAdd(&c->frameRing, 60.0f);
    frameAt(s, "", t += SEC / 4);
    CHECK(slotSum(c, 1) != strip && slotSum(c, 0) == rest);
    scene_fake_load(c, 90);
    frameAt(s, "", t += SEC);
    slotPng(s, dir, "graphs-90hz");
    // Partly missing: no GPU figures at all, a gap in the CPU's, no stream
    scene_fake_load(c, 144);
    for (int i = 0; i < SYS_HISTORY; i++) {
        SysSample* p = &c->sysHistory.s[i];
        p->gpuPct = p->gpuMemMb = p->gpuMhz = p->latencyMs = p->mbps = p->watts = SYS_NONE;
        if (i > 40 && i < 60) p->cpuPct = SYS_NONE;
    }
    frameAt(s, "", t += SEC);
    CHECK(statsShown(c) && c->overlayH < full - 80);
    slotPng(s, dir, "graphs-partly");
    // The histories without a frame yet: no strip, and none is drawn into the place it would have
    memset(&c->frameRing, 0, sizeof(c->frameRing));
    frameAt(s, "", t += SEC);
    CHECK(statsShown(c) && !c->overlayStrip);
    drawsOf(s);
    frameAt(s, "", t += SEC / 2);
    CHECK(drawsOf(s) == 0);
    slotPng(s, dir, "graphs-no-frames");
    // Only frames, the first few
    memset(&c->sysHistory, 0, sizeof(c->sysHistory));
    c->frameRing.targetMs = 6.94f;
    for (int i = 0; i < 90; i++) frameRingAdd(&c->frameRing, 6.94f);
    frameAt(s, "", t += SEC);
    CHECK(statsShown(c) && c->overlayStrip);
    slotPng(s, dir, "graphs-first-second");
    // Extremes: every figure past its scale
    scene_fake_load(c, 144);
    for (int i = 0; i < SYS_HISTORY; i++) {
        SysSample* p = &c->sysHistory.s[i];
        p->cpuPct = 250; p->gpuPct = i % 2 ? 0 : 100; p->gpuMemMb = 30000; p->cpuC = 140; p->gpuMhz = 99999;
        p->latencyMs = 99999; p->mbps = 99999; p->fps = 9999; p->watts = 999;
    }
    for (int i = 0; i < 500; i++) frameRingAdd(&c->frameRing, i % 3 ? 900.0f : 0.1f);
    frameAt(s, "", t += SEC);
    CHECK(statsShown(c) && c->overlayH <= ATLAS_OVERLAY_H);
    slotPng(s, dir, "graphs-extremes");
    // Back to lines and to the graphs again: each draws at once
    scene_fake_load(c, 144);
    c->statsStyle = STATS_STYLE_HUD;
    frameAt(s, "Latency 21 ms\nNetwork 148 Mb/s", t += 1000000);
    CHECK(c->overlayH < 100 && !c->overlayStrip);
    c->statsStyle = STATS_STYLE_GRAPHS;
    frameAt(s, "", t += 1000000);
    CHECK(c->overlayH == full && c->overlayStrip);
}

static void testCadence(Scene* s) {
    XrCtx* c = s->ctx;
    int64_t t = 5000 * SEC;
    c->overlayVisible = 1;
    c->statsStyle = STATS_STYLE_GRAPHS;
    scene_fake_load(c, 144);
    frameAt(s, "", t);
    drawsOf(s);
    for (int i = 0; i < 1440; i++) frameAt(s, "", t += SEC / 144);
    int n = drawsOf(s);
    printf("graphs in front: %d drawings in 10 s\n", n);
    CHECK(n >= 36 && n <= 40);
    // On the wrist and turned away: none; as it nears the eyes, at once
    c->statsPosition = STATS_POS_LEFT;
    turnWrist(c, 90.0f);
    for (int i = 0; i < 1440; i++) frameAt(s, "", t += SEC / 144);
    CHECK(drawsOf(s) == 0 && wristQuad(s) == NULL);
    turnWrist(c, 55.0f);
    frameAt(s, "", t += SEC / 144);
    CHECK(drawsOf(s) == 1 && wristQuad(s) == NULL);
    c->statsPosition = STATS_POS_FRONT;
}

// Native (lane diag-160): where every line of text of a drawing went: none cut, none off the window, no two on each
// other
static UiTextTraceEvent traced[64];
static int tracedN;
static void onText(const UiTextTraceEvent* e, void* user) {
    (void)user;
    CHECK(e->kind == UI_TEXT_TRACE_DRAW && !e->missing);
    if (e->ink_x0 <= e->ink_x1 && tracedN < 64) traced[tracedN++] = *e;
}
static void textFits(int h) {
    CHECK(tracedN > 1 && tracedN < 64);
    for (int i = 0; i < tracedN; i++) {
        const UiTextTraceEvent* a = &traced[i];
        int in = a->ink_x0 >= 8 && a->ink_x1 <= ATLAS_OVERLAY_W - 8 && a->ink_y0 >= 2 && a->ink_y1 <= (float)h - 2;
        if (!in) printf("off the window: %.*s\n", a->len, a->text);
        CHECK(in);
        for (int k = 0; k < i; k++) {
            const UiTextTraceEvent* b = &traced[k];
            int on = a->ink_x0 < b->ink_x1 && b->ink_x0 < a->ink_x1 && a->ink_y0 < b->ink_y1 && b->ink_y0 < a->ink_y1;
            if (on) printf("on each other: %.*s / %.*s\n", a->len, a->text, b->len, b->text);
            CHECK(!on);
        }
    }
    tracedN = 0;
}

static void testText(void) {
    static uint8_t px[ATLAS_OVERLAY_W * ATLAS_OVERLAY_H * 4];
    static DiagRing r;
    static StatsGraph g;
    UiFont* font = ui_font_default();
    UiCanvas cv;
    ui_cv_init(&cv, px, ATLAS_OVERLAY_W, ATLAS_OVERLAY_H);
    ui_text_set_trace(onText, NULL);
    // Every piece of advice at its longest, paused, both sets of lanes with large figures
    for (int k = 0; k < 20; k++) {
        memset(&r, 0, sizeof(r));
        DiagSample d;
        diagSampleNone(&d);
        d.load = (SysSample){ .atNs = SEC, .cpuPct = 100, .gpuPct = 100, .gpuMemMb = 15000, .cpuC = 90, .gpuC = 90, .gpuMhz = 1100,
                              .watts = 22.4f, .fps = 144, .displayHz = 144, .latencyMs = 1234, .mbps = 500, .lossPct = 0 };
        d.frames = 144; d.frameMs = d.targetMs = 6.94f; d.worstMs = 1234.5f; d.low1Fps = 120;
        d.recvFps = d.askedFps = 144; d.rttMs = 1234; d.jitterMs = 1; d.decodeMs = 3; d.slowed = 0;
        switch (k / 2) {
        case 0: d.load.lossPct = 100; break;
        case 1: d.jitterMs = 1234; break;
        case 2: d.recvFps = 0; break;
        case 3: d.decodeMs = 1234; break;
        case 4: d.missed = 1234; d.slowed = 3; break;
        case 5: d.missed = 1234; d.load.cpuC = 105; break;
        case 6: d.missed = 1234; break;
        case 7: d.missed = 1234; d.load.gpuPct = 50; break;
        case 8: d.recvFps = 114; break;
        default: break;
        }
        diagRingAdd(&r, &d);
        statsGraphBuild(&g, NULL, NULL, NULL);
        statsGraphDiag(&g, &r, 1, 0, k % 2);
        snprintf(g.when, sizeof(g.when), "20:48:58");
        snprintf(g.videoName, sizeof(g.videoName), "HEVC");
        snprintf(g.video, sizeof(g.video), "10-bit HDR");
        CHECK(diagAdvice(&r, 0, 1, 1, g.advice, sizeof(g.advice)) != DIAG_NO_DATA);
        UiTextLine line[4];
        CHECK(ui_text_wrap(font, UI_WEIGHT_REGULAR, 15.0f, g.advice, STATS_GRAPH_COLS, line, 4) <= 2);
        g.keys = ~0;
        ui_cv_clear(&cv);
        textFits(ui_draw_stats_graphs(&cv, font, &g));
    }
    // Native (lane detect-160): and the resolution's, live, at its longest
    for (int v = FIT_MORE; v <= FIT_FEWER; v++) {
        UiTextLine line[4];
        fitAdvice((FitVerdict)v, "1440p", 5120, 1440, g.advice, sizeof(g.advice));
        CHECK(ui_text_wrap(font, UI_WEIGHT_REGULAR, 15.0f, g.advice, STATS_GRAPH_COLS, line, 4) <= 2);
        ui_cv_clear(&cv);
        textFits(ui_draw_stats_graphs(&cv, font, &g));
    }
    DiagStream d[8];
    for (int i = 0; i < 8; i++) {
        d[i] = (DiagStream){ 42, 1766444880, 36000 + 59 * 60, 5120, 1440, 144, MLXR_HUD_CODEC_H264, 1, i % 2, 143.2f, 118,
                             1234567, 12.34f, 101 };
    }
    ui_cv_clear(&cv);
    int h = ui_draw_stats_history(&cv, font, d, 8, ~0);
    CHECK(h <= ATLAS_OVERLAY_H);
    textFits(h);
    ui_cv_clear(&cv);
    textFits(ui_draw_stats_history(&cv, font, d, 0, DIAG_KEY_BIT(DIAG_KEY_HISTORY)));
    ui_text_set_trace(NULL, NULL);
}

// Native (lane diag-160): paused, nothing is drawn but for a key's press; the pages and what they are high; the
// wrist has no keys and goes on as they come
static void testPaused(Scene* s, const char* dir) {
    XrCtx* c = s->ctx;
    int64_t t = 7000 * SEC;
    char tmp[] = "/tmp/mlxr-statsview-XXXXXX";
    c->overlayVisible = 1;
    c->statsStyle = STATS_STYLE_GRAPHS;
    c->statsPosition = STATS_POS_FRONT;
    scene_fake_load(c, 144);
    c->diagHistoryOn = 1;
    c->diagKey = 42;
    CHECK(mkdtemp(tmp) != NULL);
    snprintf(c->diagHistoryPath, sizeof(c->diagHistoryPath), "%s/h.txt", tmp);
    frameAt(s, "", t += 2 * SEC);
    int full = c->overlayH;
    CHECK(c->statsKeys == xrStatsKeys(c) && (c->statsKeys & DIAG_KEY_BIT(DIAG_KEY_PAUSE)));
    CHECK(full <= ATLAS_OVERLAY_H);
    DiagView* v = &c->diagView;
    uint32_t live = slotSum(c, 0);
    CHECK(diagViewPress(v, &c->diag, 1, DIAG_KEY_PAUSE, t, 1700000000));
    drawsOf(s);
    frameAt(s, "", t += 1000000);
    CHECK(drawsOf(s) == 1 && c->overlayH == full && !c->overlayStrip && slotSum(c, 0) != live);
    for (int i = 0; i < 1440; i++) {
        frameRingAdd(&c->frameRing, 9.0f);
        if (i % 144 == 0) {
            DiagSample d = *diagRingAt(&c->diag, 0);
            d.load.atNs += SEC;
            diagRingAdd(&c->diag, &d);
        }
        frameAt(s, "", t += SEC / 144);
    }
    CHECK(drawsOf(s) == 0);
    for (int i = 0; i < 20; i++) {
        uint32_t was = slotSum(c, 1);
        CHECK(diagViewPress(v, &c->diag, 1, DIAG_KEY_BACK, t, 1700000010));
        frameAt(s, "", t += SEC / 144);
        frameAt(s, "", t += SEC / 144);
        CHECK(slotSum(c, 1) != was);
    }
    CHECK(drawsOf(s) == 20 && c->overlayH == full);
    slotPng(s, dir, "graphs-paused");
    CHECK(diagViewPress(v, &c->diag, 1, DIAG_KEY_NETWORK, t, 0));
    frameAt(s, "", t += SEC / 144);
    CHECK(drawsOf(s) == 1 && c->overlayH == full);
    slotPng(s, dir, "graphs-paused-network");
    // The streams before: none, then eight, then a new one while they are up
    CHECK(diagViewPress(v, &c->diag, 1, DIAG_KEY_HISTORY, t, 0));
    frameAt(s, "", t += SEC / 144);
    CHECK(drawsOf(s) == 1 && c->overlayH < 140 && c->statsKeys == DIAG_KEY_BIT(DIAG_KEY_HISTORY));
    DiagStream d = { 42, 1700000000, 4321, 3440, 1440, 144, MLXR_HUD_CODEC_HEVC, 1, 1, 143.2f, 118, 1234567, 12.34f, 97 };
    for (int i = 0; i < 8; i++) CHECK(diagHistoryAdd(c->diagHistoryPath, &d) == 0);
    c->diagHistorySerial++;
    for (int i = 0; i < 300; i++) frameAt(s, "", t += SEC / 144);
    CHECK(drawsOf(s) == 1 && c->overlayH > 340 && c->overlayH <= ATLAS_OVERLAY_H);
    slotPng(s, dir, "graphs-history");
    CHECK(diagViewPress(v, &c->diag, 1, DIAG_KEY_HISTORY, t, 0));
    frameAt(s, "", t += SEC / 144);
    CHECK(c->overlayH == full && v->paused);
    // On the wrist: no keys, and as they come
    c->statsPosition = STATS_POS_LEFT;
    turnWrist(c, 5.0f);
    frameAt(s, "", t += SEC / 144);
    CHECK(!v->paused && xrStatsKeys(c) == 0 && c->statsKeys == 0 && c->overlayH < full);
    c->statsPosition = STATS_POS_FRONT;
    // Off and on again starts as they come; gamepad mode has no ray for the keys
    frameAt(s, "", t += SEC);
    CHECK(diagViewPress(v, &c->diag, 1, DIAG_KEY_BACK, t, 0));
    c->overlayVisible = 0;
    drawsOf(s);
    for (int i = 0; i < 300; i++) frameAt(s, "", t += SEC / 144);
    CHECK(!v->paused && drawsOf(s) == 0);
    c->overlayVisible = 1;
    c->padMode = 1;
    frameAt(s, "", t += SEC);
    CHECK(c->statsKeys == 0);
    c->padMode = 0;
    v->network = 0;
    c->diagHistoryOn = 0;
    CHECK(!(xrStatsKeys(c) & DIAG_KEY_BIT(DIAG_KEY_HISTORY)));
    unlink(c->diagHistoryPath);
    rmdir(tmp);
}

static void testWrist(Scene* s, const char* dir) {
    XrCtx* c = s->ctx;
    int64_t t = 9000 * SEC;
    static const char* const TEXT[] = {
        ("Display 144 Hz, 143 fps\nVideo 3440x1440, 144 fps\nDecoded 123456, dropped 12, decode 3.1 ms\n"
        "Bitrate 148000 kbps, units 654321, IDR requests 2, RTT 4 ms, pending 1\nAudio: 2ch, 40 ms buffered, 2 underruns, 0 lost"),
        "Latency 21 ms (host 4.2, network 3.1, decode 3.1)\nNetwork 148 Mb/s, loss 0.0%\n144 fps of 144 Hz",
        "148 Mb/s | 21 ms | dec 3.1 | loss 0.0% | 144 fps", "" };
    static const char* const NAME[] = { "full", "compact", "minimal", "graphs" };
    scene_fake_load(c, 144);
    c->overlayVisible = 1;
    for (int style = STATS_STYLE_FULL; style <= STATS_STYLE_GRAPHS; style++) {
        char name[64];
        c->statsStyle = style;
        c->statsPosition = STATS_POS_FRONT;
        frameAt(s, TEXT[style], t += 2 * SEC);
        unsigned front = s->out.count;
        CHECK(statsShown(c));
        snprintf(name, sizeof(name), "%s-front", NAME[style]);
        slotPng(s, dir, name);
        c->statsPosition = STATS_POS_LEFT;
        for (int side = STATS_WRIST_BACK; side <= STATS_WRIST_INSIDE; side++) {
            c->statsWristSide = side;
            turnWrist(c, 80.0f);
            frameAt(s, TEXT[style], t += 2 * SEC);
            CHECK(s->out.count == front - 1 && wristQuad(s) == NULL && !statsShown(c));
            const void* before[XR_FRAME_MAX_LAYERS];
            memcpy(before, s->out.order, sizeof(before));
            turnWrist(c, 5.0f);
            frameAt(s, TEXT[style], t += 2 * SEC);
            // As many layers as in front, the last of them the wrist's; the others where they were
            CHECK(s->out.count == front);
            const XrCompositionLayerQuad* q = wristQuad(s);
            CHECK(q != NULL && memcmp(before, s->out.order, sizeof(before[0]) * (front - 1)) == 0);
            if (q != NULL) {
                CHECK(q->space == LOCAL);
                XrPosef want = statsWristPose(leftAim, side);
                CHECK(memcmp(&want, &q->pose, sizeof(want)) == 0);
                CHECK_NEAR(q->size.height / q->size.width, (float)c->overlayH / (float)c->overlayW, 1e-4);
            }
        }
        snprintf(name, sizeof(name), "%s-wrist", NAME[style]);
        slotPng(s, dir, name);
        if (dir != NULL && style == STATS_STYLE_GRAPHS) {
            char path[512];
            snprintf(path, sizeof(path), "%s/view-wrist.png", dir);
            scene_render(s, 1600, 1200, 60.0f, path);
            c->statsPosition = STATS_POS_FRONT;
            frameAt(s, "", t += 2 * SEC);
            snprintf(path, sizeof(path), "%s/view-front.png", dir);
            scene_render(s, 1600, 1200, 60.0f, path);
            c->statsPosition = STATS_POS_LEFT;
        }
    }
    // Head locked: still in the room's space, with the hand
    c->statsWristSide = STATS_WRIST_BACK;
    s->settings.head_locked = c->headLockedPref = 1;
    turnWrist(c, 5.0f);
    frameAt(s, "", t += SEC);
    CHECK(wristQuad(s) != NULL && wristQuad(s)->space == LOCAL);
    s->settings.head_locked = c->headLockedPref = 0;
    // The right hand's ray through it is on what is behind, and a grip takes nothing
    frameAt(s, "", t += SEC);
    XrVector3f to = c->statsWrist[HAND_LEFT].pose.position;
    Vec3 from = { 0.25f, -0.35f, -0.1f }, d = vecNorm((Vec3){ to.x - from.x, to.y - from.y, to.z - from.z });
    Vec3 z = { -d.x, -d.y, -d.z }, up = { 0, 1, 0 }, x = vecNorm(vecCross(up, z)), y = vecCross(z, x);
    XrPosef aim = { quatFromBasis(x, y, z), { from.x, from.y, from.z } };
    float u, v;
    CHECK(screenProject(aim, c->statsWrist[HAND_LEFT].pose, STATS_WRIST_W, STATS_WRIST_W, 0.0f, 0, &u, &v));
    CHECK(xrHoverAt(c, aim, NULL, NULL, NULL) != HOVER_STATS);
    xrGrabStepAt(c, aim, 0, 1, 0.0f);
    CHECK(c->grabMode == GRAB_NONE && !c->statsOver && !c->statsMoved);
    xrGrabStepAt(c, aim, 0, 0, 0.0f);
    // Tracking lost: held, then gone; a bare hand has none
    leftFlags = 0;
    frameAt(s, "", t += 100000000);
    CHECK(wristQuad(s) != NULL);
    frameAt(s, "", t += 200000000);
    CHECK(wristQuad(s) == NULL);
    turnWrist(c, 5.0f);
    frameAt(s, "", t += SEC);
    CHECK(wristQuad(s) != NULL);
    c->profileKind[0] = PROFILE_HANDS;
    frameAt(s, "", t += SEC);
    CHECK(wristQuad(s) == NULL);
    c->profileKind[0] = PROFILE_CONTROLLER;
    // Off, and nothing drawn before the picture is up
    c->overlayVisible = 0;
    frameAt(s, "", t += SEC);
    CHECK(wristQuad(s) == NULL && !c->statsWrist[HAND_LEFT].shown);
    c->overlayVisible = 1;
    frameAt(s, "", t += SEC);
    CHECK(wristQuad(s) != NULL);
    // The fullest frame of test_budget.c (every bar button, head locked, the toast, the ray), on the wrist
    s->settings.head_locked = c->headLockedPref = 1;
    c->hoverKind = HOVER_BAR;
    Vec3 hand = { 0.2f, -0.3f, -0.3f }, at = { 0, -1.0f, -3.0f };
    scene_ray_to(s, hand, at);
    noticePush(&c->notices, TOAST_3D_ON, 0);
    Notice n;
    if (noticeAdvance(&c->notices, nowNs(), 0, &n)) xrPanelsToast(c, n.kind, n.arg);
    frameAt(s, "", t += SEC);
    unsigned wrist = s->out.count;
    CHECK(wristQuad(s) != NULL);
    c->statsPosition = STATS_POS_FRONT;
    frameAt(s, "", t += SEC);
    printf("bar, head locked, toast, ray: %u layers with the stats on the wrist, %u in front (+1 passthrough)\n", wrist,
           s->out.count);
    CHECK(wrist == s->out.count && wrist + 1 <= 16);
    // Held in front as the row sends it to the wrist: let go
    c->grabMode = GRAB_STATSMOVE;
    CHECK(cogApplyOption(c, COG_OPTION_STATS_POS, 1) == SETTING_STATS_POS);
    CHECK(c->grabMode == GRAB_NONE && c->statsPosition == STATS_POS_LEFT && cogOptionValue(c, COG_OPTION_STATS_POS, 0) == 1);
    for (int cell = COG_STATS_POS_CELLS - 1; cell >= 0; cell--) {
        CHECK(cogApplyOption(c, COG_OPTION_STATS_POS, cell) == SETTING_STATS_POS);
        CHECK(c->statsPosition == cell && cogOptionValue(c, COG_OPTION_STATS_POS, 0) == cell);
    }
}

// The quads of the stats on a wrist, in the order they go in, all at the end of the list. Returns how many.
static int wristQuads(Scene* s, const XrCompositionLayerQuad* q[2]) {
    int n = 0;
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* l = (const XrCompositionLayerQuad*)s->out.order[i];
        if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD && l->size.width == STATS_WRIST_W) {
            CHECK(n < 2);
            if (n < 2) q[n++] = l;
        }
        else {
            CHECK(n == 0);
        }
    }
    return n;
}
static int isOn(XrCtx* c, const XrCompositionLayerQuad* q, int h) {
    XrPosef want = wristWindowPose(aims[h], wristLocal(c, h));
    return memcmp(&want, &q->pose, sizeof(want)) == 0;
}

// Native (lane statswrists-160): the right wrist, and both: each by its own turn, of one picture
static void testBoth(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    seams(c);
    int64_t t = 20000 * SEC;
    const XrCompositionLayerQuad* q[2];
    scene_fake_load(c, 144);
    c->overlayVisible = 1;
    c->statsStyle = STATS_STYLE_GRAPHS;
    c->statsPosition = STATS_POS_FRONT;
    turnHand(c, HAND_LEFT, 5.0f);
    turnHand(c, HAND_RIGHT, 5.0f);
    locates = 0;
    frameAt(s, "", t += SEC);
    unsigned front = s->out.count;
    CHECK(locates == 0 && statsShown(c) && wristQuads(s, q) == 0);
    // Put on a wrist, they are drawn without the keys at once, and with them back in front
    CHECK(c->statsKeys != 0);
    drawsOf(s);
    c->statsPosition = STATS_POS_LEFT;
    frameAt(s, "", t += SEC / 100);
    CHECK(drawsOf(s) == 1 && c->statsKeys == 0);
    c->statsPosition = STATS_POS_FRONT;
    frameAt(s, "", t += SEC / 100);
    CHECK(drawsOf(s) == 1 && c->statsKeys != 0);
    // The same in gamepad mode and with motion aim on, which have no ray for the keys; a wrist has none to lose
    for (int pos = STATS_POS_FRONT; pos <= STATS_POS_LEFT; pos++) {
        c->statsPosition = pos;
        frameAt(s, "", t += 2 * SEC);
        for (int i = 0; i < 2; i++) {
            int* mode = i ? &c->motion.live : &c->padMode;
            drawsOf(s);
            *mode = 1;
            frameAt(s, "", t += SEC / 100);
            CHECK(drawsOf(s) == (pos == STATS_POS_FRONT) && c->statsKeys == 0);
            frameAt(s, "", t += SEC / 100);
            CHECK(drawsOf(s) == 0);
            *mode = 0;
            frameAt(s, "", t += SEC / 100);
            CHECK(drawsOf(s) == (pos == STATS_POS_FRONT) && (c->statsKeys != 0) == (pos == STATS_POS_FRONT));
        }
    }
    for (int side = STATS_WRIST_BACK; side <= STATS_WRIST_INSIDE; side++) {
        c->statsWristSide = side;
        for (int pos = STATS_POS_LEFT; pos <= STATS_POS_BOTH; pos++) {
            c->statsPosition = pos;
            for (int turned = 0; turned < 4; turned++) {
                int up[2];
                for (int h = 0; h < 2; h++) {
                    turnHand(c, h, turned >> h & 1 ? 5.0f : 80.0f);
                    up[h] = (turned >> h & 1) && statsOnWrist(pos, h);
                }
                locates = 0;
                frameAt(s, "", t += SEC);
                int n = wristQuads(s, q);
                CHECK(locates == (pos == STATS_POS_BOTH ? 2 : 1) && !statsShown(c));
                CHECK(n == up[0] + up[1] && n == statsWristShown(c) && s->out.count == front - 1 + (unsigned)n);
                CHECK(statsWristUp(c, HAND_LEFT) == up[0] && statsWristUp(c, HAND_RIGHT) == up[1]);
                if (n > 0) CHECK(isOn(c, q[0], up[0] ? HAND_LEFT : HAND_RIGHT));
                if (n == 2) CHECK(isOn(c, q[1], HAND_RIGHT) && memcmp(&q[0]->subImage, &q[1]->subImage, sizeof(q[0]->subImage)) == 0);
            }
        }
    }
    // Kept current while either nears the eyes, and drawn no more often for two
    turnHand(c, HAND_LEFT, 90.0f);
    turnHand(c, HAND_RIGHT, 90.0f);
    frameAt(s, "", t += SEC);
    drawsOf(s);
    for (int run = 0; run < 3; run++) {
        turnHand(c, HAND_RIGHT, run == 0 ? 90.0f : 55.0f);
        turnHand(c, HAND_LEFT, run == 2 ? 5.0f : 90.0f);
        frameAt(s, "", t += 2 * SEC);
        CHECK(drawsOf(s) == (run > 0));
    }
    // One controller lost, or put down for the bare hand: its own go after the hold, the other's stay
    for (int h = 0; h < 2; h++) {
        turnHand(c, HAND_LEFT, 5.0f);
        turnHand(c, HAND_RIGHT, 5.0f);
        frameAt(s, "", t += SEC);
        CHECK(wristQuads(s, q) == 2);
        aimFlags[h] = 0;
        frameAt(s, "", t += 100000000);
        CHECK(wristQuads(s, q) == 2);
        frameAt(s, "", t += 200000000);
        CHECK(wristQuads(s, q) == 1 && isOn(c, q[0], !h));
        aimFlags[h] = 0xF;
        frameAt(s, "", t += SEC);
        CHECK(wristQuads(s, q) == 2);
        c->profileKind[h] = PROFILE_HANDS;
        frameAt(s, "", t += SEC);
        CHECK(wristQuads(s, q) == 1 && isOn(c, q[0], !h));
        c->profileKind[h] = PROFILE_CONTROLLER;
        frameAt(s, "", t += SEC);
        CHECK(wristQuads(s, q) == 2);
    }
    // The fullest frame: at the limit all of it, and one over it the right one's go, not the toast
    s->settings.head_locked = c->headLockedPref = 1;
    c->hoverKind = HOVER_BAR;
    scene_ray_to(s, (Vec3){ 0.2f, -0.3f, -0.3f }, (Vec3){ 0, -1.0f, -3.0f });
    noticePush(&c->notices, TOAST_3D_ON, 0);
    Notice n;
    if (noticeAdvance(&c->notices, nowNs(), 0, &n)) xrPanelsToast(c, n.kind, n.arg);
    frameAt(s, "", t += SEC);
    unsigned full = s->out.count;
    int limit = c->maxLayerCount;
    printf("bar, head locked, toast, ray: %u layers with the stats on both wrists, of %d\n", full, limit);
    CHECK(wristQuads(s, q) == 2 && (int)full <= limit);
    const void* all[XR_FRAME_MAX_LAYERS];
    memcpy(all, s->out.order, sizeof(all));
    c->maxLayerCount = (int)full - 1;
    frameAt(s, "", t += SEC);
    CHECK(s->out.count == full - 1 && wristQuads(s, q) == 1 && isOn(c, q[0], HAND_LEFT));
    CHECK(memcmp(all, s->out.order, sizeof(all[0]) * (full - 1)) == 0);
    c->maxLayerCount = limit;
    // Back in front: neither is kept
    c->statsPosition = STATS_POS_FRONT;
    frameAt(s, "", t += SEC);
    CHECK(wristQuads(s, q) == 0 && !c->statsWrist[HAND_LEFT].hold.have && !c->statsWrist[HAND_RIGHT].hold.have);
    scene_free(s);
}

// On the panels' thread: the same pixels, and a strip still on its way as another style comes up is not put on it
static void testWorker(void) {
    Scene* a = scene_new();
    Scene* b = scene_new();
    CHECK(xrPanelsSetAsync(b->ctx));
    int64_t t = 100 * SEC;
    Scene* both[2] = { a, b };
    for (int step = 0; step < 4; step++) {
        for (int i = 0; i < 2; i++) {
            XrCtx* c = both[i]->ctx;
            c->overlayVisible = 1;
            c->statsStyle = step < 3 ? STATS_STYLE_GRAPHS : STATS_STYLE_HUD;
            if (step == 0) scene_fake_load(c, 144);
            else frameRingAdd(&c->frameRing, 15.0f + (float)step);
            frameAt(both[i], step < 3 ? "" : "Latency 21 ms\nNetwork 148 Mb/s", t);
            // the last strip is left waiting for the lines
            if (step != 2) xrPanelsFlush(c);
        }
        if (step != 2) {
            CHECK(slotSum(a->ctx, 1) == slotSum(b->ctx, 1) && slotSum(a->ctx, 0) == slotSum(b->ctx, 0));
            CHECK(a->ctx->overlayH == b->ctx->overlayH && a->ctx->overlayStrip == b->ctx->overlayStrip);
        }
        t += SEC / 4;
    }
    scene_free(a);
    scene_free(b);
}

static double cpuMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

static void bench(Scene* s) {
    XrCtx* c = s->ctx;
    scene_fake_load(c, 144);
    UiFont* font = ui_font_default();
    static uint8_t px[ATLAS_OVERLAY_W * ATLAS_OVERLAY_H * 4], dst[sizeof(px)];
    static StatsGraph g;
    enum { N = 400 };
    float top = 0;
    double t0 = cpuMs();
    for (int i = 0; i < N; i++) statsGraphBuild(&g, &c->sysHistory, &c->frameRing, &top);
    double t1 = cpuMs();
    UiCanvas cv;
    for (int i = 0; i < N; i++) {
        ui_cv_init(&cv, px, ATLAS_OVERLAY_W, ATLAS_OVERLAY_H);
        ui_cv_clear(&cv);
        ui_draw_stats_graphs(&cv, font, &g);
    }
    double t2 = cpuMs();
    for (int i = 0; i < N; i++) {
        ui_cv_init(&cv, px, ATLAS_OVERLAY_W, UI_STATS_STRIP_H);
        ui_cv_clear(&cv);
        statsGraphFrames(&g, &c->frameRing);
        ui_draw_stats_strip(&cv, &g);
    }
    double t3 = cpuMs();
    for (int i = 0; i < N; i++) {
        memcpy(dst, px, sizeof(px));
        px[i] ^= dst[i + 7];
    }
    double t4 = cpuMs();
    printf("bench: worked out %.3f ms, drawn whole %.3f ms, the strip %.3f ms, one copy of the slot %.3f ms\n",
           (t1 - t0) / N, (t2 - t1) / N, (t3 - t2) / N, (t4 - t3) / N);
}

int main(int argc, char** argv) {
    int benchOnly = argc > 1 && strcmp(argv[1], "bench") == 0;
    const char* dir = argc > 1 && !benchOnly ? argv[1] : NULL;
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    seams(c);
    if (benchOnly) {
        bench(s);
        scene_free(s);
        return 0;
    }
    testDrawing(s, dir);
    testCadence(s);
    testPaused(s, dir);
    testText();
    testWrist(s, dir);
    testBoth();
    testWorker();
    scene_free(s);
    return checksDone("m4 statsview");
}
