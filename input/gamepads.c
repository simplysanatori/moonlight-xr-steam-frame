// Physical gamepads to the host, see gamepads.h. GPLv3.
#include "gamepads.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>

#include "Limelight.h"
#include "rumble.h"

// Moonlight's own test (moonlight-qt gamepad.cpp): exactly these four buttons
#define CHORD_BUTTONS (PLAY_FLAG | BACK_FLAG | LB_FLAG | RB_FLAG)

static void say(Gamepads* g, char level, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
static void say(Gamepads* g, char level, const char* fmt, ...) {
    if (!g->log) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g->log(g->logUser, level, line);
}

int gpIsChord(int buttonFlags) { return buttonFlags == CHORD_BUTTONS; }

uint16_t gpCapsFor(const GpDeviceFacts* f) {
    uint16_t caps = 0;
    if (f->analogTriggers) caps |= LI_CCAP_ANALOG_TRIGGERS;
    if (f->rumble) caps |= LI_CCAP_RUMBLE;
    if (f->triggerRumble) caps |= LI_CCAP_TRIGGER_RUMBLE;
    if (f->touchpads > 0) caps |= LI_CCAP_TOUCHPAD;
    if (f->accel) caps |= LI_CCAP_ACCEL;
    if (f->gyro) caps |= LI_CCAP_GYRO;
    if (f->battery) caps |= LI_CCAP_BATTERY_STATE;
    if (f->led) caps |= LI_CCAP_RGB_LED;
    return caps;
}

int gpBatteryFromPowerLevel(int level, uint8_t* state, uint8_t* percentage) {
    switch (level) {
    case -1: // SDL_JOYSTICK_POWER_UNKNOWN
        *state = LI_BATTERY_STATE_UNKNOWN;
        *percentage = LI_BATTERY_PERCENTAGE_UNKNOWN;
        return 1;
    case 0: // EMPTY
        *state = LI_BATTERY_STATE_DISCHARGING;
        *percentage = 5;
        return 1;
    case 1: // LOW
        *state = LI_BATTERY_STATE_DISCHARGING;
        *percentage = 20;
        return 1;
    case 2: // MEDIUM
        *state = LI_BATTERY_STATE_DISCHARGING;
        *percentage = 50;
        return 1;
    case 3: // FULL
        *state = LI_BATTERY_STATE_DISCHARGING;
        *percentage = 90;
        return 1;
    case 4: // WIRED
        *state = LI_BATTERY_STATE_CHARGING;
        *percentage = LI_BATTERY_PERCENTAGE_UNKNOWN;
        return 1;
    default:
        return 0;
    }
}

// ---- classification ------------------------------------------------------

// SDL's controller_list.h (Valve products), as moonlight-qt 6.2 copies it
static const struct { unsigned product; const char* name; } kSteamPids[] = {
    { 0x1101, "Steam Controller (2015, CHELL)" },
    { 0x1102, "Steam Controller (2015, wired)" },
    { 0x1105, "Steam Controller (2015, Bluetooth)" },
    { 0x1106, "Steam Controller (2015, Bluetooth)" },
    { 0x1142, "Steam Controller (2015, wireless dongle)" },
    { 0x1201, "Steam Controller (HEADCRAB, wired)" },
    { 0x1202, "Steam Controller (HEADCRAB, Bluetooth)" },
    { 0x1205, "Steam Deck built-in controller" },
    { 0x1302, "Steam Controller (Triton, USB)" },
    { 0x1303, "Steam Controller (Triton, Bluetooth LE)" },
    { 0x1304, "Steam Controller (Proteus puck)" },
    { 0x1305, "Steam Controller (Nereid puck)" },
};

const char* gpSteamControllerPidName(unsigned product) {
    for (size_t i = 0; i < sizeof(kSteamPids) / sizeof(kSteamPids[0]); i++)
        if (kSteamPids[i].product == product) return kSteamPids[i].name;
    return NULL;
}

int gpSteamControllerPid(unsigned product) { return gpSteamControllerPidName(product) != NULL; }

int gpIsSteamVirtualGamepad(unsigned vendor, unsigned product) { return vendor == 0x28de && product == 0x11ff; }
// Steam Input's virtual pad of the Frame's own controllers: 28de:11ff, or 28de:11e0 ("Steam Virtual Gamepad",
// what SteamVR's theater makes in gamepad mode, seen on the Frame 2026-12-03)
int gpIsFrameVirtualPadId(unsigned vendor, unsigned product) {
    return vendor == 0x28de && (product == 0x11ff || product == 0x11e0);
}

uint8_t gpControllerType(GpSdlKind kind, unsigned vendor, unsigned product) {
    switch (kind) {
    case GP_SDL_XBOX360:
    case GP_SDL_XBOXONE:
        return LI_CTYPE_XBOX;
    case GP_SDL_PS3:
    case GP_SDL_PS4:
    case GP_SDL_PS5:
        return LI_CTYPE_PS;
    case GP_SDL_SWITCH_PRO:
    case GP_SDL_JOYCON_LEFT:
    case GP_SDL_JOYCON_RIGHT:
    case GP_SDL_JOYCON_PAIR:
        return LI_CTYPE_NINTENDO;
    default:
        return (vendor == 0x28de && gpSteamControllerPid(product)) ? LI_CTYPE_STEAM : LI_CTYPE_UNKNOWN;
    }
}

void gpClassify(GpInfo* info, GpSdlKind kind) {
    info->type = gpControllerType(kind, info->vendor, info->product);
    // Steam Input's virtual copy of a pad (SDL lists it as 28de:11ff)
    info->mirror = gpIsSteamVirtualGamepad(info->vendor, info->product);
}

static int containsNoCase(const char* hay, const char* needle) {
    size_t n = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == n) return 1;
    }
    return 0;
}

static int equalNoCase(const char* a, const char* b) {
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++;
    return *a == 0 && *b == 0;
}

int gpIgnoreReason(const GpInfo* info, const char* ignoreList) {
    if (info->vendor == 0x28de && containsNoCase(info->name, "frame")) return 1;
    if (ignoreList && *ignoreList) {
        char* copy = strdup(ignoreList);
        int hit = 0;
        if (!copy) return 0;
        for (char* save = NULL, *t = strtok_r(copy, ", ", &save); t && !hit; t = strtok_r(NULL, ", ", &save))
            hit = equalNoCase(t, info->guid);
        free(copy);
        return hit ? 2 : 0;
    }
    return 0;
}

int gpIsFrameVirtualPad(const GpInfo* info) {
    return gpIsFrameVirtualPadId(info->vendor, info->product) && containsNoCase(info->name, "frame");
}

int gpIgnoreReasonIn(const GpInfo* info, const char* ignoreList, int flatWindow) {
    int r = gpIgnoreReason(info, ignoreList);
    if (r == 1 && flatWindow && gpIsFrameVirtualPad(info)) {
        GpInfo other = *info;
        snprintf(other.name, sizeof(other.name), "%s", "pad"); // the ignore list's rule alone
        return gpIgnoreReason(&other, ignoreList);
    }
    return r;
}

void gpFrameVirtualPadPrepare(GpInfo* info) {
    info->type = LI_CTYPE_XBOX;
    info->mirror = 0;
    info->alone = 1;
}

