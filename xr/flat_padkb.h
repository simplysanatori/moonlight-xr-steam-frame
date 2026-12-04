// Moonlight XR Native (1.4.0, lane flat-click): the on-screen keyboard from the Frame's controllers in SteamVR's laser
// mode. In the flat window the Frame's controllers reach the app as Steam Input's pad (28de:11e0 or 28de:11ff). The
// owner switches between SteamVR's laser mode and gamepad mode with a grip press; SteamVR logs each switch
// (vrcompositor: Add/RemoveSystemBehaviorFlag SystemBehaviorFlag_LaserMouse, ..._GamepadMode_Right). Matched against
// those, the Dev 17 headset logs (lane flatfix2, 2026-12-04, 4 sessions) show what the pad sends in each: in laser
// mode only Y (41 presses) and Start (1); in gamepad mode everything (Y 65, X 45, A 25, B 15, the d-pad, shoulders,
// triggers, Start, Back). gamescope's pointer moved and clicked only in laser mode (59 clicks, none in gamepad mode).
// SteamVR's IsHoverTargetOverlay kept saying yes in gamepad mode, and its laser owner (GetPrimaryDashboardDevice)
// stayed the right hand in most gamepad stretches, so neither tells the modes apart.
//
// So a Y press is the keyboard's (shown or hidden, the PC gets neither the press nor its release) only when all of:
//  - SteamVR's laser is over the window (IsHoverTargetOverlay in the last FLATPADKB_HOVER_MS);
//  - gamescope's pointer moved or clicked in the last FLATPADKB_POINTER_MS (SteamVR's laser mouse only drives it in
//    laser mode), and more than FLATPADKB_GRIP_SETTLE_MS after the last grip press SteamVR reported (a switch either
//    way: until the pointer moves again, gamepad mode is assumed);
//  - nothing but Y or Start came from the pad in the last FLATPADKB_GAMEPAD_MS (any other button or a trigger past
//    half is gamepad mode's).
// Otherwise it goes to the PC, untouched. Y only: VR's bindings.ini moves VR's keyboard button, not this one. No SDL,
// no OpenVR (tests/flatlaser/test_flat_padkb.c). GPLv3.
#pragma once

#include <stdint.h>

#define FLATPADKB_HOVER_MS 400      // SteamVR said its laser was over the window this recently (idle: asked every 250 ms)
#define FLATPADKB_POINTER_MS 3000   // gamescope's pointer moved this recently: SteamVR's laser mouse is live
#define FLATPADKB_GAMEPAD_MS 5000   // a button only gamepad mode sends came from the pad this recently
#define FLATPADKB_GRIP_SETTLE_MS 200 // a pointer event this soon after a grip press may be the switch's own: not counted

// SDL's buttons (SDL_CONTROLLER_BUTTON_*) the rule names
enum { FLATPADKB_A = 0, FLATPADKB_B = 1, FLATPADKB_X = 2, FLATPADKB_Y = 3, FLATPADKB_START = 6 };
// A trigger past half (not an SDL button: the pad thread's edge, xr/flat_padkb.c only counts it)
#define FLATPADKB_TRIGGER 64

// What a button of the Frame's pad does
enum {
    FLATPADKB_PC = 0,    // the PC's, as before
    FLATPADKB_TOGGLE,    // the keyboard shown or hidden; kept from the PC
    FLATPADKB_KEEP,      // the release of a press that toggled: kept from the PC too
};

// Why (for the log)
enum {
    FLATPADKB_WHY_KEYBOARD = 0,  // toggled
    FLATPADKB_WHY_OTHER,         // not the keyboard's button (or its release)
    FLATPADKB_WHY_NO_LASER,      // SteamVR not joined, or the window's panel not found
    FLATPADKB_WHY_OFF_WINDOW,    // SteamVR's laser isn't over the window
    FLATPADKB_WHY_GAMEPAD,       // a button only gamepad mode sends came from the pad lately
    FLATPADKB_WHY_POINTER_STILL, // gamescope's pointer hasn't moved lately (SteamVR's laser mouse off)
    FLATPADKB_WHY_GRIP,          // a grip press since gamescope's pointer last moved (switched modes)
};

// What SteamVR and gamescope said, as ages in ms (-1 unknown or never)
typedef struct FlatPadKbLaser {
    int64_t hoverAgoMs;     // SteamVR's laser over the window (flatlaser_hover_ago; -1 not joined or no panel)
    int64_t pointerAgoMs;   // gamescope's pointer moved or clicked over the window (-1 never)
    int64_t gripAgoMs;      // a grip press from SteamVR's events (-1 none seen)
} FlatPadKbLaser;

typedef struct FlatPadKb {
    int64_t otherMs;    // a gamepad-mode-only button went down then
    int haveOther;
    int held;           // the keyboard's button is down and toggled
} FlatPadKb;

// A button of the Frame's pad going down or up (FLATPADKB_TRIGGER: a trigger past half, down only). kbButton: the
// keyboard's (FLATPADKB_Y; -1 none). Returns FLATPADKB_PC, _TOGGLE or _KEEP; *why FLATPADKB_WHY_ (may be NULL).
int flatpadkb_button(FlatPadKb* s, int button, int down, int kbButton, int64_t nowMs, const FlatPadKbLaser* laser,
                     int* why);
const char* flatpadkb_why(int why);
