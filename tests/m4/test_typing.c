// Moonlight XR Native, tests/m4: typing on the in-world keyboard with both hands, through the real input code
// (xrUpdateInput, the controllers read through the seams as in test_beamline) at 144 Hz, to the key events
// the host gets (stream/vr_keyboard.c, handed over as xr_session.c does: the key slot, then the modifiers).
// Every press arrives, in its order, each hand's key up with its own trigger, none of them a click on the PC,
// and the beam never changes hands and back within 10 frames (test_beamline's T_FLIP). GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <Limelight.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "scene.h"
#include "xr_dwell.h"
#include "xr_host.h"
#include "xr_keyboard.h"
#include "../../stream/vr_keyboard.h"

XrResult XRAPI_CALL xrSyncActions(XrSession session, const XrActionsSyncInfo* info) {
    (void)session; (void)info;
    return XR_SUCCESS;
}

#define FRAME_NS 6944444LL
#define FAKE(n) ((uintptr_t)(n))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define TRIGGER ((XrAction)FAKE(0x402))
#define L 0
#define R 1

static Scene* s;
static XrCtx* c;
static struct { int live; float trigger; Vec3 at; } hand[2];
static const Vec3 FROM[2] = { { -0.2f, -0.3f, -0.25f }, { 0.2f, -0.3f, -0.25f } };
static int64_t nowT = 1000000000LL;
static VrKeyboard kb;
static char typed[8192];
static int buttonsSeen, frameNo, flips, changes, lastHand, flipFrom, flipFrame;

int clock_gettime(clockid_t id, struct timespec* ts) {
    if (id != CLOCK_MONOTONIC) return (int)syscall(SYS_clock_gettime, id, ts);
    ts->tv_sec = (time_t)(nowT / 1000000000LL);
    ts->tv_nsec = (long)(nowT % 1000000000LL);
    return 0;
}

static XrPosef aimAt(Vec3 from, Vec3 target) {
    Vec3 d = vecNorm(vecSub(target, from)), up = { 0, 1, 0 };
    Vec3 z = { -d.x, -d.y, -d.z }, x = vecNorm(vecCross(up, z)), y = vecCross(z, x);
    return (XrPosef){ quatFromBasis(x, y, z), { from.x, from.y, from.z } };
}
static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* o) {
    (void)ctx; (void)base; (void)time;
    int h = space == LEFT_AIM ? L : (space == RIGHT_AIM ? R : -1);
    memset(&o->pose, 0, sizeof(o->pose));
    o->pose.orientation.w = 1.0f;
    o->locationFlags = 0xf;
    if (space == VIEW) return XR_SUCCESS;
    if (h < 0 || !hand[h].live) return XR_ERROR_RUNTIME_FAILURE;
    o->pose = aimAt(FROM[h], hand[h].at);
    return XR_SUCCESS;
}
static int fakePoseActive(XrCtx* ctx, XrAction a, int h) { (void)ctx; (void)a; return h >= 0 && h < 2 && hand[h].live; }
static float fakeFloat(XrCtx* ctx, XrAction a, int h) {
    (void)ctx;
    return a == TRIGGER && h >= 0 && h < 2 && hand[h].live ? hand[h].trigger : 0.0f;
}
static int fakeBool(XrCtx* ctx, XrAction a, int h) { (void)ctx; (void)a; (void)h; return 0; }
static XrVector2f fakeVec2(XrCtx* ctx, XrAction a, int h) { XrVector2f z = { 0, 0 }; (void)ctx; (void)a; (void)h; return z; }

static void hostKey(void* user, short vk, char action, char mods) {
    (void)user; (void)mods;
    char b[16];
    snprintf(b, sizeof(b), "%s%X ", action == KEY_ACTION_DOWN ? "+" : "-", (unsigned short)vk);
    strncat(typed, b, sizeof(typed) - strlen(typed) - 1);
}
static void hostText(void* user, const char* t) {
    (void)user;
    strncat(typed, t, sizeof(typed) - strlen(typed) - 1);
    strncat(typed, " ", sizeof(typed) - strlen(typed) - 1);
}

// The codes the report's note was given
#define NOTE_MAX 64
static int note[NOTE_MAX], noteLen;

