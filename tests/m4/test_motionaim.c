// Moonlight XR Native, tests/m4: motion aim (config.ini motion_aim) through the whole input code (xrUpdateInput,
// the controllers read through the seams) to what goes to the PC: the mouse's motion and buttons, the keys as
// they go down and up, and the panels' ray back while one is up. GPLv3.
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
static float yaw, pitch;   // the aiming controller's, in degrees
static int lost, pointer = 1;   // the controller lost, and [vr] pointer
static int aimHand = HAND_RIGHT;   // which one that is
static XrResult fakeLocate(XrCtx* c, XrSpace s, XrSpace b, XrTime t, XrSpaceLocation* o) {
    (void)c; (void)b; (void)t;
    const XrSpace aiming = aimHand == HAND_LEFT ? LEFT_AIM : RIGHT_AIM;
    if (s == aiming && lost) return XR_ERROR_RUNTIME_FAILURE;
    if (s != RIGHT_AIM && s != LEFT_AIM && s != VIEW) return XR_ERROR_RUNTIME_FAILURE;
    float y = s == aiming ? yaw * 0.5f / 57.29578f : 0.0f, p = s == aiming ? pitch * 0.5f / 57.29578f : 0.0f;
    XrQuaternionf turn = { 0.0f, sinf(y), 0.0f, cosf(y) }, nod = { sinf(p), 0.0f, 0.0f, cosf(p) };
    memset(&o->pose, 0, sizeof(o->pose));
    o->pose.orientation = quatMul(turn, nod);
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

// What reached the PC: the mouse, its buttons now, the keys down now, and whether the ray moved the mouse
static long mouseX, mouseY, wheel, hwheel;
static int buttons, keysDown[256], presses, hits;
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
    xrUpdateInput(c, distance, width, 0.0f, 0, pointer, 0, 0, out);
    mouseX += (long)out[IN_MOUSE_DX];
    mouseY += (long)out[IN_MOUSE_DY];
    wheel += (long)out[IN_SCROLL];
    hwheel += (long)out[IN_HSCROLL];
    hits += out[IN_HIT] != 0.0f;
    buttons = (int)out[IN_BUTTONS];
    for (int i = 0; i < c->bindKeyCount; i++) {
        const XrBindKey* k = &c->bindKeys[i];
        CHECK(keysDown[k->vk & 255] != k->down);   // down once and up once
        keysDown[k->vk & 255] = k->down;
        presses += k->down;
    }
    c->bindKeyCount = 0;
}
static void turn(int frames, float dyaw, float dpitch) {
    mouseX = mouseY = 0;
    while (frames-- > 0) {
        yaw += dyaw;
        pitch += dpitch;
        step();
    }
}
static void rest(void) {
    memset(hand, 0, sizeof(hand));
    step();
    step();
}
static void hold(int frames) { while (frames-- > 0) step(); }
// The mode shortcut: left View and the left grip for half a second
static void shortcut(void) {
    hand[L].grip = 1.0f;
    step();
    hand[L].view = 1;
    hold(80);
    rest();
}

static void setUp(int on) {
    scene_reset(s);
    settings_defaults(&st);
    st.motion_aim = on;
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
    yaw = pitch = 0.0f;
    lost = 0;
    aimHand = R;
    memset(keysDown, 0, sizeof(keysDown));
    presses = 0;
    xrApplySettings(c, &st);
    rest();
    rest();
}

// W and the left button held while it turns the mouse
static void play(void) {
    rest();
    hand[L].y = 1.0f;
    hand[R].trigger = 1.0f;
    step();
    CHECK(keysDown['W'] && held() == 1 && buttons == VR_BUTTON_LEFT);
    turn(20, -0.5f, 0.2f);
    CHECK(mouseX >= 95 && mouseX <= 100 && mouseY <= -38 && mouseY >= -40);
    CHECK(keysDown['W'] && buttons == VR_BUTTON_LEFT);
}

// Everything let go of and nothing moving, with the controls still held
static void stopped(void) {
    CHECK(held() == 0 && buttons == 0);
    turn(20, -0.5f, 0.2f);
    CHECK(mouseX == 0 && mouseY == 0 && held() == 0 && buttons == 0);
}

// Back again: the controls still held do nothing until they are let go
static void waits(void) {
    turn(10, -0.5f, 0.2f);
    CHECK(c->motion.live && mouseX == 0 && mouseY == 0 && held() == 0 && buttons == 0);
    play();
}

