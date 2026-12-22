// See xr_statswrist.h. GPLv3.
#include "xr_statswrist.h"

#include <string.h>

#define DEG ((float)M_PI / 180.0f)

// From the Frame controller's model, in the aim space (-Z where the beam goes, +Y the top with the stick, +X
// the left controller's inner side, where the palm is): the handle runs back and down from the head along
// (0, -0.6, 0.8), ends at z 0.117 with its end's middle at x -0.0135, y -0.058, and the wrist is past that
// end. The window lies along the forearm, its middle 4.5 cm past the handle's end (and half of what it is
// wider than Azahar VR's), 3.5 cm out from the handle's middle on its side (2.3 cm clear of the controller),
// its front facing out, turned 10 degrees up. Its text reads toward the hand. Held to play it faces away.
XrPosef wristWindowLocal(int side, float w, float up) {
    const float handleX = -0.0135f, insideX = 0.022f;
    const float tilt = 10.0f * DEG;
    int back = side != STATS_WRIST_INSIDE;
    Vec3 along = { 0.0f, -0.6f, 0.8f };   // toward the wrist
    Vec3 out = { back ? -1.0f : 1.0f, 0.0f, 0.0f };
    Vec3 z = { out.x * cosf(tilt), 0.8f * sinf(tilt), 0.6f * sinf(tilt) };
    z = vecNorm(z);
    Vec3 x = { 0.0f, -along.y, -along.z };
    Vec3 y = vecCross(z, x);
    float further = (w - 0.10f) * 0.5f + up;
    XrPosef p;
    p.orientation = quatNorm(quatFromBasis(x, y, z));
    p.position.x = back ? 2.0f * handleX - insideX : insideX;
    p.position.y = -0.085f + along.y * further;
    p.position.z = 0.148f + along.z * further;
    return p;
}

XrPosef statsWristLocal(int side) {
    return wristWindowLocal(side, STATS_WRIST_W, 0.0f);
}

XrPosef wristWindowPose(XrPosef leftAim, XrPosef local) {
    Vec3 at = { local.position.x, local.position.y, local.position.z };
    Vec3 off = quatRotate(leftAim.orientation, at);
    XrPosef p;
    p.orientation = quatNorm(quatMul(leftAim.orientation, local.orientation));
    p.position.x = leftAim.position.x + off.x;
    p.position.y = leftAim.position.y + off.y;
    p.position.z = leftAim.position.z + off.z;
    return p;
}

XrPosef statsWristPose(XrPosef leftAim, int side) {
    return wristWindowPose(leftAim, statsWristLocal(side));
}

float statsWristFacingDeg(XrPosef window, XrVector3f eye) {
    Vec3 ahead = { 0.0f, 0.0f, 1.0f };
    Vec3 to = { eye.x - window.position.x, eye.y - window.position.y, eye.z - window.position.z };
    if (vecDot(to, to) < 1e-10f) {
        return 180.0f;
    }
    float c = vecDot(quatRotate(window.orientation, ahead), vecNorm(to));
    return acosf(c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c) / DEG;
}

int statsWristFaces(float deg, int shown) {
    return deg < (shown ? STATS_WRIST_HIDE_DEG : STATS_WRIST_SHOW_DEG);
}

void statsWristReset(StatsWrist* w) {
    memset(w, 0, sizeof(*w));
    poseHoldReset(&w->hold);
    w->pose.orientation.w = 1.0f;
}

int wristWindowStep(StatsWrist* w, int live, XrPosef leftAim, XrVector3f eye, XrPosef local, int64_t nowNs) {
    if (live) {
        poseHoldKeep(&w->hold, leftAim);
    }
    if (poseHoldStep(&w->hold, live, nowNs, STATS_WRIST_HOLD_NS) == POSE_GONE) {
        w->shown = w->nearly = 0;
        return 0;
    }
    w->pose = wristWindowPose(w->hold.pose, local);
    float deg = statsWristFacingDeg(w->pose, eye);
    w->shown = statsWristFaces(deg, w->shown);
    w->nearly = w->shown || deg < STATS_WRIST_NEAR_DEG;
    return w->shown;
}

int statsWristStep(StatsWrist* w, int live, XrPosef leftAim, XrVector3f eye, int side, int64_t nowNs) {
    return wristWindowStep(w, live, leftAim, eye, statsWristLocal(side), nowNs);
}
