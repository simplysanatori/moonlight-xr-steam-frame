// The SDL2 game controller source for input/gamepads.c: hotplug, mappings,
// state and rumble for every pad SDL enumerates. GPLv3.
//
// SDL is used without a window: events come from its own thread here, with
// background events allowed (the app is a VR client, nothing is "focused" to
// SDL). SDL reads the pads' evdev/hidraw nodes without grabbing them, so a pad
// also reaches whatever else listens to it (Steam Input in Game Mode); unlike
// the keyboard there is no exclusive grab, because a grab would also take the
// events away from SDL's own handle.
#include <SDL.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "Limelight.h"
#include "gamepads.h"
#include "gamepads_sdl.h"
#include "sc_pad.h"
#include "../xr/mlxr_log.h"

static struct {
    pthread_t thread;
    int started;
    atomic_int stop;
    atomic_int windowPumps;  // native (lane flatvr-140): the flat window's loop pumps SDL's events
    atomic_int pumpAck;      // what the pad thread last saw of windowPumps
    atomic_uint buttons;     // the last changed pad's buttons
    atomic_int leftY;        // and its left stick's y (SDL's units, down positive)
    atomic_int leftX;        // native (1.4.0): and x, right positive (the flat keyboard)
    atomic_uint presses;     // buttons that went down since gamepadsSdlTakePresses (a tap within one pump counts)
    SDL_Joystick* testJoy;   // tests (MLXR_TEST_VPAD=1): a virtual pad
    atomic_int testReady;
    // Native (1.4.0, flat window): the Frame's own virtual pad is for the PC while the flat window shows
    atomic_int flatWant;     // what the flat presenter asked (gamepadsSdlFlatWindow)
    atomic_int flatAck;      // what the pad thread has done of it
    int flat;                // the pad thread's own copy
    SDL_JoystickID framePads[4];
    int nFramePads;
    int padLog;              // MLXR_FLAT_PADLOG=1: every button change of every pad is logged
    unsigned lastLogged;     // the buttons last logged (MLXR_FLAT_PADLOG)
    char lastScan[256];      // the last flat rescan's summary, logged again only when it changes
    struct timespec lastRescan;
    // Native (1.4.0, Dev build): in Flat every pad button and trigger change is logged (which of the Frame's
    // controller buttons reach the window in SteamVR's laser mode); the triggers' state per pad for that
    struct {
        SDL_JoystickID id;
        unsigned char down;  // bit 0 left trigger, bit 1 right
    } trig[8];
    // Native (1.4.0, flat window): the Frame's pad's buttons kept from the PC (the keyboard's), and who decides
    SDL_JoystickID keptId;
    unsigned keptMask;
    int scPads;              // native (lane steam-controller): Steam Controllers open (sc_pad.h)
    int openPads;            // controllers this thread has open, those included
} g;

static pthread_mutex_t g_hookLock = PTHREAD_MUTEX_INITIALIZER;
static GpSdlFlatButtonHook g_flatHook;
static void* g_flatHookUser;

void gamepadsSdlSetFlatButtonHook(GpSdlFlatButtonHook hook, void* user) {
    pthread_mutex_lock(&g_hookLock);
    g_flatHook = hook;
    g_flatHookUser = user;
    pthread_mutex_unlock(&g_hookLock);
}

static void logHook(void* user, char level, const char* line) {
    (void)user;
    mlxr_logf(level, "%s", line);
}

// ---- rumble (called by gamepads.c under its lock) -------------------------------

static void hapRumble(void* user, int id, uint16_t low, uint16_t high) {
    (void)user;
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (c) SDL_GameControllerRumble(c, low, high, 30000);
}

static void hapTriggers(void* user, int id, uint16_t left, uint16_t right) {
    (void)user;
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (c) SDL_GameControllerRumbleTriggers(c, left, right, 30000);
}

#if SDL_VERSION_ATLEAST(2, 0, 14)
// Native (lane steam-controller): the host and the Steam Controller's pointer may both want a pad's sensors:
// one is on while either does. What the host asked for, bit per motion type, and the switch, under one lock
static pthread_mutex_t g_sensorLock = PTHREAD_MUTEX_INITIALIZER;
static struct { int id; int used; int host; } g_sensors[GP_MAX];

static int sensorHostBits(int id, int bit, int set) {
    int slot = -1;
    for (int i = 0; i < GP_MAX; i++) {
        if (g_sensors[i].used && g_sensors[i].id == id) slot = i;
    }
    for (int i = 0; i < GP_MAX && slot < 0; i++) {
        if (!g_sensors[i].used) {
            slot = i;
            g_sensors[i].id = id;
            g_sensors[i].used = 1;
            g_sensors[i].host = 0;
        }
    }
    if (slot < 0) return set > 0 ? bit : 0;
    if (set > 0) g_sensors[slot].host |= bit;
    else if (set == 0) g_sensors[slot].host &= ~bit;
    return g_sensors[slot].host;
}

