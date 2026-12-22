// Moonlight XR Native, tests/m4: the Graphs stats and the stats on the wrist (lane stats-view). Drawn with full,
// empty and partly missing data and with extremes; how often they are drawn, and that the frame graph goes up
// alone between; the wrist through the same seams the input code reads: where it is, that nothing hovers or
// grabs it, and that it is the last of the frame's layers, its coming and going moving no other. GPLv3.
//   test_m4_statsview DIR      also saves pictures of each style into DIR
//   test_m4_statsview bench    also times the two drawings
#include "check.h"
#include "scene.h"

#include "stb_image_write.h"

#include <stdlib.h>
#include <time.h>

#define FAKE(n) ((uintptr_t)(n))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define SEC 1000000000LL

static XrPosef leftAim;
static unsigned leftFlags;

static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    (void)ctx; (void)time;
    CHECK(space == LEFT_AIM && base == LOCAL);
    out->locationFlags = leftFlags;
    out->pose = leftAim;
    return XR_SUCCESS;
}
static int fakeActive(XrCtx* ctx, XrAction a, int hand) {
    (void)ctx; (void)a;
    return hand == 0;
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

// The left hand so that the window faces the head, turned away by deg
static void turnWrist(XrCtx* c, float deg) {
    XrPosef local = statsWristLocal(c->statsWristSide);
    Vec3 up = { 0, 1, 0 };
    leftAim.orientation = quatNorm(quatMul(axisAngleQuat(up, deg * (float)M_PI / 180.0f), quatConj(local.orientation)));
    Vec3 l = { local.position.x, local.position.y, local.position.z };
    Vec3 o = quatRotate(leftAim.orientation, l);
    leftAim.position = (XrVector3f){ c->headPose.position.x - o.x, c->headPose.position.y - o.y,
                                     c->headPose.position.z - 0.42f - o.z };
    leftFlags = 0xF;
}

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
    c->statsPosition = STATS_POS_WRIST;
    turnWrist(c, 90.0f);
    for (int i = 0; i < 1440; i++) frameAt(s, "", t += SEC / 144);
    CHECK(drawsOf(s) == 0 && wristQuad(s) == NULL);
    turnWrist(c, 55.0f);
    frameAt(s, "", t += SEC / 144);
    CHECK(drawsOf(s) == 1 && wristQuad(s) == NULL);
    c->statsPosition = STATS_POS_FRONT;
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
        c->statsPosition = STATS_POS_WRIST;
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
            c->statsPosition = STATS_POS_WRIST;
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
    XrVector3f to = c->statsWrist.pose.position;
    Vec3 from = { 0.25f, -0.35f, -0.1f }, d = vecNorm((Vec3){ to.x - from.x, to.y - from.y, to.z - from.z });
    Vec3 z = { -d.x, -d.y, -d.z }, up = { 0, 1, 0 }, x = vecNorm(vecCross(up, z)), y = vecCross(z, x);
    XrPosef aim = { quatFromBasis(x, y, z), { from.x, from.y, from.z } };
    float u, v;
    CHECK(screenProject(aim, c->statsWrist.pose, STATS_WRIST_W, STATS_WRIST_W, 0.0f, 0, &u, &v));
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
    CHECK(wristQuad(s) == NULL && !c->statsWrist.shown);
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
    CHECK(c->grabMode == GRAB_NONE && c->statsPosition == STATS_POS_WRIST && cogOptionValue(c, COG_OPTION_STATS_POS, 0) == 1);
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
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[0] = LEFT_AIM;
    c->aimAction = (XrAction)FAKE(0x401);
    c->locateSpace = fakeLocate;
    c->poseActive = fakeActive;
    c->profileKind[0] = c->profileKind[1] = PROFILE_CONTROLLER;
    c->headPose.orientation.w = 1.0f;
    c->headPoseValid = 1;
    if (benchOnly) {
        bench(s);
        scene_free(s);
        return 0;
    }
    testDrawing(s, dir);
    testCadence(s);
    testWrist(s, dir);
    testWorker();
    scene_free(s);
    return checksDone("m4 statsview");
}
