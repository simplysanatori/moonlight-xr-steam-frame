// Moonlight XR Native, tests/m4: the 2026 Steam Controller as a hand's controller (xr_steam.h) through the
// input pass's seams, from a tracked sample (as the helper sends it) and from made-up sensor data to what
// the PC is sent: the ray on the picture, the clicks, the wheel, the settings panel, a grab of the bar;
// beside a Frame controller in the other hand; gamepad mode giving it back to the game, and never both; a
// runtime that has a controller there itself; and the helper's pipe and the driver's detection. GPLv3.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "Limelight.h"
#include "check.h"
#include "sc_pad.h"
#include "scene.h"
#include "xr_steamtrack.h"

#define FAKE(n) ((uintptr_t)(n))
#define VIEW ((XrSpace)FAKE(0x703))
#define LOCAL ((XrSpace)FAKE(0x704))
#define LEFT_AIM ((XrSpace)FAKE(0x701))
#define RIGHT_AIM ((XrSpace)FAKE(0x702))
#define FRAME_NS 11111111LL

static int64_t g_now = 1000000000LL;
static float g_out[IN_SLOTS];
// The Frame's left controller, and a right one where the runtime has it
static struct { int there; float yaw, trigger; int button; } g_frame[2];
static ScWire g_wire;
static int g_sample;
static float g_scroll;

static const XrQuaternionf kLevel = { 0.0f, 0.0f, 0.0f, 1.0f };
static const Vec3 kUp = { 0.0f, 1.0f, 0.0f };

static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    (void)ctx; (void)base; (void)time;
    out->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT
            | XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    out->pose.position = (XrVector3f){ 0.0f, 0.0f, 0.0f };
    out->pose.orientation = kLevel;
    if (space == VIEW) return XR_SUCCESS;
    int h = space == RIGHT_AIM ? HAND_RIGHT : HAND_LEFT;
    if ((space == RIGHT_AIM || space == LEFT_AIM) && g_frame[h].there) {
        out->pose.position = (XrVector3f){ h == HAND_RIGHT ? 0.2f : -0.2f, -0.3f, -0.3f };
        out->pose.orientation = axisAngleQuat(kUp, g_frame[h].yaw);
        return XR_SUCCESS;
    }
    out->locationFlags = 0;
    return XR_ERROR_HANDLE_INVALID;
}
static int fakePoseActive(XrCtx* ctx, XrAction a, int hand) {
    (void)ctx; (void)a;
    return hand >= 0 && hand < 2 && g_frame[hand].there;
}
static float fakeFloat(XrCtx* ctx, XrAction a, int hand) {
    return hand >= 0 && hand < 2 && a == ctx->triggerAction ? g_frame[hand].trigger : 0.0f;
}
static int fakeBool(XrCtx* ctx, XrAction a, int hand) {
    if (a != ctx->rightClickAction) return 0;
    return hand < 0 ? g_frame[0].button || g_frame[1].button : g_frame[hand].button;
}
static XrVector2f fakeVec2(XrCtx* ctx, XrAction a, int hand) {
    (void)ctx; (void)a; (void)hand;
    return (XrVector2f){ 0.0f, 0.0f };
}

static void frames(XrCtx* c, int n) {
    for (int i = 0; i < n; i++) {
        g_now += FRAME_NS;
        c->predictedDisplayTime = (XrTime)g_now;
        if (g_sample) g_wire.ns = g_now;
        xrSteamTestSample(c, &g_wire);
        // As xrUpdateInput has them, the actions synced
        xrSteamInput(c, g_now, 1);
        xrPadStep(c);
        xrPointerFrameStep(c, g_now, 0, g_out);
        g_scroll += g_out[IN_SCROLL];
    }
}

static void pose(float out[7], float x, float y, float z, XrQuaternionf q) {
    const float v[7] = { x, y, z, q.x, q.y, q.z, q.w };
    memcpy(out, v, sizeof(v));
}

