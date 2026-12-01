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
#include "../xr/mlxr_log.h"

static struct {
    pthread_t thread;
    int started;
    atomic_int stop;
    atomic_int windowPumps;  // native (lane flatvr-140): the flat window's loop pumps SDL's events
    atomic_int pumpAck;      // what the pad thread last saw of windowPumps
    atomic_uint buttons;     // the last changed pad's buttons
    SDL_Joystick* testJoy;   // tests (MLXR_TEST_VPAD=1): a virtual pad
    atomic_int testReady;
} g;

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
// The host's sensor request (gamepads.c has checked the pad advertises it and
// the pad is on the host). SDL has no report rate: the rate is the throttle in
// gpMotion; this only switches the sensor, as moonlight-qt's setMotionEventState.
static void hapSensor(void* user, int id, int motionType, int rateHz) {
    (void)user;
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (!c) return;
    SDL_SensorType st = motionType == LI_MOTION_TYPE_GYRO ? SDL_SENSOR_GYRO : SDL_SENSOR_ACCEL;
    if (SDL_GameControllerHasSensor(c, st) && SDL_GameControllerSetSensorEnabled(c, st, rateHz > 0 ? SDL_TRUE : SDL_FALSE) != 0)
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
// those), and anything in MLXR_GAMEPAD_IGNORE (comma separated GUIDs)
static int ignored(const GpInfo* info) {
    return gpIgnoreReason(info, getenv("MLXR_GAMEPAD_IGNORE")) != 0;
}

// ---- state ---------------------------------------------------------------------------

static void sendState(SDL_JoystickID id) {
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (!c) return;
    unsigned b = 0;
    for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX && i < 32; i++)
        if (SDL_GameControllerGetButton(c, (SDL_GameControllerButton)i)) b |= 1u << i;
    atomic_store(&g.buttons, b);
    PadOutPacket pk;
    gpSdlReadPacket(c, &pk);
    gpState(gamepadsGlobal(), id, &pk);
}

static void mappingsLoaded(void* user, const char* path, int count) {
    (void)user;
    MLOG_I("gamepad: %d mappings from %s", count, path);
}

static void loadMappings(void) { gpSdlLoadMappings(mappingsLoaded, NULL); }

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
    int n = gpAdd(gamepadsGlobal(), id, &info);
    if (n < 0) {
        SDL_GameControllerClose(c);
        return;
    }
    SDL_GameControllerSetPlayerIndex(c, n); // the Xbox 360 ring, a DualSense's player LEDs
    sendState(id);
    // A level the pad already knows; the host hears it with the arrival
    SDL_JoystickPowerLevel level = SDL_JoystickCurrentPowerLevel(SDL_GameControllerGetJoystick(c));
    if (level != SDL_JOYSTICK_POWER_UNKNOWN) sendBattery(id, level);
}

static void deviceRemoved(SDL_JoystickID id) {
    // Before the close: rumble holds gamepads.c's lock while it uses the handle
    gpRemove(gamepadsGlobal(), id);
    SDL_GameController* c = SDL_GameControllerFromInstanceID(id);
    if (c) SDL_GameControllerClose(c);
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
        // Tests (MLXR_TEST_VPAD=1): a virtual pad whose buttons gamepadsSdlTestPress sets, as a real pad's arrive
        const char* vt = getenv("MLXR_TEST_VPAD");
        if (vt && vt[0] == '1') {
            SDL_VirtualJoystickDesc d;
            SDL_zero(d);
            d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
            d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
            d.naxes = SDL_CONTROLLER_AXIS_MAX;
            d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
            d.name = "MLXR test pad";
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
        // A pad that is a mouse (or a Start being held to make it one) is stepped about every
        // PADMOUSE_TICK_MS: a stick held still sends no event, and the chord's second runs on the clock
        int ticking = gamepadsWantsTick();
        // Native (lane flatvr-140): with the flat window up its loop pumps; here only the controllers' events are
        // taken off the queue (SDL_JOYAXISMOTION .. 0x6FF)
        int windowPumps = atomic_load(&g.windowPumps);
        atomic_store(&g.pumpAck, windowPumps);
        int got;
        if (windowPumps) {
            got = SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_JOYAXISMOTION, 0x6FF) > 0;
            if (!got) {
                struct timespec ts = { 0, (ticking ? PADMOUSE_TICK_MS : 4) * 1000000L };
                nanosleep(&ts, NULL);
            }
        }
        else {
            got = SDL_WaitEventTimeout(&ev, ticking ? PADMOUSE_TICK_MS : 250);
        }
        while (got) {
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
                int id = ev.type == SDL_CONTROLLERAXISMOTION ? ev.caxis.which : ev.cbutton.which;
                int seen = 0;
                for (int i = 0; i < nd; i++) seen |= dirty[i] == id;
                if (!seen && nd < (int)(sizeof(dirty) / sizeof(dirty[0]))) dirty[nd++] = id;
                break;
            }
#if SDL_VERSION_ATLEAST(2, 0, 14)
            case SDL_CONTROLLERSENSORUPDATE:
                // The core throttles to the host's rate and converts the gyroscope to deg/s
                if (ev.csensor.sensor == SDL_SENSOR_ACCEL)
                    gpMotion(gamepadsGlobal(), ev.csensor.which, LI_MOTION_TYPE_ACCEL, ev.csensor.data[0],
                             ev.csensor.data[1], ev.csensor.data[2], ev.csensor.timestamp);
                else if (ev.csensor.sensor == SDL_SENSOR_GYRO)
                    gpMotion(gamepadsGlobal(), ev.csensor.which, LI_MOTION_TYPE_GYRO, ev.csensor.data[0],
                             ev.csensor.data[1], ev.csensor.data[2], ev.csensor.timestamp);
                break;
            case SDL_CONTROLLERTOUCHPADDOWN:
            case SDL_CONTROLLERTOUCHPADUP:
            case SDL_CONTROLLERTOUCHPADMOTION:
                if (ev.ctouchpad.touchpad == 0) { // one touchpad is advertised (a DualSense has one)
                    int et = ev.type == SDL_CONTROLLERTOUCHPADDOWN ? LI_TOUCH_EVENT_DOWN
                           : ev.type == SDL_CONTROLLERTOUCHPADUP ? LI_TOUCH_EVENT_UP : LI_TOUCH_EVENT_MOVE;
                    gpTouch(gamepadsGlobal(), ev.ctouchpad.which, et, (uint32_t)ev.ctouchpad.finger, ev.ctouchpad.x,
                            ev.ctouchpad.y, ev.ctouchpad.pressure);
                }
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

int gamepadsStart(void (*disconnect)(void*), void* user) {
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
