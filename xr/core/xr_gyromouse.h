// Native (1.6.0): [vr] gyro_mouse. In gamepad mode the right controller's turn
// moves the PC's mouse, for games that take a gamepad and the mouse together.
// The measuring is Moonlight XR's (xr_motion.c, Gilleece, GPLv3): the turn
// between two frames, less a small dead zone, with what is short of a pixel
// carried; nothing until every control has been let go once, so the press that
// switched modes or closed a panel never moves the aim; and a pause that works
// like lifting a mouse. pad_gyro is a different thing, the turn as a DualShock
// 4's gyroscope for Steam Input. Plain arithmetic over values handed in, no
// OpenXR calls and no clock.
#ifndef MLXR_XR_GYROMOUSE_H
#define MLXR_XR_GYROMOUSE_H

#include <stdint.h>

#include "xr_gamepad.h"

#define GYRO_MOUSE_OFF     0
#define GYRO_MOUSE_ON      1
// Only while the left trigger is held
#define GYRO_MOUSE_TRIGGER 2
#define GYRO_MOUSE_COUNT   3

// Percent of GYRO_MOUSE_PX_DEG, the pixels a degree
#define GYRO_MOUSE_SPEED_MIN 10
#define GYRO_MOUSE_SPEED_MAX 400
#define GYRO_MOUSE_SPEED_DEFAULT 100
#define GYRO_MOUSE_PX_DEG 10.0f
// Degrees a second a turn loses before it moves anything: a hand held still
#define GYRO_MOUSE_DEADZONE 1.0f
// More than this, a second or in one frame, is the tracking jumping
#define GYRO_MOUSE_JUMP_DEG_S 1800.0f
#define GYRO_MOUSE_JUMP_DEG 35.0f
// Frames this far apart are not measured across
#define GYRO_MOUSE_GAP_NS 100000000LL

typedef struct {
    int armed;       // the controls have all been let go since it came on
    int seeded;      // yaw, pitch and timeNs are a frame to measure from
    int trigger;     // the left trigger is held
    int64_t timeNs;
    float yaw;
    float pitch;
    float carryX;
    float carryY;
} GyroMouse;

// Native (lane ft-aim): how a turn becomes motion, for motion aim. GYRO_MOUSE_TUNE_DEFAULT is the gyro
// mouse's own. The acceleration's curve is Moonlight XR's (xr_motion.c).
typedef struct {
    int vertical; // percent of the speed that up and down has
    int accel;    // percent more speed at GYRO_MOUSE_ACCEL_FULL and over, none at _FROM and under
    int deadzone; // degrees a second, for GYRO_MOUSE_DEADZONE
} GyroMouseTune;

#define GYRO_MOUSE_TUNE_DEFAULT ((GyroMouseTune){ 100, 0, (int)GYRO_MOUSE_DEADZONE })
#define GYRO_MOUSE_ACCEL_FROM_DEG_S 30.0f
#define GYRO_MOUSE_ACCEL_FULL_DEG_S 240.0f

int gyroMouseClamp(int mode);
int gyroMouseSpeedClamp(int percent);
void gyroMouseReset(GyroMouse* g);

// Whether a controller has every control let go
int gyroMouseNeutral(const PadHand* hand);

// One frame in gamepad mode with nothing of ours up; any other calls
// gyroMouseReset. neutral is both controllers' controls let go, yaw and pitch
// headAimAngles' of the controller, tracked whether they are the hand's this
// frame, leftTrigger 0 to 1. open is the ratchet's (pad_gyro_ratchet): with it
// shut, or the trigger let go in GYRO_MOUSE_TRIGGER, the controller turns
// without the mouse, the turn of the frame it opens on included. The pixels
// come back right and down positive.
void gyroMouseStep(GyroMouse* g, int mode, int speedPercent, int neutral, int tracked, float yaw, float pitch,
                   float leftTrigger, int open, int64_t timeNs, int* outDx, int* outDy);
void gyroMouseStepTuned(GyroMouse* g, const GyroMouseTune* tune, int mode, int speedPercent, int neutral,
                        int tracked, float yaw, float pitch, float leftTrigger, int open, int64_t timeNs,
                        int* outDx, int* outDy);

#endif