// Their space is ours turned half round and moved: what is given here is where it is in ours
static void theirs(float out[7], float x, float y, float z, float yaw, float pitch) {
    Vec3 right = { 1.0f, 0.0f, 0.0f };
    XrQuaternionf turn = axisAngleQuat(kUp, (float)M_PI);
    XrQuaternionf q = quatMul(axisAngleQuat(kUp, yaw), axisAngleQuat(right, pitch));
    pose(out, -x + 1.0f, y + 1.6f, -z - 2.0f, quatMul(turn, q));
}

static void tracked(float yaw, float pitch) {
    memset(&g_wire, 0, sizeof(g_wire));
    g_wire.magic = SC_WIRE_MAGIC;
    g_wire.flags = SC_WIRE_LIVE | SC_WIRE_HEAD;
    theirs(g_wire.head, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    theirs(g_wire.body, 0.1f, -0.3f, -0.4f, yaw, pitch);
    theirs(g_wire.cursor, 0.1f, -0.3f, -0.4f, yaw, pitch);
    g_sample = 1;
}

static void setUp(Scene* s) {
    XrCtx* c = s->ctx;
    xrSteamRest(c);
    scene_reset(s);
    float place[10] = { 0.0f, 0.0f, -2.5f, 0.0f, 0.0f, 0.0f, 1.0f, 2.4f, 2.5f, -1.0f };
    xrSetScreenPose(c, place);
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[0] = LEFT_AIM;
    c->aimSpaces[1] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x801);
    c->triggerAction = (XrAction)FAKE(0x802);
    c->grabAction = (XrAction)FAKE(0x803);
    c->scrollAction = (XrAction)FAKE(0x804);
    c->rightClickAction = (XrAction)FAKE(0x805);
    c->middleClickAction = (XrAction)FAKE(0x806);
    c->toggleAction = (XrAction)FAKE(0x807);
    c->profileKind[0] = c->profileKind[1] = PROFILE_NONE;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->pointerSleepOn = 0;
    c->pointerAwake = 1;
    c->pointerOn = 1;
    c->padMode = 0;
    c->padButtonReady = 1;
    c->stickRightClick = 1;
    c->cogDragSlider = -1;
    memset(&c->pick, 0, sizeof(c->pick));   // nothing has pointed yet
    memset(&g_frame, 0, sizeof(g_frame));
    memset(&g_wire, 0, sizeof(g_wire));
    g_sample = 0;
    xrSteamSetting(c, SC_POINTER_TRACKED);
    g_now += 2000000000LL;
    frames(c, 3);
    CHECK(!c->steam.hand[0].on && !c->steam.hand[1].on && c->buttonsDown == 0);
}

