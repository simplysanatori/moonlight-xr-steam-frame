// Moonlight XR Native, tests/m4: config.ini point_hand through the whole input code (xrUpdateInput, the
// controllers read through the seams) to what goes to the PC: the clicks, the keys as they go down and up,
// which controller has the ray, and everything that lets the keys go. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "scene.h"

#define FRAME_NS 6944444LL
#define FAKE(n) ((uintptr_t)(n))
#define AIM ((XrAction)FAKE(0x401))
#define TRIGGER ((XrAction)FAKE(0x402))
#define GRIP ((XrAction)FAKE(0x403))
#define STICK ((XrAction)FAKE(0x404))
#define VIEW_BUTTON ((XrAction)FAKE(0x405))
#define MENU_BUTTON ((XrAction)FAKE(0x406))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define L HAND_LEFT
#define R HAND_RIGHT
#define UPPER ((XrAction)FAKE(0x407))

static int64_t nowT = 1000000000LL;
int clock_gettime(clockid_t id, struct timespec* ts) {
    if (id != CLOCK_MONOTONIC) return (int)syscall(SYS_clock_gettime, id, ts);
    ts->tv_sec = (time_t)(nowT / 1000000000LL);
    ts->tv_nsec = (long)(nowT % 1000000000LL);
    return 0;
}
XrResult XRAPI_CALL xrSyncActions(XrSession session, const XrActionsSyncInfo* info) {
    (void)session; (void)info;
    return XR_SUCCESS;
}

static struct { float trigger, grip, x, y; int view, menu; } hand[2];
static float yaw;       // the right controller's, in degrees
static int lost[2];     // a controller's tracking
static XrResult fakeLocate(XrCtx* c, XrSpace s, XrSpace b, XrTime t, XrSpaceLocation* o) {
    (void)c; (void)b; (void)t;
    if ((s == LEFT_AIM && lost[0]) || (s == RIGHT_AIM && lost[1])) return XR_ERROR_RUNTIME_FAILURE;
    if (s != RIGHT_AIM && s != LEFT_AIM && s != VIEW) return XR_ERROR_RUNTIME_FAILURE;
    float y = s == RIGHT_AIM ? yaw * 0.5f / 57.29578f : 0.0f;
    memset(&o->pose, 0, sizeof(o->pose));
    o->pose.orientation = (XrQuaternionf){ 0.0f, sinf(y), 0.0f, cosf(y) };
    o->locationFlags = 0xf;
    return XR_SUCCESS;
}
static int fakePoseActive(XrCtx* c, XrAction a, int h) { (void)c; (void)a; return h >= 0 && h < 2; }
static float fakeFloat(XrCtx* c, XrAction a, int h) {
    (void)c;
    if (h < 0 || h > 1) return 0.0f;
    return a == TRIGGER ? hand[h].trigger : (a == GRIP ? hand[h].grip : 0.0f);
}
static int fakeBool(XrCtx* c, XrAction a, int h) {
    (void)c;
    if (h < 0 || h > 1) return 0;
    return a == VIEW_BUTTON ? hand[h].view : a == MENU_BUTTON ? hand[h].menu : 0;
}
static XrVector2f fakeVec2(XrCtx* c, XrAction a, int h) {
    XrVector2f v = { 0, 0 };
    (void)c;
    if (a == STICK && h >= 0 && h < 2) v = (XrVector2f){ hand[h].x, hand[h].y };
    return v;
}

static Scene* s;
static XrCtx* c;
static Settings st;

// What reached the PC: the buttons now and the keys down now
static int buttons, keysDown[256], presses;
static int held(void) {
    int n = 0;
    for (int i = 0; i < 256; i++) n += keysDown[i] != 0;
    return n;
}

static void step(void) {
    float out[IN_SLOTS], distance, width, curvature;
    nowT += FRAME_NS;
    c->predictedDisplayTime = nowT;
    c->headPose = (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } };
    c->headPoseValid = 1;
    xrDefaultPlacement(&distance, &width, &curvature);
    xrUpdateInput(c, distance, width, 0.0f, 0, 1, 0, st.pointer_sleep, out);
    buttons = (int)out[IN_BUTTONS];
    for (int i = 0; i < c->bindKeyCount; i++) {
        const XrBindKey* k = &c->bindKeys[i];
        CHECK(keysDown[k->vk & 255] != k->down);   // down once and up once
        keysDown[k->vk & 255] = k->down;
        presses += k->down;
    }
    c->bindKeyCount = 0;
}
static void frames(int n) { while (n-- > 0) step(); }
static void rest(void) {
    memset(hand, 0, sizeof(hand));
    frames(3);
}
// The right controller in a hand that aims: a little back and forth
static void aim(int n) {
    while (n-- > 0) {
        yaw = yaw > 0.0f ? -0.5f : 0.5f;
        step();
    }
}

