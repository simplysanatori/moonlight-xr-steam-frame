// The end of the frame: every composition layer the session shows,
// assembled in draw order and handed to the compositor.
//
// Moonlight XR Native: ported from the Steam Frame fork of Moonlight XR's
// xr-renderer/xr_layers.c (Gilleece, GPLv3; the fork's transparent
// passthrough projection layer kept). The order, the poses, the sizes, the
// fades and the layer budget are upstream's. What changed:
//   - every piece of art is a sub-rect of the one UI atlas swapchain
//     (xr_assets.c) instead of a swapchain of its own;
//   - the settings panel's rings, thumbs, marks and readout strip are drawn
//     into the panel itself (lane U), so the panel is one quad plus the
//     clock strip; the picker's, the keyboard's, the hint's and the Ko-fi
//     sheet's rings stay upstream's outline quads;
//   - a curved picture is the host's projection layer (mlxr_pass_panel), there
//     being no cylinder layers on SteamVR;
//   - nativeEndFrame's video draw is the host's (xr_session.c); this builds
//     the layers it submits (xrBuildLayers);
//   - native: the launcher's list stands in the picture's place;
//   - the room and the controller models are projection layers the host drew
//     (xr_room.c, xr_model.c), upstream's arrangement; the glow is a quad of
//     its own swapchain, and on a curved picture it is drawn into the curved
//     picture's projection layer instead of a cylinder (xr_world.c);
//   - the splash is not drawn;
//   - native (lane eye-swapchains): every projection layer's two views name a
//     swapchain each, one per eye, rather than the two halves of one double
//     wide image: SteamVR downsamples any texture past 3458 px each frame.
#include <stdlib.h>
#include "xr_host.h"
#include "xr_native.h"
#include "xr_settle.h"
#include "xr_world.h"

// What a frame carries at its fullest on the Frame. The room (or passthrough's
// layer: never both), the glow, the picture, the stats, the move pill (not in a
// room), seven bar buttons (environment, cog, keyboard, exit, gamepad, ray,
// head aim; head aim only outside a room), the controller models, the ray, the
// dot and the toast: 16 of SteamVR's 16 outside a room with the screen head
// locked, 15 in one. A modal sheds the bar furniture the frame it opens, as
// upstream: the settings panel is one quad here (lane U draws its rings,
// thumbs and readouts into it) with the clock strip and the cog button, so the
// Room tab at its fullest is the room, the glow, the picture, the stats, the
// cog button, the panel, the clock, the models, ray, dot and toast: 11. The
// drop order below is upstream's (toast, models, hover ring, cog button,
// clock) for a frame that would still go over; tests/m5 counts the cases.
// The keyboard's move bar (native) is one more, but only with the keyboard up,
// which sheds the bar furniture the same way a modal does; tests/m4/test_budget.c.
#define FRAME_MAX_LAYERS XR_FRAME_MAX_LAYERS

typedef struct {
    XrCompositionLayerProjection passthrough;
    XrCompositionLayerProjectionView passthroughViews[ROOM_EYES];
    XrCompositionLayerProjection passWin;   // native (lane pass-160)
    XrCompositionLayerProjectionView passWinViews[ROOM_EYES];
    XrCompositionLayerProjection room;
    XrCompositionLayerProjectionView roomViews[ROOM_EYES];
    XrCompositionLayerQuad glow;
    XrCompositionLayerQuad video[SPLIT_MAX];   // an eye each, or (native, lane screens-160) a split's screens
    XrCompositionLayerQuad launcher;
    XrCompositionLayerQuad overlay;   // the stats, in front
    XrCompositionLayerQuad wristStats[HAND_COUNT];   // or on the wrists
    XrCompositionLayerQuad wristGlance;   // native (lane wristglance-160)
    XrCompositionLayerQuad handle;
    XrCompositionLayerQuad envButton;
    XrCompositionLayerQuad cogButton;
    XrCompositionLayerQuad kbButton;
    XrCompositionLayerQuad exitButton;
    XrCompositionLayerQuad stereoButton;
    XrCompositionLayerQuad rayButton;
    XrCompositionLayerQuad aimButton;
    XrCompositionLayerQuad padButton;
    XrCompositionLayerQuad hostButton;
    XrCompositionLayerQuad hereButton;
    XrCompositionLayerQuad exitPrompt;
    XrCompositionLayerQuad stereoPick;
    XrCompositionLayerQuad report;
    XrCompositionLayerQuad hint;
    XrCompositionLayerQuad kofi;
    XrCompositionLayerQuad host;
    XrCompositionLayerQuad firstRun;
    XrCompositionLayerQuad padCard;
    XrCompositionLayerQuad picker;
    XrCompositionLayerQuad outline[2];
    XrCompositionLayerQuad cogPanel;
    // The hover ring's slot (upstream: one per option row plus the hover)
    XrCompositionLayerQuad cogMark[COG_OPTION_COUNT + 1];
    XrCompositionLayerQuad cogClock;
    XrCompositionLayerQuad kbPanel;
    XrCompositionLayerQuad kbMark;
    XrCompositionLayerQuad kbBar;
    // The controller models, over the picture and the panels and under the
    // beam
    XrCompositionLayerProjection models;
    XrCompositionLayerProjectionView modelViews[ROOM_EYES];
    XrCompositionLayerQuad beam;
    // Native (lane radial-dwell): the dwell's radial menu, or a drag's mark, at the dwell's start
    // (only with the head or the eyes pointing, which never draw the beam)
    XrCompositionLayerQuad dwellMark;
    XrCompositionLayerQuad dot;
    XrCompositionLayerQuad toast;
    // Native (lane beam-streak): the controller models' place while they are not drawn
    XrCompositionLayerQuad modelsHeld;
    const XrCompositionLayerBaseHeader* order[FRAME_MAX_LAYERS];
    uint32_t count;
    // Native (lane beam-streak): the layers in order[] that only hold a place (holdPlace)
    const void* held[FRAME_MAX_LAYERS];
    uint32_t heldCount;
    // Native (lane beam-order): the hover layers, built before the cards so a card counts them
    // (cardLayerRoom), and put in after the pointer (MLXR_POINTER_ORDER 1)
    const void* tail[FRAME_MAX_LAYERS];
    uint32_t tailCount;
    uint32_t tailModels;
    int tailOpen;
    int keysIn;   // native (lane deck-160): the PC Keys sheet on the wrist went in last frame, the ray was on it
    int keysHot;
} FrameLayers;

// Upstream kept these on nativeEndFrame's stack for as long as xrEndFrame
// needed them; the host calls xrEndFrame after this returns, so they live here
static FrameLayers frameLayers;

// What a layer chains on as it fades. SteamVR has no colour scale bias, so
// every fade is a cut (fadeStep's smooth is off) and nothing is chained.
static const void* fadeNext(XrCtx* ctx, FrameLayers* layers, int slot, int sharp, float level) {
    (void)layers;
    (void)slot;
    (void)sharp;
    (void)level;
    (void)ctx;
    return NULL;
}

// What every layer builder reads about this frame, worked out once
typedef struct {
    XrSpace space;
    XrPosef screenPose;
    float screenWidth;
    float screenHeight;
    float aspect;
    float curve;
    int screenCurved;
    int splitGone;   // native (lane splitcurve-160): this frame's picture was drawn for a split that is held back now
#define SPLIT_GONE_FLAT   1     // every screen of it flat
#define SPLIT_GONE_CURVED 2
    int stereo;
    int roomOn;
    int headLocked;
    int eyeSwap;
    int barArea;
    // Native (lane beam-streak): the bar's row could come up under the ray this frame (barArea
    // without the hover), so its layers hold their places while it is not up
    int barSlots;
    BarFrame bar;
} FrameView;

static void dropLayer(FrameLayers* layers, const void* layer) {
    for (uint32_t i = 0; i < layers->count; i++) {
        if (layers->order[i] == (const XrCompositionLayerBaseHeader*)layer) {
            memmove(&layers->order[i], &layers->order[i + 1],
                    (layers->count - i - 1) * sizeof(layers->order[0]));
            layers->count--;
            return;
        }
    }
}

static void pushLayer(XrCtx* ctx, FrameLayers* layers, const void* layer) {
    if (layers->tailOpen && layers->tailCount < FRAME_MAX_LAYERS) {
        layers->tail[layers->tailCount++] = layer;
        return;
    }
    if (layers->count >= FRAME_MAX_LAYERS) {
        if (!ctx->layerDropWarned) {
            ctx->layerDropWarned = 1;
            LOGE("frame needs more than %d composition layers, dropping the rest",
                 FRAME_MAX_LAYERS);
        }
        return;
    }
    layers->order[layers->count++] = (const XrCompositionLayerBaseHeader*)layer;
}


// A quad in the given space showing a texW x texH rect of one swapchain
// image, from texX, texY
static void quadLayerRect(XrCompositionLayerQuad* quad, const void* next,
                          XrCompositionLayerFlags flags, XrSwapchain chain, int texX, int texY,
                          int texW, int texH, XrSpace space, XrPosef pose, float width,
                          float height) {
    memset(quad, 0, sizeof(*quad));
    quad->type = XR_TYPE_COMPOSITION_LAYER_QUAD;
    quad->next = next;
    quad->layerFlags = flags;
    quad->eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad->subImage.swapchain = chain;
    quad->subImage.imageRect.offset.x = texX;
    quad->subImage.imageRect.offset.y = texY;
    quad->subImage.imageRect.extent.width = texW;
    quad->subImage.imageRect.extent.height = texH;
    quad->subImage.imageArrayIndex = 0;
    quad->space = space;
    quad->pose = pose;
    quad->size.width = width;
    quad->size.height = height;
}

// Native: a quad showing one slot of the UI atlas, premultiplied, alpha blended
static void atlasQuad(XrCtx* ctx, XrCompositionLayerQuad* quad, const void* next, int slot,
                      XrSpace space, XrPosef pose, float width, float height) {
    UiRectPx r = xrAtlasRect(slot);
    quadLayerRect(quad, next, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                  xrAtlasSwapchain(ctx), r.x, r.y, r.w, r.h, space, pose, width, height);
}

static XrPosef poseOffset(XrPosef base, Vec3 local) {
    Vec3 offset = quatRotate(base.orientation, local);
    XrPosef pose;
    pose.orientation = base.orientation;
    pose.position.x = base.position.x + offset.x;
    pose.position.y = base.position.y + offset.y;
    pose.position.z = base.position.z + offset.z;
    return pose;
}

// Native (lane beam-streak): a layer that comes and goes with the hover keeps its place in the list
// while it is not shown, as a clear patch from the middle of the ring's art, a millimetre across and
// a centimetre behind near. Every layer that came and went ahead of the beam moved the beam and the
// dot a place up or down the list, and on such a frame SteamVR now and then drew the beam as a white
// streak across the view (docs/dev/ray-debug.md). Nothing is held before the ring's art is drawn.
//
// Off unless MLXR_HOLD_PLACES=1 (issue #5): with the ray off the furniture, a stack of these clear
// millimetre quads at one pose made SteamVR tear and judder the whole view on every head turn, worst
// at 144 Hz, and gone the moment the ray was on the bar (which shows the real layers). The layer list
// is then 1.1.2's again; the beam's own guard (beamClipAhead) is kept.
//
// MLXR_HOLD_PLACES is also the A/B switch for what about them does it, without a rebuild: 1 as 1.2.0
// held them, 2 the same clear patch 5 cm across rather than a millimetre (is it the degenerate size?),
// 3 a millimetre across but each 2 cm to the side of the last, so no two lie at one pose (is it the
// stack?). Said once at the start (xrLayerSwitchesSay).
#define HOLD_PLACES_OFF 0
#define HOLD_PLACES_AS_120 1
#define HOLD_PLACES_LARGE 2
#define HOLD_PLACES_SPREAD 3
static int holdPlacesMode(void) {
    static int mode = -1;
    if (mode < 0) {
        const char* v = getenv("MLXR_HOLD_PLACES");
        mode = v != NULL && v[0] >= '1' && v[0] <= '3' && v[1] == '\0' ? v[0] - '0' : HOLD_PLACES_OFF;
    }
    return mode;
}

// Native (lane beam-order): where the pointer goes in the frame's list of layers. SteamVR seems to keep
// some of a layer's state by its place in the list: when a layer that comes and goes with the hover (the
// ring round a key, the bar's buttons) sat ahead of the beam, the beam took its place for a frame and was
// drawn with the old occupant's pose, a white streak up through the view (docs/dev/ray-debug.md). With
// MLXR_POINTER_ORDER unset or 1 the pointer (the dwell's mark, the beam and the dot) goes in after the
// layers that only change when a panel opens or shuts, and every hover-only layer after it (the move bar
// or a corner, the bar's buttons, the rings, the controller models), so the hover never moves it. The
// cost: a bar button or the move bar is drawn over the dot while the ray is on it. 0 is 1.3.1's order,
// kept for the layer gate's expected-fail test. Said once at the start (xrLayerSwitchesSay).
#define POINTER_ORDER_AS_131 0
#define POINTER_ORDER_AHEAD 1
static int pointerOrder(void) {
    static int order = -1;
    if (order < 0) {
        const char* v = getenv("MLXR_POINTER_ORDER");
        order = v != NULL && v[0] == '0' && v[1] == '\0' ? POINTER_ORDER_AS_131 : POINTER_ORDER_AHEAD;
    }
    return order;
}

