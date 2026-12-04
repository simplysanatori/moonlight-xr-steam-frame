// Moonlight XR Native (1.4.0, lane flat-click): Flat's click assist, for the PC's mouse under the window's laser.
// A double click with the trigger is hard: the PC wants the second press within its double-click time and within a
// few pixels of the first (Windows: 500 ms, 4 x 4 px; GTK and KDE about 400 ms), and a hand's laser moves more than
// that, the trigger's pull dipping it too. Dev 12 (2560-wide window): down 1271,561; up 244 ms later at 1279,665;
// down again 500 ms after the first at 1289,727 (63 px from the release, 167 px from the first press). So:
//  - a press of the same button within double ms of the last press (down to down), after a release that was a click
//    (not a drag), within snap of the last press's place or of the laser's place at its release, is sent at exactly
//    the last press's place, and the pointer is held there until FLATCLICK_AFTER_MS after its release;
//  - while a button is held the pointer stays at the press's place: for the first hold ms while the laser stays
//    within dead of where it was at the press, after that while the laser stays within late of where it was then; past either it follows
//    the laser (a drag).
// Distances are per mille of the window's width. Nothing is delayed: every button goes out in the step it came in,
// only the place changes. No SDL, no OpenVR (tests/flatlaser/test_flat_click.c). xr/xr_flat_run.inc steps it for the
// PC's mouse only (the keyboard and the Quick Menu keep the laser's own place). GPLv3.
#pragma once

#include <stdint.h>

#define FLATCLICK_DOUBLE_MS 700          // down to down
#define FLATCLICK_SNAP_PERMILLE 35       // 3.5 % of the window's width (90 px at 2560)
#define FLATCLICK_HOLD_MS 300
#define FLATCLICK_DEAD_PERMILLE 45       // a held button's dead zone for the first FLATCLICK_HOLD_MS (115 px at 2560)
#define FLATCLICK_LATE_PERMILLE 10       // ... and after, around the laser's place then
#define FLATCLICK_AFTER_MS 150           // a snapped press's place kept this long after its release
#define FLATCLICK_MIN_PX 3               // the smallest of each distance

typedef struct FlatClickParams {
    int doubleMs, snapPermille, holdMs, deadPermille, latePermille;
} FlatClickParams;

// What a step did (bits)
enum { FLATCLICK_SNAPPED = 1, FLATCLICK_DRAG = 2, FLATCLICK_PRESS = 4, FLATCLICK_RELEASE = 8 };

// Why a press wasn't snapped (FlatClickPress.why)
enum {
    FLATCLICK_WHY_SNAPPED = 0,
    FLATCLICK_WHY_FIRST,        // no press before it (or another button's)
    FLATCLICK_WHY_SLOW,         // more than double ms after the last press
    FLATCLICK_WHY_DRAGGED,      // the last press was a drag, or is still held
    FLATCLICK_WHY_FAR,          // further than snap from the last press and its release
};

// The last press and release, for the log
typedef struct FlatClickPress {
    int why;                   // FLATCLICK_WHY_
    int64_t sinceMs;           // after the last press (down to down; -1 none)
    int toPress, toRelease;    // px from the last press's place and from the laser at its release (-1 none)
    int64_t heldMs;            // at the release: how long it was held
    int travel;                // ... and the laser's furthest from the press's place meanwhile, px
    int dragged;
} FlatClickPress;

typedef struct FlatClick {
    FlatClickParams p;
    int curX, curY;          // the laser's place last given (-1 none)
    unsigned held;           // buttons down (bits 1..3)
    // the pointer held at a place
    int pinned;
    int pinX, pinY, pinButton, pinSnap;
    int64_t pinDownMs;
    int64_t pinUntilMs;      // after its button's release: kept until then (0 while held)
    int downX, downY;        // the laser's place at the press (the pin's, unless it was snapped)
    int anchored, anchorX, anchorY;  // the laser's place at hold ms
    // the last press: its button (0 none), place (as sent), time; the laser at its release; a click when released
    // without a drag
    int lastButton, lastX, lastY, relX, relY;
    int64_t lastDownMs;
    int lastClick, pressDragged, travel;
    unsigned presses, snaps;
    FlatClickPress last;
} FlatClick;

// The defaults (FLATCLICK_*) into p
void flatclick_defaults(FlatClickParams* p);
// Everything forgotten (the parameters kept, the defaults on a zeroed one)
void flatclick_reset(FlatClick* c);
// One pump of the window: (x, y) the laser's place in window pixels this pump (-1: none given), down[b] / up[b] the
// buttons 1..3 that went down / up (a down and an up of one button in one pump: down first), winW the window's
// width. (*ox, *oy): the place to send the PC (-1: none, as x). Returns FLATCLICK_ bits.
int flatclick_step(FlatClick* c, int64_t nowMs, int winW, int x, int y, const int down[4], const int up[4], int* ox,
                   int* oy);
const char* flatclick_why(int why);