static void setUp(int point) {
    scene_reset(s);
    settings_defaults(&st);
    st.point_hand = point;
    c->aimAction = AIM;
    c->triggerAction = TRIGGER;
    c->grabAction = GRIP;
    c->scrollAction = STICK;
    c->menuAction = VIEW_BUTTON;
    c->padStartAction = MENU_BUTTON;
    c->aimSpaces[L] = LEFT_AIM;
    c->aimSpaces[R] = RIGHT_AIM;
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->pointerSleepOn = 0;
    c->handsLocked = 0;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->profileKind[0] = c->profileKind[1] = PROFILE_CONTROLLER;
    c->onFrame[0] = c->onFrame[1] = 1;
    c->inputReady = 1;
    c->pointerOn = 1;
    c->placementValid = 1;
    c->streaming = 1;
    c->launcher = LAUNCHER_NONE;
    c->padButtonReady = 1;
    c->sessionRunning = 1;
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    c->splash.phase = SPLASH_GONE;
    c->padMode = 0;
    c->motion.on = c->motion.setting = 0;
    yaw = 0.0f;
    lost[0] = lost[1] = 0;
    memset(keysDown, 0, sizeof(keysDown));
    presses = 0;
    xrApplySettings(c, &st);
    rest();
    aim(3);
}

// Walking and a right click off the left controller
static void walk(void) {
    rest();
    hand[L].y = 1.0f;
    hand[L].trigger = 1.0f;
    aim(3);
    CHECK(keysDown['W'] && held() == 1 && buttons == VR_BUTTON_RIGHT);
    CHECK(c->rayRow.chosen == R);
}

static void letGo(void) {
    CHECK(held() == 0 && buttons == 0);
}

static void either(void) {
    setUp(POINT_HAND_EITHER);
    hand[L].y = 1.0f;
    hand[L].trigger = 1.0f;
    frames(5);
    CHECK(held() == 0 && presses == 0 && buttons == VR_BUTTON_LEFT);
    CHECK(c->oneHandKeys == 0 && c->oneHandOff == 0 && c->rayRow.chosen == L);
}

static void right(void) {
    setUp(POINT_HAND_RIGHT);
    CHECK(c->oneHandKeys == L + 1);
    walk();
    hand[R].trigger = 1.0f;
    aim(2);
    CHECK(buttons == (VR_BUTTON_LEFT | VR_BUTTON_RIGHT) && keysDown['W']);
    rest();
    letGo();

    // a panel: the keys let go, both point, and the held stick waits to be let go after it
    walk();
    c->cogOpen = 1;
    frames(2);
    letGo();
    CHECK(c->oneHandKeys == 0);
    c->cogOpen = 0;
    frames(3);
    letGo();
    walk();

    // the headset off
    c->headsetOff = 1;
    step();
    letGo();
    c->headsetOff = 0;
    frames(3);
    letGo();
    walk();

    // the left controller's tracking
    lost[L] = 1;
    step();
    letGo();
    // still untracked: fresh presses are keys, the ray and the left button stay the right one's
    rest();
    hand[L].y = 1.0f;
    hand[L].trigger = 1.0f;
    aim(5);
    CHECK(keysDown['W'] && buttons == VR_BUTTON_RIGHT && c->rayRow.chosen == R && c->oneHandKeys == L + 1);
    lost[L] = 0;
    rest();
    walk();

    // the right one gone: the left one points, and its keys go
    lost[R] = 1;
    frames(80);
    letGo();
    CHECK(c->oneHandKeys == 0);
    rest();
    hand[L].trigger = 1.0f;
    frames(3);
    CHECK(buttons == VR_BUTTON_LEFT && c->rayRow.chosen == L);
    rest();
    lost[R] = 0;
    aim(3);
    CHECK(c->oneHandKeys == L + 1);
    walk();
    // and switched off
    c->profileKind[R] = PROFILE_NONE;
    step();
    letGo();
    CHECK(c->oneHandKeys == 0);
    c->profileKind[R] = PROFILE_CONTROLLER;
    rest();

    // the setting
    walk();
    st.point_hand = POINT_HAND_EITHER;
    xrApplySettings(c, &st);
    aim(3);
    CHECK(held() == 0);
    st.point_hand = POINT_HAND_LEFT;
    xrApplySettings(c, &st);
    rest();
    hand[R].y = 1.0f;
    hand[R].trigger = 1.0f;
    frames(3);
    CHECK(keysDown['W'] && buttons == VR_BUTTON_RIGHT && c->rayRow.chosen == L);
    hand[R].trigger = 0.0f;
    hand[L].trigger = 1.0f;
    frames(3);
    CHECK(keysDown['W'] && buttons == VR_BUTTON_LEFT);
    rest();
}

