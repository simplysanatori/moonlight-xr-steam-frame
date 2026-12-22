// Moonlight XR Native, tests/m4: each controller's own tuning in gamepad mode (config.ini pad_deadzone_*,
// pad_trigger_*, pad_curve_*, pad_rumble_*), from the controls as OpenXR gives them (the seams, through
// xrUpdateInput) to the packets the PC gets, and the host's rumble back to the pulses. At the defaults the
// packets are, to the last unit, what padStick and padTrigger make of the same controls. And gyro_mouse: the
// right controller's turn as the PC's mouse beside the pad. GPLv3.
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
#include "rumble.h"
#include "scene.h"
#include "xr_pad_bridge.h"

#define FRAME_NS 6944444LL
#define FAKE(n) ((uintptr_t)(n))
#define TRIGGER ((XrAction)FAKE(0x402))
#define GRIP ((XrAction)FAKE(0x403))
#define STICK ((XrAction)FAKE(0x404))
#define HAPTIC ((XrAction)FAKE(0x408))
#define TOUCH ((XrAction)FAKE(0x409))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))

static int64_t nowT = 1000000000LL;
int clock_gettime(clockid_t id, struct timespec* ts) {
    if (id != CLOCK_MONOTONIC) return (int)syscall(SYS_clock_gettime, id, ts);
    ts->tv_sec = (time_t)(nowT / 1000000000LL);
    ts->tv_nsec = (long)(nowT % 1000000000LL);
    return 0;
}

