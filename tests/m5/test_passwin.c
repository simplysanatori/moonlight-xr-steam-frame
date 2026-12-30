// Moonlight XR Native, tests/m5 (native, lane pass-160): the passthrough window in the frame, pixel by pixel. The
// session's own way through a frame (xr_session.c, in here for its statics: the plan, the room, the controller models,
// the curved picture's layer, the glow, the layers) on a headless device, with an OpenXR that hands out plain images
// (the -Wl,--wrap ones below). For each case: nothing at all of it with the window off, a hole in the lowest
// projection layer with it on, the rest as it was, the picture and the controllers over it. GPLv3.
#include "xr_session.c"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "check.h"
#include "m5_gpu.h"
#include "scene.h"

#define EYE 480

static M5Gpu gpu;
static M5Video video;

// ---- the OpenXR ------------------------------------------------------------------------------------

typedef struct {
    M5Image im;
    int alive, held;
} Chain;

static Chain chains[24];
static XrCtx* worldCtx;
static XrPosef headAt = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
static int lost;   // which way the head is turned is known, and not where it is

static Chain* chainOf(XrSwapchain sc) {
    Chain* c = (Chain*)(uintptr_t)sc;
    return c >= chains && c < chains + 24 ? c : NULL;
}

XrResult __wrap_xrCreateSwapchain(XrSession s, const XrSwapchainCreateInfo* ci, XrSwapchain* out);
XrResult __wrap_xrCreateSwapchain(XrSession s, const XrSwapchainCreateInfo* ci, XrSwapchain* out) {
    (void)s;
    for (int i = 0; i < 24; i++) {
        if (chains[i].alive) continue;
        if (m5_image(&gpu, worldCtx, &chains[i].im, (int)ci->width, (int)ci->height, (VkFormat)ci->format,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                     | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT) != 0) break;
        chains[i].alive = 1;
        *out = (XrSwapchain)(uintptr_t)&chains[i];
        return XR_SUCCESS;
    }
    return XR_ERROR_LIMIT_REACHED;
}

XrResult __wrap_xrDestroySwapchain(XrSwapchain sc);
XrResult __wrap_xrDestroySwapchain(XrSwapchain sc) {
    Chain* c = chainOf(sc);
    if (c == NULL) return XR_ERROR_HANDLE_INVALID;
    m5_image_free(worldCtx, &c->im);
    memset(c, 0, sizeof(*c));
    return XR_SUCCESS;
}

XrResult __wrap_xrEnumerateSwapchainImages(XrSwapchain sc, uint32_t cap, uint32_t* n, XrSwapchainImageBaseHeader* out);
XrResult __wrap_xrEnumerateSwapchainImages(XrSwapchain sc, uint32_t cap, uint32_t* n, XrSwapchainImageBaseHeader* out) {
    *n = 1;
    if (cap > 0) ((XrSwapchainImageVulkan2KHR*)out)->image = chainOf(sc)->im.img.image;
    return XR_SUCCESS;
}

XrResult __wrap_xrAcquireSwapchainImage(XrSwapchain sc, const XrSwapchainImageAcquireInfo* i, uint32_t* index);
XrResult __wrap_xrAcquireSwapchainImage(XrSwapchain sc, const XrSwapchainImageAcquireInfo* i, uint32_t* index) {
    (void)i;
    CHECK(!chainOf(sc)->held);
    chainOf(sc)->held = 1;
    *index = 0;
    return XR_SUCCESS;
}

XrResult __wrap_xrWaitSwapchainImage(XrSwapchain sc, const XrSwapchainImageWaitInfo* i);
XrResult __wrap_xrWaitSwapchainImage(XrSwapchain sc, const XrSwapchainImageWaitInfo* i) {
    (void)i;
    return chainOf(sc)->held ? XR_SUCCESS : XR_ERROR_CALL_ORDER_INVALID;
}

XrResult __wrap_xrReleaseSwapchainImage(XrSwapchain sc, const XrSwapchainImageReleaseInfo* i);
XrResult __wrap_xrReleaseSwapchainImage(XrSwapchain sc, const XrSwapchainImageReleaseInfo* i) {
    (void)i;
    CHECK(chainOf(sc)->held);
    chainOf(sc)->held = 0;
    return XR_SUCCESS;
}

// The eyes, 64 mm apart and 100 degrees wide each way, in the local space or in the head's own
XrResult __wrap_xrLocateViews(XrSession s, const XrViewLocateInfo* li, XrViewState* vs, uint32_t cap, uint32_t* n, XrView* v);
XrResult __wrap_xrLocateViews(XrSession s, const XrViewLocateInfo* li, XrViewState* vs, uint32_t cap, uint32_t* n, XrView* v) {
    (void)s;
    *n = 2;
    vs->viewStateFlags = XR_VIEW_STATE_ORIENTATION_VALID_BIT | (lost ? 0 : XR_VIEW_STATE_POSITION_VALID_BIT);
    for (uint32_t e = 0; e < cap && e < 2; e++) {
        v[e] = m5_view(100.0f, EYE, EYE, e ? 0.032f : -0.032f);
        if (li->space == worldCtx->localSpace) v[e].pose = poseFromFrame(headAt, v[e].pose);
    }
    return XR_SUCCESS;
}

