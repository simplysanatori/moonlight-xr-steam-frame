// Moonlight XR Native, tests/m4: Steam's keyboard in place of ours (config.ini keyboard = steam, xr_steamkb.h),
// with a script for the helper that opens it: what is typed on it to the PC, the controllers kept off the PC while
// it is up, every way it closes, and ours where it can't be had. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "scene.h"

#define FRAME_NS 6944444LL
#define FAKE(n) ((uintptr_t)(n))
#define AIM ((XrAction)FAKE(0x401))
#define TRIGGER ((XrAction)FAKE(0x402))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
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

static float trigger;
static XrResult fakeLocate(XrCtx* c, XrSpace s, XrSpace b, XrTime t, XrSpaceLocation* o) {
    (void)c; (void)b; (void)t;
    if (s != RIGHT_AIM && s != LEFT_AIM && s != VIEW) return XR_ERROR_RUNTIME_FAILURE;
    memset(&o->pose, 0, sizeof(o->pose));
    o->pose.orientation.w = 1.0f;
    o->locationFlags = 0xf;
    return XR_SUCCESS;
}
static int fakePoseActive(XrCtx* c, XrAction a, int h) { (void)c; (void)a; return h == R; }
static float fakeFloat(XrCtx* c, XrAction a, int h) { (void)c; return h == R && a == TRIGGER ? trigger : 0.0f; }
static int fakeBool(XrCtx* c, XrAction a, int h) { (void)c; (void)a; (void)h; return 0; }
static XrVector2f fakeVec2(XrCtx* c, XrAction a, int h) { (void)c; (void)a; (void)h; return (XrVector2f){ 0, 0 }; }

static Scene* s;
static XrCtx* c;
static Settings st;
static char dir[256], sent[512];
static int buttons, hits, toasts, headLocked, fifo = -1;

static void onKey(void* user, int vk, int down, int mods) {
    CHECK(user == &st);
    size_t n = strlen(sent);
    if (mods) snprintf(sent + n, sizeof(sent) - n, "%s%d%02x", down ? "+" : "-", mods, vk);
    else if (down) snprintf(sent + n, sizeof(sent) - n, "<%02x", vk);
    else snprintf(sent + n, sizeof(sent) - n, ">");
}
static void onText(void* user, const char* t) {
    CHECK(user == &st);
    size_t n = strlen(sent);
    snprintf(sent + n, sizeof(sent) - n, "%s", t);
}

static void step(void) {
    float out[IN_SLOTS], distance, width, curvature;
    nowT += FRAME_NS;
    c->predictedDisplayTime = nowT;
    c->headPose = (XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } };
    c->headPoseValid = 1;
    xrDefaultPlacement(&distance, &width, &curvature);
    xrSteamKbFrame(c, nowT);
    xrUpdateInput(c, distance, width, 0.0f, headLocked, 1, 0, 0, out);
    hits += out[IN_HIT] != 0.0f;
    buttons = (int)out[IN_BUTTONS];
    toasts += out[IN_TOAST] == (float)TOAST_TEXT;
    c->bindKeyCount = 0;
}
static void steps(int n) { while (n-- > 0) step(); }

static void put(const char* name, const char* text) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE* f = fopen(path, "w");
    CHECK(f != NULL);
    fputs(text, f);
    fclose(f);
}
static const char* calls(void) {
    static char text[1024];
    char path[512];
    snprintf(path, sizeof(path), "%s/calls", dir);
    FILE* f = fopen(path, "r");
    size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    return text;
}
// Frames until it is so, with the helper given the time to run (4 s of the frames' clock at most)
#define UNTIL(what) do { int i_ = 0; for (; !(what) && i_ < 600; i_++) { step(); usleep(4000); } CHECK(what); } while (0)
#define SAYS(text) CHECK(write(fifo, text "\n", sizeof(text)) == (ssize_t)sizeof(text))

// The helper: "open" and then what the test writes to it, until its stdin goes
#define TALKS "echo open\n(exec cat \"$D/fifo\") &\ncat > /dev/null\nkill $!\n"

