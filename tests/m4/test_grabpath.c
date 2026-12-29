// Moonlight XR Native, tests/m4: holds of the picture's bar through the whole input code (xrUpdateInput,
// the controllers read through the seams as in test_layergate) and xrBuildLayers, at 144 Hz. The trigger
// and the grip on the bar in the Gun and the other models, what the PC hears of it, how a hold ends, and
// where the beam that is drawn points. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "check.h"
#include "overlay_model.h"
#include "scene.h"

#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static XrResult syncSays = XR_SUCCESS;
XrResult XRAPI_CALL xrSyncActions(XrSession session, const XrActionsSyncInfo* info) {
    (void)session; (void)info;
    return syncSays;
}

#define FRAME_NS 6944444LL
#define DEG 0.0174532925f
#define FAKE(n) ((uintptr_t)(n))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))

typedef struct { int live; XrPosef pose; float trigger, grip; XrVector2f stick; } Hand;
static Hand hand[2];
static XrPosef head;
static int64_t nowT = 1000000000LL;

// The session's clock is the test's: a frame is 1/144 s however long it takes here
int clock_gettime(clockid_t id, struct timespec* ts) {
    if (id != CLOCK_MONOTONIC) {
        return (int)syscall(SYS_clock_gettime, id, ts);
    }
    ts->tv_sec = (time_t)(nowT / 1000000000LL);
    ts->tv_nsec = (long)(nowT % 1000000000LL);
    return 0;
}
static float out[IN_SLOTS];

static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* o) {
    (void)ctx; (void)base; (void)time;
    int h = space == LEFT_AIM ? 0 : (space == RIGHT_AIM ? 1 : -1);
    if (space == VIEW) {
        o->locationFlags = 0xf;
        o->pose = head;
        return XR_SUCCESS;
    }
    if (h < 0 || !hand[h].live) {
        return XR_ERROR_RUNTIME_FAILURE;
    }
    o->locationFlags = 0xf;
    o->pose = hand[h].pose;
    return XR_SUCCESS;
}
static int fakePoseActive(XrCtx* ctx, XrAction a, int h) {
    (void)ctx; (void)a;
    return h >= 0 && h < 2 && hand[h].live;
}
static float fakeFloat(XrCtx* ctx, XrAction a, int h) {
    if (h < 0 || h > 1) return 0.0f;
    return a == ctx->triggerAction ? hand[h].trigger : (a == ctx->grabAction ? hand[h].grip : 0.0f);
}
static int leftView;   // the left View button
static int fakeBool(XrCtx* ctx, XrAction a, int h) { return h == 0 && a == ctx->menuAction && leftView; }
static XrVector2f fakeVec2(XrCtx* ctx, XrAction a, int h) {
    XrVector2f z = { 0, 0 };
    return h >= 0 && h < 2 && a == ctx->scrollAction ? hand[h].stick : z;
}

static XrPosef aimAt(Vec3 from, Vec3 target) {
    Vec3 d = vecNorm(vecSub(target, from));
    Vec3 z = { -d.x, -d.y, -d.z };
    Vec3 up = { 0, 1, 0 };
    Vec3 x = vecNorm(vecCross(up, z));
    Vec3 y = vecCross(z, x);
    XrPosef p = { quatFromBasis(x, y, z), { from.x, from.y, from.z } };
    return p;
}

static const Vec3 RIGHT = { 0.25f, -0.35f, -0.3f };
static const Vec3 LEFT = { -0.25f, -0.4f, -0.25f };

// The picture width m wide, its middle at height y and away metres ahead, the right hand in front of it and
// the left one pointing up and out, as a hand that rests does
static void setUp(Scene* s, float width, float away, float y) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    float place[10] = { 0.0f, y, -away, 0.0f, 0.0f, 0.0f, 1.0f, width, 2.5f, -1.0f };
    xrSetScreenPose(c, place);
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[0] = LEFT_AIM;
    c->aimSpaces[1] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x401);
    c->triggerAction = (XrAction)FAKE(0x402);
    c->grabAction = (XrAction)FAKE(0x403);
    c->scrollAction = (XrAction)FAKE(0x404);
    c->rightClickAction = (XrAction)FAKE(0x405);
    c->middleClickAction = (XrAction)FAKE(0x406);
    c->toggleAction = (XrAction)FAKE(0x407);
    c->menuAction = (XrAction)FAKE(0x408);
    c->jointTracking = 0;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->pointerSleepOn = 0;
    c->padMode = 0;
    c->eyeGaze = 0;
    c->profileKind[0] = c->profileKind[1] = PROFILE_CONTROLLER;
    c->headPos = (XrVector3f){ 0, 0, 0 };
    c->inputReady = 1;
    c->placementValid = 1;
    c->pointerOn = 1;
    c->splash.phase = SPLASH_GONE;
    c->screenTurnSet = 0;
    memset(hand, 0, sizeof(hand));
    memset(&head, 0, sizeof(head));
    head.orientation.w = 1.0f;
    hand[0].live = hand[1].live = 1;
    Vec3 up = { -0.6f, 2.0f, -0.6f }, mid = { 0.0f, y, -away };
    hand[0].pose = aimAt(LEFT, up);
    hand[1].pose = aimAt(RIGHT, mid);
}

static void useGun(XrCtx* c, int gun, int reload) {
    c->modelOn = 1;
    c->modelKind = gun ? CONTROLLER_MODEL_GUN : CONTROLLER_MODEL_FRAME;
    xrSetLightgun(c, LIGHTGUN_AUTO, reload, 1);
}

static Vec3 barPoint(XrCtx* c) {
    BarFrame f = barFrame(c);
    Vec3 local = { 0.0f, -(f.height * 0.5f + f.width * BAR_DROP_FRAC), 0.0f };
    float yaw = 0.0f;
    curveLocal(&local, f.radius, f.curved, &yaw);
    Vec3 r = quatRotate(f.pose.orientation, local);
    Vec3 p = { f.pose.position.x + r.x, f.pose.position.y + r.y, f.pose.position.z + r.z };
    return p;
}

static Vec3 kbBarPoint(XrCtx* c) {
    float w, h, drop;
    kbBarGeometry(c, &w, &h, &drop);
    Vec3 local = { 0.0f, -drop, 0.0f };
    Vec3 r = quatRotate(c->kbPose.orientation, local);
    Vec3 p = { c->kbPose.position.x + r.x, c->kbPose.position.y + r.y, c->kbPose.position.z + r.z };
    return p;
}

static Vec3 slotPoint(XrCtx* c, int slot) {
    BarFrame f = barFrame(c);
    Vec3 local;
    float side;
    barSlotPlacement(slot, f.width, f.height, &local, &side);
    Vec3 r = quatRotate(f.pose.orientation, local);
    Vec3 p = { f.pose.position.x + r.x, f.pose.position.y + r.y, f.pose.position.z + r.z };
    return p;
}

static Vec3 picturePoint(XrCtx* c, float u, float v) {
    float h = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
    Vec3 p = { c->screenPose.position.x + (u - 0.5f) * c->screenWidth, c->screenPose.position.y + (0.5f - v) * h,
               c->screenPose.position.z };
    return p;
}

static Vec3 cornerPoint(XrCtx* c) {
    float side = cornerSide(c), high = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
    return picturePoint(c, 1.0f + side * 0.5f / c->screenWidth, -side * 0.5f / high);
}

// ---- the beam as it is drawn ----
typedef struct { int frames; float worstOff, steepest, offAtSteepest; int strays; } Beam;
static Beam beam;

static float degOff(Vec3 a, Vec3 b) {
    float d = vecDot(vecNorm(a), vecNorm(b));
    return acosf(d > 1.0f ? 1.0f : d < -1.0f ? -1.0f : d) / DEG;
}

// The beam's quad in the list: it must lie along the line from a hand to the beam's end, whatever the head
// and the hold do, and its turn off its hand's aim is kept
static void look(Scene* s) {
    XrCtx* c = s->ctx;
    UiRectPx b = xrAtlasRect(ATLAS_BEAM);
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD || q->subImage.imageRect.offset.x != b.x
                || q->subImage.imageRect.offset.y != b.y || q->subImage.imageRect.extent.width != b.w) {
            continue;
        }
        Vec3 y = { 0, 1, 0 }, f = { 0, 0, -1 };
        Vec3 up = quatRotate(q->pose.orientation, y);
        Vec3 start = { c->beamStart.x, c->beamStart.y, c->beamStart.z };
        Vec3 end = { c->beamEnd.x, c->beamEnd.y, c->beamEnd.z };
        Vec3 along = vecSub(end, start);
        if (degOff(up, along) > 0.5f) {
            beam.strays++;
        }
        int h = c->beamHand;
        if (h < 0 || h > 1) {
            beam.strays++;
            continue;
        }
        Vec3 from = { hand[h].pose.position.x, hand[h].pose.position.y, hand[h].pose.position.z };
        Vec3 d = vecSub(start, from);
        if (vecDot(d, d) > 1e-6f) {
            beam.strays++;
        }
        float off = degOff(along, quatRotate(hand[h].pose.orientation, f));
        float steep = fabsf(asinf(vecNorm(along).y)) / DEG;
        beam.frames++;
        if (off > beam.worstOff) beam.worstOff = off;
        if (steep > beam.steepest) {
            beam.steepest = steep;
            beam.offAtSteepest = off;
        }
    }
}

static int headLocked;
static void step(Scene* s) {
    XrCtx* c = s->ctx;
    nowT += FRAME_NS;
    c->predictedDisplayTime = (XrTime)nowT;
    float distance, quadWidth, curvature;
    xrDefaultPlacement(&distance, &quadWidth, &curvature);
    xrUpdateInput(c, distance, quadWidth, curvature, headLocked, 1, 0, 0, out);
    scene_frame(s, NULL);
    look(s);
}
static void steps(Scene* s, int n) {
    for (int i = 0; i < n; i++) step(s);
}
static void trigger(int on) { hand[1].trigger = on ? 1.0f : 0.0f; }
static void grip(int on) { hand[1].grip = on ? 1.0f : 0.0f; }

