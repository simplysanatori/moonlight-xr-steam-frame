// The stats on a wrist (xr_statswrist.h): where the window sits, which side, the angles it comes and
// goes at, and the hold through lost tracking. The cases of Azahar VR's own test, and ours. GPLv3.
#include <string.h>

#include "check.h"
#include "xr_statswrist.h"
#include "xr_wristkeys.h"

static const XrPosef LEVEL = { { 0, 0, 0, 1 }, { 0, 0, 0 } };

static Vec3 axis(XrPosef p, float x, float y, float z) {
    Vec3 v = { x, y, z };
    return quatRotate(p.orientation, v);
}

static int hand;   // the wrist in the test: 0 the left, 1 the right, the left's in a mirror
static XrPosef localOf(int side) {
    return hand ? wristKeysMirror(statsWristLocal(side)) : statsWristLocal(side);
}
static int statsWristStep(StatsWrist* w, int live, XrPosef aim, XrVector3f eye, int side, int64_t now) {
    return wristWindowStep(w, live, aim, eye, localOf(side), now);
}

// The aim that turns the window's front to an eye `away` degrees off it, 0.4 m from it
static XrPosef aimFacing(int side, XrVector3f eye, float away) {
    XrPosef local = localOf(side);
    Vec3 up = { 0, 1, 0 };
    XrPosef aim;
    // The window's front along +Z turned by away about the vertical, the eye straight behind it on +Z
    XrQuaternionf want = axisAngleQuat(up, away * (float)M_PI / 180.0f);
    aim.orientation = quatNorm(quatMul(want, quatConj(local.orientation)));
    Vec3 l = { local.position.x, local.position.y, local.position.z };
    Vec3 off = quatRotate(aim.orientation, l);
    aim.position = (XrVector3f){ eye.x - off.x, eye.y - off.y, eye.z - 0.4f - off.z };
    return aim;
}

int main(void) {
    for (int side = STATS_WRIST_BACK; side <= STATS_WRIST_INSIDE; side++) {
        float out = side == STATS_WRIST_BACK ? -1.0f : 1.0f;
        XrPosef l = statsWristLocal(side);
        // Past the handle's end, to its side; facing out and a little up; the text reads toward the hand
        CHECK(l.position.z > 0.117f);
        CHECK(out * (l.position.x + 0.0135f) > 0.03f);
        Vec3 front = axis(l, 0, 0, 1), along = axis(l, 1, 0, 0);
        CHECK(out * front.x > 0.95f && front.y > 0.0f);
        CHECK(along.z < -0.7f);
        // Its edge by the hand is Azahar VR's (0.10 m wide, middle at y -0.085, z 0.148)
        CHECK_NEAR(l.position.y + along.y * STATS_WRIST_W * 0.5f, -0.085f + 0.6f * 0.05f, 1e-5);
        CHECK_NEAR(l.position.z + along.z * STATS_WRIST_W * 0.5f, 0.148f - 0.8f * 0.05f, 1e-5);
        // Held to play (pointing ahead, 0.4 m under the eyes, 0.25 m left) it faces away
        XrPosef play = LEVEL;
        play.position = (XrVector3f){ -0.25f, -0.4f, -0.35f };
        CHECK(!statsWristFaces(statsWristFacingDeg(statsWristPose(play, side), LEVEL.position), 0));
        // It goes with the hand, however the hand is turned
        Vec3 ax = { 0.6f, 0.0f, 0.8f };
        XrPosef held = { axisAngleQuat(ax, 1.1f), { 0.3f, 1.0f, -0.2f } };
        XrPosef back = poseInFrame(held, statsWristPose(held, side));
        CHECK_NEAR(back.position.x, l.position.x, 1e-5);
        CHECK_NEAR(back.position.y, l.position.y, 1e-5);
        CHECK_NEAR(back.position.z, l.position.z, 1e-5);
    }
    // The angle
    XrPosef p = LEVEL;
    p.position = (XrVector3f){ 0.0f, 1.2f, -0.4f };
    CHECK_NEAR(statsWristFacingDeg(p, (XrVector3f){ 0, 1.2f, 0 }), 0.0f, 0.05);
    CHECK_NEAR(statsWristFacingDeg(p, (XrVector3f){ 0.4f, 1.2f, 0 }), 45.0f, 0.05);
    CHECK_NEAR(statsWristFacingDeg(p, (XrVector3f){ 0, 1.2f, -1.0f }), 180.0f, 0.1);
    CHECK(statsWristFacingDeg(p, p.position) == 180.0f);
    // Up under 35 degrees, kept until past 40
    CHECK(statsWristFaces(34.0f, 0) && !statsWristFaces(36.0f, 0) && statsWristFaces(39.0f, 1) && !statsWristFaces(41.0f, 1));

    // Whose wrist
    static const int ON[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    for (int pos = STATS_POS_FRONT; pos <= STATS_POS_BOTH; pos++) {
        CHECK(statsOnWrist(pos, 0) == ON[pos][0] && statsOnWrist(pos, 1) == ON[pos][1]);
    }

    // The same through frames, both sides of both wrists
    for (int run = 0; run < 4; run++) {
        int side = run & 1 ? STATS_WRIST_INSIDE : STATS_WRIST_BACK;
        hand = run >> 1;
        StatsWrist w;
        statsWristReset(&w);
        XrVector3f eye = { 0.1f, 0.2f, 0.3f };
        int64_t t = 1000000000LL, ms = 1000000LL;
        CHECK(!statsWristStep(&w, 0, LEVEL, eye, side, t));
        CHECK(!statsWristStep(&w, 1, aimFacing(side, eye, 80.0f), eye, side, t) && !w.nearly);
        CHECK(!statsWristStep(&w, 1, aimFacing(side, eye, 50.0f), eye, side, t) && w.nearly);
        CHECK(!statsWristStep(&w, 1, aimFacing(side, eye, 36.0f), eye, side, t));
        CHECK(statsWristStep(&w, 1, aimFacing(side, eye, 34.0f), eye, side, t) && w.nearly);
        CHECK(statsWristStep(&w, 1, aimFacing(side, eye, -39.0f), eye, side, t));
        CHECK(!statsWristStep(&w, 1, aimFacing(side, eye, 41.0f), eye, side, t));
        CHECK(!statsWristStep(&w, 1, aimFacing(side, eye, 39.0f), eye, side, t));   // back past 35 only
        CHECK(statsWristStep(&w, 1, aimFacing(side, eye, 0.0f), eye, side, t));
        // Lost: where it was for a quarter of a second, whatever pose comes with it, then gone at once
        XrPosef at = w.pose;
        CHECK(statsWristStep(&w, 0, LEVEL, eye, side, t + 249 * ms));
        CHECK(memcmp(&at, &w.pose, sizeof(at)) == 0);
        CHECK(!statsWristStep(&w, 0, LEVEL, eye, side, t + 251 * ms) && !w.nearly);
        CHECK(statsWristStep(&w, 1, aimFacing(side, eye, 10.0f), eye, side, t + 300 * ms));
        // The other side of the wrist faces away then
        CHECK(!statsWristStep(&w, 1, aimFacing(side, eye, 10.0f), eye, !side, t + 310 * ms));
    }
    return checksDone("statswrist");
}
