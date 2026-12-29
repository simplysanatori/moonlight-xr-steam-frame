// Moonlight XR Native, tests/m4: the PC Keys sheet on a wrist or left open (config.ini pc_keys_position, lanes
// deck-160, pckeys-160), through the whole input code (xrUpdateInput, the controllers read through the seams), the panels'
// art and xrBuildLayers: it comes up as the wrist faces the eyes, the right ray presses its cells and nothing
// else is pressed by it, in pointer mode and in gamepad mode, whose packets are read at the bridge; its one
// layer, the drawings it costs, and the overlays' model (overlay_model.h) as it comes and goes under a beam.
// MLXR_WRISTKEYS_PNG=dir writes the sheet as the eyes have it. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "overlay_model.h"
#include "xr_host.h"
#include "../../stream/vr_keyboard.h"
#include <Limelight.h>
#include "xr_pad_bridge.h"

#define FRAME_NS 6944444LL
#define FAKE(n) ((uintptr_t)(n))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define TRIGGER ((XrAction)FAKE(0x402))
#define GRIP ((XrAction)FAKE(0x403))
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

static struct { XrPosef pose; float trigger, grip; int lost; } hand[2];
// The hand that wears the sheet and the one that presses it ([vr] pc_keys_wrist)
static int W = L, P = R;
static XrPosef head;
static int locates;
static XrResult fakeLocate(XrCtx* c, XrSpace s, XrSpace b, XrTime t, XrSpaceLocation* o) {
    (void)c; (void)b; (void)t;
    locates++;
    o->locationFlags = 0xf;
    if (s == VIEW) {
        o->pose = head;
        return XR_SUCCESS;
    }
    int h = s == LEFT_AIM ? L : s == RIGHT_AIM ? R : -1;
    if (h < 0 || hand[h].lost) return XR_ERROR_RUNTIME_FAILURE;
    o->pose = hand[h].pose;
    return XR_SUCCESS;
}
static int fakePoseActive(XrCtx* c, XrAction a, int h) { (void)c; (void)a; return h >= 0 && h < 2 && !hand[h].lost; }
static float fakeFloat(XrCtx* c, XrAction a, int h) { (void)c; return h < 0 || h > 1 ? 0.0f : a == TRIGGER ? hand[h].trigger : a == GRIP ? hand[h].grip : 0.0f; }
static int fakeBool(XrCtx* c, XrAction a, int h) { (void)c; (void)a; (void)h; return 0; }
static XrVector2f fakeVec2(XrCtx* c, XrAction a, int h) { XrVector2f z = { 0, 0 }; (void)c; (void)a; (void)h; return z; }

static int sentRight, sentLeft;   // the pad's triggers
#define SENT(h) ((h) == R ? sentRight : sentLeft)
static int onArrival(void* u, uint8_t n, uint16_t m, uint8_t t, uint32_t b, uint16_t c) {
    (void)u; (void)n; (void)m; (void)t; (void)b; (void)c;
    return 0;
}
static int onState(void* u, short n, short m, int flags, unsigned char lt, unsigned char rt, short lx, short ly,
                   short rx, short ry) {
    (void)u; (void)n; (void)m; (void)flags; (void)lx; (void)ly; (void)rx; (void)ry;
    sentLeft = lt;
    sentRight = rt;
    return 0;
}

static Scene* s;
static XrCtx* c;
static OverlayModel model;
static const char* when = "";
static int locked;

// What a stretch of frames did
static int keys, lastKey, lastMods, buttons, flips, rightMost;
static int flipFrom, flipFrame, lastHand, frameNo;
// Frames with a line possible but for the beam's own: the ray going from the picture into the room or back, and
// the two frames after it, in which an overlay may still have the old beam
static int sheetLines, ownFrame, hoverWas;

// Native (1.6.0): the keys the PC has down, by way of stream/vr_keyboard.c as the session hands them over
static VrKeyboard pc;
static int pcDown[256], pcMods, pointerOff;
static char pcLog[1024];
static void pcKey(void* user, short vk, char action, char mods) {
    (void)user; (void)mods;
    pcDown[vk & 0xFF] = action == KEY_ACTION_DOWN;
    snprintf(pcLog + strlen(pcLog), sizeof(pcLog) - strlen(pcLog), "%s%X ", action == KEY_ACTION_DOWN ? "+" : "-", vk & 0xFF);
}
static void pcText(void* user, const char* text) { (void)user; (void)text; }
static int pcCount(void) {
    int n = 0;
    for (int i = 0; i < 256; i++) n += pcDown[i];
    return n;
}
static int pcIs(const char* want) {
    int ok = strcmp(pcLog, want) == 0;
    if (!ok) fprintf(stderr, "got  \"%s\"\nwant \"%s\"\n", pcLog, want);
    pcLog[0] = '\0';
    return ok;
}

static void forget(void) {
    pcLog[0] = '\0';
    keys = lastKey = lastMods = buttons = rightMost = 0;
}

static XrPosef aimAt(Vec3 from, Vec3 target) {
    Vec3 d = vecNorm(vecSub(target, from)), up = { 0, 1, 0 };
    Vec3 z = { -d.x, -d.y, -d.z }, x = vecNorm(vecCross(up, z)), y = vecCross(z, x);
    return (XrPosef){ quatFromBasis(x, y, z), { from.x, from.y, from.z } };
}
static Vec3 at(XrPosef p, float x, float y) {
    Vec3 o = quatRotate(p.orientation, (Vec3){ x, y, 0.0f });
    return (Vec3){ p.position.x + o.x, p.position.y + o.y, p.position.z + o.z };
}

static int sideNow(void) {
    return wristKeysSide(statsOnWrist(c->statsPosition, W) && c->overlayVisible, c->statsWristSide);
}
static XrPosef sheetLocal(void) {
    XrPosef local = wristWindowLocal(sideNow(), WRIST_KEYS_W, WRIST_KEYS_UP);
    return W == L ? local : wristKeysMirror(local);
}

// The hand with the sheet deg degrees off facing the eyes, 0.42 m in front of them
static void turnWrist(float deg) {
    XrPosef l = sheetLocal();
    Vec3 up = { 0, 1, 0 };
    hand[W].pose.orientation = quatNorm(quatMul(axisAngleQuat(up, deg * (float)M_PI / 180.0f), quatConj(l.orientation)));
    Vec3 o = quatRotate(hand[W].pose.orientation, (Vec3){ l.position.x, l.position.y, l.position.z });
    hand[W].pose.position = (XrVector3f){ head.position.x - o.x, head.position.y - o.y, head.position.z - 0.42f - o.z };
}

static void pointAt(Vec3 to) { hand[P].pose = aimAt((Vec3){ P == R ? 0.22f : -0.22f, -0.35f, -0.25f }, to); }
static void pointAtPicture(float u, float v) {
    float h = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
    pointAt(screenPoint(u, v, c->screenPose, c->screenWidth, h, 0.0f, 0));
}
static void pointAtRect(const float r[4]) {
    XrPosef sheet = wristWindowPose(hand[W].pose, sheetLocal());
    float u = (r[0] + r[2]) * 0.5f, v = (r[1] + r[3]) * 0.5f;
    pointAt(at(sheet, (u - 0.5f) * WRIST_KEYS_W, (0.5f - v) * wristKeysHeight()));
}
static void pointAtCell(int cell) {
    float r[4];
    xrHostCellRect(cell, r);
    pointAtRect(r);
}

