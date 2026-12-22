// Moonlight XR Native, tests/m4: a physical mouse's free pointer (xr_mouse.h, lane laser-mouse) through
// the input pass's seams, from evdev events on a pipe to what the PC is sent: on the picture its position,
// its buttons and its wheels; off it nothing; a button's release where its press went; a panel's cell
// pressed with it; the screen moved by its bar and sized by a corner with it; a controller taking the
// pointer and the mouse taking it back; the dot and the ring; the Mouse switching row turned off with the
// mouse that is free. GPLv3.
#include <math.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "evmouse.h"
#include "scene.h"
#include "Limelight.h"

#define FAKE(n) ((uintptr_t)(n))
#define VIEW ((XrSpace)FAKE(0x703))
#define LOCAL ((XrSpace)FAKE(0x704))
#define RIGHT_AIM ((XrSpace)FAKE(0x702))
#define FRAME_NS 11111111LL

static int64_t g_now = 1000000000LL;
static int64_t fakeNow(void) { return g_now; }
static int fakeGrab(int fd, int on) { (void)fd; (void)on; return 0; }

// What the PC has
static unsigned pcDown;
static int pcEvents, pcScroll, pcHScroll, pcMoves;
static float pcU = -1.0f, pcV = -1.0f;
static void onMove(int dx, int dy, void* u) { (void)dx; (void)dy; (void)u; pcMoves++; }
static void onButton(int b, int down, void* u) {
    (void)u;
    pcEvents++;
    pcDown = down ? pcDown | 1u << b : pcDown & ~(1u << b);
}
static void onScroll(int a, void* u) { (void)u; pcScroll += a; }
static void onHScroll(int a, void* u) { (void)u; pcHScroll += a; }

// The head at the origin looking down -z, and the right controller
static struct { int there; XrVector3f pos; float yaw, trigger; } g_hand;

static XrQuaternionf yawed(float yaw) {
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    return axisAngleQuat(up, yaw);
}
static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    (void)ctx; (void)base; (void)time;
    out->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT
            | XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    out->pose.position = (XrVector3f){ 0.0f, 0.0f, 0.0f };
    out->pose.orientation = (XrQuaternionf){ 0.0f, 0.0f, 0.0f, 1.0f };
    if (space == VIEW) {
        return XR_SUCCESS;
    }
    if (space == RIGHT_AIM && g_hand.there) {
        out->pose.position = g_hand.pos;
        out->pose.orientation = yawed(g_hand.yaw);
        return XR_SUCCESS;
    }
    out->locationFlags = 0;
    return XR_ERROR_HANDLE_INVALID;
}
static int fakePoseActive(XrCtx* ctx, XrAction a, int hand) {
    (void)ctx; (void)a;
    return hand == HAND_RIGHT && g_hand.there;
}
static float fakeFloat(XrCtx* ctx, XrAction a, int hand) {
    return hand == HAND_RIGHT && a == ctx->triggerAction ? g_hand.trigger : 0.0f;
}
static int fakeBool(XrCtx* ctx, XrAction a, int hand) { (void)ctx; (void)a; (void)hand; return 0; }
static XrVector2f fakeVec2(XrCtx* ctx, XrAction a, int hand) {
    (void)ctx; (void)a; (void)hand;
    return (XrVector2f){ 0.0f, 0.0f };
}

static int g_pipe[2];
static float g_yaw, g_pitch;   // where the mouse's ray is, degrees
static float g_out[IN_SLOTS];
static int g_lastSetting, g_lastValue;

static void put(int type, int code, int value) {
    struct input_event e;
    memset(&e, 0, sizeof(e));
    e.type = (unsigned short)type;
    e.code = (unsigned short)code;
    e.value = value;
    CHECK(write(g_pipe[1], &e, sizeof(e)) == (ssize_t)sizeof(e));
}
static void syn(void) { put(EV_SYN, SYN_REPORT, 0); }