static int heldMods;
static void step(void) {
    float out[IN_SLOTS], distance, width, curvature;
    nowT += FRAME_NS;
    c->predictedDisplayTime = nowT;
    xrDefaultPlacement(&distance, &width, &curvature);
    xrUpdateInput(c, distance, width, 0.0f, 0, 1, 0, 0, out);
    // where a key goes, in the order of the session's dispatchInput
    if (out[IN_KEY] >= 0.0f) {
        int code = (int)out[IN_KEY];
        if (xrHostKeyHeld((int)out[IN_KEY_MODS])) {
            vrkb_type(&kb, code, (int)out[IN_KEY_MODS]);
        }
        else if (out[IN_REPORT_ZONE] >= 0.0f) {
            if (noteLen < NOTE_MAX) note[noteLen++] = code;
        }
        else if (!xrHostComposeFeed(c, code)) {
            vrkb_type(&kb, code, (int)out[IN_KEY_MODS]);
        }
    }
    int mods = c->hostCompose.active ? 0 : (int)out[IN_KB_MODS];
    if (mods != heldMods) vrkb_hold(&kb, heldMods = mods);   // on a change only, as dispatchInput
    buttonsSeen |= (int)out[IN_BUTTONS];
    if (c->beamVisible && c->beamHand != lastHand) {
        if (c->beamHand == flipFrom && frameNo - flipFrame < 10) flips++;
        flipFrom = lastHand;
        flipFrame = frameNo;
        lastHand = c->beamHand;
        changes++;
    }
    frameNo++;
}
static void steps(int n) { while (n-- > 0) step(); }

static Vec3 keyAt(int vk) {
    int k = -1;
    for (int i = 0; i < c->kbKeyCount && k < 0; i++) {
        int code = c->kbCodes[c->kbState][i];
        if (code == KB_CODE_VK + vk || code == vk) k = i;
    }
    CHECK(k >= 0);
    const float* r = &c->kbKeyRects[(k < 0 ? 0 : k) * 4];
    Vec3 local = { ((r[0] + r[2]) * 0.5f - 0.5f) * c->kbW, (0.5f - (r[1] + r[3]) * 0.5f) * c->kbH, 0.0f };
    Vec3 o = quatRotate(c->kbPose.orientation, local);
    return (Vec3){ c->kbPose.position.x + o.x, c->kbPose.position.y + o.y, c->kbPose.position.z + o.z };
}
static void aim(int h, int vk) { hand[h].at = keyAt(vk); }
static void pull(int h, int down) { hand[h].trigger = down ? 1.0f : 0.0f; }

static int is(const char* want) {
    int ok = strcmp(typed, want) == 0;
    if (!ok) fprintf(stderr, "got  \"%s\"\nwant \"%s\"\n", typed, want);
    typed[0] = '\0';
    return ok;
}

static void setUp(int layout) {
    scene_reset(s);
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[L] = LEFT_AIM;
    c->aimSpaces[R] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x401);
    c->triggerAction = TRIGGER;
    c->grabAction = (XrAction)FAKE(0x403);
    c->scrollAction = (XrAction)FAKE(0x404);
    c->rightClickAction = (XrAction)FAKE(0x405);
    c->middleClickAction = (XrAction)FAKE(0x406);
    c->toggleAction = (XrAction)FAKE(0x407);
    c->jointTracking = 0;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->padMode = 0;
    c->eyeGaze = 0;
    c->profileKind[L] = c->profileKind[R] = PROFILE_CONTROLLER;
    c->inputReady = 1;
    c->pointerOn = 1;
    c->kbLayout = layout;
    c->kbOpen = 1;
    c->reportOpen = 0;
    c->kbState = KB_STATE_LOWER;
    xrKeyboardSync(c, NULL);
    c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
    hand[L].live = hand[R].live = 1;
    pull(L, 0);
    pull(R, 0);
    aim(L, layout == KB_LAYOUT_FULL ? 'D' : 'd');
    aim(R, layout == KB_LAYOUT_FULL ? 'K' : 'k');
    VrKeyboardSink sink = { NULL, hostKey, hostText };
    vrkb_init(&kb, sink);
    heldMods = 0;
    steps(200);
    typed[0] = '\0';
    buttonsSeen = flips = changes = 0;
    lastHand = c->beamHand;
    flipFrom = -1;
    flipFrame = -100;
}