static const XrCompositionLayerQuad* quadOf(const XrFrameOut* out, int art, int* index) {
    int n = 0;
    for (uint32_t i = 0; i < out->count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)out->order[i];
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD) continue;
        if (omArt(q) == art) {
            if (index != NULL) *index = n;
            return q;
        }
        n++;
    }
    return NULL;
}
// The sheet's quad when it is the wrist's
static const XrCompositionLayerQuad* wristQuad(int* index) {
    const XrCompositionLayerQuad* q = quadOf(&s->asked, UI_PANEL_HOST, index);
    return q != NULL && fabsf(q->size.width - WRIST_KEYS_W) < 1e-6f ? q : NULL;
}

static void step(int frames) {
    for (int i = 0; i < frames; i++) {
        float out[IN_SLOTS], distance, width, curvature;
        nowT += FRAME_NS;
        c->predictedDisplayTime = nowT;
        c->headPose = head;
        c->headPoseValid = 1;
        xrDefaultPlacement(&distance, &width, &curvature);
        xrUpdateInput(c, distance, width, 0.0f, locked, !pointerOff, 0, 0, out);
        if (out[IN_KEY] >= 0.0f) vrkb_type(&pc, (int)out[IN_KEY], (int)out[IN_KEY_MODS]);
        if ((int)out[IN_KB_MODS] != pcMods) vrkb_hold(&pc, pcMods = (int)out[IN_KB_MODS]);
        xrStatsWristFrame(c, nowT);
        s->settings.head_locked = locked;
        scene_frame(s, "148 Mb/s | 21 ms | dec 3.1 | loss 0.0% | 144 fps");
        int linesWere = model.lineFrames;
        if (c->hoverKind != hoverWas && c->hoverKind != HOVER_WRISTKEYS && hoverWas != HOVER_WRISTKEYS) ownFrame = frameNo;
        hoverWas = c->hoverKind;
        omFrame(&model, &s->asked, &s->out, when);
        sheetLines += model.lineFrames > linesWere && frameNo - ownFrame > OM_LATE;
        CHECK(s->out.count <= 16);
        int mods = (int)out[IN_KEY_MODS];
        if (out[IN_KEY] >= 0.0f && !(mods & (KBF_FLAG_UP | KBF_FLAG_LET))) {
            keys++;
            lastKey = (int)out[IN_KEY] - KB_CODE_VK;
            lastMods = mods & KBF_MOD_MASK;
        }
        buttons |= c->buttonsDown;
        if (SENT(P) > rightMost) rightMost = SENT(P);
        if (c->beamVisible && c->beamHand != lastHand) {
            if (c->beamHand == flipFrom && frameNo - flipFrame < 10) flips++;
            flipFrom = lastHand;
            flipFrame = frameNo;
            lastHand = c->beamHand;
        }
        frameNo++;
    }
}

static void pull(int frames) {
    hand[P].trigger = 1.0f;
    step(frames);
    hand[P].trigger = 0.0f;
    step(frames);
}

// What a hand has in it. Bare, the runtime's pinch value is hand[].trigger
static void setKind(int h, int kind) {
    c->profileKind[h] = kind;
    c->onExtHands[h] = kind == PROFILE_HANDS;
}

static void setUp(int position) {
    scene_reset(s);
    Settings st;
    settings_defaults(&st);
    st.pc_keys_position = position;
    st.pc_keys_wrist = W == R;
    xrApplySettings(c, &st);
    s->settings = st;
    memset(hand, 0, sizeof(hand));
    head = (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } };
    locked = 0;
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[L] = LEFT_AIM;
    c->aimSpaces[R] = RIGHT_AIM;
    c->handAimSpaces[L] = LEFT_AIM;
    c->handAimSpaces[R] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x401);
    c->triggerAction = c->handPinchAction = TRIGGER;
    c->extHandClick = 1;
    c->grabAction = GRIP;
    c->scrollAction = (XrAction)FAKE(0x404);
    c->jointTracking = 0;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->pointerSleepOn = 0;
    c->padMode = 0;
    c->eyeGaze = 0;
    setKind(L, PROFILE_CONTROLLER);
    setKind(R, PROFILE_CONTROLLER);
    c->inputReady = 1;
    c->pointerOn = 1;
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    c->splash.phase = SPLASH_GONE;
    c->overlayVisible = 0;
    c->kbOpen = 0;
    c->hostChord.active = 0;
    memset(&c->keysPress, 0, sizeof(c->keysPress));
    c->headsetOff = c->motion.on = c->motion.live = c->cogOpen = pointerOff = 0;
    c->launcher = LAUNCHER_NONE;
    vrkb_init(&pc, (VrKeyboardSink){ NULL, pcKey, pcText });
    memset(pcDown, 0, sizeof(pcDown));
    pcMods = 0;
    turnWrist(100.0f);
    pointAtPicture(0.5f, 0.5f);
    if (position == PC_KEYS_FLOAT) hand[W].pose = aimAt((Vec3){ -0.22f, -0.35f, -0.25f }, (Vec3){ -0.3f, -3.0f, -1.0f });
    step(40);
    pull(3);   // the pointer is this hand's
    step(20);
    forget();
}

// The sheet comes and goes with the wrist, one layer right under the beam, drawn as it nears and then only when
// something on it changes
static void comesAndGoes(void) {
    setUp(PC_KEYS_WRIST);
    int n;
    double ms;
    uint32_t away = s->asked.count;
    CHECK(wristQuad(NULL) == NULL && !wristKeysUp(c));
    xrPanelsStats(c, &n, &ms);
    step(200);
    xrPanelsStats(c, &n, &ms);
    CHECK(n == 0);
    turnWrist(50.0f);
    step(4);
    xrPanelsStats(c, &n, &ms);
    CHECK((n == 1 || (W == R && n == 0)) && wristQuad(NULL) == NULL);   // (still drawn from the left wrist's run)
    turnWrist(5.0f);
    step(20);
    int sheet = -1, beam = -1;
    const XrCompositionLayerQuad* q = wristQuad(&sheet);
    CHECK(q != NULL && s->asked.count == away + 1);
    CHECK(quadOf(&s->asked, ATLAS_BEAM, &beam) != NULL && beam == sheet + 1);
    if (q != NULL) {
        XrPosef want = wristWindowPose(hand[W].pose, sheetLocal());
        CHECK(q->space == LOCAL && memcmp(&q->pose, &want, sizeof(want)) == 0);
        CHECK_NEAR(q->size.height / q->size.width, (float)XR_HOST_TEX_H / (float)XR_HOST_TEX_W, 1e-5);
    }
    xrPanelsStats(c, &n, &ms);
    step(300);
    xrPanelsStats(c, &n, &ms);
    CHECK(n == 0);
    pointAtCell(2);
    step(30);
    CHECK(c->hoverKind == HOVER_WRISTKEYS && c->hostHoverZone == 2 && c->beamHand == P);
    xrPanelsStats(c, &n, &ms);
    CHECK(n >= 1 && n <= 3);   // a cell crossed on the way
    pointAtPicture(0.5f, 0.5f);
    step(40);
    turnWrist(45.0f);
    step(2);
    CHECK(wristQuad(NULL) == NULL && s->asked.count == away && c->hoverKind != HOVER_WRISTKEYS);
    // Lost: gone in a quarter of a second
    turnWrist(5.0f);
    step(20);
    CHECK(wristQuad(NULL) != NULL);
    hand[W].lost = 1;
    step(20);
    CHECK(wristQuad(NULL) != NULL);
    step(30);
    CHECK(wristQuad(NULL) == NULL);
    // A bare hand, the headset's own menu, the settings: none
    hand[W].lost = 0;
    step(10);
    CHECK(wristQuad(NULL) != NULL);
    c->cogOpen = 1;
    step(3);
    CHECK(wristQuad(NULL) == NULL);
    c->cogOpen = 0;
    step(20);
    CHECK(wristQuad(NULL) != NULL);
    float out[IN_SLOTS];
    for (int i = 0; i < 2; i++) {   // the pointer switched off in the settings: no input pass to place it
        nowT += FRAME_NS;
        xrUpdateInput(c, 3.0f, 3.0f, 0.0f, 0, 0, 0, 0, out);
        xrStatsWristFrame(c, nowT);
    }
    CHECK(!wristKeysUp(c));
}

