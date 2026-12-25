// Native (lane screens-160): [screen] split, one wide stream shown as two or
// three screens. Where the picture is cut, the arrangement round the seat, the
// order the screens are drawn and hit in, and the text config.ini keeps an
// arrangement as. The cuts and the idea of one stack for the drawing and the
// hit test are Moonlight XR's (xr_desktop.c), and so is each screen's own curve
// and radius. Native: a screen keeps its height rather than its width (its
// width follows the shape of its part of the picture), and the default
// arrangement is flat screens whose edges meet.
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

// A curve up to this is drawn flat, as the single screen's
#define SPLIT_FLAT 0.01f

typedef struct {
    XrPosef pose;
    float height;
    float curve;    // native (lane splitcurve-160): 0 flat to 1, as the Curve row's
    float radius;   // and the bend's radius, 0 for what the curve gives at that distance (splitRadius)
} SplitScreen;

typedef struct {
    SplitScreen at[SPLIT_MAX];
    int selected;
} SplitLayout;

// A screen as it is drawn
typedef struct {
    XrPosef pose;
    float width, height;
    float radius;   // of its bend, 0 flat
} SplitPlace;

// How many screens a mode has, 1 for off
int splitCount(int mode);
// The screen's part of a picture that many pixels wide: its first column and
// how many. The parts always add up to the picture.
void splitRegion(int mode, int i, int pictureW, int* x, int* w);
// A point across the screen (held to 0..1) onto the whole picture, and a point
// across the picture onto the screen (past 0..1 off it)
float splitU(int mode, int i, int pictureW, float u);
float splitLocalU(int mode, int i, int pictureW, float u);

// The default arrangement for a picture of that shape (width over height)
void splitArrange(SplitLayout* layout, int mode, float aspect);
// Native (lane splitcurve-160): the same round the curves the screens have now, turned to a heading: their edges stay
// on the circle and in step, whatever each one's curve, so none hides a column of another from the seat. The middle
// screen, or the seam between two, stays put. All flat it is splitArrange's.
void splitRearrange(SplitLayout* layout, int mode, float aspect, float heading);
// Whether every screen stands where splitRearrange has it, to the text's rounding
int splitIsArranged(const SplitLayout* layout, int mode, float aspect, float heading);
// The whole arrangement turned about the seat until its middle is at a heading
// of yaw radians (positive to the left)
void splitRecentre(SplitLayout* layout, int mode, float yaw);
// The bend's radius for a curve on a screen that far from the seat, as the
// single screen's: four times the distance down to the distance itself
float splitRadius(XrPosef pose, float curve);
// The heading of its middle
float splitHeading(const SplitLayout* layout, int mode);

// The screens back to front: the nearest last, by its middle, and a bent one by
// as much nearer as the bend brings it. Two within SPLIT_LEVEL_M of each other
// go left to right, so an even arrangement never swaps.
#define SPLIT_LEVEL_M 0.005f
void splitOrder(const SplitPlace* places, int count, int order[SPLIT_MAX]);
// The screen a ray lands on, front one first, with where; -1 for none
int splitHit(const SplitPlace* places, const int* order, int count, XrPosef aim, float* u, float* v);

// An arrangement as text, and back. Per screen: x y z in millimetres, yaw,
// tilt and rotation in tenths of a degree, height in millimetres; ';' between
// screens. Read whole or not at all. Native (lane splitcurve-160): a curved
// screen has two more, the curve in percent and its radius in millimetres; a
// flat one's text is what it was before there were curves.
#define SPLIT_TEXT_MAX 200
#define SPLIT_REACH_M 20.0f
#define SPLIT_HEIGHT_MIN_M 0.1f
#define SPLIT_HEIGHT_MAX_M 16.0f
#define SPLIT_RADIUS_MIN_M 0.05f
#define SPLIT_RADIUS_MAX_M 99.0f
int splitFormat(const SplitLayout* layout, int mode, char* out, size_t cap);
int splitParse(const char* text, int mode, SplitLayout* layout);
// Native (lane splitcurve-160): the arrangement nobody has moved, "auto", its heading in tenths of a degree and each
// screen's curve in percent: no places in it, so it is made anew for the picture there is. Flat and straight ahead
// it is no text at all. Read back, the layout has only the curves (splitRearrange).
int splitFormatAuto(const SplitLayout* layout, int mode, float heading, char* out, size_t cap);
int splitParseAuto(const char* text, int mode, SplitLayout* layout, float* heading);

#endif