static void frames(XrCtx* c, int n) {
    for (int i = 0; i < n; i++) {
        g_now += FRAME_NS;
        while (evmouse_step(0) > 0) {}
        c->predictedDisplayTime = (XrTime)g_now;
        evmouse_free_allow(c->mouseSwitch);   // as xrUpdateInput does
        xrPointerFrameStep(c, g_now, 0, g_out);
        if (g_out[IN_HIT] != 0.0f) {
            pcU = g_out[IN_U];
            pcV = g_out[IN_V];
        }
        if (g_out[IN_SETTING] >= 0.0f) {
            g_lastSetting = (int)g_out[IN_SETTING];
            g_lastValue = (int)g_out[IN_SETTING_VALUE];
        }
        xrMouseFlush(c);   // as dispatchInput does, after the position
    }
}
static void key(XrCtx* c, int code, int down) {
    put(EV_KEY, code, down);
    syn();
    frames(c, 1);
}
// The ray to a point of the room, from the origin
static void aim(XrCtx* c, Vec3 p) {
    float yaw = atan2f(-p.x, -p.z) * 180.0f / (float)M_PI;
    float pitch = atan2f(p.y, sqrtf(p.x * p.x + p.z * p.z)) * 180.0f / (float)M_PI;
    int dx = (int)lroundf((g_yaw - yaw) / 0.03f), dy = (int)lroundf((g_pitch - pitch) / 0.03f);
    g_yaw -= dx * 0.03f;
    g_pitch -= dy * 0.03f;
    if (dx) put(EV_REL, REL_X, dx);
    if (dy) put(EV_REL, REL_Y, dy);
    syn();
    frames(c, 2);
}

static void setUp(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    float place[10] = { 0.0f, 0.0f, -2.5f, 0.0f, 0.0f, 0.0f, 1.0f, 2.4f, 2.5f, -1.0f };
    xrSetScreenPose(c, place);
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[0] = XR_NULL_HANDLE;
    c->aimSpaces[1] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x801);
    c->triggerAction = (XrAction)FAKE(0x802);
    c->grabAction = (XrAction)FAKE(0x803);
    c->profileKind[0] = PROFILE_NONE;
    c->profileKind[1] = PROFILE_CONTROLLER;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->pointerSleepOn = 0;
    c->pointerAwake = 1;
    c->pointerOn = 1;
    c->padMode = 0;
    c->cogDragSlider = -1;
    c->mouseSwitch = 1;
    memset(&g_hand, 0, sizeof(g_hand));
    static const EvMouseSink sink = { onMove, onButton, onScroll, onHScroll, NULL, NULL };
    EvMouseCfg cfg = { fakeGrab, 0, fakeNow };
    evmouse_init(&sink, NULL, &cfg);
    CHECK(pipe(g_pipe) == 0);
    evmouse_add_fd(g_pipe[0], "fake mouse", 0);
    evmouse_set_active(1);
    frames(c, 3);
    pcDown = 0;
    pcEvents = pcScroll = pcHScroll = pcMoves = 0;
}
static void hold(XrCtx* c, float seconds) {
    put(EV_KEY, BTN_MIDDLE, 1);
    syn();
    frames(c, (int)(seconds * 1e9f / FRAME_NS) + 2);
}
static void letMiddle(XrCtx* c) { key(c, BTN_MIDDLE, 0); }
static void toFree(XrCtx* c) {
    hold(c, 3.0f);
    letMiddle(c);
    frames(c, 1);
    CHECK(c->mouse.in.free && c->mouse.points);
    CHECK(pcDown == 0);
    pcEvents = 0;
    g_yaw = g_pitch = 0.0f;
}