// Native (lane hover-line): the settle (xr/core/xr_settle.h), for trying in the headset. A quad that takes
// over another's place in the list goes in small for up to four frames, so SteamVR could not draw one
// quad's width or shape with another's pose (docs/dev/ray-debug.md; desktop SteamVR never did). Off unless
// MLXR_QUAD_SETTLE is 1, which also steps the beam's length where it jumps, or 2, which leaves that alone.
// It costs blank frames. Said once at the start (xrLayerSwitchesSay).
#define QUAD_SETTLE_OFF 0
#define QUAD_SETTLE_ALL 1
#define QUAD_SETTLE_PLACES 2
static int quadSettle(void) {
    static int mode = -1;
    if (mode < 0) {
        const char* v = getenv("MLXR_QUAD_SETTLE");
        mode = v != NULL && (v[0] == '1' || v[0] == '2') && v[1] == '\0' ? v[0] - '0' : QUAD_SETTLE_OFF;
    }
    return mode;
}

static void holdPlace(XrCtx* ctx, FrameLayers* layers, XrCompositionLayerQuad* quad, XrSpace space,
                      XrPosef near) {
    int mode = holdPlacesMode();
    if (!ctx->outlineReady || mode == HOLD_PLACES_OFF) {
        return;
    }
    UiRectPx o = xrAtlasRect(ATLAS_OUTLINE);
    // Native (issue #5): the A/B modes' size and sideways step (holdPlacesMode)
    float side = mode == HOLD_PLACES_LARGE ? 0.05f : 0.001f;
    float step = mode == HOLD_PLACES_SPREAD ? 0.02f * (float)layers->heldCount : 0.0f;
    Vec3 behind = { step, 0.0f, -0.01f };
    Vec3 offset = quatRotate(near.orientation, behind);
    XrPosef pose = near;
    pose.position.x += offset.x;
    pose.position.y += offset.y;
    pose.position.z += offset.z;
    quadLayerRect(quad, NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT, xrAtlasSwapchain(ctx),
                  o.x + o.w / 2 - 2, o.y + o.h / 2 - 2, 4, 4, space, pose, side, side);
    // Native (lane beam-order): a place held aside to go in later (pushLayer) is a held place too
    uint32_t before = layers->count + layers->tailCount;
    pushLayer(ctx, layers, quad);
    if (layers->count + layers->tailCount > before && layers->heldCount < FRAME_MAX_LAYERS) {
        layers->held[layers->heldCount++] = quad;
    }
}

void xrLayerSwitchesSay(void) {
    static const char* const orderNames[] = { "as 1.3.1", "ahead of the hover layers" };
    const char* order = getenv("MLXR_POINTER_ORDER");
    LOGEV("beam streak switches: pointer %s (MLXR_POINTER_ORDER=%s: 1 ahead, 0 as 1.3.1)",
          orderNames[pointerOrder()], order ? order : "unset");
    static const char* const holdNames[] = { "off", "as 1.2.0", "5 cm across", "spread 2 cm apart" };
    const char* hold = getenv("MLXR_HOLD_PLACES");
    LOGEV("issue #5 switch: held places %s (MLXR_HOLD_PLACES=%s: 0 off, 1 as 1.2.0, 2 large, 3 spread)",
          holdNames[holdPlacesMode()], hold ? hold : "unset");
    static const char* const settleNames[] = { "off", "on", "on, the beam's own length left alone" };
    const char* settle = getenv("MLXR_QUAD_SETTLE");
    LOGEV("hover line switch: quad settle %s (MLXR_QUAD_SETTLE=%s: 0 off, 1 on, 2 not the beam's length)",
          settleNames[quadSettle()], settle ? settle : "unset");
}

// Native (issue #5): what the frames handed to xrEndFrame held since the last xrLayerStatsLine: the
// fewest and most layers, the held places' average and most, how many frames changed the count from
// the frame before, and how many had to drop a layer for the runtime's limit
static struct {
    uint32_t frames, least, most, heldSum, heldMost, changed, dropped, last, beamMoved;
    // Native (lane hover-line): the places that changed hands and were settled, the frames with a quad
    // held small, the frames the beam was held small and the frames it was drawn part length
    uint32_t settles, settleFrames, beamSmall, beamEased;
} layerStats;

static void countLayers(uint32_t wanted, uint32_t count, uint32_t held) {
    if (layerStats.frames == 0 || count < layerStats.least) layerStats.least = count;
    if (count > layerStats.most) layerStats.most = count;
    layerStats.heldSum += held;
    if (held > layerStats.heldMost) layerStats.heldMost = held;
    if (layerStats.frames > 0 && count != layerStats.last) layerStats.changed++;
    if (wanted > count) layerStats.dropped++;
    layerStats.last = count;
    layerStats.frames++;
}

void xrLayerStatsLine(char* buf, int len) {
    uint32_t n = layerStats.frames;
    snprintf(buf, (size_t)len, "layers %u to %u over %u frames, held places %.1f avg (max %u), count changed on %u, "
             "over the limit on %u, beam moved in the list on %u; settled %u quads over %u frames, the beam held small "
             "on %u and part length on %u", n ? layerStats.least : 0, layerStats.most, n,
             n ? (double)layerStats.heldSum / n : 0.0, layerStats.heldMost, layerStats.changed, layerStats.dropped,
             layerStats.beamMoved, layerStats.settles, layerStats.settleFrames, layerStats.beamSmall,
             layerStats.beamEased);
    uint32_t last = layerStats.last;
    memset(&layerStats, 0, sizeof(layerStats));
    layerStats.last = last;
}

// Native (lane beam-order): the beam's place in the list, frame to frame. A line on each frame the beam's
// place or the count changed (the beam's place old -> new, -1 for none, the count, the hover, whether the
// UI atlas was taken from its swapchain that frame), at most
// BEAM_PLACE_LINES a second, of which only BEAM_PLACE_COUNT_LINES for a count alone. The rest of the
// second goes into one line at its end, with the worst move of the beam among them written in full, so
// no frame that could have drawn the streak goes unsaid.
#define BEAM_PLACE_LINES 8
#define BEAM_PLACE_COUNT_LINES 2
typedef struct {
    int beam;
    uint32_t count;
    int hover, key;
} BeamPlace;

typedef struct {
    BeamPlace was, now;
    int atlas;
} BeamPlaceChange;

static struct {
    BeamPlace last;
    int lastValid;
    int64_t windowNs;
    int lines;
    uint32_t moreChanges, moreMoves, moreAtlas;
    int worstValid;
    BeamPlaceChange worst;
} beamPlace;

static void beamHoverName(char* buf, size_t len, const BeamPlace* p) {
    if (p->hover == HOVER_KBPANEL) {
        if (p->key >= 0) snprintf(buf, len, "%s (key %d)", xrHoverKindName(p->hover), p->key);
        else snprintf(buf, len, "%s (off the keys)", xrHoverKindName(p->hover));
    }
    else {
        snprintf(buf, len, "%s", xrHoverKindName(p->hover));
    }
}

static void beamPlaceLine(const char* lead, const BeamPlaceChange* c) {
    char was[64], now[64];
    beamHoverName(was, sizeof(was), &c->was);
    beamHoverName(now, sizeof(now), &c->now);
    LOGEV("beam place: %sbeam %d -> %d%s, layers %u -> %u, hover %s -> %s, atlas %s, pointer order %d", lead,
          c->was.beam, c->now.beam, c->was.beam >= 0 && c->now.beam >= 0 && c->was.beam != c->now.beam ? " (moved)" : "",
          c->was.count, c->now.count, was, now, c->atlas ? "re-acquired" : "not acquired", pointerOrder());
}

static int beamIndexIn(const FrameLayers* layers) {
    for (uint32_t i = 0; i < layers->count; i++) {
        if (layers->order[i] == (const XrCompositionLayerBaseHeader*)&layers->beam) {
            return (int)i;
        }
    }
    return -1;
}

static void beamPlaceSay(XrCtx* ctx, const FrameLayers* layers, int64_t now) {
    if (beamPlace.moreChanges > 0 && now - beamPlace.windowNs >= 1000000000LL) {
        char lead[160];
        snprintf(lead, sizeof(lead), "%u more changes in the last second not written, %u of them moved the beam, %u "
                 "with the atlas re-acquired; the worst: ", beamPlace.moreChanges, beamPlace.moreMoves,
                 beamPlace.moreAtlas);
        if (beamPlace.worstValid) {
            beamPlaceLine(lead, &beamPlace.worst);
        }
        else {
            LOGEV("beam place: %u more changes in the last second not written, none moved the beam (%u with the "
                  "atlas re-acquired)", beamPlace.moreChanges, beamPlace.moreAtlas);
        }
        beamPlace.moreChanges = beamPlace.moreMoves = beamPlace.moreAtlas = 0;
        beamPlace.worstValid = 0;
    }
    BeamPlaceChange c;
    c.now.beam = beamIndexIn(layers);
    c.now.count = layers->count;
    c.now.hover = ctx->hoverKind;
    c.now.key = ctx->kbHoverKey;
    c.atlas = ctx->atlasAcquiredNow;
    c.was = beamPlace.last;
    int valid = beamPlace.lastValid;
    beamPlace.last = c.now;
    beamPlace.lastValid = 1;
    if (!valid || (c.now.beam == c.was.beam && c.now.count == c.was.count)) {
        return;
    }
    int moved = c.was.beam >= 0 && c.now.beam >= 0 && c.was.beam != c.now.beam;
    if (moved) {
        layerStats.beamMoved++;
    }
    if (now - beamPlace.windowNs >= 1000000000LL) {
        beamPlace.windowNs = now;
        beamPlace.lines = 0;
    }
    int budget = c.now.beam != c.was.beam ? BEAM_PLACE_LINES : BEAM_PLACE_COUNT_LINES;
    if (beamPlace.lines < budget) {
        beamPlace.lines++;
        beamPlaceLine("", &c);
        return;
    }
    beamPlace.moreChanges++;
    beamPlace.moreAtlas += c.atlas ? 1u : 0u;
    if (moved) {
        beamPlace.moreMoves++;
        int step = abs(c.now.beam - c.was.beam);
        int worstStep = beamPlace.worstValid ? abs(beamPlace.worst.now.beam - beamPlace.worst.was.beam) : -1;
        if (step > worstStep || (step == worstStep && c.atlas && !beamPlace.worst.atlas)) {
            beamPlace.worst = c;
            beamPlace.worstValid = 1;
        }
    }
}

// Compositor sharpening and supersampling. SteamVR offers neither layer
// setting, so this only says what is asked for; the sharpening is done in
// the warp pass instead (xr_session.c).
static void setLayerSettings(XrCtx* ctx, FrameLayers* layers) {
    (void)layers;
    int logged = ctx->sharpenMode * 3 + ctx->supersampleMode + 1;
    if (logged != ctx->layerFlagsLogged) {
        ctx->layerFlagsLogged = logged;
        LOGEV("layer flags: sharpen %d supersample %d%s", ctx->sharpenMode,
              ctx->supersampleMode, ctx->layerSettingsSupported ? ""
                      : " (no layer settings on this runtime: sharpening in the warp pass, supersampling by the "
                        "app's own pass when the picture is minified)");
    }
}

// A transparent projection layer for passthrough, filled once when it is
// made (the fork's: SteamVR on the Steam Frame leaves the background opaque
// without one)
#define PASSTHROUGH_TEX 16

int xrBackdropColor(XrCtx* ctx, int passthroughNow, float out[4]) {
    int mode = BACKDROP_NONE;
    if (passthroughNow) {
        mode = BACKDROP_PASSTHROUGH;
    }
    else if (!ctx->passthrough && roomEffective(ctx) <= 0) {
        mode = BACKDROP_VOID;
    }
    return backdropFor(mode, ctx->bgDim, ctx->voidColor, out);
}

// Native (lane wave3-visual): the same layer also holds the Room tab's
// Background dim over the cameras (black at the dim's share of alpha) and the
// void's colour; `want` is that colour, and the swapchain's newest image is
// cleared to it when it changes
static void addPassthroughLayer(XrCtx* ctx, FrameLayers* layers, const float want[4]) {
    // Native: the picture's own transparent projection layer stands in for it
    // (one projection layer a frame, xrWorldPlanLayers)
    if (ctx->passthroughFailed || ctx->passthroughInPicture) {
        return;
    }
    memcpy(ctx->backdropWant, want, sizeof(ctx->backdropWant));
    int made = ctx->passthroughSwapchain != XR_NULL_HANDLE;
    if ((!made || !ctx->backdropDrawnValid || memcmp(ctx->backdropDrawn, want, sizeof(ctx->backdropDrawn)) != 0)
            && (ctx->ensurePassthrough == NULL || !ctx->ensurePassthrough(ctx, PASSTHROUGH_TEX))
            && !made) {
        // Making the layer failed; failing to change its colour keeps the old one
        ctx->passthroughFailed = 1;
        return;
    }

    XrViewLocateInfo locateInfo = { XR_TYPE_VIEW_LOCATE_INFO };
    locateInfo.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    locateInfo.displayTime = ctx->predictedDisplayTime;
    locateInfo.space = ctx->localSpace;
    XrViewState state = { XR_TYPE_VIEW_STATE };
    XrView views[ROOM_EYES] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
    uint32_t count = 0;
    if (XR_FAILED(xrLocateViews(ctx->session, &locateInfo, &state, ROOM_EYES, &count, views))
            || count < ROOM_EYES) {
        return;
    }

    XrCompositionLayerProjection* layer = &layers->passthrough;
    memset(layer, 0, sizeof(*layer));
    memset(layers->passthroughViews, 0, sizeof(layers->passthroughViews));
    layer->type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    layer->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    layer->space = ctx->localSpace;
    layer->viewCount = ROOM_EYES;
    layer->views = layers->passthroughViews;
    for (int eye = 0; eye < ROOM_EYES; eye++) {
        XrCompositionLayerProjectionView* projView = &layers->passthroughViews[eye];
        projView->type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        projView->pose = views[eye].pose;
        projView->fov = views[eye].fov;
        projView->subImage.swapchain = ctx->passthroughSwapchain;
        projView->subImage.imageRect.extent.width = PASSTHROUGH_TEX;
        projView->subImage.imageRect.extent.height = PASSTHROUGH_TEX;
    }
    pushLayer(ctx, layers, layer);
}

