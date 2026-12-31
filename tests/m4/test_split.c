// Moonlight XR Native, tests/m4: [screen] split (lane screens-160, xr_split.c). Each screen's layer
// has its own columns of the picture there already is, once a frame and back to front; the pointer
// lands on the right PC pixel, the front screen first, and never in between; the bar and the corners
// take the screen they hang on; the arrangement is kept in its own keys; and the single screen comes
// back as it was, whatever was done to the split. Pictures of the three modes go to the folder in
// MLXR_SPLIT_PNG. GPLv3.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "scene.h"
#include "xr_fitres.h"
#include "xr_host.h"

#define FAKE(n) ((uintptr_t)(n))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define TRIGGER ((XrAction)FAKE(0x401))
#define GRIP ((XrAction)FAKE(0x403))
#define FRAME_NS 6944444LL

static const Vec3 HAND = { 0.2f, -0.3f, -0.1f };
static Vec3 g_target = { 0.0f, 0.0f, -2.0f };
static float g_pull, g_grip;
static float g_headYaw;   // to the left
static int64_t g_now = 1000000000LL;
static float g_out[IN_SLOTS];
static int g_saves;       // of the single screen's place, as the session would
static const char* g_stats;   // the stats window's lines, none for most tests

static XrPosef aimAt(Vec3 from, Vec3 target) {
    Vec3 d = vecNorm(vecSub(target, from));
    Vec3 z = { -d.x, -d.y, -d.z };
    Vec3 up = { 0, 1, 0 };
    Vec3 x = vecNorm(vecCross(up, z));
    Vec3 y = vecCross(z, x);
    XrPosef p = { quatFromBasis(x, y, z), { from.x, from.y, from.z } };
    return p;
}

static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    (void)ctx; (void)base; (void)time;
    out->locationFlags = 0xf;
    memset(&out->pose, 0, sizeof(out->pose));
    out->pose.orientation.w = 1.0f;
    if (space == VIEW) out->pose.orientation = axisAngleQuat((Vec3){ 0, 1, 0 }, g_headYaw);
    if (space == RIGHT_AIM) out->pose = aimAt(HAND, g_target);
    return space == VIEW || space == RIGHT_AIM ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID;
}
static int fakePoseActive(XrCtx* ctx, XrAction action, int hand) { (void)ctx; (void)action; return hand == HAND_RIGHT; }
static float fakeFloat(XrCtx* ctx, XrAction action, int hand) {
    (void)ctx;
    return hand != HAND_RIGHT ? 0.0f : action == TRIGGER ? g_pull : action == GRIP ? g_grip : 0.0f;
}
static int fakeBool(XrCtx* ctx, XrAction action, int hand) { (void)ctx; (void)action; (void)hand; return 0; }
static XrVector2f fakeVec2(XrCtx* ctx, XrAction action, int hand) {
    (void)ctx; (void)action; (void)hand;
    return (XrVector2f){ 0.0f, 0.0f };
}

// A session's frame: the input, what it stores, the layout, the split's step and the layers
static void frame(Scene* s) {
    XrCtx* c = s->ctx;
    g_now += FRAME_NS;
    c->predictedDisplayTime = (XrTime)g_now;
    c->pointerAwake = 1;
    c->stillFor = 0.0f;
    xrPointerFrameStep(c, g_now, s->settings.head_locked, g_out);
    if (g_out[IN_POSE_DIRTY] != 0.0f) {
        xrPoseToSettings(&g_out[IN_POSE], xrCurveSetting(c), &s->settings);
        g_saves++;
    }
    xrSplitSave(c, &s->settings);
    if (g_out[IN_SETTING] >= 0.0f) xrStoreSetting(c, &s->settings, (int)g_out[IN_SETTING], (int)g_out[IN_SETTING_VALUE]);
    xrLayoutFrame(c, &s->settings, g_now);
    xrSplitStep(c);
    scene_frame(s, g_stats);
}

static Scene* wide(int w, int h) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    s->settings.stereo = 0;
    s->settings.screen_distance_cm = 260;
    s->settings.screen_width_cm = 300;
    s->settings.screen_height_cm = 20;
    s->settings.screen_tilt_deg = 4;
    s->settings.screen_curve = 30;
    s->settings.glow = 0;
    xrApplySettings(c, &s->settings);
    xrPictureShape(c, w, h);
    c->stereoLive = 0;
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[HAND_LEFT] = XR_NULL_HANDLE;
    c->aimSpaces[HAND_RIGHT] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x405);
    c->triggerAction = TRIGGER;
    c->grabAction = GRIP;
    c->profileKind[HAND_LEFT] = PROFILE_NONE;
    c->profileKind[HAND_RIGHT] = PROFILE_CONTROLLER;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->inputReady = c->pointerOn = c->placementValid = 1;
    c->pointerMinCutoff = 1.0f;
    c->splash.phase = SPLASH_GONE;
    c->cogDragSlider = -1;
    g_pull = g_grip = 0.0f;
    g_target = (Vec3){ 0.0f, 3.0f, -1.0f };
    frame(s);
    return s;
}

static void split(Scene* s, int mode) {
    s->settings.screen_split = mode;
    s->ctx->split.want = mode;
    frame(s);
}

// The picture's layers of the last frame, in their order
static int videos(const Scene* s, const XrCompositionLayerQuad* out[8]) {
    int n = 0;
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.swapchain == SCENE_VIDEO_SWAPCHAIN && n < 8) out[n++] = q;
    }
    return n;
}

static Vec3 onScreen(XrCtx* c, int i, float u, float v) {
    SplitPlace p;
    xrSplitPlace(c, i, &p);
    return screenPoint(u, v, p.pose, p.width, p.height, p.radius, p.radius > 0.0f);
}

static int poseSame(XrPosef a, XrPosef b, float tol) {
    float dot = a.orientation.x * b.orientation.x + a.orientation.y * b.orientation.y + a.orientation.z * b.orientation.z
            + a.orientation.w * b.orientation.w;
    return fabsf(a.position.x - b.position.x) <= tol && fabsf(a.position.y - b.position.y) <= tol
            && fabsf(a.position.z - b.position.z) <= tol && fabsf(dot) > 1.0f - tol;
}

// ---- the layers ----

static void cuts(int w, int h, int cropL, int cropT) {
    Scene* s = wide(w, h);
    XrCtx* c = s->ctx;
    s->settings.screen_crop_left = cropL;
    s->settings.screen_crop_top = cropT;
    frame(s);
    xrPictureShape(c, w, h);
    frame(s);
    for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
        split(s, mode);
        CHECK(c->split.live == mode);
        const XrCompositionLayerQuad* q[8];
        int n = videos(s, q);
        CHECK(n == splitCount(mode));
        CHECK(s->out.order[0] == (const XrCompositionLayerBaseHeader*)q[0]);
        // Side by side they are the whole cropped picture, no column twice and none left out
        int covered = 0;
        for (int x = c->cropX; covered < c->videoWidth;) {
            int k = 0;
            while (k < n && q[k]->subImage.imageRect.offset.x != x) k++;
            CHECK(k < n);
            if (k == n) break;
            const XrRect2Di* r = &q[k]->subImage.imageRect;
            CHECK(r->offset.y == c->cropY && r->extent.height == c->videoHeight);
            // drawn in its own shape
            CHECK_NEAR(q[k]->size.width / q[k]->size.height, (float)r->extent.width / (float)r->extent.height, 2e-3);
            x += r->extent.width;
            covered += r->extent.width;
        }
        CHECK(covered == c->videoWidth);
        if (mode == SPLIT_WIDE) {
            int widest = 0;
            for (int k = 0; k < n; k++) if (q[k]->subImage.imageRect.extent.width > widest) widest = q[k]->subImage.imageRect.extent.width;
            CHECK(abs(widest * 2 - c->videoWidth) <= 2);
        }
        // The supersampled picture's own image is cut in the same places
        XrFrameIn in;
        XrFrameOut out;
        memset(&in, 0, sizeof(in));
        memset(&out, 0, sizeof(out));
        in.picture = (XrSwapchain)FAKE(0x6161);
        in.pictureW = 1376;
        in.pictureH = 576;
        xrBuildLayers(c, &in, &out);
        int sum = 0, own = 0;
        for (uint32_t i = 0; i < out.count; i++) {
            const XrCompositionLayerQuad* l = (const XrCompositionLayerQuad*)out.order[i];
            if (l->subImage.swapchain != in.picture) continue;
            own++;
            sum += l->subImage.imageRect.extent.width;
            CHECK(l->subImage.imageRect.offset.x >= 0 && l->subImage.imageRect.offset.y == 0
                  && l->subImage.imageRect.offset.x + l->subImage.imageRect.extent.width <= in.pictureW
                  && l->subImage.imageRect.extent.height == in.pictureH);
        }
        CHECK(own == n && sum == in.pictureW);
    }
    split(s, SPLIT_OFF);
    const XrCompositionLayerQuad* q[8];
    CHECK(!c->split.live && videos(s, q) <= 1);
    scene_free(s);
}

// ---- the pointer ----

static void pointAt(Scene* s, Vec3 at, int frames) {
    g_target = at;
    for (int i = 0; i < frames; i++) frame(s);
}

// ---- rounded corners (lane looks-160) ----

static const XrCompositionLayerQuad* bracket(const Scene* s) {
    UiRectPx r = xrAtlasRect(ATLAS_CORNER);
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.swapchain != SCENE_VIDEO_SWAPCHAIN
                && q->subImage.imageRect.offset.x == r.x && q->subImage.imageRect.offset.y == r.y) return q;
    }
    return NULL;
}