// Panel, the default: nothing of it, however the wrist is held, and no locate more
static void offIsOff(void) {
    setUp(PC_KEYS_PANEL);
    turnWrist(5.0f);
    pointAtCell(0);
    XrPosef there = hand[P].pose;
    turnWrist(100.0f);
    step(20);
    locates = 0;
    step(100);
    int away = locates;
    uint32_t layers = s->asked.count;
    turnWrist(5.0f);
    CHECK(memcmp(&there, &hand[P].pose, sizeof(there)) == 0);
    locates = 0;
    step(100);
    CHECK(locates == away && s->asked.count == layers);
    CHECK(wristQuad(NULL) == NULL && !c->keysWrist.hold.have && c->hoverKind != HOVER_WRISTKEYS);
    setUp(PC_KEYS_WRIST);
    locates = 0;
    step(100);
    CHECK(locates == away + 100);
}

static void pointer(void) {
    setUp(PC_KEYS_WRIST);
    turnWrist(5.0f);
    pointAtCell(0);
    step(30);
    forget();
    // Down and up on Esc: Esc once, as it comes up, and the PC's mouse has nothing of it
    hand[P].trigger = 1.0f;
    step(20);
    CHECK(keys == 0);
    hand[P].trigger = 0.0f;
    step(20);
    CHECK(keys == 1 && lastKey == 0x1B && lastMods == 0 && buttons == 0);
    CHECK(wristQuad(NULL) != NULL);   // it stays up
    CHECK(!c->hostOpen);
    // Slid to the next cell, or off the sheet: nothing
    forget();
    hand[P].trigger = 1.0f;
    step(5);
    pointAtCell(1);
    step(10);
    hand[P].trigger = 0.0f;
    step(10);
    hand[P].trigger = 1.0f;
    step(5);
    pointAtPicture(0.5f, 0.5f);
    step(20);
    CHECK(buttons == 0);              // not a click on the picture either
    hand[P].trigger = 0.0f;
    step(20);
    CHECK(keys == 0 && buttons == 0);
    pull(5);
    CHECK(buttons != 0);              // the next pull is the PC's
    // A drag on the picture held as the sheet comes up into the ray: still the PC's, and no key
    turnWrist(100.0f);
    turnWrist(5.0f);
    pointAtCell(4);                   // where the cell will be
    XrPosef there = hand[P].pose;
    turnWrist(100.0f);
    hand[P].pose = there;
    step(20);
    forget();
    int onPicture = c->hoverKind == HOVER_SCREEN;
    hand[P].trigger = 1.0f;
    step(10);
    int held = c->buttonsDown;
    turnWrist(5.0f);
    step(30);
    CHECK(wristQuad(NULL) != NULL && c->hoverKind != HOVER_WRISTKEYS && c->buttonsDown == held);
    CHECK(!onPicture || held != 0);
    hand[P].trigger = 0.0f;
    step(20);
    CHECK(keys == 0 && c->hoverKind == HOVER_WRISTKEYS && c->buttonsDown == 0);
}

// Alt+F4 and a macro with ! ask first; the page of the clipboard and the commands; Send keys
static void askingAndPages(int pad) {
    setUp(PC_KEYS_WRIST);
    c->padMode = pad;
    turnWrist(5.0f);
    step(20);
    float r[4];
    int altF4 = 10, bang = XR_HOST_MACRO_FIRST + 1;
    CHECK(c->macros.count == 2);
    for (int k = 0; k < 2; k++) {
        int cell = k ? bang : altF4;
        pointAtCell(cell);
        step(30);
        forget();
        pull(5);
        CHECK(keys == 0 && c->hostConfirm == cell);
        xrHostConfirmCancelRect(r);
        pointAtRect(r);
        step(30);
        pull(5);
        CHECK(keys == 0 && c->hostConfirm == -1);
        pointAtCell(cell);
        step(30);
        pull(5);
        xrHostConfirmSendRect(r);
        pointAtRect(r);
        step(30);
        CHECK(keys == 0);
        pull(20);
        CHECK(keys >= 1 && lastKey == (k ? 0x57 : 0x73) && c->hostConfirm == -1);
    }
    // Asked, and the wrist turned away: not asked any more when it is back
    pointAtCell(altF4);
    step(30);
    pull(5);
    CHECK(c->hostConfirm == altF4);
    turnWrist(100.0f);
    step(20);
    turnWrist(5.0f);
    step(20);
    CHECK(c->hostConfirm == -1 && c->hostPage == XR_HOST_PAGE_MAIN);
    // Clipboard, commands
    xrHostWristPageRect(r);
    pointAtRect(r);
    step(30);
    pull(5);
    CHECK(c->hostPage == XR_HOST_PAGE_PC && c->hoverKind == HOVER_WRISTKEYS);
    pull(5);
    CHECK(c->hostPage == XR_HOST_PAGE_MAIN);
    // Send keys: the ordinary keyboard, in pointer mode
    int sendKeys = -1;
    for (int i = 0; i < XR_HOST_CELLS; i++) if (xrHostCellKind(i, 2) == XR_HOST_CELL_KEYS) sendKeys = i;
    pointAtCell(sendKeys);
    step(30);
    pull(5);
    CHECK(c->kbOpen && c->hostChord.active && !c->padMode && !c->hostOpen);
    CHECK(wristQuad(NULL) != NULL);   // over the keyboard's ground, still there
    c->kbOpen = 0;
    step(3);
}

