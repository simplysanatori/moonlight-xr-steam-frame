// Moonlight XR for Frame: "mlxr-frame-tools steam-keyboard ROUTE" opens Steam's keyboard and says what is typed on
// it, for the client (xr/xr_steamkb.c). GPLv3.
//
// A process of its own, as steamctl.cpp is and for the same reason: OpenVR in the client would be the SteamVR
// client library its OpenXR session runs on. One run is one opening: it ends when the keyboard is closed, and
// closes it when the other end of stdin goes.
//
// ROUTE:
//   overlay  IVROverlay::ShowKeyboardForOverlay for an overlay of ours that is never shown. The text comes as that
//            overlay's events, so nothing else on the headset gets it. What the client uses
//   app      IVROverlay::ShowKeyboard, the text as the application's events
//   window   steam://open/keyboard, the text as key presses in a small window of ours on gamescope's X display
//   keys     the same, for a keyboard that Steam opens in place of its own (Full Keyboard): the keys that type nothing
//            and the ones with Ctrl, Alt or Win come as keys, down and up. That it was closed is told by its overlay
//   probe    each in turn for PROBE_S seconds, with everything that happens as "log" lines
//
// stdout, a line each:
//   open            the call went through
//   fail WHY        it didn't, or there is no SteamVR to ask
//   busy WHY        somebody else's keyboard is up: worth another try later
//   visible 0|1     whether Steam's keyboard is drawn
//   text HEX        what one event typed (xr/core/xr_kbtext.h reads it)
//   key VK 0|1 MODS     route keys: a key let go of or pressed, by its Windows code; MODS as stateMods
//   char C 0|1 MODS     the same for a key with a character, by its ASCII code
//   focus 0|1       route keys: whether our window has the keyboard focus
//   steams          route keys: Steam's own keyboard is what came up
//   dash N          route keys: the dashboard that came up with it was closed, for the Nth time
//   other KEY       closed, with another keyboard's overlay up in its place
//   panel 0|1       route keys: whether the other keyboard's overlay is drawn
//   closed WHY      closed from Steam's side
//   log TEXT, note TEXT     the probe's: for the log, for the headset
#include "steamkb.h"

#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include "openvr.h"
#include "screen.h"
#include "util.h"

extern char** environ;

namespace mlxr {
namespace steamkb {

const char* const kOverlayKey = "moonlight-xr.keyboard";

namespace {

// The keyboard Steam draws in VR
const char* const kSteamOverlay = "valve.steam.gamepadui.keyboard";
// BetterFrame Keyboard's (its two copies): it closes Steam's as soon as that opens and shows itself
const char* const kOthers[] = { "betterframe.keyboard", "betterframe.keyboard.b" };
// Full Keyboard's, by the name SteamVR lists it under: nobody says that it came up, or that it was hidden
const char* const kPanel = "org.framekeyboard.panel";
const double kPanelWaitS = 2.5;   // for it to come up
// Each key as it is pressed, not the whole text at Done; and the arrows with it. Not Modal: that takes all focus,
// the stream's sound with it, and the client keeps its own ray off the PC
const uint32_t kFlags = vr::KeyboardFlag_Minimal | vr::KeyboardFlag_ShowArrowKeys;
const double kSteamsS = 2;   // Steam's keyboard drawn this long is no moment before another one takes its place
const uint32_t kChars = 65535;   // it stays open for as long as somebody types
const uint64_t kUser = 0x4d4c5852;   // our own events' token

int g_out = STDOUT_FILENO;

double nowS() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

__attribute__((format(printf, 1, 2))) void say(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n++] = '\n';
    while (write(g_out, line, (size_t)n) < 0 && errno == EINTR) {}
}

typedef uint32_t (*InitFn)(vr::EVRInitError*, vr::EVRApplicationType, const char*);
typedef void* (*GetIfFn)(const char*, vr::EVRInitError*);
typedef void (*ShutFn)();
typedef const char* (*ErrNameFn)(vr::EVRInitError);

struct Vr {
    vr::IVRSystem* sys = nullptr;
    vr::IVROverlay* ov = nullptr;
    ShutFn shut = nullptr;
    vr::VROverlayHandle_t mine = vr::k_ulOverlayHandleInvalid, steam = vr::k_ulOverlayHandleInvalid;

