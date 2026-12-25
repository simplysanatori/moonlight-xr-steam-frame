// The wrist glance (xr_wristglance.h): which wrist is free, where the strip is on a controller, which way a
// bare palm faces for each hand, the angles and the wait it comes and goes at, and the time played. GPLv3.
#include "check.h"
#include "xr_wristglance.h"
#include "xr_wristkeys.h"

#define MS 1000000LL
#define DEG ((float)M_PI / 180.0f)

static const XrVector3f EYE = { 0.0f, 0.0f, 0.0f };

// A palm 0.4 m ahead, fingers up, turned deg from facing the eyes
static XrPosef palm(int right, float deg) {
    float c = cosf(deg * DEG), s = sinf(deg * DEG), side = right ? 1.0f : -1.0f;
    XrVector3f wrist = { 0.0f, 0.0f, -0.4f };
    XrVector3f index = { side * 0.03f * c, 0.09f, -0.4f - side * 0.03f * s };
    XrVector3f little = { -side * 0.03f * c, 0.08f, -0.4f + side * 0.03f * s };
    XrPosef p = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
    CHECK(wristGlancePalm(wrist, index, little, right, &p));
    return p;
}

// A controller held so that its window on the inside of the wrist is 0.4 m ahead, turned deg from the eyes
static XrPosef controller(int hand, float deg) {
    XrPosef local = wristGlanceLocal(hand);
    Vec3 up = { 0, 1, 0 };
    XrPosef aim;
    aim.orientation = quatNorm(quatMul(axisAngleQuat(up, deg * DEG), quatConj(local.orientation)));
    Vec3 l = { local.position.x, local.position.y, local.position.z };
    Vec3 o = quatRotate(aim.orientation, l);
    aim.position = (XrVector3f){ -o.x, -o.y, -0.4f - o.z };
    return aim;
}

