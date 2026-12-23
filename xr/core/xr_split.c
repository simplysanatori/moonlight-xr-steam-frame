// Native (lane screens-160): see xr_split.h
#include "xr_split.h"

#include <stdio.h>
#include <string.h>

#define DEG (float)(M_PI / 180.0)

int splitCount(int mode) {
    return mode == SPLIT_TWO ? 2 : mode == SPLIT_THREE || mode == SPLIT_WIDE ? 3 : 1;
}

static int edgeOf(int mode, int i, int w) {
    // The centre half whole, with a quarter on either side
    if (mode == SPLIT_WIDE && (i == 1 || i == 2)) {
        return (2 * i - 1) * w / 4;
    }
    return i * w / splitCount(mode);
}

void splitRegion(int mode, int i, int pictureW, int* x, int* w) {
    *x = edgeOf(mode, i, pictureW);
    *w = edgeOf(mode, i + 1, pictureW) - *x;
}

float splitU(int mode, int i, int pictureW, float u) {
    int x, w;
    splitRegion(mode, i, pictureW, &x, &w);
    return ((float)x + (float)w * fminf(1.0f, fmaxf(0.0f, u))) / (float)pictureW;
}

float splitLocalU(int mode, int i, int pictureW, float u) {
    int x, w;
    splitRegion(mode, i, pictureW, &x, &w);
    return (u * (float)pictureW - (float)x) / (float)w;
}

#define CURVE_LEAST 0.01f        // flat under it, as the single screen (xrPictureCurved)
#define CURVE_NEAREST_M 0.3f

static float radiusAt(float distance, float curve) {
    float d = distance > CURVE_NEAREST_M ? distance : CURVE_NEAREST_M;
    return d * (1.0f + 3.0f * (1.0f - fminf(curve, 1.0f)));
}

float splitRadius(XrPosef pose, float curve) {
    XrVector3f p = pose.position;
    return curve > CURVE_LEAST ? radiusAt(sqrtf(p.x * p.x + p.y * p.y + p.z * p.z), curve) : 0.0f;
}

// The seat is the middle of a circle this far round, and the screens' edges
// are on it: screens side by side that touch, whatever their widths and curve.
// The width they take of it is Moonlight XR's.
#define ARRANGE_RADIUS_M 2.4f
#define ARRANGE_SPAN_TWO 1.48f
#define ARRANGE_SPAN_THREE 1.86f
// A tall picture is held to a height that is still looked at rather than up at
#define ARRANGE_HEIGHT_MAX_M 1.9f

static XrPosef facing(float yaw, float distance) {
    XrPosef p;
    p.orientation = axisAngleQuat((Vec3){ 0, 1, 0 }, yaw);
    p.position = (XrVector3f){ -distance * sinf(yaw), 0.0f, -distance * cosf(yaw) };
    return p;
}

// How far off a curved screen's middle is for its edges to be on the circle, and half the angle it takes of it. The
// edges come toward the seat from the tangent there, so it is further off than a flat one, up to on the circle
// itself with the most curve.
static float curvedReach(float width, float curve, float* half) {
    float lo = CURVE_NEAREST_M, hi = ARRANGE_RADIUS_M, x = 0.0f, z = 0.0f;
    for (int i = 0; i < 32; i++) {
        float d = 0.5f * (lo + hi), r = radiusAt(d, curve), a = 0.5f * width / r;
        x = r * sinf(a);
        z = d - r * (1.0f - cosf(a));
        if (x * x + z * z > ARRANGE_RADIUS_M * ARRANGE_RADIUS_M) hi = d;
        else lo = d;
    }
    *half = atan2f(x, z);
    return 0.5f * (lo + hi);
}

