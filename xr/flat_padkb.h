// Moonlight XR Native (1.4.0, lane flat-click): the on-screen keyboard from the Frame's controllers in SteamVR's laser
// mode. In the flat window the Frame's controllers reach the app as Steam Input's pad (28de:11e0 or 28de:11ff); with
// SteamVR's laser on (no grip), the owner's pad tester saw only the right stick and Y come through, and with the grip
// (gamepad mode) every button as an Xbox pad's. Y is the button VR's pointer mode shows the keyboard with
// (xr/core/xr_bind.c: B(RIGHT_Y) app:keyboard). So a Y press is the keyboard's (shown or hidden, the PC gets neither
// the press nor its release) when SteamVR's laser is over the window and the pad doesn't look like gamepad mode (no
// other face button from it lately); otherwise it is the PC's, as before. Y only: VR's bindings.ini moves VR's
// keyboard button, not this one. No SDL, no OpenVR (tests/flatlaser/test_flat_padkb.c). GPLv3.
// Native (lane flatbtn): a small table of face button -> action (the keyboard's, and the stats', X by default: the
// owner's Dev 16 log has the Frame's left face button as SDL's X), the same rule for each; a face button with no
// action is the gamepad-mode signal. And the right controller's A read from SteamVR (it never reaches SDL in laser
// mode) as the left mouse button, flatpadkb_aclick.
#pragma once

#include <stdint.h>

#define FLATPADKB_HOVER_MS 400      // SteamVR said its laser was over the window this recently (idle: asked every 250 ms)
#define FLATPADKB_GAMEPAD_MS 5000   // another face button from the pad this recently: gamepad mode
#define FLATPADKB_A_DEBOUNCE_MS 40  // an A press this soon after its last release is a bounce

// SDL's face buttons (SDL_CONTROLLER_BUTTON_A .. _Y)
enum { FLATPADKB_A = 0, FLATPADKB_B = 1, FLATPADKB_X = 2, FLATPADKB_Y = 3, FLATPADKB_FACES = 4 };

// What a face button does in laser mode (the table's entries)
enum {
    FLATPADKB_ACT_NONE = 0,  // the PC's (and a gamepad-mode signal)
    FLATPADKB_ACT_KEYBOARD,  // the on-screen keyboard shown or hidden
    FLATPADKB_ACT_STATS,     // the stats box on or off (the Quick Menu's Stats row)
    FLATPADKB_ACTS
};

// What a button of the Frame's pad does
enum {
    FLATPADKB_PC = 0,    // the PC's, as before
    FLATPADKB_TOGGLE,    // its action (*action); kept from the PC
    FLATPADKB_KEEP,      // the release of a press that toggled: kept from the PC too
};

// Why (for the log)
enum {
    FLATPADKB_WHY_KEYBOARD = 0,  // toggled (SteamVR's laser over the window)
    FLATPADKB_WHY_OTHER,         // a button with no action (or its release)
    FLATPADKB_WHY_NO_LASER,      // SteamVR not joined, or the window's panel not found
    FLATPADKB_WHY_OFF_WINDOW,    // SteamVR's laser isn't over the window
    FLATPADKB_WHY_GAMEPAD,       // another face button came from the pad lately
    FLATPADKB_WHY_TRIGGER,       // (A) the trigger already clicks
    FLATPADKB_WHY_BOUNCE,        // (A) too soon after its release
    FLATPADKB_WHY_RELEASED,      // (A) its release, after a press that clicked
};

typedef struct FlatPadKb {
    int64_t otherMs;    // a face button with no action went down then
    int haveOther;
    unsigned heldMask;  // face buttons down and toggled (their releases kept)
} FlatPadKb;

// The table: map[FLATPADKB_A .. _Y] = FLATPADKB_ACT_. A button with an action that already belongs to an earlier
// button keeps none (one button per action). Defaults: Y the keyboard's, X the stats'.
void flatpadkb_defaults(int map[FLATPADKB_FACES]);
// "a", "b", "x", "y" (any case): the button; "off" or "0": -1 (none); anything else (or NULL/empty): dflt
int flatpadkb_parse(const char* e, int dflt);
// The table from the two choices (-1 none); a clash: the keyboard keeps the button. 1 when they clashed.
int flatpadkb_table(int map[FLATPADKB_FACES], int kbButton, int statsButton);
// The face button with that action, -1 none
int flatpadkb_button_of(const int map[FLATPADKB_FACES], int action);
const char* flatpadkb_button_name(int b);   // "A", "B", "X", "Y", "none"
const char* flatpadkb_action_name(int act); // "the keyboard", "the stats", "nothing"

// A button of the Frame's pad going down or up. map: the table (NULL: none). hoverAgoMs: how long ago SteamVR said
// its laser was over the window (flatlaser_hover_ago: -1 unknown). Returns FLATPADKB_PC, _TOGGLE or _KEEP; *why
// FLATPADKB_WHY_, *action the button's FLATPADKB_ACT_ (either may be NULL).
int flatpadkb_button(FlatPadKb* s, int button, int down, const int* map, int64_t nowMs, int64_t hoverAgoMs, int* why,
                     int* action);
// A face button with no action went down this recently (ms; -1 never): the gamepad-mode signal, for A's click
int64_t flatpadkb_gamepad_ago(const FlatPadKb* s, int64_t nowMs);
const char* flatpadkb_why(int why);

// ---- the right controller's A as the left mouse button (lane flatbtn) ----

typedef struct FlatPadA {
    int down;           // A seen down (as read from SteamVR)
    int clicking;       // the press went out as the left button (its release goes too)
    int64_t upMs;       // its last release (0 none)
} FlatPadA;

enum { FLATPADA_NONE = 0, FLATPADA_DOWN = 1, FLATPADA_UP = 2 };

// A's state now (aDown), whether the trigger (or gamescope's left button) is held, SteamVR's hover (as above) and the
// gamepad-mode signal's age (flatpadkb_gamepad_ago). A press clicks only with the laser over the window in the last
// FLATPADKB_HOVER_MS, no trigger held, no gamepad mode and not a bounce; a press that clicked always gets its release.
// Returns FLATPADA_DOWN, _UP or _NONE (nothing new, or a press that doesn't click: *why says why).
int flatpadkb_aclick(FlatPadA* a, int aDown, int triggerHeld, int64_t nowMs, int64_t hoverAgoMs, int64_t gamepadAgoMs,
                     int* why);