// The test's own over the static loader's: no session to sync, and the pulses kept
static float pulse[2];
static int pulses[2], stops[2];
XrResult XRAPI_CALL xrSyncActions(XrSession session, const XrActionsSyncInfo* info) {
    (void)session; (void)info;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL xrApplyHapticFeedback(XrSession session, const XrHapticActionInfo* info, const XrHapticBaseHeader* h) {
    (void)session;
    int hand = info->subactionPath == 2;
    pulse[hand] = ((const XrHapticVibration*)h)->amplitude;
    pulses[hand]++;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL xrStopHapticFeedback(XrSession session, const XrHapticActionInfo* info) {
    (void)session;
    stops[info->subactionPath == 2]++;
    return XR_SUCCESS;
}

static struct { float trigger, grip, x, y; } hand[2];
static float yaw, pitch;   // the right controller's, in degrees
static int thumb;
static XrResult fakeLocate(XrCtx* c, XrSpace s, XrSpace b, XrTime t, XrSpaceLocation* o) {
    (void)c; (void)b; (void)t;
    if (s != RIGHT_AIM) return XR_ERROR_RUNTIME_FAILURE;
    float y = yaw * 0.5f / 57.29578f, p = pitch * 0.5f / 57.29578f;
    XrQuaternionf turn = { 0.0f, sinf(y), 0.0f, cosf(y) }, nod = { sinf(p), 0.0f, 0.0f, cosf(p) };
    memset(&o->pose, 0, sizeof(o->pose));
    o->pose.orientation = quatMul(turn, nod);
    o->locationFlags = 0xf;
    return XR_SUCCESS;
}
static int fakePoseActive(XrCtx* c, XrAction a, int h) { (void)c; (void)a; (void)h; return 0; }
static float fakeFloat(XrCtx* c, XrAction a, int h) {
    (void)c;
    if (h < 0 || h > 1) return 0.0f;
    return a == TRIGGER ? hand[h].trigger : (a == GRIP ? hand[h].grip : 0.0f);
}
static int fakeBool(XrCtx* c, XrAction a, int h) { (void)c; (void)h; return a == TOUCH && thumb; }
static XrVector2f fakeVec2(XrCtx* c, XrAction a, int h) {
    XrVector2f v = { 0, 0 };
    (void)c;
    if (a == STICK && h >= 0 && h < 2) v = (XrVector2f){ hand[h].x, hand[h].y };
    return v;
}

typedef struct { int buttons, lt, rt, lx, ly, rx, ry; } Packet;
static Packet sent;
static int packets, arrivedAs, arrivedWith;
static long mouseX, mouseY;
static int onArrival(void* u, uint8_t n, uint16_t m, uint8_t t, uint32_t b, uint16_t c) {
    (void)u; (void)n; (void)m; (void)b;
    arrivedAs = t;
    arrivedWith = c;
    return 0;
}
static int onState(void* u, short n, short m, int flags, unsigned char lt, unsigned char rt, short lx, short ly,
                   short rx, short ry) {
    (void)u; (void)n; (void)m;
    sent = (Packet){ flags, lt, rt, lx, ly, rx, ry };
    packets++;
    return 0;
}

static Scene* s;
static XrCtx* c;
static Settings st;

static void step(void) {
    float out[IN_SLOTS], distance, width, curvature;
    nowT += FRAME_NS;
    c->predictedDisplayTime = nowT;
    xrDefaultPlacement(&distance, &width, &curvature);
    xrUpdateInput(c, distance, width, 0.0f, 0, 1, 0, 0, out);
    mouseX += (long)out[IN_MOUSE_DX];
    mouseY += (long)out[IN_MOUSE_DY];
}

static void rest(void) {
    memset(hand, 0, sizeof(hand));
    step();
}

static void setUp(void) {
    scene_reset(s);
    settings_defaults(&st);
    xrApplySettings(c, &st);
    c->triggerAction = TRIGGER;
    c->grabAction = GRIP;
    c->scrollAction = STICK;
    c->hapticAction = HAPTIC;
    c->hapticBound = 1;
    c->aimSpaces[HAND_RIGHT] = RIGHT_AIM;
    c->stickTouchAction = TOUCH;
    c->stickTouchBound = 1;
    c->onFrame[HAND_RIGHT] = 1;
    c->handPaths[HAND_LEFT] = 1;
    c->handPaths[HAND_RIGHT] = 2;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->profileKind[0] = c->profileKind[1] = PROFILE_CONTROLLER;
    c->inputReady = 1;
    c->pointerOn = 1;
    c->placementValid = 1;
    c->padMode = 1;
    rest();
    rest();
}

static float rnd(void) {
    static unsigned seed = 5;
    seed = seed * 1103515245u + 12345u;
    return (float)((seed >> 16) & 0x7fff) / 32767.0f;
}

// The packets as they were before there was any tuning, from the controls themselves
static int defaultFrames(void) {
    int odd = 0;
    for (int i = 0; i < 4000; i++) {
        for (int h = 0; h < 2; h++) {
            float reach = i % 3 == 0 ? 0.12f : 1.0f;
            hand[h].x = (rnd() * 2.0f - 1.0f) * reach;
            hand[h].y = (rnd() * 2.0f - 1.0f) * reach;
            hand[h].trigger = rnd() * (i % 3 == 1 ? 0.2f : 1.0f);
        }
        step();
        Packet want = { 0, padTrigger(hand[0].trigger), padTrigger(hand[1].trigger), 0, 0, 0, 0 };
        padStick(hand[0].x, hand[0].y, c->padDeadzone, &want.lx, &want.ly);
        padStick(hand[1].x, hand[1].y, c->padDeadzone, &want.rx, &want.ry);
        odd += memcmp(&want, &sent, sizeof(want)) != 0;
    }
    rest();
    return odd;
}

static void tuned(void) {
    // by the hand, whatever the launcher's one dead zone is
    c->padDeadzone = 0.2f;
    hand[0].x = 0.10f; hand[1].x = 0.10f;
    step();
    CHECK(sent.lx > 0 && sent.rx == 0);
    hand[0].x = 0.5f; hand[1].x = 0.5f;
    step();
    CHECK(sent.lx == (int)(0.25f * 32766.0f) && sent.rx == 24574);
    hand[0].trigger = 0.3f; hand[1].trigger = 0.3f;
    step();
    CHECK(sent.lt == 0 && sent.rt == padTrigger(0.3f));
    hand[0].trigger = 0.6f;
    step();
    CHECK(sent.lt == padTrigger(0.6f));
    rest();
}

// ---- gyro_mouse ----------------------------------------------------------------------------------------

static void turn(int frames, float dyaw, float dpitch) {
    mouseX = mouseY = 0;
    while (frames-- > 0) {
        yaw += dyaw;
        pitch += dpitch;
        step();
    }
}
static void apply(int mode, int gyro, int ratchet) {
    c->padMode = 0;   // the pad taken off and put back, as a session does it
    step();
    st.gyro_mouse = mode;
    st.pad_gyro = gyro;
    st.pad_gyro_ratchet = ratchet;
    xrApplySettings(c, &st);
    c->padMode = 1;
    rest();
    rest();
}

static void gyroMouseWired(void) {
    settings_defaults(&st);
    apply(GYRO_MOUSE_OFF, PAD_GYRO_OFF, PAD_GYRO_RATCHET_ALWAYS);
    int plainType = arrivedAs, plainCaps = arrivedWith;
    turn(20, -0.5f, 0.2f);
    CHECK(mouseX == 0 && mouseY == 0);   // off, the default

    // on: 10 pixels a degree, right and up; the gamepad goes on beside it
    apply(GYRO_MOUSE_ON, PAD_GYRO_OFF, PAD_GYRO_RATCHET_ALWAYS);
    hand[1].trigger = 1.0f;
    hand[0].x = 1.0f;
    turn(20, -0.5f, 0.2f);
    CHECK(mouseX >= 95 && mouseX <= 100 && mouseY <= -38 && mouseY >= -40);
    CHECK(sent.rt == 255 && sent.lx == 32766);
    rest();
    st.gyro_mouse_speed = 200;
    apply(GYRO_MOUSE_ON, PAD_GYRO_OFF, PAD_GYRO_RATCHET_ALWAYS);
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX >= 192 && mouseX <= 200);
    st.gyro_mouse_speed = 100;

    // a panel up stops it, and what was pressed on it has to be let go before it starts again
    apply(GYRO_MOUSE_ON, PAD_GYRO_OFF, PAD_GYRO_RATCHET_ALWAYS);
    c->cogOpen = 1;
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX == 0);
    hand[1].trigger = 1.0f;
    step();
    c->cogOpen = 0;
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX == 0);
    hand[1].trigger = 0.0f;
    step();
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX > 90);
    // nor as the pointer
    c->padMode = 0;
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX == 0);

    // while the left trigger is held
    apply(GYRO_MOUSE_TRIGGER, PAD_GYRO_OFF, PAD_GYRO_RATCHET_ALWAYS);
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX == 0);
    hand[0].trigger = 1.0f;
    turn(21, -0.5f, 0.0f);
    CHECK(mouseX >= 95 && mouseX <= 100 && sent.lt == 255);
    rest();

    // pad_gyro_ratchet: only with the thumb on the stick
    apply(GYRO_MOUSE_ON, PAD_GYRO_OFF, PAD_GYRO_RATCHET_STICK_TOUCH);
    turn(20, 0.5f, 0.0f);
    CHECK(mouseX == 0);
    thumb = 1;
    turn(21, -0.5f, 0.0f);
    CHECK(mouseX >= 95 && mouseX <= 100);
    thumb = 0;

    // with pad_gyro on as well the mouse has it: the pad arrives as the plain one, and says so once
    apply(GYRO_MOUSE_OFF, PAD_GYRO_CONTROLLER, PAD_GYRO_RATCHET_ALWAYS);
    CHECK(arrivedAs != plainType || arrivedWith != plainCaps);
    apply(GYRO_MOUSE_ON, PAD_GYRO_CONTROLLER, PAD_GYRO_RATCHET_ALWAYS);
    CHECK(arrivedAs == plainType && arrivedWith == plainCaps && c->gyroMouseWins == 1);
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX > 90);
    // recentred under it: that turn is not the hand's
    c->headAimRecentring = 1;
    c->headAimRecentreAt = nowT + FRAME_NS;
    turn(1, -15.0f, 0.0f);
    CHECK(mouseX == 0);
    turn(1, 0.0f, 0.0f);
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX > 90);
    apply(GYRO_MOUSE_OFF, PAD_GYRO_OFF, PAD_GYRO_RATCHET_ALWAYS);
    CHECK(c->gyroMouseWins == 0);
}