// ---- the trigger on the bar ----
static void triggerHolds(Scene* s) {
    XrCtx* c = s->ctx;
    for (int kind = 0; kind < 3; kind++) {   // the Frame's model, the Gun, the Gun with the reload
        setUp(s, 3.6f, 3.0f, 0.0f);
        useGun(c, kind > 0, kind == 2);
        hand[1].pose = aimAt(RIGHT, barPoint(c));
        steps(s, 20);
        CHECK(c->hoverKind == HOVER_BAR && c->lightgun.active == (kind > 0));
        XrPosef was = c->screenPose;
        long pulses = c->recoilPulses;
        // the press takes hold, and the PC hears none of it from its first frame to its last
        trigger(1);
        for (int i = 0; i < 40; i++) {
            step(s);
            CHECK(c->grabMode == GRAB_MOVE && c->grabByTrigger && c->bindMouse == 0);
            CHECK(out[IN_BUTTONS] == 0.0f && c->buttonsDown == 0);
        }
        // it carries the picture
        Vec3 to = barPoint(c);
        to.y += 0.6f;
        hand[1].pose = aimAt(RIGHT, to);
        steps(s, 40);
        CHECK(c->screenPose.position.y > was.position.y + 0.3f);
        // the ray over where the picture was, still held: nothing shoots
        hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
        steps(s, 10);
        CHECK(c->grabMode == GRAB_MOVE && out[IN_BUTTONS] == 0.0f);
        trigger(0);
        steps(s, 3);
        CHECK(c->grabMode == GRAB_NONE && c->buttonsDown == 0 && c->recoilPulses == pulses);

        // tracking lost in the hold: it ends, and the trigger still held clicks nothing when the hand is back on
        // the picture; the next press does
        setUp(s, 3.6f, 3.0f, 0.0f);
        hand[1].pose = aimAt(RIGHT, barPoint(c));
        steps(s, 20);
        trigger(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_MOVE);
        hand[1].live = 0;
        steps(s, 200);
        CHECK(c->grabMode == GRAB_NONE);
        hand[1].live = 1;
        hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
        steps(s, 60);
        CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f);
        trigger(0);
        steps(s, 30);
        trigger(1);
        steps(s, 10);
        CHECK(out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
        // and that shot, slid onto the bar, stays a shot
        hand[1].pose = aimAt(RIGHT, barPoint(c));
        steps(s, 10);
        CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
        trigger(0);
        steps(s, 10);
        CHECK(out[IN_BUTTONS] == 0.0f);

        // the dashboard opens in the hold (the session loses focus): it ends, as with the grip, and the
        // trigger still held when it closes shoots nothing
        for (int byGrip = 0; byGrip < 2; byGrip++) {
            setUp(s, 3.6f, 3.0f, 0.0f);
            hand[1].pose = aimAt(RIGHT, barPoint(c));
            steps(s, 20);
            byGrip ? grip(1) : trigger(1);
            steps(s, 5);
            CHECK(c->grabMode == GRAB_MOVE && c->grabByTrigger == !byGrip);
            XrSessionState focused = c->sessionState;
            c->sessionState = XR_SESSION_STATE_VISIBLE;
            steps(s, 10);
            CHECK(c->grabMode == GRAB_NONE);
            c->sessionState = focused;
            hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
            steps(s, 10);
            CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f);
            trigger(0);
            grip(0);
            steps(s, 10);
        }

        // the bar's buttons click as ever: no hold, nothing to the PC, not even slid onto the bar beside them
        setUp(s, 3.6f, 3.0f, 0.0f);
        c->cogOpen = 0;
        hand[1].pose = aimAt(RIGHT, slotPoint(c, BAR_SLOT_COG));
        steps(s, 20);
        CHECK(c->hoverKind == HOVER_COGBUTTON);
        trigger(1);
        for (int i = 0; i < 20; i++) {
            step(s);
            CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f && c->buttonsDown == 0);
        }
        CHECK(c->cogOpen);
        c->cogOpen = 0;
        hand[1].pose = aimAt(RIGHT, barPoint(c));
        for (int i = 0; i < 40; i++) {
            step(s);
            CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f);
        }
        trigger(0);
        steps(s, 10);
        CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f);

        // in a room, which holds the picture still, the bar takes nothing from either button
        setUp(s, 3.6f, 3.0f, 0.0f);
        hand[1].pose = aimAt(RIGHT, barPoint(c));
        steps(s, 20);
        CHECK(c->hoverKind == HOVER_BAR);
        c->roomStyle = ROOM_STYLE_FIRST;
        trigger(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_NONE);
        trigger(0);
        steps(s, 5);
        grip(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_NONE);
        grip(0);
        steps(s, 5);
        c->roomStyle = 0;
        steps(s, 5);
    }
    useGun(c, 0, 0);
}

// ---- the trigger on the keyboard's bar ----
// The void, then a room (which holds the picture still, but not the keyboard), whatever is drawn in the hand
static void keyboardBar(Scene* s) {
    XrCtx* c = s->ctx;
    for (int kind = 0; kind < 6; kind++) {   // the Frame's model, the Gun, the Gun with the reload; room: again
        int gun = kind % 3 > 0, room = kind >= 3;
        setUp(s, 3.6f, 3.0f, 0.0f);
        useGun(c, gun, kind % 3 == 2);
        c->roomStyle = room ? ROOM_STYLE_FIRST : 0;
        c->kbOpen = 1;
        c->kbMoved = 0;
        steps(s, 5);
        kbPlace(c);
        hand[1].pose = aimAt(RIGHT, kbBarPoint(c));
        steps(s, 20);
        CHECK(c->hoverKind == HOVER_KBBAR && c->lightgun.active == gun);
        XrPosef was = c->kbPose, picture = c->screenPose;
        long pulses = c->recoilPulses;
        trigger(1);
        for (int i = 0; i < 40; i++) {
            step(s);
            CHECK(c->grabMode == GRAB_KBMOVE && c->grabByTrigger && c->bindMouse == 0);
            CHECK(out[IN_BUTTONS] == 0.0f && c->buttonsDown == 0);
        }
        // it carries the keyboard and leaves the picture, and over the picture nothing shoots
        Vec3 to = kbBarPoint(c);
        to.y += 0.5f;
        hand[1].pose = aimAt(RIGHT, to);
        steps(s, 40);
        CHECK(c->kbPose.position.y > was.position.y + 0.2f);
        CHECK(memcmp(&c->screenPose, &picture, sizeof(picture)) == 0);
        hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
        steps(s, 20);
        CHECK(c->grabMode == GRAB_KBMOVE && out[IN_BUTTONS] == 0.0f);
        trigger(0);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_NONE && c->buttonsDown == 0 && c->recoilPulses == pulses);
        // the grip still takes it
        hand[1].pose = aimAt(RIGHT, kbBarPoint(c));
        steps(s, 40);
        CHECK(c->hoverKind == HOVER_KBBAR);
        grip(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_KBMOVE && !c->grabByTrigger);
        grip(0);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_NONE);
        if (room) {
            c->kbOpen = 0;
            c->roomStyle = 0;
            steps(s, 5);
            continue;
        }

        // a press started on the picture and slid onto the bar stays the PC's
        resetKeyboardPlacement(c);
        kbPlace(c);
        hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
        steps(s, 60);
        CHECK(c->hoverKind == HOVER_SCREEN);
        trigger(1);
        steps(s, 10);
        CHECK(out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
        hand[1].pose = aimAt(RIGHT, kbBarPoint(c));
        for (int i = 0; i < 40; i++) {
            step(s);
            CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
        }
        trigger(0);
        steps(s, 10);
        CHECK(out[IN_BUTTONS] == 0.0f);

        // the picture's corners: the trigger's without the Gun, the grip's alone with it
        c->kbOpen = 0;
        hand[1].pose = aimAt(RIGHT, cornerPoint(c));
        steps(s, 60);
        CHECK(c->hoverKind == HOVER_CORNER);
        trigger(1);
        steps(s, 5);
        CHECK(c->grabMode == (gun ? GRAB_NONE : GRAB_RESIZE));
        trigger(0);
        steps(s, 10);
        hand[1].pose = aimAt(RIGHT, cornerPoint(c));   // (the hold may have resized it)
        steps(s, 60);
        CHECK(c->hoverKind == HOVER_CORNER);
        grip(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_RESIZE);
        grip(0);
        steps(s, 5);
    }
    useGun(c, 0, 0);
}

// ---- the bar while the keyboard is up ----
// The frame's list has a button of the bar's row, or the picture's move bar (the keyboard's has the same art)
static int rowDrawn(Scene* s) {
    Vec3 pill = barPoint(s->ctx);
    UiRectPx b = xrAtlasRect(UI_PANEL_BUTTON_ATLAS), m = xrAtlasRect(ATLAS_HANDLE);
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        int x = q->subImage.imageRect.offset.x, y = q->subImage.imageRect.offset.y;
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD) {
            continue;
        }
        Vec3 d = { q->pose.position.x - pill.x, q->pose.position.y - pill.y, q->pose.position.z - pill.z };
        if ((y >= b.y && y < b.y + b.h && x >= b.x && x < b.x + b.w)
                || (x == m.x && y == m.y && vecDot(d, d) < 0.01f)) {
            return 1;
        }
    }
    return 0;
}

// The keyboard carried off to the side, so nothing of it is in front of the bar
static void keyboardAside(XrCtx* c) {
    c->kbOpen = 1;
    c->kbMoved = 1;
    c->kbMovedPose = c->screenPose;
    c->kbMovedPose.position.x -= 4.0f;
    kbPlace(c);
}