static Vec3 cell(XrCtx* c, int tab, int row, int n, int i) {
    float u = COG_TRACK_L + (i + 0.5f) * (COG_TRACK_R - COG_TRACK_L) / (float)n;
    Vec3 local = { (u - 0.5f) * c->cogW, (0.5f - cogRowV(tab, row)) * c->cogH, 0.0f };
    Vec3 off = quatRotate(c->cogPose.orientation, local);
    return (Vec3){ c->cogPose.position.x + off.x, c->cogPose.position.y + off.y, c->cogPose.position.z + off.z };
}

// Whether a layer of the frame shows this part of the atlas
static int shows(Scene* s, UiRectPx r) {
    scene_frame(s, NULL);
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.imageRect.offset.x == r.x
                && q->subImage.imageRect.offset.y == r.y && q->subImage.imageRect.extent.width == r.w) {
            return 1;
        }
    }
    return 0;
}

// The ring: none for the first half second, then filling at the place the head looks; the PC has the press
static void ringAndSwitch(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    hold(c, 0.4f);
    CHECK(pcDown == 1u << BUTTON_MIDDLE && xrMouseRingFrame(c) < 0 && !c->mouse.points);
    frames(c, 100);   // about 1.5 s in
    CHECK(xrMouseRingFrame(c) >= 0 && c->mouse.ring > 0.3f && c->mouse.ring < 0.6f);
    CHECK_NEAR(c->mouse.ringAt.x, 0.0, 1e-3);
    CHECK_NEAR(c->mouse.ringAt.z, -2.5, 1e-3);
    XrDwellArt art;
    CHECK(!xrDwellMenuArt(c, &art) || art.mark.w == 0);
    CHECK(shows(s, xrDwellRingRect(xrMouseRingFrame(c))));
    put(EV_REL, REL_X, 200);   // a drag: gone, fading
    syn();
    frames(c, 2);
    CHECK(c->mouse.ring < 0.0f && xrMouseRingFrame(c) >= 0);
    frames(c, 60);
    CHECK(xrMouseRingFrame(c) < 0 && !c->mouse.in.free && pcMoves > 0);
    letMiddle(c);
    toFree(c);
    CHECK(c->beamVisible && !c->mouse.dotOut && c->beamHand == SRC_MOUSE);
    CHECK_NEAR(pcU, 0.5, 0.01);
    CHECK_NEAR(pcV, 0.5, 0.01);
    // the same in free mode, round the dot; on the picture the PC has the press, and its release at 3 s
    hold(c, 1.5f);
    CHECK(pcDown == 1u << BUTTON_MIDDLE && xrDwellMenuArt(c, &art) && art.dot.w > 0);
    CHECK(shows(s, art.dot));
    c->dotOn = 0;   // with no dot otherwise, the ring still shows
    CHECK(shows(s, art.dot));
    c->dotOn = 1;
    frames(c, 140);
    CHECK(pcDown == 0 && !c->mouse.in.free && !c->mouse.points);
    letMiddle(c);
    CHECK(pcEvents == 2);
    // on empty space the PC hears nothing of it
    toFree(c);
    Vec3 away = { 4.0f, 1.0f, -2.5f };
    aim(c, away);
    CHECK(c->hoverKind == HOVER_NONE && c->mouse.dotOut && c->beamVisible);
    pcEvents = 0;
    hold(c, 3.0f);
    letMiddle(c);
    CHECK(!c->mouse.in.free && pcEvents == 0);
}