static void offIsOff(void) {
    setUp(0);
    CHECK(!c->motion.on && !c->motion.live);
    hits = 0;
    turn(5, -0.1f, 0.0f);
    CHECK(hits == 5 && mouseX == 0);   // the ray on the picture has the PC's mouse
    hand[R].trigger = 1.0f;
    hold(3);
    CHECK(buttons == VR_BUTTON_LEFT && held() == 0);
    rest();
    shortcut();
    CHECK(c->padMode && !c->motion.on);
    shortcut();
    CHECK(!c->padMode && !c->motion.on);
}

// Native (lane mouse-160): [vr] reverse_scroll_sticks: the pointer's stick scrolls the other way round, both ways, and
// motion aim's stick, a wheel:up binding, still goes up
static void reversedScroll(void) {
    long got[2][2];
    for (int rev = 0; rev < 2; rev++) {
        setUp(0);
        st.reverse_scroll_sticks = rev;
        xrApplySettings(c, &st);
        for (int side = 0; side < 2; side++) {
            rest();
            wheel = hwheel = 0;
            if (side) hand[R].x = 1.0f; else hand[R].y = 1.0f;
            hold(20);
            got[rev][side] = side ? hwheel : wheel;
            CHECK((side ? wheel : hwheel) == 0);
        }
    }
    CHECK(got[0][0] >= SCROLL_HIRES_NOTCH && got[1][0] == -got[0][0]);
    CHECK(got[0][1] >= SCROLL_HIRES_NOTCH && got[1][1] == -got[0][1]);
    setUp(1);
    st.reverse_scroll_sticks = 1;
    xrApplySettings(c, &st);
    rest();
    wheel = 0;
    hand[R].y = 1.0f;
    hold(20);
    CHECK(c->motion.live && wheel == SCROLL_HIRES_NOTCH);
    rest();
}

static void plays(void) {
    setUp(1);
    CHECK(c->motion.on && c->motion.live && c->motion.ready && !c->padMode);
    hits = 0;
    play();
    CHECK(hits == 0 && !c->beamVisible && !c->padAttached);
    rest();
    CHECK(held() == 0 && buttons == 0);
    hand[L].trigger = 1.0f;
    step();
    CHECK(buttons == VR_BUTTON_RIGHT);
    rest();
    wheel = 0;
    hand[R].y = 1.0f;
    hold(20);
    CHECK(wheel == SCROLL_HIRES_NOTCH);
    rest();
    // The right grip brings the hand back with the keys still held; the left one is the finer aim
    play();
    hand[R].grip = 1.0f;
    turn(20, 0.5f, -0.2f);
    CHECK(mouseX == 0 && mouseY == 0 && keysDown['W'] && buttons == VR_BUTTON_LEFT);
    hand[R].grip = 0.0f;
    turn(1, 0.5f, 0.0f);
    CHECK(mouseX == 0);
    hand[L].grip = 1.0f;
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX >= 36 && mouseX <= 41);
    rest();
    // twice the speed
    st.motion_aim_speed = 200;
    xrApplySettings(c, &st);
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX >= 190 && mouseX <= 200);
    st.motion_aim_speed = 100;
    xrApplySettings(c, &st);
    // Native (lane ft-aim): up and down on its own, and a faster turn going further
    st.motion_aim_vertical = 50;
    xrApplySettings(c, &st);
    turn(20, -0.5f, 0.5f);
    CHECK(mouseX >= 95 && mouseX <= 100 && mouseY <= -47 && mouseY >= -51);
    st.motion_aim_vertical = 100;
    st.motion_aim_accel = 200;
    xrApplySettings(c, &st);
    turn(20, -2.0f, 0.0f);   // 288 degrees a second
    CHECK(mouseX >= 1180 && mouseX <= 1200);
    st.motion_aim_accel = 0;
    st.motion_aim_deadzone = 10;
    xrApplySettings(c, &st);
    turn(20, -0.06f, 0.0f);   // 8.6
    CHECK(mouseX == 0);
    st.motion_aim_deadzone = 1;
    xrApplySettings(c, &st);
    // with the controllers as a mouse switched off it plays the same
    pointer = 0;
    play();
    rest();
    pointer = 1;
    // [motion] in bindings.ini
    char path[] = "/tmp/mlxr-motionaim-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    static const char lines[] = "[motion]\nright.trigger = key:Q\nright.grip = mouse:middle\nright.bumper = none\nright.menu = app:passthrough\n"
                                 "left.view = app:passwindow\n";
    CHECK(write(fd, lines, sizeof(lines) - 1) == (ssize_t)sizeof(lines) - 1);
    close(fd);
    CHECK(xrBindLoad(c, path) == 0);
    rest();
    hand[R].trigger = hand[R].grip = 1.0f;
    turn(20, -0.5f, 0.0f);
    CHECK(keysDown['Q'] && buttons == VR_BUTTON_MIDDLE && mouseX > 90);
    rest();
    // app:passthrough on and off, motion aim still going
    c->alphaBlendSupported = 1;
    for (int i = 0; i < 2; i++) {
        hand[R].menu = 1;
        hold(3);
        CHECK(c->passthrough == !i && c->pickerChoice == (i ? ENV_CELL_VOID : ENV_CELL_PASSTHROUGH) && c->motion.live);
        rest();
    }
    // and app:passwindow, its place kept
    PassWin was = c->passWin;
    for (int i = 0; i < 2; i++) {
        hand[L].view = 1;
        hold(3);
        hand[L].view = 0;
        rest();
        CHECK(c->passWinOn == !i && c->motion.live && fabsf(c->passWin.width - was.width) < 1e-6f);
    }
    unlink(path);
    CHECK(xrBindLoad(c, path) == 0);
    unlink(path);
    rest();
}