void splitArrange(SplitLayout* layout, int mode, float aspect, float curve) {
    memset(layout, 0, sizeof(*layout));
    int count = splitCount(mode);
    layout->selected = count == 3 ? 1 : 0;
    if (!(aspect > 0.01f)) {
        aspect = 16.0f / 9.0f;
    }
    float total = ARRANGE_RADIUS_M * (count == 3 ? ARRANGE_SPAN_THREE : ARRANGE_SPAN_TWO);
    if (total > ARRANGE_HEIGHT_MAX_M * aspect) {
        total = ARRANGE_HEIGHT_MAX_M * aspect;
    }
    float half[SPLIT_MAX], reach[SPLIT_MAX], sum = 0.0f;
    for (int i = 0; i < count; i++) {
        // In twelfths, which both thirds and quarters are whole in
        int x, w;
        splitRegion(mode, i, 12, &x, &w);
        half[i] = asinf(total * (float)w / 12.0f / (2.0f * ARRANGE_RADIUS_M));
        reach[i] = ARRANGE_RADIUS_M * cosf(half[i]);
        if (curve > CURVE_LEAST) {
            reach[i] = curvedReach(total * (float)w / 12.0f, curve, &half[i]);
        }
        sum += 2.0f * half[i];
    }
    float left = sum * 0.5f;
    for (int i = 0; i < count; i++) {
        layout->at[i].pose = facing(left - half[i], reach[i]);
        layout->at[i].height = total / aspect;
        left -= 2.0f * half[i];
    }
}

static int middleOf(const SplitLayout* layout, int mode, float* x, float* z) {
    *x = *z = 0.0f;
    for (int i = 0; i < splitCount(mode); i++) {
        // Directions, not places: one pushed far out does not carry the rest
        float px = layout->at[i].pose.position.x, pz = layout->at[i].pose.position.z;
        float d = sqrtf(px * px + pz * pz);
        if (d > 1e-3f) {
            *x += px / d;
            *z += pz / d;
        }
    }
    return *x * *x + *z * *z > 1e-4f;
}

float splitHeading(const SplitLayout* layout, int mode) {
    float x, z;
    return middleOf(layout, mode, &x, &z) ? atan2f(-x, -z) : 0.0f;
}

void splitRecentre(SplitLayout* layout, int mode, float yaw) {
    float x, z;
    if (!middleOf(layout, mode, &x, &z)) {
        return;
    }
    XrQuaternionf turn = axisAngleQuat((Vec3){ 0, 1, 0 }, yaw - atan2f(-x, -z));
    for (int i = 0; i < splitCount(mode); i++) {
        XrPosef* p = &layout->at[i].pose;
        Vec3 at = quatRotate(turn, (Vec3){ p->position.x, p->position.y, p->position.z });
        p->position = (XrVector3f){ at.x, at.y, at.z };
        p->orientation = quatNorm(quatMul(turn, p->orientation));
    }
}

void splitOrder(const SplitLayout* layout, int mode, int order[SPLIT_MAX]) {
    int count = splitCount(mode);
    float d[SPLIT_MAX];
    for (int i = 0; i < SPLIT_MAX; i++) {
        XrVector3f p = layout->at[i].pose.position;
        order[i] = i;
        d[i] = sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
    }
    for (int i = 1; i < count; i++) {
        for (int k = i; k > 0 && d[order[k]] > d[order[k - 1]] + SPLIT_LEVEL_M; k--) {
            int t = order[k];
            order[k] = order[k - 1];
            order[k - 1] = t;
        }
    }
}

int splitHit(const SplitPlace* places, const int* order, int count, XrPosef aim, float* u, float* v) {
    for (int k = count - 1; k >= 0; k--) {
        const SplitPlace* p = &places[order[k]];
        float pu, pv;
        if (screenProject(aim, p->pose, p->width, p->height, p->radius, p->radius > 0.0f, &pu, &pv)
                && pu >= 0.0f && pu <= 1.0f && pv >= 0.0f && pv <= 1.0f) {
            *u = pu;
            *v = pv;
            return order[k];
        }
    }
    return -1;
}

// ---- as text ----

#define TEXT_VALUES 7