static void trackedHandTest(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    // Nothing on either hand as the runtime has it, and a ray all the same: on the picture's middle
    float pitch = atan2f(0.3f, 2.1f), yaw = atan2f(0.1f, 2.1f);
    tracked(yaw, pitch);
    frames(c, 20);
    CHECK(c->steam.src == SC_SRC_TRACKED && c->steam.hand[HAND_RIGHT].on && !c->steam.hand[HAND_LEFT].on);
    CHECK(c->profileKind[HAND_RIGHT] == PROFILE_CONTROLLER);
    CHECK(g_out[IN_HIT] == 1.0f && c->beamVisible && c->beamHand == HAND_RIGHT);
    CHECK_NEAR(g_out[IN_U], 0.5, 0.01);
    CHECK_NEAR(g_out[IN_V], 0.5, 0.02);
    CHECK_NEAR(c->beamStart.x, 0.1, 0.1);
    CHECK_NEAR(c->beamStart.y, -0.3, 0.1);
    // The trigger, and the bumper (or the cursor pad pressed), are the left button
    g_wire.trigger = 1.0f;
    frames(c, 2);
    CHECK(c->buttonsDown == VR_BUTTON_LEFT);
    g_wire.trigger = 0.0f;
    frames(c, 2);
    CHECK(c->buttonsDown == 0);
    g_wire.flags |= SC_WIRE_BUMPER;
    frames(c, 2);
    CHECK(c->buttonsDown == VR_BUTTON_LEFT);
    g_wire.flags &= ~SC_WIRE_BUMPER;
    // The stick pressed is the right one
    g_wire.flags |= SC_WIRE_STICK;
    frames(c, 2);
    CHECK(c->buttonsDown == VR_BUTTON_RIGHT);
    g_wire.flags &= ~SC_WIRE_STICK;
    frames(c, 2);
    // The stick scrolls up, a finger drawn down the pad scrolls down
    g_scroll = 0.0f;
    g_wire.stick[1] = 1.0f;
    frames(c, 20);
    CHECK(g_scroll > 0.0f);
    g_wire.stick[1] = 0.0f;
    frames(c, 1);
    g_scroll = 0.0f;
    g_wire.flags |= SC_WIRE_PAD;
    frames(c, 1);
    CHECK(g_scroll == 0.0f);
    for (int i = 0; i < 20; i++) {
        g_wire.pad[1] -= 0.03f;
        frames(c, 1);
    }
    CHECK(g_scroll < 0.0f);
    g_wire.flags &= ~SC_WIRE_PAD;
    // B: the settings panel, and away again
    g_wire.flags |= SC_WIRE_BACK;
    frames(c, 30);
    g_wire.flags &= ~SC_WIRE_BACK;
    frames(c, 3);
    CHECK(c->cogOpen);
    g_wire.flags |= SC_WIRE_BACK;
    frames(c, 30);
    g_wire.flags &= ~SC_WIRE_BACK;
    frames(c, 3);
    CHECK(!c->cogOpen);
    // Controller Utils' cursor, 4 m back along the ray: the beam starts at the controller all the same
    theirs(g_wire.cursor, 0.1f + 4.0f * sinf(yaw) * cosf(pitch), -0.3f - 4.0f * sinf(pitch),
           -0.4f + 4.0f * cosf(yaw) * cosf(pitch), yaw, pitch);
    frames(c, 20);
    CHECK_NEAR(g_out[IN_U], 0.5, 0.01);
    CHECK_NEAR(c->beamStart.z, -0.4, 0.15);
    // Lost: the hand is empty again, nothing held
    g_wire.trigger = 1.0f;
    frames(c, 2);
    CHECK(c->buttonsDown == VR_BUTTON_LEFT);
    g_sample = 0;
    frames(c, 20);
    CHECK(c->steam.src == SC_SRC_NONE && c->profileKind[HAND_RIGHT] == PROFILE_NONE && c->buttonsDown == 0);
    // Back with the trigger still pulled: no click until it was let go
    g_sample = 1;
    frames(c, 10);
    CHECK(c->steam.hand[HAND_RIGHT].on && c->buttonsDown == 0);
    g_wire.trigger = 0.0f;
    frames(c, 2);
    g_wire.trigger = 1.0f;
    frames(c, 2);
    CHECK(c->buttonsDown == VR_BUTTON_LEFT);
    g_wire.trigger = 0.0f;
    frames(c, 2);
}

// The ray from the controller's place to a point
static void aimAt(XrCtx* c, Vec3 p) {
    float dx = p.x - 0.1f, dy = p.y + 0.3f, dz = p.z + 0.4f;
    float t = g_wire.trigger;
    unsigned flags = g_wire.flags;
    float g = g_wire.grip;
    tracked(atan2f(-dx, -dz), atan2f(dy, sqrtf(dx * dx + dz * dz)));
    g_wire.trigger = t;
    g_wire.grip = g;
    g_wire.flags = flags;
    frames(c, 25);
}

static void grabTest(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    tracked(0.0f, 0.0f);
    frames(c, 5);
    // The bar under the picture: looked for down the middle
    float height = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
    float y = -height * 0.5f;
    for (int i = 0; i < 60 && c->hoverKind != HOVER_BAR; i++) {
        y -= 0.01f;
        aimAt(c, (Vec3){ 0.0f, y, -2.5f });
    }
    CHECK(c->hoverKind == HOVER_BAR);
    XrVector3f was = c->screenPose.position;
    g_wire.grip = 1.0f;
    frames(c, 3);
    CHECK(c->grabMode == GRAB_MOVE && c->grabHand == HAND_RIGHT);
    aimAt(c, (Vec3){ 0.8f, y, -2.5f });
    CHECK(c->screenPose.position.x > was.x + 0.3f);
    CHECK(c->buttonsDown == 0);
    g_wire.grip = 0.0f;
    frames(c, 3);
    CHECK(c->grabMode == GRAB_NONE);
}