static void rounded(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    const XrCompositionLayerQuad* q[8];
    split(s, SPLIT_THREE);
    CHECK(videos(s, q) == 3);
    for (int k = 0; k < 3; k++) CHECK(q[k]->layerFlags == 0);
    // blended once the image has them (recordWarp says so), and no layer more
    uint32_t layers = s->out.count;
    s->settings.screen_corner_radius = 20;
    c->pictureFaded = 1;
    frame(s);
    CHECK_NEAR(c->pictureCorner, 0.2, 1e-6);
    CHECK(c->pictureFade == 0.0f && s->out.count == layers && videos(s, q) == 3);
    for (int k = 0; k < 3; k++) CHECK(q[k]->layerFlags == XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    // the ray where a screen's own corner is cut away has the corner, and the PC's pointer still goes there
    for (int i = 0; i < 3; i++) {
        SplitPlace p;
        xrSplitPlace(c, i, &p);
        float r = 0.2f * fminf(p.width, p.height);
        for (int in = 0; in < 2; in++) {
            float d = (in ? 0.4f : 0.2f) * r;
            pointAt(s, onScreen(c, i, 0.5f, 0.5f), 2);
            pointAt(s, onScreen(c, i, d / p.width, d / p.height), 40);
            CHECK(c->hoverKind == (in ? HOVER_SCREEN : HOVER_CORNER) && xrSplitSelected(c) == i);
            CHECK(g_out[IN_HIT] != 0.0f);
        }
        // The bracket stands in on the arc, clear of it, and the grip alone changes no size; the held ray ends on it
        pointAt(s, onScreen(c, i, 0.2f * r / p.width, 0.2f * r / p.height), 40);
        const XrCompositionLayerQuad* b = bracket(s);
        CHECK(b != NULL);
        if (b == NULL) continue;
        float side = b->size.width, in = fminf(CORNER_ARC_IN * r, 0.4f * side);
        Vec3 want = onScreen(c, i, (in - 0.5f * side) / p.width, (in - 0.5f * side) / p.height);
        CHECK_NEAR(b->pose.position.x, want.x, 6e-3);
        CHECK_NEAR(b->pose.position.y, want.y, 6e-3);
        g_grip = 1.0f;
        for (int f = 0; f < 5; f++) frame(s);
        CHECK(c->grabMode == GRAB_RESIZE);
        SplitPlace now;
        xrSplitPlace(c, i, &now);
        CHECK_NEAR(now.width, p.width, 2e-3 * p.width);
        b = bracket(s);
        CHECK(b != NULL);
        if (b != NULL) {
            CHECK_NEAR(c->beamEnd.x, b->pose.position.x, 6e-3);
            CHECK_NEAR(c->beamEnd.y, b->pose.position.y, 6e-3);
        }
        // pulled out it grows
        pointAt(s, onScreen(c, i, -0.05f, -0.05f), 10);
        xrSplitPlace(c, i, &now);
        CHECK(now.width > p.width * 1.03f);
        g_grip = 0.0f;
        frame(s);
        xrSplitReset(c);
        frame(s);
    }
    scene_free(s);
}

static void pixels(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    static const float US[] = { 0.004f, 0.3f, 0.5f, 0.996f };
    for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
        split(s, mode);
        for (int i = 0; i < splitCount(mode); i++) {
            int x, w;
            splitRegion(mode, i, c->videoWidth, &x, &w);
            for (int k = 0; k < 4; k++) {
                pointAt(s, onScreen(c, i, US[k], 0.4f), 60);
                CHECK(g_out[IN_HIT] != 0.0f);
                CHECK_NEAR(g_out[IN_U] * c->videoWidth, x + US[k] * w, 1.0);
                CHECK_NEAR(g_out[IN_V], 0.4, 1e-3);
                // and the beam ends there
                Vec3 at = onScreen(c, i, US[k], 0.4f);
                CHECK_NEAR(c->beamEnd.x, at.x, 5e-3);
                CHECK_NEAR(c->beamEnd.z, at.z, 5e-3);
            }
        }
    }
    // Moved apart: over the gap nothing is sent, and the cursor is never between the two ends of it
    split(s, SPLIT_THREE);
    SplitLayout* l = &c->split.layout[SPLIT_THREE];
    xrSplitSelect(c, 1);
    for (int i = 0; i < 3; i += 2) l->at[i].pose.position.x *= 1.4f;
    frame(s);
    int gap = 0, sent = 0, on = -1;
    pointAt(s, onScreen(c, 0, 0.5f, 0.5f), 60);
    float last = -1.0f;
    for (int f = 0; f <= 400; f++) {
        Vec3 a = onScreen(c, 0, 0.5f, 0.5f), b = onScreen(c, 1, 0.5f, 0.5f);
        float t = (float)f / 400.0f;
        pointAt(s, (Vec3){ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t }, 1);
        if (g_out[IN_HIT] == 0.0f) {
            gap++;
            CHECK(c->beamVisible);
            continue;
        }
        float px = g_out[IN_U] * c->videoWidth;
        int now = px >= 3440 / 3;
        if (last >= 0.0f && now == on) CHECK(px - last > -1.0f && px - last < 40.0f);
        if (now != on && on == 0) CHECK_NEAR(px, 3440 / 3, 30.0);
        CHECK(now >= on);
        on = now;
        last = px;
        sent++;
    }
    CHECK(gap > 20 && sent > 200 && on == 1);
    if (on != 1 || gap <= 20 || sent <= 200) fprintf(stderr, "  %d frames in the gap, %d sent, on %d\n", gap, sent, on);
    // One in front of the other: the front one's pixel, and its layer is the later one
    xrSplitSelect(c, 0);
    c->screenPose = l->at[1].pose;
    c->screenPose.position.z += 0.6f;
    c->poseDirty = 1;
    frame(s);
    frame(s);
    pointAt(s, onScreen(c, 0, 0.5f, 0.5f), 60);
    CHECK_NEAR(g_out[IN_U] * c->videoWidth, 3440 / 6.0, 2.0);
    const XrCompositionLayerQuad* q[8];
    CHECK(videos(s, q) == 3 && q[2]->subImage.imageRect.offset.x == 0);
    scene_free(s);
}

// ---- the handles ----

static Vec3 underScreen(XrCtx* c, int i) {
    SplitPlace p;
    xrSplitPlace(c, i, &p);
    float across = fmaxf(p.width, p.height * 16.0f / 9.0f);
    return onScreen(c, i, 0.5f, 1.0f + BAR_DROP_FRAC * across / p.height);
}

static void handles(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
        split(s, mode);
        for (int i = 0; i < splitCount(mode); i++) {
            SplitPlace was[SPLIT_MAX], now;
            for (int k = 0; k < splitCount(mode); k++) xrSplitPlace(c, k, &was[k]);
            int order[SPLIT_MAX];
            memcpy(order, c->split.order, sizeof(order));
            // down off its picture onto its bar, which is then the selected screen's
            pointAt(s, onScreen(c, i, 0.5f, 0.9f), 3);
            Vec3 bar = underScreen(c, i);
            pointAt(s, bar, 3);
            CHECK(c->hoverKind == HOVER_BAR && xrSplitSelected(c) == i && c->split.live == mode);
            CHECK(g_out[IN_HIT] == 0.0f);
            // held and carried down and to the left, past a neighbour or not: it alone moves, and nothing changes
            // places in the frame's list until it is let go
            g_grip = 1.0f;
            pointAt(s, bar, 2);
            CHECK(c->grabMode == GRAB_MOVE);
            for (int f = 0; f < 30; f++) {
                pointAt(s, (Vec3){ bar.x - 0.02f * f, bar.y - 0.01f * f, bar.z }, 1);
                CHECK(memcmp(order, c->split.order, sizeof(int) * (size_t)splitCount(mode)) == 0);
            }
            g_grip = 0.0f;
            frame(s);
            CHECK(c->grabMode == GRAB_NONE);
            for (int k = 0; k < splitCount(mode); k++) {
                xrSplitPlace(c, k, &now);
                CHECK(poseSame(now.pose, was[k].pose, 1e-5f) == (k != i));
                CHECK_NEAR(now.height, was[k].height, 1e-4);
                was[k] = now;
            }
            // the row's ends hang over the next screen: what shows is what is hit while it is up, and with the
            // pointer up on that screen's picture first, the picture
            xrSplitReset(c);
            pointAt(s, underScreen(c, i), 3);
            Vec3 local;
            float size;
            BarFrame frameOf = barFrame(c);
            barSlotPlacement(BAR_SLOT_HOST, frameOf.width, frameOf.height, &local, &size);
            Vec3 host = onScreen(c, i, 0.5f + local.x / was[i].width, 0.5f - local.y / was[i].height);
            pointAt(s, host, 2);
            CHECK(c->hoverKind == HOVER_HOSTBUTTON && xrSplitSelected(c) == i && g_out[IN_HIT] == 0.0f);
            for (int k = 0; k < splitCount(mode); k++) xrSplitPlace(c, k, &was[k]);
            // a corner: it alone grows, about its middle, in its own shape
            int right = i > 0;
            // (from the picture side: where two screens meet the far half of the zone is the next one's picture)
            Vec3 out = onScreen(c, i, right ? 0.996f : 0.004f, 0.996f);
            pointAt(s, onScreen(c, i, right ? 0.9f : 0.1f, 0.8f), 3);
            pointAt(s, out, 3);
            if (c->hoverKind == HOVER_CORNER && xrSplitSelected(c) == i) {
                g_grip = 1.0f;
                frame(s);
                CHECK(c->grabMode == GRAB_RESIZE);
                Vec3 further = onScreen(c, i, right ? 1.10f : -0.10f, 1.10f);
                pointAt(s, further, 5);
                g_grip = 0.0f;
                frame(s);
                xrSplitPlace(c, i, &now);
                CHECK(now.height > was[i].height * 1.05f);
                CHECK_NEAR(now.width / now.height, was[i].width / was[i].height, 1e-3);
                CHECK(poseSame(now.pose, was[i].pose, 1e-4f));
            }
            else {
                CHECK(!"the corner is hovered");
                fprintf(stderr, "  mode %d screen %d: %s, selected %d\n", mode, i, xrHoverKindName(c->hoverKind), xrSplitSelected(c));
            }
            xrSplitReset(c);
            frame(s);
        }
    }
    scene_free(s);
}