static void setUp(int setting, const char* helper) {
    scene_reset(s);
    settings_defaults(&st);
    st.keyboard = setting;
    c->aimAction = AIM;
    c->triggerAction = TRIGGER;
    c->aimSpaces[HAND_LEFT] = LEFT_AIM;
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
    c->profileKind[R] = PROFILE_CONTROLLER;
    c->onFrame[R] = 1;
    c->inputReady = 1;
    c->pointerOn = 1;
    c->placementValid = 1;
    c->streaming = 1;
    c->launcher = LAUNCHER_NONE;
    c->sessionRunning = 1;
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    c->splash.phase = SPLASH_GONE;
    c->kbOpen = 0;
    trigger = 0.0f;
    xrSteamKbDestroy(c);
    memset(&c->steamKb, 0, sizeof(c->steamKb));
    snprintf(c->runtimeLabel, sizeof(c->runtimeLabel), "SteamVR/OpenXR 2.15.6");
    xrApplySettings(c, &st);
    put("do", helper);
    put("calls", "");
    xrSteamKbStart(c, onKey, onText, &st);
    sent[0] = 0;
    memset(&c->notices, 0, sizeof(c->notices));
    steps(3);
    toasts = 0;
}

static void press(void) { xrKeyboardToggle(c, "a test"); }

// keyboard = moonlight: ours, and no process
static void headset(void) {
    setUp(KEYBOARD_OURS, TALKS);
    press();
    steps(5);
    CHECK(c->kbOpen && !xrSteamKbUp(c) && c->steamKb.pid == 0 && calls()[0] == 0);
    press();
    CHECK(!c->kbOpen);
}

static void types(void) {
    setUp(KEYBOARD_STEAM, TALKS);
    press();
    CHECK(!c->kbOpen && xrSteamKbUp(c));
    UNTIL(c->steamKb.opened);
    CHECK(strcmp(calls(), "steam-keyboard overlay\n") == 0);
    SAYS("text 68");
    SAYS("text c3");
    SAYS("text a9");
    UNTIL(strstr(sent, "\xC3\xA9") != NULL);
    CHECK(strcmp(sent, "h\xC3\xA9") == 0);
    SAYS("text 08\ntext 0a\ntext 1b5b44\ntext f09f9880");
    UNTIL(strstr(sent, "\xF0") != NULL);
    CHECK(strcmp(sent, "h\xC3\xA9<08><0d><25>\xF0\x9F\x98\x80") == 0);
    // An Esc by itself, on the next frame with nothing more
    sent[0] = 0;
    SAYS("text 1b");
    UNTIL(sent[0] != 0);
    CHECK(strcmp(sent, "<1b>") == 0);

    // The session's focus gone to it: the stream's sound and the keyboards stay on
    CHECK(xrSteamKbFocus(c));
    c->sessionState = XR_SESSION_STATE_VISIBLE;
    CHECK(xrSteamKbFocus(c));
    steps(5);
    CHECK(xrSteamKbUp(c));
    // Head aim doesn't turn the game after the keys
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    c->headAimSetting = headLocked = 1;
    step();
    CHECK(c->headAimSaid == HEAD_AIM_PAUSED);
    c->steamKb.up = 0;
    step();
    CHECK(c->headAimSaid != HEAD_AIM_PAUSED);   // it was the keyboard that held it
    c->steamKb.up = 1;
    c->headAimSetting = headLocked = 0;
    step();
    c->sessionState = XR_SESSION_STATE_VISIBLE;
    SAYS("closed KeyboardDone");
    UNTIL(!xrSteamKbUp(c));
    CHECK(!xrSteamKbFocus(c) && !c->kbOpen && toasts == 0);
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    UNTIL(c->steamKb.pid == 0);
}