// The Frame's left controller in the other hand, and one on the same hand
static void besideTest(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    c->profileKind[HAND_LEFT] = PROFILE_CONTROLLER;
    g_frame[HAND_LEFT].there = 1;
    g_frame[HAND_LEFT].yaw = -atan2f(0.2f, 2.2f);
    frames(c, 20);
    CHECK(c->beamHand == HAND_LEFT && g_out[IN_HIT] == 1.0f);
    tracked(0.0f, atan2f(0.3f, 2.1f));
    frames(c, 20);
    CHECK(c->steam.hand[HAND_RIGHT].on && !c->steam.hand[HAND_LEFT].on);
    // Each clicks where it points, and the press takes the pointer
    g_wire.trigger = 1.0f;
    frames(c, 3);
    CHECK(c->beamHand == HAND_RIGHT && c->buttonsDown == VR_BUTTON_LEFT);
    g_wire.trigger = 0.0f;
    frames(c, 60);
    g_frame[HAND_LEFT].trigger = 1.0f;
    frames(c, 3);
    CHECK(c->buttonsDown == VR_BUTTON_LEFT);
    g_frame[HAND_LEFT].trigger = 0.0f;
    frames(c, 3);
    // A controller the runtime has on that very hand is the one that counts
    g_sample = 0;
    frames(c, 20);
    c->profileKind[HAND_RIGHT] = PROFILE_CONTROLLER;
    g_frame[HAND_RIGHT].there = 1;
    g_sample = 1;
    g_wire.trigger = 0.0f;
    frames(c, 5);
    CHECK(!c->steam.hand[HAND_RIGHT].on && c->steam.src == SC_SRC_NONE);
    // The left role is the left hand
    c->profileKind[HAND_LEFT] = c->profileKind[HAND_RIGHT] = PROFILE_NONE;
    g_frame[0].there = g_frame[1].there = 0;
    g_wire.flags |= SC_WIRE_LEFT;
    frames(c, 20);
    CHECK(c->steam.hand[HAND_LEFT].on && !c->steam.hand[HAND_RIGHT].on);
    CHECK(c->beamHand == HAND_LEFT);
    // Its buttons are the right controller's in the bindings all the same: B is the settings panel
    g_wire.flags |= SC_WIRE_BACK;
    frames(c, 30);
    g_wire.flags &= ~SC_WIRE_BACK;
    frames(c, 3);
    CHECK(c->cogOpen);
}

static uint64_t g_us;
static PadOutPacket g_pad;
static PadOutPacket padIn(int buttons, int rt) {
    memset(&g_pad, 0, sizeof(g_pad));
    g_pad.buttonFlags = buttons;
    g_pad.rightTrigger = (unsigned char)rt;
    PadOutPacket pk = g_pad;
    scpState(scPadGlobal(), 5, &pk);
    return pk;
}
// Frames with the controller's sensors running, turning at yaw rad/s
static void live(XrCtx* c, int n, float yaw) {
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < 3; k++) {
            g_us += 3704;
            scpSensor(scPadGlobal(), 5, 0, 0.0f, SC_GRAVITY, 0.0f, g_us, g_now);
            scpSensor(scPadGlobal(), 5, 1, 0.0f, yaw, 0.0f, g_us, g_now);
        }
        frames(c, 1);
    }
}