static void stopsForAll(void) {
    setUp(1);
    // the tracking
    play();
    lost = 1;
    step();
    stopped();
    lost = 0;
    waits();
    // the headset off
    c->headsetOff = 1;
    step();
    stopped();
    c->headsetOff = 0;
    waits();
    // SteamVR's own menu
    c->sessionState = XR_SESSION_STATE_VISIBLE;
    step();
    stopped();
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    waits();
    // a panel, which the trigger still held does not press, and which has the ray while the game has nothing
    c->cogOpen = 1;
    step();
    stopped();
    hits = 0;
    hand[L].y = 0.0f;
    hold(10);
    CHECK(!c->motion.live && hits == 0 && c->triggerSwallowed[R]);
    c->cogOpen = 0;
    waits();
    // the stream
    c->streaming = 0;
    step();
    stopped();
    c->streaming = 1;
    waits();
    // the gamepad, and its own switch off again
    setPadMode(c, 1, "the test");
    step();
    CHECK(!c->motion.on && c->padMode && held() == 0 && buttons == 0);
    rest();
    setPadMode(c, 0, "the test");
    CHECK(!c->motion.on && !c->padMode);
}

static void waysInAndOut(void) {
    setUp(1);
    play();
    rest();
    presses = 0;
    // Too short a press of the shortcut is nothing to it
    hand[L].grip = 1.0f;
    step();
    hand[L].view = 1;
    hold(20);
    rest();
    CHECK(c->motion.on);
    shortcut();
    CHECK(!c->motion.on && !c->motion.live && !c->padMode && c->motion.setting);
    CHECK(presses == 0);   // no Esc out of the shortcut's View
    hits = 0;
    yaw = pitch = 0.0f;
    hold(5);
    CHECK(hits > 0);       // the pointer again
    c->kbOpen = 1;
    shortcut();
    CHECK(c->motion.on && c->motion.live && !c->kbOpen);
    play();
    rest();
    // Menu opens the settings, and View is Esc
    hand[L].view = 1;
    step();
    CHECK(keysDown[0x1B]);
    rest();
    hand[R].menu = 1;
    step();
    rest();
    CHECK(c->cogOpen && c->motion.on && !c->motion.live && held() == 0);
    // The settings' own switch
    CHECK(cogApplyOption(c, COG_OPTION_MOTION_AIM, 0) == SETTING_MOTION_AIM);
    CHECK(!c->motion.on && !c->motion.setting);
    CHECK(cogApplyOption(c, COG_OPTION_MOTION_AIM, 1) == SETTING_MOTION_AIM);
    CHECK(c->motion.on && c->motion.setting && !c->motion.live);
    CHECK(cogOptionValue(c, COG_OPTION_GAMEPAD, 0) == -1);
    // Drawn: neither mode's cell is lit, nor the bar's Gamepad button; and the notice once it starts
    c->cogTab = COG_TAB_CONTROLS;
    scene_frame(s, NULL);
    const UiView* v = xrPanelsLastView(c);
    CHECK(ui_cog_option_cell(v, COG_OPTION_GAMEPAD) == -1 && ui_cog_option_cell(v, COG_OPTION_MOTION_AIM) == 1);
    c->cogOpen = 0;
    hold(3);
    CHECK(c->motion.live);
    memset(&c->notices, 0, sizeof(c->notices));
    noticePush(&c->notices, TOAST_MOTION_AIM, 0);
    step();
    CHECK(c->notices.current.kind == TOAST_MOTION_AIM);
    xrPanelsToast(c, TOAST_MOTION_AIM, 0);   // as the session does with IN_TOAST
    scene_frame(s, NULL);
    CHECK(c->toastDrawnKind == TOAST_MOTION_AIM);
    play();
}