// ---- the stats window: its own size, whichever screen is sized ----

static void statsKeepSize(void) {
    static const int SIZES[2][2] = { { 3440, 1440 }, { 5120, 1440 } };
    for (int k = 0; k < 2 * 2; k++) {
        Scene* s = wide(SIZES[k / 2][0], SIZES[k / 2][1]);
        XrCtx* c = s->ctx;
        int moved = k % 2;
        g_stats = "stats";
        s->settings.stats = c->overlayVisible = 1;
        for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
            split(s, mode);
            frame(s);
            CHECK(statsShown(c));
            if (moved) {
                // a grip has carried it off, and made it half as big again
                c->statsMoved = 1;
                c->statsScale = 1.5f;
                c->statsMovedPose = (XrPosef){ { 0, 0, 0, 1 }, { 0.0f, 2.2f, -2.0f } };
                frame(s);
            }
            float w = c->statsW, h = c->statsH;
            CHECK(w > 0.0f && h > 0.0f);
            for (int i = 0; i < splitCount(mode); i++) {
                SplitPlace was, now;
                xrSplitPlace(c, i, &was);
                int right = i > 0;
                pointAt(s, onScreen(c, i, right ? 0.9f : 0.1f, 0.8f), 3);
                pointAt(s, onScreen(c, i, right ? 0.996f : 0.004f, 0.996f), 3);
                CHECK(c->hoverKind == HOVER_CORNER && xrSplitSelected(c) == i);
                CHECK_NEAR(c->statsW, w, 1e-4);   // another screen picked
                g_grip = 1.0f;
                frame(s);
                pointAt(s, onScreen(c, i, right ? 1.10f : -0.10f, 1.10f), 5);
                CHECK(c->grabMode == GRAB_RESIZE);
                CHECK_NEAR(c->statsW, w, 1e-4);
                g_grip = 0.0f;
                frame(s);
                xrSplitPlace(c, i, &now);
                CHECK(now.height > was.height * 1.05f);
                CHECK_NEAR(c->statsW, w, 1e-4);
                CHECK_NEAR(c->statsH, h, 1e-4);
                xrSplitReset(c);
                if (moved) {
                    c->statsMoved = 1;   // a reset puts it back in the corner
                }
                frame(s);
            }
            c->statsMoved = 0;
        }
        g_stats = NULL;
        scene_free(s);
    }
}

// ---- the single screen, whatever was done to the split ----

typedef struct {
    XrPosef pose;
    float width, radius, curve;
    int d, w, h, az, tilt, turn, cu;
} Single;

static Single singleOf(const Scene* s) {
    const XrCtx* c = s->ctx;
    const Settings* f = &s->settings;
    return (Single){ c->screenPose, c->screenWidth, c->screenRadius, c->panelCurve, f->screen_distance_cm, f->screen_width_cm,
                     f->screen_height_cm, f->screen_azimuth_deg, f->screen_tilt_deg, f->screen_rotate_deg, f->screen_curve };
}

static void sameSingle(const Scene* s, const Single* was, const char* what) {
    Single now = singleOf(s);
    int ok = memcmp(&now, was, sizeof(now)) == 0 && !s->ctx->split.live;
    CHECK(ok);
    if (!ok) {
        fprintf(stderr, "  after %s: %.4f %.4f %.4f %.4f m wide (was %.4f %.4f %.4f %.4f), %d %d %d %d %d (was %d %d %d %d %d)\n", what,
                now.pose.position.x, now.pose.position.y, now.pose.position.z, now.width, was->pose.position.x,
                was->pose.position.y, was->pose.position.z, was->width, now.d, now.w, now.h, now.tilt, now.cu, was->d, was->w,
                was->h, was->tilt, was->cu);
    }
}

// The Screen tab's track pulled at pu
static void track(Scene* s, int row, float pu) {
    XrCtx* c = s->ctx;
    c->cogOpen = 1;
    c->cogTab = COG_TAB_SCREEN;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    scene_frame(s, NULL);
    float u = COG_TRACK_L + pu * (COG_TRACK_R - COG_TRACK_L), v = cogRowV(COG_TAB_SCREEN, row);
    Vec3 local = { (u - 0.5f) * c->cogW, (0.5f - v) * c->cogH, 0.0f };
    Vec3 off = quatRotate(c->cogPose.orientation, local);
    pointAt(s, (Vec3){ c->cogPose.position.x + off.x, c->cogPose.position.y + off.y, c->cogPose.position.z + off.z }, 40);
    g_pull = 1.0f;
    for (int i = 0; i < 3; i++) frame(s);
    g_pull = 0.0f;
    for (int i = 0; i < 3; i++) frame(s);
    c->cogOpen = 0;
    frame(s);
}

static void untouched(void) {
    enum { MOVE, DISTANCE, HEIGHT, TILT, ROTATE, SIZE, CURVE, RESET, RECENTRE, SLIDERS, PRESET, HERE, SHAPE, LOCK_ANGLE, STEP_COUNT };
    static const char* const NAMES[STEP_COUNT] = { "a move", "Distance", "Height", "Tilt", "Rotate", "Size", "Curve", "Reset", "a recentre",
                                                   "the launcher's sliders", "a preset", "Bring here", "another picture and back",
                                                   "Angular-size lock" };
    for (int step = 0; step < STEP_COUNT; step++) {
        Scene* s = wide(3440, 1440);
        XrCtx* c = s->ctx;
        // moved by hand first, so it is no preset's place
        c->screenPose.position.x = 0.31f;
        c->poseDirty = 1;
        frame(s);
        frame(s);
        g_saves = 0;
        Single was = singleOf(s);
        split(s, SPLIT_THREE);
        CHECK(c->split.live == SPLIT_THREE);
        SplitPlace before, after;
        xrSplitSelect(c, 2);
        xrSplitPlace(c, 2, &before);
        switch (step) {
        case MOVE: {
            pointAt(s, onScreen(c, 2, 0.5f, 0.9f), 3);
            Vec3 bar = underScreen(c, 2);
            pointAt(s, bar, 3);
            g_grip = 1.0f;
            pointAt(s, bar, 2);
            pointAt(s, (Vec3){ bar.x + 0.3f, bar.y, bar.z }, 5);
            g_grip = 0.0f;
            frame(s);
            break;
        }
        case DISTANCE: track(s, COG_SLIDER_DISTANCE, 0.8f); break;
        case HEIGHT: track(s, COG_SLIDER_HEIGHT, 0.7f); break;
        case TILT: track(s, COG_SLIDER_TILT, 0.7f); break;
        case ROTATE: track(s, COG_SLIDER_ROTATE, 0.7f); break;
        case SIZE: track(s, COG_SLIDER_SIZE, 0.8f); break;
        case CURVE: track(s, COG_SLIDER_CURVE, 0.8f); break;
        case RESET:
            c->screenPose.position.y += 0.2f;
            c->poseDirty = 1;
            frame(s);
            CHECK(s->settings.split_three[0] != 0);
            xrSplitReset(c);
            frame(s);
            frame(s);
            CHECK(s->settings.split_three[0] == 0);
            break;
        case RECENTRE: recentreScreen(c); frame(s); break;
        case SLIDERS:
            c->sliderSeen = 1;
            CHECK(updatePlacement(c, 4.0f, 5.0f, 0.5f) == 0);
            frame(s);
            break;
        case PRESET: xrScreenApplyPreset(c, 2); break;
        case HERE: CHECK(!xrBringHereCanAct(c)); break;
        case SHAPE:
            xrPictureShape(c, 1920, 1080);
            CHECK(c->split.live == SPLIT_THREE);
            frame(s);
            xrPictureShape(c, 3440, 1440);
            frame(s);
            break;
        case LOCK_ANGLE:
            s->settings.angular_lock = 1;
            for (int i = 0; i < 5; i++) frame(s);
            s->settings.angular_lock = 0;
            frame(s);
            break;
        }
        CHECK(c->split.live == SPLIT_THREE);
        xrSplitPlace(c, 2, &after);
        // what a control did, it did to the selected screen
        int moved = !poseSame(before.pose, after.pose, 1e-3f) || fabsf(before.height - after.height) > 1e-3f
                || before.radius != after.radius;
        CHECK(step > CURVE || moved);
        if (step <= CURVE && !moved) fprintf(stderr, "  %s did nothing\n", NAMES[step]);
        CHECK(g_saves == 0);
        split(s, SPLIT_OFF);
        frame(s);
        if (step == PRESET) {
            // (the row is greyed while the split shows, so this comes from nowhere; it lands on the selected screen)
            CHECK(!c->split.live);
        }
        sameSingle(s, &was, NAMES[step]);
        CHECK(g_saves == 0);
        // And the pose the session would write is the single screen's
        float out[POSE_VALUES];
        split(s, SPLIT_THREE);
        xrScreenPoseOut(c, out);
        CHECK_NEAR(out[0], was.pose.position.x, 1e-6);
        CHECK_NEAR(out[2], was.pose.position.z, 1e-6);
        scene_free(s);
    }
}

// ---- a curve of its own (lane splitcurve-160) ----

// The frame's layers with the curved picture's layer there, as the session has it once it is drawn
static int projected(Scene* s, const XrCompositionLayerQuad** quads) {
    static XrCompositionLayerProjection layer;
    memset(&layer, 0, sizeof(layer));
    layer.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    s->curved = &layer;
    scene_frame(s, NULL);
    s->curved = NULL;
    int n = 0;
    for (uint32_t i = 0; i < s->out.count; i++) n += s->out.order[i] == (const XrCompositionLayerBaseHeader*)&layer;
    *quads = NULL;
    const XrCompositionLayerQuad* q[8];
    if (videos(s, q) > 0) *quads = q[0];
    return n;
}