static int sensorSwitch(SDL_GameController* c, SDL_SensorType st, int on) {
    if (!SDL_GameControllerHasSensor(c, st)) return 0;
    if ((SDL_GameControllerIsSensorEnabled(c, st) == SDL_TRUE) == (on != 0)) return 0;
    return SDL_GameControllerSetSensorEnabled(c, st, on ? SDL_TRUE : SDL_FALSE);
}

static void sensorForget(int id) {
    pthread_mutex_lock(&g_sensorLock);
    for (int i = 0; i < GP_MAX; i++)
        if (g_sensors[i].used && g_sensors[i].id == id) g_sensors[i].used = 0;
    pthread_mutex_unlock(&g_sensorLock);
}

// Pad thread: a Steam Controller's sensors as the pointer (sc_pad.h) and the host want them now
static void scSensors(SDL_JoystickID id) {
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (!c) return;
    int want = scpWantsSensors(scPadGlobal(), id);
    pthread_mutex_lock(&g_sensorLock);
    int host = sensorHostBits(id, 0, -1);
    int was = SDL_GameControllerIsSensorEnabled(c, SDL_SENSOR_GYRO) == SDL_TRUE;
    int failed = sensorSwitch(c, SDL_SENSOR_ACCEL, want || (host & 1)) | sensorSwitch(c, SDL_SENSOR_GYRO, want || (host & 2));
    int is = SDL_GameControllerIsSensorEnabled(c, SDL_SENSOR_GYRO) == SDL_TRUE;
    pthread_mutex_unlock(&g_sensorLock);
    if (failed) MLOG_W("steam controller: its sensors could not be switched %s: %s", want ? "on" : "off", SDL_GetError());
    else if (was != is) MLOG_I("steam controller: sensors %s for the pointer", is ? "on" : "off");
}

// The host's sensor request (gamepads.c has checked the pad advertises it and
// the pad is on the host). SDL has no report rate: the rate is the throttle in
// gpMotion; this only switches the sensor, as moonlight-qt's setMotionEventState.
static void hapSensor(void* user, int id, int motionType, int rateHz) {
    (void)user;
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (!c) return;
    SDL_SensorType st = motionType == LI_MOTION_TYPE_GYRO ? SDL_SENSOR_GYRO : SDL_SENSOR_ACCEL;
    int want = scpWantsSensors(scPadGlobal(), id);   // native (lane steam-controller)
    pthread_mutex_lock(&g_sensorLock);
    sensorHostBits(id, motionType == LI_MOTION_TYPE_GYRO ? 2 : 1, rateHz > 0);
    int failed = sensorSwitch(c, st, rateHz > 0 || want) != 0;
    pthread_mutex_unlock(&g_sensorLock);
    if (failed)
        MLOG_W("gamepad: could not %s the %s: %s", rateHz > 0 ? "start" : "stop",
               st == SDL_SENSOR_GYRO ? "gyroscope" : "accelerometer", SDL_GetError());
}

static void hapLed(void* user, int id, uint8_t r, uint8_t g, uint8_t b) {
    (void)user;
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (c) SDL_GameControllerSetLED(c, r, g, b);
}
#else
#define hapSensor NULL
#define hapLed NULL
static void scSensors(SDL_JoystickID id) { (void)id; }
static void sensorForget(int id) { (void)id; }
#endif

// ---- pad description (gamepads_sdl_info.c, shared with the probe) ------------------

// SDL's power level as the host's battery report (gamepads.c has the table)
static void sendBattery(SDL_JoystickID id, SDL_JoystickPowerLevel level) {
    uint8_t state, pct;
    if (gpBatteryFromPowerLevel((int)level, &state, &pct)) gpBattery(gamepadsGlobal(), id, state, pct);
}

_Static_assert(SDL_JOYSTICK_POWER_UNKNOWN == -1 && SDL_JOYSTICK_POWER_EMPTY == 0 && SDL_JOYSTICK_POWER_LOW == 1
               && SDL_JOYSTICK_POWER_MEDIUM == 2 && SDL_JOYSTICK_POWER_FULL == 3 && SDL_JOYSTICK_POWER_WIRED == 4,
               "gpBatteryFromPowerLevel assumes SDL's power level numbers");

// Pads that are not for the host: the Frame's own controllers (SteamVR reads
// those; native 1.4.0: in the flat window Steam Input's pad of them is), and
// anything in MLXR_GAMEPAD_IGNORE (comma separated GUIDs)
static int ignored(const GpInfo* info) {
    return gpIgnoreReasonIn(info, getenv("MLXR_GAMEPAD_IGNORE"), g.flat) != 0;
}

// ---- Native (1.4.0, Dev build): the flat pad log -------------------------------------------

static const char* padNameOf(SDL_JoystickID id) {
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    const char* n = c ? SDL_GameControllerName(c) : NULL;
    if (!n) {
        SDL_Joystick* j = SDL_JoystickFromInstanceID(id);
        n = j ? SDL_JoystickName(j) : NULL;
    }
    return n ? n : "?";
}

static int isFramePad(SDL_JoystickID id) {
    for (int i = 0; i < g.nFramePads; i++)
        if (g.framePads[i] == id) return 1;
    return 0;
}