XrResult __wrap_xrLocateSpace(XrSpace space, XrSpace base, XrTime t, XrSpaceLocation* out);
XrResult __wrap_xrLocateSpace(XrSpace space, XrSpace base, XrTime t, XrSpaceLocation* out) {
    (void)t;
    if (space != worldCtx->viewSpace || base != worldCtx->localSpace) return XR_ERROR_HANDLE_INVALID;
    out->pose = headAt;
    out->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | (lost ? 0 : XR_SPACE_LOCATION_POSITION_VALID_BIT);
    return XR_SUCCESS;
}

// ---- a frame of the session's ------------------------------------------------------------------------

static Scene* scene;
static XrCurve curve;
static M5Image pics[2];
static XrFrameIn fin;
static XrFrameOut fout;

static int64_t glowClock = 1000000000LL;

static int64_t glowNow(void) {
    return glowClock;
}

// xr_app_run's order, with the picture already warped
static void frame(void) {
    XrCtx* c = worldCtx;
    glowClock += 500000000LL;   // half a second on, so its ease is over in a few frames
    VkCommandBuffer cmd = m5_begin(&gpu);
    c->frameCmd = cmd;
    c->gpuSerial = gpu.serial + 1;
    xrWorldFrameBegin(c);
    if (c->videoShown) xrWorldVideoFrame(c, &video.video);
    int projected = xrPictureProjected(c) && c->videoShown;
    xrWorldPlanLayers(c, projected);
    if (roomEffective(c) > 0 && !c->passthrough && !c->roomInPicture) renderRoom(c);
    if ((c->everRendered && !c->modelsInPicture && !c->modelsInRoom) || c->passWinHost == PASSWIN_HOST_BACKDROP) {
        renderControllerModels(c);
    }
    int drew = 0;
    if (projected) {
        XrPosef pp;
        float pw, ph;
        XrSpace space;
        xrPictureView(c, &pp, &pw, &ph, &space);
        drew = curveRecord(c, &curve, gpu.passes, cmd, VK_FORMAT_R8G8B8A8_SRGB, space, 0, 1);
        CHECK(drew == 1);
    }
    xrWorldFlatGlow(c, projected);
    VkCommandBuffer up[4];
    int n = xrWorldTakeUploads(c, up, 4);
    c->frameCmd = VK_NULL_HANDLE;
    CHECK(m5_submit(&gpu, cmd, up, n) == 0);
    xrWorldSubmitted(c, gpu.serial);
    c->gpuDone = gpu.serial;
    xrWorldReleaseImages(c);
    for (int e = 0; e < 2 && drew == 1; e++) xrReleaseSwapchainImage(curve.swapchain[e], NULL);
    memset(&fin, 0, sizeof(fin));
    fin.distance = 2.0f;
    fin.quadWidth = 2.4f;
    fin.curvature = c->prefCurvature;
    fin.headLocked = c->headLockedPref;
    fin.passthrough = c->passthrough;
    fin.curved = drew ? &curve.layer : NULL;
    memset(&fout, 0, sizeof(fout));
    xrBuildLayers(c, &fin, &fout);
}

static void frames(int n) {
    for (int i = 0; i < n; i++) frame();
}

static int swapchainsNow(void) {
    int n = 0;
    for (int i = 0; i < 24; i++) n += chains[i].alive;
    return n;
}

// The one projection layer with an image a session draws (a flat backdrop of a colour, or passthrough's own, is not one)
static int hostLayer(const XrCompositionLayerProjection** out) {
    int at = -1;
    for (uint32_t i = 0; i < fout.count; i++) {
        if (fout.order[i]->type != XR_TYPE_COMPOSITION_LAYER_PROJECTION) continue;
        const XrCompositionLayerProjection* p = (const XrCompositionLayerProjection*)fout.order[i];
        if (p->views[0].subImage.swapchain == worldCtx->passthroughSwapchain) continue;
        CHECK(at < 0);   // never two
        at = (int)i;
        *out = p;
    }
    return at;
}

static int pictureQuadAt(void) {
    for (uint32_t i = 0; i < fout.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)fout.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.swapchain == SCENE_VIDEO_SWAPCHAIN) return (int)i;
    }
    return -1;
}