static void bent(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    const XrCompositionLayerQuad *q[8], *quad;
    static const float US[] = { 0.004f, 0.3f, 0.5f, 0.996f };
    Single was = singleOf(s);
    for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
        split(s, mode);
        int n = splitCount(mode);
        SplitPlace start[SPLIT_MAX], at;
        for (int i = 0; i < n; i++) {
            xrSplitPlace(c, i, &start[i]);
            CHECK(start[i].radius == 0.0f);
        }
        CHECK(!xrPictureProjected(c) && videos(s, q) == n);
        uint32_t flatLayers = s->out.count;
        // The Curve row bends the selected screen alone, and the panel shows its curve
        xrSplitSelect(c, n - 1);
        track(s, COG_SLIDER_CURVE, 0.75f);
        float curve = xrSplitCurve(c, n - 1);
        CHECK(curve > 0.5f && curve < 0.95f && c->panelCurve == was.curve);
        for (int i = 0; i < n; i++) {
            xrSplitPlace(c, i, &at);
            CHECK((at.radius > 0.0f) == (i == n - 1));
            // out a little to keep its edges where they meet the next one's, which stay
            CHECK(poseSame(at.pose, start[i].pose, i == n - 1 ? 0.13f : 2e-3f) && fabsf(at.height - start[i].height) < 1e-4f);
        }
        CHECK_NEAR(at.radius, splitRadius(at.pose, curve), 1e-4);
        Settings shown = s->settings;
        xrSettingsFromCtx(c, &shown);
        CHECK(shown.screen_curve == (int)lroundf(curve * 100.0f));
        // All of them are in the one layer then, and no quad has the picture
        CHECK(xrPictureProjected(c) && projected(s, &quad) == 1 && quad == NULL && s->out.count <= flatLayers);
        // The others curved each its own way; the pointer and the beam are on the bend, at the right PC pixel
        for (int i = 0; i + 1 < n; i++) {
            xrSplitSelect(c, i);
            xrSplitBend(c, i ? 0.4f : 1.0f);
            c->poseDirty = 1;
        }
        frame(s);
        for (int i = 0; i < n; i++) {
            int x, w;
            splitRegion(mode, i, c->videoWidth, &x, &w);
            for (int k = 0; k < 4; k++) {
                pointAt(s, onScreen(c, i, 0.5f, 0.4f), 2);
                pointAt(s, onScreen(c, i, US[k], 0.4f), 60);
                CHECK(g_out[IN_HIT] != 0.0f);
                CHECK_NEAR(g_out[IN_U] * c->videoWidth, x + US[k] * w, 1.5);
                CHECK_NEAR(g_out[IN_V], 0.4, 1e-3);
                Vec3 on = onScreen(c, i, US[k], 0.4f);
                CHECK_NEAR(c->beamEnd.x, on.x, 6e-3);
                CHECK_NEAR(c->beamEnd.z, on.z, 6e-3);
            }
        }
        for (int i = 0; i < n; i++) {
            SplitScreen home = c->split.layout[mode].at[i];
            // Its bar and its buttons are on its own bend, and hit where they are drawn
            pointAt(s, onScreen(c, i, 0.5f, 0.9f), 3);
            xrSplitPlace(c, i, &at);
            BarFrame bar;
            xrSplitBar(&at, &bar);
            CHECK(bar.curved && bar.radius == at.radius);
            Vec3 under = screenPoint(0.5f, 1.0f + BAR_DROP_FRAC * bar.width / bar.height, bar.pose, bar.width, bar.height, bar.radius, 1);
            pointAt(s, under, 3);
            CHECK(c->hoverKind == HOVER_BAR && xrSplitSelected(c) == i && g_out[IN_HIT] == 0.0f);
            CHECK_NEAR(c->beamEnd.z, under.z, 1e-2);
            Vec3 local;
            float size;
            barSlotPlacement(BAR_SLOT_HOST, bar.width, bar.height, &local, &size);
            curveLocal(&local, bar.radius, 1, NULL);
            Vec3 off = quatRotate(bar.pose.orientation, local);
            pointAt(s, (Vec3){ bar.pose.position.x + off.x, bar.pose.position.y + off.y, bar.pose.position.z + off.z }, 2);
            CHECK(c->hoverKind == HOVER_HOSTBUTTON && xrSplitSelected(c) == i);
            // Held by the bar and let go: the bend is the one it had
            pointAt(s, onScreen(c, i, 0.5f, 0.9f), 3);
            pointAt(s, under, 3);
            g_grip = 1.0f;
            pointAt(s, under, 2);
            CHECK(c->grabMode == GRAB_MOVE);
            pointAt(s, (Vec3){ under.x, under.y - 0.1f, under.z }, 5);
            g_grip = 0.0f;
            frame(s);
            SplitPlace now;
            xrSplitPlace(c, i, &now);
            CHECK(!poseSame(now.pose, at.pose, 1e-2f) && now.radius == at.radius);
            // A corner, from the hit on the bend: it grows and its arc keeps its shape
            int right = i > 0;
            pointAt(s, onScreen(c, i, right ? 0.9f : 0.1f, 0.8f), 3);
            pointAt(s, onScreen(c, i, right ? 0.995f : 0.005f, 0.995f), 3);
            CHECK(c->hoverKind == HOVER_CORNER && xrSplitSelected(c) == i);
            g_grip = 1.0f;
            frame(s);
            CHECK(c->grabMode == GRAB_RESIZE);
            float before = now.radius / now.width;
            pointAt(s, onScreen(c, i, right ? 1.10f : -0.10f, 1.10f), 5);
            g_grip = 0.0f;
            frame(s);
            xrSplitPlace(c, i, &now);
            CHECK(now.height > at.height * 1.05f);
            CHECK_NEAR(now.radius / now.width, before, 1e-3);
            // and back where it was, out of the next one's way
            int other = i ? 0 : 1;
            xrSplitSelect(c, other);
            c->split.layout[mode].at[i] = home;
            c->poseDirty = 1;
            frame(s);
        }
        // Without a layer to curve in they are flat, drawn and hit
        c->split.flatOnly = 1;
        frame(s);
        xrSplitPlace(c, 0, &at);
        CHECK(at.radius == 0.0f && !xrPictureProjected(c) && videos(s, q) == n);
        c->split.flatOnly = 0;
        // A room that came up after the picture was drawn: the layer that has it goes up, for that frame
        xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
        CHECK(projected(s, &quad) == 1 && quad == NULL && !c->split.live);
        xrSetEnvironment(c, ENV_CELL_VOID);
        frame(s);
        frame(s);
        CHECK(c->split.live == mode && xrPictureProjected(c));
        // Kept in the split's own key and read back; Reset has them flat, as they start
        SplitPlace kept[SPLIT_MAX];
        for (int i = 0; i < n; i++) xrSplitPlace(c, i, &kept[i]);
        Settings file = s->settings;
        xrApplySettings(c, &file);
        frame(s);
        for (int i = 0; i < n; i++) {
            xrSplitPlace(c, i, &at);
            CHECK(at.radius > 0.0f && fabsf(at.radius - kept[i].radius) < 1e-3f && poseSame(at.pose, kept[i].pose, 1.5e-3f));
        }
        xrSplitReset(c);
        frame(s);
        frame(s);
        CHECK(!xrPictureProjected(c) && videos(s, q) == n);
        track(s, COG_SLIDER_CURVE, 0.75f);
        CHECK(xrPictureProjected(c));
        track(s, COG_SLIDER_CURVE, COG_RUN_INSET / (COG_TRACK_R - COG_TRACK_L));
        CHECK(!xrPictureProjected(c) && videos(s, q) == n);
    }
    split(s, SPLIT_OFF);
    frame(s);
    sameSingle(s, &was, "curved split screens");
    scene_free(s);
}

// ---- ours until one is moved (lane splitcurve-160) ----

static int g_hidden;

// Columns hidden from the seat, as the session has the screens
static int hiddenNow(XrCtx* c) {
    int mode = c->split.live, bad = 0;
    for (int i = 0; i < splitCount(mode); i++) {
        int x, w;
        splitRegion(mode, i, c->videoWidth, &x, &w);
        for (int k = 0; k < w; k++) {
            float u, v;
            bad += xrSplitHit(c, aimAt((Vec3){ 0, 0, 0 }, onScreen(c, i, ((float)k + 0.5f) / (float)w, 0.45f)), &u, &v) != i;
        }
    }
    g_hidden = bad > g_hidden ? bad : g_hidden;
    return bad;
}

