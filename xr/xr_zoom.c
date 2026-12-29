// Zoom and pan (PLAN 4b.6): a part of the picture fills the screen. The state
// is the context's zoomPct, zoomX and zoomY (config.ini's [display] zoom,
// zoom_x and zoom_y, remembered per PC and app with the layout); the arithmetic
// is xr_layout.c's. The warp pass draws the part (warp.frag), the pointer is
// mapped back through it (xrDepthPointerUv) and the glow samples it
// (xr_ambilight.c). GPLv3.
#include <string.h>

#include "xr_native.h"

static int clampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

void xrZoomRect(const XrCtx* ctx, float rect[4]) {
    if (ctx->zoomPct < ZOOM_MIN_PCT) {
        // Never set (a context nothing applied the settings to): the whole picture
        rect[0] = rect[1] = 0.0f;
        rect[2] = rect[3] = 1.0f;
        return;
    }
    zoomRect(ctx->zoomPct, ctx->zoomX, ctx->zoomY, rect);
}

// Native (lane picture-160): the crop's part of the picture as shown, all of it with no crop
void xrPictureCrop(const XrCtx* ctx, float rect[4]) {
    rect[0] = rect[1] = 0.0f;
    rect[2] = rect[3] = 1.0f;
    if (ctx->picWidth > 0 && ctx->picHeight > 0) {
        rect[0] = (float)ctx->cropX / (float)ctx->picWidth;
        rect[1] = (float)ctx->cropY / (float)ctx->picHeight;
        rect[2] = (float)ctx->videoWidth / (float)ctx->picWidth;
        rect[3] = (float)ctx->videoHeight / (float)ctx->picHeight;
    }
}

void xrPictureFull(const XrCtx* ctx, int* w, int* h) {
    int cropped = ctx->picWidth > 0 && ctx->picHeight > 0;
    *w = cropped ? ctx->picWidth : ctx->videoWidth;
    *h = cropped ? ctx->picHeight : ctx->videoHeight;
}

void xrPictureSent(const XrCtx* ctx, int* w, int* h) {
    xrPictureFull(ctx, w, h);
    if (ctx->pictureShape && ctx->frameWidth > 0) {
        *w = ctx->frameWidth;
        *h = ctx->frameHeight;
    }
}

void xrPicturePart(const XrCtx* ctx, float rect[4]) {
    float crop[4], zoom[4];
    xrPictureCrop(ctx, crop);
    xrZoomRect(ctx, zoom);
    pictureCropZoom(crop, zoom, rect);
}

void xrPictureDraw(const XrCtx* ctx, float rect[4]) {
    float crop[4], zoom[4];
    xrPictureCrop(ctx, crop);
    xrZoomRect(ctx, zoom);
    pictureCropDraw(crop, zoom, rect);
}

void xrPictureOpaque(const XrCtx* ctx, float w, float h, float* innerW, float* innerH) {
    // Native (lane looks-160): and a box inside the rounded corners, 1 - 1/sqrt(2) of their radius in
    float share = fmaxf(ctx->pictureFade, 0.3f * ctx->pictureCorner);
    float cut = share > 0.0f ? 2.0f * share * fminf(w, h) : 0.0f;
    *innerW = fmaxf(w - cut, 0.0f);
    *innerH = fmaxf(h - cut, 0.0f);
}

void xrZoomPointer(const XrCtx* ctx, float* u, float* v) {
    float rect[4];
    xrPicturePart(ctx, rect);
    zoomPointerUv(rect, u, v);
}

void xrZoomFromSettings(XrCtx* ctx, const Settings* s) {
    ctx->zoomPct = clampInt(s->zoom, ZOOM_MIN_PCT, ZOOM_MAX_PCT);
    ctx->zoomX = clampInt(s->zoom_x, ZOOM_PAN_MIN, ZOOM_PAN_MAX);
    ctx->zoomY = clampInt(s->zoom_y, ZOOM_PAN_MIN, ZOOM_PAN_MAX);
}

void xrZoomToSettings(const XrCtx* ctx, Settings* s) {
    if (ctx->zoomPct < ZOOM_MIN_PCT) {
        return;
    }
    s->zoom = ctx->zoomPct;
    s->zoom_x = ctx->zoomX;
    s->zoom_y = ctx->zoomY;
}

int xrZoomSync(XrCtx* ctx, Settings* s) {
    if (ctx->zoomPct < ZOOM_MIN_PCT) {
        return 0;
    }
    if (s->zoom == ctx->zoomPct && s->zoom_x == ctx->zoomX && s->zoom_y == ctx->zoomY) {
        return 0;
    }
    xrZoomToSettings(ctx, s);
    return 1;
}

int xrZoomStep(XrCtx* ctx, int dir) {
    if (ctx == NULL) {
        return 0;
    }
    int was = ctx->zoomPct < ZOOM_MIN_PCT ? ZOOM_MIN_PCT : ctx->zoomPct;
    int wasX = ctx->zoomPct < ZOOM_MIN_PCT ? ZOOM_PAN_DEFAULT : ctx->zoomX;
    int wasY = ctx->zoomPct < ZOOM_MIN_PCT ? ZOOM_PAN_DEFAULT : ctx->zoomY;
    int pct = zoomStepPct(was, dir);
    int cx = ZOOM_PAN_DEFAULT, cy = ZOOM_PAN_DEFAULT;
    if (dir != 0) {
        // Aimed: the picture point under the pointer stays under it. With the
        // pointer not on the screen, the middle of the view.
        float hu = ctx->zoomHitValid ? ctx->zoomHitU : 0.5f;
        float hv = ctx->zoomHitValid ? ctx->zoomHitV : 0.5f;
        hu = hu < 0.0f ? 0.0f : (hu > 1.0f ? 1.0f : hu);
        hv = hv < 0.0f ? 0.0f : (hv > 1.0f ? 1.0f : hv);
        zoomAnchorCentre(was, wasX, wasY, pct, hu, hv, &cx, &cy);
    }
    if (pct == ctx->zoomPct && cx == ctx->zoomX && cy == ctx->zoomY) {
        return 0;
    }
    ctx->zoomPct = pct;
    ctx->zoomX = cx;
    ctx->zoomY = cy;
    LOGEV("zoom %d%% centred %d,%d%s", pct, cx, cy, dir == 0 ? " (reset)" : "");
    return 1;
}