static void gyroTest(Scene* s) {
    XrCtx* c = s->ctx;
    ScPad* pad = scPadGlobal();
    setUp(s);
    scpAdd(pad, 5, 0x28de, 0x1302, 1);
    // By default its own gyroscope points at nothing: a gamepad
    live(c, 30, 0.0f);
    CHECK(c->steam.src == SC_SRC_NONE && !scpWantsSensors(pad, 5));
    CHECK(padIn(A_FLAG, 255).rightTrigger == 255);
    padIn(0, 0);
    // Asked for: the ray is where the head looks, the picture's middle
    xrSteamSetting(c, SC_POINTER_GYRO);
    frames(c, 1);
    CHECK(scpWantsSensors(pad, 5));
    live(c, 30, 0.0f);
    CHECK(c->steam.src == SC_SRC_GYRO && c->steam.hand[HAND_RIGHT].on);
    CHECK(g_out[IN_HIT] == 1.0f);
    CHECK_NEAR(g_out[IN_U], 0.5, 0.02);
    CHECK_NEAR(g_out[IN_V], 0.5, 0.02);
    // Turned right by 10 degrees
    live(c, 20, -0.5f * (float)M_PI / 180.0f * 90.0f);
    live(c, 20, 0.0f);
    CHECK(g_out[IN_U] > 0.6f);
    // View puts it back
    padIn(BACK_FLAG, 0);
    live(c, 20, 0.0f);
    CHECK_NEAR(g_out[IN_U], 0.5, 0.02);
    padIn(0, 0);
    // The trigger clicks and the PC's game hears nothing of it; A is the right button
    PadOutPacket host = padIn(0, 255);
    live(c, 3, 0.0f);
    CHECK(c->buttonsDown == VR_BUTTON_LEFT && host.rightTrigger == 0);
    host = padIn(A_FLAG, 0);
    live(c, 3, 0.0f);
    CHECK(c->buttonsDown == VR_BUTTON_RIGHT && host.buttonFlags == 0);
    padIn(0, 0);
    live(c, 3, 0.0f);
    // L4 and R4 held: gamepad mode, everything on it the game's once let go, no Xbox pad of ours beside it
    host = padIn(PADDLE1_FLAG | PADDLE2_FLAG, 0);
    CHECK(host.buttonFlags == 0);
    live(c, 60, 0.0f);
    CHECK(c->padMode && !c->steam.hand[HAND_RIGHT].on && c->profileKind[HAND_RIGHT] == PROFILE_NONE);
    CHECK(!c->padAttached);
    CHECK(padIn(PADDLE1_FLAG | PADDLE2_FLAG, 0).buttonFlags == 0);
    padIn(0, 0);
    live(c, 3, 0.0f);
    CHECK(padIn(A_FLAG, 255).rightTrigger == 255);
    live(c, 3, 0.0f);
    CHECK(c->buttonsDown == 0);
    // Back to the pointer with the trigger down: let go in the game, and no click here
    host = padIn(PADDLE1_FLAG | PADDLE2_FLAG, 255);
    live(c, 60, 0.0f);
    CHECK(!c->padMode && c->steam.hand[HAND_RIGHT].on && c->buttonsDown == 0);
    CHECK(padIn(0, 255).rightTrigger == 0);
    live(c, 3, 0.0f);
    CHECK(c->buttonsDown == 0);
    padIn(0, 0);
    live(c, 3, 0.0f);
    // Its right hand is the left's when the Frame's right controller is there
    xrSteamRest(c);
    c->profileKind[HAND_RIGHT] = PROFILE_CONTROLLER;
    g_frame[HAND_RIGHT].there = 1;
    live(c, 3, 0.0f);
    CHECK(c->steam.hand[HAND_LEFT].on && !c->steam.hand[HAND_RIGHT].on);
    CHECK(c->profileKind[HAND_RIGHT] == PROFILE_CONTROLLER);
    // A there is the right button, once, and up again
    live(c, 40, 0.0f);
    g_frame[HAND_RIGHT].yaw = 2.0f;   // the other's ray is out of the way
    live(c, 40, 0.0f);
    padIn(A_FLAG, 0);
    int downs = 0, was = c->buttonsDown;
    for (int i = 0; i < 10; i++) {
        live(c, 1, 0.0f);
        downs += (c->buttonsDown & ~was) == VR_BUTTON_RIGHT;
        was = c->buttonsDown;
    }
    CHECK(downs == 1 && was == VR_BUTTON_RIGHT);
    padIn(0, 0);
    live(c, 3, 0.0f);
    CHECK(c->buttonsDown == 0);
    // The Frame's left controller picked up as well, the right one gone: it moves over
    c->steam.runtime[HAND_LEFT].kind = PROFILE_CONTROLLER;   // as refreshInputSource keeps it
    c->profileKind[HAND_RIGHT] = PROFILE_NONE;
    g_frame[HAND_RIGHT].there = 0;
    live(c, 2, 0.0f);
    CHECK(c->steam.hand[HAND_RIGHT].on && !c->steam.hand[HAND_LEFT].on);
    CHECK(c->profileKind[HAND_LEFT] == PROFILE_CONTROLLER);
    c->profileKind[HAND_LEFT] = PROFILE_NONE;
    // Tracked beats it, on the hand SteamVR gives
    c->profileKind[HAND_RIGHT] = PROFILE_NONE;
    g_frame[HAND_RIGHT].there = 0;
    tracked(0.0f, 0.0f);
    live(c, 3, 0.0f);
    CHECK(c->steam.src == SC_SRC_TRACKED && c->steam.hand[HAND_RIGHT].on && !c->steam.hand[HAND_LEFT].on);
    CHECK(padIn(A_FLAG, 0).buttonFlags == 0);
    // Quiet sensors and no tracking: a gamepad again
    padIn(0, 0);
    g_sample = 0;
    frames(c, 150);
    CHECK(c->steam.src == SC_SRC_NONE && padIn(A_FLAG, 0).buttonFlags == A_FLAG);
    padIn(0, 0);
    // VR ends with it the pointer (Switch to Flat): the PC has it back at once, but for what is still held
    live(c, 30, 0.0f);
    CHECK(c->steam.src == SC_SRC_GYRO && scpWantsSensors(pad, 5));
    CHECK(padIn(A_FLAG, 0).buttonFlags == 0);
    scpTakeChanged(pad);
    xrSteamDestroy(c);
    CHECK(!scpWantsSensors(pad, 5) && scpTakeChanged(pad));
    CHECK(padIn(A_FLAG, 0).buttonFlags == 0);
    padIn(0, 0);
    PadOutPacket back = padIn(A_FLAG, 255);
    CHECK(back.buttonFlags == A_FLAG && back.rightTrigger == 255);
    CHECK(!scpSensor(pad, 5, 1, 0.0f, 0.0f, 0.0f, g_us, g_now));
    padIn(0, 0);
    scpRemove(pad, 5);
    frames(c, 1);
    xrSteamSetting(c, SC_POINTER_OFF);
    tracked(0.0f, 0.0f);
    frames(c, 5);
    CHECK(c->steam.src == SC_SRC_NONE);
}