static void ours(void) {
    for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
        Scene* s = wide(3440, 1440);
        XrCtx* c = s->ctx;
        int n = splitCount(mode);
        SplitPlace start[SPLIT_MAX], at, now[SPLIT_MAX];
        char* text = mode == SPLIT_TWO ? s->settings.split_two : mode == SPLIT_THREE ? s->settings.split_three : s->settings.split_wide;
        split(s, mode);
        for (int i = 0; i < n; i++) xrSplitPlace(c, i, &start[i]);
        // Along a drag of the row every step has them in step, moves them little and writes nothing until it is let go
        for (int i = 0; i < n; i++) {
            xrSplitSelect(c, i);
            char before[SPLIT_TEXT_MAX];
            snprintf(before, sizeof(before), "%s", text);
            c->cogDragSlider = COG_SLIDER_CURVE;
            for (int k = 0; k <= 50; k++) {
                SplitPlace was[SPLIT_MAX];
                for (int j = 0; j < n; j++) xrSplitPlace(c, j, &was[j]);
                xrSplitBend(c, (float)k / 50.0f * (i == 1 ? 0.6f : 1.0f));
                CHECK(hiddenNow(c) == 0);
                CHECK(!xrSplitSave(c, &s->settings));
                for (int j = 0; j < n && k > 1; j++) {
                    xrSplitPlace(c, j, &at);
                    CHECK(poseSame(at.pose, was[j].pose, 0.01f));
                }
            }
            CHECK(strcmp(text, before) == 0);
            c->cogDragSlider = -1;
            c->poseDirty = 1;   // as the row does when it is let go
            frame(s);
            CHECK(strncmp(text, "auto 0 ", 7) == 0 && strcmp(text, before) != 0);
        }
        CHECK(hiddenNow(c) == 0);
        // A grip let go where it was is no move, and a recentre turns them and leaves them ours
        c->poseDirty = 1;
        frame(s);
        xrSplitRecentre(c, 0.4f);
        frame(s);
        CHECK(strncmp(text, "auto 229 ", 9) == 0 && hiddenNow(c) == 0);
        if (n == 3) {
            xrSplitPlace(c, 1, &at);
            CHECK_NEAR(atan2f(-at.pose.position.x, -at.pose.position.z), 0.4, 1e-4);
        }
        // Another session: the same places, and still ours when a curve changes; another picture too
        for (int i = 0; i < n; i++) xrSplitPlace(c, i, &now[i]);
        Settings file = s->settings;
        xrApplySettings(c, &file);
        frame(s);
        for (int i = 0; i < n; i++) {
            xrSplitPlace(c, i, &at);
            CHECK(poseSame(at.pose, now[i].pose, 3e-3f) && fabsf(at.radius - now[i].radius) < 0.02f);
        }
        xrSplitSelect(c, 0);
        xrSplitBend(c, 0.3f);
        CHECK(hiddenNow(c) == 0 && !c->split.own);
        xrPictureShape(c, 5120, 1440);
        frame(s);
        CHECK(c->split.live == mode && hiddenNow(c) == 0 && !c->split.own);
        xrPictureShape(c, 3440, 1440);
        frame(s);
        // All at nothing: the flat arrangement, where the recentre has it; and with that undone, today's
        for (int i = 0; i < n; i++) {
            xrSplitSelect(c, i);
            xrSplitBend(c, 0.0f);
        }
        recentreScreen(c);
        frame(s);
        frame(s);
        CHECK(text[0] == 0);
        for (int i = 0; i < n; i++) {
            xrSplitPlace(c, i, &at);
            CHECK(memcmp(&at.pose, &start[i].pose, sizeof(at.pose)) == 0 && fabsf(at.width - start[i].width) < 1e-6f);
        }
        // One moved: the places are the user's, a curve leaves every one alone, and another session as well
        xrSplitSelect(c, n - 1);
        c->screenPose.position.y += 0.05f;
        c->poseDirty = 1;
        frame(s);
        CHECK(text[0] != 0 && strncmp(text, "auto", 4) != 0 && c->split.own);
        for (int again = 0; again < 2; again++) {
            for (int i = 0; i < n; i++) xrSplitPlace(c, i, &now[i]);
            track(s, COG_SLIDER_CURVE, again ? 0.3f : 0.8f);
            for (int i = 0; i < n; i++) {
                xrSplitPlace(c, i, &at);
                CHECK(memcmp(&at.pose, &now[i].pose, sizeof(at.pose)) == 0 && at.width == now[i].width);
            }
            file = s->settings;
            CHECK(strncmp(text, "auto", 4) != 0);
            xrApplySettings(c, &file);
            frame(s);
            CHECK(c->split.own);
        }
        // Reset: flat, in the usual places, and ours again
        xrSplitReset(c);
        frame(s);
        frame(s);
        CHECK(text[0] == 0 && !c->split.own);
        for (int i = 0; i < n; i++) {
            xrSplitPlace(c, i, &at);
            CHECK(memcmp(&at.pose, &start[i].pose, sizeof(at.pose)) == 0 && at.radius == 0.0f);
        }
        // Places kept by an earlier build for nothing but a recentre are ours; those of a moved one are not
        SplitLayout old;
        splitArrange(&old, mode, 3440.0f / 1440.0f);
        splitRecentre(&old, mode, -0.6f);
        for (int moved = 0; moved < 2; moved++) {
            if (moved) old.at[0].pose.position.y += 0.02f;
            CHECK(splitFormat(&old, mode, text, SPLIT_TEXT_MAX));
            file = s->settings;
            xrApplySettings(c, &file);
            frame(s);
            for (int i = 0; i < n; i++) {
                xrSplitPlace(c, i, &at);
                CHECK(poseSame(at.pose, old.at[i].pose, 1.5e-3f));
            }
            CHECK(!c->split.own == !moved);
            xrSplitSelect(c, 0);
            xrSplitBend(c, 1.0f);
            if (!moved) CHECK(hiddenNow(c) == 0);
        }
        scene_free(s);
    }
    printf("ours: at most %d columns hidden\n", g_hidden);
}

// ---- what turns it off, and back ----

static void waits(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    const XrCompositionLayerQuad* q[8];
    Single was = singleOf(s);
    split(s, SPLIT_TWO);
    for (int why = 0; why < 6; why++) {
        CHECK(c->split.live == SPLIT_TWO && videos(s, q) == 2);
        SplitPlace a, b;
        xrSplitPlace(c, 1, &a);
        switch (why) {
        case 0: s->settings.head_locked = c->headLockedPref = 1; break;
        case 1: s->settings.head_follow = 1; break;
        case 2: c->stereoMode = DEPTH_MODE_MODEL; c->stereoLive = 1; break;
        case 3: c->zoomPct = 150; s->settings.zoom = 150; break;
        case 4: xrSetEnvironment(c, ENV_CELL_HOME_THEATER); break;
        case 5: c->launcher = LAUNCHER_PCS; break;
        }
        frame(s);
        CHECK(!c->split.live && c->split.want == SPLIT_TWO);
        CHECK(videos(s, q) <= 1);
        if (why != 1 && why != 4) {
            Single now = singleOf(s);
            CHECK(poseSame(now.pose, was.pose, 1e-6f) && now.width == was.width);
        }
        switch (why) {
        case 0: s->settings.head_locked = c->headLockedPref = 0; break;
        case 1: s->settings.head_follow = 0; break;
        case 2: c->stereoMode = DEPTH_MODE_OFF; c->stereoLive = 0; break;
        case 3: c->zoomPct = 100; s->settings.zoom = 100; break;
        case 4: xrSetEnvironment(c, ENV_CELL_VOID); break;
        case 5: c->launcher = LAUNCHER_NONE; break;
        }
        frame(s);
        frame(s);
        xrSplitPlace(c, 1, &b);
        CHECK(poseSame(a.pose, b.pose, 1e-5f) && fabsf(a.height - b.height) < 1e-4f);
    }
    // With a stereo mode set and its 3D off the split shows, on the picture's own chain
    c->stereoMode = DEPTH_MODE_MODEL;
    c->stereoLive = 0;
    frame(s);
    CHECK(c->split.live == SPLIT_TWO && !xrPictureProjected(c) && videos(s, q) == 2);
    c->stereoMode = DEPTH_MODE_OFF;
    // Head locked in the middle of a hold: the hold ends, what was held stays the split's
    pointAt(s, onScreen(c, 1, 0.5f, 0.9f), 3);
    Vec3 bar = underScreen(c, 1);
    pointAt(s, bar, 3);
    g_grip = 1.0f;
    pointAt(s, bar, 2);
    pointAt(s, (Vec3){ bar.x + 0.4f, bar.y, bar.z }, 5);
    CHECK(c->grabMode == GRAB_MOVE);
    s->settings.head_locked = c->headLockedPref = 1;
    frame(s);
    g_grip = 0.0f;
    frame(s);
    frame(s);
    CHECK(!c->split.live && c->grabMode == GRAB_NONE && s->settings.split_two[0] != 0);
    s->settings.head_locked = c->headLockedPref = 0;
    split(s, SPLIT_OFF);
    frame(s);
    sameSingle(s, &was, "a hold cut short");
    // A room came up after the input pass: the layers have the single picture
    split(s, SPLIT_TWO);
    xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
    scene_frame(s, NULL);
    CHECK(!c->split.live && videos(s, q) == 1);
    xrSetEnvironment(c, ENV_CELL_VOID);
    // Head locked turned On in the panel, which the input pass sees a frame later: the picture stays up, whatever the
    // single screen behind a flat split goes up as: a 3D source with its 3D off, or its own Curve
    for (int why = 0; why < 3; why++) {
        split(s, SPLIT_TWO);
        frame(s);
        c->stereoMode = why == 1 ? DEPTH_MODE_MODEL : DEPTH_MODE_OFF;
        float curve = c->panelCurve;
        c->panelCurve = why == 2 ? 0.5f : 0.0f;
        frame(s);
        CHECK(c->split.live == SPLIT_TWO && videos(s, q) == 2);
        s->settings.head_locked = 1;
        scene_frame(s, NULL);
        CHECK(!c->split.live && videos(s, q) == 1);
        CHECK(videos(s, q) != 1 || (q[0]->eyeVisibility == XR_EYE_VISIBILITY_BOTH && q[0]->subImage.imageRect.extent.height == 1440));
        s->settings.head_locked = 0;
        c->panelCurve = curve;
        c->stereoMode = DEPTH_MODE_OFF;
        frame(s);
    }
    scene_free(s);
}

// ---- config.ini ----

