// Native (lane detect-160): the stream's resolution against the screen it is on (core/xr_fitres.h), for the screen
// there is: the crop, the zoom, a split's screens and a pair's eye as the picture is shown now. GPLv3.
#include "xr_native.h"
#include "xr_depth.h"
#include "xr_fitres.h"
#include "settings.h"

#include <math.h>
#include <string.h>

// An eye's image as SteamVR recommends it, which is what the picture is drawn into or sampled down to; its render
// resolution setting moves it
static float fitRatio(XrCtx* ctx, const XrView* view) {
    float across = fitPxPerDeg(ctx->recommendedEyeWidth, view->fov.angleLeft, view->fov.angleRight);
    float down = fitPxPerDeg(ctx->recommendedEyeHeight, view->fov.angleDown, view->fov.angleUp);
    Vec3 eye = { view->pose.position.x, view->pose.position.y, view->pose.position.z };
    // What of the frame one eye is shown
    float part[4], shown[4];
    xrPicturePart(ctx, part);
    videoShownRect(pairShownSource(ctx->stereoMode, ctx->stereoSource, ctx->drawnEyes), part, shown);
    float px = (float)ctx->frameWidth * shown[2] * (float)ctx->frameHeight * shown[3];
    // A split's largest screen decides, as for the supersampled image
    int split = ctx->split.live, count = split ? splitCount(split) : 1;
    float least = 0.0f;
    for (int i = 0; i < count; i++) {
        SplitPlace at = { ctx->screenPose, ctx->screenWidth, xrScreenHeight(ctx), xrPictureCurved(ctx) ? ctx->screenRadius : 0.0f };
        int x, w = ctx->videoWidth;
        if (split) {
            xrSplitPlace(ctx, i, &at);
            splitRegion(split, i, ctx->videoWidth, &x, &w);
        }
        float covers = fitShown(eye, &at, across, down);
        float ratio = covers > 0.0f ? sqrtf(px * (float)w / (float)ctx->videoWidth) / covers : 0.0f;
        if (i == 0 || ratio < least) least = ratio;
    }
    return least;
}

void xrFitLook(XrCtx* ctx, const Settings* s, const XrView* view) {
    struct XrFit* f = &ctx->fit;
    if (ctx->frameWidth <= 0 || ctx->frameHeight <= 0 || ctx->videoWidth <= 0) {
        memset(f, 0, sizeof(*f));
        return;
    }
    f->ratio = fitRatio(ctx, view);
    f->verdict = fitJudge(f->ratio, (FitVerdict)f->verdict);
    if (f->verdict == FIT_OK) {
        return;
    }
    // The sizes the Settings page lists for the stream's shape, but for those it greys
    enum { MOST = 16 };
    int list[MOST], n = 0;
    FitSize sizes[MOST];
    int count = settings_aspect_presets(settings_aspect_nearest(ctx->frameWidth, ctx->frameHeight), list, MOST);
    for (int i = 0; i < count && i < MOST; i++) {
        const SettingsResolution* r = &SETTINGS_RESOLUTION_PRESETS[list[i]];
        if (settings_resolution_limit(r->width, r->height, s->codec == 3) != SETTINGS_SIZE_OK) continue;   // 3: H.264
        sizes[n] = (FitSize){ r->width, r->height };
        list[n++] = list[i];
    }
    int pick = fitPick((FitVerdict)f->verdict, f->ratio, ctx->frameWidth, ctx->frameHeight, sizes, n);
    if (pick < 0) {
        f->verdict = FIT_OK;
        return;
    }
    f->preset = list[pick];
}

void xrFitText(const XrCtx* ctx, int advice, char* buf, size_t cap) {
    const SettingsResolution* r = &SETTINGS_RESOLUTION_PRESETS[ctx->fit.verdict != FIT_OK ? ctx->fit.preset : 0];
    (advice ? fitAdvice : fitStatsLine)((FitVerdict)ctx->fit.verdict, r->label, r->width, r->height, buf, cap);
}