static void picture(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    toFree(c);
    Vec3 at = { 0.6f, 0.3375f, -2.5f };
    aim(c, at);
    CHECK(c->hoverKind == HOVER_SCREEN);
    CHECK_NEAR(pcU, 0.75, 0.005);
    CHECK_NEAR(pcV, 0.25, 0.005);
    CHECK(pcMoves == 0);   // the position says it all: no relative motion with it
    static const int CODES[] = { BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_SIDE, BTN_EXTRA };
    static const int BUTTONS[] = { BUTTON_LEFT, BUTTON_RIGHT, BUTTON_MIDDLE, BUTTON_X1, BUTTON_X2 };
    for (int i = 0; i < 5; i++) {
        key(c, CODES[i], 1);
        CHECK(pcDown == 1u << BUTTONS[i]);
        key(c, CODES[i], 0);
        CHECK(pcDown == 0);
    }
    put(EV_REL, REL_WHEEL, 2);
    put(EV_REL, REL_HWHEEL, 1);
    syn();
    frames(c, 1);
    CHECK(pcScroll == 240 && pcHScroll == 120);
    // a drag off the picture keeps to its edge, and the release out there is the PC's
    key(c, BTN_LEFT, 1);
    Vec3 out = { 3.0f, 0.0f, -2.5f };
    aim(c, out);
    CHECK(pcDown == 1u << BUTTON_LEFT && pcU == 1.0f && c->hoverKind == HOVER_SCREEN);
    key(c, BTN_LEFT, 0);
    CHECK(pcDown == 0);
    frames(c, 1);
    CHECK(c->hoverKind == HOVER_NONE);
    // out there nothing is the PC's, and what went down there does not reach it on the picture
    pcEvents = pcScroll = 0;
    for (int i = 0; i < 5; i++) {
        key(c, CODES[i], 1);
        if (i == 0) aim(c, at);
        key(c, CODES[i], 0);
        if (i == 0) aim(c, out);
    }
    put(EV_REL, REL_WHEEL, 1);
    syn();
    frames(c, 1);
    CHECK(pcEvents == 0 && pcScroll == 0);
    // unplugged mid-drag, and focus lost mid-drag
    aim(c, at);
    key(c, BTN_LEFT, 1);
    CHECK(pcDown != 0);
    evmouse_set_active(0);
    CHECK(pcDown == 0);
    frames(c, 1);
    CHECK(c->mouse.pcDown == 0 && !c->mouse.points);
    evmouse_set_active(1);
    key(c, BTN_LEFT, 0);
    aim(c, at);
    key(c, BTN_RIGHT, 1);
    frames(c, 1);
    close(g_pipe[1]);
    frames(c, 3);
    CHECK(pcDown == 0 && !c->mouse.points);
}

static void panel(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    toFree(c);
    c->cogOpen = 1;
    c->cogTab = COG_TAB_CONTROLS;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    // a press on a cell: the panel's, at once, and its release is nobody's on the picture
    aim(c, cell(c, COG_TAB_CONTROLS, COG_CONTROLS_ROW_CLICK_SOUND, 2, 0));
    CHECK(c->hoverKind == HOVER_COGPANEL && c->mouse.dotOut);
    g_lastSetting = -1;
    key(c, BTN_LEFT, 1);
    CHECK(g_lastSetting == SETTING_CLICK_SOUND && g_lastValue == 0 && pcEvents == 0);
    Vec3 pic = { -1.0f, 0.6f, -2.5f };
    c->cogOpen = 0;
    aim(c, pic);
    CHECK(c->hoverKind == HOVER_SCREEN && pcDown == 0);   // held: still not the PC's
    key(c, BTN_LEFT, 0);
    CHECK(pcEvents == 0);
    // the other buttons and the wheel do nothing on a panel, and the picture beside an open one is not
    // the PC's (the panel is modal)
    c->cogOpen = 1;
    aim(c, cell(c, COG_TAB_CONTROLS, COG_CONTROLS_ROW_CLICK_SOUND, 2, 1));
    g_lastSetting = -1;
    key(c, BTN_RIGHT, 1);
    key(c, BTN_RIGHT, 0);
    put(EV_REL, REL_WHEEL, 3);
    syn();
    frames(c, 1);
    CHECK(g_lastSetting == -1 && pcEvents == 0 && pcScroll == 0);
    // the hold over a panel: nothing to the PC, pinned
    hold(c, 3.0f);
    letMiddle(c);
    CHECK(pcEvents == 0 && !c->mouse.in.free);
    // Mouse switching turned off with the mouse that is free: pinned from the next frame, nothing held
    toFree(c);
    aim(c, cell(c, COG_TAB_CONTROLS, COG_CONTROLS_ROW_MOUSE_SWITCH, 2, 0));
    key(c, BTN_LEFT, 1);
    CHECK(g_lastSetting == SETTING_MOUSE_SWITCH && g_lastValue == 0 && c->mouseSwitch == 0);
    frames(c, 1);
    CHECK(!c->mouse.in.free && !c->mouse.points && !c->mouse.uiDown && pcDown == 0);
    pcEvents = 0;
    key(c, BTN_LEFT, 0);
    CHECK(pcEvents == 0);
    hold(c, 2.0f);
    CHECK(xrMouseRingFrame(c) < 0);
    frames(c, 200);
    letMiddle(c);
    CHECK(!c->mouse.in.free && pcEvents == 2);   // an ordinary middle button
    c->cogOpen = 0;
    c->mouseSwitch = 1;
}