static void kept(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    SplitPlace two[2], three[3], at;
    split(s, SPLIT_TWO);
    CHECK(s->settings.split_two[0] == 0);
    xrSplitSelect(c, 1);
    c->screenPose.position.y = 0.4f;
    c->screenWidth *= 0.8f;
    c->poseDirty = 1;
    frame(s);
    CHECK(s->settings.split_two[0] != 0 && s->settings.split_three[0] == 0 && s->settings.split_wide[0] == 0);
    for (int i = 0; i < 2; i++) xrSplitPlace(c, i, &two[i]);
    split(s, SPLIT_THREE);
    xrSplitSelect(c, 0);
    c->screenPose.position.z = -1.7f;
    c->poseDirty = 1;
    frame(s);
    for (int i = 0; i < 3; i++) xrSplitPlace(c, i, &three[i]);
    Settings file = s->settings;
    scene_free(s);

    // Through the file's own text, into another session
    char path[] = "/tmp/mlxr-split-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    CHECK(settings_save(&file, path) == 0);
    Settings back;
    settings_defaults(&back);
    CHECK(back.screen_split == SPLIT_OFF);
    settings_load(&back, path, NULL);
    unlink(path);
    char keep[64];
    snprintf(keep, sizeof(keep), "%s.keep.ini", path);
    unlink(keep);
    CHECK(back.screen_split == SPLIT_THREE && strcmp(back.split_two, file.split_two) == 0);
    s = wide(3440, 1440);
    c = s->ctx;
    s->settings = back;
    xrApplySettings(c, &s->settings);
    frame(s);
    CHECK(c->split.live == SPLIT_THREE);
    for (int i = 0; i < 3; i++) {
        xrSplitPlace(c, i, &at);
        CHECK(poseSame(at.pose, three[i].pose, 1.5e-3f) && fabsf(at.height - three[i].height) < 1e-3f);
    }
    split(s, SPLIT_TWO);
    for (int i = 0; i < 2; i++) {
        xrSplitPlace(c, i, &at);
        CHECK(poseSame(at.pose, two[i].pose, 1.5e-3f) && fabsf(at.height - two[i].height) < 1e-3f);
    }
    // One nobody can read is the arrangement it starts as
    snprintf(s->settings.split_two, sizeof(s->settings.split_two), "1 2 three");
    xrApplySettings(c, &s->settings);
    frame(s);
    SplitLayout start;
    splitArrange(&start, SPLIT_TWO, 3440.0f / 1440.0f);
    xrSplitPlace(c, 1, &at);
    CHECK(c->split.live == SPLIT_TWO && poseSame(at.pose, start.at[1].pose, 1e-5f));
    scene_free(s);
}

// ---- with the look per app ----

// A press on the Picture tab's row, as the session has it: stored, and taken by the look
static void row(Scene* s, int mode) {
    CHECK(xrStoreSetting(s->ctx, &s->settings, cogApplyOption(s->ctx, COG_OPTION_SPLIT, mode), mode));
    settings_look_keep(&s->settings);
    frame(s);
}

static void app(Scene* s, const char* name) {
    if (name != NULL) xrSetStreamIdentity("Desk PC", name);
    else xrStreamIdentityEnd();
    frame(s);
}

static void perApp(void) {
    Scene* s = wide(5120, 1440);
    XrCtx* c = s->ctx;
    SplitPlace at, moved;
    // Off, as it comes: the split is every app's
    app(s, "One");
    row(s, SPLIT_TWO);
    app(s, "Two");
    CHECK(c->split.live == SPLIT_TWO && s->settings.look_count == 0);
    row(s, SPLIT_OFF);
    CHECK(c->split.live == SPLIT_OFF);

    // On: an app's own, there and away with it
    s->settings.per_app_look = 1;
    Single was;
    app(s, "One");
    was = singleOf(s);
    row(s, SPLIT_THREE);
    CHECK(c->split.live == SPLIT_THREE && s->settings.look_count == 1);
    xrSplitSelect(c, 2);
    c->screenPose.position.y = 0.5f;
    c->poseDirty = 1;
    frame(s);
    xrSplitPlace(c, 2, &moved);
    char places[SPLIT_TEXT_MAX];
    snprintf(places, sizeof(places), "%s", s->settings.split_three);
    CHECK(places[0] != 0);
    int saves = g_saves;
    app(s, "Two");
    CHECK(c->split.live == SPLIT_OFF && s->settings.screen_split == SPLIT_OFF);
    sameSingle(s, &was, "another app");
    row(s, SPLIT_TWO);
    CHECK(c->split.live == SPLIT_TWO);
    // Back, from one split straight to the other, where its screens were left
    app(s, "One");
    CHECK(c->split.live == SPLIT_THREE);
    xrSplitPlace(c, 2, &at);
    CHECK(poseSame(at.pose, moved.pose, 1e-5f) && fabsf(at.height - moved.height) < 1e-5f);
    // An app without one, and no stream, have the general setting; none of it writes a place
    app(s, "New");
    CHECK(c->split.live == SPLIT_OFF);
    app(s, "One");
    app(s, NULL);
    CHECK(c->split.live == SPLIT_OFF && s->settings.screen_split == SPLIT_OFF);
    sameSingle(s, &was, "no stream");
    CHECK(g_saves == saves && strcmp(places, s->settings.split_three) == 0 && s->settings.split_two[0] == 0);
    // The file has it with the app's look and not as the general one, and the next start has it from its first frame
    app(s, "One");
    char* text = settings_to_text(&s->settings);
    CHECK(strstr(text, "\n#split = off\n") != NULL && strstr(text, "\nsplit = three\n") != NULL && strstr(text, "\nsplit = two\n") != NULL);
    Settings back;
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    free(text);
    CHECK(settings_look_begin(&back, settings_app_hash("Desk PC", "One")) && back.screen_split == SPLIT_THREE);
    // Off again in the app: its own Off, over a general setting that is on
    row(s, SPLIT_OFF);
    app(s, NULL);
    row(s, SPLIT_WIDE);
    app(s, "New");
    CHECK(c->split.live == SPLIT_WIDE);
    app(s, "One");
    CHECK(c->split.live == SPLIT_OFF);
    // Forget is the general one at once
    CHECK(xrStoreSetting(c, &s->settings, SETTING_FORGET_LAYOUT, 0));
    frame(s);
    CHECK(c->split.live == SPLIT_WIDE);
    app(s, NULL);
    scene_free(s);
}

// ---- a recentre turns it as one ----

static void recentred(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    split(s, SPLIT_THREE);
    SplitPlace a[3], b[3];
    xrSplitRecentre(c, 0.7f);
    frame(s);
    for (int i = 0; i < 3; i++) xrSplitPlace(c, i, &a[i]);
    recentreScreen(c);
    frame(s);
    for (int i = 0; i < 3; i++) xrSplitPlace(c, i, &b[i]);
    CHECK_NEAR(b[1].pose.position.x, 0.0, 1e-3);
    CHECK(fabsf(a[1].pose.position.x) > 0.5f);
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < i; k++) {
            XrVector3f p = a[i].pose.position, q = a[k].pose.position, r = b[i].pose.position, t = b[k].pose.position;
            CHECK_NEAR(hypotf(p.x - q.x, p.z - q.z), hypotf(r.x - t.x, r.z - t.z), 1e-3);
        }
    }
    scene_free(s);
}

// One that waits for the zoom to end comes round with the single screen, and is where the head faced when it does.
// app:recentre is the left d-pad's up, as it is with no bindings.ini.
static void recentreButton(Scene* s) {
    XrCtx* c = s->ctx;
    c->profileKind[HAND_LEFT] = PROFILE_CONTROLLER;
    c->padSeen[HAND_LEFT].frame = 1;
    c->padSeen[HAND_LEFT].dpadUp = 1;
    frame(s);
    c->padSeen[HAND_LEFT].dpadUp = 0;
    frame(s);
}

static float headingOf(const SplitPlace* p) {
    return atan2f(-p->pose.position.x, -p->pose.position.z);
}

static void heldRecentred(void) {
    for (int moved = 0; moved < 2; moved++) {
        Scene* s = wide(3440, 1440);
        XrCtx* c = s->ctx;
        split(s, SPLIT_THREE);
        if (moved) {
            xrSplitSelect(c, 2);
            c->screenPose.position.y += 0.1f;
            c->poseDirty = 1;
            frame(s);
            CHECK(c->split.own);
        }
        SplitPlace a[3], b[3];
        for (int i = 0; i < 3; i++) xrSplitPlace(c, i, &a[i]);
        for (int lock = 0; lock < 2; lock++) {
            c->zoomPct = s->settings.zoom = lock ? 100 : 200;
            s->settings.head_locked = c->headLockedPref = lock;
            frame(s);
            CHECK(!c->split.live);
            g_headYaw = lock ? -1.0f : 0.7f;
            recentreButton(s);
            CHECK(!c->split.live);
            c->zoomPct = s->settings.zoom = 100;
            s->settings.head_locked = c->headLockedPref = 0;
            frame(s);
            frame(s);
            CHECK(c->split.live == SPLIT_THREE);
            for (int i = 0; i < 3; i++) xrSplitPlace(c, i, &b[i]);
            // locked to the head there is no telling where it faced, and the split keeps the way it had
            CHECK_NEAR(headingOf(&b[1]), 0.7, moved ? 0.02 : 1e-3);
            CHECK(moved || strncmp(s->settings.split_three, "auto 401 ", 9) == 0);
            CHECK(!moved || (s->settings.split_three[0] != 0 && s->settings.split_three[0] != 'a'));
            for (int i = 0; i < 3; i++) {
                XrVector3f p = a[i].pose.position, q = a[(i + 1) % 3].pose.position;
                XrVector3f r = b[i].pose.position, t = b[(i + 1) % 3].pose.position;
                CHECK_NEAR(hypotf(p.x - q.x, p.z - q.z), hypotf(r.x - t.x, r.z - t.z), 1e-3);
                CHECK_NEAR(p.y, r.y, 1e-4);
            }
        }
        g_headYaw = 0.0f;
        // SteamVR's own, which turns the space
        c->zoomPct = s->settings.zoom = 200;
        frame(s);
        recentreScreen(c);
        c->zoomPct = s->settings.zoom = 100;
        frame(s);
        frame(s);
        xrSplitPlace(c, 1, &b[1]);
        CHECK(c->split.live == SPLIT_THREE);
        CHECK_NEAR(headingOf(&b[1]), 0.0, moved ? 0.02 : 1e-3);
        scene_free(s);
    }
}