static int glowQuads(void) {
    int n = 0;
    for (uint32_t i = 0; i < fout.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)fout.order[i];
        n += q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && worldCtx->glowSwapchain != XR_NULL_HANDLE
                && q->subImage.swapchain == worldCtx->glowSwapchain;
    }
    return n;
}

typedef struct {
    int has, w, h, count, chains;
    XrEnvironmentBlendMode blend;
    XrCompositionLayerFlags flags;
    XrView views[2];
    uint8_t* px[2];
} Shot;

static void shotFree(Shot* s) {
    free(s->px[0]);
    free(s->px[1]);
    memset(s, 0, sizeof(*s));
}

static void shoot(Shot* s) {
    shotFree(s);
    const XrCompositionLayerProjection* p = NULL;
    s->has = hostLayer(&p) >= 0;
    s->count = (int)fout.count;
    s->chains = swapchainsNow();
    s->blend = fout.blend;
    if (!s->has) return;
    s->flags = p->layerFlags;
    s->w = p->views[0].subImage.imageRect.extent.width;
    s->h = p->views[0].subImage.imageRect.extent.height;
    for (int e = 0; e < 2; e++) {
        const M5Image* im = &chainOf(p->views[e].subImage.swapchain)->im;
        uint8_t* all = malloc((size_t)im->w * im->h * 4);
        m5_readback(&gpu, im->img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, im->w, im->h, all);
        s->px[e] = malloc((size_t)s->w * s->h * 4);
        for (int y = 0; y < s->h; y++) memcpy(s->px[e] + (size_t)y * s->w * 4, all + (size_t)y * im->w * 4, (size_t)s->w * 4);
        free(all);
        s->views[e].pose = p->views[e].pose;
        s->views[e].fov = p->views[e].fov;
    }
}

static int sameShot(const Shot* a, const Shot* b) {
    if (a->has != b->has || a->w != b->w || a->h != b->h || a->count != b->count || a->blend != b->blend
            || a->flags != b->flags) {
        printf("  %d layers and %dx%d, then %d and %dx%d\n", a->count, a->w, a->h, b->count, b->w, b->h);
        return 0;
    }
    long moved = 0;
    int worst = 0;
    for (int e = 0; e < 2 && a->has; e++) {
        for (size_t i = 0; i < (size_t)a->w * a->h * 4; i++) {
            int d = abs((int)a->px[e][i] - (int)b->px[e][i]);
            moved += d != 0;
            if (d > worst) worst = d;
        }
    }
    if (moved) printf("  %ld values moved, the most %d\n", moved, worst);
    return moved == 0;
}

static int lowest(const Shot* s) {
    const XrCompositionLayerProjection* p = NULL;
    return s->has && hostLayer(&p) == 0;
}

// ---- the pixels --------------------------------------------------------------------------------------

static XrPosef aimAt(const Shot* s, int e, float x, float y) {
    const XrView* v = &s->views[e];
    float l = tanf(v->fov.angleLeft), r = tanf(v->fov.angleRight), u = tanf(v->fov.angleUp), d = tanf(v->fov.angleDown);
    Vec3 dir = vecNorm((Vec3){ l + (r - l) * x / (float)s->w, u + (d - u) * y / (float)s->h, -1.0f });
    XrPosef aim = v->pose;
    aim.orientation = quatNorm(quatMul(v->pose.orientation, quatNorm((XrQuaternionf){ dir.y, -dir.x, 0.0f, 1.0f - dir.z })));
    return aim;
}

// How far inside the opening a pixel is, by its rounded edge, in metres: below 0 outside
static float insideBy(XrPosef aim) {
    const PassWin* w = &worldCtx->passWin;
    float h = passwinHeight(w), u, v;
    int back;
    if (!screenProjectTwoSided(aim, w->pose, w->width, h, 0.0f, 0, &u, &v, &back)) return -9.0f;
    float r = PASSWIN_CORNER * h;
    float qx = fabsf(u - 0.5f) * w->width - (w->width * 0.5f - r), qy = fabsf(v - 0.5f) * h - (h * 0.5f - r);
    float ox = fmaxf(qx, 0.0f), oy = fmaxf(qy, 0.0f);
    return r - (sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f));
}

// The picture in the projection layer: 1 on it, 0 off, -1 at its edge. The picture's pose in the local space.
static int onPicture(const Shot* s, int e, int x, int y) {
    XrCtx* c = worldCtx;
    if (!xrPictureProjected(c)) return 0;
    static const float DX[] = { 0, -2, 2, 0, 0 }, DY[] = { 0, 0, 0, -2, 2 };
    int hits = 0;
    float w, h, radius;
    xrCurveShape(c, &w, &h, &radius);
    XrPosef at = c->headLockedPref && roomEffective(c) <= 0 ? poseFromFrame(headAt, c->screenPose) : c->screenPose;
    for (int k = 0; k < 5; k++) {
        XrPosef aim = aimAt(s, e, (float)x + 0.5f + DX[k], (float)y + 0.5f + DY[k]);
        float u, v;
        hits += c->split.live ? xrSplitHit(c, aim, &u, &v) >= 0
                              : screenProject(aim, at, w, h, radius, radius > 0.0f, &u, &v)
                                && u > 0.0f && u < 1.0f && v > 0.0f && v < 1.0f;
    }
    return hits == 5 ? 1 : hits == 0 ? 0 : -1;
}