static void full(void) {
    setUp(KB_LAYOUT_FULL);
    // One hand, then the other after a rest: the beam goes to the hand that types
    int first = c->beamHand;
    CHECK(first == L || first == R);
    pull(!first, 1); steps(8); pull(!first, 0); steps(8);
    CHECK(c->beamHand == !first);
    CHECK(is(first == R ? "+44 -44 " : "+4B -4B "));
    steps(200);

    // Fast, hand after hand: a press every 45 ms, each let go before the next, ten turns
    char want[2048] = "";
    changes = 0;
    for (int i = 0; i < 20; i++) {
        int h = i & 1;
        pull(h, 1); steps(4); pull(h, 0); steps(3);
        strcat(want, h == L ? "+44 -44 " : "+4B -4B ");
    }
    CHECK(is(want));
    CHECK(changes <= 1 && flips == 0);

    // Overlapping: each goes down with the last still held
    pull(L, 1); steps(5);
    for (int i = 0; i < 5; i++) {
        pull(R, 1); steps(4); pull(L, 0); steps(4);
        pull(L, 1); steps(4); pull(R, 0); steps(4);
    }
    pull(L, 0); steps(4);
    want[0] = '\0';
    strcat(want, "+44 ");
    for (int i = 0; i < 5; i++) strcat(want, "+4B -44 +44 -4B ");
    strcat(want, "-44 ");
    CHECK(is(want));

    // In the same frame, down and up: both arrive, a frame apart
    pull(L, 1); pull(R, 1); steps(4);
    CHECK(is("+44 +4B "));
    pull(L, 0); pull(R, 0); steps(4);
    CHECK(is("-44 -4B "));
    // A press of one frame, while the slot has the other hand's
    pull(L, 1); pull(R, 1); step();
    pull(L, 0); pull(R, 0); steps(6);
    CHECK(is("+44 +4B -44 -4B "));

    // Both held: both repeat, each until its own is let go
    pull(L, 1); steps(10); pull(R, 1); steps(150);
    CHECK(strstr(typed, "+44 +4B +44") != NULL || strstr(typed, "+4B +44 +4B") != NULL);
    CHECK(strchr(typed, '-') == NULL);
    pull(L, 0); steps(3);
    typed[0] = '\0';
    steps(40);
    CHECK(strstr(typed, "+4B") != NULL && strstr(typed, "44") == NULL);
    pull(R, 0); steps(3);
    typed[0] = '\0';

    // Shift under the left while the right types, past the lock time: up with the left
    aim(L, 0xA0); steps(20);
    pull(L, 1); steps(20);
    pull(R, 1); steps(5); pull(R, 0); steps(150);
    pull(R, 1); steps(5); pull(R, 0); steps(5);
    CHECK(is("+A0 +4B -4B +4B -4B "));
    pull(L, 0); steps(3);
    CHECK(is("-A0 ") && c->kbMods == 0);
    // Tapped: for the next key alone, though the one after comes over it
    pull(L, 1); steps(5); pull(L, 0); steps(5);
    aim(L, 'D'); steps(20);
    pull(R, 1); steps(5); pull(L, 1); steps(5); pull(R, 0); pull(L, 0); steps(5);
    CHECK(is("+A0 +4B -A0 +44 -44 -4B "));

    // A hand gone with its key down: that key comes up, the other's stays, and nothing repeats for it
    pull(L, 1); steps(5); pull(R, 1); steps(5);
    CHECK(is("+44 +4B "));
    hand[L].live = 0;
    steps(60);
    CHECK(is("-44 "));
    CHECK(kbfHeld(&c->kbFull, R) >= 0);
    pull(R, 0); steps(3);
    CHECK(is("-4B "));
    hand[L].live = 1;
    pull(L, 0); steps(60);
    CHECK(is(""));
    // ... and with a modifier down
    aim(L, 0xA2); steps(20);
    pull(L, 1); steps(5);
    hand[L].live = 0; steps(60);
    CHECK(is("+A2 -A2 ") && c->kbMods == 0);
    hand[L].live = 1; pull(L, 0); steps(60);

    // Closed with both held: both up, and nothing after
    aim(L, 'D'); steps(20);
    pull(L, 1); steps(5); pull(R, 1); steps(5);
    c->kbOpen = 0; steps(10);
    CHECK(is("+44 +4B -44 -4B "));
    CHECK(kb.heldKey == 0);
    pull(L, 0); pull(R, 0); steps(5);

    CHECK(flips == 0);
    CHECK(buttonsSeen == 0);   // no key press reached the PC as a click
}