// ---- the PC Keys sheet left open beside it ----

// It goes by where the screens are, not by the one the ray last picked: the right one further out and larger, each
// one selected in turn with the head moved a little, and the sheet stands where it stood at the size it had
static void sheetStays(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    split(s, SPLIT_THREE);
    c->pcKeysPosition = PC_KEYS_FLOAT;
    c->keysFloat = c->hostReady = 1;
    c->hostDrawnWrist = 0;
    SplitPlace right;
    xrSplitPlace(c, 2, &right);
    XrPosef was = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
    float wasW = 0.0f;
    for (int k = 0; k < 40; k++) {
        xrSplitSelect(c, 2);
        c->screenPose = right.pose;
        c->screenPose.position.x *= 1.3f;
        c->screenPose.position.y = 0.1f;
        c->screenPose.position.z *= 1.3f;
        c->screenWidth = right.width * (1.2f + 0.0137f * (float)k);
        c->poseDirty = 1;
        frame(s);
        xrSplitSelect(c, 1);
        for (int moved = 0; moved < 2; moved++) {
            c->keysMoved = moved;
            c->keysMovedPose = c->keysPose;
            c->keysScale = 1.3f;
            c->headPos = (XrVector3f){ 0.0f, 0.0f, 0.0f };
            keysFloatPlace(c);
            XrPosef pose = c->keysPose;
            float width = c->keysW;
            CHECK(moved || k == 0 || width > wasW + 1e-3f);   // it follows a screen that is made larger
            if (!moved) {
                was = pose;
                wasW = width;
            }
            for (int i = 0; i < 6; i++) {
                xrSplitSelect(c, (i * 2) % 3);
                c->headPos.x = 0.02f * (float)(i + 1);
                keysFloatPlace(c);
                CHECK(memcmp(&c->keysPose, &pose, sizeof(pose)) == 0 && fabsf(c->keysW - width) < 1e-5f);
            }
        }
        c->keysMoved = 0;
    }
    // and one that is moved, selected or not
    c->headPos = (XrVector3f){ 0.0f, 0.0f, 0.0f };
    xrSplitSelect(c, 2);
    c->screenPose.position.y += 0.3f;
    xrSplitSelect(c, 0);
    keysFloatPlace(c);
    CHECK(c->keysPose.position.y > was.position.y + 0.1f);
    scene_free(s);
}

// Beside screens nobody has moved it is as large next to the one that starts out selected as it is next to one screen,
// also where the sides of Wide centre are smaller than its middle, which is a picture wider than 32:9
static void sheetSize(void) {
    static const int SIZES[4][2] = { { 3440, 1440 }, { 5120, 1440 }, { 5760, 1080 }, { 7680, 1080 } };
    for (int i = 0; i < 4; i++) {
        Scene* s = wide(SIZES[i][0], SIZES[i][1]);
        XrCtx* c = s->ctx;
        c->pcKeysPosition = PC_KEYS_FLOAT;
        c->keysFloat = c->hostReady = 1;
        keysFloatPlace(c);
        float part = c->keysW / xrScreenFrameWidth(c);
        for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
            split(s, mode);
            float shown = xrScreenFrameWidth(c);
            for (int k = 0; k < splitCount(mode); k++) {
                xrSplitSelect(c, k);
                keysFloatPlace(c);
                CHECK(fabsf(c->keysW / shown - part) < 1e-4f);
            }
        }
        scene_free(s);
    }
}

// ---- the layer budget, and the beam's place in the list ----

static int slotAt(const Scene* s, int slot) {
    UiRectPx b = xrAtlasRect(slot);
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.imageRect.offset.x == b.x
                && q->subImage.imageRect.offset.y == b.y && q->subImage.imageRect.extent.width == b.w) return (int)i;
    }
    return -1;
}

static void budget(void) {
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    split(s, SPLIT_THREE);
    c->overlayVisible = 1;
    c->stereoButtonReady = c->padButtonReady = c->rayButtonReady = c->aimButtonReady = 1;
    noticePush(&c->notices, TOAST_3D_ON, 0);
    Notice up;
    if (noticeAdvance(&c->notices, nowNs(), 0, &up)) xrPanelsToast(c, up.kind, up.arg);
    // in passthrough, a controller drawn: every layer a split can meet at once
    c->passthrough = c->alphaBlendSupported = 1;
    c->focusedFrames = 2;
    c->modelSwapchain[0] = c->modelSwapchain[1] = (XrSwapchain)FAKE(0x7171);
    c->modelsShowing = c->modelRendered = 1;
    s->settings.passthrough_controllers_ok = c->ptControllersOk = 1;
    c->passthroughSwapchain = (XrSwapchain)FAKE(0x7272);
    uint32_t most = 0;
    int idle = -1;
    for (int state = -1; state < 5; state++) {
        c->hoverKind = state == 0 ? HOVER_BAR : HOVER_NONE;
        c->cogOpen = state == 1;
        c->cogTab = COG_TAB_SCREEN;
        c->kbOpen = state == 2 || state == 4;
        c->exitConfirmOpen = state == 3;
        if (c->kbOpen) kbPlace(c);
        if (c->cogOpen) c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
        if (c->exitConfirmOpen) c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
        Vec3 at = { 0.0f, -1.0f, -2.4f };
        scene_ray_to(s, HAND, at);
        scene_frame(s, "stats");
        const XrCompositionLayerQuad* q[8];
        // over the limit the toast and the model go, as they do without a split; never a screen, and the beam stays
        CHECK(videos(s, q) == 3 && s->out.count <= 16);
        int models = 0, toast = slotAt(s, UI_PANEL_TOAST) >= 0;
        for (uint32_t i = 0; i < s->out.count; i++) {
            const XrCompositionLayerProjection* p = (const XrCompositionLayerProjection*)s->out.order[i];
            models += p->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION && p->viewCount == 2 && p->views[0].subImage.swapchain == c->modelSwapchain[0];
        }
        printf("split in three, state %d: %u layers%s%s\n", state, s->out.count, toast ? "" : ", no toast", models ? "" : ", no controller");
        if (state == -1) idle = slotAt(s, ATLAS_BEAM);
        if (state <= 0) CHECK(idle > 0 && slotAt(s, ATLAS_BEAM) == idle);
        CHECK(state == 0 || (toast && models));
        if (s->out.count > most) most = s->out.count;
    }
    CHECK(most <= 16);

    // The same with the PC Keys sheet left open (lane pckeys-160): the sheet, the screens, the stats, the keyboard
    // and the beam are there in every one
    c->cogOpen = c->kbOpen = c->exitConfirmOpen = 0;
    c->pcKeysPosition = PC_KEYS_FLOAT;
    c->keysFloat = c->hostReady = 1;
    c->hostDrawnWrist = 0;
    keysFloatPlace(c);
    int first = -1;
    for (int bar = 0; bar < 6; bar++) {   // the last has the keyboard up and the ray on the bar, whose row is away then
        c->hoverKind = bar == 1 || bar == 5 ? HOVER_BAR : bar == 2 ? HOVER_HOSTBUTTON : bar == 3 ? HOVER_WRISTKEYS : HOVER_NONE;
        c->kbOpen = bar >= 4;
        if (c->kbOpen) kbPlace(c);
        scene_ray_to(s, HAND, (Vec3){ 0.0f, -1.0f, -2.4f });
        for (int f = 0; f < 12; f++) scene_frame(s, "stats");   // past the frames a place that changed is settled in
        const XrCompositionLayerQuad* q[8];
        int beam = slotAt(s, ATLAS_BEAM), models = 0, pills = 0, cells[5] = { 0 };
        UiRectPx strip = xrAtlasRect(UI_PANEL_BUTTON_ATLAS), pill = xrAtlasRect(ATLAS_HANDLE);
        for (uint32_t i = 0; i < s->out.count; i++) {
            const XrCompositionLayerProjection* p = (const XrCompositionLayerProjection*)s->out.order[i];
            models += p->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION && p->viewCount == 2 && p->views[0].subImage.swapchain == c->modelSwapchain[0];
        }
        for (uint32_t i = 0; i < s->out.count; i++) {
            const XrCompositionLayerQuad* b = (const XrCompositionLayerQuad*)s->out.order[i];
            if (b->type != XR_TYPE_COMPOSITION_LAYER_QUAD) continue;
            XrOffset2Di o = b->subImage.imageRect.offset;
            pills += o.x == pill.x && o.y == pill.y;
            static const int FACES[] = { BTN_CELL_COG, BTN_CELL_EXIT, BTN_CELL_ENV, BTN_CELL_KB, BTN_CELL_HOST };
            for (int k = 0; k < 5; k++) {
                int x, y;
                buttonCellOrigin(FACES[k], &x, &y);
                if (o.x == strip.x + x && o.y == strip.y + y && b->subImage.imageRect.extent.width == BUTTON_TEX) cells[k]++;
            }
        }
        if (bar == 1 || bar == 2) CHECK(cells[0] && cells[1] && cells[2] && cells[3] && cells[4] && pills == 1);
        printf("split in three, PC Keys open, state %d: %u layers%s\n", bar, s->out.count, models ? "" : ", no controller");
        CHECK(s->out.count <= 16 && videos(s, q) == 3);
        CHECK(slotAt(s, UI_PANEL_HOST) >= 0 && slotAt(s, ATLAS_OVERLAY) >= 0);
        CHECK(!c->kbOpen || (slotAt(s, UI_PANEL_KEYBOARD) > slotAt(s, UI_PANEL_HOST)));
        CHECK(beam > slotAt(s, UI_PANEL_HOST) && slotAt(s, ATLAS_DOT) >= 0);
        // With the ray on the bar, all its buttons are there and two layers go: the controllers and the notice, which
        // went without the sheet too.
        CHECK((models && slotAt(s, UI_PANEL_TOAST) >= 0) || bar == 1 || bar == 2);
        if (bar == 0) first = beam;
        if (bar < 4) CHECK(beam == first);   // it keeps its place whatever is hovered
    }
    scene_free(s);

    // The pointer across the screens, the gaps, the bars and the corners: the beam keeps its place
    s = wide(3440, 1440);
    c = s->ctx;
    split(s, SPLIT_THREE);
    int beam = -1, shifts = 0, seen = 0, picked = 0;
    for (int f = 0; f < 4000; f++) {
        float t = (float)f / 144.0f;
        Vec3 at = { 2.6f * sinf(t * 0.9f), -0.4f + 1.4f * sinf(t * 2.3f), -2.1f };
        int sel = xrSplitSelected(c);
        pointAt(s, at, 1);
        picked += sel != xrSplitSelected(c);
        const XrCompositionLayerQuad* q[8];
        CHECK(videos(s, q) == 3 && s->out.order[2] == (const XrCompositionLayerBaseHeader*)q[2]);
        CHECK(s->out.count + 1 <= 16);
        int now = slotAt(s, ATLAS_BEAM);
        if (now < 0) continue;
        seen++;
        shifts += beam >= 0 && now != beam;
        beam = now;
    }
    CHECK(seen > 2000 && shifts == 0 && picked > 3);
    scene_free(s);
}