// A trigger past half is "down", back under a quarter "up" (as a button would be)
static void flatTriggerLog(SDL_JoystickID id, int axis, int value) {
    if (axis != SDL_CONTROLLER_AXIS_TRIGGERLEFT && axis != SDL_CONTROLLER_AXIS_TRIGGERRIGHT) return;
    int slot = -1, freeSlot = -1;
    for (int i = 0; i < (int)(sizeof(g.trig) / sizeof(g.trig[0])); i++) {
        if (g.trig[i].id == id + 1) slot = i;
        if (!g.trig[i].id && freeSlot < 0) freeSlot = i;
    }
    if (slot < 0) {
        if (freeSlot < 0) return;
        slot = freeSlot;
        g.trig[slot].id = id + 1; // 0 is a free slot
        g.trig[slot].down = 0;
    }
    unsigned bit = axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 1u : 2u;
    int was = (g.trig[slot].down & bit) != 0;
    int now = was ? value >= 8192 : value >= 16384;
    if (now == was) return;
    if (now) g.trig[slot].down |= (unsigned char)bit;
    else g.trig[slot].down &= (unsigned char)~bit;
    MLOG_I("flat pad: %s (id %d%s) trigger %s %s", padNameOf(id), (int)id, isFramePad(id) ? ", the Frame's" : "",
           bit == 1 ? "lefttrigger" : "righttrigger", now ? "down" : "up");
    // Native (lane flatfix2): a trigger past half on the Frame's pad is told to the flat window's hook as button
    // GPSDL_FLAT_TRIGGER (only gamepad mode sends it: xr/flat_padkb.h); it stays the PC's either way
    if (now && isFramePad(id)) {
        pthread_mutex_lock(&g_hookLock);
        if (g_flatHook) (void)g_flatHook(g_flatHookUser, GPSDL_FLAT_TRIGGER, 1);
        pthread_mutex_unlock(&g_hookLock);
    }
}

// Every controller event that says something about the pads, while the flat window shows
static void flatPadLog(const SDL_Event* ev) {
    if (!g.flat) return;
    switch (ev->type) {
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP: {
        const char* bn = SDL_GameControllerGetStringForButton((SDL_GameControllerButton)ev->cbutton.button);
        MLOG_I("flat pad: %s (id %d%s) button %s %s", padNameOf(ev->cbutton.which), (int)ev->cbutton.which,
               isFramePad(ev->cbutton.which) ? ", the Frame's" : "", bn ? bn : "?",
               ev->type == SDL_CONTROLLERBUTTONDOWN ? "down" : "up");
        break;
    }
    case SDL_CONTROLLERAXISMOTION:
        flatTriggerLog(ev->caxis.which, ev->caxis.axis, ev->caxis.value);
        break;
    case SDL_JOYBUTTONDOWN:
    case SDL_JOYBUTTONUP:
        // a joystick SDL has no game controller mapping for (a mapped one says it above)
        if (!SDL_GameControllerFromInstanceID(ev->jbutton.which))
            MLOG_I("flat pad: joystick %s (id %d) button %d %s", padNameOf(ev->jbutton.which), (int)ev->jbutton.which,
                   (int)ev->jbutton.button, ev->type == SDL_JOYBUTTONDOWN ? "down" : "up");
        break;
    case SDL_CONTROLLERDEVICEADDED: {
        int idx = ev->cdevice.which;
        const char* n = SDL_GameControllerNameForIndex(idx);
        MLOG_I("flat pad: controller added: device %d %04x:%04x \"%s\"", idx, SDL_JoystickGetDeviceVendor(idx),
               SDL_JoystickGetDeviceProduct(idx), n ? n : "?");
        break;
    }
    case SDL_CONTROLLERDEVICEREMOVED:
        MLOG_I("flat pad: controller removed: id %d", (int)ev->cdevice.which);
        break;
    case SDL_CONTROLLERDEVICEREMAPPED:
        MLOG_I("flat pad: controller remapped: %s (id %d)", padNameOf(ev->cdevice.which), (int)ev->cdevice.which);
        break;
    case SDL_JOYDEVICEADDED: {
        int idx = ev->jdevice.which;
        const char* n = SDL_JoystickNameForIndex(idx);
        MLOG_I("flat pad: joystick added: device %d %04x:%04x \"%s\"%s", idx, SDL_JoystickGetDeviceVendor(idx),
               SDL_JoystickGetDeviceProduct(idx), n ? n : "?", SDL_IsGameController(idx) ? "" : " (no controller mapping)");
        break;
    }
    case SDL_JOYDEVICEREMOVED:
        MLOG_I("flat pad: joystick removed: id %d", (int)ev->jdevice.which);
        for (int i = 0; i < (int)(sizeof(g.trig) / sizeof(g.trig[0])); i++)
            if (g.trig[i].id == ev->jdevice.which + 1) g.trig[i].id = 0;
        break;
    default:
        break;
    }
}