// Native (lane pass-160): the passthrough window's own layer, in place of that one: the void with a hole in it,
// the glow and the controller models (renderControllerModels)
static void addPassWinLayer(XrCtx* ctx, FrameLayers* layers) {
    XrCompositionLayerProjection* layer = &layers->passWin;
    memset(layer, 0, sizeof(*layer));
    layer->type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    layer->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    layer->space = ctx->localSpace;
    layer->viewCount = ROOM_EYES;
    layer->views = layers->passWinViews;
    for (int eye = 0; eye < ROOM_EYES; eye++) {
        xrProjectionEye(&layers->passWinViews[eye], &ctx->modelViews[eye], ctx->modelSwapchain[eye],
                        ctx->passWinDrawWidth, ctx->passWinDrawHeight);
    }
    pushLayer(ctx, layers, layer);
}

// Whether the layer that has the window in it goes up in this frame
static int passWinUp(const XrCtx* ctx, const FrameLayers* layers, const XrFrameIn* in) {
    const void* host = ctx->passWinHost == PASSWIN_HOST_PICTURE ? (const void*)in->curved
                     : ctx->passWinHost == PASSWIN_HOST_ROOM ? (const void*)&layers->room
                     : ctx->passWinHost == PASSWIN_HOST_BACKDROP ? (const void*)&layers->passWin : NULL;
    if (host == NULL || ctx->passthrough || !(ctx->passWinDrawn & (1 << ctx->passWinHost))) {
        return 0;
    }
    for (uint32_t i = 0; i < layers->count; i++) {
        if (layers->order[i] == host) return 1;
    }
    return 0;
}

// Native (lane eye-swapchains): one view of a projection layer, the whole
// image of that eye's own swapchain
void xrProjectionEye(XrCompositionLayerProjectionView* out, const XrView* view, XrSwapchain chain, int eyeW,
                     int eyeH) {
    memset(out, 0, sizeof(*out));
    out->type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
    out->pose = view->pose;
    out->fov = view->fov;
    out->subImage.swapchain = chain;
    out->subImage.imageRect.offset.x = 0;
    out->subImage.imageRect.offset.y = 0;
    out->subImage.imageRect.extent.width = eyeW;
    out->subImage.imageRect.extent.height = eyeH;
    out->subImage.imageArrayIndex = 0;
}

int xrProjectionEyesOwn(const XrCompositionLayerProjection* layer) {
    if (layer == NULL || layer->viewCount != ROOM_EYES || layer->views == NULL) {
        return 0;
    }
    const XrCompositionLayerProjectionView* v = layer->views;
    for (int e = 0; e < ROOM_EYES; e++) {
        const XrRect2Di* r = &v[e].subImage.imageRect;
        if (v[e].subImage.swapchain == XR_NULL_HANDLE || r->offset.x + r->extent.width > STEAMVR_TEXTURE_MAX
                || r->offset.y + r->extent.height > STEAMVR_TEXTURE_MAX) {
            return 0;
        }
    }
    return v[0].subImage.swapchain != v[1].subImage.swapchain;
}

// The 3d room, drawn per eye into the one projection layer
static void addRoomLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    // The environment, when it is a room. Passthrough wants the real room
    // instead, so the two never go up together.
    // Native: not while it is drawn into the picture's layer (one projection
    // layer a frame, xrWorldPlanLayers)
    if (view->roomOn && ctx->roomRendered && ctx->roomViewsValid && !ctx->passthrough && !ctx->roomInPicture
            && ctx->roomSwapchain[0] != XR_NULL_HANDLE && ctx->roomSwapchain[1] != XR_NULL_HANDLE) {
        XrCompositionLayerProjection* room = &layers->room;
        memset(room, 0, sizeof(*room));
        room->type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
        // Native (lane pass-160): opaque, but for the passthrough window
        room->layerFlags = ctx->passWinDrawn & (1 << PASSWIN_HOST_ROOM)
                ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0;
        // World locked, even when the screen is head locked, or the room would
        // swing about with the viewer
        room->space = ctx->localSpace;
        room->viewCount = ROOM_EYES;
        room->views = layers->roomViews;
        for (int eye = 0; eye < ROOM_EYES; eye++) {
            // The poses the image was actually drawn from, so the compositor
            // reprojects it rather than being told a pose it does not match.
            // Native (lane eye-swapchains): each eye its own swapchain.
            xrProjectionEye(&layers->roomViews[eye], &ctx->roomViews[eye], ctx->roomSwapchain[eye],
                            ctx->roomDrawWidth, ctx->roomDrawHeight);
        }
        pushLayer(ctx, layers, room);
    }
}

// The ambilight glow behind the picture, as large as its image was drawn for.
static void addGlowLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    // The glow, over the environment and under the picture. Deliberately not
    // sharpened: being soft is the whole of the effect. Native: a curved
    // picture's glow is drawn into the curved picture's own projection layer
    // (there are no cylinder layers), so only the flat glow is a layer here.
    // Native: inside the picture's projection layer when it has one (curved, or flat in 3D)
    (void)view;
    if (!xrWorldGlowShown(ctx) || xrPictureProjected(ctx) || !xrGlowForQuad(ctx) || ctx->glowSwapchain == XR_NULL_HANDLE
            || !ctx->glowSwapchainFilled) {
        return;
    }
    // Level with the picture: the layer order is what keeps it under it
    quadLayerRect(&layers->glow, NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT, ctx->glowSwapchain, 0,
                  0, GLOW_TEX, GLOW_TEX, view->space, view->screenPose,
                  view->screenWidth * ctx->glowDrawnShape.scaleX, view->screenHeight * ctx->glowDrawnShape.scaleY);
    pushLayer(ctx, layers, &layers->glow);
}

// The controller models' own projection layer, alpha blended over everything
// before it: a controller is nearer than the picture and the panels, so it is
// drawn over them wherever the two cross. World locked, with the poses its
// image was drawn from.
static void addModelLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    // Native: not while they are drawn into the picture's or the room's layer
    // Native (1.3.4): passthrough has them only after its sheet's I Understand
    if (xrPassthroughHidesModels(ctx) || ctx->modelSwapchain[0] == XR_NULL_HANDLE
            || ctx->modelSwapchain[1] == XR_NULL_HANDLE || ctx->modelsInPicture || ctx->modelsInRoom
            || ctx->passWinHost == PASSWIN_HOST_BACKDROP) {
        return;
    }
    if (!ctx->modelsShowing || !ctx->modelRendered) {
        // Native (lane beam-streak): a controller put down or picked up moves no layer behind it
        holdPlace(ctx, layers, &layers->modelsHeld, view->space, view->screenPose);
        return;
    }
    XrCompositionLayerProjection* models = &layers->models;
    memset(models, 0, sizeof(*models));
    models->type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    models->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    models->space = ctx->localSpace;
    models->viewCount = ROOM_EYES;
    models->views = layers->modelViews;
    for (int eye = 0; eye < ROOM_EYES; eye++) {
        // Native (lane eye-swapchains): each eye its own swapchain
        xrProjectionEye(&layers->modelViews[eye], &ctx->modelViews[eye], ctx->modelSwapchain[eye],
                        ctx->modelEyeWidth, ctx->modelEyeHeight);
    }
    pushLayer(ctx, layers, models);
}

// Native (lane screens-160): a split's screens, back to front, each a quad on its own columns of the picture the
// swapchain has anyway (after the crop), or of the supersampled one. Every one every frame, so the count holds.
static void addSplitLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers, const XrFrameIn* in) {
    int count = splitCount(ctx->split.live);
    int own = in->picture != XR_NULL_HANDLE && in->pictureW > 0;
    for (int k = 0; k < count; k++) {
        // Native (lane looks-160): opaque, but for an image drawn with each screen's corners rounded
        XrCompositionLayerFlags cut = ctx->pictureFaded ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0;
        int i = ctx->split.order[k], x, w;
        splitRegion(ctx->split.live, i, ctx->videoWidth, &x, &w);
        int y = ctx->cropY, h = ctx->videoHeight;
        if (own) {
            // The same cuts on the smaller image, so two screens share an edge there too
            int to = (int)(((int64_t)(x + w) * in->pictureW + ctx->videoWidth / 2) / ctx->videoWidth);
            x = (int)(((int64_t)x * in->pictureW + ctx->videoWidth / 2) / ctx->videoWidth);
            w = to - x;
            y = 0;
            h = in->pictureH;
        }
        else if (ctx->swapchain == XR_NULL_HANDLE) {
            return;   // no picture in it yet (addVideoLayers)
        }
        else {
            x += ctx->cropX;
        }
        SplitPlace at;
        xrSplitPlace(ctx, i, &at);
        quadLayerRect(&layers->video[k], NULL, cut, own ? in->picture : ctx->swapchain, x, y, w, h, view->space, at.pose,
                      at.width, at.height);
        pushLayer(ctx, layers, &layers->video[k]);
    }
}

// The picture, one layer per eye. With the 3D off the left half alone,
// flat, to both eyes. On a curve the host's
// projection layer stands in for upstream's cylinder. Native (lane
// eye-swapchains): on SteamVR the picture in 3D is always the host's
// projection layer (an image per eye there, no seam), so the double wide quads
// below, with their eye swap and seam inset, are upstream's path for a runtime
// that shows one-eye quads; the Frame never takes it. With the 3D off its
// chain is one picture wide (xrChainWhole): one quad, no seam.
static void addVideoLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers,
                           const XrFrameIn* in) {
    if (ctx->split.live && !xrPictureProjected(ctx)) {
        addSplitLayers(ctx, view, layers, in);
        return;
    }
    // Native (lane splitcurve-160): the split went since its screens were drawn for this frame (xrBuildLayers); the
    // quad's own image may never have had a picture
    if (view->splitGone && in->curved != NULL) {
        pushLayer(ctx, layers, in->curved);
        return;
    }
    // Native: also flat in 3D (SteamVR shows no quad seen by one eye only). Not in the frame a flat split went: that
    // drew no projection layer, and the quad has the picture the split's had
    if (xrPictureProjected(ctx) && view->splitGone != SPLIT_GONE_FLAT) {
        if (in->curved != NULL) {
            pushLayer(ctx, layers, in->curved);
        }
        return;
    }
    // Native (lane picture-160): opaque, but for an image drawn with its edges faded
    XrCompositionLayerFlags faded = ctx->pictureFaded ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0;
    // M5: the supersampled picture (flat, mono), the same quad from a smaller
    // image the app filtered
    if (in->picture != XR_NULL_HANDLE && ctx->drawnEyes != 2) {
        XrCompositionLayerQuad* quad = &layers->video[0];
        quadLayerRect(quad, NULL, faded, in->picture, 0, 0, in->pictureW, in->pictureH, view->space, view->screenPose,
                      view->screenWidth, view->screenHeight);
        pushLayer(ctx, layers, quad);
        return;
    }
    // Native: the last picture went into the 3D's own images and none was at hand to draw again: nothing until the next
    if (ctx->swapchain == XR_NULL_HANDLE) {
        return;
    }
    // One eye's half for both without the projection layer: SteamVR shows no quad seen by one eye only. Nor two from a
    // chain one picture wide, in the frames drawnEyes is still the 3D's
    int whole = xrChainWhole(ctx);
    int viewCount = view->stereo && ctx->drawnEyes == 2 && ctx->cylinderSupported && !whole ? 2 : 1;
    for (int eye = 0; eye < viewCount; eye++) {
        XrSwapchainSubImage subImage;
        subImage.swapchain = ctx->swapchain;
        int half = viewCount == 2 ? sbsEyeHalf(eye, view->eyeSwap) : eye;
        // Native (lane picture-160): the crop's part of the picture
        int fullW, fullH;
        xrPictureFull(ctx, &fullW, &fullH);
        int x = (view->stereo ? half * fullW : 0) + ctx->cropX;
        int w = ctx->videoWidth;
        if (view->stereo && !whole && ctx->seamInset && w > 2 * SEAM_INSET_TEXELS) {
            x += SEAM_INSET_TEXELS;
            w -= 2 * SEAM_INSET_TEXELS;
        }
        subImage.imageRect.offset.x = x;
        subImage.imageRect.offset.y = ctx->cropY;
        subImage.imageRect.extent.width = w;
        subImage.imageRect.extent.height = ctx->videoHeight;
        subImage.imageArrayIndex = 0;

        XrEyeVisibility visibility = viewCount == 1 ? XR_EYE_VISIBILITY_BOTH :
                (eye == 0 ? XR_EYE_VISIBILITY_LEFT : XR_EYE_VISIBILITY_RIGHT);
        XrCompositionLayerQuad* quad = &layers->video[eye];
        quadLayerRect(quad, NULL, faded, ctx->swapchain, 0, 0, ctx->videoWidth, ctx->videoHeight,
                      view->space, view->screenPose, view->screenWidth, view->screenHeight);
        quad->eyeVisibility = visibility;
        quad->subImage = subImage;
        pushLayer(ctx, layers, quad);
    }
}