static void gamepad(void) {
    setUp(PC_KEYS_WRIST);
    PadOutSink sink = { onArrival, onState, NULL, NULL };
    xrPadBridgeStop();
    xrPadBridgeStartWithSink(&sink);
    c->padMode = 1;
    step(40);
    CHECK(!c->beamVisible && c->hoverKind == HOVER_NONE);
    // The game's own trigger, with no sheet
    forget();
    pull(5);
    CHECK(rightMost == 255 && keys == 0);
    // The sheet up and the ray off it: the pad's as ever, no ray
    turnWrist(5.0f);
    step(20);
    CHECK(wristQuad(NULL) != NULL && !c->beamVisible && c->hoverKind == HOVER_NONE);
    forget();
    pull(5);
    CHECK(rightMost == 255 && keys == 0 && !c->beamVisible);
    // On it: the ray wakes, a press sends the key and the game gets none of it
    pointAtCell(0);
    step(20);
    CHECK(c->hoverKind == HOVER_WRISTKEYS && c->beamVisible && quadOf(&s->asked, ATLAS_BEAM, NULL) != NULL
          && quadOf(&s->asked, ATLAS_DOT, NULL) != NULL);
    forget();
    for (int i = 0; i <= 10; i++) { hand[P].trigger = (float)i * 0.1f; step(2); }
    for (int i = 10; i >= 0; i--) { hand[P].trigger = (float)i * 0.1f; step(2); }
    step(10);
    CHECK(keys == 1 && lastKey == 0x1B && rightMost == 0 && buttons == 0 && c->padMode);
    hand[W].trigger = 1.0f;            // the left one's is the game's
    step(5);
    CHECK(SENT(W) == 255);
    hand[W].trigger = 0.0f;
    // Pulled on it and slid off, or the wrist turned away: kept from the game until let go
    forget();
    hand[P].trigger = 1.0f;
    step(5);
    pointAtPicture(0.9f, 0.9f);
    step(20);
    CHECK(rightMost == 0 && !c->beamVisible);
    hand[P].trigger = 0.0f;
    step(5);
    pull(5);
    CHECK(rightMost == 255 && keys == 0);
    pointAtCell(0);
    step(20);
    forget();
    hand[P].trigger = 1.0f;
    step(5);
    turnWrist(100.0f);
    step(20);
    CHECK(rightMost == 0);
    hand[P].trigger = 0.0f;
    step(5);
    // The game's trigger held (a gun firing) as the sheet comes up into the ray: the game keeps it, no key
    turnWrist(5.0f);
    pointAtCell(5);
    turnWrist(100.0f);
    step(20);
    forget();
    hand[P].trigger = 1.0f;
    step(10);
    turnWrist(5.0f);
    for (int i = 0; i < 40; i++) {
        step(1);
        CHECK(SENT(P) == 255 && c->hoverKind == HOVER_NONE && !c->beamVisible);
    }
    hand[P].trigger = 0.0f;
    step(20);
    CHECK(keys == 0 && c->hoverKind == HOVER_WRISTKEYS);
    // The right one lost with the trigger down on a cell: its held pose presses nothing
    forget();
    hand[P].trigger = 1.0f;
    step(5);
    hand[P].lost = 1;
    step(3);
    hand[P].trigger = 0.0f;
    step(10);
    CHECK(keys == 0);
    hand[P].lost = 0;
    c->padMode = 0;
    step(5);
    xrPadBridgeStop();
}

// The stats on that wrist too, or on both: never on the same side, never both up
static void withStats(void) {
    for (int run = 0; run < 4; run++) {
        int side = run & 1 ? STATS_WRIST_INSIDE : STATS_WRIST_BACK;
        setUp(PC_KEYS_WRIST);
        c->overlayVisible = 1;
        c->statsPosition = run >> 1 ? STATS_POS_BOTH : W == L ? STATS_POS_LEFT : STATS_POS_RIGHT;
        c->statsWristSide = side;
        CHECK(sideNow() != side);
        int sheetUp = 0, statsUp = 0;
        for (int deg = 0; deg < 360; deg += 2) {
            turnWrist((float)deg);
            step(2);
            int sheet = wristKeysUp(c), stats = statsWristUp(c, W);
            CHECK(!(sheet && stats));
            sheetUp += sheet;
            statsUp += stats;
        }
        CHECK(sheetUp > 20 && statsUp > 20);
    }
}

// The stats on the wrist of the hand that presses the sheet, alone or on both: they stay away for as long as the
// sheet is up. On both, turning the sheet away brings the stats on its wrist's other side.
static void statsOnTheOther(void) {
    for (int both = 0; both < 2; both++) {
        setUp(PC_KEYS_WRIST);
        c->overlayVisible = 1;
        c->statsPosition = both ? STATS_POS_BOTH : P == L ? STATS_POS_LEFT : STATS_POS_RIGHT;
        XrPosef l = statsWristLocal(c->statsWristSide);
        if (P == R) l = wristKeysMirror(l);
        Vec3 up = { 0, 1, 0 };
        hand[P].pose.orientation = quatNorm(quatMul(axisAngleQuat(up, 0.05f), quatConj(l.orientation)));
        Vec3 o = quatRotate(hand[P].pose.orientation, (Vec3){ l.position.x, l.position.y, l.position.z });
        hand[P].pose.position = (XrVector3f){ (P == L ? -0.2f : 0.2f) - o.x, -o.y, -0.42f - o.z };
        turnWrist(100.0f);
        step(30);
        CHECK(statsWristUp(c, P) && !statsWristUp(c, W) && !wristKeysUp(c));
        turnWrist(5.0f);
        step(30);
        CHECK(!statsWristShown(c) && wristKeysUp(c) && wristQuad(NULL) != NULL);
        turnWrist(180.0f);
        step(30);
        CHECK(statsWristUp(c, P) && statsWristUp(c, W) == both && !wristKeysUp(c));
    }
}

// ---- left open beside the picture (lane pckeys-160) ----

static void pointAtFloat(int h, const float r[4]) {
    Vec3 to = at(c->keysPose, ((r[0] + r[2]) * 0.5f - 0.5f) * c->keysW, (0.5f - (r[1] + r[3]) * 0.5f) * c->keysH);
    hand[h].pose = aimAt((Vec3){ h == R ? 0.22f : -0.22f, -0.35f, -0.25f }, to);
}
static void pointAtFloatCell(int h, int cell) {
    float r[4];
    xrHostCellRect(cell, r);
    pointAtFloat(h, r);
}
static const XrCompositionLayerQuad* floatQuad(void) {
    const XrCompositionLayerQuad* q = quadOf(&s->asked, UI_PANEL_HOST, NULL);
    return q != NULL && fabsf(q->size.width - c->keysW) < 1e-6f ? q : NULL;
}
static int samePlace(XrPosef a, XrPosef b) {
    Vec3 d = { a.position.x - b.position.x, a.position.y - b.position.y, a.position.z - b.position.z };
    return vecDot(d, d) < 1e-8f && fabsf(fabsf(a.orientation.x * b.orientation.x + a.orientation.y * b.orientation.y
            + a.orientation.z * b.orientation.z + a.orientation.w * b.orientation.w) - 1.0f) < 1e-4f;
}