// The flat window's say on a Frame pad's button (gamepadsSdlSetFlatButtonHook): 1 when it is kept from the PC
static int flatButtonKept(const SDL_Event* ev) {
    if (!g.flat || !isFramePad(ev->cbutton.which) || ev->cbutton.button >= 32) return 0;
    unsigned bit = 1u << ev->cbutton.button;
    int down = ev->type == SDL_CONTROLLERBUTTONDOWN;
    int wasKept = !down && g.keptId == ev->cbutton.which && (g.keptMask & bit);
    if (!down) g.keptMask &= ~bit;
    pthread_mutex_lock(&g_hookLock);
    int kept = g_flatHook ? g_flatHook(g_flatHookUser, ev->cbutton.button, down) : 0;
    pthread_mutex_unlock(&g_hookLock);
    if (down && kept) {
        if (g.keptId != ev->cbutton.which) g.keptMask = 0;
        g.keptId = ev->cbutton.which;
        g.keptMask |= bit;
        return 1;
    }
    return wasKept;
}

// ---- state ---------------------------------------------------------------------------

static void sendState(SDL_JoystickID id) {
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (!c) return;
    unsigned b = 0;
    for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX && i < 32; i++)
        if (SDL_GameControllerGetButton(c, (SDL_GameControllerButton)i)) b |= 1u << i;
    unsigned kept = id == g.keptId ? g.keptMask : 0;
    b &= ~kept;
    if (g.padLog && b != g.lastLogged) {
        MLOG_I("gamepad: pad %d buttons 0x%05x (was 0x%05x)%s", (int)id, b, g.lastLogged, g.flat ? " (flat window)" : "");
        g.lastLogged = b;
    }
    atomic_store(&g.buttons, b);
    atomic_store(&g.leftY, (int)SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY));
    atomic_store(&g.leftX, (int)SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX));
    PadOutPacket pk;
    gpSdlReadPacket(c, &pk);
    for (int i = 0; kept && i < 32; i++)
        if (kept & (1u << i)) pk.buttonFlags &= ~gpSdlButtonFlag(i);
    scpState(scPadGlobal(), id, &pk); // native (lane steam-controller): at rest for the PC while it is the pointer
    gpState(gamepadsGlobal(), id, &pk);
}

static void mappingsLoaded(void* user, const char* path, int count) {
    (void)user;
    MLOG_I("gamepad: %d mappings from %s", count, path);
}

static void loadMappings(void) { gpSdlLoadMappings(mappingsLoaded, NULL); }

// Native (lane steam-controller): a Steam Controller is told to sc_pad.h, with one line that says which way it came:
// itself (its own ids on the joystick, sensors) or Steam Input's virtual pad under its name (28de:11ff, no sensors)
static void scAdded(SDL_JoystickID id, SDL_GameController* c, const GpInfo* info) {
    int sensors = (info->caps & LI_CCAP_GYRO) && (info->caps & LI_CCAP_ACCEL);
    scpAdd(scPadGlobal(), id, info->vendor, info->product, sensors);
    if (!scIsSteamController(info->vendor, info->product)) return;
    g.scPads++;
    SDL_Joystick* js = SDL_GameControllerGetJoystick(c);
    const char* path = "?";
#if SDL_VERSION_ATLEAST(2, 24, 0)
    const char* p = SDL_JoystickPath(js);
    if (p) path = p;
#endif
    const char* ignore = getenv("SDL_GAMECONTROLLER_IGNORE_DEVICES");
    MLOG_I("steam controller: %04x:%04x as %04x:%04x, id %d, at %s, sensors %s, SDL_GAMECONTROLLER_IGNORE_DEVICES %s",
           info->vendor, info->product, SDL_JoystickGetVendor(js), SDL_JoystickGetProduct(js), (int)id, path,
           sensors ? "yes" : "no", ignore && *ignore ? "set" : "unset");
    scSensors(id);
}

static void deviceAdded(int index) {
    SDL_GameController* c = SDL_GameControllerOpen(index);
    if (!c) {
        MLOG_W("gamepad: could not open device %d: %s", index, SDL_GetError());
        return;
    }
    GpInfo info;
    gpSdlDescribe(c, &info);
    SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c));
    if (ignored(&info)) {
        MLOG_I("gamepad: %s (guid %s) is not for the host, ignored", info.name, info.guid);
        SDL_GameControllerClose(c);
        return;
    }
    int framePad = gpIsFrameVirtualPad(&info);
    if (framePad) {
        // The flat window: SteamVR's theater makes the Frame's controllers this pad while the grip mode is on
        gpFrameVirtualPadPrepare(&info);
        MLOG_I("gamepad: %s (guid %s) is the Frame's controllers as Steam Input's pad: to the PC as an Xbox pad "
               "while the flat window shows", info.name, info.guid);
    }
    int n = gpAdd(gamepadsGlobal(), id, &info);
    if (n < 0) {
        SDL_GameControllerClose(c);
        return;
    }
    g.openPads++;
    if (framePad) {
        if (g.nFramePads < (int)(sizeof(g.framePads) / sizeof(g.framePads[0]))) g.framePads[g.nFramePads++] = id;
    }
    else scAdded(id, c, &info);
    SDL_GameControllerSetPlayerIndex(c, n); // the Xbox 360 ring, a DualSense's player LEDs
    sendState(id);
    // A level the pad already knows; the host hears it with the arrival
    SDL_JoystickPowerLevel level = SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(c));
    if (level != SDL_JOYSTICK_POWER_UNKNOWN) sendBattery(id, level);
}