// The ray, on the picture all along
static void ray(void) {
    setUp(KEYBOARD_STEAM, TALKS);
    hits = 0;
    trigger = 1.0f;
    steps(3);
    CHECK(buttons == VR_BUTTON_LEFT && hits == 3);
    // Opened with the button down: let go of on the PC
    press();
    step();
    CHECK(buttons == 0);
    trigger = 0.0f;
    UNTIL(c->steamKb.opened);
    hits = 0;
    int kept = c->steamKb.kept;
    trigger = 1.0f;
    steps(3);
    CHECK(buttons == 0 && hits == 0 && c->steamKb.kept == kept + 1 && c->grabMode == GRAB_NONE);
    // Closed under a held trigger: that press is over before the PC gets one
    SAYS("closed KeyboardClosed");
    UNTIL(!xrSteamKbUp(c));
    steps(3);
    CHECK(buttons == 0 && hits > 0);
    trigger = 0.0f;
    steps(3);
    trigger = 1.0f;
    steps(3);
    CHECK(buttons == VR_BUTTON_LEFT);
    trigger = 0.0f;
    steps(3);
    // The bindings' too: app commands only
    press();
    step();
    CHECK(c->bindAppsOnly);
    press();
    step();
    CHECK(!xrSteamKbUp(c) && !c->bindAppsOnly);
}

// Gamepad mode: the pad rests while it is up, and what is held as it closes is not the game's
static void pad(void) {
    setUp(KEYBOARD_STEAM, TALKS);
    c->padButtonReady = 1;
    c->profileKind[HAND_LEFT] = PROFILE_CONTROLLER;
    c->onFrame[HAND_LEFT] = 1;
    c->padMode = 1;
    steps(3);
    trigger = 1.0f;
    steps(3);
    CHECK(c->pad.rightTrigger > 0);
    press();
    UNTIL(c->steamKb.opened);
    CHECK(c->pad.rightTrigger == 0 && c->padAttached);
    press();
    steps(3);
    CHECK(!xrSteamKbUp(c) && !c->kbOpen && c->pad.rightTrigger == 0);
    trigger = 0.0f;
    steps(3);
    trigger = 1.0f;
    steps(3);
    CHECK(c->pad.rightTrigger > 0);
    c->padMode = 0;
}

static void closes(void) {
    setUp(KEYBOARD_STEAM, TALKS "echo end >> \"$D/calls\"\n");
    press();
    UNTIL(c->steamKb.opened);
    press();
    CHECK(!xrSteamKbUp(c) && !c->kbOpen);
    // Asked for again before the last one has ended: after it
    press();
    CHECK(xrSteamKbUp(c));
    UNTIL(c->steamKb.opened);
    CHECK(strcmp(calls(), "steam-keyboard overlay\nend\nsteam-keyboard overlay\n") == 0);
    // Send keys and the rest type on ours: a panel that opens closes it
    c->hostOpen = 1;
    step();
    CHECK(!xrSteamKbUp(c));
    c->hostOpen = 0;
    UNTIL(c->steamKb.pid == 0);
    c->cogOpen = 1;
    press();
    CHECK(c->kbOpen && !xrSteamKbUp(c));   // beside a panel it is ours
    press();
    c->cogOpen = 0;
    press();
    UNTIL(c->steamKb.opened);
    c->headsetOff = 1;
    step();
    CHECK(!xrSteamKbUp(c) && toasts == 0 && !c->kbOpen);
    c->headsetOff = 0;
    // Another keyboard in its place is still a keyboard that is up
    put("do", "echo open\necho other some.keyboard\necho closed KeyboardClosed\n");
    press();
    UNTIL(!xrSteamKbUp(c));
    CHECK(!c->kbOpen && c->steamKb.dead == COG_LIVE);
}

static int row(void) {
    CogState state = { 0 };
    state.steamKbWhy = xrSteamKbWhy(c);
    return cogRowWhy(&state, COG_TAB_CONTROLS, COG_CONTROLS_ROW_KEYBOARD);
}
static int notices(void) {
    steps(3);
    return toasts;
}

