// Native (lane onehand-160): [vr] point_hand. With Right or Left only that controller has a ray and moves the
// PC's mouse, and the other one's buttons are keys and mouse buttons ([onehand] in bindings.ini, xr_bind.h).
// The wish is upstream's issue 40; Moonlight XR 0.5 has it inside motion aim only. This is who has a ray and
// whose buttons are keys this frame. Plain arithmetic over values handed in, no OpenXR calls and no clock.
// GPLv3.
#ifndef MLXR_XR_ONEHAND_H
#define MLXR_XR_ONEHAND_H

#define POINT_HAND_EITHER 0
#define POINT_HAND_RIGHT  1
#define POINT_HAND_LEFT   2
#define POINT_HAND_COUNT  3

// How long the pointing controller lies untouched before a trigger pull on the other one takes the ray. Far
// longer than the pointer's own sleep: a hand aiming at one spot while the other walks is not one put down.
#define ONE_HAND_REST_SEC 10.0f

typedef struct {
    float restSec; // the pointing controller untouched this long
    int taken;     // the other one has taken the ray from it, until it is touched again
} OneHand;

// The hands are XrCtx's: 0 left, 1 right
typedef struct {
    int setting;  // POINT_HAND_
    int apply;    // the controllers are the pointer's, on the PC's picture, with no panel up
    int there[2];   // 0 left, 1 right: the pointing one tracked, the other one switched on
    int moved;    // the pointing one moved, or something on it is down
    int press;    // the other one's trigger was pulled this frame
    int hold;     // the other one has the ray and a button down on the PC: it keeps it until that is up
    float dt;
} OneHandGate;

typedef struct {
    int keys; // the hand whose buttons are keys, or -1
    int off;  // the hand with no ray, or -1: the same one, or the pointing one lying there
    int woke; // this frame's pull took the ray, and is no press on anything
} OneHandOut;

OneHandOut oneHandStep(OneHand* s, const OneHandGate* g);

#endif