static void floating(void) {
    setUp(PC_KEYS_FLOAT);
    uint32_t away = s->asked.count;
    CHECK(floatQuad() == NULL && !keysFloatUp(c));   // nothing until it is opened
    xrHostToggle(c);
    CHECK(c->keysFloat && !c->hostOpen);
    step(10);
    CHECK(floatQuad() != NULL && s->asked.count == away + 1 && !panelUp(c));
    // Right of the picture, turned to the eyes, and there it stays as the head moves about
    float h = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
    Vec3 edge = screenPoint(1.0f, 0.5f, c->screenPose, c->screenWidth, h, 0.0f, 0), near = at(c->keysPose, -c->keysW * 0.5f, 0.0f);
    CHECK(atan2f(near.x, -near.z) > atan2f(edge.x, -edge.z));
    Vec3 out = quatRotate(c->keysPose.orientation, (Vec3){ 0, 0, 1 });
    Vec3 back = vecNorm((Vec3){ -c->keysPose.position.x, -c->keysPose.position.y, -c->keysPose.position.z });
    CHECK(vecDot(out, back) > 0.999f);
    XrPosef home = c->keysPose;
    head.position.x = 0.3f;
    step(10);
    CHECK(samePlace(home, c->keysPose));
    head.position.x = 0.0f;
    step(5);
    // Either hand presses it: a key as the trigger comes up on the same cell, never a click, and it stays
    for (int i = 0; i < 2; i++) {
        P = i ? L : R;
        hand[R + L - P].pose = aimAt((Vec3){ 0.0f, -0.35f, -0.25f }, (Vec3){ 0.0f, -3.0f, -1.0f });
        pointAtFloatCell(P, 0);
        step(30);
        // (the pointer is the right hand's till the left one presses, as on the picture)
        CHECK(c->beamHand == R && (P == L || (c->hoverKind == HOVER_WRISTKEYS && c->hostHoverZone == 0)));
        forget();
        hand[P].trigger = 1.0f;
        step(10);
        CHECK(keys == 0);
        hand[P].trigger = 0.0f;
        step(20);
        CHECK(keys == 1 && lastKey == 0x1B && buttons == 0 && floatQuad() != NULL);
        CHECK(c->hoverKind == HOVER_WRISTKEYS && c->hostHoverZone == 0 && c->beamHand == P);
        // slid to another cell, or off it onto the picture
        forget();
        hand[P].trigger = 1.0f;
        step(5);
        pointAtFloatCell(P, 1);
        step(5);
        hand[P].trigger = 0.0f;
        step(10);
        hand[P].trigger = 1.0f;
        step(5);
        pointAtPicture(0.5f, 0.5f);
        step(20);
        hand[P].trigger = 0.0f;
        step(10);
        CHECK(keys == 0 && buttons == 0);
        // a drag of the PC's over the sheet is the PC's
        hand[P].trigger = 1.0f;
        step(10);
        CHECK(buttons != 0);
        pointAtFloatCell(P, 2);
        step(10);
        CHECK(c->hoverKind != HOVER_WRISTKEYS);
        hand[P].trigger = 0.0f;
        step(10);
        CHECK(keys == 0 && c->buttonsDown == 0);
    }
    P = R;
    hand[L].pose = aimAt((Vec3){ 0.0f, -0.35f, -0.25f }, (Vec3){ 0.0f, -3.0f, -1.0f });
    pointAtPicture(0.5f, 0.5f);
    step(20);
    pull(3);
    // A grip takes it, and it stays where it is let go: not the picture's place, and nothing to the PC
    pointAtFloatCell(R, 6);
    step(10);
    forget();
    XrPosef screen = c->screenPose;
    hand[R].grip = 1.0f;
    step(3);
    CHECK(c->grabMode == GRAB_KEYSMOVE);
    pointAt((Vec3){ -1.0f, 0.4f, -1.5f });
    step(30);
    CHECK(c->beamVisible && floatQuad() != NULL);
    hand[R].grip = 0.0f;
    step(3);
    XrPosef left = c->keysPose;
    CHECK(c->grabMode == GRAB_NONE && c->keysMoved && !samePlace(home, left) && buttons == 0 && keys == 0);
    CHECK(samePlace(screen, c->screenPose));
    pointAtPicture(0.9f, 0.9f);
    step(20);
    CHECK(samePlace(left, c->keysPose));
    // Under a panel it is away, and back after it where it was; Send keys and the keyboard go with it
    c->cogOpen = 1;
    step(3);
    CHECK(floatQuad() == NULL);
    c->cogOpen = 0;
    step(5);
    CHECK(floatQuad() != NULL && samePlace(left, c->keysPose));
    pointAtFloatCell(R, XR_HOST_CELL_SEND_KEYS);
    step(20);
    pull(5);
    CHECK(c->kbOpen && c->hostChord.active && floatQuad() != NULL && quadOf(&s->asked, UI_PANEL_KEYBOARD, NULL) != NULL);
    c->kbOpen = 0;
    step(3);
    // Reset with the screen's place, then Close
    resetKeyboardPlacement(c);
    step(3);
    CHECK(samePlace(home, c->keysPose));
    float r[4];
    xrHostCloseRect(r);
    pointAtFloat(R, r);
    step(20);
    forget();
    pull(5);
    CHECK(!c->keysFloat && floatQuad() == NULL);
    CHECK(buttons == 0 && keys == 0);
    pointAtPicture(0.5f, 0.5f);
    step(20);
    CHECK(s->asked.count == away);
    pull(5);
    CHECK(buttons != 0);   // the triggers are the PC's again
}

// A pose or a point of the sheet's frame, in the world
static Vec3 intoWorld(Vec3 p) {
    if (!locked) return p;
    Vec3 o = quatRotate(head.orientation, p);
    return (Vec3){ o.x + head.position.x, o.y + head.position.y, o.z + head.position.z };
}

// Opened with the head anywhere, the screen in the room or locked to the head: right of it as the head sees it,
// facing the head, and pressed where it is drawn
static void floatingFromAnywhere(void) {
    for (int lock = 0; lock < 2; lock++) {
        setUp(PC_KEYS_FLOAT);
        locked = lock;
        head = (XrPosef){ axisAngleQuat((Vec3){ 0, 1, 0 }, 0.25f), { 0.3f, 0.1f, 0.2f } };
        step(20);
        xrHostToggle(c);
        step(10);
        CHECK(floatQuad() != NULL);
        Vec3 eye = lock ? (Vec3){ 0, 0, 0 } : (Vec3){ 0.3f, 0.1f, 0.2f };
        float h = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
        Vec3 edge = vecSub(screenPoint(1.0f, 0.5f, c->screenPose, c->screenWidth, h, 0.0f, 0), eye);
        Vec3 near = vecSub(at(c->keysPose, -c->keysW * 0.5f, 0.0f), eye);
        CHECK(atan2f(near.x, -near.z) > atan2f(edge.x, -edge.z));
        Vec3 out = quatRotate(c->keysPose.orientation, (Vec3){ 0, 0, 1 });
        Vec3 mid = { c->keysPose.position.x, c->keysPose.position.y, c->keysPose.position.z };
        CHECK(vecDot(out, vecNorm(vecSub(eye, mid))) > 0.999f);
        float r[4];
        xrHostCellRect(0, r);
        pointAt(intoWorld(at(c->keysPose, ((r[0] + r[2]) * 0.5f - 0.5f) * c->keysW, (0.5f - (r[1] + r[3]) * 0.5f) * c->keysH)));
        step(30);
        CHECK(c->hoverKind == HOVER_WRISTKEYS && c->hostHoverZone == 0);
        forget();
        pull(5);
        CHECK(keys == 1 && lastKey == 0x1B && buttons == 0 && floatQuad() != NULL);
    }
    locked = 0;
}

// The head as the pointer: a controller's trigger and the dwell each press a cell once, and neither is a click
static void floatingByHead(void) {
    for (int dwell = 0; dwell < 2; dwell++) {
        setUp(PC_KEYS_FLOAT);
        xrHostToggle(c);
        step(10);
        xrSetPointerSource(c, POINTER_SOURCE_HEAD, dwell ? 800 : 0);
        float r[4];
        xrHostCellRect(0, r);
        head = aimAt((Vec3){ 0, 0, 0 }, at(c->keysPose, ((r[0] + r[2]) * 0.5f - 0.5f) * c->keysW,
                                           (0.5f - (r[1] + r[3]) * 0.5f) * c->keysH));
        forget();
        step(dwell ? 200 : 100);   // (the hand that pointed has the pointer a moment longer)
        CHECK(c->hoverKind == HOVER_WRISTKEYS && c->hostHoverZone == 0);
        if (!dwell) pull(5);
        step(20);
        CHECK(keys == 1 && lastKey == 0x1B && buttons == 0 && floatQuad() != NULL);
        // looked away with the trigger still down: no key, and the PC gets no press of it
        forget();
        if (!dwell) {
            hand[P].trigger = 1.0f;
            step(5);
            head = (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } };
            step(30);
            hand[P].trigger = 0.0f;
            step(10);
            CHECK(keys == 0 && buttons == 0);
        }
        xrSetPointerSource(c, POINTER_SOURCE_CONTROLLER, 0);
    }
}