typedef struct {
    int hole, under, out, soft;
} Seen;

// on against off (the same case without the window; no layer there is the void's clear colour, or black)
static Seen look(const char* name, const Shot* on, const Shot* off, const uint8_t clear[3]) {
    Seen n = { 0 };
    int holeBad = 0, underBad = 0, underWorst = 0, outAlpha = 0, outColour = 0, worst = 0, softBad = 0;
    // a pixel is under 5 mm across at the window's 1 m
    const float px = 1.5f * 2.0f * 1.2f * tanf(50.0f * (float)M_PI / 180.0f) / (float)on->w;
    for (int e = 0; e < 2; e++) {
        for (int y = 2; y < on->h - 2; y += 2) {
            for (int x = 2; x < on->w - 2; x += 2) {
                const uint8_t* p = on->px[e] + ((size_t)y * on->w + x) * 4;
                int pic = onPicture(on, e, x, y);
                if (pic < 0) continue;
                float in = insideBy(aimAt(on, e, (float)x + 0.5f, (float)y + 0.5f));
                const uint8_t* q = off->has ? off->px[e] + ((size_t)y * off->w + x) * 4 : NULL;
                int d = 0;
                for (int k = 0; k < 3; k++) {
                    int dk = abs((int)p[k] - (int)(q != NULL ? q[k] : clear[k]));
                    if (dk > d) d = dk;
                }
                if (pic) {
                    // The picture, whole, over the opening as anywhere else
                    if (in > px) n.under++;
                    // (a step of 255 is rounding: locked to the head it is drawn in the room's space with the window on)
                    underBad += p[3] != 255 || d > 1;
                    if (d > underWorst) underWorst = d;
                }
                else if (in > PASSWIN_FEATHER * passwinHeight(&worldCtx->passWin) + px) {
                    n.hole++;
                    holeBad += p[0] != 0 || p[1] != 0 || p[2] != 0 || p[3] != 0;
                }
                else if (in < -px) {
                    n.out++;
                    outAlpha += p[3] != 255;
                    outColour += d > 1;
                    if (d > worst) worst = d;
                }
                else {
                    n.soft += p[3] > 8 && p[3] < 247;
                    // Never lighter than what it opens
                    softBad += q != NULL && (p[0] > q[0] + 1 || p[1] > q[1] + 1 || p[2] > q[2] + 1);
                }
            }
        }
    }
    printf("  %s: %d pixels in the opening, %d not clear; %d outside, %d not opaque, %d of another colour (most %d); "
           "%d of the picture over it, %d changed (most %d); %d soft\n", name, n.hole, holeBad, n.out, outAlpha, outColour, worst,
           n.under, underBad, underWorst, n.soft);
    CHECK(holeBad == 0 && outAlpha == 0 && outColour == 0 && underBad == 0 && softBad == 0);
    CHECK(n.hole > 300 && n.out > 5000 && n.soft > 50);
    return n;
}

// ---- the cases ---------------------------------------------------------------------------------------

// Low in front of the picture's bottom edge, across it: 1.1 m from the eyes and turned to them
static void windowAcross(void) {
    XrCtx* c = worldCtx;
    float w, h, r;
    xrCurveShape(c, &w, &h, &r);
    XrPosef pic = c->headLockedPref && roomEffective(c) <= 0 ? poseFromFrame(headAt, c->screenPose) : c->screenPose;
    Vec3 low = quatRotate(pic.orientation, (Vec3){ 0.1f * w, -0.5f * h, 0.0f });
    Vec3 d = vecNorm((Vec3){ pic.position.x + low.x - headAt.position.x, pic.position.y + low.y - headAt.position.y,
                             pic.position.z + low.z - headAt.position.z });
    c->passWin.width = 0.9f;
    c->passWin.pose.position = (XrVector3f){ headAt.position.x + 1.1f * d.x, headAt.position.y + 1.1f * d.y,
                                             headAt.position.z + 1.1f * d.z };
    c->passWin.pose.orientation = quatFromAngles(atan2f(-d.x, -d.z), asinf(d.y), 0.0f);
}

static const uint8_t BLACK[3] = { 0, 0, 0 };