static void compact(void) {
    setUp(KB_LAYOUT_COMPACT);
    char want[1024] = "";
    for (int i = 0; i < 10; i++) {
        pull(i & 1, 1); steps(4); pull(i & 1, 0); steps(3);
        strcat(want, (i & 1) == L ? "+44 -44 " : "+4B -4B ");
    }
    CHECK(is(want));
    // Overlapping, and in the same frame
    pull(L, 1); steps(4); pull(R, 1); steps(4); pull(L, 0); steps(4); pull(R, 0); steps(4);
    pull(L, 1); pull(R, 1); steps(4); pull(L, 0); pull(R, 0); steps(4);
    CHECK(is("+44 -44 +4B -4B +44 -44 +4B -4B "));
    // Shift under the left: capitals until it is let go, not locked
    for (int i = 0; i < c->kbKeyCount; i++) {
        if (c->kbCodes[KB_STATE_LOWER][i] == KB_CODE_SHIFT) { hand[L].at = keyAt(KB_CODE_SHIFT); break; }
    }
    steps(20);
    pull(L, 1); steps(100);
    CHECK(c->kbState == KB_STATE_UPPER);
    for (int i = 0; i < 2; i++) { pull(R, 1); steps(5); pull(R, 0); steps(5); }
    CHECK(c->kbState == KB_STATE_UPPER);
    pull(L, 0); steps(5);
    CHECK(c->kbState == KB_STATE_LOWER && c->kbSticky.locked == 0);
    CHECK(is("+10 +4B -4B -10 +10 +4B -4B -10 "));

    // The report sheet has the keyboard under it, and takes the keys of both hands too
    for (int i = 0; i < c->kbKeyCount; i++) {
        if (c->kbCodes[KB_STATE_LOWER][i] == 'd') { aim(L, 'd'); break; }
    }
    c->reportOpen = 1;
    c->reportW = c->reportH = 0.5f;
    c->reportPose = c->kbPose;
    c->reportPose.position.y += 1.5f;
    steps(200);
    CHECK(c->reportOpen && c->kbOpen);
    pull(L, 1); steps(4); pull(R, 1); steps(4); pull(L, 0); steps(4); pull(R, 0); steps(4);
    pull(L, 1); pull(R, 1); steps(4); pull(L, 0); pull(R, 0); steps(4);
    CHECK(is("") && noteLen == 4 && note[0] == 'd' && note[1] == 'k' && note[2] == 'd' && note[3] == 'k');
    // What is held there is the note's as well: a form picked, and Backspace over and over
    noteLen = 0;
    aim(L, 'e'); aim(R, 8); steps(20);
    pull(L, 1); steps(4); pull(L, 0); steps(4);
    pull(L, 1); steps(100); aim(L, '4'); steps(20); pull(L, 0); steps(4);
    CHECK(noteLen == 2 && note[0] == 'e' && note[1] == 0xE9);
    pull(R, 1); steps(100); pull(R, 0); steps(4);
    CHECK(noteLen > 5 && note[2] == 8 && note[noteLen - 1] == 8);
    CHECK(is("") && c->kbMods == 0);
    CHECK(flips == 0 && buttonsSeen == 0);
}

static void tap(int h, int code) { aim(h, code); steps(20); pull(h, 1); steps(4); pull(h, 0); steps(4); }