// Yaw about y, then tilt about x, then the turn about z
static void anglesOf(XrQuaternionf q, float* yaw, float* tilt, float* turn) {
    Vec3 back = quatRotate(q, (Vec3){ 0, 0, 1 });
    float s = fminf(1.0f, fmaxf(-1.0f, -back.y));
    *tilt = asinf(s);
    *yaw = atan2f(back.x, back.z);
    XrQuaternionf level = quatMul(axisAngleQuat((Vec3){ 0, 1, 0 }, *yaw), axisAngleQuat((Vec3){ 1, 0, 0 }, *tilt));
    XrQuaternionf rest = quatMul(quatConj(level), q);
    float t = 2.0f * atan2f(rest.z, rest.w);
    *turn = t > (float)M_PI ? t - 2.0f * (float)M_PI : t < -(float)M_PI ? t + 2.0f * (float)M_PI : t;
}

int splitFormat(const SplitLayout* layout, int mode, char* out, size_t cap) {
    size_t n = 0;
    if (cap > 0) {
        out[0] = 0;
    }
    if (mode <= SPLIT_OFF || mode >= SPLIT_MODES) {
        return 0;
    }
    for (int i = 0; i < splitCount(mode); i++) {
        const SplitScreen* s = &layout->at[i];
        float yaw, tilt, turn;
        anglesOf(s->pose.orientation, &yaw, &tilt, &turn);
        int k = snprintf(out + n, cap - n, "%s%ld %ld %ld %ld %ld %ld %ld", i > 0 ? ";" : "",
                         lroundf(s->pose.position.x * 1000.0f), lroundf(s->pose.position.y * 1000.0f),
                         lroundf(s->pose.position.z * 1000.0f), lroundf(yaw / DEG * 10.0f), lroundf(tilt / DEG * 10.0f),
                         lroundf(turn / DEG * 10.0f), lroundf(s->height * 1000.0f));
        if (k < 0 || (size_t)k >= cap - n) {
            out[0] = 0;
            return 0;
        }
        n += (size_t)k;
    }
    return 1;
}

int splitParse(const char* text, int mode, SplitLayout* layout) {
    if (text == NULL || text[0] == 0 || mode <= SPLIT_OFF || mode >= SPLIT_MODES) {
        return 0;
    }
    SplitLayout read;
    memset(&read, 0, sizeof(read));
    int count = splitCount(mode);
    read.selected = count == 3 ? 1 : 0;
    for (int i = 0; i < count; i++) {
        int v[TEXT_VALUES], used = 0;
        if (i > 0 && *text++ != ';') {
            return 0;
        }
        if (sscanf(text, "%7d %7d %7d %7d %7d %7d %7d%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &used) != TEXT_VALUES) {
            return 0;
        }
        text += used;
        int reach = (int)(SPLIT_REACH_M * 1000.0f);
        for (int k = 0; k < 3; k++) {
            if (v[k] < -reach || v[k] > reach) return 0;
        }
        for (int k = 3; k < 6; k++) {
            if (v[k] < -1800 || v[k] > 1800) return 0;
        }
        if (v[6] < (int)(SPLIT_HEIGHT_MIN_M * 1000.0f) || v[6] > (int)(SPLIT_HEIGHT_MAX_M * 1000.0f)) {
            return 0;
        }
        SplitScreen* s = &read.at[i];
        s->pose.position = (XrVector3f){ (float)v[0] / 1000.0f, (float)v[1] / 1000.0f, (float)v[2] / 1000.0f };
        s->pose.orientation = quatNorm(quatMul(quatMul(axisAngleQuat((Vec3){ 0, 1, 0 }, (float)v[3] / 10.0f * DEG),
                                                       axisAngleQuat((Vec3){ 1, 0, 0 }, (float)v[4] / 10.0f * DEG)),
                                               axisAngleQuat((Vec3){ 0, 0, 1 }, (float)v[5] / 10.0f * DEG)));
        s->height = (float)v[6] / 1000.0f;
    }
    while (*text == ' ') text++;
    if (*text != 0) {
        return 0;
    }
    *layout = read;
    return 1;
}