static void pipeTest(void) {
    // Samples cut anywhere
    unsigned char buf[sizeof(ScWire) * 4];
    ScWire a = { .magic = SC_WIRE_MAGIC, .ns = 1 }, b = a, got;
    b.ns = 2;
    int len = 100;
    memcpy(buf, &a, 100);
    CHECK(scTrackTake(buf, &len, &got) == 0 && len == 100);
    memcpy(buf + 100, (unsigned char*)&a + 100, sizeof(a) - 100);
    memcpy(buf + sizeof(a), &b, sizeof(b));
    memcpy(buf + 2 * sizeof(a), &a, 30);
    len = 2 * (int)sizeof(a) + 30;
    CHECK(scTrackTake(buf, &len, &got) == 1 && got.ns == 2 && len == 30);
    memset(buf, 7, sizeof(buf));
    len = sizeof(a);
    CHECK(scTrackTake(buf, &len, &got) == -1);

    // The driver among SteamVR's, by what its manifest says
    char dir[] = "/tmp/mlxr-steam-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char path[256], drv[256], man[300];
    snprintf(path, sizeof(path), "%s/openvrpaths.vrpath", dir);
    snprintf(drv, sizeof(drv), "%s/native-driver", dir);
    snprintf(man, sizeof(man), "%s/driver.vrdrivermanifest", drv);
    CHECK(!scTrackDriverThere(path));
    FILE* f = fopen(path, "w");
    fprintf(f, "{ \"external_drivers\" : [ \"%s/gone\", \"%s\" ], \"runtime\" : [ \"/x\" ] }\n", dir, drv);
    fclose(f);
    CHECK(!scTrackDriverThere(path));
    mkdir(drv, 0755);
    f = fopen(man, "w");
    fputs("{ \"name\": \"other\" }", f);
    fclose(f);
    CHECK(!scTrackDriverThere(path));
    f = fopen(man, "w");
    fputs("{ \"name\": \"controllerutils_native\" }", f);
    fclose(f);
    CHECK(scTrackDriverThere(path));
    unlink(man);
    rmdir(drv);
    unlink(path);
    rmdir(dir);
}