static Vec3 onPanel(XrPosef pose, float w, float h, float u, float v) {
    Vec3 local = { (u - 0.5f) * w, (0.5f - v) * h, 0.0f };
    Vec3 off = quatRotate(pose.orientation, local);
    return (Vec3){ pose.position.x + off.x, pose.position.y + off.y, pose.position.z + off.z };
}

// The keyboard's keys type with it (nothing of it a click on the PC), a press on empty space puts the
// keyboard away, and the bar's buttons press
static void keyboardAndBar(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    toFree(c);
    c->kbOpen = 1;
    c->kbMoved = 0;
    kbPlace(c);
    int keyAt = -1;
    for (int i = 0; i < c->kbKeyCount && keyAt < 0; i++) {
        int code = c->kbCodes[c->kbState][i];
        keyAt = code >= 'a' && code <= 'z' ? i : -1;
    }
    CHECK(keyAt >= 0);
    const float* r = &c->kbKeyRects[keyAt * 4];
    aim(c, onPanel(c->kbPose, c->kbW, c->kbH, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f));
    CHECK(c->hoverKind == HOVER_KBPANEL && c->kbHoverKey == keyAt);
    key(c, BTN_LEFT, 1);
    CHECK((int)g_out[IN_KEY] == c->kbCodes[c->kbState][keyAt] && c->kbKeyDown);
    key(c, BTN_LEFT, 0);
    CHECK(!c->kbKeyDown && pcEvents == 0);
    Vec3 away = { 4.0f, 1.5f, -2.5f };
    aim(c, away);
    key(c, BTN_LEFT, 1);
    key(c, BTN_LEFT, 0);
    CHECK(!c->kbOpen && pcEvents == 0);
    // along the bar's line to the cog's button
    int found = 0;
    for (int i = 0; i < 60 && !found; i++) {
        Vec3 at = { 0.03f * i, -(0.675f + BAR_DROP_FRAC * 2.4f), -2.5f };
        aim(c, at);
        found = c->hoverKind == HOVER_COGBUTTON;
    }
    CHECK(found && c->cogButtonHot && !c->cogOpen);
    key(c, BTN_LEFT, 1);
    CHECK(c->cogOpen && pcEvents == 0);
    key(c, BTN_LEFT, 0);
    c->cogOpen = 0;
}