// Holding a key on the Compact keyboard (xr_kbhold.h)
static void holding(void) {
    setUp(KB_LAYOUT_COMPACT);
    // A letter with no accented forms goes as it is pressed, one with them as it is let go, in the same frame
    aim(L, 'w'); aim(R, 'e'); steps(20);
    pull(L, 1); step();
    CHECK(is("+57 -57 "));
    pull(L, 0); steps(4);
    pull(R, 1); steps(10);
    CHECK(is(""));
    pull(R, 0); step();
    CHECK(is("+45 -45 "));
    // ... or before the other hand's key, and then once
    pull(R, 1); steps(4); pull(L, 1); steps(4);
    CHECK(is("+45 -45 +57 -57 "));
    steps(200); pull(R, 0); pull(L, 0); steps(4);
    CHECK(is("") && c->kbHold.row == 0);

    // Held: the forms, and nothing typed until one is picked; then it is text, and the row the digits again
    pull(R, 1); steps(100);
    CHECK(is("") && c->kbHold.row == 'e' && c->kbHold.rowFirst == 2);
    aim(R, '4'); steps(20);
    pull(R, 0); steps(4);
    CHECK(is("é ") && c->kbHold.row == 0);
    aim(R, 'e'); steps(20); pull(R, 1); steps(100); pull(R, 0); steps(20);
    CHECK(is("") && c->kbHold.row == 'e');
    tap(L, '5');
    CHECK(is("è "));
    tap(L, '5');
    CHECK(is("+35 -35 "));
    // A capital, from a Shift tapped once
    tap(L, KB_CODE_SHIFT);
    aim(R, 'E'); steps(20); pull(R, 1); steps(100); pull(R, 0); steps(4);
    CHECK(c->kbState == KB_STATE_LOWER);
    tap(L, '4');
    CHECK(is("É "));
    // With Ctrl it is a shortcut: at once, and no forms
    c->kbState = KB_STATE_FN;
    tap(L, KB_CODE_CTRL);
    c->kbState = KB_STATE_LOWER;
    aim(R, 'c'); steps(20); pull(R, 1); steps(3);
    CHECK(is("+A2 +43 -43 -A2 "));
    steps(150); pull(R, 0); steps(4);
    CHECK(is("") && c->kbHold.row == 0);
    // Its ray gone mid press: typed, as a press always was
    aim(R, 'e'); steps(20); pull(R, 1); steps(4); hand[R].live = 0; steps(60);
    CHECK(is("+45 -45 "));
    hand[R].live = 1; pull(R, 0); steps(60);

    // Backspace repeats like the Full keyboard's keys, and Ctrl stays down for all of it
    c->kbState = KB_STATE_FN;
    tap(L, KB_CODE_CTRL);
    c->kbState = KB_STATE_LOWER;
    aim(R, 8); steps(20);
    typed[0] = 0;
    pull(R, 1); steps(60);
    CHECK(is("+8 -8 "));
    steps(144);
    int n = 0;
    for (const char* p = typed; (p = strstr(p, "+8 -8 ")) != NULL; p++) n++;
    CHECK(n >= 27 && n <= 31 && strstr(typed, "A2") == NULL);
    typed[0] = 0;
    pull(R, 0); steps(40);
    CHECK(is("-A2 ") && c->kbMods == 0);
    // Repeating under one hand, the other types on
    aim(L, 'w'); steps(20);
    pull(R, 1); steps(80); typed[0] = 0;
    pull(L, 1); steps(8); pull(L, 0); steps(4);
    CHECK(strstr(typed, "+57 -57 ") != NULL && strstr(typed, "+8 -8 ") != NULL);
    pull(R, 0); steps(4); typed[0] = 0;

    // Shift twice: capitals until it is tapped again
    tap(L, 'w'); typed[0] = 0;
    aim(L, KB_CODE_SHIFT); aim(R, 'k'); steps(20);
    for (int i = 0; i < 2; i++) { pull(L, 1); steps(4); pull(L, 0); steps(10); }
    CHECK(c->kbState == KB_STATE_UPPER && c->kbSticky.locked == KB_STICKY_SHIFT);
    for (int i = 0; i < 2; i++) { pull(R, 1); steps(4); pull(R, 0); steps(4); }
    CHECK(is("+10 +4B -4B -10 +10 +4B -4B -10 ") && c->kbState == KB_STATE_UPPER);
    pull(L, 1); steps(4); pull(L, 0); steps(4);
    CHECK(c->kbState == KB_STATE_LOWER && c->kbSticky.locked == 0);

    // Send keys takes the letter's key at once, held or not
    xrHostChordStart(&c->hostChord);
    tap(R, 'e');
    steps(4);
    CHECK(is("+45 -45 ") && !c->hostChord.active && c->kbHold.code == 0);
    // Send text to PC has the accents, and its Backspace repeats
    xrHostComposeStart(&c->hostCompose);
    steps(4);
    c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
    aim(R, 'e'); steps(20); pull(R, 1); steps(100); pull(R, 0); steps(4);
    aim(R, '4'); steps(20); pull(R, 1); step();
    CHECK(strcmp(c->hostCompose.text, "é") == 0);
    pull(R, 0); steps(4);
    tap(R, 'e');
    CHECK(strcmp(c->hostCompose.text, "ée") == 0);
    aim(R, 32); steps(20); pull(R, 1); steps(100); pull(R, 0); steps(4);
    CHECK(strncmp(c->hostCompose.text, "ée   ", 6) == 0);
    aim(R, 8); steps(20); pull(R, 1); steps(200); pull(R, 0); steps(4);
    CHECK(c->hostCompose.len == 0 && c->hostCompose.active && is(""));
    xrHostComposeStop(&c->hostCompose);

    // The keyboard put away with a letter held: no forms when it comes back
    aim(R, 'e'); steps(20); pull(R, 1); steps(100);
    c->kbOpen = 0; steps(4); c->kbOpen = 1; steps(4);
    CHECK(c->kbHold.row == 0);
    pull(R, 0); steps(4);
    // No accented forms on the Cyrillic and Korean letters, so none of them waits
    for (int map = KB_MAP_RUSSIAN; map <= KB_MAP_KOREAN; map++) {
        c->kbMap = map;
        steps(4);
        typed[0] = 0;
        aim(R, 'e'); steps(20); pull(R, 1); step();
        CHECK(is("+45 -45 "));
        steps(100); pull(R, 0); steps(4);
        CHECK(is("") && c->kbHold.row == 0);
    }
    c->kbMap = KB_MAP_QWERTY;
    CHECK(buttonsSeen == 0);
}

