// See xr_ipd.h. GPLv3.
#include "xr_ipd.h"

#include <math.h>
#include <string.h>

static float average(const IpdTrack* t) {
    float v[IPD_FRAMES];
    for (int i = 0; i < IPD_FRAMES; i++) {
        int at = i;
        for (; at > 0 && v[at - 1] > t->ring[i]; at--) {
            v[at] = v[at - 1];
        }
        v[at] = t->ring[i];
    }
    float sum = 0.0f;
    for (int i = IPD_TRIM; i < IPD_FRAMES - IPD_TRIM; i++) {
        sum += v[i];
    }
    return sum / (float)(IPD_FRAMES - 2 * IPD_TRIM);
}

int ipdStep(IpdTrack* t, int valid, float metres, int64_t now) {
    if (!valid || !(metres >= IPD_MIN_M && metres <= IPD_MAX_M)) {
        return 0;
    }
    if (t->count > 0 && now - t->goodNs > IPD_GAP_NS) {
        t->count = t->next = 0;
        t->away = 0;
    }
    t->goodNs = now;
    t->ring[t->next] = metres;
    t->next = (t->next + 1) % IPD_FRAMES;
    if (t->count < IPD_FRAMES) {
        t->count++;
    }
    if (t->count < IPD_FRAMES) {
        return 0;
    }
    float mean = average(t);
    if (t->to <= 0.0f) {
        t->from = t->to = t->said = mean;
        t->movedNs = now;
        return 1;
    }
    int away = mean > t->to + IPD_MOVE_M ? 1 : mean < t->to - IPD_MOVE_M ? -1 : 0;
    if (away != t->away) {
        t->away = away;
        t->awayNs = now;
    }
    else if (away != 0 && now - t->awayNs >= IPD_HOLD_NS) {
        t->from = ipdInUse(t, now);
        t->to = mean;
        t->movedNs = now;
        t->away = 0;
    }
    if (t->away == 0 && now - t->movedNs >= IPD_SAY_NS && fabsf(t->to - t->said) > IPD_MOVE_M) {
        t->said = t->to;
        return 1;
    }
    return 0;
}

float ipdInUse(const IpdTrack* t, int64_t now) {
    int64_t in = now - t->movedNs;
    if (in >= IPD_EASE_NS || t->from == t->to) {
        return t->to;
    }
    return in <= 0 ? t->from : t->from + (t->to - t->from) * ((float)in / (float)IPD_EASE_NS);
}

static float ipdOr(float ipd) {
    return ipd > 0.0f ? ipd : IPD_NOMINAL_M;
}

float ipdFarDisparity(float separation, float convergence, float shownWidth) {
    return 2.0f * separation * convergence * shownWidth;
}

float ipdSeparation(float separation, float convergence, float shownWidth, float ipd) {
    ipd = ipdOr(ipd);
    float s = separation * (ipd / IPD_NOMINAL_M);
    float far = ipdFarDisparity(s, convergence, shownWidth);
    return far > ipd ? s * (ipd / far) : s;
}

float ipdPairShift(float shift, float shownWidth, float ipd) {
    ipd = ipdOr(ipd);
    return shift > 0.0f && 2.0f * shift * shownWidth > ipd ? ipd / (2.0f * shownWidth) : shift;
}