// Native: the launcher's list in the picture's place, as large as fits it
static void addLauncherLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    if (ctx->launcher == LAUNCHER_NONE) {
        return;
    }
    float pictureAspect = view->screenWidth / view->screenHeight;
    float listAspect = ctx->launcherAspect > 0.0f ? ctx->launcherAspect : 1.6f;
    float w = view->screenWidth, h = view->screenHeight;
    if (listAspect < pictureAspect) {
        w = h * listAspect;
    }
    else {
        h = w / listAspect;
    }
    atlasQuad(ctx, &layers->launcher, NULL,
              ctx->launcher == LAUNCHER_PCS ? UI_PANEL_PC_LIST : UI_PANEL_APP_LIST, view->space,
              view->screenPose, w, h);
    pushLayer(ctx, layers, &layers->launcher);
}

// The stats window: in the corner of the picture until a grip has moved it
// (statsPlace). Native: it shows just the part of its slot the lines used.
static void addOverlayLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    (void)view;
    if (statsShown(ctx)) {
        statsPlace(ctx);
        UiRectPx r = xrAtlasRect(ATLAS_OVERLAY);
        quadLayerRect(&layers->overlay, NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                      xrAtlasSwapchain(ctx), r.x, r.y, ctx->overlayW, ctx->overlayH, view->space,
                      ctx->statsPose, ctx->statsW, ctx->statsH);
        pushLayer(ctx, layers, &layers->overlay);
    }
}

// Native (lane stats-view): the stats on the wrists, the last layers of all: their coming and going moves no
// other quad's place in the list (the left one's only the right one's, of the same picture and size), and they
// are drawn over the controllers they stand on
static void addWristStatsLayers(XrCtx* ctx, FrameLayers* layers) {
    for (int h = 0; h < HAND_COUNT; h++) {
        if (!statsWristUp(ctx, h)) {
            continue;
        }
        UiRectPx r = xrAtlasRect(ATLAS_OVERLAY);
        quadLayerRect(&layers->wristStats[h], NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                      xrAtlasSwapchain(ctx), r.x, r.y, ctx->overlayW, ctx->overlayH, ctx->localSpace,
                      ctx->statsWrist[h].pose, STATS_WRIST_W,
                      STATS_WRIST_W * (float)ctx->overlayH / (float)ctx->overlayW);
        pushLayer(ctx, layers, &layers->wristStats[h]);
    }
}

// Native (lane wristglance-160): the glance, over everything like the stats on a wrist, once its picture is in
static void addWristGlanceLayer(XrCtx* ctx, FrameLayers* layers) {
    if (!xrWristGlanceUp(ctx) || !ctx->glanceDrawn) {
        return;
    }
    atlasQuad(ctx, &layers->wristGlance, NULL, UI_PANEL_CLOCK, ctx->localSpace, ctx->glance[ctx->glanceHand].pose,
              WRIST_GLANCE_W, WRIST_GLANCE_W * (float)COG_CLOCK_TEX_H / (float)COG_CLOCK_TEX_W);
    pushLayer(ctx, layers, &layers->wristGlance);
}

// Whether a handle is reached from behind its panel: judged from where the ray
// on it starts, as hoverSource judges the hover (screenProjectTwoSided), so a
// controller held behind a panel the head is in front of (or the other way
// round) gets the pill on the side its ray meets; the head's side while no
// ray is drawn
static int viewerBehindPose(const XrCtx* ctx, XrPosef pose) {
    XrVector3f from = ctx->beamVisible ? ctx->beamStart : ctx->headPos;
    Vec3 zAxis = { 0.0f, 0.0f, 1.0f };
    Vec3 fwd = quatRotate(pose.orientation, zAxis);
    Vec3 toViewer = { from.x - pose.position.x,
                      from.y - pose.position.y,
                      from.z - pose.position.z };
    return vecDot(toViewer, fwd) < 0.0f;
}

// The move bar or the resize corner, whichever the ray is over
static void addHandleLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    int isBar = view->barArea && !view->roomOn;
    int isCorner = !view->barArea && ctx->hoverKind == HOVER_CORNER && cornerSide(ctx) > 0.0f;
    if (ctx->handleArtReady && (isBar || isCorner)) {
        Vec3 local;
        float sizeW, sizeH;
        float roll = 0.0f;
        int fromBack = isBar && !view->headLocked && viewerBehindPose(ctx, view->screenPose);

        if (isBar) {
            sizeW = view->bar.width * BAR_WIDTH_FRAC;
            sizeH = view->bar.width * BAR_HEIGHT_FRAC;
            local.x = 0.0f;
            local.y = -(view->bar.height * 0.5f + view->bar.width * BAR_DROP_FRAC);
        }
        else {
            sizeW = sizeH = cornerSide(ctx);
            int right = ctx->hoverCorner == 1 || ctx->hoverCorner == 3;
            int bottom = ctx->hoverCorner >= 2;
            // Half a bracket outside the corner in both axes, so its inner
            // tip touches the corner and none of it covers the picture
            float in = 2.0f * cornerIn(ctx, view->screenWidth, view->screenHeight, sizeW);   // native (lane looks-160)
            local.x = (right ? 0.5f : -0.5f) * (view->screenWidth + sizeW - in);
            local.y = (bottom ? -0.5f : 0.5f) * (view->screenHeight + sizeH - in);
            // The art is a top left bracket, so the other three are the
            // same picture rolled about the screen normal
            if (ctx->hoverCorner == 1) roll = -1.5707963f;
            else if (ctx->hoverCorner == 2) roll = 1.5707963f;
            else if (ctx->hoverCorner == 3) roll = 3.1415927f;
        }
        local.z = fromBack ? -0.005f : 0.005f;
        float yaw = 0.0f;
        curveLocal(&local, ctx->screenRadius, view->screenCurved, &yaw);
        if (fromBack) {
            yaw += (float)M_PI;
        }

        XrQuaternionf rollQ = { 0.0f, 0.0f, sinf(roll * 0.5f), cosf(roll * 0.5f) };
        Vec3 yawAxis = { 0.0f, 1.0f, 0.0f };
        XrQuaternionf turnQ = quatMul(axisAngleQuat(yawAxis, yaw), rollQ);

        atlasQuad(ctx, &layers->handle, NULL, isBar ? ATLAS_HANDLE : ATLAS_CORNER, view->space,
                  poseOffset(view->screenPose, local), sizeW, sizeH);
        layers->handle.pose.orientation = quatNorm(quatMul(view->screenPose.orientation, turnQ));
        pushLayer(ctx, layers, &layers->handle);
    }
    else if (ctx->handleArtReady) {
        // Native (lane beam-streak): off the bar and the corners its place is held
        holdPlace(ctx, layers, &layers->handle, view->space, view->screenPose);
    }
}

// Where the bar's row hangs, said when it moves by a centimetre or more
static void logBarPlacement(XrCtx* ctx, const BarFrame* frame) {
    if (ctx->grabMode != GRAB_NONE || ctx->cogDragSlider >= 0) {
        return;
    }
    Vec3 edgeLocal = { 0.0f, -frame->height * 0.5f, 0.0f };
    Vec3 barLocal = { 0.0f, -(frame->height * 0.5f + frame->width * BAR_DROP_FRAC), 0.0f };
    XrPosef edge = poseOffset(frame->pose, edgeLocal);
    XrPosef bar = poseOffset(frame->pose, barLocal);
    Vec3 e = { edge.position.x, edge.position.y, edge.position.z };
    Vec3 b = { bar.position.x, bar.position.y, bar.position.z };
    Vec3 moved = vecSub(e, ctx->barSaidEdge);
    if (fabsf(frame->width - ctx->barSaidWidth) < 0.01f && vecDot(moved, moved) < 1e-4f) {
        return;
    }
    ctx->barSaidWidth = frame->width;
    ctx->barSaidEdge = e;
    LOGI("bar row: picture's bottom edge at %.2f %.2f %.2f, %.2f m off; bar at %.2f %.2f %.2f, "
         "%.2f m off, %.2f m wide, buttons %.3f m, %s",
         e.x, e.y, e.z, sqrtf(vecDot(e, e)), b.x, b.y, b.z, sqrtf(vecDot(b, b)),
         frame->width * BAR_WIDTH_FRAC, frame->width * COG_BUTTON_FRAC,
         roomEffective(ctx) > 0 ? "a room's picture at the stand in's size"
                                : frame->curved ? "on the curved picture" : "on the picture");
}

// One of the buttons beside the move bar, in its place in the bar's row,
// showing its face's cell of the buttons' strip (a slot of the atlas)
static void addBarButton(XrCtx* ctx, const FrameView* view, FrameLayers* layers,
                         XrCompositionLayerQuad* quad, int cell, int slot, int hot,
                         const void* next) {
    const BarFrame* frame = &view->bar;
    Vec3 local;
    float side;
    barSlotPlacement(slot, frame->width, frame->height, &local, &side);
    float yaw = 0.0f;
    curveLocal(&local, frame->radius, frame->curved, &yaw);
    // Grows a little when the ray is on it, which is the only feedback
    // a quad layer can give without a second texture
    float scale = hot ? 1.18f : 1.0f;
    int cellX, cellY;
    buttonCellOrigin(cell, &cellX, &cellY);
    UiRectPx strip = xrAtlasRect(UI_PANEL_BUTTON_ATLAS);
    quadLayerRect(quad, next, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                  xrAtlasSwapchain(ctx), strip.x + cellX, strip.y + cellY, BUTTON_TEX, BUTTON_TEX,
                  view->space, poseOffset(frame->pose, local), side * scale, side * scale);
    if (yaw != 0.0f) {
        Vec3 up = { 0.0f, 1.0f, 0.0f };
        quad->pose.orientation = quatNorm(quatMul(frame->pose.orientation,
                                                  axisAngleQuat(up, yaw)));
    }
    pushLayer(ctx, layers, quad);
}

// Native (lane beam-streak): a bar button when it is shown, else its place held while the bar's row
// could come up under the ray (barSlots)
static void barButtonOrPlace(XrCtx* ctx, const FrameView* view, FrameLayers* layers,
                             XrCompositionLayerQuad* quad, int shown, int cell, int slot, int hot,
                             const void* next) {
    if (shown) {
        addBarButton(ctx, view, layers, quad, cell, slot, hot, next);
    }
    else if (view->barSlots) {
        holdPlace(ctx, layers, quad, view->space, view->bar.pose);
    }
}

static int panelButton(XrCtx* ctx, const FrameView* view, FrameLayers* layers, int panel,
                       int open, const void** next) {
    float level = ctx->panelFades[panel].level;
    *next = NULL;
    if (view->barArea || open) {
        return 1;
    }
    if (level > 0.0f) {
        *next = fadeNext(ctx, layers, panel, 0, level);
        return 1;
    }
    return 0;
}

// Native (lane beam-order): which of the bar's buttons a call adds. With a panel open or fading (no bar
// area, no held places) only that panel's button shows, and it stays ahead of the pointer and under the
// panels as in 1.3.1 (BAR_PASS_PANEL); the rest come with the hover and go in after the pointer
// (BAR_PASS_HOVER, from addHoverLayers). BAR_PASS_ALL is 1.3.1's one call.
#define BAR_PASS_ALL 0
#define BAR_PASS_PANEL 1
#define BAR_PASS_HOVER 2

// The environment, settings, keyboard and exit buttons beside the move bar,
// and the switches further out
static void addBarButtonLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers, int pass) {
    int panelPass = !view->barArea && !view->barSlots;
    if ((pass == BAR_PASS_PANEL && !panelPass) || (pass == BAR_PASS_HOVER && panelPass)) {
        return;
    }
    // Native (lane beam-streak): each button that is ready keeps its place in the list while the
    // bar's row is down (barButtonOrPlace), so the ray going onto the bar and off it moves no layer
    const void* next = NULL;
    if (ctx->envButtonReady) {
        int shown = panelButton(ctx, view, layers, FADE_PICKER, ctx->pickerOpen, &next);
        barButtonOrPlace(ctx, view, layers, &layers->envButton, shown, BTN_CELL_ENV, BAR_SLOT_ENV,
                         ctx->envButtonHot, next);
    }
    int kofi = ctx->kofiOpen || ctx->panelFades[FADE_KOFI].level > 0.0f;
    if (ctx->cogButtonReady) {
        int shown = panelButton(ctx, view, layers, kofi ? FADE_KOFI : FADE_COG,
                                ctx->cogOpen || ctx->kofiOpen, &next);
        barButtonOrPlace(ctx, view, layers, &layers->cogButton, shown, BTN_CELL_COG, BAR_SLOT_COG,
                         ctx->cogButtonHot || ctx->cogOpen || ctx->kofiOpen, next);
    }
    if (ctx->kbButtonReady) {
        barButtonOrPlace(ctx, view, layers, &layers->kbButton, view->barArea, BTN_CELL_KB, BAR_SLOT_KB,
                         ctx->kbButtonHot, NULL);
    }
    if (ctx->exitButtonReady) {
        int shown = panelButton(ctx, view, layers, FADE_EXIT, ctx->exitConfirmOpen, &next);
        barButtonOrPlace(ctx, view, layers, &layers->exitButton, shown, BTN_CELL_EXIT, BAR_SLOT_EXIT,
                         ctx->exitButtonHot || ctx->exitConfirmOpen, next);
    }
    if (ctx->padButtonReady) {
        barButtonOrPlace(ctx, view, layers, &layers->padButton, view->barArea,
                         BTN_CELL_PAD + (ctx->padMode ? 1 : 0), BAR_SLOT_PAD, ctx->padButtonHot, NULL);
    }
    if (ctx->aimButtonReady && headAimCanAct(ctx)) {
        barButtonOrPlace(ctx, view, layers, &layers->aimButton, view->barArea,
                         BTN_CELL_AIM + (headAimSwitchOn(ctx->headAimSetting, ctx->headAimFlipped) ? 1 : 0),
                         BAR_SLOT_AIM, ctx->aimButtonHot, NULL);
    }
    if (ctx->rayButtonReady) {
        barButtonOrPlace(ctx, view, layers, &layers->rayButton, view->barArea,
                         BTN_CELL_RAY + (raySwitchOn(ctx->raySetting, ctx->rayFlipped) ? 1 : 0),
                         BAR_SLOT_RAY, ctx->rayButtonHot, NULL);
    }
    if (ctx->stereoButtonReady) {
        int shown = panelButton(ctx, view, layers, FADE_STEREO, ctx->stereoPickOpen, &next);
        barButtonOrPlace(ctx, view, layers, &layers->stereoButton, shown,
                         barStereoCell(ctx->stereoSource, ctx->stereoLive), BAR_SLOT_STEREO,
                         ctx->stereoButtonHot || ctx->stereoPickOpen, next);
    }
    // Native (lane wave2-bind-wire): the Host sheet's, from the same strip
    // the keyboard's face comes from
    if (ctx->kbButtonReady) {
        int shown = panelButton(ctx, view, layers, FADE_HOST, ctx->hostOpen, &next);
        barButtonOrPlace(ctx, view, layers, &layers->hostButton, shown, BTN_CELL_HOST, BAR_SLOT_HOST,
                         ctx->hostButtonHot || ctx->hostOpen || keysFloatShown(ctx), next);
    }
    // Native (lane bar-glare): Bring here, in head aim's place, only while it
    // can act. Lit by the ray being on it; it has no state to show.
    if (ctx->kbButtonReady && xrBringHereCanAct(ctx)) {
        barButtonOrPlace(ctx, view, layers, &layers->hereButton, view->barArea, BTN_CELL_HERE,
                         BAR_SLOT_HERE, ctx->hoverKind == HOVER_HEREBUTTON, NULL);
    }
}