// A dwell's click (the head, the eyes) is DWELL_PRESS_NS long: a tap, never a hold
static void dwell(void) {
    setUp(KB_LAYOUT_COMPACT);
    float out[IN_SLOTS] = { 0 };
    int e = 12, back = 37;
    CHECK(c->kbCodes[KB_STATE_LOWER][e] == 'e' && c->kbCodes[KB_STATE_LOWER][back] == 8);
    out[IN_KEY] = -1.0f;
    c->triggerDown[SRC_GAZE] = 1;
    CHECK(xrKeyboardPress(c, out, e, SRC_GAZE, nowT) == 1);
    xrKeyboardFrame(c, out, nowT + DWELL_PRESS_NS - 1, 1);
    CHECK(out[IN_KEY] < 0.0f);
    c->triggerDown[SRC_GAZE] = 0;
    xrKeyboardFrame(c, out, nowT + DWELL_PRESS_NS, 1);
    CHECK((int)out[IN_KEY] == 'e' && c->kbHold.row == 0);
    out[IN_KEY] = -1.0f;
    c->triggerDown[SRC_GAZE] = 1;
    CHECK(xrKeyboardPress(c, out, back, SRC_GAZE, nowT) == 1 && (int)out[IN_KEY] == 8);
    c->triggerDown[SRC_GAZE] = 0;
    out[IN_KEY] = -1.0f;
    xrKeyboardFrame(c, out, nowT + DWELL_PRESS_NS, 1);
    xrKeyboardFrame(c, out, nowT + KBF_REPEAT_DELAY_NS * 2, 1);
    CHECK(out[IN_KEY] < 0.0f);
}

// Ctrl lit on the Compact keyboard as the session loses focus (the dashboard): not left down on the PC
static void compactFocus(void) {
    setUp(KB_LAYOUT_COMPACT);
    c->kbState = KB_STATE_FN;
    aim(L, KB_CODE_CTRL); steps(20);
    pull(L, 1); steps(4); pull(L, 0); steps(4);
    CHECK(is("+A2 ") && c->kbMods == KB_MOD_CTRL);
    XrSessionState focused = c->sessionState;
    c->sessionState = XR_SESSION_STATE_VISIBLE;
    steps(4);
    CHECK(is("-A2 ") && c->kbMods == 0);
    c->sessionState = focused;
    steps(4);
    CHECK(is("") && c->kbMods == 0);
}

static void macro(void) {
    XrMacros m;
    xrMacrosParse(&m, "A = down:ctrl down:w wait:1000 up:w up:ctrl\n");
    CHECK(xrHostRunStart(&c->hostRun, &m.macro[0].seq));
    steps(20);
    CHECK(is("+A2 +57 "));
}

// What is down on the PC comes up there, with a text field open and with the focus gone
static void heldPast(void) {
    XrSessionState focused = XR_SESSION_STATE_FOCUSED;
    setUp(KB_LAYOUT_COMPACT);
    macro();
    c->sessionState = XR_SESSION_STATE_VISIBLE; steps(6);
    CHECK(is("-57 -A2 "));
    c->sessionState = focused; steps(300);
    CHECK(is(""));

    macro();
    xrHostComposeStart(&c->hostCompose);
    steps(300);
    CHECK(is("-57 -A2 ") && c->hostCompose.active && c->hostCompose.len == 0);
    xrHostComposeStop(&c->hostCompose);

    setUp(KB_LAYOUT_FULL);
    pull(L, 1); steps(5);
    CHECK(is("+44 "));
    xrHostComposeStart(&c->hostCompose);
    steps(6);
    CHECK(is("-44 ") && c->hostCompose.active && c->hostCompose.len == 0);
    pull(L, 0); steps(4);
    xrHostComposeStop(&c->hostCompose);
}

