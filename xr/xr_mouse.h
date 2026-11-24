// Native (lane laser-mouse): a physical mouse's free pointer in the headset: evmouse's free mode
// (input/mouse_free.h) and the ray it turns (input/mouse_ray.h) made into one of the input pass's
// sources, SRC_MOUSE. xr_input.c's mouseSource calls in here once a frame with the frame's poses and
// with what the ray is on; a button then belongs to the PC or to our UI, and its release goes where its
// press went. Pinned, none of this is in play. GPLv3.
#ifndef MLXR_XR_MOUSE_H
#define MLXR_XR_MOUSE_H

#include <stdint.h>
#include <openxr/openxr.h>

#include "mouse_free.h"
#include "mouse_ray.h"

struct XrCtx;

// Not used for this long, what else points has the pointer back: the controllers and hands, and (sooner,
// since it has nothing to be pressed or picked up) the head or the eyes
#define MOUSE_IDLE_NS 30000000000LL
#define MOUSE_IDLE_HEAD_NS 5000000000LL
// A pinch of a tracked hand's this soon after the mouse was used is the hand on the mouse, not a press
#define MOUSE_PINCH_QUIET_NS 500000000LL
// The dot where the ray is on nothing: at the distance it last had, this before it had one
#define MOUSE_FREE_DISTANCE_M 1.5f

typedef struct {
    MouseRay* ray;
    EvMouseFree in;       // this frame's
    unsigned epoch;       // the last in.epoch: past it nothing is held any more
    int wasFree;
    int toHead;           // the frame the ray is in: the head's while the screen is locked to it
    int points;           // the mouse has the pointer this frame
    int took;             // it got it this frame
    int uiDown;           // its left button is held on our UI
    unsigned pcDown;      // its buttons held on the PC (bit per BUTTON_*)
    // For dispatchInput, once the frame's position has gone: at most a button and the wheels
    int outButton, outDown, outWheel, outHwheel;
    // A tracked hand's pinch seen while the mouse points (the hand that holds the mouse, as a rule): a
    // press of nothing until it is let go
    int pinchPrev[2], pinchHeld[2];
    int pressPrev[2];     // a controller's buttons, for the press as it goes down
    int64_t usedNs;       // when the mouse last did anything
    float distance;       // the dot's, from the ray's start
    int dotOut;           // the dot is off the picture: shown whatever the Pointer dot setting says
    // The ring of the hold that switches modes: how far, -1 none; where, when nothing of the mouse's
    // points; the last of it fading out
    float ring;
    XrVector3f ringAt;
    float ringWas;
    int64_t fadeNs, nowNs;
} XrMouse;

typedef struct {
    int64_t now;
    int toHead;           // the poses are in the head's frame
    int headValid;
    XrPosef head;
    int other;            // a controller pressed, or a pinch or an assist press
    int controller[2];    // live, its aim in the frame
    XrPosef controllerAim[2];
    int headPoints;       // the head or the eyes have the pointer otherwise
} XrMouseIn;

// One frame: takes what evmouse has and turns the ray. 1 while the mouse has the pointer, its aim in *aim
int xrMouseStep(struct XrCtx* ctx, const XrMouseIn* in, XrPosef* aim);
// Then where this frame's button and wheel go. toPc: the ray is on the picture and nothing of ours is in
// front; leftOurs: but the left button there is ours (a corner). Sets SRC_MOUSE's trigger.
void xrMouseRoute(struct XrCtx* ctx, int toPc, int leftOurs);
// After the frame's position went to the PC: the buttons and the wheels that go there
void xrMouseFlush(struct XrCtx* ctx);
// The pointer is not read this frame: nothing held, nothing waiting, no ring
void xrMouseOff(struct XrCtx* ctx);
void xrMouseDestroy(struct XrCtx* ctx);
// The ring's frame of the dwell circle's art (radialRingFrame's, for xrDwellRingRect), -1 none
int xrMouseRingFrame(const struct XrCtx* ctx);

#endif