static void deviceRemoved(SDL_JoystickID id) {
    SDL_GameController* gone = SDL_GameControllerFromInstanceID(id);
    if (gone && !isFramePad(id)) {
        if (scIsSteamController(SDL_GameControllerGetVendor(gone), SDL_GameControllerGetProduct(gone)) && g.scPads > 0) g.scPads--;
        scpRemove(scPadGlobal(), id);
    }
    for (int i = 0; i < g.nFramePads; i++)
        if (g.framePads[i] == id) g.framePads[i--] = g.framePads[--g.nFramePads];
    // Before the close: rumble holds gamepads.c's lock while it uses the handle
    gpRemove(gamepadsGlobal(), id);
    sensorForget(id);
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (!c) return;
    SDL_GameControllerClose(c);
    if (g.openPads > 0) g.openPads--;
}

static int containsFrame(const char* name) {
    for (const char* p = name; p && *p; p++)
        if (!strncasecmp(p, "frame", 5)) return 1;
    return 0;
}

// Native (1.4.0, flat window), pad thread: the pad-of-the-Frame rule changed. Whether a pad is for the host is
// decided as it arrives, so the Frame's virtual pad (there all along, ignored in VR) is opened now for the flat
// window, and in VR goes off the PC again (a last packet at rest with the mask that no longer has it) and is closed.
// Dev 4 on the Frame (2026-12-03): the switch to Flat opened nothing and said nothing, so every joystick SDL lists is
// logged with why it was or wasn't taken ("why" says it in one line; quiet = only log when the summary changed).
static int scanFramePads(int quiet) {
    int n = SDL_NumJoysticks(), opened = 0;
    char sum[256];
    size_t at = (size_t)snprintf(sum, sizeof(sum), "%d joystick(s)", n < 0 ? 0 : n);
    for (int i = 0; i < n; i++) {
        unsigned vid = SDL_JoystickGetDeviceVendor(i), pid = SDL_JoystickGetDeviceProduct(i);
        int gc = SDL_IsGameController(i) ? 1 : 0;
        SDL_JoystickID jid = SDL_JoystickGetDeviceInstanceID(i);
        int open = gc && SDL_GameControllerFromInstanceID(jid) != NULL;
        const char* gname = gc ? SDL_GameControllerNameForIndex(i) : NULL;
        const char* jname = SDL_JoystickNameForIndex(i);
        const char* why = !gpIsFrameVirtualPadId(vid, pid) ? "not 28de:11ff or 28de:11e0"
                        : !gc                                ? "not a game controller to SDL"
                        : open                               ? "open already"
                        : !containsFrame(gname) && !containsFrame(jname) ? "no \"Frame\" in its name"
                                                                         : "opened";
        if (!quiet || strcmp(why, "opened") == 0)
            MLOG_I("gamepad: flat: joystick %d (id %d) %04x:%04x \"%s\" / \"%s\": %s", i, (int)jid, vid, pid,
                   jname ? jname : "?", gname ? gname : "-", why);
        if (at < sizeof(sum)) at += (size_t)snprintf(sum + at, sizeof(sum) - at, ", %04x:%04x %s", vid, pid, why);
        if (strcmp(why, "opened") == 0) {
            deviceAdded(i);
            opened++;
        }
    }
    if (!quiet || strcmp(sum, g.lastScan) != 0) {
        if (quiet) MLOG_I("gamepad: flat: rescan: %s", sum);
        snprintf(g.lastScan, sizeof(g.lastScan), "%s", sum);
    }
    return opened;
}

static void applyFlat(int flat) {
    g.flat = flat;
    g.keptMask = 0;
    if (flat) {
        g.lastScan[0] = 0;
        clock_gettime(CLOCK_MONOTONIC, &g.lastRescan);
        int opened = scanFramePads(0);
        MLOG_I("gamepad: flat: %d Frame pad(s) opened, %d open for the flat window", opened, g.nFramePads);
    }
    else {
        while (g.nFramePads > 0) {
            SDL_JoystickID id = g.framePads[g.nFramePads - 1];
            MLOG_I("gamepad: the Frame's pad leaves the PC (VR has the controllers)");
            deviceRemoved(id);
        }
    }
}

// In Flat with no Frame pad open: a look about once a second, in case its arrival was missed (sdl2-compat's joystick
// list is not thread safe, and the flat window's loop pumps SDL's events on another thread)
static void rescanFlat(void) {
    if (!g.flat || g.nFramePads > 0) return;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if ((now.tv_sec - g.lastRescan.tv_sec) * 1000 + (now.tv_nsec - g.lastRescan.tv_nsec) / 1000000 < 1000) return;
    g.lastRescan = now;
    scanFramePads(1);
}

