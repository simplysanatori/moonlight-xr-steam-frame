// Wrist glance ([vr] wrist_glance): the time, the headset's battery and how long this stream has been played,
// on a wrist turned toward the face. Which wrist may have it and when it is up; the turn itself is
// xr_statswrist.h's, for a controller and a bare hand alike. No OpenXR calls (tests/xrcore/test_wristglance.c).
//
// The palm's normal from the wrist and two knuckles, the badge above the wrist and the wait before it shows
// are Moonlight XR's (its xr_math.c, wristFacing).
//
// GPLv3.
#ifndef XR_WRISTGLANCE_H
#define XR_WRISTGLANCE_H

#include "xr_statswrist.h"

// The strip's width. Its height follows the clock strip's picture.
#define WRIST_GLANCE_W 0.14f
// A bare hand's palm has to stay toward the eyes this long: a hand passes that way often
#define WRIST_GLANCE_DWELL_NS 220000000LL
// A bare hand's strip, this far above its wrist
#define WRIST_GLANCE_RISE 0.055f
// Nearer than this to a window on the other wrist, the strip stays away; once up it goes only nearer than the second
#define WRIST_GLANCE_CLEAR 0.19f
#define WRIST_GLANCE_CLEAR_UP 0.17f

#define GLANCE_NONE 0
#define GLANCE_CONTROLLER 1
#define GLANCE_HAND 2

typedef struct WristGlance {
    StatsWrist wrist;    // the facing test's own state
    int source;          // GLANCE_, what the wrist was last read from
    int64_t facingNs;    // since when a bare palm has faced the eyes
    int facing;
    int up;
    XrPosef pose;        // of the strip, while up
} WristGlance;

// Whether nothing set for this wrist (0 the left, 1 the right) takes it: the stats (Stats position, while the
// stats are on) or the PC Keys sheet (On wrist, keysWrist whose)
int wristGlanceFree(int hand, int statsPosition, int statsVisible, int keysOnWrist, int keysWrist);
// Where a controller's strip is, in the left controller's aim space or the right's: the inside of the wrist
XrPosef wristGlanceLocal(int hand);
// A bare hand's wrist as a window facing out of the palm, from the wrist and the index and little fingers'
// first knuckles. 0 when the three are in a line.
int wristGlancePalm(XrVector3f wrist, XrVector3f index, XrVector3f little, int right, XrPosef* out);
void wristGlanceReset(WristGlance* g);
// A frame of one wrist. source says what it is read from, live that it is tracked, and aim is the controller's
// pose or wristGlancePalm's. Returns whether the strip is up, at g->pose.
int wristGlanceStep(WristGlance* g, int source, int live, int hand, XrPosef aim, XrVector3f eye, int64_t nowNs);
// Of two wrists, the one that has the strip: the one that had it (-1 for none) while it stays up
int wristGlancePick(int had, int leftUp, int rightUp);
// Far enough from a window at at, the strip up (as it was) or not
int wristGlanceClear(XrPosef strip, XrVector3f at, int up);
// Whole minutes since the stream started, or -1 when there is none
int wristGlanceMinutes(int64_t startNs, int64_t nowNs);

#endif