static void barUnderKeyboard(Scene* s) {
    XrCtx* c = s->ctx;
    static const struct { int slot, hover; } B[] = {
        { BAR_SLOT_ENV, HOVER_ENVBUTTON }, { BAR_SLOT_COG, HOVER_COGBUTTON }, { BAR_SLOT_KB, HOVER_KBBUTTON },
        { BAR_SLOT_EXIT, HOVER_EXITBUTTON }, { BAR_SLOT_PAD, HOVER_PADBUTTON }, { BAR_SLOT_RAY, HOVER_RAYBUTTON },
        { BAR_SLOT_STEREO, HOVER_STEREOBUTTON }, { BAR_SLOT_HOST, HOVER_HOSTBUTTON }, { -1, HOVER_BAR },
    };
    int stereoWas = c->stereoButtonReady;
    c->stereoButtonReady = 1;
    for (size_t i = 0; i < sizeof(B) / sizeof(B[0]); i++) {
        setUp(s, 3.6f, 3.0f, 0.0f);
        c->pickerOpen = c->cogOpen = c->exitConfirmOpen = c->hostOpen = c->kbOpen = 0;
        hand[1].pose = aimAt(RIGHT, B[i].slot < 0 ? barPoint(c) : slotPoint(c, B[i].slot));
        steps(s, 60);
        CHECK(c->hoverKind == B[i].hover && rowDrawn(s));
        // up it goes: nothing of the row is drawn, and nothing of it takes the ray
        keyboardAside(c);
        XrPosef was = c->screenPose;
        int ray = c->rayFlipped, pad = c->padMode, live = c->stereoLive;
        for (int k = 0; k < 40; k++) {
            step(s);
            CHECK(c->hoverKind == HOVER_HALO && !rowDrawn(s));
            CHECK(!c->envButtonHot && !c->cogButtonHot && !c->kbButtonHot && !c->exitButtonHot && !c->padButtonHot
                  && !c->rayButtonHot && !c->stereoButtonHot && !c->hostButtonHot);
        }
        // a grip takes hold of nothing, and a press is one on empty space: the keyboard goes, and only that
        grip(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_NONE);
        grip(0);
        steps(s, 5);
        trigger(1);
        step(s);
        CHECK(!c->kbOpen && c->grabMode == GRAB_NONE);
        for (int k = 0; k < 40; k++) {
            step(s);
            CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f);
            CHECK(!c->pickerOpen && !c->cogOpen && !c->exitConfirmOpen && !c->hostOpen && !c->kbOpen);
        }
        CHECK(c->rayFlipped == ray && c->padMode == pad && c->stereoLive == live);
        CHECK(memcmp(&was, &c->screenPose, sizeof(was)) == 0);
        trigger(0);
        steps(s, 10);
        CHECK(c->hoverKind == B[i].hover && rowDrawn(s));
    }

    // the press that brings the keyboard up is spent on it: held onto the picture it clicks nothing, and
    // the next one does
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->kbOpen = 0;
    hand[1].pose = aimAt(RIGHT, slotPoint(c, BAR_SLOT_KB));
    steps(s, 60);
    c->kbMoved = 1;
    trigger(1);
    step(s);
    CHECK(c->kbOpen);
    hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.3f));
    for (int k = 0; k < 60; k++) {
        step(s);
        CHECK(out[IN_BUTTONS] == 0.0f);
    }
    CHECK(c->hoverKind == HOVER_SCREEN && c->kbOpen);
    trigger(0);
    steps(s, 10);
    trigger(1);
    steps(s, 5);
    CHECK(out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
    trigger(0);
    steps(s, 5);
    CHECK(out[IN_BUTTONS] == 0.0f);

    // a hold of the move bar begun before the keyboard comes up (a bound button) runs on, and ends when let go
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->kbOpen = 0;
    hand[1].pose = aimAt(RIGHT, barPoint(c));
    steps(s, 60);
    trigger(1);
    steps(s, 5);
    CHECK(c->grabMode == GRAB_MOVE);
    keyboardAside(c);
    steps(s, 20);
    CHECK(c->grabMode == GRAB_MOVE && out[IN_BUTTONS] == 0.0f);
    trigger(0);
    steps(s, 5);
    CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f && c->kbOpen);

    // while a panel fades out only its own button is still drawn, and only that one takes the ray
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->kbOpen = 0;
    c->kbMoved = 0;
    steps(s, 60);
    int scaleWas = c->colorScaleSupported;
    c->colorScaleSupported = 1;
    c->exitConfirmOpen = 1;
    c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
    steps(s, 60);
    c->exitConfirmOpen = 0;
    steps(s, 2);
    CHECK(c->panelFadingOut);
    CHECK(xrHoverAt(c, aimAt(RIGHT, slotPoint(c, BAR_SLOT_COG)), NULL, NULL, NULL) == HOVER_HALO);
    CHECK(xrHoverAt(c, aimAt(RIGHT, slotPoint(c, BAR_SLOT_EXIT)), NULL, NULL, NULL) == HOVER_EXITBUTTON);
    c->colorScaleSupported = scaleWas;
    steps(s, 60);
    CHECK(xrHoverAt(c, aimAt(RIGHT, slotPoint(c, BAR_SLOT_COG)), NULL, NULL, NULL) == HOVER_COGBUTTON);
    c->stereoButtonReady = stereoWas;
}

// ---- both hands on a panel ----
static Vec3 onExit(XrCtx* c, float u, float v) {
    Vec3 local = { (u - 0.5f) * c->exitW, (0.5f - v) * c->exitH, 0.0f };
    Vec3 r = quatRotate(c->exitPose.orientation, local);
    return (Vec3){ c->exitPose.position.x + r.x, c->exitPose.position.y + r.y, c->exitPose.position.z + r.z };
}

// A hand aimed at a point as hands hold it, never quite still, so its controller stays awake
static void aimed(int h, Vec3 at, int frame) {
    at.x += 0.03f * sinf((float)frame * 0.4f);
    at.y += 0.03f * cosf((float)frame * 0.4f);
    hand[h].pose = aimAt(h == 0 ? LEFT : RIGHT, at);
}

static void twoHandsOnPanel(Scene* s) {
    XrCtx* c = s->ctx;
    const Vec3 FROM[2] = { LEFT, RIGHT };
    for (int points = 0; points < 2; points++) {   // the hand that points, the other one crossing the panel
        int other = 1 - points;
        setUp(s, 3.6f, 3.0f, 0.0f);
        c->kbOpen = 0;
        c->exitConfirmOpen = 0;
        hand[other].pose = aimAt(FROM[other], (Vec3){ 0.0f, 3.0f, -3.0f });
        for (int i = 0; i < 120; i++) {
            aimed(points, picturePoint(c, 0.4f, 0.4f), i);
            step(s);
        }
        c->exitConfirmOpen = 1;
        c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
        // on its question, over its buttons
        Vec3 mine = onExit(c, 0.5f, 0.2f);
        for (int i = 0; i < 60; i++) {
            aimed(points, mine, i);
            step(s);
        }
        CHECK(c->beamHand == points && c->hoverKind == HOVER_EXITPROMPT);
        // the other one swept across it and off it, awake all the way: the pointer stays where it is
        for (int i = 0; i < 400; i++) {
            float u = 0.5f + 1.5f * sinf((float)i * 0.05f);
            aimed(other, onExit(c, u, 0.3f), i);
            aimed(points, mine, i);
            step(s);
            CHECK(c->beamHand == points && !c->beamFree);
        }
        CHECK(c->aimClock[other].awake);
        // resting on Quit app it holds no press of the pointing hand back, and presses nothing itself
        int three = exitPromptHasDisconnect(c);
        Vec3 quit = onExit(c, three == 2 ? 0.26f : three ? 0.18f : 0.27f, three == 2 ? 0.55f : 0.71f);
        Vec3 cancel = onExit(c, three == 2 ? 0.74f : three ? 0.82f : 0.73f, three == 2 ? 0.80f : 0.71f);
        for (int who = 0; who < 2; who++) {   // the pointing hand's press, then the other's
            int presses = who ? other : points, rests = 1 - presses;
            c->exitConfirmOpen = 1;
            for (int i = 0; i < 90; i++) {
                aimed(presses, cancel, i);
                aimed(rests, quit, i);
                step(s);
                CHECK(c->beamHand == points && c->exitConfirmOpen);
            }
            CHECK(c->exitHoverZone == (who ? EXIT_ZONE_EXIT : EXIT_ZONE_CANCEL));
            hand[presses].trigger = 1.0f;
            step(s);
            CHECK(!c->exitConfirmOpen && out[IN_EXIT] == 0.0f);   // Cancel, in that very frame
            CHECK(c->beamHand == presses);
            hand[presses].trigger = 0.0f;
            steps(s, 3);
        }
        // the right hand's again for what comes next
        hand[0].pose = aimAt(LEFT, (Vec3){ 0.0f, 3.0f, -3.0f });
        for (int i = 0; i < 90; i++) {
            aimed(1, picturePoint(c, 0.5f, 0.5f), i);
            step(s);
        }
    }
}

// ---- the 3D button: a click and a hold ----
#define HOLD_FRAMES ((int)(STEREO_HOLD_NS / FRAME_NS))

static Vec3 pickRow(XrCtx* c, int row) {
    float v = (STEREO_PICK_PAD + (row + 0.5f) * STEREO_PICK_ROW_H) / STEREO_PICK_TEX_H;
    Vec3 local = { 0.0f, (0.5f - v) * c->stereoPickH, 0.0f };
    Vec3 r = quatRotate(c->stereoPickPose.orientation, local);
    XrVector3f p = c->stereoPickPose.position;
    return (Vec3){ p.x + r.x, p.y + r.y, p.z + r.z };
}

// The keyboard and the panels away, the 3D on or off from a source, the right hand on its button
static void onStereo(Scene* s, int live, int source) {
    XrCtx* c = s->ctx;
    trigger(0);
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->stereoSource = source;
    c->depthModeSet = DEPTH_MODE_MODEL;
    c->stereoMode = source == STEREO_SOURCE_DEPTH ? DEPTH_MODE_MODEL : DEPTH_MODE_SBS;
    c->stereoButtonReady = 1;
    c->stereoLive = live;
    hand[1].pose = aimAt(RIGHT, slotPoint(c, BAR_SLOT_STEREO));
    steps(s, 60);
    CHECK(c->hoverKind == HOVER_STEREOBUTTON && c->stereoLive == live && !c->stereoPickOpen);
}

static void openPick(Scene* s) {
    trigger(1);
    steps(s, HOLD_FRAMES + 3);
    CHECK(s->ctx->stereoPickOpen);
    trigger(0);
    steps(s, 5);
    CHECK(s->ctx->stereoPickOpen);   // the hold's end picks nothing
}

static int pickDrawn(Scene* s) {
    UiRectPx r = xrAtlasRect(UI_PANEL_STEREO_PICK);
    int n = 0;
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        n += q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.imageRect.offset.x == r.x
                && q->subImage.imageRect.offset.y == r.y;
    }
    return n;
}