    bool start(std::string& why) {
        std::string path = getEnv("MLXR_OPENVR_LIB", "/opt/steamvr/bin/linuxarm64/libopenvr_api.so");
        void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!lib) {
            why = "no OpenVR library at " + path;
            return false;
        }
        auto init = (InitFn)dlsym(lib, "VR_InitInternal2");
        auto getIf = (GetIfFn)dlsym(lib, "VR_GetGenericInterface");
        auto errName = (ErrNameFn)dlsym(lib, "VR_GetVRInitErrorAsSymbol");
        shut = (ShutFn)dlsym(lib, "VR_ShutdownInternal");
        if (!init || !getIf || !shut) {
            why = path + " is not an OpenVR library";
            return false;
        }
        vr::EVRInitError e = vr::VRInitError_None;
        init(&e, vr::VRApplication_Overlay, nullptr);
        if (e != vr::VRInitError_None) {
            why = std::string("VR_Init: ") + (errName && errName(e) ? errName(e) : "error") + " (" + std::to_string((int)e) + ")";
            shut = nullptr;
            return false;
        }
        sys = (vr::IVRSystem*)getIf(vr::IVRSystem_Version, &e);
        ov = (vr::IVROverlay*)getIf(vr::IVROverlay_Version, &e);
        if (!sys || !ov) {
            why = std::string("SteamVR has no ") + (!sys ? vr::IVRSystem_Version : vr::IVROverlay_Version);
            return false;
        }
        // As VR_Init does after VR_InitInternal2
        sys->SetSDKVersion(vr::k_nSteamVRVersionMajor, vr::k_nSteamVRVersionMinor, vr::k_nSteamVRVersionBuild);
        return true;
    }
    void stop() {
        if (ov && mine != vr::k_ulOverlayHandleInvalid) ov->DestroyOverlay(mine);
        if (shut) shut();
        shut = nullptr;
        ov = nullptr;
        sys = nullptr;
    }
    // Whether Steam's keyboard is drawn: 0, 1, or -1 when SteamVR knows no such overlay
    int visible() {
        if (!ov) return -1;
        if (steam == vr::k_ulOverlayHandleInvalid && ov->FindOverlay(kSteamOverlay, &steam) != vr::VROverlayError_None) {
            steam = vr::k_ulOverlayHandleInvalid;
            return -1;
        }
        return ov->IsOverlayVisible(steam) ? 1 : 0;
    }
    // Whether an overlay of that name is drawn: 0, 1, or -1 when SteamVR knows none
    int shown(const char* key) {
        vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid;
        if (!ov || ov->FindOverlay(key, &h) != vr::VROverlayError_None) return -1;
        return ov->IsOverlayVisible(h) ? 1 : 0;
    }
    // Another keyboard that is up in its place, or NULL
    const char* other() {
        for (const char* key : kOthers) {
            if (shown(key) == 1) return key;
        }
        return nullptr;
    }
    std::string place() {
        vr::TrackedDevicePose_t head;
        std::memset(&head, 0, sizeof head);
        sys->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0.0f, &head, 1);
        if (!head.bPoseIsValid) return "no head pose, left where Steam puts it";
        vr::HmdMatrix34_t m;
        placeFor(head.mDeviceToAbsoluteTracking.m, m.m);
        ov->SetKeyboardTransformAbsolute(vr::TrackingUniverseStanding, &m);
        char s[96];
        std::snprintf(s, sizeof s, "%.2f %.2f %.2f, the head at %.2f %.2f %.2f", m.m[0][3], m.m[1][3], m.m[2][3],
                      head.mDeviceToAbsoluteTracking.m[0][3], head.mDeviceToAbsoluteTracking.m[1][3], head.mDeviceToAbsoluteTracking.m[2][3]);
        return s;
    }
};

// ---- the window route: libX11 at run time, as xr/flat_mode.c

int onXError(Display*, XErrorEvent*) { return 0; }

struct Win {
    void* lib = nullptr;
    Display* dpy = nullptr;
    Window win = 0;
    uint32_t (*toUtf32)(uint32_t) = nullptr;
    int (*pending)(Display*) = nullptr;
    int (*next)(Display*, XEvent*) = nullptr;
    int (*lookup)(XKeyEvent*, char*, int, KeySym*, XComposeStatus*) = nullptr;
    int (*refresh)(XMappingEvent*) = nullptr;
    int (*close)(Display*) = nullptr;
    int fd = -1;   // the connection, for what waits on it
    struct Down { int code; bool isChar; } down[256] = {};   // route keys: what went as a key, by its keycode