// The bar's 3D button: the mouse's click turns the 3D on, its left button held opens the menu, a row is
// clicked, and the dashboard coming up in the middle of the press drops it
static void stereoButton(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    toFree(c);
    c->stereoButtonReady = 1;
    c->stereoMode = c->depthModeSet = DEPTH_MODE_MODEL;
    c->stereoSource = STEREO_SOURCE_DEPTH;
    c->stereoLive = 0;
    BarFrame b = barFrame(c);
    Vec3 at;
    float side;
    barSlotPlacement(BAR_SLOT_STEREO, b.width, b.height, &at, &side);
    Vec3 r = quatRotate(b.pose.orientation, at);
    Vec3 button = { b.pose.position.x + r.x, b.pose.position.y + r.y, b.pose.position.z + r.z };
    const int hold = (int)(STEREO_HOLD_NS / FRAME_NS) + 3;
    aim(c, button);
    CHECK(c->hoverKind == HOVER_STEREOBUTTON);
    key(c, BTN_LEFT, 1);
    frames(c, 5);
    CHECK(!c->stereoLive);
    key(c, BTN_LEFT, 0);
    CHECK(c->stereoLive && !c->stereoPickOpen && pcEvents == 0);
    key(c, BTN_LEFT, 1);
    frames(c, hold);
    CHECK(c->stereoPickOpen && c->stereoLive);
    key(c, BTN_LEFT, 0);
    CHECK(c->stereoPickOpen);
    aim(c, onPanel(c->stereoPickPose, c->stereoPickW, c->stereoPickH, 0.5f,
                   (STEREO_PICK_PAD + 1.5f * STEREO_PICK_ROW_H) / STEREO_PICK_TEX_H));
    CHECK(c->hoverKind == HOVER_STEREOPICK && c->stereoPickRow == STEREO_SOURCE_SBS);
    g_lastSetting = -1;
    key(c, BTN_LEFT, 1);
    key(c, BTN_LEFT, 0);
    CHECK(!c->stereoPickOpen && c->stereoLive && c->stereoSource == STEREO_SOURCE_SBS && pcEvents == 0);
    CHECK(g_lastSetting == SETTING_STEREO_SOURCE && g_lastValue == STEREO_SOURCE_SBS);
    // the dashboard up in the middle of it: the pointer is not read, and the press is gone with it
    aim(c, button);
    key(c, BTN_LEFT, 1);
    frames(c, 5);
    CHECK(c->stereoHold.on);
    float out[IN_SLOTS];
    xrUpdateInput(c, 2.5f, 2.4f, 0.0f, 0, 1, 0, 0, out);   // (no session here has the focus)
    CHECK(!c->stereoHold.on);
    frames(c, hold);
    key(c, BTN_LEFT, 0);
    frames(c, 5);
    CHECK(c->stereoLive && !c->stereoPickOpen);
    c->stereoButtonReady = 0;
    c->stereoMode = c->depthModeSet = DEPTH_MODE_OFF;
    c->stereoSource = STEREO_SOURCE_DEPTH;
    c->stereoLive = 0;
}

// Pointer sleep as it ships, with a controller put down (and with none at all): the mouse never sleeps,
// and the first press on anything counts
static void asleep(Scene* s) {
    for (int there = 0; there < 2; there++) {
        XrCtx* c = s->ctx;
        setUp(s);
        c->pointerSleepOn = 1;
        g_hand.there = there;
        c->profileKind[1] = there ? PROFILE_CONTROLLER : PROFILE_NONE;
        frames(c, (int)(POINTER_SLEEP_SEC * 1e9f / FRAME_NS) + 100);
        CHECK(!c->pointerAwake);
        toFree(c);
        Vec3 at = { 0.6f, 0.3375f, -2.5f };
        aim(c, at);
        int away = 0;
        for (int i = 0; i < 300; i++) {
            put(EV_REL, REL_X, i & 1 ? 1 : -1);
            syn();
            frames(c, 1);
            away += !c->mouse.points || !c->pointerAwake || c->hoverKind != HOVER_SCREEN || !c->beamVisible;
        }
        CHECK(away == 0);
        frames(c, (int)(POINTER_SLEEP_SEC * 1e9f / FRAME_NS) + 100);   // and lying still itself
        CHECK(c->mouse.points && c->hoverKind == HOVER_SCREEN);
        key(c, BTN_LEFT, 1);
        CHECK(pcDown == 1u << BUTTON_LEFT);
        key(c, BTN_LEFT, 0);
        c->cogOpen = 1;
        c->cogTab = COG_TAB_CONTROLS;
        c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
        aim(c, cell(c, COG_TAB_CONTROLS, COG_CONTROLS_ROW_CLICK_SOUND, 2, 0));
        frames(c, 300);
        g_lastSetting = -1;
        key(c, BTN_LEFT, 1);
        CHECK(g_lastSetting == SETTING_CLICK_SOUND);
        key(c, BTN_LEFT, 0);
        c->cogOpen = 0;
        c->pointerSleepOn = 0;
        evmouse_pin();
        frames(c, 3);
    }
}