// ---- the pictures ----

static void pictures(const char* dir) {
    static const char* const NAMES[SPLIT_MODES] = { "off", "two", "three", "wide-centre" };
    Scene* s = wide(3440, 1440);
    XrCtx* c = s->ctx;
    char path[1024];
    // The renderer here has no panel pass, which is what draws a curved picture
    s->settings.screen_curve = 0;
    xrApplySettings(c, &s->settings);
    for (int mode = 0; mode < SPLIT_MODES; mode++) {
        split(s, mode);
        const XrCompositionLayerQuad* q[8];
        CHECK(videos(s, q) == (mode ? splitCount(mode) : 1));
        if (mode) {
            pointAt(s, onScreen(c, 1, 0.5f, 0.9f), 3);
            pointAt(s, underScreen(c, 1), 60);
        }
        snprintf(path, sizeof(path), "%s/split-%s.png", dir, NAMES[mode]);
        scene_render(s, 1600, 800, 110.0f, path);
    }
    // the cog's row while it shows
    c->cogOpen = 1;
    c->cogTab = COG_TAB_PICTURE;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    pointAt(s, (Vec3){ 0.0f, 3.0f, -1.0f }, 40);
    snprintf(path, sizeof(path), "%s/split-cog.png", dir);
    scene_render(s, 1600, 1600, 70.0f, path);
    c->cogTab = COG_TAB_SCREEN;
    for (int i = 0; i < 40; i++) frame(s);
    snprintf(path, sizeof(path), "%s/split-cog-screen.png", dir);
    scene_render(s, 1600, 1600, 70.0f, path);
    scene_free(s);
}

// ---- the stream's resolution against the screen (native, lane detect-160) ------------------------------------------

// The screen 3 m off and as wide as asked, seen from an eye with 24 pixels a degree
static float fitOn(Scene* s, int w, int h, float width, char line[160]) {
    XrCtx* c = s->ctx;
    XrView eye = { XR_TYPE_VIEW };
    eye.pose.orientation.w = 1.0f;
    eye.fov = (XrFovf){ -0.959931f, 0.959931f, 0.959931f, -0.959931f };   // 55 degrees each way
    c->recommendedEyeWidth = c->recommendedEyeHeight = 2640;
    if (!c->split.live) {
        xrPictureShape(c, w, h);
        c->panelCurve = 0.0f;
        c->screenPose = (XrPosef){ { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -3.0f } };
        c->screenWidth = width;
    }
    memset(&c->fit, 0, sizeof(c->fit));
    xrFitLook(c, &s->settings, &eye);
    xrFitText(c, 0, line, 160);
    return c->fit.ratio;
}

static void resolution(void) {
    char line[160], advice[160];
    Scene* s = wide(2560, 1440);
    XrCtx* c = s->ctx;
    c->cylinderSupported = 1;
    CHECK_NEAR(fitOn(s, 2560, 1440, 3.0f, line), 1.96, 0.01);
    CHECK(!line[0]);
    CHECK_NEAR(fitOn(s, 3840, 2160, 3.0f, line), 2.94, 0.01);
    CHECK(!strcmp(line, "At this screen size, 1440p (2560x1440) is enough"));
    xrFitText(c, 1, advice, sizeof(advice));
    CHECK(!strcmp(advice, "The stream has more pixels than this screen size shows. 1440p (2560x1440) is enough."));
    // Zoomed in to a quarter of it, and cropped to 60 percent each way
    c->zoomPct = 200;
    CHECK_NEAR(fitOn(s, 3840, 2160, 3.0f, line), 1.47, 0.01);
    CHECK(!line[0]);
    c->zoomPct = 100;
    for (int i = 0; i < 4; i++) c->cropPct[i] = 20;
    CHECK_NEAR(fitOn(s, 3840, 2160, 3.0f, line), 2.94 * 0.6, 0.01);
    CHECK(!line[0]);
    memset(c->cropPct, 0, sizeof(c->cropPct));
    // A stream too small for a wall; H.264 has the same sizes there
    fitOn(s, 1280, 720, 8.0f, line);
    CHECK(!strcmp(line, "At this screen size, 1440p (2560x1440) would be sharper"));
    // A wide one gets a wide size, and none the decoder cannot do
    fitOn(s, 3840, 1600, 1.5f, line);
    CHECK(!strcmp(line, "At this screen size, 1080p (2560x1080) is enough"));
    CHECK(fitOn(s, 3440, 1440, 8.0f, line) > 0.0f && !line[0]);
    // Bent round you it covers more of the view than flat
    float flat = fitOn(s, 2560, 1440, 3.0f, line);
    c->panelCurve = 1.0f;
    c->screenRadius = 3.0f;
    CHECK(xrPictureCurved(c));
    XrView eye = { XR_TYPE_VIEW };
    eye.pose.orientation.w = 1.0f;
    eye.fov = (XrFovf){ -0.959931f, 0.959931f, 0.959931f, -0.959931f };
    xrFitLook(c, &s->settings, &eye);
    CHECK(c->fit.ratio < 0.98f * flat && c->fit.ratio > 0.9f * flat);
    c->panelCurve = 0.0f;
    // A pair: an eye's half with the 3D on, the whole frame with it off
    c->stereoMode = DEPTH_MODE_SBS;
    c->stereoSource = STEREO_SOURCE_SBS;
    c->sbsFull = 0;
    c->stereoLive = 1;
    c->drawnEyes = 2;
    CHECK_NEAR(fitOn(s, 2560, 1440, 3.0f, line), 1.96 * sqrt(0.5), 0.01);
    c->stereoLive = 0;
    c->drawnEyes = 1;
    CHECK_NEAR(fitOn(s, 2560, 1440, 3.0f, line), 1.96, 0.01);
    scene_free(s);
    // Split in two: each screen has half the pixels, and the larger decides
    s = wide(3840, 1080);
    split(s, SPLIT_TWO);
    CHECK(s->ctx->split.live == SPLIT_TWO);
    float two = fitOn(s, 3840, 1080, 0.0f, line);
    SplitPlace at;
    xrSplitPlace(s->ctx, 0, &at);
    float covers = fitShown((Vec3){ 0, 0, 0 }, &at, 24.0f, 24.0f);
    CHECK_NEAR(two, sqrtf(1920.0f * 1080.0f) / covers, 0.02);
    // Native (lane detect-160): a 32:9 desktop sent squeezed into 16:9, in its own shape again: each half is 16:9, and
    // the two are the frame's halves
    Scene* squeezed = wide(1920, 1080);
    squeezed->settings.screen_shape = PICTURE_SHAPE_32_9;
    frame(squeezed);
    xrPictureShape(squeezed->ctx, 1920, 1080);
    split(squeezed, SPLIT_TWO);
    CHECK(squeezed->ctx->split.live == SPLIT_TWO);
    for (int i = 0; i < 2; i++) {
        xrSplitPlace(squeezed->ctx, i, &at);
        CHECK_NEAR(at.width / at.height, 16.0 / 9.0, 1e-3);
        const XrCompositionLayerQuad* q[8];
        CHECK(videos(squeezed, q) == 2);
        CHECK(q[i]->subImage.imageRect.extent.width == 1920 && q[i]->subImage.imageRect.extent.height == 1080);
        CHECK(q[i]->subImage.imageRect.offset.x == 0 || q[i]->subImage.imageRect.offset.x == 1920);
    }
    scene_free(squeezed);
    // No picture yet
    s->ctx->frameWidth = 0;
    fitOn(s, 0, 0, 0.0f, line);
    CHECK(s->ctx->fit.ratio == 0.0f && !line[0]);
    scene_free(s);
}

int main(void) {
    resolution();
    cuts(3440, 1440, 0, 0);
    cuts(2563, 1081, 0, 0);
    cuts(3440, 1440, 7, 5);
    pixels();
    rounded();
    handles();
    statsKeepSize();
    untouched();
    bent();
    ours();
    waits();
    kept();
    perApp();
    recentred();
    heldRecentred();
    sheetStays();
    sheetSize();
    budget();
    const char* dir = getenv("MLXR_SPLIT_PNG");
    if (dir != NULL) pictures(dir);
    return checksDone("m4 split");
}