    bool open(std::string& why) {
        lib = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
        auto openDisplay = lib ? (Display * (*)(const char*)) dlsym(lib, "XOpenDisplay") : nullptr;
        auto root = lib ? (Window(*)(Display*))dlsym(lib, "XDefaultRootWindow") : nullptr;
        auto make = lib ? (Window(*)(Display*, Window, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long))
                                  dlsym(lib, "XCreateSimpleWindow") : nullptr;
        auto atom = lib ? (Atom(*)(Display*, const char*, Bool))dlsym(lib, "XInternAtom") : nullptr;
        auto change = lib ? (int (*)(Display*, Window, Atom, Atom, int, int, const unsigned char*, int))dlsym(lib, "XChangeProperty") : nullptr;
        auto name = lib ? (int (*)(Display*, Window, const char*))dlsym(lib, "XStoreName") : nullptr;
        auto select = lib ? (int (*)(Display*, Window, long))dlsym(lib, "XSelectInput") : nullptr;
        auto map = lib ? (int (*)(Display*, Window))dlsym(lib, "XMapRaised") : nullptr;
        auto handler = lib ? (XErrorHandler(*)(XErrorHandler))dlsym(lib, "XSetErrorHandler") : nullptr;
        if (lib) {
            pending = (int (*)(Display*))dlsym(lib, "XPending");
            next = (int (*)(Display*, XEvent*))dlsym(lib, "XNextEvent");
            lookup = (int (*)(XKeyEvent*, char*, int, KeySym*, XComposeStatus*))dlsym(lib, "XLookupString");
            refresh = (int (*)(XMappingEvent*))dlsym(lib, "XRefreshKeyboardMapping");
            close = (int (*)(Display*))dlsym(lib, "XCloseDisplay");
        }
        auto connection = lib ? (int (*)(Display*))dlsym(lib, "XConnectionNumber") : nullptr;
        if (!openDisplay || !root || !make || !atom || !change || !name || !select || !map || !handler || !pending || !next
                || !lookup || !refresh || !close) {
            why = "no libX11";
            return false;
        }
        void* xkb = dlopen("libxkbcommon.so.0", RTLD_NOW | RTLD_LOCAL);
        if (xkb) toUtf32 = (uint32_t(*)(uint32_t))dlsym(xkb, "xkb_keysym_to_utf32");
        handler(onXError);
        dpy = openDisplay(nullptr);
        if (!dpy) {
            why = "no X display";
            return false;
        }
        win = make(dpy, root(dpy), 0, 0, 320, 120, 0, 0, 0);
        name(dpy, win, "Moonlight XR keyboard");
        // gamescope gives the focus to the game's windows, by this
        long app = std::atol(getEnv("MLXR_STEAM_APPID", "0").c_str());
        if (app > 0) change(dpy, win, atom(dpy, "STEAM_GAME", False), XA_CARDINAL_, 32, PropModeReplace, (const unsigned char*)&app, 1);
        auto detect = (int (*)(Display*, int, int*))dlsym(lib, "XkbSetDetectableAutoRepeat");
        if (detect) detect(dpy, True, nullptr);   // a key held is not let go of between its repeats
        select(dpy, win, KeyPressMask | KeyReleaseMask | FocusChangeMask | StructureNotifyMask);
        map(dpy, win);
        pending(dpy);
        if (connection) fd = connection(dpy);
        return true;
    }
    void shut() {
        if (dpy) close(dpy);   // the window with it
        dpy = nullptr;
        fd = -1;
    }
    static const Atom XA_CARDINAL_ = 6;   // Xatom.h's XA_CARDINAL
};

bool steamUrl(const char* url, std::string& why) {
    const char* argv[] = { "steam", url, nullptr };
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    sigset_t def;
    sigemptyset(&def);
    sigaddset(&def, SIGPIPE);
    posix_spawnattr_setsigdefault(&at, &def);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGDEF);
    pid_t pid = 0;
    int err = posix_spawnp(&pid, "steam", &fa, &at, const_cast<char**>(argv), environ);
    posix_spawnattr_destroy(&at);
    posix_spawn_file_actions_destroy(&fa);
    if (err != 0) why = std::string("steam did not start: ") + std::strerror(err);
    return err == 0;
}

// ---- one opening