// The dot alone: on the picture as Ray's setting has it, off the picture always, and never a beam
static void dot(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    toFree(c);
    Vec3 away = { 2.2f, 1.0f, -2.5f };
    for (int on = 0; on < 2; on++) {
        c->dotOn = on;
        c->raySetting = on;
        for (int off = 0; off < 2; off++) {
            Vec3 pic = { 0.3f, 0.2f, -2.5f };
            aim(c, off ? away : pic);
            CHECK(shows(s, xrAtlasRect(ATLAS_DOT)) == (on || off));
            CHECK(c->beamStart.x == c->beamEnd.x && c->beamStart.y == c->beamEnd.y && c->beamStart.z == c->beamEnd.z);
        }
    }
}

static void grab(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    toFree(c);
    // a corner: sized
    Vec3 corner = { 1.22f, 0.695f, -2.5f };
    aim(c, corner);
    CHECK(c->hoverKind == HOVER_CORNER);
    float w = c->screenWidth;
    key(c, BTN_LEFT, 1);
    CHECK(c->grabMode == GRAB_RESIZE && c->grabHand == SRC_MOUSE && pcEvents == 0);
    Vec3 further = { 1.6f, 0.9f, -2.5f };
    aim(c, further);
    CHECK(c->screenWidth > w + 0.05f && c->beamVisible);
    key(c, BTN_LEFT, 0);
    frames(c, 1);
    CHECK(c->grabMode == GRAB_NONE && pcEvents == 0);
    // the bar: moved
    setUp(s);
    toFree(c);
    Vec3 bar = { 0.0f, -(0.675f + BAR_DROP_FRAC * 2.4f), -2.5f };
    aim(c, bar);
    CHECK(c->hoverKind == HOVER_BAR);
    XrVector3f from = c->screenPose.position;
    key(c, BTN_LEFT, 1);
    CHECK(c->grabMode == GRAB_MOVE && pcEvents == 0);
    Vec3 left = { -1.0f, bar.y, -2.5f };
    aim(c, left);
    frames(c, 2);
    CHECK(c->screenPose.position.x < from.x - 0.3f);
    // the controller does not take it mid-grab; afterwards it can
    g_hand.there = 1;
    g_hand.trigger = 1.0f;
    frames(c, 5);
    CHECK(c->grabMode == GRAB_MOVE && c->mouse.points);
    key(c, BTN_LEFT, 0);
    frames(c, 2);
    CHECK(c->grabMode == GRAB_NONE && !c->mouse.points && pcEvents == 0);
    CHECK(!c->triggerDown[HAND_RIGHT]);   // that pull was nothing's
    g_hand.trigger = 0.0f;
    frames(c, 2);
    g_hand.trigger = 1.0f;
    frames(c, 1);
    CHECK(c->triggerDown[HAND_RIGHT] && c->triggerEdge[HAND_RIGHT]);
    g_hand.trigger = 0.0f;
    frames(c, 2);
}