// Native (lane ft-aim): [vr] motion_aim_hand = left
static void leftHand(void) {
    setUp(1);
    // changed under held keys: they are let go, and nothing starts until the controls are
    play();
    st.motion_aim_hand = MOTION_AIM_HAND_LEFT;
    xrApplySettings(c, &st);
    step();
    aimHand = L;
    stopped();
    rest();
    rest();
    CHECK(c->motion.live && c->motion.ready);
    // the right controller walks, the left one shoots and turns the mouse
    hand[R].y = 1.0f;
    hand[L].trigger = 1.0f;
    step();
    CHECK(keysDown['W'] && held() == 1 && buttons == VR_BUTTON_LEFT);
    turn(20, -0.5f, 0.2f);
    CHECK(mouseX >= 95 && mouseX <= 100 && mouseY <= -38 && mouseY >= -40);
    // its grip brings the hand back, the right one is the finer aim
    hand[L].grip = 1.0f;
    turn(20, 0.5f, -0.2f);
    CHECK(mouseX == 0 && mouseY == 0 && keysDown['W'] && buttons == VR_BUTTON_LEFT);
    hand[L].grip = 0.0f;
    turn(1, 0.5f, 0.0f);
    hand[R].grip = 1.0f;
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX >= 36 && mouseX <= 41);
    rest();
    CHECK(held() == 0 && buttons == 0);
    // View is still Esc, and still the shortcut's with the left grip
    presses = 0;
    hand[L].view = 1;
    hold(3);
    CHECK(keysDown[0x1B] && held() == 1);
    rest();
    shortcut();
    CHECK(!c->motion.on && !c->padMode);
    shortcut();
    CHECK(c->motion.on && c->motion.ready);
    // the right controller turning is nothing, the left one lost stops it, and so does its not being there
    aimHand = R;
    turn(20, -0.5f, 0.2f);
    CHECK(mouseX == 0 && mouseY == 0);
    aimHand = L;
    lost = 1;
    hold(3);
    CHECK(c->motion.live && !c->motion.ready);
    lost = 0;
    c->profileKind[R] = PROFILE_NONE;
    rest();
    turn(20, -0.5f, 0.0f);
    CHECK(mouseX >= 95 && mouseX <= 100);
    c->profileKind[R] = PROFILE_CONTROLLER;
    c->profileKind[L] = PROFILE_NONE;
    hold(3);
    CHECK(!c->motion.live);
    c->profileKind[L] = PROFILE_CONTROLLER;
    rest();
    // Pointing controller is pointer mode's: it changes nothing here, whichever it says
    for (int p = POINT_HAND_RIGHT; p <= POINT_HAND_LEFT; p++) {
        st.point_hand = p;
        xrApplySettings(c, &st);
        rest();
        hand[R].y = 1.0f;
        hand[L].trigger = 1.0f;
        turn(20, -0.5f, 0.0f);
        CHECK(keysDown['W'] && held() == 1 && buttons == VR_BUTTON_LEFT && mouseX >= 90);
        rest();
        CHECK(held() == 0 && buttons == 0);
    }
}

// Native (lane ft-aim): a ray on the PC Keys sheet holds the aim, the aiming hand's own, and the other one's too
// where the sheet is on a wrist, since that is the aiming hand's
static void keysHoldAim(void) {
    for (int left = 0; left < 2; left++) {
        for (int position = PC_KEYS_WRIST; position <= PC_KEYS_FLOAT; position++) {
            for (int on = -1; on < 2; on++) {   // no ray on it, the left one, the right one
                setUp(1);
                st.motion_aim_hand = left ? MOTION_AIM_HAND_LEFT : MOTION_AIM_HAND_RIGHT;
                xrApplySettings(c, &st);
                aimHand = left ? L : R;
                rest();
                rest();
                c->pcKeysPosition = position;
                mouseX = 0;
                for (int i = 0; i < 20; i++) {
                    c->keysWoken = on < 0 ? 0 : 1 << on;   // the frame's rays put it out again
                    yaw -= 0.5f;
                    step();
                }
                int holds = on == aimHand || (on >= 0 && position == PC_KEYS_WRIST);
                CHECK(c->motion.ready && (holds ? mouseX == 0 : mouseX >= 90 && mouseX <= 100));
                c->pcKeysPosition = PC_KEYS_PANEL;
                c->keysWoken = 0;
            }
        }
    }
}