struct Opening {
    Vr& vr;
    std::string route;
    bool probe;
    Win win;
    bool open = false;      // the call went through and nobody closed it
    int visible = -2;
    bool wasVisible = false;
    std::string closedBy;
    int events = 0;
    double visibleS = 0;
    bool steams = false;    // route keys: it is Steam's keyboard that stays
    DashWatch dash;
    AwayWatch panel, gone;
    bool brief = false;     // Steam's was only drawn for a moment
    int panelSeen = -1;
    bool keyed = false;     // route keys: something was typed, so a keyboard is up
    double startS = 0, panelS = 0;   // panelS: the last look at it
    bool hidden = false;    // it went by itself, and Steam is still to be told

    Opening(Vr& v, const std::string& r, bool p) : vr(v), route(r), probe(p) {}

    bool inWindow() const { return route == "window" || route == "keys"; }

    // Route keys: a key of our window's, as the flat window's go (ui/flat_ui.h flatui_key_route)
    void key(XKeyEvent& k) {
        char raw[32];
        KeySym sym = 0;
        win.lookup(&k, raw, sizeof raw, &sym, nullptr);
        Win::Down& d = win.down[k.keycode & 255];
        int mods = stateMods(k.state), vk = keysymKey(sym);
        // An event's state is the one before it: Ctrl, Alt and Win with themselves in it, as SDL says them
        int own = vk == 0xA2 || vk == 0xA3 ? 2 : vk == 0xA4 || vk == 0xA5 ? 4 : vk == 0x5B || vk == 0x5C ? 8 : 0;
        mods = k.type == KeyRelease ? mods & ~own : mods | own;
        if (k.type == KeyRelease) {
            if (d.code) say("%s %d 0 %d", d.isChar ? "char" : "key", d.code, mods);
            d.code = 0;
            return;
        }
        keyed = true;
        std::string t = vk ? "" : keysymText(sym, win.toUtf32);
        bool chord = (mods & ~1) != 0 && t.size() == 1 && (unsigned char)t[0] >= 0x20;
        if (!vk && !chord) {
            if (!t.empty()) typed(t.data(), t.size(), "our window");
            return;
        }
        if (d.code) return;   // a repeat: the PC makes its own
        d.code = vk ? vk : (unsigned char)chordChar(t[0], k.state);
        d.isChar = !vk;
        events++;
        say("%s %d 1 %d", d.isChar ? "char" : "key", d.code, mods);
    }

    // 0 opened, 1 refused, 2 busy
    int start(std::string& why) {
        startS = nowS();
        if (inWindow()) {
            bool before = vr.ov && vr.ov->IsDashboardVisible();
            if (!win.open(why) || !steamUrl("steam://open/keyboard", why)) return 1;
            if (route == "keys" && vr.ov) dash.start(before, nowS());
            open = true;
            return 0;
        }
        vr::EVROverlayError e = vr::VROverlayError_None;
        if (route == "overlay" && vr.mine == vr::k_ulOverlayHandleInvalid) {
            e = vr.ov->CreateOverlay(kOverlayKey, "Moonlight XR", &vr.mine);
            if (e != vr::VROverlayError_None) {
                why = std::string("CreateOverlay: ") + vr.ov->GetOverlayErrorNameFromEnum(e);
                vr.mine = vr::k_ulOverlayHandleInvalid;
                return 1;
            }
        }
        const char* what = "Moonlight XR";
        e = route == "overlay"
                ? vr.ov->ShowKeyboardForOverlay(vr.mine, vr::k_EGamepadTextInputModeNormal, vr::k_EGamepadTextInputLineModeMultipleLines,
                                                kFlags, what, kChars, "", kUser)
                : vr.ov->ShowKeyboard(vr::k_EGamepadTextInputModeNormal, vr::k_EGamepadTextInputLineModeMultipleLines, kFlags, what, kChars, "", kUser);
        if (e != vr::VROverlayError_None) {
            why = std::string(route == "overlay" ? "ShowKeyboardForOverlay: " : "ShowKeyboard: ") + vr.ov->GetOverlayErrorNameFromEnum(e)
                    + " (" + std::to_string((int)e) + ")";
            return e == vr::VROverlayError_KeyboardAlreadyInUse ? 2 : 1;
        }
        open = true;
        // Where Steam puts it: SteamVR draws a handle under an overlay's keyboard and moves its own place for the
        // keyboard with it, which one of ours by SetKeyboardTransformAbsolute doesn't follow
        bool ours = getEnv("MLXR_STEAM_KEYBOARD_PLACE", "0") == "1";
        std::string at = ours ? vr.place() : "Steam's place";
        if (probe) say("log %s: placed at %s", route.c_str(), at.c_str());
        return 0;
    }