static void stereoButton(Scene* s) {
    XrCtx* c = s->ctx;
    int readyWas = c->stereoButtonReady, modeWas = c->stereoMode, setWas = c->depthModeSet;
    // a click turns it on and off as the trigger comes up, not before, and it is no click for the PC
    onStereo(s, 0, STEREO_SOURCE_DEPTH);
    for (int on = 1; on >= 0; on--) {
        trigger(1);
        steps(s, HOLD_FRAMES / 2);
        CHECK(c->stereoLive == !on);
        trigger(0);
        step(s);
        CHECK(c->stereoLive == on && !c->stereoPickOpen && out[IN_SETTING] < 0.0f && out[IN_BUTTONS] == 0.0f);
        steps(s, 5);
        CHECK(c->stereoLive == on);
    }
    // the pull jerking the ray off the button is still the click
    trigger(1);
    steps(s, 5);
    hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
    for (int i = 0; i < 20; i++) {
        step(s);
        CHECK(out[IN_BUTTONS] == 0.0f);
    }
    trigger(0);
    steps(s, 2);
    CHECK(c->stereoLive);
    // carried off and held it is neither, and back on the button it is the hold again
    onStereo(s, 0, STEREO_SOURCE_DEPTH);
    trigger(1);
    steps(s, 5);
    hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
    steps(s, HOLD_FRAMES + 10);
    CHECK(!c->stereoPickOpen);
    trigger(0);
    steps(s, 5);
    CHECK(!c->stereoLive && !c->stereoPickOpen);
    hand[1].pose = aimAt(RIGHT, slotPoint(c, BAR_SLOT_STEREO));
    steps(s, 30);

    // held, the menu opens once, over the button, which stays; nothing of it was drawn before
    CHECK(!pickDrawn(s));
    trigger(1);
    steps(s, HOLD_FRAMES - 3);
    CHECK(!c->stereoPickOpen && !pickDrawn(s));
    steps(s, 6);
    CHECK(c->stereoPickOpen && !c->stereoLive);
    trigger(0);
    steps(s, 5);
    CHECK(c->stereoPickOpen && !c->stereoLive && pickDrawn(s) == 1 && rowDrawn(s));

    // each row, from each state it can open in
    for (int live = 0; live < 2; live++) {
        for (int from = 0; from < STEREO_SOURCE_COUNT; from++) {
            for (int row = 0; row < STEREO_PICK_ROWS; row++) {
                onStereo(s, live, from);
                openPick(s);
                hand[1].pose = aimAt(RIGHT, pickRow(c, row));
                steps(s, 40);
                CHECK(c->hoverKind == HOVER_STEREOPICK && c->stereoPickRow == row && c->beamHand == 1);
                CHECK(c->stereoLive == live && c->stereoSource == from);
                trigger(1);
                step(s);
                CHECK(!c->stereoPickOpen && c->stereoLive == (row != STEREO_PICK_OFF));
                CHECK(c->stereoSource == (row == STEREO_PICK_OFF ? from : row));
                if (row != STEREO_PICK_OFF && row != from) {
                    CHECK(out[IN_SETTING] == (float)SETTING_STEREO_SOURCE && out[IN_SETTING_VALUE] == (float)row);
                }
                else {
                    CHECK(out[IN_SETTING] < 0.0f);
                }
                for (int i = 0; i < 20; i++) {   // the press is spent, held on or not
                    step(s);
                    CHECK(out[IN_BUTTONS] == 0.0f && c->grabMode == GRAB_NONE && out[IN_SETTING] < 0.0f);
                }
                trigger(0);
                steps(s, 5);
                CHECK(!pickDrawn(s) && c->stereoLive == (row != STEREO_PICK_OFF));
            }
        }
    }
    // a press off it closes it and does nothing else
    onStereo(s, 1, STEREO_SOURCE_SBS);
    openPick(s);
    hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.2f, 0.2f));
    steps(s, 40);
    trigger(1);
    for (int i = 0; i < 20; i++) {
        step(s);
        CHECK(!c->stereoPickOpen && out[IN_BUTTONS] == 0.0f && out[IN_SETTING] < 0.0f);
    }
    trigger(0);
    steps(s, 5);
    CHECK(c->stereoLive && c->stereoSource == STEREO_SOURCE_SBS);

    // what takes the bar or the pointer away in the middle of a press drops it: no click, no menu
    for (int what = 0; what < 7; what++) {
        onStereo(s, 0, STEREO_SOURCE_DEPTH);
        trigger(1);
        steps(s, 10);
        CHECK(c->stereoHold.on);
        switch (what) {
            case 0: keyboardAside(c); break;
            case 1: c->cogOpen = 1; c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH); break;
            case 2: setPadMode(c, 1, "the test"); break;
            case 3: c->stereoLive = 1; break;            // a binding
            case 4: c->profileKind[1] = PROFILE_HANDS; c->handsLocked = 1; break;
            case 5: c->grabMode = GRAB_MOVE; c->grabHand = 0; break;
            default: c->exitConfirmOpen = 1; c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH); break;
        }
        int live = c->stereoLive;
        steps(s, 1);
        CHECK(!c->stereoHold.on);
        steps(s, 3);
        trigger(0);
        steps(s, HOLD_FRAMES);
        CHECK(c->stereoLive == live && !c->stereoPickOpen);
        c->handsLocked = 0;
        c->grabMode = GRAB_NONE;
        setPadMode(c, 0, "the test");
        c->padPutAway = 0;
    }
    // gamepad mode puts the open menu away with the rest
    onStereo(s, 0, STEREO_SOURCE_DEPTH);
    openPick(s);
    setPadMode(c, 1, "the test");
    steps(s, 2);
    CHECK(!c->stereoPickOpen);
    setPadMode(c, 0, "the test");
    c->padPutAway = 0;
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->stereoSource = STEREO_SOURCE_DEPTH;
    c->stereoButtonReady = readyWas;
    c->stereoMode = modeWas;
    c->depthModeSet = setWas;
    c->stereoLive = 0;
    steps(s, 60);
}

// ---- the beam round a hold ----
// (Reported once, 2026-11-25: a ray that went up and down, vertically, while the bar was held. The holds in that
// session's log, played here, draw none; what does is a picture pulled into the face, whose bar is far below it.)
static void hold(int on) { grip(on); }

static Beam played(Scene* s, const char* what, float width, float from, float y, float stickY, int frames, int roll, float headYaw,
                   int other) {
    XrCtx* c = s->ctx;
    setUp(s, width, from, y);
    hand[1].pose = aimAt(RIGHT, barPoint(c));
    steps(s, 30);
    CHECK(c->hoverKind == HOVER_BAR);
    memset(&beam, 0, sizeof(beam));
    c->beamWatchLines = 0;
    XrPosef aim = hand[1].pose;
    hold(1);
    steps(s, 2);
    CHECK(c->grabMode == GRAB_MOVE && c->beamHand == 1);
    hand[1].stick.y = stickY;
    Vec3 fwd = { 0, 0, -1 }, up = { 0, 1, 0 };
    for (int i = 0; i < frames; i++) {
        float t = (float)i / (float)frames;
        hand[1].pose.orientation = quatMul(aim.orientation, axisAngleQuat(fwd, (float)roll * DEG * t));
        head.orientation = axisAngleQuat(up, headYaw * DEG * t);
        if (other) {
            hand[0].trigger = (i / 20) % 2 ? 1.0f : 0.0f;
        }
        step(s);
        CHECK(c->grabMode == GRAB_MOVE && c->beamHand == 1);
    }
    hand[1].stick.y = 0.0f;
    hold(0);
    steps(s, 60);
    CHECK(c->grabMode == GRAB_NONE);
    hand[0].trigger = 0.0f;
    printf("  %-34s beam in %d frames, up to %.0f deg off the hand's aim, %.0f deg steep (%.0f off there), %d lines; ends %.2f m off\n",
           what, beam.frames, beam.worstOff, beam.steepest, beam.offAtSteepest, c->beamWatchLines,
           sqrtf(c->screenPose.position.x * c->screenPose.position.x + c->screenPose.position.z * c->screenPose.position.z));
    CHECK(beam.strays == 0);
    head.orientation = (XrQuaternionf){ 0, 0, 0, 1 };
    return beam;
}

static void beams(Scene* s) {
    useGun(s->ctx, 1, 0);
    Beam b = played(s, "logged: 5.0 m, pushed 2.0 m", 5.95f, 5.0f, -0.3f, 1.0f, 200, 0, 0, 0);
    CHECK(b.worstOff < 15.0f && b.steepest < 45.0f);
    b = played(s, "logged: 7.0 m, held", 5.95f, 7.0f, -0.3f, 0.0f, 200, 0, 0, 0);
    CHECK(b.worstOff < 15.0f && b.steepest < 45.0f);
    b = played(s, "logged: 7.1 m, pulled 2.7 m", 5.95f, 7.06f, -0.3f, -1.0f, 260, 0, 0, 0);
    CHECK(b.worstOff < 15.0f && b.steepest < 45.0f);
    b = played(s, "the other hand up and pressing", 5.95f, 5.0f, -0.3f, 0.0f, 300, 0, 0, 1);
    CHECK(b.worstOff < 15.0f && b.steepest < 45.0f);
    b = played(s, "the head turned 70 deg", 5.95f, 5.0f, -0.3f, 0.0f, 300, 0, 70.0f, 0);
    CHECK(b.steepest < 45.0f);
    played(s, "the wrist rolled 90 deg", 5.95f, 5.0f, -0.3f, 0.0f, 300, 90, 0, 0);
    // into the face: the bar of a picture 6 m wide is nearly 2 m under it, and that is where the beam goes
    b = played(s, "pulled into the face", 5.95f, 5.0f, -0.3f, -1.0f, 500, 0, 0, 0);
    CHECK(b.steepest > 60.0f && s->ctx->beamWatchLines == 1);
    useGun(s->ctx, 0, 0);
}