// Native (lane ft-aim): [vr] controllers_start = gamepad, through the same way in as the shortcut
static void stream(int on) {   // as xr_session.c says one started or ended
    c->playStartNs = on ? nowT : 0;
    c->streaming = on;
}

static void newStream(int gamepad, int aim) {
    rest();
    setUp(aim);
    stream(0);
    step();
    c->videoShown = 0;
    st.controllers_start = gamepad;
    xrApplySettings(c, &st);
    memset(&c->notices, 0, sizeof(c->notices));
    stream(1);
    hold(5);
    CHECK(!c->padMode);   // no picture yet
}

// A session has an XrCtx of its own, and xr_app_run hands it padStartKept's of the one before. Its first frame has
// not been told of the stream yet
static void toFlatAndBack(void) {
    int64_t kept = padStartKept(&c->padStart, c->padMode), started = c->playStartNs;
    memset(&c->padStart, 0, sizeof(c->padStart));
    c->padMode = 0;
    c->padStart.over = kept;
    c->playStartNs = c->streaming = 0;
    step();
    c->playStartNs = started;
    c->streaming = 1;
}

static void startsAsGamepad(void) {
    // Off, a stream starts as the pointer
    newStream(PAD_START_POINTER, 0);
    c->videoShown = 1;
    hold(20);
    CHECK(!c->padMode && c->notices.current.kind != TOAST_GAMEPAD_MODE && !c->padAttached);
    // A control still held, a panel up or a controller missing: not yet, and the panel stays
    newStream(PAD_START_GAMEPAD, 0);
    hand[R].trigger = 1.0f;
    c->videoShown = 1;
    hold(5);
    CHECK(!c->padMode && buttons == VR_BUTTON_LEFT);
    c->hintOpen = 1;
    rest();
    CHECK(!c->padMode && c->hintOpen);
    c->hintOpen = 0;
    c->profileKind[L] = PROFILE_NONE;
    hold(5);
    CHECK(!c->padMode);
    c->profileKind[L] = PROFILE_CONTROLLER;
    step();
    CHECK(c->padMode && c->padAttached);
    // Its notice is gamepad mode's own, which says the way back, and the way back works
    CHECK(c->notices.current.kind == TOAST_GAMEPAD_MODE);
    shortcut();
    CHECK(!c->padMode && c->notices.current.kind == TOAST_POINTER_MODE);
    // Once a stream: neither the picture coming back nor the settings read again bring it back
    c->videoShown = 0;
    hold(5);
    c->videoShown = 1;
    xrApplySettings(c, &st);
    hold(20);
    CHECK(!c->padMode);
    // nor Switch to Flat and back, which is a new session in the same stream
    toFlatAndBack();
    hold(20);
    CHECK(!c->padMode);
    // which has gamepad mode again where that was left on
    shortcut();
    CHECK(c->padMode);
    toFlatAndBack();
    CHECK(!c->padMode);
    hold(20);
    CHECK(c->padMode);
    shortcut();
    CHECK(!c->padMode);
    // The shortcut used before the picture is the user's own word
    newStream(PAD_START_GAMEPAD, 0);
    shortcut();
    CHECK(c->padMode);
    shortcut();
    c->videoShown = 1;
    hold(20);
    CHECK(!c->padMode);
    // The next stream starts in it again. The headset's own list between the two has a pointer
    stream(0);
    hold(3);
    stream(1);
    hold(3);
    CHECK(c->padMode);
    stream(0);
    hold(3);
    CHECK(!c->padMode);
    // but gamepad mode the user turned on stays as it is
    c->padStartMode = PAD_START_POINTER;
    stream(1);
    hold(3);
    shortcut();
    CHECK(c->padMode);
    stream(0);
    hold(3);
    CHECK(c->padMode);
    // Motion aim has its own start, and its shortcut never ends up in the gamepad
    newStream(PAD_START_GAMEPAD, 1);
    c->videoShown = 1;
    hold(20);
    CHECK(!c->padMode && c->motion.on && c->motion.live);
    shortcut();
    CHECK(!c->padMode && !c->motion.on);
    hold(20);
    CHECK(!c->padMode);
    shortcut();
    CHECK(!c->padMode && c->motion.on);
}

int main(void) {
    s = scene_new();
    c = s->ctx;
    offIsOff();
    reversedScroll();
    plays();
    stopsForAll();
    waysInAndOut();
    startsAsGamepad();
    leftHand();
    keysHoldAim();
    scene_free(s);
    return checksDone("m4 motionaim");
}
