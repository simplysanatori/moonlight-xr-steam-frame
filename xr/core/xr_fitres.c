// See xr_fitres.h. GPLv3.
#include "xr_fitres.h"

#include <math.h>
#include <stdio.h>

#define DEG (180.0f / 3.14159265f)
#define STEPS 16

float fitPxPerDeg(int pixels, float from, float to) {
    float deg = (to - from) * DEG;
    return pixels > 0 && deg > 1.0f ? (float)pixels / deg : 0.0f;
}

// The degrees a line on the screen spans, in steps, so a bend is followed
static float span(Vec3 eye, const SplitPlace* s, int down) {
    float deg = 0.0f;
    Vec3 last = { 0, 0, 0 };
    for (int i = 0; i <= STEPS; i++) {
        float at = (float)i / (float)STEPS;
        Vec3 p = screenPoint(down ? 0.5f : at, down ? at : 0.5f, s->pose, s->width, s->height, s->radius, s->radius > 0.0f);
        p.x -= eye.x;
        p.y -= eye.y;
        p.z -= eye.z;
        if (i > 0) {
            Vec3 c = vecCross(last, p);
            deg += atan2f(sqrtf(vecDot(c, c)), vecDot(last, p)) * DEG;
        }
        last = p;
    }
    return deg;
}

float fitShown(Vec3 eye, const SplitPlace* screen, float acrossPxDeg, float downPxDeg) {
    if (!(screen->width > 0.0f) || !(screen->height > 0.0f) || !(acrossPxDeg > 0.0f) || !(downPxDeg > 0.0f)) {
        return 0.0f;
    }
    float shown = sqrtf(span(eye, screen, 0) * acrossPxDeg * span(eye, screen, 1) * downPxDeg);
    return isfinite(shown) ? shown : 0.0f;
}

FitVerdict fitJudge(float ratio, FitVerdict was) {
    if (!(ratio > 0.0f)) {
        return FIT_OK;
    }
    if (ratio > (was == FIT_MORE ? FIT_MORE_OFF : FIT_MORE_AT)) {
        return FIT_MORE;
    }
    return ratio < (was == FIT_FEWER ? FIT_FEWER_OFF : FIT_FEWER_AT) ? FIT_FEWER : FIT_OK;
}

int fitPick(FitVerdict v, float ratio, int w, int h, const FitSize* sizes, int count) {
    if (v == FIT_OK || w <= 0 || h <= 0) {
        return -1;
    }
    double now = (double)w * h, shape = (double)w / h;
    int least = -1, most = -1;   // the smallest with enough pixels, and the largest
    for (int i = 0; i < count; i++) {
        double px = (double)sizes[i].w * sizes[i].h, other = (double)sizes[i].w / sizes[i].h;
        if (fabs(other / shape - 1.0) > 0.05) {
            continue;
        }
        int enough = ratio * sqrt(px / now) >= (v == FIT_MORE ? FIT_MORE_TO : FIT_FEWER_TO);
        if (enough && (least < 0 || px < (double)sizes[least].w * sizes[least].h)) least = i;
        if (most < 0 || px > (double)sizes[most].w * sizes[most].h) most = i;
    }
    int pick = least >= 0 || v == FIT_MORE ? least : most;
    if (pick < 0) {
        return -1;
    }
    double px = (double)sizes[pick].w * sizes[pick].h;
    return (v == FIT_MORE ? px * 1.3 <= now : px >= now * 1.3) ? pick : -1;
}

void fitStatsLine(FitVerdict v, const char* name, int w, int h, char* buf, size_t cap) {
    if (cap == 0) {
        return;
    }
    buf[0] = '\0';
    if (v != FIT_OK) {
        snprintf(buf, cap, v == FIT_MORE ? "At this screen size, %s (%dx%d) is enough"
                                         : "At this screen size, %s (%dx%d) would be sharper", name, w, h);
    }
}

void fitAdvice(FitVerdict v, const char* name, int w, int h, char* buf, size_t cap) {
    if (cap == 0) {
        return;
    }
    buf[0] = '\0';
    if (v == FIT_MORE) {
        snprintf(buf, cap, "The stream has more pixels than this screen size shows. %s (%dx%d) is enough.", name, w, h);
    }
    else if (v == FIT_FEWER) {
        snprintf(buf, cap, "The stream has too few pixels for this screen size. %s (%dx%d) would be sharper.", name, w, h);
    }
}