const char* gpIgnoreReasonText(int reason) {
    switch (reason) {
    case 1: return "SteamVR's own Frame controller (read by SteamVR, not for the host)";
    case 2: return "its GUID is in MLXR_GAMEPAD_IGNORE";
    default: return "";
    }
}

void gpInit(Gamepads* g, const PadOutSink* sink, const GpHaptics* haptics, GpLog log, void* logUser) {
    memset(g, 0, sizeof(*g));
    pthread_mutex_init(&g->lock, NULL);
    if (sink) g->sink = *sink;
    if (haptics) g->haptics = *haptics;
    g->log = log;
    g->logUser = logUser;
    g->chordEnabled = 1;
    g->frameNumber = -1;
    atomic_init(&g->announcedMask, 0);
    atomic_init(&g->frameRetired, 0);
    atomic_init(&g->lastInputNs, 0);
    atomic_init(&g->lastType, 0);
    g->ready = 1;
}

void gpDestroy(Gamepads* g) {
    if (!g->ready) return;
    g->ready = 0;
    pthread_mutex_destroy(&g->lock);
}

void gpSetExtraSink(Gamepads* g, const GpExtraSink* extra) {
    pthread_mutex_lock(&g->lock);
    memset(&g->extra, 0, sizeof(g->extra));
    if (extra) g->extra = *extra;
    pthread_mutex_unlock(&g->lock);
}

void gpSetDisconnectHook(Gamepads* g, void (*fn)(void*), void* user) {
    pthread_mutex_lock(&g->lock);
    g->disconnect = fn;
    g->disconnectUser = user;
    pthread_mutex_unlock(&g->lock);
}

void gpSetChordEnabled(Gamepads* g, int enabled) {
    pthread_mutex_lock(&g->lock);
    g->chordEnabled = enabled != 0;
    pthread_mutex_unlock(&g->lock);
}

