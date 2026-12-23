// Native (lane screens-160): [screen] split, one wide stream shown as two or
// three screens. Where the picture is cut, the arrangement round the seat, the
// order the screens are drawn and hit in, and the text config.ini keeps an
// arrangement as. The cuts and the idea of one stack for the drawing and the
// hit test are Moonlight XR's (xr_desktop.c), and so is a curve for each screen.
// Native: a screen keeps its height rather than its width (its width follows
// the shape of its part of the picture), one curve goes for all of them, and
// the default arrangement is screens whose edges meet, flat or curved.
//
// Plain arithmetic, no OpenXR calls and no context (tests/xrcore/test_split.c).

#ifndef XR_SPLIT_H
#define XR_SPLIT_H

#include <stddef.h>
#include "xr_math.h"

// [screen] split: off, two, three, wide-centre
#define SPLIT_OFF 0
#define SPLIT_TWO 1
#define SPLIT_THREE 2
#define SPLIT_WIDE 3
#define SPLIT_MODES 4
#define SPLIT_MAX 3

typedef struct {
    XrPosef pose;
    float height;
} SplitScreen;

typedef struct {
    SplitScreen at[SPLIT_MAX];
    int selected;
} SplitLayout;

// A screen as it is drawn; radius 0 flat, else a cylinder's as the single screen's (xr_math.h screenProject)
typedef struct {
    XrPosef pose;
    float width, height;
    float radius;
} SplitPlace;

// Native (lane looks-160): a screen's radius for a curve of 0..1, 0 for flat. The single screen's sum, off how far
// the screen is from the seat now: four times that at the least curve, that itself at the most, which wraps it round
// the seat.
float splitRadius(XrPosef pose, float curve);

// How many screens a mode has, 1 for off
int splitCount(int mode);
// The screen's part of a picture that many pixels wide: its first column and
// how many. The parts always add up to the picture.
void splitRegion(int mode, int i, int pictureW, int* x, int* w);
// A point across the screen (held to 0..1) onto the whole picture, and a point
// across the picture onto the screen (past 0..1 off it)
float splitU(int mode, int i, int pictureW, float u);
float splitLocalU(int mode, int i, int pictureW, float u);

// The default arrangement for a picture of that shape (width over height), with that curve
void splitArrange(SplitLayout* layout, int mode, float aspect, float curve);
// The whole arrangement turned about the seat until its middle is at a heading
// of yaw radians (positive to the left)
void splitRecentre(SplitLayout* layout, int mode, float yaw);
// The heading of its middle
float splitHeading(const SplitLayout* layout, int mode);

// The screens back to front: the nearest last. Two within SPLIT_LEVEL_M of
// each other go left to right, so an even arrangement never swaps.
#define SPLIT_LEVEL_M 0.005f
void splitOrder(const SplitLayout* layout, int mode, int order[SPLIT_MAX]);
// The screen a ray lands on, front one first, with where; -1 for none
int splitHit(const SplitPlace* places, const int* order, int count, XrPosef aim, float* u, float* v);

// An arrangement as text, and back. Per screen: x y z in millimetres, yaw,
// tilt and rotation in tenths of a degree, height in millimetres; ';' between
// screens. Read whole or not at all.
#define SPLIT_TEXT_MAX 160
#define SPLIT_REACH_M 20.0f
#define SPLIT_HEIGHT_MIN_M 0.1f
#define SPLIT_HEIGHT_MAX_M 16.0f
int splitFormat(const SplitLayout* layout, int mode, char* out, size_t cap);
int splitParse(const char* text, int mode, SplitLayout* layout);

#endif