// The right controller put down: held keys stay, a later pull on the left takes the ray without a click
static void putDown(void) {
    setUp(POINT_HAND_RIGHT);
    rest();
    hand[L].y = 1.0f;
    frames((int)(6.0f * 144.0f));
    // the right one's pointer asleep: the left trigger is still its key
    hand[L].trigger = 1.0f;
    frames(3);
    CHECK(c->pointerSleepOn && keysDown['W'] && buttons == VR_BUTTON_RIGHT && c->oneHandKeys == L + 1);
    hand[L].trigger = 0.0f;
    frames((int)(6.0f * 144.0f));
    CHECK(keysDown['W'] && c->oneHandKeys == L + 1);
    hand[L].trigger = 1.0f;
    frames(3);
    letGo();
    CHECK(c->oneHandKeys == 0 && c->oneHandOff == R + 1);
    rest();
    hand[L].trigger = 1.0f;
    frames(3);
    CHECK(buttons == VR_BUTTON_LEFT && c->rayRow.chosen == L);
    rest();
    aim(3);
    CHECK(c->oneHandKeys == L + 1);
    walk();
    rest();
}

// The left one takes the ray from the right one lying there (its stick in use, so its own pointer isn't asleep)
static void take(void) {
    setUp(POINT_HAND_RIGHT);
    rest();
    hand[L].y = 1.0f;
    frames((int)(11.0f * 144.0f));
    hand[L].trigger = 1.0f;
    frames(3);
    rest();
    CHECK(c->oneHandKeys == 0 && c->oneHandOff == R + 1);
}

// ...and has it until the right one is picked up, not until its tracking has a gap
static void gap(void) {
    take();
    lost[R] = 1;
    frames(80);
    lost[R] = 0;
    frames(5);
    CHECK(c->oneHandKeys == 0 && c->oneHandOff == R + 1);
    hand[L].trigger = 1.0f;
    frames(3);
    CHECK(buttons == VR_BUTTON_LEFT && c->rayRow.chosen == L);
    rest();
    aim(3);
    CHECK(c->oneHandKeys == L + 1);
}

// A drag of the left one's is finished before the right one, picked up or back in sight, has the ray again
static void drag(void) {
    for (int how = 0; how < 3; how++) {
        if (how < 2) {
            take();
        }
        else {
            setUp(POINT_HAND_RIGHT);
            rest();
            lost[R] = 1;
            frames(80);
        }
        hand[L].trigger = 1.0f;
        frames(5);
        CHECK(buttons == VR_BUTTON_LEFT && c->rayRow.chosen == L);
        if (how == 1) {
            lost[R] = 1;
            frames(80);
        }
        lost[R] = 0;
        for (int i = 0; i < 20; i++) {
            aim(1);
            CHECK(buttons == VR_BUTTON_LEFT && c->rayRow.chosen == L && held() == 0);
        }
        hand[L].trigger = 0.0f;
        for (int i = 0; i < 10 && buttons != 0; i++) {
            aim(1);
            CHECK(c->rayRow.chosen == L);   // up where it was dragged to
        }
        CHECK(buttons == 0);
        aim(3);
        CHECK(c->oneHandKeys == L + 1 && c->rayRow.chosen == R);
        rest();
    }
}

static void waysIn(void) {
    setUp(POINT_HAND_RIGHT);
    // the mode switch, the left grip first (a space) or the View first: no key stays down
    rest();
    hand[L].y = 1.0f;
    hand[L].grip = 1.0f;
    aim(2);
    CHECK(keysDown['W'] && keysDown[0x20]);
    hand[L].view = 1;
    aim(90);
    CHECK(c->padMode);
    letGo();
    CHECK(!keysDown[0x1B]);
    rest();
    hand[L].grip = 1.0f;
    step();
    hand[L].view = 1;
    frames(90);
    rest();
    CHECK(!c->padMode);
    letGo();
    // Menu is where it was, with either hand pointing
    for (int point = POINT_HAND_RIGHT; point <= POINT_HAND_LEFT; point++) {
        setUp(point);
        hand[R].menu = 1;
        step();
        rest();
        CHECK(c->cogOpen);
        hand[R].menu = 1;
        step();
        rest();
        CHECK(!c->cogOpen);
    }
}

// The environment grid: a pick goes out as one, and the cell in force stays the old one until the session applies
// it, which is how it tells that the room changed (xr_session.c dispatchInput, the depth governor's reset)
static void gridPick(void) {
    setUp(POINT_HAND_RIGHT);
    xrSetEnvironment(c, ENV_CELL_VOID);
    c->pickerOpen = 1;
    int cell = -1;
    for (float y = -30.0f; y <= 30.0f && cell < 0; y += 0.5f) {
        yaw = y;
        step();
        if (c->pickerHover >= 0 && c->pickerHover != ENV_CELL_VOID) cell = c->pickerHover;
    }
    CHECK(cell >= 0 && c->pickerPick == -1);
    hand[R].trigger = 1.0f;
    step();
    CHECK(c->pickerPick == cell && !c->pickerOpen);
    CHECK(c->pickerChoice == ENV_CELL_VOID);
    xrSetEnvironment(c, c->pickerPick);
    CHECK(c->pickerChoice == cell);
    rest();
}

int main(void) {
    s = scene_new();
    c = s->ctx;
    either();
    right();
    putDown();
    gap();
    drag();
    waysIn();
    gridPick();
    scene_free(s);
    return checksDone("m4 onehand");
}