    void typed(const char* bytes, size_t n, const char* from) {
        events++;
        if (probe) {
            std::string shown;
            for (size_t i = 0; i < n; i++) shown += (unsigned char)bytes[i] < 0x20 ? '.' : bytes[i];
            say("log %s: char event %d: %s \"%s\" (%s)", route.c_str(), events, hexOf(bytes, n).c_str(), shown.c_str(), from);
        }
        else if (n > 0) say("text %s", hexOf(bytes, n).c_str());
    }

    void closed(const char* why) {
        if (open && closedBy.empty()) closedBy = why;
        open = false;
    }

    // own: off the queue this route's text comes on
    void event(const vr::VREvent_t& ev, bool own, const char* queue) {
        vr::VREvent_Keyboard_t k;   // a copy: VREvent_t is packed to 4 bytes on Linux, its 64 bit members are not aligned
        std::memcpy(&k, (const char*)&ev + offsetof(vr::VREvent_t, data), sizeof k);
        const char* name = nullptr;
        switch (ev.eventType) {
            case vr::VREvent_KeyboardCharInput: {
                size_t n = strnlen(k.cNewInput, sizeof k.cNewInput);
                char from[96];
                std::snprintf(from, sizeof from, "%s events, token %s, overlay 0x%llx", queue, k.uUserValue == kUser ? "ours" : "not ours",
                              (unsigned long long)k.overlayHandle);
                if (own || probe) typed(k.cNewInput, n, from);
                return;
            }
            case vr::VREvent_KeyboardClosed: name = "KeyboardClosed"; break;
            case vr::VREvent_KeyboardDone: name = "KeyboardDone"; break;
            case vr::VREvent_KeyboardOpened_Global: name = "KeyboardOpened_Global"; break;
            case vr::VREvent_KeyboardClosed_Global: name = "KeyboardClosed_Global"; break;
            case vr::VREvent_Quit: name = "Quit"; break;
            default: return;
        }
        if (probe) say("log %s: %s (%s events, overlay 0x%llx)", route.c_str(), name, queue, (unsigned long long)k.overlayHandle);
        if (ev.eventType == vr::VREvent_KeyboardOpened_Global) return;
        if (ev.eventType == vr::VREvent_Quit) closed("SteamVR quit");
        else if (ev.eventType == vr::VREvent_KeyboardClosed_Global) {
            vr::VROverlayHandle_t whose = route == "overlay" ? vr.mine : vr::k_ulOverlayHandleInvalid;
            if (!inWindow() && k.overlayHandle == whose) closed(name);
        }
        else if (own) closed(name);
    }

    void step() {
        vr::VREvent_t ev;
        while (vr.sys && vr.sys->PollNextEvent(&ev, sizeof ev)) event(ev, route == "app", "the app's");
        while (vr.ov && vr.mine != vr::k_ulOverlayHandleInvalid && vr.ov->PollNextOverlayEvent(vr.mine, &ev, sizeof ev))
            event(ev, route == "overlay", "our overlay's");
        while (win.dpy && win.pending(win.dpy) > 0) {
            XEvent x;
            win.next(win.dpy, &x);
            if (route == "keys" && (x.type == KeyPress || x.type == KeyRelease)) key(x.xkey);
            else if (route == "keys" && (x.type == FocusIn || x.type == FocusOut)) {
                for (Win::Down& d : win.down) d.code = 0;   // the client lets go of them
                say("focus %d", x.type == FocusIn);
            }
            else if (x.type == KeyPress) {
                char raw[32];
                KeySym sym = 0;
                win.lookup(&x.xkey, raw, sizeof raw, &sym, nullptr);
                std::string t = keysymText(sym, win.toUtf32);
                char from[48];
                std::snprintf(from, sizeof from, "our window, keysym 0x%lx", (unsigned long)sym);
                if (!t.empty() || probe) typed(t.data(), t.size(), from);
            }
            else if (x.type == MappingNotify) win.refresh(&x.xmapping);
            else if (probe && (x.type == FocusIn || x.type == FocusOut))
                say("log window: our window %s the keyboard focus", x.type == FocusIn ? "has" : "lost");
        }
        if (route == "keys" && vr.ov) fullKeyboard();
        int v = vr.visible();
        if (v != visible) {
            if (probe) say("log %s: Steam's keyboard %s", route.c_str(), v < 0 ? "has no overlay SteamVR knows" : v ? "is visible" : "is not visible");
            else if (v >= 0) say("visible %d", v);
            if (v == 0) brief = visible == 1 && nowS() - visibleS < 0.5;
            visible = v;
            visibleS = nowS();
            // Nobody else says when the window route's is closed
            if (v == 0 && (route == "window" ? wasVisible : steams)) closed("it is gone");
            wasVisible |= v == 1;
        }
        // Closed with its check mark it is gone, and now and then no event says so. Another keyboard may be up in its
        // place, and takes a moment to come when Steam's only flashed by
        if (route == "overlay" && !probe
            && gone.away(v == 1 || vr.other() || vr.shown(kPanel) == 1, vr.ov->IsDashboardVisible(), nowS(), brief ? 1 : 0.25)) {
            hidden = true;
            closed("it is gone");
        }
        if (route == "keys" && v == 1 && !steams && nowS() - visibleS > kSteamsS) {
            steams = true;
            say("steams");
        }
    }