// The last one used points: a controller lying still leaves the mouse alone, moved or pressed it has the
// pointer, and the mouse has it back when it is moved
static void lastUsed(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    g_hand.there = 1;
    frames(c, 60);
    toFree(c);
    frames(c, 100);
    CHECK(c->mouse.points && c->hoverKind == HOVER_SCREEN);
    g_hand.trigger = 1.0f;
    frames(c, 1);
    CHECK(!c->mouse.points && c->triggerEdge[HAND_RIGHT]);
    frames(c, 1);
    CHECK(c->triggerDown[HAND_RIGHT]);
    // not while its trigger is held
    put(EV_REL, REL_X, 300);
    syn();
    frames(c, 1);
    CHECK(!c->mouse.points);
    g_hand.trigger = 0.0f;
    frames(c, 120);
    put(EV_REL, REL_X, 300);
    syn();
    frames(c, 1);
    CHECK(c->mouse.points);
    // moved on purpose, with nothing pressed
    frames(c, 100);
    int gave = 0;
    for (int i = 0; i < 40 && !gave; i++) {
        g_hand.pos.x += 0.01f;
        frames(c, 1);
        gave = !c->mouse.points;
    }
    CHECK(gave);
    // a click wakes it and lands on nothing
    frames(c, 120);
    pcEvents = 0;
    key(c, BTN_LEFT, 1);
    CHECK(c->mouse.points && pcEvents == 0);
    key(c, BTN_LEFT, 0);
    key(c, BTN_LEFT, 1);
    CHECK(pcDown == 1u << BUTTON_LEFT);
    key(c, BTN_LEFT, 0);
    // rested for half a minute: the controller's again
    frames(c, 2800);
    CHECK(!c->mouse.points);
    // pinned, the controller is as it ever was
    evmouse_pin();
    frames(c, 60);
    g_hand.trigger = 1.0f;
    frames(c, 1);
    CHECK(c->triggerDown[HAND_RIGHT] && !c->mouse.points);
    g_hand.trigger = 0.0f;
    frames(c, 2);
}

// The pointer is not read any more (the dashboard, the splash): nothing held, the mode kept
static void letGo(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    toFree(c);
    key(c, BTN_LEFT, 1);
    CHECK(pcDown == 1u << BUTTON_LEFT);
    xrMouseOff(c);
    CHECK(pcDown == 0 && !c->triggerDown[SRC_MOUSE] && c->mouse.pcDown == 0);
    key(c, BTN_LEFT, 0);
    frames(c, 2);
    CHECK(pcDown == 0 && c->mouse.in.free);
}

// Native (lane laser-mouse, on 1.3.4): gamepad mode with Look to point on, the controllers the pad: the eyes
// point at nothing (1.3.4's gazePadOnly), and the free mouse still points, on the picture and the bar
static void padModeEyes(Scene* s) {
    XrCtx* c = s->ctx;
    setUp(s);
    c->padMode = 1;
    c->profileKind[HAND_LEFT] = c->profileKind[HAND_RIGHT] = PROFILE_CONTROLLER;
    c->eyeGaze = 1;
    c->gazeEnabled = 1;
    frames(c, 3);
    toFree(c);
    frames(c, 10);
    CHECK(c->mouse.points && c->hoverKind == HOVER_SCREEN && !c->beamGaze);
    key(c, BTN_LEFT, 1);
    CHECK(pcDown == 1u << BUTTON_LEFT);
    key(c, BTN_LEFT, 0);
    CHECK(pcDown == 0);
    c->padMode = 0;
    c->profileKind[HAND_LEFT] = PROFILE_NONE;
    c->profileKind[HAND_RIGHT] = PROFILE_CONTROLLER;
    c->eyeGaze = c->gazeEnabled = 0;
    evmouse_pin();
    frames(c, 1);
}

int main(void) {
    Scene* s = scene_new();
    ringAndSwitch(s);
    picture(s);
    panel(s);
    keyboardAndBar(s);
    stereoButton(s);
    asleep(s);
    dot(s);
    grab(s);
    lastUsed(s);
    letGo(s);
    padModeEyes(s);
    scene_free(s);
    return checksDone("m4_mouse");
}