static int64_t monotonicNs(void* user) {
    (void)user;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

void gpSetClock(Gamepads* g, int64_t (*fn)(void*), void* user) {
    pthread_mutex_lock(&g->lock);
    g->clock = fn;
    g->clockUser = user;
    pthread_mutex_unlock(&g->lock);
}

static int64_t nowNs(const Gamepads* g) { return g->clock ? g->clock(g->clockUser) : monotonicNs(NULL); }

// Native, after Moonlight XR's: the pads that are a mouse share the PC's one mouse and its arrow keys, so one
// letting go (or leaving the mode, or unplugged) must not let go what another holds (lock held)
static int pmShared(uint8_t* n, int down) {
    if (down) return (*n)++ == 0;
    return *n == 0 || --*n == 0;
}
static void pmMove(void* u, int dx, int dy) {
    Gamepads* g = u;
    if (g->pmOut.move) g->pmOut.move(g->pmOut.user, dx, dy);
}
static void pmButton(void* u, int button, int down) {
    Gamepads* g = u;
    if (pmShared(&g->pmButtons[button & 7], down) && g->pmOut.button) g->pmOut.button(g->pmOut.user, button, down);
}
static void pmScroll(void* u, int amount) {
    Gamepads* g = u;
    if (g->pmOut.scroll) g->pmOut.scroll(g->pmOut.user, amount);
}
static void pmHScroll(void* u, int amount) {
    Gamepads* g = u;
    if (g->pmOut.hscroll) g->pmOut.hscroll(g->pmOut.user, amount);
}
static void pmKey(void* u, int vk, int down) {
    Gamepads* g = u;
    if (pmShared(&g->pmKeys[vk & 255], down) && g->pmOut.key) g->pmOut.key(g->pmOut.user, vk, down);
}
static void pmKeyboard(void* u) {
    Gamepads* g = u;
    if (g->pmOut.keyboard) g->pmOut.keyboard(g->pmOut.user);
}
static void pmMode(void* u, int on) {
    Gamepads* g = u;
    if (g->pmOut.mode) g->pmOut.mode(g->pmOut.user, on);
}

void gpSetPadMouseSink(Gamepads* g, const PadMouseSink* sink) {
    pthread_mutex_lock(&g->lock);
    memset(&g->pmOut, 0, sizeof(g->pmOut));
    if (sink) g->pmOut = *sink;
    g->pmSink = (PadMouseSink){ pmMove, pmButton, pmScroll, pmHScroll, pmKey, pmKeyboard, pmMode, g };
    pthread_mutex_unlock(&g->lock);
}

// ---- sends (lock held) ---------------------------------------------------

static int live(const Gamepads* g) { return g->active && g->streaming; }

// ---- Native (lane artemis-settings): Artemis's gamepad options -----------------
static atomic_int gRumbleOff, gDeadzone, gFlip;
// Native (lane wave2b-padmouse): pad_mouse_chord, pad_mouse_scroll, pad_arbitration
static atomic_int gPmChord = PAD_MOUSE_CHORD_START_HOLD, gPmScroll = PAD_MOUSE_SCROLL_RIGHT;
static atomic_int gArbMode = PAD_ARB_POINTER;
static atomic_int gScrollRev; // native (lane mouse-160): 1 the trackpads scroll the other way round, 2 the sticks

void gamepadsSetRumbleEnabled(int enabled) { atomic_store(&gRumbleOff, !enabled); }
void gamepadsSetDeadzone(int percent) { atomic_store(&gDeadzone, percent < -20 ? -20 : percent > 20 ? 20 : percent); }
int gamepadsGetDeadzone(void) { return atomic_load(&gDeadzone); }
void gamepadsSetFlipFaceButtons(int flip) { atomic_store(&gFlip, flip != 0); }
void gamepadsSetPadMouse(int chord, int scroll) {
    atomic_store(&gPmChord, padMouseChordClamp(chord));
    atomic_store(&gPmScroll, padMouseScrollClamp(scroll));
}
void gamepadsSetReverseScroll(int trackpads, int sticks) {
    atomic_store(&gScrollRev, (trackpads ? 1 : 0) | (sticks ? 2 : 0));
}
void gamepadsSetArbitration(int mode) { atomic_store(&gArbMode, padArbitrationClamp(mode)); }

static void stickDeadzone(short* x, short* y, int pct) {
    double fx = *x, fy = *y, m = sqrt(fx * fx + fy * fy);
    if (m <= 0.0) return;
    const double full = 32767.0, dz = full * (pct < 0 ? -pct : pct) / 100.0;
    double out;
    if (pct > 0) out = m <= dz ? 0.0 : (m - dz) / (full - dz) * full;  // radial dead zone, rescaled
    else out = dz + (m > full ? full : m) * (full - dz) / full;          // compensation: start past dz
    double k = out / m;
    double nx = fx * k, ny = fy * k;
    *x = (short)(nx > 32767 ? 32767 : nx < -32768 ? -32768 : nx);
    *y = (short)(ny > 32767 ? 32767 : ny < -32768 ? -32768 : ny);
}

void gpApplyStickOptions(PadOutPacket* pk, int deadzonePercent, int flip) {
    if (deadzonePercent) {
        stickDeadzone(&pk->leftStickX, &pk->leftStickY, deadzonePercent);
        stickDeadzone(&pk->rightStickX, &pk->rightStickY, deadzonePercent);
    }
    if (flip) {
        int b = pk->buttonFlags & ~(A_FLAG | B_FLAG | X_FLAG | Y_FLAG);
        if (pk->buttonFlags & A_FLAG) b |= B_FLAG;
        if (pk->buttonFlags & B_FLAG) b |= A_FLAG;
        if (pk->buttonFlags & X_FLAG) b |= Y_FLAG;
        if (pk->buttonFlags & Y_FLAG) b |= X_FLAG;
        pk->buttonFlags = b;
    }
}

static int maskNow(const Gamepads* g) {
    int m = atomic_load(&g->announcedMask);
    if (g->frameNumber >= 0) m |= 1 << g->frameNumber;
    return m & 0xffff;
}

// ---- Native (1.6.0): [vr] pad_trackpad -----------------------------------------
static int trackpadOn(const Gamepads* g, const GpSlot* s) {
    return g->trackpad == PAD_TRACKPAD_MOUSE && (s->info.caps & LI_CCAP_TOUCHPAD);
}

// The touchpad that is the mouse: the right one of a Steam Controller's two (SDL's 1), else the only one
static int trackpadIndex(const GpSlot* s) { return s->info.type == LI_CTYPE_STEAM && s->info.touchpads >= 2 ? 1 : 0; }

// The click the packet carries (TOUCHPAD_FLAG) is that pad's; a Steam Controller's is its left pad's
static void stripClick(const Gamepads* g, const GpSlot* s, PadOutPacket* pk) {
    if (trackpadOn(g, s) && trackpadIndex(s) == 0) pk->buttonFlags &= ~TOUCHPAD_FLAG;
}

static void sendPacket(Gamepads* g, GpSlot* s, const PadOutPacket* packet) {
    PadOutPacket stripped = *packet;
    stripClick(g, s, &stripped);
    const PadOutPacket* pk = &stripped;
    if (g->sink.state) {
        // Native (lane artemis-settings): dead zone and face button flip on what the host gets only
        PadOutPacket o = *pk;
        gpApplyStickOptions(&o, atomic_load(&gDeadzone), atomic_load(&gFlip));
        g->sink.state(g->sink.user, (short)s->number, (short)(uint16_t)maskNow(g), o.buttonFlags,
                      o.leftTrigger, o.rightTrigger, o.leftStickX, o.leftStickY,
                      o.rightStickX, o.rightStickY);
    }
    s->sent = *pk;
    s->haveSent = 1;
    g->states++;
}

static void sendRest(Gamepads* g, GpSlot* s) {
    PadOutPacket rest;
    memset(&rest, 0, sizeof(rest));
    sendPacket(g, s, &rest);
}

static int isRest(const PadOutPacket* pk) {
    PadOutPacket rest;
    memset(&rest, 0, sizeof(rest));
    return memcmp(pk, &rest, sizeof(rest)) == 0;
}

// The pad's battery, once per change, while it is on the host (moonlight-qt
// sends it at arrival and on SDL's battery event)
static void sendBattery(Gamepads* g, GpSlot* s) {
    if (!s->haveBattery || !live(g) || !s->announced || !(s->info.caps & LI_CCAP_BATTERY_STATE)) return;
    if (s->batterySent && s->batteryHost[0] == s->battery[0] && s->batteryHost[1] == s->battery[1]) return;
    s->batteryHost[0] = s->battery[0];
    s->batteryHost[1] = s->battery[1];
    s->batterySent = 1;
    if (g->extra.battery) g->extra.battery(g->extra.user, (uint8_t)s->number, s->battery[0], s->battery[1]);
}

// Motion types are LI_MOTION_TYPE_ACCEL (1) and _GYRO (2); the slot's arrays take 0 and 1
static int motionIndex(int motionType) {
    return motionType == LI_MOTION_TYPE_ACCEL ? 0 : (motionType == LI_MOTION_TYPE_GYRO ? 1 : -1);
}

static int motionTypeOf(int index) { return index ? LI_MOTION_TYPE_GYRO : LI_MOTION_TYPE_ACCEL; }

// A sensor runs only while the pad is on the host and the host asked for it
// (power: moonlight-common-c's own advice)
static void applySensors(Gamepads* g, GpSlot* s) {
    for (int t = 0; t < 2; t++) {
        int want = (live(g) && s->announced) ? s->motionHz[t] : 0;
        if (want == s->sensorHz[t]) continue;
        s->sensorHz[t] = want;
        s->haveMotion[t] = 0;
        if (g->haptics.setSensor) g->haptics.setSensor(g->haptics.user, s->src[0].id, motionTypeOf(t), want);
    }
}

// Fingers the host has down are let go (focus lost, pad or stream gone)
static void cancelTouches(Gamepads* g, GpSlot* s) {
    if (!s->touchDown) return;
    s->touchDown = 0;
    if (g->extra.touch) g->extra.touch(g->extra.user, (uint8_t)s->number, LI_TOUCH_EVENT_CANCEL_ALL, 0, 0, 0, 0);
}

static void announce(Gamepads* g, GpSlot* s) {
    atomic_fetch_or(&g->announcedMask, 1 << s->number);
    if (g->sink.arrival) {
        g->sink.arrival(g->sink.user, (uint8_t)s->number, (uint16_t)maskNow(g), s->info.type,
                        s->info.buttons, s->info.caps);
    }
    s->announced = 1;
    s->haveSent = 0;
    s->latched = gpIsChord(s->cur.buttonFlags); // a chord held while arriving is not a command
    g->arrivals++;
    // The first state whatever it is, as pad_out does
    if (s->latched) sendRest(g, s);
    else sendPacket(g, s, &s->cur);
    s->batterySent = 0;
    sendBattery(g, s);
}

// The host loses the pad: a last packet at rest with the mask that no longer
// has it
static void unannounce(Gamepads* g, GpSlot* s) {
    if (!s->announced) return;
    atomic_fetch_and(&g->announcedMask, ~(1 << s->number));
    padMouseRelease(&s->pm, &g->pmSink); // nothing stays pressed on the host
    trackpadRelease(&s->tp, &g->pmSink);
    sendRest(g, s);
    cancelTouches(g, s);
    s->announced = 0;
    s->haveSent = 0;
    s->latched = 0;
    s->batterySent = 0;
    g->removals++;
}

static void rumbleSlot(Gamepads* g, GpSlot* s, uint16_t low, uint16_t high) {
    if (!g->haptics.rumble) return;
    for (int k = 0; k < 1 + s->hasMirror; k++) g->haptics.rumble(g->haptics.user, s->src[k].id, low, high);
}

static void rumbleTriggersSlot(Gamepads* g, GpSlot* s, uint16_t left, uint16_t right) {
    if (!g->haptics.rumbleTriggers) return;
    for (int k = 0; k < 1 + s->hasMirror; k++) g->haptics.rumbleTriggers(g->haptics.user, s->src[k].id, left, right);
}

static void stopRumble(Gamepads* g, GpSlot* s) {
    rumbleSlot(g, s, 0, 0);
    if (s->info.caps & LI_CCAP_TRIGGER_RUMBLE) rumbleTriggersSlot(g, s, 0, 0);
}

// The slot a source id feeds, and which of its sources it is
static GpSlot* find(Gamepads* g, int id, int* which) {
    for (int i = 0; i < GP_MAX; i++) {
        GpSlot* s = &g->slot[i];
        if (!s->used) continue;
        for (int k = 0; k < 1 + s->hasMirror; k++)
            if (s->src[k].id == id) {
                if (which) *which = k;
                return s;
            }
    }
    return NULL;
}

static int stickMag(short x, short y) { return abs(x) + abs(y); }

// A pad that is being used: a button, a trigger past its dead zone or a stick
// out of its own
static int inUse(const PadOutPacket* pk) {
    return pk->buttonFlags != 0 || pk->leftTrigger > 12 || pk->rightTrigger > 12
        || stickMag(pk->leftStickX, pk->leftStickY) > 8000 || stickMag(pk->rightStickX, pk->rightStickY) > 8000;
}

// What the host sees of a pad with a Steam Input copy. Steam either leaves the
// real device alone (then the copy only echoes it, remapped and a little off:
// the real pad is the truth) or takes it over (the real pad goes silent and
// the copy carries the input). So: the real pad while it is in use, else the
// copy while that is, else the real pad at rest.
static void merge(GpSlot* s) {
    if (s->hasMirror && !inUse(&s->src[0].pk) && inUse(&s->src[1].pk)) s->cur = s->src[1].pk;
    else s->cur = s->src[0].pk;
}

static int lowestFree(const Gamepads* g) {
    int taken = g->frameNumber >= 0 ? 1 << g->frameNumber : 0;
    for (int i = 0; i < GP_MAX; i++)
        if (g->slot[i].used) taken |= 1 << g->slot[i].number;
    for (int n = 0; n < GP_MAX; n++)
        if (!(taken & (1 << n))) return n;
    return -1;
}

// ---- the source's side ----------------------------------------------------

int gpAdd(Gamepads* g, int id, const GpInfo* info) {
    pthread_mutex_lock(&g->lock);
    int result = -1;
    GpSlot* have = find(g, id, NULL);
    if (have) { // SDL can report the same pad twice in rare cases
        result = have->number;
        say(g, 'W', "gamepad: duplicate add for id %d (%s), ignored", id, info->name);
        goto done;
    }
    GpSlot* own = NULL; // the slot this pad left: it dropped out and its copy stayed
    if (info->serial[0]) {
        for (int i = 0; i < GP_MAX; i++) {
            GpSlot* o = &g->slot[i];
            if (o->used && !strcmp(o->info.serial, info->serial) && o->info.vendor == info->vendor
                && o->info.product == info->product) {
                if (o->virtualOnly && !info->mirror) {
                    own = o;
                    continue;
                }
                say(g, 'I', "gamepad: %s (guid %s, serial %s) is the same pad as #%d (%s), skipped",
                    info->name, info->guid, info->serial, o->number, o->info.name);
                goto done;
            }
        }
    }
    // Steam Input's virtual copy and the pad it copies are one pad to the host,
    // whichever SDL lists first (a pad of its own, the Frame's in the flat window, is neither)
    for (int i = 0; i < GP_MAX && !info->alone; i++) {
        GpSlot* o = &g->slot[i];
        if (!o->used || o->hasMirror || o->info.alone || (own && o != own)) continue;
        if (info->mirror && !o->virtualOnly) {
            o->src[1] = (GpSource){ id, {0} };
            o->hasMirror = 1;
            merge(o);
            say(g, 'I', "gamepad: %s (guid %s) is Steam Input's copy of #%d (%s), merged into it", info->name,
                info->guid, o->number, o->info.name);
            result = o->number;
            goto done;
        }
        if (!info->mirror && o->virtualOnly) {
            // The real pad turns up after its copy: the pad takes the lead, the copy follows
            o->src[1] = o->src[0];
            o->src[0] = (GpSource){ id, {0} };
            o->hasMirror = 1;
            o->virtualOnly = 0;
            if (!o->announced) o->info = *info; // else the host keeps what it was told
            memcpy(o->info.serial, info->serial, sizeof(o->info.serial)); // but the slot knows the pad again by these
            o->info.vendor = info->vendor;
            o->info.product = info->product;
            memset(o->sensorHz, 0, sizeof(o->sensorHz)); // the copy has none: the ones asked for start on the pad
            applySensors(g, o);
            merge(o);
            say(g, 'I', "gamepad: %s (guid %s) is the real pad of #%d, whose Steam Input copy is merged into it",
                info->name, info->guid, o->number);
            result = o->number;
            goto done;
        }
    }
    int n = lowestFree(g);
    if (n < 0) {
        say(g, 'W', "gamepad: %s ignored, all %d numbers are taken", info->name, GP_MAX);
        goto done;
    }
    GpSlot* s = NULL;
    for (int i = 0; i < GP_MAX && !s; i++)
        if (!g->slot[i].used) s = &g->slot[i];
    memset(s, 0, sizeof(*s));
    padMouseInit(&s->pm);
    s->used = 1;
    s->src[0].id = id;
    s->virtualOnly = info->mirror != 0;
    s->number = n;
    s->info = *info;
    say(g, 'I', "gamepad #%d arrived: %s (VID/PID %04x/%04x, guid %s, type %u, caps 0x%x, buttons 0x%x, serial '%s'), mapping: %s",
        n, info->name, info->vendor, info->product, info->guid, info->type, info->caps, info->buttons,
        info->serial, info->mapping[0] ? info->mapping : "none");
    if (live(g)) announce(g, s);
    result = n;
done:
    pthread_mutex_unlock(&g->lock);
    return result;
}

// A physical pad is being used: remember when and what it is, and (unless both pads
// are wanted) retire gamepad mode's pad, which the pad bridge then takes out (lock held)
static void noteInput(Gamepads* g, GpSlot* s, int64_t now) {
    s->liveNs = now ? now : 1;
    atomic_store(&g->lastInputNs, now ? now : 1);
    atomic_store(&g->lastType, (int)s->info.type + 1);
    if (atomic_load(&gArbMode) != PAD_ARB_ALSO_GAMEPAD && g->frameNumber >= 0
        && !atomic_load(&g->frameRetired)) {
        atomic_store(&g->frameRetired, 1);
        say(g, 'I', "gamepad #%d is in use: gamepad mode's pad #%d is taken off the host (pad_arbitration)",
            s->number, g->frameNumber);
    }
}

// The slot's merged state changed or may have, or (tick) time passed: send it, or handle the
// chord. The mouse emulation sees the pad first and may turn what the host gets into rest.
static void push(Gamepads* g, GpSlot* s, void (**fire)(void*), void** fireUser, int tick) {
    const PadOutPacket* pk = &s->cur;
    if (trackpadOn(g, s) && trackpadIndex(s) == 0)
        trackpadClick(&s->tp, pk->buttonFlags & TOUCHPAD_FLAG, live(g) && s->announced, nowNs(g), &g->pmSink);
    if (!live(g) && s->pm.waiting && !tick) {
        PadMouseIn in = { pk->buttonFlags, 0, 0, 0, 0 };
        padMouseStep(&s->pm, &in, 1, nowNs(g), &g->pmSink); // Y alone, for Flat's keyboard
    }
    if (!live(g) || !s->announced) return;
    int64_t now = nowNs(g);
    // The Frame's own pad (flat window) is not a physical pad in use: VR's gamepad mode and its arbitration ignore it
    if (!tick && inUse(pk) && !s->info.alone) noteInput(g, s, now);
    PadMouseIn padIn = { pk->buttonFlags, pk->leftStickX, pk->leftStickY, pk->rightStickX, pk->rightStickY };
    padMouseConfigure(&s->pm, atomic_load(&gPmChord), atomic_load(&gPmScroll));
    s->pm.scrollRev = (atomic_load(&gScrollRev) & 2) != 0;
    int wasMouse = s->pm.on;
    PadMouseOut mo = padMouseStep(&s->pm, &padIn, 1, now, &g->pmSink);
    if (s->pm.on != wasMouse)
        say(g, 'I', "gamepad #%d: mouse emulation %s", s->number, s->pm.on ? "on" : "off");
    PadOutPacket eff = *pk;
    if (mo.neutral) memset(&eff, 0, sizeof(eff));
    else eff.buttonFlags &= ~mo.strip;
    stripClick(g, s, &eff);
    if (s->latched) {
        // Let go of all four to arm it again; until then the host sees rest
        if (!(pk->buttonFlags & CHORD_BUTTONS)) s->latched = 0;
    } else if (g->chordEnabled && gpIsChord(pk->buttonFlags)) {
        s->latched = 1;
        g->chords++;
        if (!s->haveSent || !isRest(&s->sent)) sendRest(g, s);
        say(g, 'I', "gamepad #%d: Disconnected: Start+Select+L1+R1 (disconnect your session)", s->number);
        *fire = g->disconnect;
        *fireUser = g->disconnectUser;
    } else if (!s->haveSent || memcmp(&eff, &s->sent, sizeof(eff)) != 0) {
        sendPacket(g, s, &eff);
    } else if (!tick) {
        g->drops++;
    }
}

void gpRemove(Gamepads* g, int id) {
    void (*fire)(void*) = NULL;
    void* fireUser = NULL;
    pthread_mutex_lock(&g->lock);
    int which = 0;
    GpSlot* s = find(g, id, &which);
    if (s && s->hasMirror) {
        // One of the two went: the other is the pad now
        say(g, 'I', "gamepad #%d: %s gone, %s stays", s->number, s->info.name, which == 0 ? "its Steam Input copy" : "the real pad");
        if (which == 0) {
            // The real pad took its sensors, touchpad and battery with it
            cancelTouches(g, s);
            trackpadRelease(&s->tp, &g->pmSink);
            s->tp.clickDown = 0;
            // and may be back (its serial stays, for gpAdd to know it), when the host doesn't ask for its sensors again
            memset(s->sensorHz, 0, sizeof(s->sensorHz));
            memset(s->haveMotion, 0, sizeof(s->haveMotion));
            s->haveBattery = 0;
            s->src[0] = s->src[1];
            s->virtualOnly = 1;
        }
        s->hasMirror = 0;
        memset(&s->src[1], 0, sizeof(s->src[1]));
        merge(s);
        push(g, s, &fire, &fireUser, 0);
    } else if (s) {
        say(g, 'I', "gamepad #%d gone: %s", s->number, s->info.name);
        unannounce(g, s);
        applySensors(g, s); // announced is 0: off, while the device can still be told
        s->used = 0;
        int left = 0;
        for (int i = 0; i < GP_MAX; i++) left |= g->slot[i].used;
        if (!left) atomic_store(&g->lastInputNs, 0); // no pad in use any more
    }
    pthread_mutex_unlock(&g->lock);
    if (fire) fire(fireUser);
}

void gpState(Gamepads* g, int id, const PadOutPacket* pk) {
    void (*fire)(void*) = NULL;
    void* fireUser = NULL;
    pthread_mutex_lock(&g->lock);
    int which = 0;
    GpSlot* s = find(g, id, &which);
    if (s) {
        s->src[which].pk = *pk;
        merge(s);
        push(g, s, &fire, &fireUser, 0);
    }
    pthread_mutex_unlock(&g->lock);
    if (fire) fire(fireUser); // outside the lock: it takes the launcher's
}

// ---- the app's side -------------------------------------------------------

// wanted or menuHold may have changed (lock held)
static void applyActive(Gamepads* g) {
    int active = g->wanted && !g->menuHold;
    int wait = g->wanted && g->menuHold == GP_HOLD_KEYBOARD; // the pads that are mice are again after it
    if (g->active != active) {
        g->active = active;
        if (g->streaming) {
            for (int i = 0; i < GP_MAX; i++) {
                GpSlot* s = &g->slot[i];
                if (!s->used) continue;
                if (active) {
                    s->pm.waiting = 0;
                    if (!s->announced) announce(g, s);
                    else if (!s->pm.on && !s->latched && memcmp(&s->cur, &s->sent, sizeof(s->cur)) != 0) sendPacket(g, s, &s->cur);
                } else if (s->announced) {
                    // Focus lost: nothing stays pressed or rumbling on the host
                    if (wait && s->pm.on) padMousePause(&s->pm, s->cur.buttonFlags, &g->pmSink);
                    else padMouseRelease(&s->pm, &g->pmSink);
                    trackpadRelease(&s->tp, &g->pmSink);
                    if (!s->haveSent || !isRest(&s->sent)) sendRest(g, s);
                    stopRumble(g, s);
                    cancelTouches(g, s);
                }
                applySensors(g, s);
            }
        }
    }
    // Nothing to be a mouse again after: the focus went, or a menu took the keyboard's place
    for (int i = 0; i < GP_MAX && !active && !wait; i++)
        if (g->slot[i].used && g->slot[i].pm.waiting) padMouseRelease(&g->slot[i].pm, &g->pmSink);
}

void gpSetActive(Gamepads* g, int active) {
    pthread_mutex_lock(&g->lock);
    g->wanted = active != 0;
    applyActive(g);
    pthread_mutex_unlock(&g->lock);
}

void gpSetMenuHold(Gamepads* g, int hold) {
    pthread_mutex_lock(&g->lock);
    g->menuHold = hold;
    applyActive(g);
    pthread_mutex_unlock(&g->lock);
}

void gpStreamStart(Gamepads* g) {
    pthread_mutex_lock(&g->lock);
    g->streaming = 1;
    atomic_store(&g->announcedMask, 0);
    atomic_store(&g->frameRetired, 0);
    atomic_store(&g->lastInputNs, 0);
    for (int i = 0; i < GP_MAX; i++) {
        GpSlot* s = &g->slot[i];
        padMouseRelease(&s->pm, &g->pmSink);
        trackpadRelease(&s->tp, &g->pmSink);
        s->announced = s->haveSent = s->latched = 0;
        // A new host asks for its sensors again
        memset(s->motionHz, 0, sizeof(s->motionHz));
        s->touchDown = 0;
        s->batterySent = 0;
        if (s->used) applySensors(g, s);
    }
    if (g->active)
        for (int i = 0; i < GP_MAX; i++)
            if (g->slot[i].used) announce(g, &g->slot[i]);
    pthread_mutex_unlock(&g->lock);
}

void gpStreamStop(Gamepads* g) {
    pthread_mutex_lock(&g->lock);
    if (g->streaming) {
        for (int i = 0; i < GP_MAX; i++) {
            GpSlot* s = &g->slot[i];
            if (!s->used) continue;
            if (s->announced) stopRumble(g, s);
            unannounce(g, s);
            memset(s->motionHz, 0, sizeof(s->motionHz));
            applySensors(g, s);
        }
        g->streaming = 0;
    }
    atomic_store(&g->frameRetired, 0);
    atomic_store(&g->lastInputNs, 0);
    pthread_mutex_unlock(&g->lock);
}

int gpClaimFramePad(Gamepads* g) {
    pthread_mutex_lock(&g->lock);
    if (g->frameNumber < 0) {
        int n = lowestFree(g);
        g->frameNumber = n < 0 ? 0 : n;
        say(g, 'I', "gamepad: gamepad mode's pad takes controller #%d", g->frameNumber);
    }
    int n = g->frameNumber;
    pthread_mutex_unlock(&g->lock);
    return n;
}

void gpReleaseFramePad(Gamepads* g) {
    pthread_mutex_lock(&g->lock);
    g->frameNumber = -1;
    pthread_mutex_unlock(&g->lock);
}

int gpAnnouncedMask(const Gamepads* g) { return atomic_load(&g->announcedMask) & 0xffff; }

int gpRumble(Gamepads* g, unsigned short number, unsigned short low, unsigned short high) {
    int mine = 0;
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++) {
        GpSlot* s = &g->slot[i];
        if (!s->used || s->number != number) continue;
        mine = 1;
        if (live(g) || (low == 0 && high == 0)) rumbleSlot(g, s, low, high);
        break;
    }
    pthread_mutex_unlock(&g->lock);
    return mine;
}