// Off, on, off again: the three frames' images, layers, swapchains and blend
static Seen runCase(const char* name, int host, const uint8_t clear[3], int newChains) {
    XrCtx* c = worldCtx;
    static Shot off, on, again;
    c->passWinOn = 0;
    frames(8);
    CHECK(c->passWinHost == PASSWIN_HOST_NONE);
    shoot(&off);
    CHECK(off.blend == XR_ENVIRONMENT_BLEND_MODE_OPAQUE);
    int quad = pictureQuadAt() >= 0, glow = glowQuads();
    windowAcross();
    c->passWinOn = 1;
    frames(8);
    shoot(&on);
    CHECK(c->passWinHost == host);
    const XrCompositionLayerProjection* p = NULL;
    CHECK(hostLayer(&p) == 0);   // under everything, the picture's quad where it is one
    CHECK(on.blend == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND);
    CHECK(on.flags == XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    CHECK(glowQuads() == 0);     // which would cover it
    CHECK((pictureQuadAt() > 0) == quad);
    // What it costs: a layer only where there was none to be in, less the glow's
    CHECK(on.count == off.count - glow + (host == PASSWIN_HOST_BACKDROP && !off.has && c->passthroughSwapchain == XR_NULL_HANDLE));
    CHECK(on.chains <= off.chains + newChains);
    Seen n = look(name, &on, &off, clear);
    c->passWinOn = 0;
    frames(8);
    shoot(&again);
    CHECK(sameShot(&off, &again) && glowQuads() == glow);
    c->passWinOn = 1;
    shotFree(&off);
    shotFree(&on);
    shotFree(&again);
    return n;
}

static void twoTone(float u, float v, float out[3]) {
    out[0] = u < 0.5f ? 0.9f : 0.2f;
    out[1] = 0.4f + 0.4f * v;
    out[2] = u < 0.5f ? 0.1f : 0.9f;
}

// A .room (MXR3) of one painted triangle facing +z
static void writeTriangle(const char* path, float size, float y, float z, const float rgb[3]) {
    FILE* f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL) return;
    uint32_t head[9] = { 0x3352584d /* 'MXR3' */, 3, 3, 1, 0, 0, 3, 0xffffffffu, 0 };
    fwrite(head, 4, 9, f);
    const float pos[3][2] = { { -size, -size }, { size, -size }, { 0, size } };
    for (int i = 0; i < 3; i++) {
        float v[11] = { pos[i][0], pos[i][1] + y, z, 0, 0, 1, 0, 0, rgb[0], rgb[1], rgb[2] };
        fwrite(v, 4, 11, f);
    }
    uint32_t idx[3] = { 0, 1, 2 };
    fwrite(idx, 4, 3, f);
    fclose(f);
}

static void projectedPicture(int on) {
    XrCtx* c = worldCtx;
    c->stereoMode = on ? DEPTH_MODE_SBS : DEPTH_MODE_OFF;
    c->stereoLive = on;
    c->drawnEyes = on ? 2 : 1;
}

static void curveIs(float to) {
    worldCtx->prefCurvature = worldCtx->panelCurve = to;
}