// ---- what is let go, and what never reaches the PC ----
static void lettingGo(Scene* s) {
    XrCtx* c = s->ctx;

    // The controllers cannot be read: a hold of the bar ends there, as with the focus gone
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->kbOpen = 0;
    hand[1].pose = aimAt(RIGHT, barPoint(c));
    steps(s, 20);
    trigger(1);
    steps(s, 5);
    CHECK(c->grabMode == GRAB_MOVE);
    syncSays = XR_ERROR_RUNTIME_FAILURE;
    step(s);
    CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f);
    syncSays = XR_SUCCESS;
    trigger(0);
    steps(s, 5);

    // A panel up, the right hand on it: the left one's press on the picture beside it is the panel's too, so
    // with the panel put away under it, still held, it clicks nothing on the PC. The next one does.
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->kbOpen = 0;
    c->exitConfirmOpen = 1;
    c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
    int three = exitPromptHasDisconnect(c);
    Vec3 cancel = onExit(c, three == 2 ? 0.74f : three ? 0.82f : 0.73f, three == 2 ? 0.80f : 0.71f);
    for (int i = 0; i < 60; i++) {
        aimed(1, cancel, i);
        aimed(0, picturePoint(c, 0.15f, 0.2f), i);
        step(s);
    }
    CHECK(c->beamHand == 1 && c->exitConfirmOpen);
    hand[0].trigger = 1.0f;
    steps(s, 5);
    CHECK(c->exitConfirmOpen && out[IN_BUTTONS] == 0.0f);
    trigger(1);
    steps(s, 2);
    CHECK(!c->exitConfirmOpen);
    trigger(0);
    for (int i = 0; i < 60; i++) {
        aimed(0, picturePoint(c, 0.15f, 0.2f), i);
        step(s);
        CHECK(out[IN_BUTTONS] == 0.0f);
    }
    hand[0].trigger = 0.0f;
    steps(s, 5);
    hand[0].trigger = 1.0f;
    steps(s, 5);
    CHECK(out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
    hand[0].trigger = 0.0f;
    steps(s, 5);

    // The headset taken off with the button down and the session still focused: it comes up, and nothing
    // pressed while it is off gets there
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->kbOpen = 0;
    hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
    steps(s, 20);
    trigger(1);
    steps(s, 5);
    CHECK(out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
    c->headsetOff = 1;
    step(s);
    CHECK(out[IN_BUTTONS] == 0.0f && out[IN_HIT] == 0.0f);
    trigger(0);
    steps(s, 5);
    trigger(1);
    steps(s, 5);
    CHECK(out[IN_BUTTONS] == 0.0f);
    c->headsetOff = 0;
    trigger(0);
    steps(s, 30);
    trigger(1);
    steps(s, 5);
    CHECK(out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
    trigger(0);
    steps(s, 5);

    // A recentre with panels up brings them round with the picture
    setUp(s, 3.6f, 3.0f, 0.0f);
    float side[10] = { 2.0f, 0.0f, -2.0f, 0.0f, -0.38268343f, 0.0f, 0.92387953f, 3.6f, 2.5f, -1.0f };
    xrSetScreenPose(c, side);
    c->cogOpen = c->exitConfirmOpen = 1;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
    recentreScreen(c);
    float w, h;
    XrPosef cog = cogPanelPose(c, &w, &h), quit = exitPromptPose(c, &w, &h);
    CHECK(fabsf(c->cogPose.position.x - cog.position.x) < 1e-4f && fabsf(c->cogPose.position.z - cog.position.z) < 1e-4f);
    CHECK(fabsf(c->exitPose.position.x - quit.position.x) < 1e-4f
          && fabsf(c->exitPose.position.z - quit.position.z) < 1e-4f);
    c->cogOpen = c->exitConfirmOpen = 0;
}

// ---- a press on one of the bar's buttons ----
// It is the button's until it is let go: nothing bound to the trigger goes out for it, and slid onto the
// picture it is no click there. The next pull is.
static void barButtons(Scene* s) {
    static const int SLOT[5] = { BAR_SLOT_ENV, BAR_SLOT_COG, BAR_SLOT_RAY, BAR_SLOT_AIM, BAR_SLOT_PAD };
    static const int HOVER[5] = { HOVER_ENVBUTTON, HOVER_COGBUTTON, HOVER_RAYBUTTON, HOVER_AIMBUTTON, HOVER_PADBUTTON };
    static XrBindErrors errs;
    XrCtx* c = s->ctx;
    for (int bound = 0; bound < 2; bound++) {
        CHECK(xrBindParse(&c->bindSet, bound ? "[pointer]\nright.trigger = key:space\n" : "", &errs) == 0);
        c->bindLoaded = 1;
        c->bindReady = 0;
        for (int i = 0; i < 5; i++) {
            setUp(s, 3.6f, 3.0f, 0.0f);
            c->rayButtonReady = c->aimButtonReady = c->padButtonReady = 1;
            headLocked = SLOT[i] == BAR_SLOT_AIM;   // the only time it is there
            steps(s, 3);
            hand[1].pose = aimAt(RIGHT, slotPoint(c, SLOT[i]));
            steps(s, 40);
            CHECK(c->hoverKind == HOVER[i]);
            c->bindKeyCount = 0;
            trigger(1);
            for (int k = 0; k < 5; k++) {
                step(s);
                CHECK(c->bindKeyCount == 0 && out[IN_BUTTONS] == 0.0f);
            }
            CHECK(i != 0 || c->pickerOpen);
            CHECK(i != 1 || c->cogOpen);
            CHECK(i != 2 || c->rayFlipped);
            CHECK(i != 3 || c->headAimFlipped);
            CHECK(i != 4 || c->padMode);
            // put away with the trigger still down, as a button of the other hand can
            c->pickerOpen = c->cogOpen = c->rayFlipped = c->headAimFlipped = 0;
            setPadMode(c, 0, "the test");
            hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
            for (int k = 0; k < 60; k++) {
                step(s);
                CHECK(c->bindKeyCount == 0 && out[IN_BUTTONS] == 0.0f);
            }
            trigger(0);
            steps(s, 5);
            trigger(1);
            steps(s, 5);
            CHECK(c->hoverKind == HOVER_SCREEN);
            CHECK(bound ? c->bindKeyCount == 1 && c->bindKeys[0].down : out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
            trigger(0);
            steps(s, 5);
        }
    }
    xrBindSetInit(&c->bindSet);
    c->bindReady = c->bindKeyCount = headLocked = 0;
}

// ---- a room picked from the grid ----
// It is handed back whether the pointer is on or not: the grid can be used with it off
static void roomPick(Scene* s) {
    XrCtx* c = s->ctx;
    const int cell = 1;
    for (int on = 1; on >= 0; on--) {
        setUp(s, 3.6f, 3.0f, 0.0f);
        c->pointerOn = on;
        c->pickerOpen = 1;
        float w, h;
        XrPosef pose = pickerPose(c, &w, &h);
        float u = ((float)cell + 0.5f) / (float)PICKER_COLS;
        float v = 0.5f * (float)(PICKER_HEADER_PX + PICKER_BAND_PX) / (float)PICKER_TEX_H;
        Vec3 r = quatRotate(pose.orientation, (Vec3){ (u - 0.5f) * w, (0.5f - v) * h, 0.0f });
        hand[1].pose = aimAt(RIGHT, (Vec3){ pose.position.x + r.x, pose.position.y + r.y, pose.position.z + r.z });
        steps(s, 40);
        CHECK(c->pickerHover == cell && out[IN_PICKER_PICK] == -1.0f);
        trigger(1);
        int picked = 0;
        for (int i = 0; i < 5; i++) {
            step(s);
            picked += out[IN_PICKER_PICK] == (float)cell;
        }
        CHECK(picked == 1 && !c->pickerOpen);
        trigger(0);
        steps(s, 5);
    }
    c->pointerOn = 1;
}

// ---- the cog closed under a slider ----
// By the other hand's Menu, say. The value is written, and the panel opened again with the trigger still
// down does not take the slider up again
static void sliderPanelGone(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s, 3.6f, 3.0f, 0.0f);
    c->cogOpen = 1;
    c->cogTab = COG_TAB_PICTURE;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    Vec3 at[2];
    for (int i = 0; i < 2; i++) {
        float u = COG_TRACK_L + (i ? 0.7f : 0.3f) * (COG_TRACK_R - COG_TRACK_L), v = cogRowV(COG_TAB_PICTURE, 0);
        Vec3 r = quatRotate(c->cogPose.orientation, (Vec3){ (u - 0.5f) * c->cogW, (0.5f - v) * c->cogH, 0.0f });
        at[i] = (Vec3){ c->cogPose.position.x + r.x, c->cogPose.position.y + r.y, c->cogPose.position.z + r.z };
    }
    hand[1].pose = aimAt(RIGHT, at[0]);
    steps(s, 40);
    int before = c->pictureUnits[0];
    trigger(1);
    steps(s, 5);
    int set = c->pictureUnits[0];
    CHECK(c->cogDragSlider == 0 && set != before && out[IN_SETTING] < 0.0f);
    c->cogOpen = 0;
    step(s);
    CHECK(c->cogDragSlider == -1 && (int)out[IN_SETTING] == SETTING_PICTURE_BRIGHTNESS && (int)out[IN_SETTING_VALUE] == set);
    c->cogOpen = 1;
    hand[1].pose = aimAt(RIGHT, at[1]);
    steps(s, 30);
    CHECK(c->cogDragSlider == -1 && c->pictureUnits[0] == set);
    trigger(0);
    steps(s, 5);
    // The lower bitrate offer closes the panel itself: the value is kept too
    trigger(1);
    steps(s, 5);
    set = c->pictureUnits[0];
    CHECK(c->cogDragSlider == 0 && set != before);
    xrLowerOfferStep(c, &s->settings, 40000, out);
    step(s);
    CHECK(!c->cogOpen && c->cogDragSlider == -1 && (int)out[IN_SETTING] == SETTING_PICTURE_BRIGHTNESS
          && (int)out[IN_SETTING_VALUE] == set);
    xrLowerOfferStep(c, &s->settings, 0, out);
    c->exitConfirmOpen = 0;
    trigger(0);
    steps(s, 5);
    c->cogOpen = 0;
    c->pictureUnits[0] = before;
}

// ---- the passthrough window (native, lane pass-160) ----
static Vec3 posOf(XrPosef p) { return (Vec3){ p.position.x, p.position.y, p.position.z }; }
static float farFrom(Vec3 a, Vec3 b) { Vec3 d = vecSub(a, b); return sqrtf(vecDot(d, d)); }
static float turnedBy(XrPosef a, XrPosef b) {
    float worst = 0.0f;
    static const Vec3 AXES[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    for (int i = 0; i < 3; i++) worst = fmaxf(worst, degOff(quatRotate(a.orientation, AXES[i]), quatRotate(b.orientation, AXES[i])));
    return worst;
}

static void windowUp(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s, 2.4f, 2.4f, 0.2f);
    settings_defaults(&s->settings);
    c->alphaBlendSupported = 1;
    c->passthrough = 0;
    c->headPoseValid = 0;
    c->passWin = passwinDefault();
    c->passWinDirty = 0;
    xrPassWinSet(c, 1);
    hand[1].pose = aimAt(RIGHT, posOf(c->passWin.pose));
}

static void headIs(XrCtx* c, XrPosef at) {
    head = c->headPose = at;
    c->headPoseValid = 1;
}

// app:recentre, the left d-pad's up as it is with no bindings.ini
static void recentreButton(XrCtx* c) {
    PadState pad;
    padRest(&pad);
    for (int down = 1; down >= 0; down--) {
        memset(&c->padSeen[HAND_LEFT], 0, sizeof(c->padSeen[HAND_LEFT]));
        c->padSeen[HAND_LEFT].frame = 1;
        c->padSeen[HAND_LEFT].dpadUp = down;
        xrBindFrame(c, nowT, 1.0f / 144.0f, &pad, out);
    }
}

static int nearPose(XrPosef a, XrPosef b) {
    return farFrom(posOf(a), posOf(b)) < 1e-3f && turnedBy(a, b) < 0.1f;
}

// Both recentres (SteamVR's and app:recentre), the window on and off: beside the screen that is shown as it was, so
// round with it in the void and left alone in a room, whose screen stays on its wall
static void passWindowRecentred(Scene* s) {
    XrCtx* c = s->ctx;
    const XrPosef side = { quatFromAngles(40.0f * DEG, 0.0f, 0.0f), { 0, 0, 0 } };
    const XrPosef faced = { quatFromAngles(30.0f * DEG, 0.0f, 0.0f), { 0, 0, 0 } };
    const XrPosef ahead = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
    PassWin beside = passwinDefault();
    beside.pose = poseFromFrame((XrPosef){ quatFromAngles(-0.3f, 0.0f, 0.0f), { 0, 0, 0 } }, beside.pose);
    for (int i = 0; i < 4; i++) {
        int button = i & 1, on = i >> 1;
        windowUp(s);
        headIs(c, faced);
        steps(s, 3);
        XrPosef screen = c->screenPose;
        c->screenPose = poseFromFrame(side, screen);
        c->passWin.pose = poseFromFrame(side, beside.pose);
        xrPassWinSet(c, on);
        button ? recentreButton(c) : recentreScreen(c);
        xrPassWinSet(c, 1);
        XrPosef to = button ? faced : ahead;
        CHECK(nearPose(c->screenPose, poseFromFrame(to, screen)));
        CHECK(nearPose(c->passWin.pose, poseFromFrame(to, beside.pose)));
        CHECK(xrPassWinSave(c, &s->settings));
        for (int locked = 0; locked < 2; locked++) {
            windowUp(s);
            headIs(c, faced);
            steps(s, 3);
            c->screenPose = poseFromFrame(side, c->screenPose);
            c->passWin = beside;
            xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
            steps(s, 3);
            CHECK(c->roomHoldingScreen);
            c->headLockedPref = locked;
            xrPassWinSet(c, on);
            XrPosef wall = c->screenPose, behind = c->savedScreenPose;
            button ? recentreButton(c) : recentreScreen(c);
            CHECK(nearPose(c->screenPose, wall) && !nearPose(c->savedScreenPose, behind));
            CHECK(memcmp(&c->passWin, &beside, sizeof(beside)) == 0 && !xrPassWinSave(c, &s->settings));
            c->headLockedPref = 0;
            xrSetEnvironment(c, ENV_CELL_VOID);
            steps(s, 3);
        }
    }
    // Off and never moved, there is no place to turn: it starts in front of the viewer when it is switched on
    windowUp(s);
    xrPassWinSet(c, 0);
    c->screenPose = poseFromFrame(side, c->screenPose);
    recentreScreen(c);
    CHECK(!xrPassWinSave(c, &s->settings));
    headIs(c, faced);
    xrPassWinSet(c, 1);
    CHECK(nearPose(c->passWin.pose, poseFromFrame(faced, passwinDefault().pose)));
    headIs(c, ahead);
}

// n frames of the right controller aimed at the picture as it is held, or lying still where it was
static void rightOnPicture(Scene* s, int n, int moving) {
    for (int i = 0; i < n; i++) {
        if (moving) aimed(1, picturePoint(s->ctx, 0.5f, 0.5f), i);
        step(s);
    }
}

// Two controllers: the one whose ray is on the picture points, put down or in use, and the other one's grip takes the
// window all the same
static void passWindowOtherHand(Scene* s) {
    XrCtx* c = s->ctx;
    const Vec3 up = { -0.6f, 2.0f, -0.6f };
    controllerClockReset(&c->aimClock[1]);
    for (int inUse = 0; inUse < 2; inUse++) {
        windowUp(s);
        hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
        rightOnPicture(s, 100, inUse);
        hand[0].pose = aimAt(LEFT, posOf(c->passWin.pose));
        rightOnPicture(s, 20, inUse);
        CHECK(c->hoverKind == HOVER_SCREEN && c->beamHand == 1);   // resting on it takes nothing
        CHECK(c->aimClock[1].awake == inUse);
        hand[0].grip = 1.0f;
        rightOnPicture(s, 10, inUse);
        CHECK(c->grabMode == GRAB_PASSMOVE && c->grabHand == 0 && c->hoverKind == HOVER_PASSWIN && c->beamHand == 0);
        Vec3 to = { -0.4f, -0.75f, -0.7f };
        hand[0].pose = aimAt(LEFT, to);
        rightOnPicture(s, 60, inUse);
        CHECK(c->grabMode == GRAB_PASSMOVE && degOff(vecSub(posOf(c->passWin.pose), LEFT), vecSub(to, LEFT)) < 1.0f);
        CHECK(out[IN_BUTTONS] == 0.0f);
        hand[0].grip = 0.0f;
        rightOnPicture(s, 100, 1);   // and moved again, the right one has the pointer back
        CHECK(c->grabMode == GRAB_NONE && c->hoverKind == HOVER_SCREEN && c->beamHand == 1);
    }
    // A grip already held as its ray comes over the window is not one on it
    hand[0].pose = aimAt(LEFT, up);
    rightOnPicture(s, 5, 1);
    hand[0].grip = 1.0f;
    rightOnPicture(s, 5, 1);
    hand[0].pose = aimAt(LEFT, posOf(c->passWin.pose));
    for (int i = 0; i < 20; i++) {
        rightOnPicture(s, 1, 1);
        CHECK(c->grabMode == GRAB_NONE && c->hoverKind == HOVER_SCREEN && c->beamHand == 1);
    }
    hand[0].grip = 0.0f;
    rightOnPicture(s, 5, 1);
    // And a drag on the picture is not taken away
    trigger(1);
    rightOnPicture(s, 5, 0);
    hand[0].grip = 1.0f;
    rightOnPicture(s, 5, 0);
    CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == (float)VR_BUTTON_LEFT);
    trigger(0);
    hand[0].grip = 0.0f;
    rightOnPicture(s, 5, 1);
}

static void passthroughWindow(Scene* s) {
    XrCtx* c = s->ctx;
    Settings* st = &s->settings;
    const PassWin start = passwinDefault();
    for (int room = 0; room < 2; room++) {
        windowUp(s);
        xrSetEnvironment(c, room ? ENV_CELL_HOME_THEATER : ENV_CELL_VOID);
        // Off, there is nothing there to point at or take
        xrPassWinSet(c, 0);
        steps(s, 20);
        CHECK(c->hoverKind == HOVER_NONE);
        grip(1);
        steps(s, 10);
        CHECK(c->grabMode == GRAB_NONE);
        grip(0);
        xrPassWinSet(c, 1);
        steps(s, 20);
        CHECK(c->hoverKind == HOVER_PASSWIN && c->grabMode == GRAB_NONE);
        // The trigger is nothing on it, to us and to the PC
        trigger(1);
        for (int i = 0; i < 10; i++) {
            step(s);
            CHECK(c->grabMode == GRAB_NONE && out[IN_BUTTONS] == 0.0f);
        }
        trigger(0);
        steps(s, 5);
        CHECK(!xrPassWinSave(c, st) && st->passthrough_window_place[0] == 0);
        // The grip takes it, and it stays as it was until the hand moves
        grip(1);
        steps(s, 30);
        CHECK(c->grabMode == GRAB_PASSMOVE && c->hoverKind == HOVER_PASSWIN);
        CHECK(farFrom(posOf(c->passWin.pose), posOf(start.pose)) < 2e-3f && turnedBy(c->passWin.pose, start.pose) < 0.2f);
        CHECK(!xrPassWinSave(c, st));   // kept when it is let go of
        Vec3 to = { 0.5f, -0.4f, -0.6f };
        hand[1].pose = aimAt(RIGHT, to);
        steps(s, 60);
        CHECK(degOff(vecSub(posOf(c->passWin.pose), RIGHT), vecSub(to, RIGHT)) < 1.0f);
        // Away on the stick, no larger for it, and larger on the stick across, to its limit and no further
        float away = farFrom(posOf(c->passWin.pose), RIGHT);
        hand[1].stick = (XrVector2f){ 0.0f, 1.0f };
        steps(s, 40);
        CHECK(farFrom(posOf(c->passWin.pose), RIGHT) > away + 0.1f && c->passWin.width == start.width);
        hand[1].stick = (XrVector2f){ 1.0f, 0.0f };
        steps(s, 30);
        CHECK(c->passWin.width > start.width * 1.05f);
        steps(s, 900);
        CHECK(c->passWin.width == PASSWIN_WIDTH_MAX_M);
        hand[1].stick = (XrVector2f){ -1.0f, 0.0f };
        steps(s, 1500);
        CHECK(c->passWin.width == PASSWIN_WIDTH_MIN_M);
        hand[1].stick = (XrVector2f){ 0.0f, 0.0f };
        steps(s, 5);
        // Let go, it is kept, once, and a new start has it there
        c->poseDirty = 0;
        grip(0);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_NONE && c->poseDirty == 0);
        CHECK(xrPassWinSave(c, st) && st->passthrough_window_place[0] != 0 && !xrPassWinSave(c, st));
        PassWin left = c->passWin;
        st->passthrough_window = 1;
        xrPassWinFromSettings(c, st);
        CHECK(c->passWinOn && farFrom(posOf(c->passWin.pose), posOf(left.pose)) < 2e-3f);
        CHECK(turnedBy(c->passWin.pose, left.pose) < 0.2f && fabsf(c->passWin.width - left.width) < 1e-3f);
        // The Room tab's Reset
        surroundingsReset(c);
        CHECK(xrPassWinSave(c, st) && st->passthrough_window_place[0] == 0 && c->passWin.width == start.width);
    }

    // Behind the picture's own ray, and passthrough itself takes it away, out of the hand too
    windowUp(s);
    xrSetEnvironment(c, ENV_CELL_VOID);
    c->passWin.pose.position = (XrVector3f){ 0.0f, 0.2f, -1.0f };
    hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
    steps(s, 20);
    CHECK(c->hoverKind == HOVER_SCREEN);
    windowUp(s);
    steps(s, 20);
    grip(1);
    steps(s, 10);
    CHECK(c->grabMode == GRAB_PASSMOVE);
    c->passthrough = 1;
    steps(s, 2);
    CHECK(c->grabMode == GRAB_NONE && c->hoverKind != HOVER_PASSWIN);
    c->passthrough = 0;
    grip(0);
    steps(s, 5);

    // Locked to the head, which is turned: the window is where it stands in the room, stays there while it is held
    // still, and goes with the hand and not with the head
    windowUp(s);
    headLocked = c->headLockedPref = 1;
    XrPosef turned = { quatFromAngles(0.5f, 0.3f, 0.1f), { 0.1f, 0.05f, 0.1f } };
    headIs(c, turned);
    steps(s, 20);
    CHECK(c->hoverKind == HOVER_PASSWIN);
    grip(1);
    steps(s, 30);
    CHECK(c->grabMode == GRAB_PASSMOVE);
    CHECK(farFrom(posOf(c->passWin.pose), posOf(start.pose)) < 5e-3f && turnedBy(c->passWin.pose, start.pose) < 0.5f);
    headIs(c, (XrPosef){ quatFromAngles(0.1f, 0.0f, 0.0f), { 0, 0, 0 } });
    steps(s, 60);
    CHECK(farFrom(posOf(c->passWin.pose), posOf(start.pose)) < 1e-2f && turnedBy(c->passWin.pose, start.pose) < 1.0f);
    grip(0);
    steps(s, 5);
    headLocked = c->headLockedPref = 0;
    headIs(c, (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } });

    // SteamVR's recentre brings it round with the screen, beside it as it was
    windowUp(s);
    XrPosef round = { quatFromAngles(0.7f, 0.0f, 0.0f), { 0, 0, 0 } };
    PassWin beside = start;
    beside.pose = poseFromFrame((XrPosef){ quatFromAngles(-0.3f, 0.0f, 0.0f), { 0, 0, 0 } }, start.pose);
    c->screenPose = poseFromFrame(round, c->screenPose);
    c->passWin = beside;
    c->passWin.pose = poseFromFrame(round, beside.pose);
    recentreScreen(c);
    CHECK(farFrom(posOf(c->passWin.pose), posOf(beside.pose)) < 1e-3f && turnedBy(c->passWin.pose, beside.pose) < 0.1f);
    CHECK(xrPassWinSave(c, st));
    // With the screen locked to the head there is none to be beside: straight ahead
    c->headLockedPref = 1;
    c->passWin.pose = poseFromFrame(round, start.pose);
    recentreScreen(c);
    CHECK(farFrom(posOf(c->passWin.pose), posOf(start.pose)) < 1e-3f);
    c->headLockedPref = 0;

    // Switched on for the first time it is in front of the viewer, wherever that is, and after that where it was left
    windowUp(s);
    xrPassWinSet(c, 0);
    XrPosef away = { quatFromAngles(1.6f, -0.5f, 0.0f), { 0.4f, -0.1f, 0.2f } };
    headIs(c, away);
    xrPassWinSet(c, 1);
    Vec3 there = quatRotate(quatFromAngles(1.6f, 0.0f, 0.0f), posOf(start.pose));
    CHECK(farFrom(posOf(c->passWin.pose), (Vec3){ there.x + 0.4f, there.y - 0.1f, there.z + 0.2f }) < 1e-3f);
    PassWin kept = c->passWin;
    xrPassWinSet(c, 0);
    headIs(c, (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } });
    CHECK(xrPassWinSave(c, st) && !c->passWinDirty);
    xrPassWinSet(c, 1);
    CHECK(memcmp(&kept, &c->passWin, sizeof(kept)) == 0 && !xrPassWinSave(c, st));
    passWindowRecentred(s);
    passWindowOtherHand(s);
    xrPassWinSet(c, 0);
    c->headPoseValid = 0;
    c->alphaBlendSupported = 0;
}

