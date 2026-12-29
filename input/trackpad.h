// Native (1.6.0): [vr] pad_trackpad = mouse. A gamepad's touchpad (DualSense,
// DualShock 4, the right pad of a 2026 Steam Controller) drives the PC's mouse
// like a laptop's trackpad:
//   one finger moves the pointer (a mild acceleration curve, fractions carried)
//   a tap is a left click, with two fingers a right click, with three a middle one
//   two fingers scroll, up, down and sideways, after a dead zone
//   a tap and then a finger held down drags
//   the pad's own click is the left button, the right one with two fingers down
// How many fingers count is what the pad reports: two on a DualSense or
// DualShock 4, one on each Steam Controller pad.
//
// Plain arithmetic over touches handed in, a clock handed in and xr_padmouse.h's
// sink, so the host tests reach all of it. Coordinates are SDL's, 0..1 across
// the pad with y down; aspect is the pad's height over its width.
#ifndef MLXR_TRACKPAD_H
#define MLXR_TRACKPAD_H

#include <stdint.h>

#include "xr_padmouse.h"

// The setting's values, in the order pad_trackpad lists them
#define PAD_TRACKPAD_GAMEPAD 0
#define PAD_TRACKPAD_MOUSE 1

#define TRACKPAD_DOWN 0
#define TRACKPAD_MOVE 1
#define TRACKPAD_UP 2
#define TRACKPAD_CANCEL 3 // as up, and no tap comes of it

#define TRACKPAD_FINGERS 4

// A tap: every finger up this soon after the first went down, none moved further than the slop
#define TRACKPAD_TAP_NS 200000000LL
// Distances are in pad widths
#define TRACKPAD_SLOP 0.025f
#define TRACKPAD_SCROLL_DEAD 0.04f
// A tap's left button stays down this long for a finger to come back and drag
#define TRACKPAD_DRAG_NS 180000000LL
// and a right or middle tap's this long
#define TRACKPAD_PRESS_NS 40000000LL
// Pointer: host pixels for a pad width at gain 1. The gain goes from MIN to MAX with the finger's speed
#define TRACKPAD_PIXELS 1000.0f
#define TRACKPAD_GAIN_MIN 0.7f
#define TRACKPAD_GAIN_PER_SPEED 0.6f // per pad width a second
#define TRACKPAD_GAIN_MAX 2.0f
// Scroll: the wheel's 120 a notch, ten notches for a pad width
#define TRACKPAD_WHEEL 1200.0f

typedef struct {
    int down;
    int moved;        // went past the slop
    uint32_t order;   // the newest finger has the highest
    float x, y;       // in pad widths
    float startX, startY;
    int64_t startNs;
    int64_t lastNs;
} TrackpadFinger;

typedef struct {
    TrackpadFinger finger[TRACKPAD_FINGERS];
    int fingers;      // down now
    uint32_t order;
    // From the first finger down to the last one up
    int most;         // fingers at once
    int moved;        // any finger went past the slop
    int spoiled;      // clicked or cancelled: no tap
    int multi;        // two or more were down: a lone finger left over does not point
    int64_t startNs;
    // Two fingers: where their middle was, and whether past the dead zone
    int scrolling;
    float midX, midY;
    // The pad's own click: its state, and the button it holds on the PC
    int clickDown;
    int clickButton;
    // A tap's button: held until tapUpNs, or (drag) until the fingers lift
    int tapButton;
    int drag;
    int64_t tapUpNs;
    float remX, remY, remScroll, remHScroll;
    int scrollRev;    // native (lane mouse-160): the caller's setting: two fingers scroll the other way round
} Trackpad;

void trackpadTouch(Trackpad* t, uint32_t finger, int what, float x, float y, float aspect, int64_t nowNs,
                   const PadMouseSink* sink);
// The pad's click as it stands. active 0 only remembers it (the pad is not on the PC)
void trackpadClick(Trackpad* t, int down, int active, int64_t nowNs, const PadMouseSink* sink);
// Lets a tap's button up when its time is over
void trackpadTick(Trackpad* t, int64_t nowNs, const PadMouseSink* sink);
// A button is down on the PC: keep stepping
int trackpadWantsTick(const Trackpad* t);
// Lets go of every button and forgets the fingers (not the click's state: a click still held presses nothing)
void trackpadRelease(Trackpad* t, const PadMouseSink* sink);

#endif