int gpRumbleTriggers(Gamepads* g, unsigned short number, unsigned short left, unsigned short right) {
    int mine = 0;
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++) {
        GpSlot* s = &g->slot[i];
        if (!s->used || s->number != number) continue;
        mine = 1;
        if (live(g) || (left == 0 && right == 0)) rumbleTriggersSlot(g, s, left, right);
        break;
    }
    pthread_mutex_unlock(&g->lock);
    return mine;
}

int gpMotionState(Gamepads* g, unsigned short number, unsigned char motionType, unsigned short rateHz) {
    int mine = 0;
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++) {
        GpSlot* s = &g->slot[i];
        if (!s->used || s->number != number) continue;
        mine = 1;
        int t = motionIndex(motionType);
        if (t < 0 || !(s->info.caps & (t ? LI_CCAP_GYRO : LI_CCAP_ACCEL))) {
            say(g, 'I', "gamepad #%d: the host asked for motion type %u at %u Hz, which this pad does not have, ignored",
                s->number, (unsigned)motionType, (unsigned)rateHz);
            break;
        }
        say(g, 'I', "gamepad #%d: the host %s the %s at %u Hz", s->number, rateHz ? "asks for" : "stops",
            t ? "gyroscope" : "accelerometer", (unsigned)rateHz);
        s->motionHz[t] = rateHz;
        applySensors(g, s);
        break;
    }
    pthread_mutex_unlock(&g->lock);
    return mine;
}