// ---- Native (lane ft-aim): the settings panel carried by a grip ----
static Vec3 cogPoint(XrCtx* c, float u, float v) {
    Vec3 r = quatRotate(c->cogPose.orientation, (Vec3){ (u - 0.5f) * c->cogW, (0.5f - v) * c->cogH, 0.0f });
    return (Vec3){ c->cogPose.position.x + r.x, c->cogPose.position.y + r.y, c->cogPose.position.z + r.z };
}
static void openCog(XrCtx* c) {
    c->cogOpen = 1;
    c->cogTab = COG_TAB_PICTURE;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
}
static int sameAs(const XrPosef* a, const XrPosef* b) { return memcmp(a, b, sizeof(*a)) == 0; }
static const XrCompositionLayerQuad* cogQuad(Scene* s) {
    for (uint32_t i = 0; i < s->asked.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->asked.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && omArt(q) == UI_PANEL_COG) {
            return q;
        }
    }
    return NULL;
}

// The ray stays on the hand's aim through a carry, the frame that lets go of it and the ones after
static void settingsRay(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s, 3.6f, 3.0f, 0.0f);
    openCog(c);
    Vec3 at = cogPoint(c, 0.9f, 0.85f);
    hand[1].pose = aimAt(RIGHT, at);
    steps(s, 20);
    grip(1);
    for (int i = 0; i < 30; i++) {
        at.x -= 0.02f;
        hand[1].pose = aimAt(RIGHT, at);
        step(s);
    }
    CHECK(c->grabMode == GRAB_COGMOVE && c->cogMoved);
    grip(0);
    for (int i = 0; i < 5; i++) {
        memset(&beam, 0, sizeof(beam));
        step(s);
        CHECK(c->grabMode == GRAB_NONE && beam.frames == 1 && beam.strays == 0 && beam.worstOff < 0.5f);
    }
    c->cogOpen = 0;
    steps(s, 3);
}