// The prompt the exit button opens, on the pose frozen when it opened; the
// hovered button is drawn into it (lane U), as upstream's three sheets were
static void addExitPromptLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_EXIT].level;
    if (level > 0.0f) {
        atlasQuad(ctx, &layers->exitPrompt, fadeNext(ctx, layers, FADE_EXIT, 1, level),
                  UI_PANEL_EXIT, view->space, ctx->exitPose, ctx->exitW, ctx->exitH);
        pushLayer(ctx, layers, &layers->exitPrompt);
    }
}

// Native: the 3D button's menu, the same way
static void addStereoPickLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_STEREO].level;
    if (level > 0.0f) {
        atlasQuad(ctx, &layers->stereoPick, fadeNext(ctx, layers, FADE_STEREO, 1, level),
                  UI_PANEL_STEREO_PICK, view->space, ctx->stereoPickPose, ctx->stereoPickW, ctx->stereoPickH);
        pushLayer(ctx, layers, &layers->stereoPick);
    }
}

static void addReportLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_REPORT].level;
    if (level > 0.0f && ctx->reportReady) {
        atlasQuad(ctx, &layers->report, fadeNext(ctx, layers, FADE_REPORT, 1, level),
                  UI_PANEL_REPORT, view->space, ctx->reportPose, ctx->reportW, ctx->reportH);
        pushLayer(ctx, layers, &layers->report);
    }
}

// An outline ring over part of a sheet (upstream's hover marks)
static void addRing(XrCtx* ctx, FrameLayers* layers, XrCompositionLayerQuad* mark, XrSpace space,
                    XrPosef sheetPose, float sheetW, float sheetH, float l, float t, float r,
                    float b, float scaleW, float scaleH) {
    Vec3 local;
    local.x = ((l + r) * 0.5f - 0.5f) * sheetW;
    local.y = (0.5f - (t + b) * 0.5f) * sheetH;
    local.z = 0.004f;
    atlasQuad(ctx, mark, NULL, ATLAS_OUTLINE, space, poseOffset(sheetPose, local),
              (r - l) * sheetW * scaleW, (b - t) * sheetH * scaleH);
    pushLayer(ctx, layers, mark);
}

static void addHandHintLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_HINT].level;
    if (level <= 0.0f || !ctx->hintReady) {
        return;
    }
    atlasQuad(ctx, &layers->hint, fadeNext(ctx, layers, FADE_HINT, 1, level), UI_PANEL_HINT,
              view->space, ctx->hintPose, ctx->hintW, ctx->hintH);
    pushLayer(ctx, layers, &layers->hint);
}

// The ring on the hand hint's button under the ray. Native (lane beam-order): split from
// addHandHintLayers, so it can go in after the pointer (addHoverLayers)
static void addHintRing(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    if (ctx->panelFades[FADE_HINT].level <= 0.0f || !ctx->hintReady) {
        return;
    }
    int zone = ctx->hintHoverZone;
    if (!ctx->hintOpen || !ctx->outlineReady) {
        return;
    }
    if (zone == HINT_ZONE_NONE) {
        // Native (lane beam-streak): the ring's place held off its buttons
        holdPlace(ctx, layers, &layers->cogMark[COG_OPTION_COUNT], view->space, ctx->hintPose);
        return;
    }
    float l = zone == HINT_ZONE_OK ? HINT_OK_L : HINT_NEVER_L;
    float r = zone == HINT_ZONE_OK ? HINT_OK_R : HINT_NEVER_R;
    addRing(ctx, layers, &layers->cogMark[COG_OPTION_COUNT], view->space, ctx->hintPose, ctx->hintW,
            ctx->hintH, l, HINT_BTN_T, r, HINT_BTN_B, 1.04f, 1.12f);
}

static void addKofiLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_KOFI].level;
    if (level <= 0.0f || !ctx->kofiReady) {
        return;
    }
    atlasQuad(ctx, &layers->kofi, fadeNext(ctx, layers, FADE_KOFI, 1, level), UI_PANEL_KOFI,
              view->space, ctx->kofiPose, ctx->kofiW, ctx->kofiH);
    pushLayer(ctx, layers, &layers->kofi);
}

// The ring on the Ko-fi sheet's button under the ray. Native (lane beam-order): split from
// addKofiLayers, so it can go in after the pointer (addHoverLayers)
static void addKofiRing(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    if (ctx->panelFades[FADE_KOFI].level <= 0.0f || !ctx->kofiReady) {
        return;
    }
    int zone = ctx->kofiHoverZone;
    if (!ctx->kofiOpen || !ctx->outlineReady) {
        return;
    }
    if (zone != KOFI_ZONE_CLOSE && zone != KOFI_ZONE_OPEN) {
        // Native (lane beam-streak): the ring's place held off its buttons
        holdPlace(ctx, layers, &layers->cogMark[COG_OPTION_COUNT], view->space, ctx->kofiPose);
        return;
    }
    int open = zone == KOFI_ZONE_OPEN;
    addRing(ctx, layers, &layers->cogMark[COG_OPTION_COUNT], view->space, ctx->kofiPose, ctx->kofiW,
            ctx->kofiH, open ? KOFI_OPEN_L : KOFI_CLOSE_L, KOFI_BTN_T, open ? KOFI_OPEN_R : KOFI_CLOSE_R,
            KOFI_BTN_B, 1.04f, 1.12f);
}

// Native: the Host sheet, over the middle of the picture; the hovered cell is
// drawn into it
static void addHostLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_HOST].level;
    // Native (lane pckeys-160): left open, where it was put
    if (keysFloatUp(ctx)) {
        atlasQuad(ctx, &layers->host, NULL, UI_PANEL_HOST, view->space, ctx->keysPose, ctx->keysW, ctx->keysH);
        pushLayer(ctx, layers, &layers->host);
        return;
    }
    // Native (lane deck-160): not while its slot still holds the wrist's drawing, a frame or two
    if (level <= 0.0f || !ctx->hostReady || ctx->hostDrawnWrist) {
        return;
    }
    atlasQuad(ctx, &layers->host, fadeNext(ctx, layers, FADE_HOST, 1, level), UI_PANEL_HOST,
              view->space, ctx->hostPose, ctx->hostW, ctx->hostH);
    pushLayer(ctx, layers, &layers->host);
}

// Native (lane deck-160): the PC Keys sheet on a wrist, under the pointer that presses it. It is the one
// layer ahead of the beam that comes and goes with a hand, so its place's change of hands is settled
// (keysSettle, xrSettleLayers), and the beam is never drawn with the sheet's width. So is the beam's length as
// the ray comes onto the sheet or leaves it: it goes from 30 cm to metres, and at the old middle the new
// length would run back past the eyes.
#define KEYS_SETTLE_FRAMES 8
static void addWristKeysLayer(XrCtx* ctx, FrameLayers* layers) {
    if (ctx->pcKeysPosition != PC_KEYS_WRIST) {
        return;
    }
    int up = wristKeysUp(ctx);
    if (up) {
        atlasQuad(ctx, &layers->host, NULL, UI_PANEL_HOST, ctx->localSpace, ctx->keysWrist.pose, WRIST_KEYS_W,
                  wristKeysHeight());
        pushLayer(ctx, layers, &layers->host);
    }
    int on = ctx->hoverKind == HOVER_WRISTKEYS;
    if (up != layers->keysIn || on != layers->keysHot) {
        layers->keysIn = up;
        layers->keysHot = on;
        ctx->keysSettle = KEYS_SETTLE_FRAMES;
    }
}

// Native (lane wave3-cards): layers that may only take the room the rest leave. The models, the
// beam, the dot and the toast come after them and keep their place, so the frame that was full
// before is as full now. Native (lane beam-order): with the pointer ahead of the hover layers, the bar's
// buttons and the rings come after them too, and the last of those go if the frame would go over.
#define CARD_LAYER_RESERVE 4

static int cardLayerRoom(XrCtx* ctx, const FrameLayers* layers) {
    int cap = ctx->maxLayerCount < FRAME_MAX_LAYERS ? ctx->maxLayerCount : FRAME_MAX_LAYERS;
    // Native (lane beam-order): the hover layers held aside to go in after the pointer count as they did
    // ahead of the cards in 1.3.1 (the models, among them, are in the reserve)
    int aside = (int)layers->tailCount - (int)layers->tailModels;
    return (int)layers->count + aside + statsWristShown(ctx) + wristKeysUp(ctx) + xrWristGlanceUp(ctx) + 1 + CARD_LAYER_RESERVE <= cap;
}

// The first-run controls card (PLAN 3.9), over the middle of the picture
static void addFirstRunLayer(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    if (!ctx->firstRunUp || !ctx->firstRunReady || !cardLayerRoom(ctx, layers)) {
        return;
    }
    float w, h;
    XrPosef pose = firstRunPose(ctx, &w, &h);
    atlasQuad(ctx, &layers->firstRun, NULL, UI_PANEL_FIRSTRUN, view->space, pose, w, h);
    pushLayer(ctx, layers, &layers->firstRun);
}

// The pad card (PLAN 2b.6), in the lap: in the local space under the head's heading, or in the
// view space when the head is not located
static void addPadCardLayer(XrCtx* ctx, FrameLayers* layers) {
    if (!ctx->padCardUp || !ctx->padCardReady || !cardLayerRoom(ctx, layers)) {
        return;
    }
    float w, h;
    XrPosef pose = padCardPose(ctx, &w, &h);
    atlasQuad(ctx, &layers->padCard, NULL, UI_PANEL_PADCARD,
              ctx->headPoseValid ? ctx->localSpace : ctx->viewSpace, pose, w, h);
    pushLayer(ctx, layers, &layers->padCard);
}

// The environment grid (its rings: addPickerRings)
static void addPickerLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_PICKER].level;
    if (level > 0.0f && ctx->pickerReady) {
        float pickW, pickH;
        XrPosef pickPose = pickerPose(ctx, &pickW, &pickH);
        atlasQuad(ctx, &layers->picker, fadeNext(ctx, layers, FADE_PICKER, 1, level),
                  UI_PANEL_PICKER, view->space, pickPose, pickW, pickH);
        pushLayer(ctx, layers, &layers->picker);
    }
}

// The rings on the room grid's hovered and chosen cells. Native (lane beam-order): split from
// addPickerLayers, so they can go in after the pointer (addHoverLayers)
static void addPickerRings(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_PICKER].level;
    if (level > 0.0f && ctx->pickerReady) {
        float pickW, pickH;
        XrPosef pickPose = pickerPose(ctx, &pickW, &pickH);
        if (ctx->outlineReady) {
            float cellW = pickW / (float)PICKER_COLS;
            float cellH = pickH * (float)PICKER_CELL_PX / (float)PICKER_TEX_H;
            int marks[2] = { ctx->pickerHover, ctx->pickerChoice };
            float scales[2] = { 1.0f, 0.84f };
            for (int m = 0; m < 2; m++) {
                int cell = marks[m];
                if (cell < 0 || cell >= ctx->pickerCells) {
                    // Native (lane beam-streak): the ring's place held off the cells
                    holdPlace(ctx, layers, &layers->outline[m], view->space, pickPose);
                    continue;
                }
                int col = cell % PICKER_COLS;
                int row = cell / PICKER_COLS;
                float centreV = (row * PICKER_BAND_PX + PICKER_HEADER_PX
                                 + PICKER_CELL_PX * 0.5f) / (float)PICKER_TEX_H;
                Vec3 local;
                local.x = ((col + 0.5f) / PICKER_COLS - 0.5f) * pickW;
                local.y = (0.5f - centreV) * pickH;
                local.z = 0.004f;
                atlasQuad(ctx, &layers->outline[m], fadeNext(ctx, layers, FADE_PICKER, 0, level),
                          ATLAS_OUTLINE, view->space, poseOffset(pickPose, local),
                          cellW * scales[m], cellH * scales[m]);
                pushLayer(ctx, layers, &layers->outline[m]);
            }
        }
    }
}