// Native (lane steam-controller): the frame loop took the controller for the pointer or gave it back, or wants its
// sensors: they are switched and every pad's state goes round again, so the PC lets go of what it held
static void scChanged(void) {
    if (!scpTakeChanged(scPadGlobal())) return;
    int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        if (!SDL_IsGameController(i) || !SDL_GameControllerFromInstanceID(id) || isFramePad(id)) continue;
        scSensors(id);
        sendState(id);
        if (scpSilent(scPadGlobal(), id)) gpTouchesLetGo(gamepadsGlobal(), id);
    }
}

static void* run(void* arg) {
    (void)arg;
    gpSdlApplyHints();
    if (SDL_Init(SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        MLOG_W("gamepad: SDL could not start (%s), no physical gamepads", SDL_GetError());
        return NULL;
    }
    SDL_version v;
    SDL_GetVersion(&v);
    MLOG_I("gamepad: SDL %d.%d.%d game controllers ready", v.major, v.minor, v.patch);
    loadMappings();
#if SDL_VERSION_ATLEAST(2, 24, 0)
    {
        // Tests (MLXR_TEST_VPAD=1): a virtual pad whose buttons gamepadsSdlTestPress sets, as a real pad's arrive.
        // MLXR_TEST_VPAD=frame: the same as Steam Input's pad of the Frame's controllers (28de:11ff, its name)
        const char* vt = getenv("MLXR_TEST_VPAD");
        int frameVariant = vt && !strcmp(vt, "frame");
        if (vt && (vt[0] == '1' || frameVariant)) {
            SDL_VirtualJoystickDesc d;
            SDL_zero(d);
            d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
            d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
            d.naxes = SDL_CONTROLLER_AXIS_MAX;
            d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
            d.name = frameVariant ? "Steam Frame Controllers" : "MLXR test pad";
            if (frameVariant) {
                d.vendor_id = 0x28de;
                d.product_id = 0x11ff;
            }
            int idx = SDL_JoystickAttachVirtualEx(&d);
            g.testJoy = idx >= 0 ? SDL_JoystickOpen(idx) : NULL;
            MLOG_I("gamepad: test: virtual pad %s", g.testJoy ? "attached" : SDL_GetError());
            atomic_store(&g.testReady, g.testJoy != NULL);
        }
    }
#endif

    int dirty[GP_MAX * 4];
    struct timespec lastStats;
    clock_gettime(CLOCK_MONOTONIC, &lastStats);
    long lastStates = 0;
    SDL_Event ev;
    while (!atomic_load(&g.stop)) {
        int nd = 0;
        int flatWant = atomic_load(&g.flatWant);
        if (flatWant != g.flat) applyFlat(flatWant);
        else rescanFlat();
        atomic_store(&g.flatAck, flatWant);
        // A pad that is a mouse (or a Start being held to make it one) is stepped about every
        // PADMOUSE_TICK_MS: a stick held still sends no event, and the chord's second runs on the clock
        int ticking = gamepadsWantsTick();
        scChanged();
        // Native (lane flatvr-140): with the flat window up its loop pumps; here only the controllers' events are
        // taken off the queue (SDL_JOYAXISMOTION .. 0x6FF)
        int windowPumps = atomic_load(&g.windowPumps);
        atomic_store(&g.pumpAck, windowPumps);
        int waitMs = gpWaitMs(g.openPads, ticking, windowPumps, g.scPads);
        int got;
        if (windowPumps || g.openPads <= 0) {
            got = windowPumps ? SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_JOYAXISMOTION, 0x6FF) > 0 : SDL_PollEvent(&ev);
            if (!got) {
                struct timespec ts = { 0, waitMs * 1000000L };
                nanosleep(&ts, NULL);
            }
        }
        else {
            got = SDL_WaitEventTimeout(&ev, waitMs);
        }
        while (got) {
            flatPadLog(&ev); // Native (1.4.0, Dev build): in Flat only
            switch (ev.type) {
            case SDL_CONTROLLERDEVICEADDED:
                deviceAdded(ev.cdevice.which);
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                deviceRemoved(ev.cdevice.which);
                break;
            case SDL_CONTROLLERAXISMOTION:
            case SDL_CONTROLLERBUTTONDOWN:
            case SDL_CONTROLLERBUTTONUP: {
                int kept = ev.type != SDL_CONTROLLERAXISMOTION && flatButtonKept(&ev);
                if (ev.type == SDL_CONTROLLERBUTTONDOWN && ev.cbutton.button < 32 && !kept)
                    atomic_fetch_or(&g.presses, 1u << ev.cbutton.button);
                int id = ev.type == SDL_CONTROLLERAXISMOTION ? ev.caxis.which : ev.cbutton.which;
                int seen = 0;
                for (int i = 0; i < nd; i++) seen |= dirty[i] == id;
                if (!seen && nd < (int)(sizeof(dirty) / sizeof(dirty[0]))) dirty[nd++] = id;
                break;
            }
#if SDL_VERSION_ATLEAST(2, 0, 14)
            case SDL_CONTROLLERSENSORUPDATE:
            {
                // Native (lane steam-controller): a Steam Controller's own, for the pointer; not the PC's while it is one
                uint64_t us = (uint64_t)ev.csensor.timestamp * 1000u;
#if SDL_VERSION_ATLEAST(2, 26, 0)
                if (ev.csensor.timestamp_us) us = ev.csensor.timestamp_us;
#endif
                struct timespec ts;
                clock_gettime(CLOCK_MONOTONIC, &ts);
                if (g.scPads && (ev.csensor.sensor == SDL_SENSOR_GYRO || ev.csensor.sensor == SDL_SENSOR_ACCEL)
                    && scpSensor(scPadGlobal(), ev.csensor.which, ev.csensor.sensor == SDL_SENSOR_GYRO, ev.csensor.data[0],
                                 ev.csensor.data[1], ev.csensor.data[2], us, (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec))
                    break;
                // The core throttles to the host's rate and converts the gyroscope to deg/s
                if (ev.csensor.sensor == SDL_SENSOR_ACCEL)
                    gpMotion(gamepadsGlobal(), ev.csensor.which, LI_MOTION_TYPE_ACCEL, ev.csensor.data[0],
                             ev.csensor.data[1], ev.csensor.data[2], ev.csensor.timestamp);
                else if (ev.csensor.sensor == SDL_SENSOR_GYRO)
                    gpMotion(gamepadsGlobal(), ev.csensor.which, LI_MOTION_TYPE_GYRO, ev.csensor.data[0],
                             ev.csensor.data[1], ev.csensor.data[2], ev.csensor.timestamp);
                break;
            }
            case SDL_CONTROLLERTOUCHPADDOWN:
            case SDL_CONTROLLERTOUCHPADUP:
            case SDL_CONTROLLERTOUCHPADMOTION:
                if (g.scPads && scpSilent(scPadGlobal(), ev.ctouchpad.which)) break;
                { // native (1.6.0): every touchpad; the core sends the PC the first and picks the mouse's
                    int et = ev.type == SDL_CONTROLLERTOUCHPADDOWN ? LI_TOUCH_EVENT_DOWN
                           : ev.type == SDL_CONTROLLERTOUCHPADUP ? LI_TOUCH_EVENT_UP : LI_TOUCH_EVENT_MOVE;
                    gpTouchOn(gamepadsGlobal(), ev.ctouchpad.which, ev.ctouchpad.touchpad, et,
                              (uint32_t)ev.ctouchpad.finger, ev.ctouchpad.x, ev.ctouchpad.y, ev.ctouchpad.pressure);
                }
                break;
            // Native (1.6.0): a 2026 Steam Controller's right pad click is raw button 16 in SDL's driver (the gamepad
            // mapping calls it misc2, which SDL2's API has no name for); the core takes it from that controller only
            case SDL_JOYBUTTONDOWN:
            case SDL_JOYBUTTONUP:
                if (ev.jbutton.button == 16 && !(g.scPads && scpSilent(scPadGlobal(), ev.jbutton.which)))
                    gpTrackpadClick(gamepadsGlobal(), ev.jbutton.which, ev.type == SDL_JOYBUTTONDOWN);
                break;
#endif
#if SDL_VERSION_ATLEAST(2, 24, 0)
            case SDL_JOYBATTERYUPDATED:
                sendBattery(ev.jbattery.which, ev.jbattery.level);
                break;
#endif
            default:
                break;
            }
            got = windowPumps ? SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_JOYAXISMOTION, 0x6FF) > 0
                              : SDL_PollEvent(&ev); // a burst of axis events is one state
        }
        for (int i = 0; i < nd; i++) sendState(dirty[i]);
        if (ticking || gamepadsWantsTick()) gamepadsTick();

        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec - lastStats.tv_sec >= 5) { // one line per 5 s, only while pads are talking
            lastStats = now;
            Gamepads* gp = gamepadsGlobal();
            pthread_mutex_lock(&gp->lock);
            long states = gp->states, drops = gp->drops;
            int mask = atomic_load(&gp->announcedMask);
            pthread_mutex_unlock(&gp->lock);
            if (states != lastStates) {
                MLOG_I("gamepad: %ld packets in 5 s (%ld unchanged dropped so far), host mask 0x%x", states - lastStates, drops, mask);
                lastStates = states;
            }
        }
    }
    // Pads still open go away with SDL; the stream's own stop has taken them off the host
    SDL_Quit();
    return NULL;
}

