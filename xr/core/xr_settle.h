// Native (lane hover-line): a quad that takes over another's place in the
// frame's list of quads, put up in steps SteamVR cannot mix into a long line.
//
// SteamVR's OpenXR runtime makes the i-th quad of each xrEndFrame the overlay
// "openxr_quadlayer_<i>", and sets that overlay's transform, texture with its
// rect, width, texel aspect and visibility in calls of their own. The
// compositor takes each when it next reads it, and an overlay's texture can
// miss its latch. The height is not sent: it is the width times the texture
// rect's shape over the texel aspect. So for a refresh or two after a place
// changes hands, one quad's width or shape can be drawn with another's pose:
// a bar button's width with the beam's aspect is a beam 27 m long.
//
// The rule here: a quad goes in as asked only when no mix of it with what the
// place held over the last SETTLE_LATE frames sticks out of what was asked for.
// Until then the place first shrinks what it held, then holds the new quad
// small, each for as long as an old value can still be drawn.
//
// Plain arithmetic, no OpenXR calls and no context (tests/xrcore/test_settle.c).

#ifndef XR_SETTLE_H
#define XR_SETTLE_H

#include "xr_math.h"

// How many frames late any one of an overlay's values may be drawn
#define SETTLE_LATE 2
// How far a mix may stick out of what was asked for, metres, and the size
// under which one is let be wherever it lands. The beam gets more: its length
// changes on its own as the ray crosses the picture.
#define SETTLE_STRAY_M 0.08f
#define SETTLE_BEAM_STRAY_M 0.15f
// The width of a quad held small. The beam's aspect makes 5 mm of it at the
// most, from any other quad's shape.
#define SETTLE_SMALL_W 1e-5f

// What a quad is, to the settle: the picture's own (never touched), the
// pointer's beam, anything else
#define SETTLE_BASE 0
#define SETTLE_QUAD 1
#define SETTLE_BEAM 2

// What goes in a place this frame
#define SETTLE_AS_ASKED 0
#define SETTLE_EASED 1     // the beam, part of its length
#define SETTLE_SMALL 2     // the quad asked for, small
#define SETTLE_LAST_SMALL 3 // the quad the place held, small

typedef struct {
    XrCompositionLayerQuad quad;
    int kind;
} SettleQuad;

// One place in the list. was[0] is what its overlay was last given, was[1] the
// frame before. Zeroed, it is an overlay SteamVR has not made yet.
typedef struct {
    int used;
    SettleQuad was[SETTLE_LATE];
} SettlePlace;

// The longest side a mix of these four quads' values is drawn with, and its
// size; 0 where the texture is an overlay's that never had one
float settleMix(const XrCompositionLayerQuad* width, const XrCompositionLayerQuad* texture,
                const XrCompositionLayerQuad* aspect, float* w, float* h);

// How far a w x h quad at a pose sticks out of another quad, metres: the
// furthest of its corners. Large when the two are in different spaces.
float settleStray(XrPosef pose, XrSpace space, float w, float h, const XrCompositionLayerQuad* in);

// One frame of a place a quad is asked for in. lastAlive: the swapchain the
// place last held can still be named. easeBeam: a beam whose own length jumps
// is stepped too. Fills put with the quad to submit and says which it is.
int settleStep(SettlePlace* p, const XrCompositionLayerQuad* ask, int kind, int lastAlive, int easeBeam,
               XrCompositionLayerQuad* put);

// Native (lane deck-160): a place's quad as it went in, unsettled, so that a settle begun later knows what
// the place held
void settleNote(SettlePlace* p, const XrCompositionLayerQuad* put, int kind);

// Whether a place still has something of a size in it, so it goes in once more,
// small, before it is left out: SteamVR then hides an overlay with no size for
// the next quad there to be mixed with, or to come up as for a frame
int settleHolds(const SettlePlace* p);

// One frame of a place nothing is asked for in. leave: it is left out of the
// frame. Otherwise put is what it held, small, to submit.
void settleRest(SettlePlace* p, int leave, XrCompositionLayerQuad* put);

#endif
