// Native (lane motionaim-160): [vr] motion_aim, a mode beside the pointer and the gamepad for shooters
// played with a mouse and a keyboard. A controller's turn moves the PC's mouse and the controls
// hold keys and mouse buttons ([motion] in bindings.ini, xr_bind.h). The idea and its rules are Moonlight
// XR's (xr_motion.c, GPLv3): nothing until every control is let go, a hold that works like lifting a
// mouse, a slower hold, and everything let go when the tracking goes. The measuring is the gyro mouse's
// (xr_gyromouse.h). Plain arithmetic over values handed in, no OpenXR calls and no clock.
#ifndef MLXR_XR_MOTIONAIM_H
#define MLXR_XR_MOTIONAIM_H

#include <stdint.h>

#include "xr_gyromouse.h"

// Native (lane ft-aim): [vr] motion_aim_hand, the controller that aims
#define MOTION_AIM_HAND_RIGHT 0
#define MOTION_AIM_HAND_LEFT  1
#define MOTION_AIM_HAND_COUNT 2

// Percent of the gyro mouse's 10 pixels a degree
#define MOTION_AIM_SPEED_MIN 10
#define MOTION_AIM_SPEED_MAX 400
#define MOTION_AIM_SPEED_STEP 10
#define MOTION_AIM_SPEED_DEFAULT 100
// Native (lane ft-aim): [vr] motion_aim_vertical, motion_aim_accel and motion_aim_deadzone (GyroMouseTune)
#define MOTION_AIM_VERTICAL_MIN 10
#define MOTION_AIM_VERTICAL_MAX 200
#define MOTION_AIM_VERTICAL_DEFAULT 100
#define MOTION_AIM_ACCEL_MAX 200
#define MOTION_AIM_ACCEL_DEFAULT 0
#define MOTION_AIM_DEADZONE_MAX 10
#define MOTION_AIM_DEADZONE_DEFAULT 1
// What is left of the speed while app:aimfine is held
#define MOTION_AIM_FINE_PERCENT 40

typedef struct {
    int setting; // [vr] motion_aim
    int speed;   // [vr] motion_aim_speed
    int left;    // [vr] motion_aim_hand is the left one
    GyroMouseTune tune;   // native (lane ft-aim)
    int on;      // the session's mode is motion aim
    int live;    // the controllers are the game's this frame (motionAimLive)
    int ready;   // every control has been let go since it came live
    int said;    // its notice has been shown since it came on
    GyroMouse turn;
} MotionAim;

// What decides whether the controllers are the game's
typedef struct {
    int gamepad;    // gamepad mode is on
    int streaming;  // there is a PC to play on, and its picture rather than the launcher's list
    int panel;      // a panel is up, which has the ray
    int grab;       // something is held by the ray
    int worn;       // the headset is on
    int controller; // the hand that aims has a controller
} MotionAimGate;

int motionAimSpeedClamp(int percent);
// Native (lane ft-aim): each within its range
GyroMouseTune motionAimTune(int vertical, int accel, int deadzone);

// The mode (XR_BIND_MODE_) the mode shortcut goes to from this one: back to the pointer from the other
// two, and from the pointer to motion aim with the setting on, else the gamepad
int motionAimShortcut(int mode, int setting);

// Whether motion aim has the controllers this frame. Off it, it is stopped and waits for every control
// to be let go again.
int motionAimLive(MotionAim* m, const MotionAimGate* gate);

// Once a live frame, before the controls are read: whether they and the turn count. neutral is every
// control let go, tracked whether the aiming controller's turn is known; losing it stops everything until
// the controls are let go again.
int motionAimReady(MotionAim* m, int neutral, int tracked);

// A ready frame's motion in pixels, right and down positive. yaw and pitch are headAimAngles' of the
// controller; hold is the hand being brought back, and the frame it ends on measures from itself; fine is
// the slower aim, which has no acceleration.
void motionAimTurn(MotionAim* m, int hold, int fine, float yaw, float pitch, int64_t timeNs, int* outDx,
                   int* outDy);

#endif