void gamepadsSdlEnv(void) {
    static int done;
    if (done) return;
    done = 1;
    // Native (1.4.0, flat window): SDL drops every pad event while one of its windows lacks the keyboard focus unless
    // background events are allowed (the hint is also set in gpSdlApplyHints), and hides Steam Input's pad (28de:11ff)
    // unless SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD is set; sdl2-compat over SDL3 (the Frame's) reads that one
    // from the environment only. Steam usually sets it for the games it starts: what was there is logged.
    const char* names[2] = { "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD" };
    for (int i = 0; i < 2; i++) {
        const char* was = getenv(names[i]);
        MLOG_I("gamepad: %s=1 (was %s)", names[i], was ? was : "unset");
        setenv(names[i], "1", 1);
    }
}

int gamepadsStart(void (*disconnect)(void*), void* user) {
    // Before the pad thread and SDL_Init (setenv is not thread safe)
    gamepadsSdlEnv();
    const char* off = getenv("MLXR_GAMEPADS");
    if (off && !strcmp(off, "0")) {
        MLOG_I("gamepad: physical gamepads off (MLXR_GAMEPADS=0)");
        return -1;
    }
    PadOutSink sink;
    padOutUseLimelight(&sink);
    GpHaptics hap = { hapRumble, hapTriggers, hapSensor, hapLed, NULL };
    gamepadsInit(&sink, &hap, logHook, NULL);
    GpExtraSink extra;
    memset(&extra, 0, sizeof(extra));
    gpUseLimelightExtras(&extra);
    gpSetExtraSink(gamepadsGlobal(), &extra);
    gamepadsSetDisconnectHook(disconnect, user);
    const char* pl = getenv("MLXR_FLAT_PADLOG");
    g.padLog = pl && pl[0] == '1';
    if (g.padLog) MLOG_I("gamepad: pad log on (MLXR_FLAT_PADLOG=1): every button change is logged");
    const char* quit = getenv("NO_GAMEPAD_QUIT"); // moonlight-qt's switch
    if (quit && !strcmp(quit, "1")) gpSetChordEnabled(gamepadsGlobal(), 0);
    atomic_store(&g.stop, 0);
    if (pthread_create(&g.thread, NULL, run, NULL) != 0) return -1;
    g.started = 1;
    return 0;
}