// [vr] type_text (1.6.0): the keys' own characters, as text; what is not one, and everything with Ctrl, Alt or Win or in
// a game, as the keys it was
static void asText(void) {
    setUp(KB_LAYOUT_COMPACT);
    c->typeText = 1;
    // Two hands, fast; a letter with accented forms as it is let go, the forms as ever
    for (int i = 0; i < 6; i++) { pull(i & 1, 1); steps(4); pull(i & 1, 0); steps(3); }
    CHECK(is("d k d k d k "));
    aim(L, 'w'); aim(R, 'e'); steps(20);
    pull(R, 1); steps(4);
    CHECK(is(""));
    pull(L, 1); steps(4); pull(L, 0); pull(R, 0); steps(4);
    CHECK(is("e w "));
    pull(R, 1); steps(100); aim(R, '4'); steps(20); pull(R, 0); steps(4);
    CHECK(is("é ") && c->kbHold.row == 0);
    aim(R, 'e'); steps(20); pull(R, 1); steps(100); aim(R, '3'); steps(20); pull(R, 0); steps(4);
    CHECK(is("e "));   // the plain one in the row
    // Capitals: one, and locked, with no Shift on the PC. Digits and signs too
    tap(L, KB_CODE_SHIFT); tap(R, 'K'); tap(R, 'k');
    CHECK(is("K k ") && c->kbState == KB_STATE_LOWER);
    aim(L, KB_CODE_SHIFT); steps(20);
    for (int i = 0; i < 2; i++) { pull(L, 1); steps(4); pull(L, 0); steps(10); }
    tap(R, 'K'); tap(R, 'W');
    CHECK(is("K W ") && c->kbSticky.locked == KB_STICKY_SHIFT);
    tap(L, KB_CODE_SHIFT);
    tap(R, '7'); tap(R, '.');
    CHECK(is("7 . "));
    // Space, Enter and Backspace are keys, and Backspace goes on repeating
    tap(R, 32); tap(R, 13);
    CHECK(is("+20 -20 +D -D "));
    aim(R, 8); steps(20); pull(R, 1); steps(100); pull(R, 0); steps(4);
    CHECK(strstr(typed, "+8 -8 +8 -8 +8 -8 ") == typed);
    typed[0] = 0;
    // Ctrl lit for one key, then text again
    c->kbState = KB_STATE_FN;
    tap(L, KB_CODE_CTRL);
    c->kbState = KB_STATE_LOWER;
    tap(R, 'c'); tap(R, 'k');
    CHECK(is("+A2 +43 -43 -A2 k "));
    // ... or held down by a macro
    XrMacros m;
    XrHostEmit e;
    float out[IN_SLOTS] = { 0 };
    xrMacrosParse(&m, "Mute = hold:ctrl+m\nRun = hold:shift\n");
    for (int i = 0; i < 2; i++) {
        CHECK(xrHostHoldStart(&c->hostHold, &m.macro[i].seq));
        while (xrHostHoldStep(&c->hostHold, &e)) { }
        xrKeyboardType(c, out, 'k', 0);
        CHECK((int)out[IN_KEY] == 'k' && (int)out[IN_KEY_MODS] == (i == 0 ? 0 : KBF_FLAG_TEXT));
        xrHostHoldEnd(&c->hostHold, 1);
        while (xrHostHoldStep(&c->hostHold, &e)) { }
    }
    // The other boards: what the key says, wherever the PC has it
    c->kbMap = KB_MAP_AZERTY; steps(4);
    tap(R, 'q'); tap(R, 0xBA); tap(R, '2');
    CHECK(is("a m é "));
    c->kbMap = KB_MAP_RUSSIAN; steps(4);
    tap(R, 'q'); tap(L, KB_CODE_SHIFT); tap(R, 'Q');
    CHECK(is("й Й "));
    // The PC's input method has the Korean ones
    c->kbMap = KB_MAP_KOREAN; steps(4);
    tap(R, 'q');
    CHECK(is("+51 -51 "));
    c->kbMap = KB_MAP_QWERTY; steps(4);
    // Send keys, a field of our own, and the report take what they took
    xrHostChordStart(&c->hostChord);
    tap(R, 'k'); steps(4);
    CHECK(is("+4B -4B ") && !c->hostChord.active);
    xrHostComposeStart(&c->hostCompose);
    steps(4);
    c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
    tap(R, 'k'); tap(R, 'e');
    CHECK(is("") && strcmp(c->hostCompose.text, "ke") == 0);
    xrHostComposeStop(&c->hostCompose);
    steps(4);
    c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
    // A game has the mouse: keys
    c->mouseMode = MOUSE_MODE_RELATIVE;
    tap(R, 'k');
    CHECK(is("+4B -4B "));
    c->mouseMode = MOUSE_MODE_ABSOLUTE;
    c->motion.on = 1;
    xrKeyboardType(c, out, 'k', 0);
    CHECK((int)out[IN_KEY] == 'k' && out[IN_KEY_MODS] == 0.0f);
    c->motion.on = 0;
    xrKeyboardType(c, out, 'k', 0);
    CHECK((int)out[IN_KEY] == 'k' && (int)out[IN_KEY_MODS] == KBF_FLAG_TEXT);

    // Full: as it goes down, over and over while it is held, and nothing as it comes up
    setUp(KB_LAYOUT_FULL);
    c->typeText = 1;
    pull(L, 1); steps(4); pull(R, 1); steps(4); pull(L, 0); steps(4); pull(R, 0); steps(4);
    CHECK(is("d k ") && kb.heldKey == 0);
    pull(L, 1); steps(100);
    CHECK(strncmp(typed, "d d d d ", 8) == 0 && strpbrk(typed, "+-") == NULL);
    pull(L, 0); steps(4);
    typed[0] = 0;
    // Shift for one key and under the other hand, Caps Lock, and the number row's signs
    tap(L, 0xA0); tap(R, 'K'); tap(R, 'K');
    CHECK(is("+A0 K -A0 k "));
    tap(L, 0x14); tap(R, 'K'); tap(R, '7');
    CHECK(is("+14 -14 K 7 "));
    tap(L, 0xA0); tap(R, 'K'); tap(L, 0xA0); tap(R, '7');
    CHECK(is("+A0 k -A0 +A0 & -A0 "));
    tap(L, 0x14);
    tap(R, 0x20); tap(R, 0x0D); tap(R, 0x25); tap(R, 0x70);
    CHECK(is("+14 -14 +20 -20 +D -D +25 -25 +70 -70 "));
    // Ctrl held under one hand: a key down and up. Let go of with the key still down, that one repeats as text and
    // still comes up
    aim(L, 0xA2); aim(R, 'K'); steps(20);
    pull(L, 1); steps(4); pull(R, 1); steps(4);
    CHECK(is("+A2 +4B "));
    pull(L, 0); steps(100);
    CHECK(strncmp(typed, "-A2 k k ", 8) == 0);
    typed[0] = 0;
    pull(R, 0); steps(4);
    CHECK(is("-4B ") && kb.heldKey == 0);
    // The French board: letters where it has them, and a dead key's accent on the letter after it
    c->kbMap = KB_MAP_AZERTY; steps(4);
    c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
    tap(R, 'Q'); tap(R, '2'); tap(R, 0xDB); tap(R, 'E'); tap(R, 0xDB); tap(R, 0x20);
    CHECK(is("a é ê ^ "));
    c->kbMap = KB_MAP_JAPANESE; steps(4);   // the letters are for the PC's input method
    tap(R, 'K');
    CHECK(is("+4B -4B "));
    c->kbMap = KB_MAP_QWERTY; steps(4);
    // Put away with a key down: nothing left on the PC
    pull(R, 1); steps(4);
    c->kbOpen = 0; steps(10);
    CHECK(is("k ") && kb.heldKey == 0 && kb.held == 0);
    pull(R, 0); steps(4);
    CHECK(is("") && flips == 0 && buttonsSeen == 0);
    c->typeText = 0;
}

int main(void) {
    s = scene_new();
    c = s->ctx;
    full();
    compact();
    holding();
    dwell();
    compactFocus();
    heldPast();
    asText();
    scene_free(s);
    return checksDone("typing");
}
