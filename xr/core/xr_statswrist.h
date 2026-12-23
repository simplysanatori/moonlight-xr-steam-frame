// Where the stats go with Stats position on Left wrist, Right wrist or Both wrists: on that controller like a
// watch face, shown only while it faces the eyes. Plain arithmetic, no OpenXR calls (tests/xrcore/test_statswrist.c).
//
// Ported from Azahar VR's frame_xr/vis/stats_place.{h,cpp} (its Stats Position and Wrist Side).
//
// GPLv3.
#ifndef XR_STATSWRIST_H
#define XR_STATSWRIST_H

#include "xr_math.h"
#include "xr_ray.h"

// [display] stats_position
#define STATS_POS_FRONT 0      // the picture's corner, or where a grip left it
#define STATS_POS_LEFT 1
#define STATS_POS_RIGHT 2
#define STATS_POS_BOTH 3
// Whether a hand's wrist has them: 0 the left, 1 the right
int statsOnWrist(int position, int hand);

// [display] stats_wrist_side: the back of the wrist, read with the forearm across the body and the back of
// the hand toward the eyes, or the palm side, read with the palm turned to the face. One for both wrists.
#define STATS_WRIST_BACK 0
#define STATS_WRIST_INSIDE 1

// The window's width. Azahar VR's is 0.10 m; ours holds more, so it is wider, by what it runs further up
// the arm: its edge by the hand is where Azahar VR's is.
#define STATS_WRIST_W 0.12f
// It comes up within this many degrees of the eyes, and goes past the other
#define STATS_WRIST_SHOW_DEG 35.0f
#define STATS_WRIST_HIDE_DEG 40.0f
// Inside this it is about to come up: its drawing is kept current
#define STATS_WRIST_NEAR_DEG 65.0f
// How long a lost controller's last pose is kept. The window comes and goes in one frame: Azahar VR fades it, and
// SteamVR has no way to fade a layer short of drawing it again each frame.
#define STATS_WRIST_HOLD_NS 250000000LL

// Native (lane deck-160): any window on that wrist, w wide, `up` metres further up the arm than the stats. In
// the left controller's aim space: its middle, +Z its front, +X the way its text reads
XrPosef wristWindowLocal(int side, float w, float up);
XrPosef wristWindowPose(XrPosef leftAim, XrPosef local);
// The stats' own on the left wrist; the right one's is wristKeysMirror's (xr_wristkeys.h)
XrPosef statsWristLocal(int side);
XrPosef statsWristPose(XrPosef leftAim, int side);
// Between the window's front and the way to the eyes, degrees
float statsWristFacingDeg(XrPosef window, XrVector3f eye);
int statsWristFaces(float deg, int shown);

typedef struct StatsWrist {
    PoseHold hold;
    int shown;      // it faces the eyes
    int nearly;      // or nearly
    XrPosef pose;   // of the window, in the space aim is given in
} StatsWrist;

void statsWristReset(StatsWrist* w);
// A frame: live, the controller is tracked and aim is where it is now, the window at local. Returns shown.
int wristWindowStep(StatsWrist* w, int live, XrPosef aim, XrVector3f eye, XrPosef local, int64_t nowNs);

#endif