// The right grip bound to a key: how often the key went down on the PC since it was asked last
static int gripKeys(XrCtx* c) {
    int n = 0;
    for (int i = 0; i < c->bindKeyCount; i++) {
        n += c->bindKeys[i].vk == 'R' && c->bindKeys[i].down;
    }
    c->bindKeyCount = 0;
    return n;
}

// (1.6.0) A bound grip that carried the passthrough window is the window's until it is let go, however the carry ends
static void passWindowGripBound(Scene* s) {
    XrCtx* c = s->ctx;
    for (int end = 0; end < 3; end++) {
        windowUp(s);
        steps(s, 3);
        c->bindRunTable[XR_BIND_MODE_POINTER].single[XR_BIND_SRC_RIGHT_GRIP] =
                (XrBindAction){ .kind = XR_BIND_ACT_KEY, .code = 'R' };
        steps(s, 20);
        gripKeys(c);
        grip(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_PASSMOVE);
        hand[1].pose = aimAt(RIGHT, picturePoint(c, 0.5f, 0.5f));
        steps(s, 10);
        switch (end) {
            case 0: xrPassWinSet(c, 0); break;
            case 1: c->passthrough = 1; break;
            case 2: c->grabMode = GRAB_NONE; c->passWin = passwinDefault(); break;   // back in its place, off the ray
        }
        steps(s, 30);
        CHECK(c->grabMode == GRAB_NONE && gripKeys(c) == 0);
        grip(0);
        steps(s, 5);
        grip(1);
        steps(s, 3);
        CHECK(gripKeys(c) == 1);   // and the next press is the key
        grip(0);
        steps(s, 5);
        gripKeys(c);
        c->passthrough = 0;
        xrPassWinSet(c, 0);
    }
    c->bindReady = 0;
    steps(s, 3);
}

// (1.6.0) The mode shortcut, the left View and grip in either order, leaves the passthrough window where it was
static void passWindowLeftAlone(Scene* s) {
    XrCtx* c = s->ctx;
    for (int gripFirst = 0; gripFirst < 2; gripFirst++) {
        windowUp(s);
        c->padShortcut = PAD_SHORTCUT_MENU_GRIP;
        c->padButtonReady = 1;
        hand[1].pose = aimAt(RIGHT, (Vec3){ 3.0f, 2.5f, -0.5f });
        Vec3 at = posOf(c->passWin.pose);
        hand[0].pose = aimAt(LEFT, at);
        steps(s, 20);
        PassWin was = c->passWin;
        c->passWinDirty = 0;
        leftView = !gripFirst;
        hand[0].grip = 1.0f;
        steps(s, 1);
        for (int k = 0; k < 12; k++) {
            at.x -= 0.03f;
            hand[0].pose = aimAt(LEFT, at);
            step(s);
        }
        CHECK((c->grabMode == GRAB_PASSMOVE) == gripFirst && (!gripFirst || !sameAs(&was.pose, &c->passWin.pose)));
        leftView = 1;
        steps(s, 90);
        CHECK(c->padMode && c->grabMode == GRAB_NONE);
        CHECK(sameAs(&was.pose, &c->passWin.pose) && was.width == c->passWin.width && !c->passWinDirty);
        leftView = 0;
        hand[0].grip = 0.0f;
        steps(s, 5);
        setPadMode(c, 0, "the test");
        steps(s, 5);
        xrPassWinSet(c, 0);
    }
}

// The mode shortcut, left View and left grip in either order, does not take the menu along; nor does a squeeze
static void settingsLeftAlone(Scene* s) {
    XrCtx* c = s->ctx;
    for (int i = 0; i < 6; i++) {   // View first, together, the grip first, on a menu over its button and on a moved one
        setUp(s, 3.6f, 3.0f, 0.0f);
        c->padShortcut = PAD_SHORTCUT_MENU_GRIP;
        c->padButtonReady = 1;
        openCog(c);
        hand[0].pose = aimAt(LEFT, cogPoint(c, 0.3f, 0.6f));
        hand[1].pose = aimAt(RIGHT, (Vec3){ 3.0f, 2.5f, -0.5f });
        steps(s, 20);
        if (i >= 3) {
            hand[0].grip = 1.0f;
            steps(s, 3);
            hand[0].pose = aimAt(LEFT, (Vec3){ -2.0f, 0.4f, -2.0f });
            steps(s, 10);
            hand[0].grip = 0.0f;
            steps(s, 5);
            CHECK(c->cogMoved);
        }
        XrPosef was = c->cogPose;
        float wasW = c->cogW;
        int wasMoved = c->cogMoved;
        Vec3 at = cogPoint(c, 0.3f, 0.6f);
        hand[0].pose = aimAt(LEFT, at);
        steps(s, 5);
        leftView = i % 3 != 2;
        hand[0].grip = i % 3 != 0;
        steps(s, i % 3 == 0 ? 20 : 1);
        for (int k = 0; k < 12; k++) {   // the hand turns as it presses, 0.1 s of it
            at.x -= 0.03f;
            hand[0].pose = aimAt(LEFT, at);
            step(s);
        }
        CHECK((c->grabMode == GRAB_COGMOVE) == (i % 3 == 2));
        leftView = 1;
        hand[0].grip = 1.0f;
        for (int k = 0; k < 90; k++) {   // over half a second
            step(s);
            CHECK(c->grabMode == GRAB_NONE && c->cogMoved == wasMoved && (!c->cogOpen || sameAs(&was, &c->cogPose)));
        }
        CHECK(c->padMode && !c->cogOpen);
        leftView = 0;
        hand[0].grip = 0.0f;
        steps(s, 5);
        setPadMode(c, 0, "the test");
        steps(s, 5);
        // The screen somewhere else, the menu is over its button there, or still where it was put
        c->screenPose.position.x += 1.5f;
        openCog(c);
        CHECK(fabsf(c->cogPose.position.x - was.position.x - (wasMoved ? 0.0f : 1.5f)) < 1e-3f);
        CHECK(!wasMoved || c->cogW == wasW);
        c->cogOpen = 0;
        steps(s, 3);
    }

    // A squeeze and the turn of the hand that comes with it
    setUp(s, 3.6f, 3.0f, 0.0f);
    openCog(c);
    XrPosef home = c->cogPose;
    Vec3 at = cogPoint(c, 0.4f, 0.4f);
    hand[1].pose = aimAt(RIGHT, at);
    steps(s, 20);
    grip(1);
    steps(s, 5);
    at.x += 0.02f * c->cogW;
    hand[1].pose = aimAt(RIGHT, at);
    steps(s, 10);
    CHECK(c->grabMode == GRAB_COGMOVE && !c->cogMoved && c->cogPose.position.x > home.position.x + 0.01f * c->cogW);
    grip(0);
    steps(s, 5);
    CHECK(c->grabMode == GRAB_NONE && !c->cogMoved && sameAs(&home, &c->cogPose));
    c->cogOpen = 0;
    steps(s, 3);
}

// However a carry ends, the grip still down is not the PC's; the next press of it is
static void settingsGripBound(Scene* s) {
    XrCtx* c = s->ctx;
    for (int end = 0; end < 7; end++) {
        setUp(s, 3.6f, 3.0f, 0.0f);
        steps(s, 3);
        c->bindRunTable[XR_BIND_MODE_POINTER].single[XR_BIND_SRC_RIGHT_GRIP] =
                (XrBindAction){ .kind = XR_BIND_ACT_KEY, .code = 'R' };
        openCog(c);
        hand[1].pose = aimAt(RIGHT, cogPoint(c, 0.5f, 0.5f));
        steps(s, 20);
        gripKeys(c);
        grip(1);
        steps(s, 5);
        CHECK(c->grabMode == GRAB_COGMOVE);
        hand[1].pose = aimAt(RIGHT, (Vec3){ -3.0f, 0.5f, -0.5f });
        steps(s, 10);
        switch (end) {
            case 5:   // the button, then the ray over the passthrough window, or the bar, on its way
                c->alphaBlendSupported = 1;
                c->headPoseValid = 0;
                c->passWin = passwinDefault();
                xrPassWinSet(c, 1);
                hand[1].pose = aimAt(RIGHT, posOf(c->passWin.pose));   // fall through
            case 6:
                if (end == 6) hand[1].pose = aimAt(RIGHT, barPoint(c));   // fall through
            case 0: c->cogOpen = 0; break;                                      // a binding, or the button
            case 1: c->cogOpen = 0; c->grabMode = GRAB_NONE; break;             // the lower bitrate offer
            case 2: recentreScreen(c); break;                                   // back over its button, off the ray
            case 3: headLocked = 1; break;
            case 4: hand[1].live = 0; steps(s, 200); hand[1].live = 1; break;   // tracking lost
        }
        steps(s, 10);
        CHECK(c->grabMode == GRAB_NONE);
        CHECK(end < 5 || c->hoverKind == (end == 5 ? HOVER_PASSWIN : HOVER_BAR));
        xrPassWinSet(c, 0);
        hand[1].pose = aimAt(RIGHT, end < 5 ? (Vec3){ 3.0f, 2.5f, -0.5f } : picturePoint(c, 0.5f, 0.5f));
        steps(s, 30);
        CHECK(gripKeys(c) == 0);
        grip(0);
        steps(s, 5);
        CHECK(gripKeys(c) == 0);
        c->cogOpen = 0;
        steps(s, 3);
        grip(1);
        steps(s, 3);
        CHECK(gripKeys(c) == 1);
        grip(0);
        headLocked = 0;
        steps(s, 5);
        gripKeys(c);
    }
    c->bindReady = 0;   // the defaults again
    steps(s, 3);
}