int gpSetLed(Gamepads* g, unsigned short number, uint8_t red, uint8_t green, uint8_t blue) {
    int mine = 0;
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++) {
        GpSlot* s = &g->slot[i];
        if (!s->used || s->number != number) continue;
        mine = 1;
        if (live(g) && s->announced && (s->info.caps & LI_CCAP_RGB_LED) && g->haptics.setLed)
            g->haptics.setLed(g->haptics.user, s->src[0].id, red, green, blue);
        break;
    }
    pthread_mutex_unlock(&g->lock);
    return mine;
}

// SDL's gyroscope is rad/s, Moonlight's deg/s (moonlight-qt's constant)
#define RAD_TO_DEG 57.2957795f

void gpMotion(Gamepads* g, int id, int motionType, float x, float y, float z, uint32_t timestampMs) {
    pthread_mutex_lock(&g->lock);
    int which = 0;
    GpSlot* s = find(g, id, &which);
    int t = motionIndex(motionType);
    // Only the real pad has sensors: its Steam Input copy has none
    if (s && which == 0 && t >= 0 && live(g) && s->announced && s->sensorHz[t] > 0) {
        uint32_t period = 1000u / (uint32_t)s->sensorHz[t];
        if (period == 0) period = 1;
        const float v[3] = { x, y, z };
        int due = !s->haveMotion[t] || (int32_t)(timestampMs - (s->motionMs[t] + period)) >= 0;
        if (due && !(s->haveMotion[t] && memcmp(v, s->lastMotion[t], sizeof(v)) == 0)) {
            memcpy(s->lastMotion[t], v, sizeof(v));
            s->motionMs[t] = timestampMs;
            s->haveMotion[t] = 1;
            if (t == 1) {
                int64_t at = nowNs(g);
                s->gyroNs = at ? at : 1;
            }
            float k = t ? RAD_TO_DEG : 1.0f;
            if (g->extra.motion)
                g->extra.motion(g->extra.user, (uint8_t)s->number, (uint8_t)motionType, x * k, y * k, z * k);
            g->motions++;
        } else {
            g->motionsDropped++;
        }
    }
    pthread_mutex_unlock(&g->lock);
}