static void fails(void) {
    setUp(KEYBOARD_STEAM, "echo fail ShowKeyboardForOverlay: no\n");
    CHECK(row() == COG_LIVE);
    press();
    UNTIL(!xrSteamKbUp(c));
    CHECK(c->kbOpen && notices() == 1 && row() == COG_LIVE && c->steamKb.failed);
    press();
    CHECK(!c->kbOpen);
    press();
    CHECK(c->kbOpen && !xrSteamKbUp(c));   // ours from now on
    // Busy: ours this time, and asked for again the next
    setUp(KEYBOARD_STEAM, "echo busy KeyboardAlreadyInUse\n");
    press();
    UNTIL(!xrSteamKbUp(c));
    CHECK(c->kbOpen && row() == COG_LIVE);
    press();
    put("do", "echo open\nexec cat \"$D/fifo\"\n");
    press();
    UNTIL(c->steamKb.opened);
    // Its helper gone while it is in use: ours, and nothing said twice
    CHECK(notices() == 1);
    kill(c->steamKb.pid, 9);
    UNTIL(!xrSteamKbUp(c));
    CHECK(c->kbOpen && notices() == 1 && row() == COG_LIVE);
    // Full Keyboard doesn't come up once it was asked for: ours this time, said once, and it is asked for the next
    setenv("MLXR_FULL_KEYBOARD", "/bin/sh", 1);
    setUp(KEYBOARD_FULLKB, "echo open\necho panel 0\necho \"busy Full Keyboard didn't come up\"\n");
    press();
    UNTIL(!c->steamKb.up);
    CHECK(c->kbOpen && notices() == 1 && row() == COG_LIVE && !c->steamKb.failed && strcmp(calls(), "steam-keyboard keys\n") == 0);
    press();
    CHECK(!c->kbOpen);
    press();
    UNTIL(!c->steamKb.up);
    CHECK(c->kbOpen && notices() == 1 && strcmp(calls(), "steam-keyboard keys\nsteam-keyboard keys\n") == 0);
    unsetenv("MLXR_FULL_KEYBOARD");
    // A helper that never answers
    setUp(KEYBOARD_STEAM, "cat > /dev/null\n");
    press();
    steps(1000);
    CHECK(!xrSteamKbUp(c) && c->kbOpen && row() == COG_LIVE && c->steamKb.failed);
    // And one that isn't there
    setUp(KEYBOARD_STEAM, "exit 3\n");
    press();
    UNTIL(!xrSteamKbUp(c));
    CHECK(c->kbOpen && row() == COG_LIVE && c->steamKb.failed);
}

// Where there is no asking for it, or it would be no use
static void ours(void) {
    setUp(KEYBOARD_STEAM, TALKS);
    c->kbLayout = KB_LAYOUT_FULL;
    CHECK(row() == COG_LIVE);   // the size is of ours
    press();
    CHECK(!c->kbOpen && xrSteamKbUp(c));
    press();
    UNTIL(c->steamKb.pid == 0);
    put("calls", "");
    c->kbLayout = KB_LAYOUT_COMPACT;
    c->pointerSource = POINTER_SOURCE_HEAD;
    CHECK(row() == COG_DEAD_KB_HEAD);
    press();
    CHECK(c->kbOpen && !xrSteamKbUp(c));
    press();
    c->pointerSource = POINTER_SOURCE_CONTROLLER;
    CHECK(row() == COG_LIVE);
    snprintf(c->runtimeLabel, sizeof(c->runtimeLabel), "Monado(XRT) 24.0.0");
    xrSteamKbStart(c, onKey, onText, &st);
    CHECK(row() == COG_DEAD_NO_STEAMVR);
    press();
    CHECK(c->kbOpen && !xrSteamKbUp(c) && notices() == 0 && calls()[0] == 0);
    press();
    // No PC to type to: ours, as ever
    setUp(KEYBOARD_STEAM, TALKS);
    c->streaming = 0;
    press();
    CHECK(c->kbOpen && !xrSteamKbUp(c));
    press();
    c->streaming = 1;
    c->launcher = LAUNCHER_PCS;
    press();
    CHECK(c->kbOpen && !xrSteamKbUp(c));
    press();
    c->launcher = LAUNCHER_NONE;
    // A row that is chosen on the panel
    setUp(KEYBOARD_OURS, TALKS);
    CHECK(cogApplyOption(c, COG_OPTION_KEYBOARD, 1) == SETTING_KEYBOARD && cogOptionValue(c, COG_OPTION_KEYBOARD, 0) == 1);
    press();
    CHECK(xrSteamKbUp(c) && !c->kbOpen);
}