// Native (lane eye-calibration): while a calibration runs, the panel's two layers are its label (the
// panel's art, drawn as the run's face, over the middle of the picture at the panel's size or less) and
// the dot, in that order, so the frame keeps its count and the beam its place in the list as the run
// comes and goes (lane beam-streak's rule, tests/m4/test_kbbar.c). Until the panel's art has turned
// into the label, and back into the tab after the run, that layer only holds its place.
static void addEyeCalLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers, int up) {
    XrPosef pic = view->screenPose;
    if (up && ctx->cogDrawnCal > 0) {
        float capW = COG_WIDTH_FRAC * xrScreenFrameWidth(ctx);
        float w = ctx->cogW < capW ? ctx->cogW : capW;
        Vec3 ahead = { 0.0f, 0.0f, 0.01f };
        ahead = curvePanelLocal(ctx, ahead, w);   // native (owner's request): in front of a curve
        atlasQuad(ctx, &layers->cogPanel, NULL, UI_PANEL_COG, view->space, poseOffset(pic, ahead), w,
                  w * (float)COG_TEX_H / (float)COG_TEX_W);
        pushLayer(ctx, layers, &layers->cogPanel);
    }
    else {
        holdPlace(ctx, layers, &layers->cogPanel, view->space, up ? pic : ctx->cogPose);
    }
    if (!ctx->cogClockReady) {
        return;
    }
    Vec3 head = { ctx->headPos.x, ctx->headPos.y, ctx->headPos.z };
    Vec3 at;
    float side;
    if (up && ctx->pointerArtReady && xrEyeCalDotPoint(ctx, head, nowNs(), &at, &side)) {
        XrPosef pose = { pic.orientation, { at.x, at.y, at.z } };
        atlasQuad(ctx, &layers->cogClock, NULL, ATLAS_DOT, view->space, pose, side, side);
        pushLayer(ctx, layers, &layers->cogClock);
    }
    else {
        holdPlace(ctx, layers, &layers->cogClock, view->space, up ? pic : ctx->cogPose);
    }
}

// The settings panel at the pose it was opened with, and the clock strip
// over its top edge. Its rings, thumbs and readouts are in the panel's art.
static void addCogLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_COG].level;
    int calUp = xrEyeCalUp(ctx);
    if (level > 0.0f && (calUp || ctx->cogDrawnCal > 0)) {
        addEyeCalLayers(ctx, view, layers, calUp);
        return;
    }
    if (level > 0.0f) {
        atlasQuad(ctx, &layers->cogPanel, fadeNext(ctx, layers, FADE_COG, 1, level),
                  UI_PANEL_COG, view->space, ctx->cogPose, ctx->cogW, ctx->cogH);
        pushLayer(ctx, layers, &layers->cogPanel);
        if (ctx->cogClockReady) {
            float stripW = (float)COG_CLOCK_TEX_W / (float)COG_TEX_W * ctx->cogW;
            float stripH = (float)COG_CLOCK_TEX_H / (float)COG_TEX_H * ctx->cogH;
            Vec3 local = { 0.0f, ctx->cogH * 0.5f + stripH * 0.75f, 0.0f };
            atlasQuad(ctx, &layers->cogClock, fadeNext(ctx, layers, FADE_COG, 1, level),
                      UI_PANEL_CLOCK, view->space, poseOffset(ctx->cogPose, local), stripW, stripH);
            pushLayer(ctx, layers, &layers->cogClock);
        }
    }
}

// The keyboard and its move bar (the ring on the key under the ray: addKeyRing)
static void addKeyboardLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    float level = ctx->panelFades[FADE_KB].level;
    if (level > 0.0f) {
        atlasQuad(ctx, &layers->kbPanel, fadeNext(ctx, layers, FADE_KB, 1, level),
                  UI_PANEL_KEYBOARD, view->space, ctx->kbPose, ctx->kbW, ctx->kbH);
        pushLayer(ctx, layers, &layers->kbPanel);

        // Native (owner's request): the keyboard's move bar, the picture's
        // pill under the panel. Always there while the keyboard is, since the
        // keyboard has no bar area to hover into as the picture has; it swells
        // a little when the ray is on it or it is held, which is the lighting
        // a quad layer can give.
        if (ctx->handleArtReady) {
            float pillW, pillH, drop;
            kbBarGeometry(ctx, &pillW, &pillH, &drop);
            float grow = ctx->hoverKind == HOVER_KBBAR ? 1.25f : 1.0f;
            int kbBack = !view->headLocked && viewerBehindPose(ctx, ctx->kbPose);
            Vec3 local = { 0.0f, -drop, kbBack ? -0.005f : 0.005f };
            atlasQuad(ctx, &layers->kbBar, NULL, ATLAS_HANDLE, view->space,
                      poseOffset(ctx->kbPose, local), pillW * grow, pillH * grow);
            if (kbBack) {
                Vec3 yawAxis = { 0.0f, 1.0f, 0.0f };
                layers->kbBar.pose.orientation = quatNorm(
                        quatMul(ctx->kbPose.orientation, axisAngleQuat(yawAxis, (float)M_PI)));
            }
            pushLayer(ctx, layers, &layers->kbBar);
        }
    }
}

// The ring on the key under the ray. Native (lane beam-order): split from addKeyboardLayers, so it can go
// in after the pointer (addHoverLayers)
static void addKeyRing(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    if (ctx->panelFades[FADE_KB].level > 0.0f) {
        // The Compact keyboard's "Full" chip has its rect in the last slot
        if (ctx->outlineReady && ctx->kbHoverKey >= 0
                && (ctx->kbHoverKey < ctx->kbKeyCount || ctx->kbHoverKey == KB_KEY_LAYOUT)) {
            const float* r = &ctx->kbKeyRects[ctx->kbHoverKey * 4];
            // Swells while the trigger is held, which is the only press
            // feedback a quad layer can give
            float grow = ctx->kbKeyDown ? 1.12f : 1.0f;
            addRing(ctx, layers, &layers->kbMark, view->space, ctx->kbPose, ctx->kbW, ctx->kbH,
                    r[0], r[1], r[2], r[3], grow, grow);
        }
        else {
            // Native (lane beam-streak): off the keys the ring's place is held (holdPlace). The ring
            // came and went as the ray crossed the gaps between keys, and the one frame of a white
            // streak across the view in the owner's recording of 2026-10-31 is the frame it went.
            holdPlace(ctx, layers, &layers->kbMark, view->space, ctx->kbPose);
        }
    }
}

// Native (lane laser-mouse): the hold that switches the mouse to its free pointer, while there is no dot
// of the mouse's to have it: the dwell's circle on the picture where the head looks, which is where the
// dot comes up. In after the beam and the dot, so it moves neither's place in the list.
static void addMouseRing(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    UiRectPx r = xrDwellRingRect(xrMouseRingFrame(ctx));
    XrDwellArt art;
    if (r.w <= 0 || ctx->mouse.points || !ctx->outlineReady || (xrDwellMenuArt(ctx, &art) && art.mark.w > 0)) {
        return;
    }
    Vec3 at = { ctx->mouse.ringAt.x, ctx->mouse.ringAt.y, ctx->mouse.ringAt.z };
    Vec3 head = { ctx->headPos.x, ctx->headPos.y, ctx->headPos.z };
    Vec3 toHead = vecSub(head, at);
    float away = sqrtf(vecDot(toHead, toHead));
    if (away < 0.05f) {
        return;
    }
    Vec3 z = vecNorm(toHead);
    Vec3 worldUp = { 0.0f, 1.0f, 0.0f };
    Vec3 x = vecNorm(vecCross(worldUp, z));
    Vec3 y = vecCross(z, x);
    XrPosef pose = { quatFromBasis(x, y, z), { at.x + z.x * 0.012f, at.y + z.y * 0.012f, at.z + z.z * 0.012f } };
    float side = pointerDotSize(away) * RADIAL_ART_SIDE;
    quadLayerRect(&layers->dwellMark, NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                  xrAtlasSwapchain(ctx), r.x, r.y, r.w, r.h, view->space, pose, side, side);
    pushLayer(ctx, layers, &layers->dwellMark);
}

// The laser and the cursor at the end of it
static void addPointerLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    // Native (lane deck-160): the ray on the PC Keys sheet on the wrist is drawn as on a panel
    int panel = panelUp(ctx) || ctx->hoverKind == HOVER_WRISTKEYS;
    int beamShown = rayDrawn(ctx->raySetting, ctx->rayFlipped, panel);
    if (beamShown != ctx->rayDrawnSaid) {
        if (ctx->rayDrawnSaid >= 0 || !beamShown) {
            LOGI("ray %s", beamShown ? (raySwitchOn(ctx->raySetting, ctx->rayFlipped)
                                        ? "drawn" : "drawn while a panel is up")
                                     : "hidden, the dot stays");
        }
        ctx->rayDrawnSaid = beamShown;
    }
    // Native: with the ray and the dot off, a faint beam while the controller
    // is in the bar's hover band, so the bar can be found (xr_controller.c)
    int beamKind = rayBeamKind(ctx->raySetting, ctx->rayFlipped, panel, ctx->dotOn, view->barArea);
    int beamSlot = beamKind == RAY_BEAM_RESTING ? ATLAS_BEAM_FAINT : ATLAS_BEAM;
    Vec3 head = { ctx->headPos.x, ctx->headPos.y, ctx->headPos.z };

    // Native (lane eye-calibration): nothing of the pointer is drawn while a calibration runs, but its
    // places are held as they stand with the pointer on the panel: the dwell's mark with the head or
    // the eyes pointing, the beam with a controller, and the dot
    if (xrEyeCalUp(ctx)) {
        int hands = ctx->pointerSource == POINTER_SOURCE_CONTROLLER || ctx->padMode || ctx->motion.live;
        if (!hands) {
            holdPlace(ctx, layers, &layers->dwellMark, view->space, view->screenPose);
        }
        if (ctx->pointerArtReady) {
            if (hands) {
                holdPlace(ctx, layers, &layers->beam, view->space, view->screenPose);
            }
            holdPlace(ctx, layers, &layers->dot, view->space, view->screenPose);
        }
        return;
    }

    // Native (lane radial-dwell): the dwell's circle round the dot, and at the dwell's start its
    // radial menu (or a held drag's mark), under the dot. The menu is drawn whether or not the dot is
    // on anything: the dot may leave the picture to pick.
    XrDwellArt art;
    int dwellArt = ctx->outlineReady && xrDwellMenuArt(ctx, &art);
    if (dwellArt && art.mark.w > 0) {
        Vec3 at = { art.markAt.x, art.markAt.y, art.markAt.z };
        Vec3 toHead = vecSub(head, at);
        float away = sqrtf(vecDot(toHead, toHead));
        if (away > 0.05f) {
            Vec3 z = vecNorm(toHead);
            Vec3 worldUp = { 0.0f, 1.0f, 0.0f };
            Vec3 x = vecNorm(vecCross(worldUp, z));
            Vec3 y = vecCross(z, x);
            XrPosef pose = { quatFromBasis(x, y, z), { at.x + z.x * 0.006f, at.y + z.y * 0.006f, at.z + z.z * 0.006f } };
            float side = art.menuHalfDeg > 0.0f ? 2.0f * away * tanf(art.menuHalfDeg * 0.0174532925f)
                                                : pointerDotSize(away) * xrAssistDotScale(ctx) * art.markSide;
            quadLayerRect(&layers->dwellMark, NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                          xrAtlasSwapchain(ctx), art.mark.x, art.mark.y, art.mark.w, art.mark.h, view->space, pose,
                          side, side);
            pushLayer(ctx, layers, &layers->dwellMark);
        }
        else {
            holdPlace(ctx, layers, &layers->dwellMark, view->space, view->screenPose);
        }
    }
    else if (ctx->pointerSource != POINTER_SOURCE_CONTROLLER && !ctx->padMode && !ctx->motion.live) {
        // Native (lane beam-streak): with the head or the eyes pointing, the dwell's mark comes and
        // goes with each dwell, so its place is held for the dot behind it
        holdPlace(ctx, layers, &layers->dwellMark, view->space, view->screenPose);
    }

    if (ctx->beamVisible && !ctx->beamGaze && ctx->pointerArtReady) {
        Vec3 start = { ctx->beamStart.x, ctx->beamStart.y, ctx->beamStart.z };
        Vec3 end = { ctx->beamEnd.x, ctx->beamEnd.y, ctx->beamEnd.z };
        // Native (lane beam-streak): never a beam into or behind the eyes, which the compositor draws
        // as a white streak across the whole view: only the part more than BEAM_CLIP_AHEAD_M in front
        // of the head, and no dot where the end itself was cut
        Vec3 forward = { ctx->headForward.x, ctx->headForward.y, ctx->headForward.z };
        int clip = beamClipAhead(start, end, head, forward, BEAM_CLIP_AHEAD_M, &start, &end);
        if (clip != BEAM_CLIP_NONE) {
            xrBeamClipSay(ctx, clip, ctx->beamStart, ctx->beamEnd);
        }
        Vec3 along = vecSub(end, start);
        float length = sqrtf(along.x * along.x + along.y * along.y + along.z * along.z);

        Vec3 mid = { (start.x + end.x) * 0.5f, (start.y + end.y) * 0.5f,
                     (start.z + end.z) * 0.5f };
        Vec3 beamY = vecNorm(along);
        // Native (lane ray-glitch, H4): turned to the head, and leaning to
        // lie along the head's right as the head comes in line with the beam,
        // with no switch to the world's up that flickered the quad edge on
        Vec3 headRight = { ctx->headRight.x, ctx->headRight.y, ctx->headRight.z };
        Vec3 beamX = beamBasis(start, end, head, headRight);

        if (length > 0.10f && beamKind != RAY_BEAM_NONE && !(clip & BEAM_CLIP_GONE)) {
            Vec3 beamZ = vecCross(beamX, beamY);
            XrPosef beamPose = { quatFromBasis(beamX, beamY, beamZ),
                                 { mid.x, mid.y, mid.z } };
            atlasQuad(ctx, &layers->beam, NULL, beamSlot, view->space, beamPose, ctx->beamWidth,
                      length);
            pushLayer(ctx, layers, &layers->beam);
        }
        else if (ctx->pointerSource == POINTER_SOURCE_CONTROLLER || ctx->padMode || ctx->motion.live) {
            // Native (lane beam-streak): a beam too short to draw, or cut away, keeps its place for the
            // dot. Not with the head or the eyes pointing, which never draw one (the dwell's mark has
            // that place).
            holdPlace(ctx, layers, &layers->beam, view->space, view->screenPose);
        }

        // Native: the dot is the owner's to hide (the host draws its own
        // cursor into the picture); a panel up keeps it, being ours
        // Native (lane wave4-headinput, PLAN 6.5): a charging dwell click shows whatever the
        // Ray row says. Native (lane radial-dwell): as a circle in the dot's colour that sweeps round
        // and closes in on the dot (xr_dwellmenu.c), the dot drawn into each of its pictures
        if (!ctx->beamFree && !(clip & (BEAM_CLIP_END | BEAM_CLIP_GONE))
                && (ctx->dotOn || panel || ctx->launcher != LAUNCHER_NONE || ctx->mouse.dotOut
                    || (dwellArt && art.dot.w > 0))) {
            Vec3 toHead2 = vecSub(head, end);
            float away = sqrtf(vecDot(toHead2, toHead2));
            // native (lane a11y-2): the head and eye pointer's dot, and its ring, at the Dot size
            float dotSize = pointerDotSize(away) * xrAssistDotScale(ctx);
            if (fabsf(dotSize - ctx->dotSizeSaid) > 0.2f * ctx->dotSizeSaid) {
                LOGI("cursor dot %.1f cm across at %.2f m", dotSize * 100.0f, away);
                ctx->dotSizeSaid = dotSize;
            }
            Vec3 dotZ = vecNorm(toHead2);
            Vec3 worldUp = { 0.0f, 1.0f, 0.0f };
            Vec3 dotX = vecNorm(vecCross(worldUp, dotZ));
            Vec3 dotY = vecCross(dotZ, dotX);
            XrPosef dotPose = { quatFromBasis(dotX, dotY, dotZ),
                                { end.x + dotZ.x * 0.012f, end.y + dotZ.y * 0.012f,
                                  end.z + dotZ.z * 0.012f } };
            if (dwellArt && art.dot.w > 0) {
                quadLayerRect(&layers->dot, NULL, XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT,
                              xrAtlasSwapchain(ctx), art.dot.x, art.dot.y, art.dot.w, art.dot.h, view->space,
                              dotPose, dotSize * art.dotSide, dotSize * art.dotSide);
            }
            else {
                atlasQuad(ctx, &layers->dot, NULL, ATLAS_DOT, view->space, dotPose, dotSize, dotSize);
            }
            pushLayer(ctx, layers, &layers->dot);
        }
    }
    addMouseRing(ctx, view, layers);
}