int main(void) {
    // ---- which wrist is free
    for (int h = 0; h < 2; h++) {
        CHECK(wristGlanceFree(h, STATS_POS_FRONT, 1, 0, 0));
        CHECK(wristGlanceFree(h, STATS_POS_BOTH, 0, 0, 0));   // the stats off: nothing there
        CHECK(!wristGlanceFree(h, STATS_POS_BOTH, 1, 0, 0));
        CHECK(wristGlanceFree(h, STATS_POS_FRONT, 1, 1, 1 - h));
        CHECK(!wristGlanceFree(h, STATS_POS_FRONT, 1, 1, h));
    }
    CHECK(!wristGlanceFree(0, STATS_POS_LEFT, 1, 0, 0) && wristGlanceFree(1, STATS_POS_LEFT, 1, 0, 0));
    CHECK(wristGlanceFree(0, STATS_POS_RIGHT, 1, 0, 0) && !wristGlanceFree(1, STATS_POS_RIGHT, 1, 0, 0));

    // ---- a controller: the inside of either wrist, the right one the left's in a mirror
    XrPosef l = wristGlanceLocal(0), r = wristGlanceLocal(1);
    XrPosef inside = wristWindowLocal(STATS_WRIST_INSIDE, WRIST_GLANCE_W, 0.0f);
    CHECK(l.position.x == inside.position.x && r.position.x == -l.position.x && r.position.z == l.position.z);
    for (int h = 0; h < 2; h++) {
        WristGlance g;
        wristGlanceReset(&g);
        CHECK(!wristGlanceStep(&g, GLANCE_CONTROLLER, 1, h, controller(h, 37.0f), EYE, 0));
        CHECK(wristGlanceStep(&g, GLANCE_CONTROLLER, 1, h, controller(h, 30.0f), EYE, MS));      // at once
        CHECK(wristGlanceStep(&g, GLANCE_CONTROLLER, 1, h, controller(h, 38.0f), EYE, 2 * MS));  // stays
        CHECK(!wristGlanceStep(&g, GLANCE_CONTROLLER, 1, h, controller(h, 42.0f), EYE, 3 * MS));
        CHECK(!wristGlanceStep(&g, GLANCE_CONTROLLER, 1, h, controller(h, 38.0f), EYE, 4 * MS));
        // tracking lost: held a moment, then gone
        CHECK(wristGlanceStep(&g, GLANCE_CONTROLLER, 1, h, controller(h, 0.0f), EYE, 5 * MS));
        CHECK(wristGlanceStep(&g, GLANCE_CONTROLLER, 0, h, controller(h, 90.0f), EYE, 100 * MS));
        CHECK(!wristGlanceStep(&g, GLANCE_CONTROLLER, 0, h, controller(h, 90.0f), EYE, 400 * MS));
    }

    // ---- a bare hand: the palm's side of each, after a moment
    for (int right = 0; right < 2; right++) {
        WristGlance g;
        wristGlanceReset(&g);
        CHECK(!wristGlanceStep(&g, GLANCE_HAND, 1, right, palm(right, 0.0f), EYE, 1000 * MS));
        CHECK(!wristGlanceStep(&g, GLANCE_HAND, 1, right, palm(right, 0.0f), EYE, 1200 * MS));
        CHECK(wristGlanceStep(&g, GLANCE_HAND, 1, right, palm(right, 0.0f), EYE, 1220 * MS));
        CHECK_NEAR(g.pose.position.y, WRIST_GLANCE_RISE, 1e-5);
        CHECK(statsWristFacingDeg(g.pose, EYE) < 1.0f);
        CHECK(wristGlanceStep(&g, GLANCE_HAND, 1, right, palm(right, 38.0f), EYE, 1230 * MS));
        CHECK(!wristGlanceStep(&g, GLANCE_HAND, 1, right, palm(right, 42.0f), EYE, 1240 * MS));
        // and the wait again
        CHECK(!wristGlanceStep(&g, GLANCE_HAND, 1, right, palm(right, 0.0f), EYE, 1250 * MS));
        CHECK(!wristGlanceStep(&g, GLANCE_HAND, 1, right, palm(right, 180.0f), EYE, 1600 * MS));
    }
    // the back of the hand is the other hand's palm
    XrPosef back = palm(0, 0.0f);
    XrVector3f w = { 0, 0, -0.4f }, i = { -0.03f, 0.09f, -0.4f }, li = { 0.03f, 0.08f, -0.4f };
    CHECK(wristGlancePalm(w, i, li, 1, &back) && statsWristFacingDeg(back, EYE) > 170.0f);
    CHECK(!wristGlancePalm(w, i, i, 0, &back));
    // a change of source starts over
    WristGlance g;
    wristGlanceReset(&g);
    CHECK(wristGlanceStep(&g, GLANCE_CONTROLLER, 1, 0, controller(0, 0.0f), EYE, 0));
    CHECK(!wristGlanceStep(&g, GLANCE_HAND, 1, 0, palm(0, 0.0f), EYE, MS));
    CHECK(!wristGlanceStep(&g, GLANCE_NONE, 1, 0, palm(0, 0.0f), EYE, 500 * MS) && !g.up);

    // ---- one strip
    CHECK(wristGlancePick(-1, 0, 0) == -1 && wristGlancePick(-1, 1, 1) == 0 && wristGlancePick(1, 1, 1) == 1);
    CHECK(wristGlancePick(0, 0, 1) == 1 && wristGlancePick(1, 1, 0) == 0 && wristGlancePick(1, 0, 0) == -1);
    XrPosef at = { { 0, 0, 0, 1 }, { 0, 0, -0.4f } };
    CHECK(!wristGlanceClear(at, (XrVector3f){ 0.18f, 0, -0.4f }, 0) && wristGlanceClear(at, (XrVector3f){ 0.2f, 0, -0.4f }, 0));
    CHECK(wristGlanceClear(at, (XrVector3f){ 0.18f, 0, -0.4f }, 1) && !wristGlanceClear(at, (XrVector3f){ 0.16f, 0, -0.4f }, 1));

    // ---- the time played
    CHECK(wristGlanceMinutes(0, 5000 * MS) == -1);
    CHECK(wristGlanceMinutes(1000 * MS, 60999 * MS) == 0 && wristGlanceMinutes(1000 * MS, 61000 * MS) == 1);
    CHECK(wristGlanceMinutes(1000 * MS, 1000 * MS + 3900LL * 1000 * MS) == 65);
    return checksDone("wristglance");
}