void gamepadsSdlWindowPumps(int on) {
    atomic_store(&g.windowPumps, on ? 1 : 0);
    if (!g.started) return;
    // The pad thread sees it within one wait (250 ms at the most)
    for (int i = 0; i < 200 && atomic_load(&g.pumpAck) != (on ? 1 : 0); i++) {
        struct timespec ts = { 0, 5000000L };
        nanosleep(&ts, NULL);
    }
    MLOG_I("gamepad: SDL events pumped by the %s", on ? "flat window's loop" : "pad thread");
}

unsigned gamepadsSdlButtons(void) { return atomic_load(&g.buttons); }
int gamepadsSdlLeftY(void) { return atomic_load(&g.leftY); }
int gamepadsSdlLeftX(void) { return atomic_load(&g.leftX); }
unsigned gamepadsSdlTakePresses(void) { return atomic_exchange(&g.presses, 0u); }

void gamepadsSdlFlatWindow(int on) {
    on = on ? 1 : 0;
    atomic_store(&g.flatWant, on);
    if (!g.started) return;
    // Synchronous, as the pump hand-over: the Frame's pad is off the PC before VR has the controllers
    int i = 0;
    for (; i < 200 && atomic_load(&g.flatAck) != on; i++) {
        struct timespec ts = { 0, 5000000L };
        nanosleep(&ts, NULL);
    }
    MLOG_I("gamepad: the Frame's own pad %s%s", on ? "is for the PC (flat window)" : "is SteamVR's again (VR)",
           atomic_load(&g.flatAck) == on ? "" : " (the pad thread has not answered in 1 s)");
}

void gamepadsSdlTestHold(unsigned buttons) {
#if SDL_VERSION_ATLEAST(2, 24, 0)
    if (!atomic_load(&g.testReady)) return;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX && b < 32; b++)
        SDL_JoystickSetVirtualButton(g.testJoy, b, (buttons >> b) & 1);
#else
    (void)buttons;
#endif
}

int gamepadsSdlTestProbe(int timeoutMs) {
#if SDL_VERSION_ATLEAST(2, 24, 0)
    if (!atomic_load(&g.testReady)) return -2;
    const unsigned bit = 1u << SDL_CONTROLLER_BUTTON_X;
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    SDL_JoystickSetVirtualButton(g.testJoy, SDL_CONTROLLER_BUTTON_X, 1);
    int ms = -1;
    for (int waited = 0; waited <= timeoutMs; waited += 2) {
        if (atomic_load(&g.buttons) & bit) {
            clock_gettime(CLOCK_MONOTONIC, &t);
            ms = (int)((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000);
            break;
        }
        struct timespec ts = { 0, 2000000L };
        nanosleep(&ts, NULL);
    }
    SDL_JoystickSetVirtualButton(g.testJoy, SDL_CONTROLLER_BUTTON_X, 0);
    for (int waited = 0; waited <= timeoutMs && (atomic_load(&g.buttons) & bit); waited += 2) {
        struct timespec ts = { 0, 2000000L };
        nanosleep(&ts, NULL);
    }
    return ms;
#else
    (void)timeoutMs;
    return -2;
#endif
}

void gamepadsStop(void) {
    if (!g.started) return;
    atomic_store(&g.stop, 1);
    pthread_join(g.thread, NULL);
    g.started = 0;
}
