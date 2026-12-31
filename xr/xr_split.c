// Native (lane screens-160): [screen] split, the glue to the context. Two or
// three screens, flat ones each a quad layer on its own part of the picture's
// swapchain. Native (lane splitcurve-160): with one of them curved, all of them
// are drawn into the curved picture's projection layer instead (xr_session.c
// curveRecord), as SteamVR has no cylinder layers and shows one projection
// layer well; a curve and its radius are each screen's own, as upstream. As in Moonlight XR (xr_desktop.c and its use there), the selected
// screen stands in the context's own placement (screenPose, screenWidth), so
// the grabs, the corners, the Screen tab and the furniture work on it as they
// do on the single screen, which is set aside in ctx->split and comes back as
// it was. Native: the split shows only where it can (cogSplitWhy) and goes
// back to the single screen by itself; the furniture keeps a 16:9 screen's
// size on a narrow one. The arithmetic is core/xr_split.c's.
#include <string.h>

#include "xr_native.h"

static int bitOf(int mode) {
    return 1 << mode;
}

static float clampTo(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

// The heights the Size row's range stands for (a 16:9 picture's)
#define SPLIT_LOW (SCREEN_MIN_WIDTH * 9.0f / 16.0f)
#define SPLIT_HIGH (SCREEN_MAX_WIDTH * 9.0f / 16.0f)

static int regionPx(const XrCtx* ctx, int i) {
    int x, w;
    splitRegion(ctx->split.live, i, ctx->videoWidth, &x, &w);
    return w > 0 ? w : 1;
}

int xrScreenPictureWidth(const XrCtx* ctx) {
    return ctx->split.live ? regionPx(ctx, ctx->split.layout[ctx->split.live].selected) : ctx->videoWidth;
}

float xrScreenHeight(const XrCtx* ctx) {
    return ctx->screenWidth * (float)ctx->videoHeight / (float)xrScreenPictureWidth(ctx);
}

float xrScreenFrameWidth(const XrCtx* ctx) {
    if (!ctx->split.live) {
        return ctx->screenWidth;
    }
    float wide = xrScreenHeight(ctx) * 16.0f / 9.0f;
    return wide > ctx->screenWidth ? wide : ctx->screenWidth;
}

float xrStatsFrameWidth(const XrCtx* ctx) {
    if (!ctx->split.live) {
        return ctx->screenWidth;
    }
    SplitLayout start;
    splitArrange(&start, ctx->split.live, (float)ctx->videoWidth / (float)ctx->videoHeight);
    float shape = (float)regionPx(ctx, start.selected) / (float)ctx->videoHeight;
    return start.at[start.selected].height * fmaxf(16.0f / 9.0f, shape);
}

// The selected screen out of the context into its arrangement, and back
static void pull(XrCtx* ctx) {
    SplitLayout* l = &ctx->split.layout[ctx->split.live];
    l->at[l->selected].pose = ctx->screenPose;
    l->at[l->selected].height = xrScreenHeight(ctx);
    l->at[l->selected].radius = ctx->screenRadius;
}

static void push(XrCtx* ctx) {
    const SplitLayout* l = &ctx->split.layout[ctx->split.live];
    const SplitScreen* s = &l->at[l->selected];
    ctx->screenPose = s->pose;
    ctx->screenWidth = s->height * (float)regionPx(ctx, l->selected) / (float)ctx->videoHeight;
    ctx->screenRadius = s->radius > 0.0f ? s->radius : splitRadius(s->pose, s->curve);
    ctx->screenTurnSet = 0;
    ctx->lockActive = 0;
}

static int splitBent(const SplitLayout* l, int mode) {
    int bent = 0;
    for (int i = 0; i < splitCount(mode); i++) {
        bent |= l->at[i].curve > SPLIT_FLAT;
    }
    return bent;
}

static float aspectOf(const XrCtx* ctx) {
    return (float)ctx->videoWidth / (float)ctx->videoHeight;
}

// The arrangement of ours, for the picture's shape now and round the curves its screens have
static void arrange(XrCtx* ctx, int mode) {
    SplitLayout* l = &ctx->split.layout[mode];
    if (!(l->at[0].height > 0.0f)) {
        l->selected = splitCount(mode) == 3 ? 1 : 0;
    }
    splitRearrange(l, mode, aspectOf(ctx), ctx->split.heading[mode]);
}

// Native (lane splitcurve-160): whether the user has moved, turned or sized a screen, by where they stand: a curve
// alone, a recentre or a grip let go where it was leave the arrangement ours
static int placed(XrCtx* ctx) {
    XrSplit* p = &ctx->split;
    int mode = p->live;
    pull(ctx);
    if (!(p->own & bitOf(mode)) && !splitIsArranged(&p->layout[mode], mode, aspectOf(ctx), p->heading[mode])) {
        p->own |= bitOf(mode);
    }
    return (p->own & bitOf(mode)) != 0;
}

int xrSplitHold(XrCtx* ctx) {
    XrSplit* p = &ctx->split;
    int mode = p->live;
    if (!mode) {
        return 0;
    }
    pull(ctx);
    // What was moved and not yet written is the arrangement's, or the single screen's from before
    if (ctx->poseDirty && placed(ctx)) {
        p->dirty |= bitOf(mode);
    }
    ctx->poseDirty = p->singleDirty;
    p->singleDirty = 0;
    p->live = 0;
    ctx->screenPose = p->pose;
    ctx->screenWidth = p->width;
    ctx->screenRadius = p->radius;
    ctx->widthKept[SCREEN_SLOT_SHOWN].at[0] = p->kept[0];
    ctx->widthKept[SCREEN_SLOT_SHOWN].at[1] = p->kept[1];
    ctx->screenTurnSet = 0;
    ctx->lockActive = 0;
    return mode;
}

void xrSplitRelease(XrCtx* ctx, int mode) {
    XrSplit* p = &ctx->split;
    if (mode <= SPLIT_OFF || mode >= SPLIT_MODES || p->live) {
        return;
    }
    p->pose = ctx->screenPose;
    p->width = ctx->screenWidth;
    p->radius = ctx->screenRadius;
    p->size = xrScreenSize(ctx, SCREEN_SLOT_SHOWN);
    p->kept[0] = ctx->widthKept[SCREEN_SLOT_SHOWN].at[0];
    p->kept[1] = ctx->widthKept[SCREEN_SLOT_SHOWN].at[1];
    p->singleDirty = ctx->poseDirty;
    ctx->poseDirty = 0;
    // Native (lane splitcurve-160): places kept from before "auto" that only a recentre had written are ours
    SplitLayout* l = &p->layout[mode];
    float heading = splitHeading(l, mode);
    if ((p->own & bitOf(mode)) && !splitBent(l, mode) && splitIsArranged(l, mode, aspectOf(ctx), heading)) {
        p->own &= ~bitOf(mode);
        p->heading[mode] = heading;
    }
    // Nobody has moved it: as it starts, for the picture's shape now
    if (!(p->own & bitOf(mode))) {
        arrange(ctx, mode);
    }
    p->live = mode;
    push(ctx);
}

// The selected screen written into its arrangement and the order looked at again. Not while
// something is held: a screen carried past another changes places with it as it is let go,
// so no quad takes another's place in the frame's list under the hand.
static void settle(XrCtx* ctx) {
    pull(ctx);
    if (ctx->grabMode == GRAB_NONE && ctx->cogDragSlider < 0) {
        SplitPlace places[SPLIT_MAX];
        int count = splitCount(ctx->split.live);
        for (int i = 0; i < count; i++) {
            xrSplitPlace(ctx, i, &places[i]);
        }
        splitOrder(places, count, ctx->split.order);
    }
}

void xrSplitStep(XrCtx* ctx) {
    XrSplit* p = &ctx->split;
    int mode = p->want;
    if (mode == SPLIT_OFF && !p->live) {
        return;
    }
    if (mode != SPLIT_OFF && (!ctx->placementValid || ctx->launcher != LAUNCHER_NONE || ctx->videoWidth < 16
                              || ctx->videoHeight < 16 || ctx->roomHoldingScreen || xrSplitWhy(ctx) != COG_LIVE)) {
        mode = SPLIT_OFF;
    }
    if (mode == p->live) {
        if (mode) settle(ctx);
        return;
    }
    if (ctx->grabMode == GRAB_MOVE || ctx->grabMode == GRAB_RESIZE) {
        ctx->grabMode = GRAB_NONE;
        ctx->poseDirty = 1;
    }
    int was = xrSplitHold(ctx);
    xrSplitRelease(ctx, mode);
    p->pointed = 0;
    if (mode) {
        ctx->pictureFade = 0.0f;   // a split picture's edges are not faded
        p->pointed = p->layout[mode].selected;
        settle(ctx);
    }
    LOGEV("split screen: %s to %s, the single screen at %.2f %.2f %.2f, %.2f m wide", splitName(was), splitName(mode),
          mode ? p->pose.position.x : ctx->screenPose.position.x, mode ? p->pose.position.y : ctx->screenPose.position.y,
          mode ? p->pose.position.z : ctx->screenPose.position.z, mode ? p->width : ctx->screenWidth);
}

const char* splitName(int mode) {
    static const char* const NAMES[SPLIT_MODES] = { "off", "two", "three", "wide centre" };
    return NAMES[mode > 0 && mode < SPLIT_MODES ? mode : 0];
}

float xrSplitCurve(const XrCtx* ctx, int i) {
    return !ctx->split.live || ctx->split.flatOnly || !ctx->cylinderSupported ? 0.0f
         : ctx->split.layout[ctx->split.live].at[i].curve;
}

float xrSplitMostCurved(const XrCtx* ctx) {
    float most = 0.0f;
    for (int i = 0; ctx->split.live && i < splitCount(ctx->split.live); i++) {
        most = fmaxf(most, xrSplitCurve(ctx, i));
    }
    return most;
}

void xrSplitBend(XrCtx* ctx, float curve) {
    SplitLayout* l = &ctx->split.layout[ctx->split.live];
    if (!ctx->split.live) {
        return;
    }
    int own = placed(ctx);
    l->at[l->selected].curve = curve;
    if (own) {
        ctx->screenRadius = splitRadius(ctx->screenPose, curve);
    }
    else {
        // Where we put them, their edges stay in step with the drag. The menu keeps its place through one.
        arrange(ctx, ctx->split.live);
        push(ctx);
    }
    ctx->split.dirty |= bitOf(ctx->split.live);   // written once the row is let go (xrSplitSave)
}

void xrSplitBar(const SplitPlace* at, BarFrame* bar) {
    memset(bar, 0, sizeof(*bar));
    bar->pose = at->pose;
    bar->width = fmaxf(at->width, at->height * 16.0f / 9.0f);
    bar->height = at->height;
    if (at->radius > 0.0f) {
        // On the bend, under the screen as drawn, and no further round than the bend goes
        float fit = cylinderFit(at->width, at->radius);
        bar->curved = 1;
        bar->radius = at->radius;
        bar->width = fminf(bar->width * fit, CYLINDER_MAX_ANGLE * at->radius);
        bar->height *= fit;
    }
}

void xrSplitSurface(const XrCtx* ctx, int k, SplitPlace* at, float uv[4]) {
    int i = ctx->split.order[k], x, w;
    xrSplitPlace(ctx, i, at);
    float fit = at->radius > 0.0f ? cylinderFit(at->width, at->radius) : 1.0f;
    at->width *= fit;
    at->height *= fit;
    splitRegion(ctx->split.live, i, ctx->videoWidth, &x, &w);
    xrPictureCrop(ctx, uv);
    uv[0] += uv[2] * (float)x / (float)ctx->videoWidth;
    uv[2] *= (float)w / (float)ctx->videoWidth;
}

void xrSplitPlace(const XrCtx* ctx, int i, SplitPlace* place) {
    const SplitLayout* l = &ctx->split.layout[ctx->split.live];
    place->radius = 0.0f;
    if (!ctx->split.live || i == l->selected || i < 0 || i >= splitCount(ctx->split.live)) {
        place->pose = ctx->screenPose;
        place->width = ctx->screenWidth;
        place->height = xrScreenHeight(ctx);
        if (ctx->split.live && xrSplitCurve(ctx, l->selected) > SPLIT_FLAT) {
            place->radius = ctx->screenRadius;
        }
        return;
    }
    if (xrSplitCurve(ctx, i) > SPLIT_FLAT) {
        place->radius = l->at[i].radius > 0.0f ? l->at[i].radius : splitRadius(l->at[i].pose, l->at[i].curve);
    }
    place->pose = l->at[i].pose;
    place->height = l->at[i].height;
    place->width = place->height * (float)regionPx(ctx, i) / (float)ctx->videoHeight;
}

int xrSplitHit(const XrCtx* ctx, XrPosef aim, float* u, float* v) {
    SplitPlace places[SPLIT_MAX];
    int count = splitCount(ctx->split.live);
    if (!ctx->split.live) {
        return -1;
    }
    for (int i = 0; i < count; i++) {
        xrSplitPlace(ctx, i, &places[i]);
    }
    return splitHit(places, ctx->split.order, count, aim, u, v);
}

int xrSplitSelected(const XrCtx* ctx) {
    return ctx->split.live ? ctx->split.layout[ctx->split.live].selected : 0;
}

void xrSplitSelect(XrCtx* ctx, int i) {
    XrSplit* p = &ctx->split;
    if (!p->live || i < 0 || i >= splitCount(p->live) || i == p->layout[p->live].selected) {
        return;
    }
    pull(ctx);
    p->layout[p->live].selected = i;
    push(ctx);
    LOGI("split screen: screen %d of %d selected", i + 1, splitCount(p->live));
}

void xrSplitRecentre(XrCtx* ctx, float yaw) {
    XrSplit* p = &ctx->split;
    if (!p->live) {
        return;
    }
    if (placed(ctx)) {
        splitRecentre(&p->layout[p->live], p->live, yaw);
    }
    else {
        p->heading[p->live] = yaw;
        arrange(ctx, p->live);
    }
    push(ctx);
    ctx->grabMode = GRAB_NONE;
    ctx->poseDirty = 0;
    p->dirty |= bitOf(p->live);
}

void xrSplitReset(XrCtx* ctx) {
    XrSplit* p = &ctx->split;
    if (!p->live) {
        return;
    }
    for (int i = 0; i < SPLIT_MAX; i++) {
        p->layout[p->live].at[i].curve = 0.0f;
    }
    p->heading[p->live] = 0.0f;
    arrange(ctx, p->live);
    push(ctx);
    ctx->grabMode = GRAB_NONE;
    ctx->poseDirty = 0;
    p->own &= ~bitOf(p->live);
    p->dirty |= bitOf(p->live);
    LOGEV("split screen: the screens back as they start");
}

XrQuaternionf xrSplitFacing(const XrCtx* ctx) {
    if (!ctx->split.live) {
        return ctx->screenPose.orientation;
    }
    return axisAngleQuat((Vec3){ 0.0f, 1.0f, 0.0f }, splitHeading(&ctx->split.layout[ctx->split.live], ctx->split.live));
}

int xrSplitMoved(XrCtx* ctx) {
    XrSplit* p = &ctx->split;
    if (!p->live) {
        return 0;
    }
    if (ctx->poseDirty) {
        if (placed(ctx)) {
            p->dirty |= bitOf(p->live);
        }
        ctx->poseDirty = 0;
    }
    return 1;
}

// ---- config.ini ----

static char* textOf(Settings* s, int mode) {
    return mode == SPLIT_TWO ? s->split_two : mode == SPLIT_THREE ? s->split_three : s->split_wide;
}

_Static_assert(sizeof(((Settings*)0)->split_two) == SPLIT_TEXT_MAX && sizeof(((Settings*)0)->split_three) == SPLIT_TEXT_MAX
               && sizeof(((Settings*)0)->split_wide) == SPLIT_TEXT_MAX, "a split's text fits its setting");

void xrSplitFromSettings(XrCtx* ctx, const Settings* s) {
    XrSplit* p = &ctx->split;
    xrSplitHold(ctx);
    p->want = s->screen_split > SPLIT_OFF && s->screen_split < SPLIT_MODES ? s->screen_split : SPLIT_OFF;
    p->own = p->dirty = 0;
    memset(p->layout, 0, sizeof(p->layout));
    memset(p->heading, 0, sizeof(p->heading));
    for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
        const char* text = textOf((Settings*)s, m);
        if (splitParse(text, m, &p->layout[m])) {
            p->own |= bitOf(m);
            for (int i = 0; i < splitCount(m); i++) {
                float was = p->layout[m].at[i].height;
                p->layout[m].at[i].height = clampTo(was, SPLIT_LOW, SPLIT_HIGH);
                p->layout[m].at[i].radius *= p->layout[m].at[i].height / was;
            }
        }
        else if (text[0] != 0 && !splitParseAuto(text, m, &p->layout[m], &p->heading[m])) {
            LOGW("split screen: the places kept for %s cannot be read, the screens start as they do", splitName(m));
        }
    }
}

int xrSplitSave(XrCtx* ctx, Settings* s) {
    XrSplit* p = &ctx->split;
    if (!p->dirty || ctx->cogDragSlider >= 0) {
        return 0;
    }
    for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
        if (p->dirty & bitOf(m)) {
            char* text = textOf(s, m);
            text[0] = 0;
            if (p->own & bitOf(m)) {
                splitFormat(&p->layout[m], m, text, SPLIT_TEXT_MAX);
            }
            else {
                splitFormatAuto(&p->layout[m], m, p->heading[m], text, SPLIT_TEXT_MAX);
            }
        }
    }
    p->dirty = 0;
    return 1;
}
