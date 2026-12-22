// Native (lane sbs-ipd): 3D that follows the viewer's eye distance, [3d] ipd_aware.
//
// The eye distance (IPD) is the distance between the two xrLocateViews poses. It follows the headset's dial while
// it turns and OpenXR has no event for it, so it is read every frame and steadied here.
//
// A point the two eyes see p metres apart on the screen, the right eye's to the right, looks behind the screen;
// at p = IPD the eyes are parallel (it looks infinitely far), and past that they would have to turn outward. How
// far the screen is does not come into it: the eyes turn outward past the same p at any distance (the distance
// only says by how many degrees). How deep a point looks depends on p / IPD alone, for one screen and seat.
//
// Plain arithmetic, no context (tests/xrcore/test_ipd.c).

#ifndef XR_IPD_H
#define XR_IPD_H

#include <stdint.h>

// The IPD the 3D's strength is made for, and what stands in until the headset's is read
#define IPD_NOMINAL_M 0.063f
// What is taken for an eye distance at all
#define IPD_MIN_M 0.045f
#define IPD_MAX_M 0.085f
// The last frames averaged, and how many of the highest and of the lowest are left out of it
#define IPD_FRAMES 10
#define IPD_TRIM 2
// The value in use moves when the average has been this far from it for this long, and then over this long
#define IPD_MOVE_M 0.0003f
#define IPD_HOLD_NS 150000000LL
#define IPD_EASE_NS 50000000LL
// Frames without a good read for longer than this (the headset off): the average starts again
#define IPD_GAP_NS 500000000LL
// A change is said (the log) once it has stood this long, not at every step of the dial
#define IPD_SAY_NS 1000000000LL

// Zeroed to start with
typedef struct {
    float ring[IPD_FRAMES];
    int count, next;
    int64_t goodNs;       // the last good read
    float from, to;       // the ease under way, and what it goes to; to 0 until there is an average
    int64_t movedNs;      // when it began
    int away;             // the average is over (1) or under (-1) to by more than IPD_MOVE_M
    int64_t awayNs;       // since when
    float said;
} IpdTrack;

// One frame's read: valid only for a tracked pose of both eyes. Returns 1 when the value in use is one to log: the
// first, and a change that has come to rest.
int ipdStep(IpdTrack* t, int valid, float metres, int64_t now);
// The value in use, metres; 0 before the first
float ipdInUse(const IpdTrack* t, int64_t now);

// The far end's disparity on the screen, metres: what the furthest depth (0) is put apart by, at a separation (a
// fraction of the picture's width, each eye's) and a convergence (0..1), with the whole picture shownWidth wide
// (the screen's width, times the zoom)
float ipdFarDisparity(float separation, float convergence, float shownWidth);
// The separation for this viewer: scaled by the IPD over IPD_NOMINAL_M, then held where the far end's disparity is
// the IPD. ipd 0: IPD_NOMINAL_M.
float ipdSeparation(float separation, float convergence, float shownWidth, float ipd);
// A pair the PC drew, moved apart by shift (a fraction of the width, each eye's): held where the move alone is the
// IPD. What the pair itself holds is not known. Moved together (shift under 0) it is left alone.
float ipdPairShift(float shift, float shownWidth, float ipd);

#endif
