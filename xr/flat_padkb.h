// Moonlight XR Native (1.4.0, lane flat-click): the on-screen keyboard from the Frame's controllers in SteamVR's laser
// mode. In the flat window the Frame's controllers reach the app as Steam Input's pad (28de:11e0 or 28de:11ff); with
// SteamVR's laser on (no grip), the owner's pad tester saw only the right stick and Y come through, and with the grip
// (gamepad mode) every button as an Xbox pad's. Y is the button VR's pointer mode shows the keyboard with
// (xr/core/xr_bind.c: B(RIGHT_Y) app:keyboard). So a Y press is the keyboard's (shown or hidden, the PC gets neither
// the press nor its release) when SteamVR's laser is over the window and the pad doesn't look like gamepad mode (no
// other face button from it lately); otherwise it is the PC's, as before. Y only: VR's bindings.ini moves VR's
// keyboard button, not this one. No SDL, no OpenVR (tests/flatlaser/test_flat_padkb.c). GPLv3.
#pragma once

#include <stdint.h>

#define FLATPADKB_HOVER_MS 400      // SteamVR said its laser was over the window this recently (idle: asked every 250 ms)
#define FLATPADKB_GAMEPAD_MS 5000   // another face button from the pad this recently: gamepad mode

// SDL's face buttons (SDL_CONTROLLER_BUTTON_A .. _Y)
enum { FLATPADKB_A = 0, FLATPADKB_B = 1, FLATPADKB_X = 2, FLATPADKB_Y = 3 };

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
    FLATPADKB_WHY_GAMEPAD,       // another face button came from the pad lately
};

typedef struct FlatPadKb {
    int64_t otherMs;    // another face button went down then
    int haveOther;
    int held;           // the keyboard's button is down and toggled
} FlatPadKb;

// A button of the Frame's pad going down or up. kbButton: the keyboard's (FLATPADKB_Y; -1 none). hoverAgoMs: how
// long ago SteamVR said its laser was over the window (flatlaser_hover_ago: -1 unknown). Returns FLATPADKB_PC,
// _TOGGLE or _KEEP; *why FLATPADKB_WHY_ (may be NULL).
int flatpadkb_button(FlatPadKb* s, int button, int down, int kbButton, int64_t nowMs, int64_t hoverAgoMs, int* why);
const char* flatpadkb_why(int why);