static void floatingGamepad(void) {
    setUp(PC_KEYS_FLOAT);
    PadOutSink sink = { onArrival, onState, NULL, NULL };
    xrPadBridgeStop();
    xrPadBridgeStartWithSink(&sink);
    c->padMode = 1;
    xrHostToggle(c);
    step(30);
    CHECK(floatQuad() != NULL && !c->beamVisible && c->hoverKind == HOVER_NONE);
    for (int i = 0; i < 2; i++) {
        P = i ? L : R;
        pointAtPicture(0.5f, 0.5f);
        step(10);
        forget();
        pull(5);
        CHECK(rightMost == 255 && keys == 0);          // off it the trigger is the game's
        pointAtFloatCell(P, 0);
        step(20);
        CHECK(c->hoverKind == HOVER_WRISTKEYS && c->beamVisible);
        forget();
        pull(10);
        CHECK(keys == 1 && lastKey == 0x1B && rightMost == 0 && buttons == 0 && c->padMode);
        // pulled on it and slid off: kept from the game until let go
        forget();
        hand[P].trigger = 1.0f;
        step(5);
        pointAtPicture(0.5f, 0.5f);
        step(10);
        CHECK(rightMost == 0);
        hand[P].trigger = 0.0f;
        step(5);
        // held for the game, then over it: the game keeps it
        hand[P].trigger = 1.0f;
        step(5);
        pointAtFloatCell(P, 0);
        step(10);
        CHECK(SENT(P) == 255 && c->hoverKind == HOVER_NONE);
        hand[P].trigger = 0.0f;
        step(10);
        CHECK(keys == 0);
        pointAtPicture(0.5f, 0.5f);
        step(5);
    }
    P = R;
    pointAtFloatCell(R, XR_HOST_CELL_SEND_KEYS);
    step(20);
    pull(5);
    CHECK(!c->padMode && c->kbOpen && c->hostChord.active);
    c->kbOpen = 0;
    step(3);
    xrPadBridgeStop();
}

// ---- a macro held down for as long as its cell is pressed (hold: steps, 1.6.0) ----

enum { TALK = XR_HOST_MACRO_FIRST, RUN, TWICE };   // the macros of holding()
enum { OUT_LET_GO, OUT_CLOSED, OUT_PANEL, OUT_MOVED, OUT_FOCUS, OUT_DOFFED, OUT_LOST, OUT_HAND, OUT_KIND, OUT_PADMODE,
       OUT_MOTION, OUT_LAUNCHER, OUT_POINTER, OUT_COUNT };
static const char* const OUT_NAMES[OUT_COUNT] = {
    "let go", "closed", "under a menu", "the position changed", "focus lost", "the headset off", "tracking lost",
    "another controller", "a controller for a hand", "gamepad mode switched", "motion aim", "the stream over", "the pointer switched off" };

static void sheetAt(int position) {
    setUp(position);
    if (position == PC_KEYS_WRIST) turnWrist(5.0f);
    else xrHostToggle(c);
    step(20);
}
static void pointAtSheet(int h, int position, int cell) {
    float r[4];
    xrHostCellRect(cell, r);
    if (position == PC_KEYS_WRIST) {
        pointAtRect(r);
        return;
    }
    if (position == PC_KEYS_FLOAT) {
        pointAtFloat(h, r);
        return;
    }
    hand[h].pose = aimAt((Vec3){ h == R ? 0.22f : -0.22f, -0.35f, -0.25f },
                         at(c->hostPose, ((r[0] + r[2]) * 0.5f - 0.5f) * c->hostW, (0.5f - (r[1] + r[3]) * 0.5f) * c->hostH));
}

// The way out on or off again, the trigger still held
static void leave(int how, int position, int on) {
    static int kindWas;
    switch (how) {
    case OUT_LET_GO: if (on) hand[P].trigger = 0.0f; break;
    case OUT_CLOSED:
        if (position == PC_KEYS_WRIST) {
            turnWrist(on ? 100.0f : 5.0f);
            // (the pressing hand goes on pointing where it did)
        }
        else xrHostToggle(c);
        break;
    case OUT_PANEL: c->cogOpen = on; break;
    case OUT_MOVED:
        xrHostPosition(c, on ? (position == PC_KEYS_FLOAT ? PC_KEYS_WRIST : PC_KEYS_FLOAT) : position);
        if (!on && position == PC_KEYS_FLOAT) xrHostToggle(c);
        if (!on && c->profileKind[P] == PROFILE_HANDS) hand[P].trigger = 0.0f;   // as OUT_HAND's
        break;
    case OUT_FOCUS: c->sessionState = on ? XR_SESSION_STATE_VISIBLE : XR_SESSION_STATE_FOCUSED; break;
    case OUT_DOFFED: c->headsetOff = on; break;
    case OUT_LOST: hand[P].lost = on; break;
    case OUT_HAND:
        // (with a trigger that is down as it comes back, that is a press of its own)
        if (on) kindWas = c->profileKind[P];
        else hand[P].trigger = 0.0f;
        setKind(P, on ? PROFILE_NONE : kindWas);
        break;
    case OUT_KIND: setKind(P, c->profileKind[P] == PROFILE_HANDS ? PROFILE_CONTROLLER : PROFILE_HANDS); break;   // pressed all along
    case OUT_PADMODE:
        c->padMode = !c->padMode;
        c->padPutAway = c->padMode;
        break;
    case OUT_MOTION: c->motion.on = c->streaming = on; break;
    case OUT_LAUNCHER: c->launcher = on ? LAUNCHER_PCS : LAUNCHER_NONE; break;
    case OUT_POINTER: pointerOff = on; break;
    }
}