    // Route keys: the dashboard Steam brings up goes once the keyboard is up, and one that doesn't come up, or goes
    // with the dashboard, is said: the client opens its own
    void fullKeyboard() {
        double now = nowS();
        if (dash.armed ? now - panelS < 0.03 : now - panelS < 0.1) return;
        panelS = now;
        int p = vr.shown(kPanel);
        bool board = vr.ov->IsDashboardVisible();
        if (p >= 0 && p != panelSeen) say("panel %d", p);
        panelSeen = p;
        if (dash.close(board, p, now)) {
            screen::hideDashboard();
            say("dash %d", dash.tries);
        }
        const char* why = nullptr;
        if (panel.away(p == 1, board, now, 0.5)) {
            if (keyed || dash.tries == 0 || now - dash.last > 1.5) closed("hidden on the keyboard");
            else why = "Full Keyboard went with the dashboard";
        }
        else if (p == 0 && !panel.was && !keyed && !steams && now - startS > kPanelWaitS) {
            why = "Full Keyboard didn't come up";
            if (dash.armed && board) screen::hideDashboard();
        }
        if (why && open) say("busy %s", why);
        if (why) closed(why);
        hidden |= !open;
    }

    void end() {
        if ((open || hidden) && inWindow()) {   // hidden: or Steam takes it for open, and the next call for nothing
            std::string why;
            steamUrl("steam://close/keyboard", why);
        }
        else if (open || hidden) vr.ov->HideKeyboard();
        open = false;
        win.shut();
    }
};

// Whether the client has let go of us. Waits ms for it, or for something on xfd
bool letGo(int ms = 5, int xfd = -1) {
    struct pollfd p[2] = { { STDIN_FILENO, POLLIN, 0 }, { xfd, POLLIN, 0 } };
    char c;
    return poll(p, 2, ms) > 0 && p[0].revents && read(STDIN_FILENO, &c, 1) <= 0;
}

int probeAll(Vr& vr, const std::string& noVr) {
    static const char* const ROUTES[] = { "overlay", "app", "window" };
    double each = std::atof(getEnv("MLXR_STEAM_KEYBOARD_PROBE_S", "12").c_str());
    if (each <= 0) each = 12;
    for (int i = 0; i < 3; i++) {
        std::string route = ROUTES[i], why;
        if (route != "window" && !vr.ov) {
            say("log %s: not tried: %s", route.c_str(), noVr.c_str());
            continue;
        }
        say("note Keyboard test %d of 3: type a, b, c, an emoji and Enter", i + 1);
        Opening o(vr, route, true);
        double at = nowS();
        int res = o.start(why);
        say("log %s: the call %s%s%s", route.c_str(), res == 0 ? "went through" : "was refused", res ? ": " : "", why.c_str());
        bool gone = false;
        while (res == 0 && !gone && nowS() - at < each) {
            gone = letGo();
            bool was = o.open;
            o.step();
            if (was && !o.open) say("log %s: closed from Steam's side after %.1f s: %s", route.c_str(), nowS() - at, o.closedBy.c_str());
        }
        if (res == 0 && o.open) say("log %s: closing it", route.c_str());
        o.end();
        // What closing it brings
        for (double t = nowS(); res == 0 && !gone && nowS() - t < 1.5;) {
            gone = letGo();
            o.step();
        }
        say("log %s: result: %s, %s, %d char events", route.c_str(), res == 0 ? "opened" : "refused",
            o.wasVisible ? "seen visible" : "never seen visible", o.events);
        if (gone) return 0;
    }
    say("log done");
    say("note Keyboard test done");
    return 0;
}

}  // namespace

