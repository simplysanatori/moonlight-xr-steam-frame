// The PC Keys sheet on a wrist (PC Keys position on On wrist): which side of the wrist it is on, whose
// the pressing trigger is while the ray is on it, and when a press on it counts. Where it is and when it faces
// the eyes is xr_statswrist.h's. Plain logic, no OpenXR calls (tests/xrcore/test_wristkeys.c).
//
// The press rule is Moonlight XR's (its xr_deck.h, deckStep): the same ray down and up on the same cell.
//
// GPLv3.
#ifndef XR_WRISTKEYS_H
#define XR_WRISTKEYS_H

#include "xr_statswrist.h"

// [vr] pc_keys_position
#define PC_KEYS_PANEL 0
#define PC_KEYS_WRIST 1
#define PC_KEYS_FLOAT 2   // native (lane pckeys-160): open beside the picture, or where a grip left it

// [vr] pc_keys_wrist: whose wrist it is on, numbered as the hands are. The other controller presses it.
#define PC_KEYS_WRIST_LEFT 0
#define PC_KEYS_WRIST_RIGHT 1

// The sheet's width, along the arm: a pixel of it is 0.234 mm, so its smallest text (19 px) is 4.5 mm where
// the stats' (15 px of 0.288 mm) is 4.3
#define WRIST_KEYS_W 0.24f
// Further up the arm than the stats, clear of the controller, whose model is drawn over it
#define WRIST_KEYS_UP 0.02f

// The back of the wrist, or the inside while the stats are on the back of that wrist (they are on the left one)
int wristKeysSide(int statsOnWrist, int statsSide);
// A place on the left controller as the same one on the right: the other way round, not the writing
XrPosef wristKeysMirror(XrPosef local);

// The pressing trigger, 0 to 1: let go under REST, and pulled for something else from HELD
#define WRIST_KEYS_REST 0.10f
#define WRIST_KEYS_HELD 0.25f

typedef struct {
    int elsewhere;   // pulled off the sheet, or slid off it since: the sheet has no ray until it is let go
    int mine;        // pulled on the sheet: kept from the game until it is let go
    int down;        // the trigger as wristKeysPress last had it
    int pressed;     // the zone it went down on, plus 1
} WristKeysPress;

// A frame: over, the ray was on the sheet as last drawn, and how far the trigger is pulled. Returns whether
// the trigger is the sheet's, and so nobody else's.
int wristKeysHold(WristKeysPress* p, int over, float trigger);
// A frame, after it: the zone the ray is on (-1 for none, or a ray not to be trusted) and whether the trigger
// is down. Returns the zone pressed, as the trigger comes up on the one it went down on, else -1.
int wristKeysPress(WristKeysPress* p, int zone, int down);

#endif