// The helper started for real, a script in its place: only with the driver there, without what marks the game,
// its samples read, stopped when it is not wanted
static void put(const char* path, const void* data, size_t n, int mode) {
    FILE* f = fopen(path, "w");
    CHECK(f != NULL && fwrite(data, 1, n, f) == n);
    if (f) fclose(f);
    chmod(path, (mode_t)mode);
}
static void helperTest(void) {
    char dir[] = "/tmp/mlxr-steam-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char sub[200], vrpath[256], man[256], bin[256], tool[256], said[256], text[1200];
    snprintf(sub, sizeof(sub), "%s/openvr", dir);
    snprintf(vrpath, sizeof(vrpath), "%s/openvrpaths.vrpath", sub);
    snprintf(man, sizeof(man), "%s/driver.vrdrivermanifest", dir);
    snprintf(bin, sizeof(bin), "%s/samples", dir);
    snprintf(tool, sizeof(tool), "%s/tool", dir);
    snprintf(said, sizeof(said), "%s/said", dir);
    mkdir(sub, 0755);
    const int64_t now = 50000000000LL;
    ScWire w[2];
    memset(w, 0, sizeof(w));
    w[0].magic = w[1].magic = SC_WIRE_MAGIC;
    w[0].ns = now - 1;
    w[1].ns = now;
    put(bin, w, sizeof(w), 0644);
    int n = snprintf(text, sizeof(text), "#!/bin/sh\necho \"$1 [$SteamAppId$SteamGameId$SteamOverlayGameId$LD_PRELOAD]\" > '%s'\n"
                     "cat '%s'\nexec sleep 20\n", said, bin);
    put(tool, text, (size_t)n, 0755);
    n = snprintf(text, sizeof(text), "{ \"external_drivers\" : [ \"%s\" ] }", dir);
    put(vrpath, text, (size_t)n, 0644);
    setenv("XDG_CONFIG_HOME", dir, 1);
    setenv("MLXR_FRAME_TOOLS", tool, 1);
    setenv("SteamAppId", "1", 1);
    setenv("SteamGameId", "2", 1);
    ScTrack* t = scTrackNew();
    ScWire got;
    // No driver there: nothing is started, and it is not looked for again at once
    CHECK(!scTrackRead(t, 1, now, &got));
    usleep(100000);
    CHECK(access(said, F_OK) != 0);
    const char* driver = "{ \"name\": \"controllerutils_native\" }";
    put(man, driver, strlen(driver), 0644);
    CHECK(!scTrackRead(t, 1, now, &got));
    int ok = 0;
    CHECK(!scTrackRead(t, 0, now, &got));   // not wanted: looked for at once when it is again
    for (int i = 0; i < 300 && !ok; i++) {
        ok = scTrackRead(t, 1, now, &got);
        usleep(10000);
    }
    CHECK(ok && got.ns == now);
    CHECK(!scTrackRead(t, 1, now + SC_TRACK_FRESH_NS, &got));   // old by then
    FILE* f = fopen(said, "r");
    CHECK(f != NULL && fgets(text, sizeof(text), f) != NULL && strcmp(text, "steam-controller []\n") == 0);
    if (f) fclose(f);
    CHECK(!scTrackRead(t, 0, now, &got));
    scTrackFree(t);
    unsetenv("XDG_CONFIG_HOME");
    unsetenv("MLXR_FRAME_TOOLS");
    unsetenv("SteamAppId");
    unsetenv("SteamGameId");
    unlink(said); unlink(tool); unlink(bin); unlink(man); unlink(vrpath);
    rmdir(sub);
    rmdir(dir);
}

int main(void) {
    Scene* s = scene_new();
    CHECK(s != NULL);
    trackedHandTest(s);
    grabTest(s);
    besideTest(s);
    gyroTest(s);
    pipeTest();
    helperTest();
    scene_free(s);
    return checksDone("steam");
}