int main(void) {
    int got = m5_gpu_init(&gpu);
    if (got != 0) {
        fprintf(stderr, "no Vulkan device\n");
        return got == M5_GPU_NO_DEVICE ? 77 : 1;
    }
    char dir[512], path[700];
    snprintf(dir, sizeof(dir), "%s/passwin-assets-%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    snprintf(path, sizeof(path), "mkdir -p '%s/rooms' '%s/models'", dir, dir);
    CHECK(system(path) == 0);
    static const float WALL[3] = { 0.35f, 0.25f, 0.2f }, HAND[3] = { 0.1f, 0.9f, 0.1f };
    snprintf(path, sizeof(path), "%s/rooms/home_theater.room", dir);
    writeTriangle(path, 90.0f, 0.0f, -9.0f, WALL);
    static const char* const side[2] = { "left", "right" };
    for (int h = 0; h < 2; h++) {
        snprintf(path, sizeof(path), "%s/models/frame_controller_%s.room", dir, side[h]);
        writeTriangle(path, 0.05f, 0.0f, 0.0f, HAND);
    }

    xrBacklightClock = glowNow;
    scene = scene_new();
    XrCtx* c = worldCtx = scene->ctx;
    m5_ctx_gpu(&gpu, c);
    snprintf(c->assetsDir, sizeof(c->assetsDir), "%s", dir);
    c->offscreen = 0;
    c->session = (XrSession)(uintptr_t)0x11;
    c->localSpace = (XrSpace)(uintptr_t)0x12;
    c->viewSpace = (XrSpace)(uintptr_t)0x13;
    c->recommendedEyeWidth = c->recommendedEyeHeight = EYE;
    c->alphaBlendSupported = 1;
    c->modelOn = 0;
    c->ambilightOn = 0;
    c->screenPose = (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, -2.0f } };
    c->screenWidth = 2.4f;
    c->placementValid = 1;
    c->headPoseValid = 1;
    c->headPose = headAt;
    curveIs(0.0f);
    CHECK(m5_video(&gpu, c, &video, 1280, 720, twoTone) == 0);
    uint8_t* px = malloc(1280 * 720 * 4);
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < 1280 * 720; i++) {
            float rgb[3];
            twoTone(((float)(i % 1280) + 0.5f) / 1280.0f, ((float)(i / 1280) + 0.5f) / 720.0f, rgb);
            for (int j = 0; j < 3; j++) px[i * 4 + j] = (uint8_t)(rgb[k ? 2 - j : j] * 255.0f);
            px[i * 4 + 3] = 255;
        }
        m5_image(&gpu, c, &pics[k], 1280, 720, VK_FORMAT_R8G8B8A8_SRGB,
                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        m5_upload(&gpu, pics[k].img.image, 1280, 720, 4, px);
        curve.pic[k].view = pics[k].img.view;
    }
    free(px);
    curve.pics = 2;
    curve.mips = 1;
    curve.w = 1280;
    curve.h = 720;
    curve.valid = 1;

    // Before the first picture the window has no layer of its own made for it, which a curved one would never use
    c->videoShown = 0;
    c->passWinOn = 1;
    curveIs(0.6f);
    frames(4);
    CHECK(c->passWinHost == PASSWIN_HOST_NONE && c->modelSwapchain[0] == XR_NULL_HANDLE);
    CHECK(fout.blend == XR_ENVIRONMENT_BLEND_MODE_OPAQUE);
    c->videoShown = 1;
    frames(4);
    CHECK(c->passWinHost == PASSWIN_HOST_PICTURE && c->modelSwapchain[0] == XR_NULL_HANDLE);
    CHECK(fout.blend == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND);
    curveIs(0.0f);

    // The void. A flat picture is a quad of its own over the window's layer
    runCase("the void, flat", PASSWIN_HOST_BACKDROP, BLACK, 2);
    CHECK(pictureQuadAt() >= 0);
    // With its images there, it stays up between two pictures
    c->videoShown = 0;
    frames(2);
    CHECK(c->passWinHost == PASSWIN_HOST_BACKDROP && fout.blend == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND);
    c->videoShown = 1;
    curveIs(0.6f);
    Seen n = runCase("the void, curved", PASSWIN_HOST_PICTURE, BLACK, 0);
    CHECK(n.under > 200);
    curveIs(0.0f);
    projectedPicture(1);
    n = runCase("the void, flat in 3D", PASSWIN_HOST_PICTURE, BLACK, 0);
    CHECK(n.under > 200);
    projectedPicture(0);

    // Head locked and the head turned: the window stays in the room and the picture comes along
    headAt = poseFromFrame((XrPosef){ { 0, 0, 0, 1 }, { 0.1f, -0.05f, 0.1f } },
                           (XrPosef){ quatFromAngles(0.4f, -0.1f, 0.05f), { 0, 0, 0 } });
    c->headPose = headAt;
    c->headLockedPref = 1;
    curveIs(0.6f);
    n = runCase("the void, curved, locked to the head", PASSWIN_HOST_PICTURE, BLACK, 0);
    CHECK(n.under > 200);
    // Where the head is lost: the picture goes up as it does without the window, which is back when the head is
    for (int locked = 1; locked >= 0; locked--) {
        static Shot without, with;
        c->headLockedPref = locked;
        lost = 1;
        c->passWinOn = 0;
        frames(4);
        shoot(&without);
        c->passWinOn = 1;
        frames(4);
        shoot(&with);
        CHECK(without.has && with.blend == XR_ENVIRONMENT_BLEND_MODE_OPAQUE && sameShot(&without, &with));
        lost = 0;
        frames(2);
        CHECK(c->passWinHost == PASSWIN_HOST_PICTURE && fout.blend == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND);
        shotFree(&without);
        shotFree(&with);
    }
    curveIs(0.0f);
    c->headLockedPref = 0;
    headAt = (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } };
    c->headPose = headAt;

    // The void's own colour
    static const uint8_t TEAL[3] = { 0x20, 0x60, 0x70 };
    for (int i = 0; i < 3; i++) c->voidColor[i] = (float)TEAL[i] / 255.0f;
    CHECK(c->passthroughSwapchain == XR_NULL_HANDLE);
    runCase("the void in a colour, flat", PASSWIN_HOST_BACKDROP, TEAL, 0);
    memset(c->voidColor, 0, sizeof(c->voidColor));

    // Split screen, flat and bent
    xrSplitHold(c);
    xrSplitRelease(c, SPLIT_TWO);
    CHECK(!xrPictureProjected(c));
    runCase("the void, split flat", PASSWIN_HOST_BACKDROP, BLACK, 0);
    xrSplitSelect(c, 1);
    xrSplitBend(c, 1.0f);
    CHECK(xrPictureProjected(c));
    runCase("the void, split and curved", PASSWIN_HOST_PICTURE, BLACK, 0);
    xrSplitReset(c);
    xrSplitHold(c);
    xrSplitRelease(c, SPLIT_OFF);

    // The glow, over what the opening is cut out of
    c->ambilightOn = 1;
    c->ambiIntensity = 1.0f;
    c->passWinOn = 0;
    frames(12);
    CHECK(xrWorldGlowShown(c) && glowQuads() == 1);
    // A flat picture's is a quad with the window off, so what it looks like in the layer is seen against black
    static Shot lit;
    windowAcross();
    c->passWinOn = 1;
    frames(8);
    shoot(&lit);
    CHECK(c->passWinHost == PASSWIN_HOST_BACKDROP && lowest(&lit));
    CHECK(glowQuads() == 0 && pictureQuadAt() > 0 && lit.blend == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND);
    long bright = 0, holes = 0, bad = 0;
    for (int e = 0; e < 2; e++) {
        for (int y = 0; y < lit.h; y++) {
            for (int x = 0; x < lit.w; x++) {
                const uint8_t* p = lit.px[e] + ((size_t)y * lit.w + x) * 4;
                float in = insideBy(aimAt(&lit, e, (float)x + 0.5f, (float)y + 0.5f));
                if (in > 0.08f) {
                    holes++;
                    bad += p[0] != 0 || p[1] != 0 || p[2] != 0 || p[3] != 0;
                }
                else if (in < -0.03f) {
                    bad += p[3] != 255;
                    bright += p[0] + p[1] + p[2] > 60;
                }
            }
        }
    }
    printf("  the void, flat, glow: %ld pixels of glow, %ld in the opening, %ld wrong\n", bright, holes, bad);
    CHECK(bright > 2000 && holes > 500 && bad == 0);
    shotFree(&lit);
    // It is round the picture where its quad would be, locked to a turned head as well (with the window behind the eyes)
    for (int locked = 0; locked < 2; locked++) {
        headAt = locked ? (XrPosef){ quatFromAngles(0.3f, 0.1f, 0.0f), { 0.1f, 0, 0 } } : (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } };
        c->headPose = headAt;
        c->headLockedPref = locked;
        windowAcross();
        c->passWin.pose.position.z += 4.0f;
        frames(4);
        shoot(&lit);
        XrPosef pic = locked ? poseFromFrame(headAt, c->screenPose) : c->screenPose;
        Vec3 sum = { 0, 0, 0 };
        for (int i = 0; i < lit.w * lit.h; i++) {
            const uint8_t* q = lit.px[0] + i * 4;
            if (q[0] + q[1] + q[2] <= 60) continue;
            Vec3 d = quatRotate(aimAt(&lit, 0, (float)(i % lit.w) + 0.5f, (float)(i / lit.w) + 0.5f).orientation, (Vec3){ 0, 0, -1 });
            sum = (Vec3){ sum.x + d.x, sum.y + d.y, sum.z + d.z };
        }
        Vec3 to = vecNorm((Vec3){ pic.position.x - lit.views[0].pose.position.x, pic.position.y - lit.views[0].pose.position.y,
                                  pic.position.z - lit.views[0].pose.position.z });
        float off = acosf(fminf(1.0f, vecDot(vecNorm(sum), to))) * 180.0f / (float)M_PI;
        printf("  the glow's middle, %s: %.1f degrees off the picture's\n", locked ? "locked to the head" : "in the room", off);
        CHECK(off < 4.0f);
    }
    headAt = (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } };
    c->headPose = headAt;
    c->headLockedPref = 0;
    shotFree(&lit);
    curveIs(0.6f);
    runCase("the void, curved, glow", PASSWIN_HOST_PICTURE, BLACK, 0);
    curveIs(0.0f);
    projectedPicture(1);
    runCase("the void, flat in 3D, glow", PASSWIN_HOST_PICTURE, BLACK, 0);
    projectedPicture(0);
    c->ambilightOn = 0;

    // A room
    xrSetEnvironment(c, roomCellForStyle(ROOM_STYLE_THEATER));
    for (int i = 0; i < 40 && !(c->roomBuiltStyle == ROOM_STYLE_THEATER && xrRoomResident(c) == ROOM_STYLE_THEATER); i++) {
        frame();
        xrRoomWaitLoader(c);
    }
    CHECK(roomEffective(c) == ROOM_STYLE_THEATER && c->roomReady);
    runCase("a room, flat", PASSWIN_HOST_ROOM, BLACK, 0);
    projectedPicture(1);
    n = runCase("a room, in 3D", PASSWIN_HOST_PICTURE, BLACK, 0);
    CHECK(n.under > 200);
    c->ambiOverride = 100;
    frames(12);
    n = runCase("a room, in 3D, glow", PASSWIN_HOST_PICTURE, BLACK, 0);
    CHECK(n.under > 200);
    projectedPicture(0);
    // A flat picture's glow, a quad with the window off: in the room's layer, against the same room without it
    static Shot dark;
    c->ambiOverride = 0;
    windowAcross();
    frames(4);
    shoot(&dark);
    c->ambiOverride = 100;
    c->passWinOn = 0;
    frames(12);
    CHECK(glowQuads() == 1);
    c->passWinOn = 1;
    frames(8);
    shoot(&lit);
    CHECK(c->passWinHost == PASSWIN_HOST_ROOM && lowest(&lit) && glowQuads() == 0 && pictureQuadAt() > 0);
    CHECK(dark.has && dark.w == lit.w && dark.h == lit.h);
    bright = holes = bad = 0;
    long plain = 0;
    for (int e = 0; e < 2; e++) {
        for (int i = 0; i < lit.w * lit.h; i++) {
            const uint8_t *q = lit.px[e] + i * 4, *was = dark.px[e] + i * 4;
            float in = insideBy(aimAt(&lit, e, (float)(i % lit.w) + 0.5f, (float)(i / lit.w) + 0.5f));
            int more = q[0] + q[1] + q[2] - was[0] - was[1] - was[2];
            if (in > 0.08f) {
                holes++;
                bad += q[0] != 0 || q[1] != 0 || q[2] != 0 || q[3] != 0;
            }
            else if (in < -0.03f) {
                bad += q[3] != 255;
                bright += more > 60;
                plain += more == 0;
            }
        }
    }
    printf("  a room, flat, glow: %ld pixels of glow, %ld of the room alone, %ld in the opening, %ld wrong\n", bright, plain,
           holes, bad);
    CHECK(bright > 2000 && plain > 2000 && holes > 500 && bad == 0);
    shotFree(&dark);
    shotFree(&lit);
    c->ambiOverride = -1;
    frames(4);
    int most = swapchainsNow();

    // A controller held in front of the opening is seen whole, in every one of the three layers
    c->modelOn = 1;
    for (int in = 0; in < 3; in++) {
        if (in == 1) projectedPicture(1);
        if (in == 2) {
            projectedPicture(0);
            xrSetEnvironment(c, 0);
        }
        frames(4);
        CHECK(c->model != NULL);
        windowAcross();
        c->passWin.pose.position.y -= 0.35f;
        XrPosef grip = c->passWin.pose;
        grip.position.x *= 0.8f;
        grip.position.y *= 0.8f;
        grip.position.z *= 0.8f;
        c->modelsShowing = 1;
        c->modelShown[0] = 1;
        c->modelGrip[0] = grip;
        c->passWinOn = 1;
        frames(4);
        static Shot s;
        shoot(&s);
        static const int HOST[3] = { PASSWIN_HOST_ROOM, PASSWIN_HOST_PICTURE, PASSWIN_HOST_BACKDROP };
        CHECK(c->passWinHost == HOST[in] && s.has);
        long hand = 0, open = 0;
        for (int i = 0; i < s.w * s.h; i++) {
            const uint8_t* p = s.px[0] + i * 4;
            hand += p[3] == 255 && p[1] > p[0] + 40 && p[1] > p[2] + 40
                    && insideBy(aimAt(&s, 0, (float)(i % s.w) + 0.5f, (float)(i / s.w) + 0.5f)) > 0.0f;
            open += p[3] == 0;
        }
        printf("  a controller over it, layer %d: %ld pixels, %ld of the opening left\n", HOST[in], hand, open);
        CHECK(hand > 60 && open > 300);
        c->modelsShowing = 0;
        c->modelShown[0] = 0;
        shotFree(&s);
    }
    c->modelOn = 0;

    // Passthrough itself has no use for it, and neither has a runtime without passthrough
    frames(2);
    CHECK(c->passWinHost == PASSWIN_HOST_BACKDROP);
    c->alphaBlendSupported = 0;
    frames(2);
    const XrCompositionLayerProjection* p = NULL;
    CHECK(c->passWinHost == PASSWIN_HOST_NONE && hostLayer(&p) < 0 && fout.blend == XR_ENVIRONMENT_BLEND_MODE_OPAQUE);
    c->alphaBlendSupported = 1;
    // Nothing but the layer with the hole asks for the real world
    frames(2);
    CHECK(fout.blend == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND);
    printf("  swapchains at most: %d\n", most);
    CHECK(most <= 16);

    snprintf(path, sizeof(path), "rm -rf '%s'", dir);
    CHECK(system(path) == 0);
    return checksDone("passwin frame");
}
