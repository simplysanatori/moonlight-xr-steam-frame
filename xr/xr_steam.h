// Moonlight XR Native (lane steam-controller): the 2026 Steam Controller as a pointer. Where it points
// from and what is pressed on it becomes a controller on one hand (ScHand), put in where the runtime's
// controllers are read (xr_input.c: the actions, the poses, the hand's profile), so the ray, the clicks,
// the grab, the scrolling, the bindings and the panels are the ones a Frame controller has.
//
// Two sources, the first one that has it:
//   tracked   Controller Utils follows it with the headset's cameras and gives SteamVR a controller of a
//             type no OpenXR app can bind (tools/native/steamctl.cpp); a helper process reads it
//             through OpenVR (xr_steamtrack.h)
//   gyro      the controller's own sensors through SDL (input/sc_pad.h): a direction, the place guessed
//             from the head's (xr_steamctl.h)
//
// It points in pointer mode and is a gamepad in gamepad mode, the mode the Frame's controllers have, and
// while it points the PC sees it at rest (sc_pad.h). GPLv3.
#ifndef MLXR_XR_STEAM_H
#define MLXR_XR_STEAM_H

#include <openxr/openxr.h>
#include <stdint.h>

#include "xr_steamctl.h"
#include "xr_steamwire.h"

struct XrCtx;
struct ScTrack;

#define SC_SRC_NONE 0
#define SC_SRC_TRACKED 1
#define SC_SRC_GYRO 2

// L4 and R4 held this long together: gamepad mode on or off, as the bar's button
#define SC_MODE_HOLD_NS 500000000LL

typedef struct {
    int on;              // the Steam Controller is this hand's controller this frame
    XrPosef aim, body;   // in the local space
    float trigger, grip;
    XrVector2f stick;
    int stickClick, a, b, x, y, menu, bumper;
} ScHand;

// What the runtime has on a hand, kept while the Steam Controller stands in for it
typedef struct { int kind, usingHands, ext, msft, frame; } ScRuntimeHand;

typedef struct {
    int setting;             // SC_POINTER_
    int src;                 // SC_SRC_, what points now
    ScHand hand[2];
    ScRuntimeHand runtime[2];
    ScArm arm;
    ScAim aim;
    ScChord modeChord;
    XrTime recentreAt;       // xrSteamRecentre, 0 for none
    int centred;             // the gyro's ray has been put where the head looked
    int viewWas;
    ScSpace space;
    struct ScTrack* track;
    int trackArmed;          // everything on it was at rest since it began to point
    float padWas[2];
    int padTouch;
    int64_t lastNs;
    int saidClash, saidNoSensors;
} XrSteamCtl;

void xrSteamSetting(struct XrCtx* ctx, int setting);
// Once an input frame, before the controllers are read. head: the head in the local space, headOk whether
// it is placed; allowed: the pointer is not switched off. Sets ctx->steam.hand and the hands' profiles
void xrSteamFrame(struct XrCtx* ctx, int64_t now, XrPosef head, int headOk, int allowed);
// Nothing is read this frame: the hand goes back to the runtime
void xrSteamRest(struct XrCtx* ctx);
void xrSteamDestroy(struct XrCtx* ctx);
// The local space itself is turned, the head jumps in it by then: the gyro's ray is put where the head looks
// once more, and the tracked one's space is found again
void xrSteamRecentre(struct XrCtx* ctx, XrTime at);

// What the runtime has on a hand now, while the Steam Controller has it (refreshInputSource)
void xrSteamKeepsHand(struct XrCtx* ctx, int h, const ScRuntimeHand* runtime);

// For the tests: a sample in place of the helper's (NULL: the helper again)
void xrSteamTestSample(struct XrCtx* ctx, const ScWire* sample);

#endif