// Full Keyboard: looked for each time, its keys with their modifiers, and the controllers not kept from the PC
static void fullKeyboard(void) {
    char prog[512];
    snprintf(prog, sizeof(prog), "%s/fullkb", dir);
    setenv("MLXR_FULL_KEYBOARD", prog, 1);
    // Not installed: said, and the choice stays; chosen in the file, ours opens and it is said each time
    setUp(KEYBOARD_STEAM, TALKS);
    CHECK(cogApplyOption(c, COG_OPTION_KEYBOARD, 2) == -1 && cogOptionValue(c, COG_OPTION_KEYBOARD, 0) == 1 && notices() == 1);
    setUp(KEYBOARD_FULLKB, TALKS);
    press();
    CHECK(c->kbOpen && !c->steamKb.up && notices() == 1 && calls()[0] == 0);
    press();
    put("fullkb", "");
    press();
    CHECK(c->kbOpen && !c->steamKb.up && notices() == 2);   // there, but no program
    press();
    chmod(prog, 0755);
    CHECK(cogApplyOption(c, COG_OPTION_KEYBOARD, 2) == SETTING_KEYBOARD && cogOptionValue(c, COG_OPTION_KEYBOARD, 0) == 2);
    press();
    UNTIL(c->steamKb.opened);
    CHECK(!c->kbOpen && !xrSteamKbUp(c) && strcmp(calls(), "steam-keyboard keys\n") == 0);
    trigger = 1.0f;
    steps(3);
    CHECK(buttons != 0);
    trigger = 0.0f;
    steps(3);
    // é, Ctrl+c, Ctrl+Shift+1 by its character, F5; Shift by itself nothing
    SAYS("focus 1");
    SAYS("text c3a9");
    SAYS("key 162 1 2");
    SAYS("char 99 1 2");
    SAYS("char 99 0 2");
    SAYS("key 160 1 3");
    SAYS("char 33 1 3");
    SAYS("char 33 0 3");
    SAYS("key 162 0 0");
    SAYS("key 116 1 0");
    UNTIL(strstr(sent, "<74") != NULL);
    CHECK(strcmp(sent, "\xC3\xA9+2a2+243-243+331-331><74") == 0);
    // The focus gone: nothing stays held
    SAYS("focus 0");
    UNTIL(strstr(sent, "<74>") != NULL);
    // Steam's in its place: said once
    int said = notices();
    SAYS("steams");
    UNTIL(notices() == said + 1);
    press();
    CHECK(!c->steamKb.up && !c->kbOpen);
    unlink(prog);
    unsetenv("MLXR_FULL_KEYBOARD");
}

