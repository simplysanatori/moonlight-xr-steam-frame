// Native (lane detect-160): how the stream's resolution goes with the screen it is shown on: the stream's pixels on
// it against the pixels of an eye's image that cover it, and when the two are clearly apart, the size to stream
// instead. Only a line in the Full stats and in the Graphs' advice; nothing is changed by it.
//
// Plain logic, no context (tests/xrcore/test_fitres.c); xr_fit.c gives it the screen there is.

#ifndef XR_FITRES_H
#define XR_FITRES_H

#include <stddef.h>

#include "xr_math.h"
#include "xr_split.h"

// The pixels a degree of an eye's image this many wide (or tall) between two angles in radians, on average
float fitPxPerDeg(int pixels, float from, float to);

// The headset's pixels, a side, that a screen covers seen from eye: the square root of how many there are, along the
// bend of a curved one. 0 with no screen.
float fitShown(Vec3 eye, const SplitPlace* screen, float acrossPxDeg, float downPxDeg);

typedef enum {
    FIT_OK = 0,
    FIT_MORE,       // far more pixels than the headset shows there
    FIT_FEWER       // far fewer
} FitVerdict;

// ratio: the stream's pixels a side for each of the headset's. Past two the headset has none left to show them with,
// and the ones up to two still make the picture smoother. A verdict goes a little later than it came.
#define FIT_MORE_AT 2.5f
#define FIT_MORE_OFF 2.3f
#define FIT_MORE_TO 1.9f     // what a smaller stream should still have
#define FIT_FEWER_AT 0.65f
#define FIT_FEWER_OFF 0.75f
#define FIT_FEWER_TO 0.85f   // what a larger one should have
FitVerdict fitJudge(float ratio, FitVerdict was);

typedef struct {
    int w, h;
} FitSize;

// The size to stream instead of w x h: of those in the stream's own shape, the smallest with enough pixels, or for
// too few the largest there is. Its index, or -1 with none that would change much.
int fitPick(FitVerdict v, float ratio, int w, int h, const FitSize* sizes, int count);

// The line in the Full stats, and the Graphs' advice ("" when there is nothing to say). name: the size's name on the
// Settings page, "1440p"
void fitStatsLine(FitVerdict v, const char* name, int w, int h, char* buf, size_t cap);
void fitAdvice(FitVerdict v, const char* name, int w, int h, char* buf, size_t cap);

#endif