static void settingsCarried(Scene* s) {
    XrCtx* c = s->ctx;
    const float track = COG_TRACK_L + 0.5f * (COG_TRACK_R - COG_TRACK_L);
    // A trigger never takes it, wherever on it: a press is the tab's, the row's or nothing's
    for (int i = 0; i < 12 * 9; i++) {
        setUp(s, 3.6f, 3.0f, 0.0f);
        openCog(c);
        XrPosef home = c->cogPose;
        hand[1].pose = aimAt(RIGHT, cogPoint(c, (float)(i % 9 + 0.5f) / 9.0f, (float)(i / 9 + 0.5f) / 12.0f));
        steps(s, 3);
        trigger(1);
        for (int k = 0; k < 6; k++) {
            step(s);
            CHECK(c->grabMode == GRAB_NONE && !c->cogMoved && sameAs(&home, &c->cogPose));
            if (k == 2) {
                grip(1);   // nor does the grip join it
            }
        }
        trigger(0);
        grip(0);
        steps(s, 3);
        c->cogOpen = c->hintOpen = c->reportOpen = c->kofiOpen = c->kbOpen = 0;
        c->cogDragSlider = -1;
    }

    // The other hand's slider keeps the panel where it is as well
    setUp(s, 3.6f, 3.0f, 0.0f);
    openCog(c);
    Vec3 slider = cogPoint(c, track, cogRowV(COG_TAB_PICTURE, 0));
    hand[1].pose = aimAt(RIGHT, slider);
    steps(s, 40);
    trigger(1);
    steps(s, 3);
    CHECK(c->cogDragSlider == 0);
    hand[0].pose = aimAt(LEFT, slider);
    hand[0].grip = 1.0f;
    grip(1);
    steps(s, 10);
    CHECK(c->grabMode == GRAB_NONE && c->cogDragSlider == 0 && !c->cogMoved);
    trigger(0);
    steps(s, 5);
    CHECK(c->grabMode == GRAB_NONE && !c->cogMoved);   // the grip was down before
    hand[0].grip = 0.0f;
    grip(0);
    hand[0].pose = aimAt(LEFT, (Vec3){ -0.6f, 2.0f, -0.6f });
    steps(s, 5);

    // A grip does, over a slider too, which it leaves alone. It goes where the hand takes it, and nothing goes to
    // the PC or to the screen's own place
    hand[1].pose = aimAt(RIGHT, slider);
    steps(s, 20);
    XrPosef home = c->cogPose, screen = c->screenPose;
    float homeW = c->cogW;
    int was = c->pictureUnits[0];
    c->poseDirty = 0;
    grip(1);
    steps(s, 3);
    CHECK(c->grabMode == GRAB_COGMOVE && c->grabHand == 1 && !c->cogMoved);   // not before it goes anywhere
    CHECK(sameAs(&home, &c->cogPose) || fabsf(c->cogPose.position.x - home.position.x) < 1e-4f);
    memset(&beam, 0, sizeof(beam));
    for (int i = 1; i <= 40; i++) {
        hand[1].pose = aimAt(RIGHT, (Vec3){ slider.x - 0.03f * (float)i, slider.y + 0.01f * (float)i, slider.z });
        step(s);
        CHECK(out[IN_BUTTONS] == 0.0f && out[IN_SETTING] < 0.0f && out[IN_HIT] == 0.0f && c->cogHoverSlider == -1);
    }
    CHECK(c->cogPose.position.x < home.position.x - 0.8f && c->cogOpen && c->pictureUnits[0] == was);
    CHECK(beam.frames == 40 && beam.strays == 0 && beam.worstOff < 0.5f);
    const XrCompositionLayerQuad* q = cogQuad(s);
    CHECK(q != NULL && fabsf(q->pose.position.x - c->cogPose.position.x) < 1e-4f);
    // Either trigger meanwhile, on it or beside it, presses nothing and does not put it away
    trigger(1);
    hand[0].trigger = 1.0f;
    for (int i = 0; i < 5; i++) {
        step(s);
        CHECK(c->cogOpen && c->grabMode == GRAB_COGMOVE && c->cogDragSlider < 0 && c->pictureUnits[0] == was);
        CHECK(out[IN_BUTTONS] == 0.0f && c->buttonsDown == 0);
    }
    trigger(0);
    hand[0].trigger = 0.0f;
    steps(s, 5);
    // The stick brings it closer and makes it bigger, as the keyboard
    hand[1].stick = (XrVector2f){ 0.0f, -1.0f };
    steps(s, 20);
    hand[1].stick = (XrVector2f){ 1.0f, 0.0f };
    steps(s, 60);
    hand[1].stick = (XrVector2f){ 0.0f, 0.0f };
    steps(s, 3);
    CHECK(c->cogW > homeW * 1.05f && fabsf(c->cogH / c->cogW - (float)COG_TEX_H / (float)COG_TEX_W) < 1e-4f);
    // the other hand's turns it, and tips it
    XrPosef straight = c->cogPose;
    hand[0].stick = (XrVector2f){ 1.0f, 0.0f };
    steps(s, 30);
    XrPosef turned = c->cogPose;
    hand[0].stick = (XrVector2f){ 0.0f, 1.0f };
    steps(s, 30);
    hand[0].stick = (XrVector2f){ 0.0f, 0.0f };
    steps(s, 3);
    Vec3 z = { 0.0f, 0.0f, 1.0f };
    CHECK(degOff(quatRotate(straight.orientation, z), quatRotate(turned.orientation, z)) > 3.0f);
    CHECK(degOff(quatRotate(turned.orientation, z), quatRotate(c->cogPose.orientation, z)) > 3.0f);
    // Let go of with a trigger still down over a slider, it does not take the slider up
    hand[1].pose = aimAt(RIGHT, cogPoint(c, track, cogRowV(COG_TAB_PICTURE, 0)));
    trigger(1);
    steps(s, 5);
    grip(0);
    for (int i = 0; i < 10; i++) {
        step(s);
        CHECK(c->grabMode == GRAB_NONE && c->cogDragSlider < 0 && c->pictureUnits[0] == was && out[IN_BUTTONS] == 0.0f);
    }
    trigger(0);
    steps(s, 5);
    CHECK(c->cogOpen);
    CHECK(c->grabMode == GRAB_NONE && !c->poseDirty && memcmp(&screen, &c->screenPose, sizeof(screen)) == 0);
    // and it works there
    slider = cogPoint(c, COG_TRACK_L + 0.8f * (COG_TRACK_R - COG_TRACK_L), cogRowV(COG_TAB_PICTURE, 0));
    hand[1].pose = aimAt(RIGHT, slider);
    steps(s, 20);
    trigger(1);
    steps(s, 5);
    CHECK(c->cogDragSlider == 0 && c->pictureUnits[0] != was);
    trigger(0);
    steps(s, 5);
    c->pictureUnits[0] = was;

    // Kept for the session: closed and opened, the screen's own size or its keyboard's place changed, in a room
    XrPosef left = c->cogPose;
    float leftW = c->cogW;
    c->cogOpen = 0;
    steps(s, 5);
    c->screenWidth *= 0.5f;
    resetKeyboardPlacement(c);
    openCog(c);
    steps(s, 5);
    CHECK(c->cogMoved && sameAs(&left, &c->cogPose) && c->cogW == leftW);
    c->roomStyle = ROOM_STYLE_FIRST;
    steps(s, 3);
    openCog(c);
    CHECK(c->cogMoved && sameAs(&left, &c->cogPose) && c->cogW == leftW);
    // where a grip takes it as well
    hand[1].pose = aimAt(RIGHT, cogPoint(c, 0.5f, 0.5f));
    steps(s, 20);
    grip(1);
    steps(s, 3);
    CHECK(c->grabMode == GRAB_COGMOVE);
    // Closed in the hand it is let go of
    c->cogOpen = 0;
    steps(s, 2);
    CHECK(c->grabMode == GRAB_NONE && c->cogMoved && !c->poseDirty);
    grip(0);
    c->roomStyle = 0;
    steps(s, 3);
    // Gamepad mode puts it away in the hand, and nothing of the hold is left when it ends
    openCog(c);
    hand[1].pose = aimAt(RIGHT, cogPoint(c, 0.5f, 0.5f));
    steps(s, 20);
    grip(1);
    steps(s, 3);
    CHECK(c->grabMode == GRAB_COGMOVE);
    c->poseDirty = 0;
    setPadMode(c, 1, "the test");
    steps(s, 3);
    CHECK(c->grabMode == GRAB_NONE && !c->cogOpen && !c->poseDirty);
    grip(0);
    setPadMode(c, 0, "the test");
    steps(s, 5);
    CHECK(c->grabMode == GRAB_NONE && !c->padMode && c->cogMoved);
    // A recentre has it back over its button at once, held or not
    setUp(s, 3.6f, 3.0f, 0.0f);
    openCog(c);
    hand[1].pose = aimAt(RIGHT, cogPoint(c, 0.5f, 0.5f));
    steps(s, 20);
    grip(1);
    steps(s, 3);
    CHECK(c->grabMode == GRAB_COGMOVE);
    recentreScreen(c);
    CHECK(c->grabMode == GRAB_NONE && !c->cogMoved && c->cogW == homeW);
    CHECK(fabsf(c->cogPose.position.x - home.position.x) < 1e-4f && fabsf(c->cogPose.position.y - home.position.y) < 1e-4f);
    steps(s, 5);
    CHECK(c->grabMode == GRAB_NONE);   // the grip is still down, and that is no new one
    grip(0);
    steps(s, 5);

    // The head lock switched on from it: where it was is nowhere in the head's frame, so it is back in front
    hand[1].pose = aimAt(RIGHT, cogPoint(c, 0.5f, 0.5f));
    steps(s, 20);
    grip(1);
    steps(s, 3);
    hand[1].pose = aimAt(RIGHT, (Vec3){ -3.0f, 0.0f, -0.5f });
    steps(s, 10);
    grip(0);
    steps(s, 3);
    CHECK(c->cogMoved && c->cogPose.position.x < -1.0f);
    headLocked = 1;
    steps(s, 2);
    CHECK(!c->cogMoved && fabsf(c->cogPose.position.x - home.position.x) < 1e-4f);
    headLocked = 0;
    c->cogOpen = 0;
    steps(s, 5);
}

int main(void) {
    setenv("XR_LOADER_DEBUG", "none", 1);
    Scene* s = scene_new();
    triggerHolds(s);
    keyboardBar(s);
    barUnderKeyboard(s);
    twoHandsOnPanel(s);
    stereoButton(s);
    beams(s);
    lettingGo(s);
    barButtons(s);
    roomPick(s);
    sliderPanelGone(s);
    passthroughWindow(s);
    settingsCarried(s);
    settingsRay(s);
    settingsLeftAlone(s);
    settingsGripBound(s);
    passWindowGripBound(s);
    passWindowLeftAlone(s);
    scene_free(s);
    return checksDone("m4 grabpath");
}