// The probe: by itself, once, 10 s into the stream; nothing of it to the PC
static void probe(void) {
    setenv("MLXR_STEAM_KEYBOARD_PROBE", "1", 1);
    setUp(KEYBOARD_OURS, "echo note Keyboard test 1 of 3\necho log overlay: char event\nsleep 0.2\necho log done\n");
    unsetenv("MLXR_STEAM_KEYBOARD_PROBE");
    steps(1300);
    CHECK(!xrSteamKbUp(c) && calls()[0] == 0);
    UNTIL(xrSteamKbUp(c));
    trigger = 1.0f;
    steps(2);
    CHECK(buttons == 0);
    trigger = 0.0f;
    UNTIL(!xrSteamKbUp(c));
    CHECK(strcmp(calls(), "steam-keyboard probe\n") == 0 && !c->kbOpen && sent[0] == 0 && notices() == 1);
    steps(3000);
    CHECK(!xrSteamKbUp(c) && strcmp(calls(), "steam-keyboard probe\n") == 0);
    // Cut short by the headset coming off: the next opening is an ordinary one
    setenv("MLXR_STEAM_KEYBOARD_PROBE", "1", 1);
    setUp(KEYBOARD_STEAM, TALKS);
    unsetenv("MLXR_STEAM_KEYBOARD_PROBE");
    steps(1300);
    UNTIL(xrSteamKbUp(c));
    UNTIL(calls()[0] != 0);   // up before the helper has said so; its line must not land after the log is emptied
    c->headsetOff = 1;
    step();
    CHECK(!xrSteamKbUp(c));
    c->headsetOff = 0;
    put("calls", "");
    press();
    UNTIL(strstr(calls(), "overlay") != NULL);
    CHECK(strcmp(calls(), "steam-keyboard overlay\n") == 0);
}

// The real helper, against a stand-in for SteamVR's library (tools/native/tests/fake_openvr_kb.cpp)
static void realHelper(void) {
    const char* tool = getenv("MLXR_TEST_FRAME_TOOLS");
    const char* lib = getenv("MLXR_TEST_OPENVR_LIB");
    if (!tool || !lib) return;
    setenv("MLXR_FRAME_TOOLS", tool, 1);
    setenv("MLXR_OPENVR_LIB", lib, 1);
    setenv("FAKE_KB", "t68,tc3,ta9,t08,t1b5b44,tf09f9880,done", 1);
    setUp(KEYBOARD_STEAM, "");
    press();
    UNTIL(!xrSteamKbUp(c));
    CHECK(strcmp(sent, "h\xC3\xA9<08><25>\xF0\x9F\x98\x80") == 0 && !c->kbOpen && row() == COG_LIVE && notices() == 0);
    // Closed from here, with nothing typed
    setenv("FAKE_KB", "", 1);
    press();
    UNTIL(c->steamKb.opened);
    press();
    CHECK(!xrSteamKbUp(c));
    UNTIL(c->steamKb.pid == 0);
    setenv("FAKE_KB_ERR", "26", 1);
    press();
    UNTIL(!xrSteamKbUp(c));
    CHECK(c->kbOpen && row() == COG_LIVE);
}

int main(void) {
    const char* tmp = getenv("TMPDIR");
    char path[512], tool[1024];
    snprintf(dir, sizeof(dir), "%s/mlxr-steamkb-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(dir) != NULL);
    snprintf(tool, sizeof(tool), "#!/bin/sh\nD=%s\necho \"$@\" >> \"$D/calls\"\n. \"$D/do\"\n", dir);
    put("tool", tool);
    snprintf(path, sizeof(path), "%s/tool", dir);
    chmod(path, 0755);
    setenv("MLXR_FRAME_TOOLS", path, 1);
    setenv("MLXR_OPENVR_LIB", path, 1);   // only asked whether it is there
    unsetenv("MLXR_STEAM_KEYBOARD_ROUTE");
    snprintf(path, sizeof(path), "%s/fifo", dir);
    CHECK(mkfifo(path, 0600) == 0);
    fifo = open(path, O_RDWR | O_CLOEXEC);
    CHECK(fifo >= 0);
    s = scene_new();
    c = s->ctx;
    headset();
    types();
    ray();
    pad();
    closes();
    fails();
    ours();
    fullKeyboard();
    probe();
    realHelper();
    xrSteamKbDestroy(c);
    scene_free(s);
    close(fifo);
    for (const char* f = "tool\0calls\0do\0fifo\0"; *f; f += strlen(f) + 1) {
        snprintf(path, sizeof(path), "%s/%s", dir, f);
        unlink(path);
    }
    rmdir(dir);
    return checksDone("m4 steamkb");
}