void DashWatch::start(bool open, double now) {
    armed = !open;
    up = -1;
    until = now + 4;
    tries = 0;
    last = 0;
}

bool DashWatch::close(bool open, int keyboard, double now) {
    if (keyboard == 1 && up < 0) {
        up = now;
        until = now + 3;
    }
    if (now >= until || tries >= 3) armed = false;
    if (keyboard >= 0 && (up < 0 || now - up < 0.15)) return false;
    if (!armed || !open || (tries > 0 && now - last < 0.6)) return false;
    tries++;
    last = now;
    return true;
}

bool AwayWatch::away(bool visible, bool dashboard, double now, double after) {
    was |= visible;
    if (visible || dashboard || !was) since = -1;
    else if (since < 0) since = now;
    return since >= 0 && now - since >= after;
}

std::string hexOf(const char* bytes, size_t n) {
    static const char H[] = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) {
        s += H[(unsigned char)bytes[i] >> 4];
        s += H[(unsigned char)bytes[i] & 15];
    }
    return s;
}

void placeFor(const float head[3][4], float out[3][4]) {
    const float ahead = 0.70f, below = 0.45f, back = 0.60f;   // metres, and radians it leans away
    // The way the head faces, level; the top of the head's way when it looks straight up or down
    float x = -head[0][2], z = -head[2][2];
    float n = std::sqrt(x * x + z * z);
    if (n < 0.2f) {
        float s = head[1][2] > 0 ? 1.0f : -1.0f;   // looking down: up points ahead
        x = s * head[0][1];
        z = s * head[2][1];
        n = std::sqrt(x * x + z * z);
    }
    if (n < 1e-3f) {
        x = 0;
        z = -1;
        n = 1;
    }
    x /= n;
    z /= n;
    // Its z axis to the head and up, its y away and up
    float c = std::cos(back), s = std::sin(back);
    const float r[3][3] = { { -z, x * s, -x * c }, { 0, c, s }, { x, z * s, -z * c } };
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) out[i][j] = r[i][j];
    }
    out[0][3] = head[0][3] + x * ahead;
    out[1][3] = head[1][3] - below;
    out[2][3] = head[2][3] + z * ahead;
}

std::string keysymText(unsigned long k, uint32_t (*toUtf32)(uint32_t)) {
    switch (k) {
        case XK_BackSpace: return "\b";
        case XK_Tab: return "\t";
        case XK_Return: case XK_KP_Enter: return "\n";
        case XK_Escape: return "\x1b";
        case XK_Left: return "\x1b[D";
        case XK_Up: return "\x1b[A";
        case XK_Right: return "\x1b[C";
        case XK_Down: return "\x1b[B";
        case XK_Home: return "\x1b[H";
        case XK_End: return "\x1b[F";
        case XK_Delete: return "\x1b[3~";
        default: break;
    }
    uint32_t c = toUtf32 ? toUtf32((uint32_t)k) : (k >= 0x20 && k < 0x7F) || (k >= 0xA0 && k <= 0xFF) ? (uint32_t)k
               : (k >= 0x01000100 && k <= 0x0110FFFF) ? (uint32_t)k - 0x01000000 : 0;
    if (c < 0x20 || c == 0x7F || c > 0x10FFFF) return "";
    std::string s;
    if (c < 0x80) s += (char)c;
    else if (c < 0x800) (s += (char)(0xC0 | c >> 6)) += (char)(0x80 | (c & 63));
    else if (c < 0x10000) ((s += (char)(0xE0 | c >> 12)) += (char)(0x80 | (c >> 6 & 63))) += (char)(0x80 | (c & 63));
    else (((s += (char)(0xF0 | c >> 18)) += (char)(0x80 | (c >> 12 & 63))) += (char)(0x80 | (c >> 6 & 63))) += (char)(0x80 | (c & 63));
    return s;
}

