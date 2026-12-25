// See xr_wristglance.h. GPLv3.
#include "xr_wristglance.h"

#include <string.h>

#include "xr_wristkeys.h"

int wristGlanceFree(int hand, int statsPosition, int statsVisible, int keysOnWrist, int keysWrist) {
    return !(statsVisible && statsOnWrist(statsPosition, hand)) && !(keysOnWrist && keysWrist == hand);
}

XrPosef wristGlanceLocal(int hand) {
    XrPosef local = wristWindowLocal(STATS_WRIST_INSIDE, WRIST_GLANCE_W, 0.0f);
    return hand == 1 ? wristKeysMirror(local) : local;
}

int wristGlancePalm(XrVector3f wrist, XrVector3f index, XrVector3f little, int right, XrPosef* out) {
    Vec3 a = { index.x - wrist.x, index.y - wrist.y, index.z - wrist.z };
    Vec3 b = { little.x - wrist.x, little.y - wrist.y, little.z - wrist.z };
    Vec3 n = vecCross(a, b);
    if (vecDot(n, n) < 1e-7f) {
        return 0;
    }
    // the three wind the other way round on the other hand
    float way = right ? 1.0f : -1.0f;
    Vec3 z = vecNorm((Vec3){ n.x * way, n.y * way, n.z * way });
    Vec3 x = vecNorm(vecCross((Vec3){ a.x + b.x, a.y + b.y, a.z + b.z }, z));
    out->orientation = quatNorm(quatFromBasis(x, vecCross(z, x), z));
    out->position = wrist;
    return 1;
}

// Upright above the wrist, turned to the eyes
static XrPosef above(XrVector3f wrist, XrVector3f eye) {
    XrPosef p = { { 0, 0, 0, 1 }, { wrist.x, wrist.y + WRIST_GLANCE_RISE, wrist.z } };
    Vec3 z = vecNorm((Vec3){ eye.x - p.position.x, eye.y - p.position.y, eye.z - p.position.z });
    Vec3 x = vecCross((Vec3){ 0, 1, 0 }, z);
    if (vecDot(x, x) > 1e-4f) {
        x = vecNorm(x);
        p.orientation = quatNorm(quatFromBasis(x, vecCross(z, x), z));
    }
    return p;
}

void wristGlanceReset(WristGlance* g) {
    memset(g, 0, sizeof(*g));
    statsWristReset(&g->wrist);
    g->pose.orientation.w = 1.0f;
}

int wristGlanceStep(WristGlance* g, int source, int live, int hand, XrPosef aim, XrVector3f eye, int64_t nowNs) {
    if (source != g->source) {
        wristGlanceReset(g);
        g->source = source;
    }
    if (source == GLANCE_NONE) {
        return 0;
    }
    XrPosef local = { { 0, 0, 0, 1 }, { 0, 0, 0 } };   // a bare palm is its own window
    if (source == GLANCE_CONTROLLER) {
        local = wristGlanceLocal(hand);
    }
    int facing = wristWindowStep(&g->wrist, live, aim, eye, local, nowNs);
    if (facing && !g->facing) {
        g->facingNs = nowNs;
    }
    g->facing = facing;
    g->up = facing && (source != GLANCE_HAND || nowNs - g->facingNs >= WRIST_GLANCE_DWELL_NS);
    if (g->up) {
        g->pose = source == GLANCE_HAND ? above(g->wrist.pose.position, eye) : g->wrist.pose;
    }
    return g->up;
}

int wristGlancePick(int had, int leftUp, int rightUp) {
    if (had == 0 && leftUp) {
        return 0;
    }
    if (had == 1 && rightUp) {
        return 1;
    }
    return leftUp ? 0 : rightUp ? 1 : -1;
}

int wristGlanceClear(XrPosef strip, XrVector3f at, int up) {
    Vec3 d = { strip.position.x - at.x, strip.position.y - at.y, strip.position.z - at.z };
    float clear = up ? WRIST_GLANCE_CLEAR_UP : WRIST_GLANCE_CLEAR;
    return vecDot(d, d) >= clear * clear;
}

int wristGlanceMinutes(int64_t startNs, int64_t nowNs) {
    return startNs <= 0 || nowNs < startNs ? -1 : (int)((nowNs - startNs) / 60000000000LL);
}