static void holding(void) {
    char path[160], was[256] = "";
    snprintf(path, sizeof(path), "%s/macros.ini", getenv("MLXR_CONFIG_DIR"));
    FILE* f = fopen(path, "r");
    size_t n = fread(was, 1, sizeof(was) - 1, f);
    fclose(f);
    f = fopen(path, "w");
    fprintf(f, "Talk = hold:ctrl+v\nRun = hold:w, hold:shift, hold:e\nTwice = down:ctrl, tab, up:ctrl\n");
    fclose(f);
    // the panel, the wrist, floating; the last two in gamepad mode; and a bare hand, which the wrist's sheet does not take
    static const struct { int position, pad, bare; } RUNS[] = {
        { PC_KEYS_PANEL, 0, 0 }, { PC_KEYS_WRIST, 0, 0 }, { PC_KEYS_FLOAT, 0, 0 }, { PC_KEYS_WRIST, 1, 0 }, { PC_KEYS_FLOAT, 1, 0 },
        { PC_KEYS_PANEL, 0, 1 }, { PC_KEYS_FLOAT, 0, 1 }, { PC_KEYS_FLOAT, 1, 1 },
    };
    for (size_t run = 0; run < sizeof(RUNS) / sizeof(RUNS[0]); run++) {
        int position = RUNS[run].position, pad = RUNS[run].pad, bare = RUNS[run].bare;
        for (int how = 0; how < OUT_COUNT; how++) {
            // (motion aim is not on in gamepad mode, nor with a bare hand for the right controller, nor under a panel,
            // which has no other place to be moved to)
            if ((how == OUT_MOTION && (pad || bare || position == PC_KEYS_PANEL)) || (how == OUT_MOVED && position == PC_KEYS_PANEL)
                || (how == OUT_PANEL && position == PC_KEYS_PANEL)) continue;
            sheetAt(position);
            c->padMode = pad;
            if (bare) setKind(P, PROFILE_HANDS);
            pointAtSheet(P, position, TALK);
            step(30);
            CHECK(c->hostHoverZone == TALK);
            forget();
            hand[P].trigger = 1.0f;
            step(2);
            CHECK(pcIs("+A2 +56 ") && c->hostHeld.src != 0);
            step(200);
            CHECK(pcIs("") && pcDown[0x56] && pcDown[0xA2]);
            leave(how, position, 1);
            step(how == OUT_LOST ? 60 : 3);
            int ok = pcIs("-56 -A2 ") && pcCount() == 0 && c->hostHeld.src == 0;
            // back with the trigger still down: that press is over
            leave(how, position, 0);
            step(60);
            ok &= pcIs("") && !xrHostHolding(c);
            hand[P].trigger = 0.0f;
            step(10);
            ok &= pcIs("") && pcCount() == 0 && !xrHostRunBusy(&c->hostRun);
            if (!ok) fprintf(stderr, "way out: %s, position %d, gamepad mode %d, bare hand %d\n", OUT_NAMES[how], position, pad, bare);
            CHECK(ok);
        }

        // Slid off it: down until the trigger is let go, no key of another cell and no click
        sheetAt(position);
        c->padMode = pad;
        if (bare) setKind(P, PROFILE_HANDS);
        pointAtSheet(P, position, RUN);
        step(30);
        forget();
        hand[P].trigger = 1.0f;
        step(10);
        CHECK(pcIs("+A0 +57 +45 "));
        pointAtSheet(P, position, 0);
        step(20);
        pointAtPicture(0.4f, 0.4f);
        step(40);
        CHECK(pcIs("") && pcDown[0x57] && pcDown[0x45] && pcDown[0xA0]);
        if (position == PC_KEYS_PANEL) CHECK(c->hostOpen);
        hand[P].trigger = 0.0f;
        step(10);
        CHECK(pcIs("-45 -57 -A0 ") && pcCount() == 0 && buttons == 0);
        // The sheet is up still, for the next: a press of a frame has the whole of it
        if (position == PC_KEYS_PANEL) CHECK(c->hostOpen);
        else CHECK(keysSheetUp(c));
        pointAtSheet(P, position, RUN);
        step(30);
        forget();
        hand[P].trigger = 1.0f;
        step(1);
        hand[P].trigger = 0.0f;
        step(10);
        CHECK(pcIs("+A0 +57 +45 -45 -57 -A0 "));

        // Another macro meanwhile, whose own Ctrl comes up: the held one keeps its
        pointAtSheet(P, position, TALK);
        step(30);
        forget();
        hand[P].trigger = 1.0f;
        step(3);
        CHECK(xrHostRunStart(&c->hostRun, &c->macros.macro[2].seq));
        step(10);
        CHECK(pcIs("+A2 +56 +9 -9 ") && pcDown[0x56] && pcDown[0xA2]);
        // VR left for the flat window, the PC reconnected, the stream over: app/main.c lets everything go at once
        // (vrkb_release_all), and the trigger still down puts nothing back
        vrkb_release_all(&pc);
        CHECK(pcCount() == 0);
        step(50);
        hand[P].trigger = 0.0f;
        step(10);
        CHECK(pcCount() == 0);
        c->padMode = 0;
    }
    // Floating: the pointer is the holding hand's until it lets go, so a press of the other's meanwhile is nothing
    sheetAt(PC_KEYS_FLOAT);
    pointAtSheet(R, PC_KEYS_FLOAT, TALK);
    step(30);
    forget();
    hand[R].trigger = 1.0f;
    step(20);
    pointAtSheet(L, PC_KEYS_FLOAT, 0);
    step(20);
    hand[L].trigger = 1.0f;
    step(20);
    hand[L].trigger = 0.0f;
    step(20);
    CHECK(pcIs("+A2 +56 ") && pcDown[0x56] && buttons == 0);
    hand[R].trigger = 0.0f;
    step(20);
    CHECK(pcIs("-56 -A2 ") && pcCount() == 0);
    // Motion aim takes the controllers, not the bare hand beside the one that aims
    sheetAt(PC_KEYS_FLOAT);
    setKind(L, PROFILE_HANDS);
    c->motion.on = c->streaming = 1;
    pointAtSheet(L, PC_KEYS_FLOAT, TALK);
    step(30);
    forget();
    hand[L].trigger = 1.0f;
    step(200);
    CHECK(c->motion.live && pcIs("+A2 +56 ") && pcCount() == 2);
    hand[L].trigger = 0.0f;
    step(10);
    CHECK(pcIs("-56 -A2 ") && pcCount() == 0);
    f = fopen(path, "w");
    fwrite(was, 1, n, f);
    fclose(f);
}

// The bar's Host button and app:host: the ordinary sheet, and the wrist's away meanwhile
static void ordinarySheet(void) {
    setUp(PC_KEYS_WRIST);
    turnWrist(5.0f);
    step(20);
    CHECK(wristQuad(NULL) != NULL && c->hostDrawnWrist);
    xrHostOpen(c);
    step(10);
    const XrCompositionLayerQuad* q = quadOf(&s->asked, UI_PANEL_HOST, NULL);
    CHECK(q != NULL && wristQuad(NULL) == NULL && !c->hostDrawnWrist);
    CHECK(q != NULL && fabsf(q->size.width - c->hostW) < 1e-6f);
    xrHostClose(c);
    step(60);
    CHECK(wristQuad(NULL) != NULL && c->hostDrawnWrist);
}

// Head locked, the head turned: the sheet stays on the wrist in the room, and the ray's end on it
static void headLocked(void) {
    setUp(PC_KEYS_WRIST);
    locked = 1;
    head = (XrPosef){ axisAngleQuat((Vec3){ 0, 1, 0 }, 0.3f), { 0.1f, 0.05f, 0.0f } };
    turnWrist(5.0f);
    pointAtCell(6);
    step(30);
    CHECK(c->hoverKind == HOVER_WRISTKEYS && c->hostHoverZone == 6);
    const XrCompositionLayerQuad* q = wristQuad(NULL);
    CHECK(q != NULL && q->space == LOCAL);
    // the beam's end is in the head's space
    Vec3 e = quatRotate(head.orientation, (Vec3){ c->beamEnd.x, c->beamEnd.y, c->beamEnd.z });
    e = (Vec3){ e.x + head.position.x, e.y + head.position.y, e.z + head.position.z };
    float r[4];
    xrHostCellRect(6, r);
    Vec3 want = at(wristWindowPose(hand[W].pose, sheetLocal()), ((r[0] + r[2]) * 0.5f - 0.5f) * WRIST_KEYS_W,
                   (0.5f - (r[1] + r[3]) * 0.5f) * wristKeysHeight());
    Vec3 d = vecSub(e, want);
    CHECK(c->beamVisible && sqrtf(vecDot(d, d)) < 0.005f);
    locked = 0;
}