// Native (lane beam-order): the layers that come and go with the hover alone, and the controller models,
// held aside (tail) to go in after the pointer (MLXR_POINTER_ORDER 1), so none of them moves the
// beam's place in the list. Built before the cards, which count them (cardLayerRoom).
static void addHoverLayers(XrCtx* ctx, const FrameView* view, FrameLayers* layers) {
    layers->tailOpen = 1;
    // Native (lane hover-line): the move bar after its buttons, so the first place after the dot only ever
    // holds something square (a corner, a ring, a button), never the long bar
    int barLast = quadSettle() != QUAD_SETTLE_OFF && view->barArea;
    if (!barLast) {
        addHandleLayer(ctx, view, layers);
    }
    addBarButtonLayers(ctx, view, layers, BAR_PASS_HOVER);
    if (barLast) {
        addHandleLayer(ctx, view, layers);
    }
    addPickerRings(ctx, view, layers);
    addHintRing(ctx, view, layers);
    addKofiRing(ctx, view, layers);
    addKeyRing(ctx, view, layers);
    uint32_t before = layers->tailCount;
    addModelLayer(ctx, view, layers);
    layers->tailModels = layers->tailCount - before;
    layers->tailOpen = 0;
}

// Native (lane beam-order): the hover layers held aside, in after the pointer
static void addTailLayers(XrCtx* ctx, FrameLayers* layers) {
    layers->tailOpen = 0;
    for (uint32_t i = 0; i < layers->tailCount; i++) {
        pushLayer(ctx, layers, layers->tail[i]);
    }
    layers->tailCount = 0;
    layers->tailModels = 0;
}

// Native (lane beam-order): whether a layer is one addHoverLayers adds
static int hoverLayer(const FrameLayers* layers, const void* layer) {
    const char* p = (const char*)layer;
    const char* buttons = (const char*)&layers->envButton;
    const char* buttonsEnd = (const char*)(&layers->hereButton + 1);
    return (p >= buttons && p < buttonsEnd) || layer == &layers->handle || layer == &layers->kbMark
            || layer == &layers->cogMark[COG_OPTION_COUNT] || layer == &layers->outline[0]
            || layer == &layers->outline[1] || layer == &layers->models || layer == &layers->modelsHeld;
}

// The toast, hung off the eyes ahead and a little below where they look
static void addToastLayer(XrCtx* ctx, FrameLayers* layers, int64_t now) {
    int shown = ctx->toastArtReady && noticeShowing(&ctx->notices, now)
            && ctx->toastDrawnKind == ctx->notices.current.kind
            && ctx->toastDrawnArg == ctx->notices.current.arg;
    fadeStep(&ctx->toastFade, shown, now, ctx->fadeNs, ctx->colorScaleSupported);
    float level = ctx->toastFade.level;
    if (level <= 0.0f || !ctx->toastArtReady) {
        return;
    }
    XrPosef pose;
    memset(&pose, 0, sizeof(pose));
    pose.orientation.w = 1.0f;
    pose.position.y = -TOAST_DROP_M;
    pose.position.z = -TOAST_DISTANCE_M;
    atlasQuad(ctx, &layers->toast, fadeNext(ctx, layers, FADE_SLOT_TOAST, 1, level), UI_PANEL_TOAST,
              ctx->viewSpace, pose, TOAST_W_M, TOAST_W_M * TOAST_TEX_H / TOAST_TEX_W);
    pushLayer(ctx, layers, &layers->toast);
}

// Steps each panel's fade toward whether it is showing
static void stepPanelFades(XrCtx* ctx, int64_t now) {
    static const char* const NAMES[FADE_PANELS] = {
        "settings panel", "picker", "keyboard", "exit prompt", "report sheet", "hand lock hint",
        "Ko-fi sheet", "Host sheet", "3D menu"
    };
    int modal = ctx->pickerOpen || ctx->cogOpen || ctx->exitConfirmOpen || ctx->reportOpen
            || ctx->hintOpen || ctx->kofiOpen || ctx->hostOpen || ctx->stereoPickOpen;
    int shown[FADE_PANELS];
    shown[FADE_COG] = ctx->cogOpen;
    shown[FADE_PICKER] = ctx->pickerOpen;
    shown[FADE_KB] = ctx->kbOpen && (!modal || ctx->reportOpen);
    shown[FADE_EXIT] = ctx->exitConfirmOpen;
    shown[FADE_REPORT] = ctx->reportOpen;
    shown[FADE_HINT] = ctx->hintOpen;
    shown[FADE_KOFI] = ctx->kofiOpen;
    shown[FADE_HOST] = ctx->hostOpen;
    shown[FADE_STEREO] = ctx->stereoPickOpen;
    ctx->panelFadingOut = 0;
    for (int p = 0; p < FADE_PANELS; p++) {
        Fade* fade = &ctx->panelFades[p];
        if (modal && !shown[p]) {
            fade->level = 0.0f;
            fade->running = 0;
        }
        int landed = fadeStep(fade, shown[p], now, ctx->fadeNs, ctx->colorScaleSupported);
        if (landed != FADE_NONE) {
            LOGI("%s faded %s over %ld ms, %d frames", NAMES[p],
                 landed == FADE_IN_DONE ? "in" : "out", (long)((now - fade->fromNs) / 1000000L),
                 fade->frames);
        }
        if (!shown[p] && fade->level > 0.0f) {
            ctx->panelFadingOut = 1;
        }
    }
}

void xrPictureView(XrCtx* ctx, XrPosef* pose, float* width, float* height, XrSpace* space) {
    *pose = ctx->screenPose;
    *width = ctx->screenWidth;
    *height = xrScreenHeight(ctx);
    *space = (ctx->headLockedPref && roomEffective(ctx) <= 0) ? ctx->viewSpace : ctx->localSpace;
}