void gpBattery(Gamepads* g, int id, uint8_t state, uint8_t percentage) {
    pthread_mutex_lock(&g->lock);
    int which = 0;
    GpSlot* s = find(g, id, &which);
    if (s && which == 0) {
        s->haveBattery = 1;
        s->battery[0] = state;
        s->battery[1] = percentage;
        sendBattery(g, s);
    }
    pthread_mutex_unlock(&g->lock);
}

static int trackpadEvent(int eventType) {
    switch (eventType) {
    case LI_TOUCH_EVENT_DOWN: return TRACKPAD_DOWN;
    case LI_TOUCH_EVENT_MOVE: return TRACKPAD_MOVE;
    case LI_TOUCH_EVENT_UP: return TRACKPAD_UP;
    default: return TRACKPAD_CANCEL;
    }
}

void gpTouchOn(Gamepads* g, int id, int touchpad, int eventType, uint32_t finger, float x, float y,
               float pressure) {
    pthread_mutex_lock(&g->lock);
    int which = 0;
    GpSlot* s = find(g, id, &which);
    if (s && which == 0 && live(g) && s->announced && (s->info.caps & LI_CCAP_TOUCHPAD)) {
        int mouse = trackpadOn(g, s) && touchpad == trackpadIndex(s);
        if (mouse || touchpad == 0) {
            if (eventType == LI_TOUCH_EVENT_UP || eventType == LI_TOUCH_EVENT_CANCEL) {
                s->touching = 0;
            } else {
                s->touching = 1;
                s->touchX = x;
                s->touchY = y;
            }
        }
        if (mouse) {
            s->tp.scrollRev = atomic_load(&gScrollRev) & 1;
            // A Steam Controller's pads are square, a PlayStation pad's about twice as wide as high
            trackpadTouch(&s->tp, finger, trackpadEvent(eventType), x, y, s->info.type == LI_CTYPE_STEAM ? 1.0f : 0.5f,
                          nowNs(g), &g->pmSink);
        } else if (touchpad == 0) { // the one the host is told of
            int known = eventType == LI_TOUCH_EVENT_DOWN || finger >= 32 || (s->touchDown & 1u << finger);
            if (finger < 32) {
                if (eventType == LI_TOUCH_EVENT_DOWN) s->touchDown |= 1u << finger;
                else if (eventType == LI_TOUCH_EVENT_UP || eventType == LI_TOUCH_EVENT_CANCEL)
                    s->touchDown &= ~(1u << finger);
            }
            // A finger that went down while the pad wasn't the host's, or was cancelled, stays unheard until it is lifted
            if (known && g->extra.touch)
                g->extra.touch(g->extra.user, (uint8_t)s->number, (uint8_t)eventType, finger, x, y, pressure);
        }
    }
    pthread_mutex_unlock(&g->lock);
}