// Up and down a hundred times under a ray that wanders on and off it, the stats up in front or on the wrist, both
// modes: SteamVR's overlays can make no line of it, and the pointer never flips between the hands. (What is left
// is the beam's own jump from the picture to the free ray and back, as without the sheet: the last run.)
static void comingAndGoing(void) {
    for (int run = 0; run < 5; run++) {
        setUp(run < 4 ? PC_KEYS_WRIST : PC_KEYS_PANEL);
        static const char* const NAMES[] = { "pointer", "pointer, stats", "gamepad", "gamepad, stats on wrists",
                                             "pointer, no sheet" };
        memset(&model, 0, sizeof(model));
        when = NAMES[run];
        c->padMode = run == 2 || run == 3;
        c->overlayVisible = run & 1;
        c->statsPosition = run == 3 ? STATS_POS_BOTH : STATS_POS_FRONT;
        flips = sheetLines = 0;
        // (as the sheet turns the left ray swings over everything, the picture and the bar too)
        for (int i = 0; i < 100 * 40; i++) {
            float swing = 45.0f - 45.0f * cosf((float)i * 2.0f * (float)M_PI / 40.0f);
            turnWrist(swing);
            if (i / 200 % 2) pointAtCell(i / 40 % XR_HOST_CELLS);
            else pointAtPicture(0.5f + 0.4f * sinf((float)i * 0.013f), 0.5f + 0.4f * cosf((float)i * 0.017f));
            step(1);
        }
        printf("up and down, %s: %d frames with a line possible (%.2f m), %d flips, a place small for %d frames at "
               "the most\n", when, model.lineFrames, model.longest, flips, model.smallQuadWorst);
        CHECK(sheetLines == 0 && model.longestSwap == 0.0f && flips == 0 && model.smallQuadWorst <= 4);
        static int without;
        if (run == 0) without = model.lineFrames;
        if (run == 4) CHECK(model.lineFrames >= without);
    }
}

static void pictures(const char* dir) {
    setUp(PC_KEYS_WRIST);
    mkdir(dir, 0755);
    char path[512];
    turnWrist(0.0f);
    pointAtCell(3);
    step(30);
    snprintf(path, sizeof(path), "%s/wrist-keys.png", dir);
    scene_render(s, 1400, 900, 50.0f, path);
    pointAtCell(10);
    step(30);
    pull(5);
    snprintf(path, sizeof(path), "%s/wrist-keys-confirm.png", dir);
    scene_render(s, 1400, 900, 50.0f, path);
    turnWrist(100.0f);
    step(20);
    turnWrist(0.0f);
    float r[4];
    xrHostWristPageRect(r);
    pointAtRect(r);
    step(30);
    pull(5);
    snprintf(path, sizeof(path), "%s/wrist-keys-page.png", dir);
    scene_render(s, 1400, 900, 50.0f, path);
}

// Native (lane diag-160): the keys under the Graphs stats in front, by the same ray: a press is theirs alone, a drag
// on the picture that crosses them is not, and one that began on them is no click wherever it ends
static void pointAtStats(float x, float y) {
    pointAt(at(c->statsPose, (x / (float)c->overlayW - 0.5f) * c->statsW, (0.5f - y / (float)c->overlayH) * c->statsH));
}
static void pointAtStatsKey(int key) {
    float x, w;
    diagKeyRect(key, &x, &w);
    pointAtStats(x + w * 0.5f, (float)(c->overlayH - UI_STATS_KEYS_PAD - DIAG_KEY_H / 2));
}
static void statsKeys(void) {
    setUp(PC_KEYS_PANEL);
    scene_fake_load(c, 144);
    c->overlayVisible = 1;
    c->statsStyle = STATS_STYLE_GRAPHS;
    c->statsPosition = STATS_POS_FRONT;
    step(10);
    DiagView* v = &c->diagView;
    CHECK(statsShown(c) && c->statsKeys != 0 && !v->paused);
    pointAtStatsKey(DIAG_KEY_PAUSE);
    step(30);
    CHECK(c->hoverKind == HOVER_STATSKEYS && c->beamVisible && c->beamHand == R);
    forget();
    pull(10);
    CHECK(v->paused && v->ago == 0 && buttons == 0);
    pointAtStatsKey(DIAG_KEY_BACK);
    step(30);
    pull(10);
    CHECK(v->ago == 1 && buttons == 0);
    // Held: it goes on stepping
    pull(144);
    CHECK(v->ago >= 6 && v->ago <= 9 && buttons == 0);
    // Begun on a key and let go on the picture
    int ago = v->ago;
    hand[R].trigger = 1.0f;
    step(5);
    pointAtPicture(0.7f, 0.6f);
    step(30);
    hand[R].trigger = 0.0f;
    step(10);
    CHECK(v->ago == ago && buttons == 0);
    // A drag on the picture across them
    hand[R].trigger = 1.0f;
    step(20);
    CHECK(buttons != 0);
    pointAtStatsKey(DIAG_KEY_BACK);
    step(30);
    CHECK(c->hoverKind == HOVER_SCREEN && c->buttonsDown != 0);
    hand[R].trigger = 0.0f;
    step(10);
    CHECK(v->ago == ago && c->buttonsDown == 0);
    // Above the keys the picture has the trigger still
    forget();
    pointAtStats((float)c->overlayW * 0.5f, 60.0f);
    step(30);
    CHECK(c->hoverKind == HOVER_SCREEN);
    pull(10);
    CHECK(buttons != 0 && v->ago == ago);
    // With a panel up they are not there
    pointAtStatsKey(DIAG_KEY_PAUSE);
    c->cogOpen = 1;
    step(30);
    CHECK(c->hoverKind != HOVER_STATSKEYS);
    c->cogOpen = 0;
    c->overlayVisible = 0;
    step(5);
    CHECK(!v->paused);
}

int main(void) {
    char dir[] = "/tmp/mlxr-wristkeys-XXXXXX", path[128];
    CHECK(mkdtemp(dir) != NULL);
    snprintf(path, sizeof(path), "%s/macros.ini", dir);
    FILE* f = fopen(path, "w");
    CHECK(f != NULL);
    fprintf(f, "Quick save = F5\nClose tab = ! Ctrl+W\n");
    fclose(f);
    setenv("MLXR_CONFIG_DIR", dir, 1);
    s = scene_new();
    c = s->ctx;
    offIsOff();
    comesAndGoes();
    pointer();
    askingAndPages(0);
    askingAndPages(1);
    gamepad();
    withStats();
    statsOnTheOther();
    // the right wrist, the left hand pressing
    W = R, P = L;
    comesAndGoes();
    pointer();
    askingAndPages(1);
    gamepad();
    withStats();
    statsOnTheOther();
    headLocked();
    W = L, P = R;
    floating();
    floatingFromAnywhere();
    floatingByHead();
    floatingGamepad();
    holding();
    ordinarySheet();
    headLocked();
    comingAndGoing();
    statsKeys();
    const char* png = getenv("MLXR_WRISTKEYS_PNG");
    if (png != NULL && png[0] != '\0') pictures(png);
    unlink(path);
    rmdir(dir);
    return checksDone("m4 wristkeys");
}