int keysymKey(unsigned long k) {
    if (k >= XK_F1 && k <= XK_F24) return 0x70 + (int)(k - XK_F1);
    switch (k) {
        case XK_BackSpace: return 0x08;
        case XK_Tab: case XK_ISO_Left_Tab: return 0x09;
        case XK_Return: case XK_KP_Enter: return 0x0D;
        case XK_Pause: return 0x13;
        case XK_Escape: return 0x1B;
        case XK_Page_Up: return 0x21;
        case XK_Page_Down: return 0x22;
        case XK_End: return 0x23;
        case XK_Home: return 0x24;
        case XK_Left: return 0x25;
        case XK_Up: return 0x26;
        case XK_Right: return 0x27;
        case XK_Down: return 0x28;
        case XK_Print: return 0x2C;
        case XK_Insert: return 0x2D;
        case XK_Delete: return 0x2E;
        case XK_Super_L: return 0x5B;
        case XK_Super_R: return 0x5C;
        case XK_Menu: return 0x5D;
        case XK_Scroll_Lock: return 0x91;
        case XK_Shift_L: return 0xA0;
        case XK_Shift_R: return 0xA1;
        case XK_Control_L: return 0xA2;
        case XK_Control_R: return 0xA3;
        case XK_Alt_L: case XK_Meta_L: return 0xA4;
        case XK_Alt_R: case XK_Meta_R: return 0xA5;
        case 0x1008FF12: return 0xAD;   // XF86's volume and media keys
        case 0x1008FF11: return 0xAE;
        case 0x1008FF13: return 0xAF;
        case 0x1008FF17: return 0xB0;
        case 0x1008FF16: return 0xB1;
        case 0x1008FF15: return 0xB2;
        case 0x1008FF14: return 0xB3;
        default: return 0;
    }
}

int stateMods(unsigned s) {
    return (s & ShiftMask ? 1 : 0) | (s & ControlMask ? 2 : 0) | (s & Mod1Mask ? 4 : 0) | (s & Mod4Mask ? 8 : 0);
}

char chordChar(char c, unsigned s) {
    return (s & LockMask) && !(s & ShiftMask) && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

int run(const std::vector<std::string>& args) {
    std::string route = args.empty() ? "" : args[0];
    if (route != "overlay" && route != "app" && route != "window" && route != "keys" && route != "probe") {
        std::fprintf(stderr, "usage: mlxr-frame-tools steam-keyboard overlay|app|window|keys|probe\n");
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, nullptr);
    // The lines have the pipe to themselves: what SteamVR's library prints goes to stderr
    // (and steam's command doesn't get it, or the client would wait for that one's end)
    g_out = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    if (g_out < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) return 1;

    Vr vr;
    std::string why;
    bool haveVr = vr.start(why);
    int code = 0;
    if (route == "probe") {
        say("log SteamVR: %s", haveVr ? "connected as an overlay application" : why.c_str());
        if (!haveVr) vr.stop();
        code = probeAll(vr, why);
    }
    // The window's routes only watch SteamVR, to see the keyboard close
    else if (!haveVr && route != "window" && route != "keys") {
        say("fail %s", why.c_str());
        code = 1;
    }
    else {
        if (!haveVr) vr.stop();
        Opening o(vr, route, false);
        int res = o.start(why);
        if (res != 0) {
            say("%s %s", res == 2 ? "busy" : "fail", why.c_str());
            code = 1;
        }
        else {
            say("open");
            bool gone = false;
            double at = nowS();
            // Let go of: straight to closing it. A step may wait on Steam for the dashboard, and the client stops us soon
            // Full Keyboard may stay up for the whole stream. Keys wake it at once
            while (o.open && !(gone = letGo(o.win.fd < 0 || o.dash.armed ? 15 : 50, o.win.fd))) o.step();
            // Closed as it opened, another keyboard may be in its place: then it is over once that one has gone too
            double last = nowS(), wait = last - at < 1.5 ? 1.0 : 0.0;
            for (bool said = false; !gone && nowS() - last < wait; gone = letGo()) {
                const char* by = vr.other();
                if (!by) continue;
                if (!said) say("other %s", by);
                said = true;
                last = nowS();
                wait = 0.3;
            }
            if (!o.closedBy.empty()) say("closed %s", o.closedBy.c_str());
        }
        o.end();
    }
    vr.stop();
    return code;
}

}  // namespace steamkb
}  // namespace mlxr