void gpTouch(Gamepads* g, int id, int eventType, uint32_t finger, float x, float y, float pressure) {
    gpTouchOn(g, id, 0, eventType, finger, x, y, pressure);
}

void gpTrackpadClick(Gamepads* g, int id, int down) {
    pthread_mutex_lock(&g->lock);
    int which = 0;
    GpSlot* s = find(g, id, &which);
    // The 2026 Steam Controller's product ids (kSteamPids): the raw button is its driver's
    if (s && which == 0 && trackpadOn(g, s) && trackpadIndex(s) == 1 && s->info.vendor == 0x28de
        && s->info.product >= 0x1302 && s->info.product <= 0x1305)
        trackpadClick(&s->tp, down, live(g) && s->announced, nowNs(g), &g->pmSink);
    pthread_mutex_unlock(&g->lock);
}

void gpTouchesLetGo(Gamepads* g, int id) {
    pthread_mutex_lock(&g->lock);
    int which = 0;
    GpSlot* s = find(g, id, &which);
    if (s && which == 0) {
        cancelTouches(g, s);
        trackpadRelease(&s->tp, &g->pmSink);
        s->tp.clickDown = 0;
        s->touching = 0;
    }
    pthread_mutex_unlock(&g->lock);
}

void gpTrackpadLetGo(Gamepads* g) {
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++)
        if (g->slot[i].used) trackpadRelease(&g->slot[i].tp, &g->pmSink);
    pthread_mutex_unlock(&g->lock);
}

void gpSetTrackpad(Gamepads* g, int mode) {
    mode = mode == PAD_TRACKPAD_MOUSE ? PAD_TRACKPAD_MOUSE : PAD_TRACKPAD_GAMEPAD;
    pthread_mutex_lock(&g->lock);
    if (g->trackpad != mode) {
        g->trackpad = mode;
        for (int i = 0; i < GP_MAX; i++) {
            GpSlot* s = &g->slot[i];
            if (!s->used) continue;
            trackpadRelease(&s->tp, &g->pmSink);
            s->tp.clickDown = (s->cur.buttonFlags & TOUCHPAD_FLAG) != 0; // a click already down presses nothing
            cancelTouches(g, s);
            // The host gets the pad's click, or loses it
            if (live(g) && s->announced && !s->latched && !s->pm.on) {
                PadOutPacket pk = s->cur;
                stripClick(g, s, &pk);
                if (!s->haveSent || memcmp(&pk, &s->sent, sizeof(pk)) != 0) sendPacket(g, s, &pk);
            }
        }
    }
    pthread_mutex_unlock(&g->lock);
}

// ---- mouse emulation ticks ---------------------------------------------------

int gpWantsTick(Gamepads* g) {
    int want = 0;
    pthread_mutex_lock(&g->lock);
    if (live(g))
        for (int i = 0; i < GP_MAX && !want; i++)
            want = g->slot[i].used && g->slot[i].announced
                && (padMouseWantsTick(&g->slot[i].pm) || trackpadWantsTick(&g->slot[i].tp));
    pthread_mutex_unlock(&g->lock);
    return want;
}

int gpWaitMs(int open, int ticking, int windowPumps, int steamControllers) {
    if (ticking) return PADMOUSE_TICK_MS;
    if (open <= 0) return GP_NO_PAD_MS;
    return windowPumps ? 4 : steamControllers ? 20 : 250;
}

void gpTick(Gamepads* g) {
    void (*fire)(void*) = NULL;
    void* fireUser = NULL;
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++) {
        GpSlot* s = &g->slot[i];
        if (s->used && s->announced && padMouseWantsTick(&s->pm)) push(g, s, &fire, &fireUser, 1);
        if (s->used && s->announced && live(g)) trackpadTick(&s->tp, nowNs(g), &g->pmSink);
    }
    pthread_mutex_unlock(&g->lock);
    if (fire) fire(fireUser);
}

int gpIsPadMouse(Gamepads* g, int number) {
    int on = 0;
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++)
        if (g->slot[i].used && g->slot[i].number == number) on = g->slot[i].pm.on;
    pthread_mutex_unlock(&g->lock);
    return on;
}

// ---- pad arbitration ----------------------------------------------------------

int gpFramePadAllowed(Gamepads* g, int wanted) {
    if (!wanted) {
        atomic_store(&g->frameRetired, 0); // gamepad mode off and on again is asking for the pad back
        return 0;
    }
    if (atomic_load(&gArbMode) == PAD_ARB_ALSO_GAMEPAD) return 1;
    return !atomic_load(&g->frameRetired);
}

int gpPhysicalActive(Gamepads* g) {
    int64_t last = atomic_load(&g->lastInputNs);
    return last != 0 && nowNs(g) - last < GP_ARB_IDLE_NS;
}

int gpFrameControllersAsleep(Gamepads* g) {
    return atomic_load(&gArbMode) == PAD_ARB_SLEEP && gpPhysicalActive(g);
}

// ---- glyphs --------------------------------------------------------------------

GpGlyphSet gpGlyphSetForType(int ctype) {
    switch (ctype) {
    case LI_CTYPE_PS: return GP_GLYPH_PLAYSTATION;
    case LI_CTYPE_NINTENDO: return GP_GLYPH_NINTENDO;
    case LI_CTYPE_STEAM: return GP_GLYPH_STEAM;
    default: return GP_GLYPH_XBOX;
    }
}

const char* gpGlyphSetName(GpGlyphSet set) {
    switch (set) {
    case GP_GLYPH_PLAYSTATION: return "PlayStation";
    case GP_GLYPH_NINTENDO: return "Nintendo";
    case GP_GLYPH_STEAM: return "Steam";
    default: return "Xbox";
    }
}

const char* gpFaceLabel(GpGlyphSet set, GpFaceButton hostButton, int flipped) {
    // By position: bottom, right, left, top (Moonlight's A, B, X, Y are positional)
    static const char* const LABELS[4][4] = {
        { "A", "B", "X", "Y" },                      // Xbox
        { "Cross", "Circle", "Square", "Triangle" }, // PlayStation
        { "B", "A", "Y", "X" },                      // Nintendo
        { "A", "B", "X", "Y" },                      // Steam
    };
    int pos = (int)hostButton;
    if (pos < 0 || pos > 3) pos = 0;
    if (flipped) pos ^= 1; // A<->B and X<->Y
    int row = (int)set;
    if (row < 0 || row > 3) row = 0;
    return LABELS[row][pos];
}

GpGlyphSet gpGlyphSetInUse(const Gamepads* g) {
    int t = atomic_load(&g->lastType);
    return t > 0 ? gpGlyphSetForType(t - 1) : GP_GLYPH_XBOX;
}

