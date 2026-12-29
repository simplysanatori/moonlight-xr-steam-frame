// The passthrough window's place, its text and the layer it is cut out of (xr_passwin.h)
#include "check.h"
#include "xr_passwin.h"

#include <string.h>

static float apart(XrPosef a, XrPosef b) {
    float dx = a.position.x - b.position.x, dy = a.position.y - b.position.y, dz = a.position.z - b.position.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static float turned(XrPosef a, XrPosef b) {
    XrQuaternionf q = quatMul(quatConj(a.orientation), b.orientation);
    return 2.0f * acosf(fminf(1.0f, fabsf(q.w))) * 180.0f / (float)M_PI;
}

// Low, in front, and square to the eyes
static void starts(void) {
    PassWin w = passwinDefault();
    CHECK(w.pose.position.x == 0.0f && w.pose.position.y < -0.3f && w.pose.position.z < -0.3f);
    CHECK_NEAR(w.width, PASSWIN_WIDTH_M, 1e-6);
    CHECK_NEAR(passwinHeight(&w), PASSWIN_WIDTH_M / 2.0f, 1e-6);
    Vec3 face = quatRotate(w.pose.orientation, (Vec3){ 0, 0, 1 });
    float d = sqrtf(vecDot((Vec3){ 0, w.pose.position.y, w.pose.position.z }, (Vec3){ 0, w.pose.position.y, w.pose.position.z }));
    CHECK_NEAR(face.x, 0.0, 1e-5);
    CHECK_NEAR(face.y, -w.pose.position.y / d, 1e-5);
    CHECK_NEAR(face.z, -w.pose.position.z / d, 1e-5);
}

static void text(void) {
    char t[PASSWIN_TEXT_MAX];
    PassWin w = passwinDefault(), r;
    CHECK(passwinFormat(&w, t, sizeof(t)) && strcmp(t, "0 -450 -550 0 -393 0 600") == 0);
    CHECK(passwinParse(t, &r) && apart(w.pose, r.pose) < 0.001f && turned(w.pose, r.pose) < 0.1f && r.width == w.width);
    w.pose.position = (XrVector3f){ -1.234f, 0.5f, 2.0f };
    w.pose.orientation = quatFromAngles(2.0f, 0.7f, -1.1f);
    w.width = 1.25f;
    CHECK(passwinFormat(&w, t, sizeof(t)) && passwinParse(t, &r));
    CHECK(apart(w.pose, r.pose) < 0.001f && turned(w.pose, r.pose) < 0.15f);
    CHECK_NEAR(r.width, 1.25, 1e-4);
    // The largest there can be still fits its setting
    w.pose.position = (XrVector3f){ -PASSWIN_REACH_M, -PASSWIN_REACH_M, -PASSWIN_REACH_M };
    w.pose.orientation = quatFromAngles(-3.1f, -1.5f, -3.1f);
    w.width = PASSWIN_WIDTH_MAX_M;
    CHECK(passwinFormat(&w, t, sizeof(t)) && passwinParse(t, &r) && !passwinFormat(&w, t, 20) && t[0] == 0);
    // Whole or not at all, and what it held stays
    r.width = 9.0f;
    static const char* bad[] = { "", "0 0 0", "0 -450 -550 0 -393 0", "0 -450 -550 0 -393 0 600 1", "0 -450 -550 0 -393 0 10",
                                 "0 -450 -550 0 -393 0 9000", "30000 0 0 0 0 0 600", "0 0 0 1801 0 0 600", "a b c d e f g",
                                 "0 -450 -550 0 -393 0 600x" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) CHECK(!passwinParse(bad[i], &r));
    CHECK(!passwinParse(NULL, &r) && r.width == 9.0f);
    CHECK(passwinParse("0 -450 -550 0 -393 0 600 ", &r));
}

static void hosts(void) {
    PassWinAsk a = { .on = 1, .canBlend = 1, .oneProjection = 1 };
    CHECK(passwinHost(&a) == PASSWIN_HOST_BACKDROP);
    // No layer of its own is made before there is a picture; the ones that are up have it
    a.noPicture = 1;
    CHECK(passwinHost(&a) == PASSWIN_HOST_NONE);
    a.roomDrawn = 1;
    CHECK(passwinHost(&a) == PASSWIN_HOST_ROOM);
    a.noPicture = 0;
    CHECK(passwinHost(&a) == PASSWIN_HOST_ROOM);
    // With both, the room is in the picture's layer
    a.pictureProjected = 1;
    CHECK(passwinHost(&a) == PASSWIN_HOST_PICTURE);
    a.roomDrawn = 0;
    CHECK(passwinHost(&a) == PASSWIN_HOST_PICTURE && passwinShows(&a));
    PassWinAsk no = a;
    no.on = 0;
    CHECK(passwinHost(&no) == PASSWIN_HOST_NONE && !passwinShows(&no));
    no = a;
    no.canBlend = 0;
    CHECK(passwinHost(&no) == PASSWIN_HOST_NONE);
    no = a;
    no.passthrough = 1;
    CHECK(passwinHost(&no) == PASSWIN_HOST_NONE);
    no = a;
    no.oneProjection = 0;
    CHECK(passwinHost(&no) == PASSWIN_HOST_NONE && !passwinShows(&no));
}

int main(void) {
    starts();
    text();
    hosts();
    return checksDone("passwin");
}