// nativeEndFrame without the video draw and without xrEndFrame
void xrBuildLayers(XrCtx* ctx, const XrFrameIn* in, XrFrameOut* out) {
    ctx->passthrough = in->passthrough;
    ctx->prefCurvature = in->curvature;
    // Native: updateControllerModels runs in the host before the models'
    // pass draws (upstream called it here, before its own draws)

    FrameView view;
    view.aspect = (float)ctx->videoHeight / (float)ctx->videoWidth;
    view.stereo = ctx->stereoMode != DEPTH_MODE_OFF;
    view.splitGone = 0;
    int roomStyle = roomEffective(ctx);
    // Native (lane screens-160): a room or the head lock that came up since the input pass (xrSplitStep) has the
    // single screen, not the split's
    if (ctx->split.live && (roomStyle > 0 || in->headLocked || ctx->launcher != LAUNCHER_NONE)) {
        // Flat, its quads were on the picture drawn for a quad; curved, on the projection layer's
        view.splitGone = xrPictureProjected(ctx) ? SPLIT_GONE_CURVED : SPLIT_GONE_FLAT;
        xrSplitHold(ctx);
    }
    view.roomOn = roomStyle > 0;
    view.headLocked = in->headLocked;
    view.eyeSwap = in->eyeSwap;
    // A room hangs the picture on a wall, and a wall does not follow the head
    // about however the preference is set
    view.space = (in->headLocked && !view.roomOn) ? ctx->viewSpace : ctx->localSpace;

    view.curve = effectiveCurvature(ctx);
    int reseeded = updatePlacement(ctx, in->distance, in->quadWidth, view.curve);
    applyRoomPlacement(ctx, roomStyle, view.aspect, reseeded);
    if (view.roomOn) {
        view.curve = 0.0f;
    }
    view.screenPose = ctx->screenPose;
    view.screenWidth = ctx->screenWidth;
    view.screenHeight = xrScreenHeight(ctx);
    view.screenCurved = view.curve > 0.01f && ctx->cylinderSupported;
    view.bar = barFrame(ctx);
    logBarPlacement(ctx, &view.bar);
    int64_t frameNs = nowNs();
    stepPanelFades(ctx, frameNs);
    // Native (lane beam-streak): barArea without the hover, so the row's layers hold their places
    // while it is down. Not with a card up: a card only takes the room the rest leave (cardLayerRoom)
    // and the held places would leave it none.
    view.barSlots = barRowCanShow(ctx) && !ctx->firstRunUp && !ctx->padCardUp;
    view.barArea = barRowCanShow(ctx)
            && (ctx->hoverKind == HOVER_BAR || ctx->hoverKind == HOVER_ENVBUTTON
                || ctx->hoverKind == HOVER_COGBUTTON
                || ctx->hoverKind == HOVER_KBBUTTON
                || ctx->hoverKind == HOVER_EXITBUTTON
                || ctx->hoverKind == HOVER_STEREOBUTTON
                || ctx->hoverKind == HOVER_RAYBUTTON
                || ctx->hoverKind == HOVER_AIMBUTTON
                || ctx->hoverKind == HOVER_PADBUTTON
                || ctx->hoverKind == HOVER_HOSTBUTTON
                || ctx->hoverKind == HOVER_HEREBUTTON);

    // Some runtimes only bring the cameras up on a change of blend mode seen
    // after the session is focused, so the first focused frame goes opaque
    int wantPassthrough = ctx->passthrough && ctx->alphaBlendSupported;
    int blendNow = wantPassthrough && ctx->focusedFrames > 0;
    out->blend = blendNow ? XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND : XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    if (blendNow && !ctx->passthroughBlendSaid) {
        ctx->passthroughBlendSaid = 1;
        LOGEV("passthrough blend enabled after %d focused frames", ctx->focusedFrames);
    }
    int focused = ctx->focusedFrames > 0;
    if (ctx->sessionState == XR_SESSION_STATE_FOCUSED) {
        ctx->focusedFrames++;
    }

    FrameLayers* layers = &frameLayers;
    int toastIn = 0;
    layers->count = 0;
    layers->heldCount = 0;
    layers->tailCount = 0;
    layers->tailModels = 0;
    layers->tailOpen = 0;
    setLayerSettings(ctx, layers);
    float backdrop[4];
    if (ctx->passWinHost == PASSWIN_HOST_BACKDROP && (ctx->passWinDrawn & (1 << PASSWIN_HOST_BACKDROP))) {
        addPassWinLayer(ctx, layers);
    }
    else if (xrBackdropColor(ctx, blendNow, backdrop)) {
        addPassthroughLayer(ctx, layers, backdrop);
    }
    addRoomLayer(ctx, &view, layers);
    addGlowLayer(ctx, &view, layers);
    if (ctx->everRendered && ctx->shouldRender) {
        if (ctx->launcher != LAUNCHER_NONE) {
            addLauncherLayer(ctx, &view, layers);
        }
        else if (ctx->videoShown) {
            addVideoLayers(ctx, &view, layers, in);
        }
        addOverlayLayer(ctx, &view, layers);
        if (pointerOrder() == POINTER_ORDER_AS_131) {
            addHandleLayer(ctx, &view, layers);
            addBarButtonLayers(ctx, &view, layers, BAR_PASS_ALL);
            addExitPromptLayer(ctx, &view, layers);
            addStereoPickLayer(ctx, &view, layers);
            addPickerLayers(ctx, &view, layers);
            addPickerRings(ctx, &view, layers);
            addCogLayers(ctx, &view, layers);
            addReportLayer(ctx, &view, layers);
            addHandHintLayers(ctx, &view, layers);
            addHintRing(ctx, &view, layers);
            addKofiLayers(ctx, &view, layers);
            addKofiRing(ctx, &view, layers);
            addHostLayers(ctx, &view, layers);
            addKeyboardLayers(ctx, &view, layers);
            addKeyRing(ctx, &view, layers);
            addFirstRunLayer(ctx, &view, layers);
            addPadCardLayer(ctx, layers);
            addModelLayer(ctx, &view, layers);
            addWristKeysLayer(ctx, layers);
            addPointerLayers(ctx, &view, layers);
        }
        else {
            // Native (lane beam-order): what only changes as a panel or a card opens or shuts, then the
            // pointer, then what comes and goes with the hover (pointerOrder), built ahead of the cards
            // and held aside so the cards count it
            addBarButtonLayers(ctx, &view, layers, BAR_PASS_PANEL);
            addExitPromptLayer(ctx, &view, layers);
            addStereoPickLayer(ctx, &view, layers);
            addPickerLayers(ctx, &view, layers);
            addCogLayers(ctx, &view, layers);
            addReportLayer(ctx, &view, layers);
            addHandHintLayers(ctx, &view, layers);
            addKofiLayers(ctx, &view, layers);
            addHostLayers(ctx, &view, layers);
            addKeyboardLayers(ctx, &view, layers);
            addHoverLayers(ctx, &view, layers);
            addFirstRunLayer(ctx, &view, layers);
            addPadCardLayer(ctx, layers);
            addWristKeysLayer(ctx, layers);
            addPointerLayers(ctx, &view, layers);
            // Native (lane hover-line): the toast ahead of the hover layers, so the hover never moves it
            if (quadSettle() != QUAD_SETTLE_OFF) {
                addToastLayer(ctx, layers, frameNs);
                toastIn = 1;
            }
            addTailLayers(ctx, layers);
        }
    }
    if (!toastIn) {
        addToastLayer(ctx, layers, frameNs);
    }
    if (ctx->everRendered && ctx->shouldRender) {
        addWristStatsLayers(ctx, layers); // native (lane stats-view)
        addWristGlanceLayer(ctx, layers); // native (lane wristglance-160)
    }

    uint32_t wanted = layers->count; // native (issue #5): before any drop, for xrLayerStatsLine
    // Native (lane wristglance-160): over the limit, the glance goes before anything else
    if (layers->count > (uint32_t)ctx->maxLayerCount) {
        dropLayer(layers, &layers->wristGlance);
    }
    // Native (lane statswrists-160): over the limit with the stats on both wrists, the right one's go first: the
    // left one has the same, and the frame then drops only what it would with one
    if (layers->count > (uint32_t)ctx->maxLayerCount && statsWristShown(ctx) == HAND_COUNT) {
        dropLayer(layers, &layers->wristStats[HAND_RIGHT]);
    }
    // Over the limit: upstream's order of what goes first (the toast, the
    // controller models, the hover ring, the cog button, the clock strip)
    if (layers->count > (uint32_t)ctx->maxLayerCount) {
        dropLayer(layers, &layers->toast);
    }
    // Native (lane beam-streak): then the held places, the last first. As many go as a frame with
    // the hovered layers shown would drop of its own, so the beam's place still does not move with
    // the hover while the drop order below has as many to give.
    while (layers->count > (uint32_t)ctx->maxLayerCount && layers->heldCount > 0) {
        dropLayer(layers, layers->held[--layers->heldCount]);
    }
    if (layers->count > (uint32_t)ctx->maxLayerCount) {
        dropLayer(layers, &layers->models);
    }
    if (layers->count > (uint32_t)ctx->maxLayerCount) {
        dropLayer(layers, &layers->cogMark[COG_OPTION_COUNT]);
    }
    if (layers->count > (uint32_t)ctx->maxLayerCount) {
        dropLayer(layers, &layers->cogButton);
    }
    if (layers->count > (uint32_t)ctx->maxLayerCount) {
        dropLayer(layers, &layers->cogClock);
    }
    // Native (lane beam-order): with the pointer ahead of the hover layers, the last of those after the
    // beam go next (a card up, which counts on the room the rest leave, with the ray on the bar), never
    // anything ahead of the beam
    if (pointerOrder() != POINTER_ORDER_AS_131) {
        for (int i = (int)layers->count - 1; i >= 0 && layers->count > (uint32_t)ctx->maxLayerCount; i--) {
            if (layers->order[i] == (const XrCompositionLayerBaseHeader*)&layers->beam) {
                break;
            }
            if (hoverLayer(layers, layers->order[i])) {
                dropLayer(layers, layers->order[i]);
            }
        }
    }
    if (layers->count >= (uint32_t)ctx->maxLayerCount && !ctx->layerLimitWarned) {
        ctx->layerLimitWarned = 1;
        LOGW("submitted %u composition layers against a limit of %d",
             layers->count, ctx->maxLayerCount);
    }
    countLayers(wanted, layers->count, layers->heldCount);
    beamPlaceSay(ctx, layers, frameNs); // native (lane beam-order)
    if (focused && passWinUp(ctx, layers, in)) {
        out->blend = XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;   // native (lane pass-160)
    }
    out->count = layers->count;
    memcpy(out->order, layers->order, sizeof(out->order[0]) * layers->count);
}

// Native (lane hover-line): SteamVR's overlays, one for each quad of the frame in order, and the copies
// of the quads that go in other than as asked. Projection layers take none.
static struct {
    SettlePlace places[FRAME_MAX_LAYERS];
    XrCompositionLayerQuad put[FRAME_MAX_LAYERS];
    int settling[FRAME_MAX_LAYERS];
} settle;

static int settleKind(const void* layer) {
    const FrameLayers* l = &frameLayers;
    if (layer == &l->video[0] || layer == &l->video[1] || layer == &l->video[2] || layer == &l->glow || layer == &l->launcher) {
        return SETTLE_BASE;
    }
    return layer == &l->beam ? SETTLE_BEAM : SETTLE_QUAD;
}

// Whether what a place held can still be named: art of the UI atlas, or an image and rect this frame names
// anyway. Any other swapchain may be gone by now, or made again smaller, and naming it would fail xrEndFrame.
static int settleAlive(XrCtx* ctx, const SettlePlace* p, const XrFrameOut* out) {
    const XrSwapchainSubImage* held = &p->was[0].quad.subImage;
    if (!p->used) {
        return 0;
    }
    if (held->swapchain == xrAtlasSwapchain(ctx)) {
        return 1;
    }
    for (uint32_t i = 0; i < out->count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)out->order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && memcmp(&q->subImage, held, sizeof(*held)) == 0) {
            return 1;
        }
    }
    return 0;
}

// Native (lane deck-160): with the settle off, what each place holds, for the frames the PC Keys sheet on the
// wrist comes or goes in
static void settleWatch(const XrFrameOut* out) {
    int n = 0;
    for (uint32_t i = 0; i < out->count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)out->order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
            settleNote(&settle.places[n++], q, settleKind(q));
        }
    }
    for (; n < FRAME_MAX_LAYERS; n++) {
        settleRest(&settle.places[n], 1, &settle.put[n]);
    }
}

void xrSettleLayers(XrCtx* ctx, XrFrameOut* out) {
    int mode = quadSettle();
    if (out->count == 0) {
        return;
    }
    if (mode == QUAD_SETTLE_OFF) {
        if (ctx->pcKeysPosition != PC_KEYS_WRIST) {
            return;
        }
        if (ctx->keysSettle <= 0) {
            settleWatch(out);
            return;
        }
        ctx->keysSettle--;
        mode = QUAD_SETTLE_ALL;
    }
    const XrFrameOut asked = *out;
    int places = 0, small = 0;
    for (uint32_t i = 0; i < asked.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)asked.order[i];
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD) {
            continue;
        }
        int n = places++;
        SettlePlace* p = &settle.places[n];
        int kind = settleKind(q);
        int did = settleStep(p, q, kind, settleAlive(ctx, p, &asked), mode == QUAD_SETTLE_ALL, &settle.put[n]);
        if (did != SETTLE_AS_ASKED) {
            out->order[i] = (const XrCompositionLayerBaseHeader*)&settle.put[n];
            small |= did != SETTLE_EASED;
            layerStats.settles += did != SETTLE_EASED && !settle.settling[n];
            layerStats.beamEased += did == SETTLE_EASED;
            layerStats.beamSmall += kind == SETTLE_BEAM && did != SETTLE_EASED;
        }
        settle.settling[n] = did != SETTLE_AS_ASKED && did != SETTLE_EASED;
    }
    // The places left over: what they held goes in once more, small, up to the last that still has a size,
    // where the limit leaves room (the places are counted, so none can be skipped)
    int upTo = places;
    for (int n = places; n < FRAME_MAX_LAYERS && settleAlive(ctx, &settle.places[n], &asked); n++) {
        if (settleHolds(&settle.places[n])) {
            upTo = n + 1;
        }
    }
    for (int n = places; n < FRAME_MAX_LAYERS; n++) {
        int leave = n >= upTo || out->count >= (uint32_t)ctx->maxLayerCount || out->count >= FRAME_MAX_LAYERS;
        settleRest(&settle.places[n], leave, &settle.put[n]);
        settle.settling[n] = 0;
        if (!leave) {
            out->order[out->count++] = (const XrCompositionLayerBaseHeader*)&settle.put[n];
            small = 1;
        }
    }
    layerStats.settleFrames += (uint32_t)small;
}

// Native: the curved picture as mlxr_pass_panel draws it (panel.vert): the
// surface's size and bend, and one eye's mvp, GL conventions (xr_math), with
// the model the picture's own pose. The surface is upstream's cylinder layer
// (axis a radius behind the picture, cylinderFit's scale when it would wrap
// too far), so the ray's hits (screenProject, curved) land on what is drawn.
int xrPictureCurved(XrCtx* ctx) {
    return ctx->cylinderSupported && effectiveCurvature(ctx) > 0.01f && roomEffective(ctx) <= 0;
}

int xrPictureProjected(XrCtx* ctx) {
    if (!ctx->cylinderSupported || ctx->launcher != LAUNCHER_NONE) {
        return 0;
    }
    if (ctx->split.live) {
        return xrSplitMostCurved(ctx) > SPLIT_FLAT;   // native (lane splitcurve-160)
    }
    // Native: a 3D source with its 3D off is one flat picture, a quad with nothing to draw between the video's frames
    return (ctx->stereoMode != DEPTH_MODE_OFF && ctx->stereoLive) || xrPictureCurved(ctx);
}

int xrChainWhole(const XrCtx* ctx) {
    return ctx->cylinderSupported && !ctx->split.flatOnly;
}

void xrCurveShape(XrCtx* ctx, float* width, float* height, float* radius) {
    float aspect = (float)ctx->videoHeight / (float)ctx->videoWidth;
    if (!xrPictureCurved(ctx)) {
        // Native: flat in 3D, the quad's size on a flat surface
        *width = ctx->screenWidth;
        *height = ctx->screenWidth * aspect;
        *radius = 0.0f;
        return;
    }
    float fit = cylinderFit(ctx->screenWidth, ctx->screenRadius);
    *width = ctx->screenWidth * fit;
    *height = ctx->screenWidth * aspect * fit;
    *radius = ctx->screenRadius;
}

void xrCurveMvp(XrFovf fov, XrPosef eye, XrPosef surface, float* mvp) {
    float proj[16], view[16], model[16], vp[16];
    projectionFromFov(proj, fov, 0.05f, 100.0f);
    viewFromPose(view, eye);
    Vec3 ex = { 1, 0, 0 }, ey = { 0, 1, 0 }, ez = { 0, 0, 1 };
    Vec3 x = quatRotate(surface.orientation, ex);
    Vec3 y = quatRotate(surface.orientation, ey);
    Vec3 z = quatRotate(surface.orientation, ez);
    model[0] = x.x;  model[1] = x.y;  model[2] = x.z;  model[3] = 0.0f;
    model[4] = y.x;  model[5] = y.y;  model[6] = y.z;  model[7] = 0.0f;
    model[8] = z.x;  model[9] = z.y;  model[10] = z.z; model[11] = 0.0f;
    model[12] = surface.position.x;
    model[13] = surface.position.y;
    model[14] = surface.position.z;
    model[15] = 1.0f;
    matMul(vp, proj, view);
    matMul(mvp, vp, model);
}
