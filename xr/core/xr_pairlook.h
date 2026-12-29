// Native (lane detect-160): whether the PC's picture looks like a side by side or a top-bottom 3D pair while it is
// shown as a 2D one, from the 32x32 copy of the frame the letterbox detector reads back (xr_ambilight.c). The two
// halves of the frame are compared as two small luma grids: a pair is the same picture twice, moved sideways a little
// here and there. It only ever leads to a notice, so everything in doubt counts as not a pair.
//
// Plain logic, no context and no clock of its own (tests/xrcore/test_pairlook.c); xr_depth.c holds the stream's.

#ifndef XR_PAIRLOOK_H
#define XR_PAIRLOOK_H

#include <stdint.h>

#define PAIR_LOOK_GRID 32     // the copy, cells a side (AMBI_SAMPLE_TEX)

// What two halves are to each other
#define PAIR_LOOK_UNSURE -1   // nearly empty, the very same picture twice, or its own mirror image
#define PAIR_LOOK_NO 0
#define PAIR_LOOK_YES 1

// Two halves of one frame, w x h cells each, rows top first, luma 0..255; above when a is over b, else a is left of b
int pairLookHalves(const float* a, const float* b, int w, int h, int above);

// How often it looks: every two seconds for the first few, then twice a minute, or two seconds after a look that
// found a pair in a new picture. Said once so many different pictures in a row have been one.
#define PAIR_LOOK_SOON_NS 2000000000LL
#define PAIR_LOOK_LATER_NS 30000000000LL
#define PAIR_LOOK_FIRST 10
#define PAIR_LOOK_AGREE 4

// One stream. Zeroed: nothing looked at yet, the first look due at once.
typedef struct {
    int quiet;       // said, or the user has picked a 3D source: nothing more this stream
    int looks;
    int kind, run;   // the STEREO_SOURCE_* the last pictures were a pair of, and how many of them
    int64_t nextNs;
    float last[PAIR_LOOK_GRID * PAIR_LOOK_GRID];   // the last picture counted: the next one has to be another
} PairWatch;

int pairWatchDue(const PairWatch* w, int64_t now);
// One look, at the copy as RGBA8, rows top first. STEREO_SOURCE_SBS or _TB once, when it is to be said, else 0.
int pairWatchLook(PairWatch* w, int64_t now, const unsigned char* rgba);

// Whether a pair in a frame of this size has a full size picture for each eye ([3d] sbs_full)
int pairLooksFull(int source, int frameW, int frameH);

#endif