int main(void) {
    s = scene_new();
    c = s->ctx;
    PadOutSink sink = { onArrival, onState, NULL, NULL };
    xrPadBridgeStop();
    xrPadBridgeStartWithSink(&sink);
    setUp();
    CHECK(c->padAttached);

    CHECK(defaultFrames() == 0);
    CHECK(packets > 3500);
    // the same where the pad is made from bindings.ini's table rather than padMapGrips
    char path[] = "/tmp/mlxr-padtune-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    static const char line[] = "[gamepad]\nright.grip = pad:rb\n";
    CHECK(write(fd, line, sizeof(line) - 1) == (ssize_t)sizeof(line) - 1);
    close(fd);
    CHECK(xrBindLoad(c, path) == 0 && c->bindPadCustom);
    rest();
    CHECK(defaultFrames() == 0);

    // config.ini's keys, on either way the pad is made
    st.pad_deadzone_left = 5;
    st.pad_trigger_left = 50;
    st.pad_curve_left = PAD_CURVE_PRECISE;
    st.pad_curve_right = PAD_CURVE_FAST;
    st.pad_rumble_left = 50;
    st.pad_rumble_right = 0;
    xrApplySettings(c, &st);
    c->padMode = 1;
    rest();
    tuned();
    unlink(path);
    CHECK(xrBindLoad(c, path) == 0 && !c->bindPadCustom);
    rest();
    tuned();
    unlink(path);

    // the rumble: half on the left, none on the right, on top of rumble_intensity
    rumbleHostCallback(0, 65535, 65535);
    step();
    CHECK(pulses[0] == 1 && pulses[1] == 0);
    CHECK_NEAR(pulse[0], 0.5, 1e-4);
    // changed while it runs: the right joins, the left goes quiet
    PadTune t = c->padTune;
    t.rumble[0] = 0;
    t.rumble[1] = 100;
    xrSetPadTune(c, &t);
    step();
    CHECK(stops[0] == 1 && pulses[1] == 1);
    CHECK_NEAR(pulse[1], 1.0, 1e-4);
    rumbleHostCallback(0, 0, 0);
    step();
    CHECK(stops[1] == 1);

    gyroMouseWired();

    xrPadBridgeStop();
    scene_free(s);
    return checksDone("m4 padtune");
}