void gpLiveState(Gamepads* g, PadLive* out) {
    memset(out, 0, sizeof(*out));
    int type = atomic_load(&g->lastType);
    pthread_mutex_lock(&g->lock);
    const GpSlot* best = NULL;
    for (int i = 0; i < GP_MAX; i++) {
        const GpSlot* s = &g->slot[i];
        if (s->used && s->liveNs != 0 && (!best || s->liveNs > best->liveNs)) best = s;
    }
    if (best) {
        int64_t now = nowNs(g);
        type = (int)best->info.type + 1;
        out->buttons = best->cur.buttonFlags;
        out->lt = best->cur.leftTrigger;
        out->rt = best->cur.rightTrigger;
        out->lx = best->cur.leftStickX;
        out->ly = best->cur.leftStickY;
        out->rx = best->cur.rightStickX;
        out->ry = best->cur.rightStickY;
        out->touching = best->touching;
        out->touchX = best->touchX;
        out->touchY = best->touchY;
        out->gyro = best->gyroNs != 0 && now - best->gyroNs < PADLIVE_MOTION_NS;
        out->ageNs = inUse(&best->cur) ? 0 : now - best->liveNs;
    }
    pthread_mutex_unlock(&g->lock);
    int ctype = type > 0 ? type - 1 : LI_CTYPE_UNKNOWN;
    out->style = padStyleFor((int)gpGlyphSetForType(ctype), ctype != LI_CTYPE_UNKNOWN);
    out->present = gpPhysicalActive(g);
}

int gpButtonsHeld(Gamepads* g) {
    int held = 0;
    pthread_mutex_lock(&g->lock);
    for (int i = 0; i < GP_MAX; i++)
        if (g->slot[i].used) held |= g->slot[i].cur.buttonFlags;
    pthread_mutex_unlock(&g->lock);
    return held;
}

// ---- the one instance -------------------------------------------------------

static Gamepads gGlobal;

Gamepads* gamepadsGlobal(void) { return &gGlobal; }

static PadMouseSink gPmSink; // set before gamepadsInit (the app wires it at start up)
static atomic_int gPadTrackpad; // native (1.6.0): the same, for pad_trackpad

void gamepadsInit(const PadOutSink* sink, const GpHaptics* haptics, GpLog log, void* logUser) {
    gpInit(&gGlobal, sink, haptics, log, logUser);
    gpSetPadMouseSink(&gGlobal, &gPmSink);
    gpSetTrackpad(&gGlobal, atomic_load(&gPadTrackpad));
}

int gamepadsReady(void) { return gGlobal.ready; }

void gamepadsSetDisconnectHook(void (*fn)(void*), void* user) {
    if (gGlobal.ready) gpSetDisconnectHook(&gGlobal, fn, user);
}

void gamepadsSetActive(int active) {
    if (gGlobal.ready) gpSetActive(&gGlobal, active);
}

void gamepadsSetMenuHold(int hold) {
    if (gGlobal.ready) gpSetMenuHold(&gGlobal, hold);
}

void gamepadsStreamStart(void) {
    if (gGlobal.ready) gpStreamStart(&gGlobal);
}

void gamepadsStreamStop(void) {
    if (gGlobal.ready) gpStreamStop(&gGlobal);
}

int gamepadsClaimFramePad(void) {
    return gGlobal.ready ? gpClaimFramePad(&gGlobal) : 0;
}

void gamepadsReleaseFramePad(void) {
    if (gGlobal.ready) gpReleaseFramePad(&gGlobal);
}

int gamepadsAnnouncedMask(void) {
    return gGlobal.ready ? gpAnnouncedMask(&gGlobal) : 0;
}

// Native (lane wave2-lightgun-gyro): the hook for the Frame controllers' pad, set while it is on the
// host (xr/xr_pad_bridge.c). A pointer; the host's thread reads it and the frame loop sets it.
static _Atomic(GamepadsFramePadMotionFn) gFramePadMotion;

void gamepadsSetFramePadMotionHook(GamepadsFramePadMotionFn fn) { atomic_store(&gFramePadMotion, fn); }

void gamepadsHostMotionState(uint16_t controllerNumber, uint8_t motionType, uint16_t reportRateHz) {
    // A physical pad with that number takes it. Gamepad mode's pad is not one of ours: it has no
    // sensors unless the pad_gyro opt-in is on, and then the bridge answers for it
    if (gGlobal.ready && gpMotionState(&gGlobal, controllerNumber, motionType, reportRateHz)) return;
    GamepadsFramePadMotionFn fn = atomic_load(&gFramePadMotion);
    if (fn) fn(controllerNumber, motionType, reportRateHz);
}

void gamepadsHostSetLed(uint16_t controllerNumber, uint8_t red, uint8_t green, uint8_t blue) {
    if (gGlobal.ready) gpSetLed(&gGlobal, controllerNumber, red, green, blue);
}

void gamepadsHostRumble(unsigned short controllerNumber, unsigned short lowFreqMotor,
                        unsigned short highFreqMotor) {
    if (atomic_load(&gRumbleOff) && (lowFreqMotor || highFreqMotor)) return; // Native (lane artemis-settings)
    if (gGlobal.ready && gpRumble(&gGlobal, controllerNumber, lowFreqMotor, highFreqMotor)) return;
    rumbleHostCallback(controllerNumber, lowFreqMotor, highFreqMotor);
}

void gamepadsHostRumbleTriggers(uint16_t controllerNumber, uint16_t leftTriggerMotor,
                                uint16_t rightTriggerMotor) {
    if (atomic_load(&gRumbleOff) && (leftTriggerMotor || rightTriggerMotor)) return; // Native (lane artemis-settings)
    if (gGlobal.ready && gpRumbleTriggers(&gGlobal, controllerNumber, leftTriggerMotor, rightTriggerMotor)) return;
    rumbleTriggersCallback(controllerNumber, leftTriggerMotor, rightTriggerMotor);
}

// ---- Native (lane wave2b-padmouse) ------------------------------------------------

void gamepadsSetPadMouseSink(const PadMouseSink* sink) {
    memset(&gPmSink, 0, sizeof(gPmSink));
    if (sink) gPmSink = *sink;
    if (gGlobal.ready) gpSetPadMouseSink(&gGlobal, &gPmSink);
}

void gamepadsSetPadTrackpad(int mode) {
    atomic_store(&gPadTrackpad, mode);
    if (gGlobal.ready) gpSetTrackpad(&gGlobal, mode);
}

void gamepadsTrackpadLetGo(void) {
    if (gGlobal.ready) gpTrackpadLetGo(&gGlobal);
}

int gamepadsFramePadAllowed(int wanted) {
    // No physical pads (the module is off): gamepad mode is as it always was
    return gGlobal.ready ? gpFramePadAllowed(&gGlobal, wanted) : wanted != 0;
}

int gamepadsPhysicalActive(void) { return gGlobal.ready && gpPhysicalActive(&gGlobal); }

int gamepadsFrameControllersAsleep(void) { return gGlobal.ready && gpFrameControllersAsleep(&gGlobal); }

GpGlyphSet gamepadsGlyphSet(void) { return gGlobal.ready ? gpGlyphSetInUse(&gGlobal) : GP_GLYPH_XBOX; }

void gamepadsLiveState(PadLive* out) {
    if (gGlobal.ready) {
        gpLiveState(&gGlobal, out);
    } else {
        memset(out, 0, sizeof(*out));
        out->style = PADSTYLE_GENERIC;
    }
}

int gamepadsButtonsHeld(void) { return gGlobal.ready ? gpButtonsHeld(&gGlobal) : 0; }

int gamepadsWantsTick(void) { return gGlobal.ready && gpWantsTick(&gGlobal); }

void gamepadsTick(void) {
    if (gGlobal.ready) gpTick(&gGlobal);
}
