// See xr_motionaim.h. GPLv3.
#include "xr_motionaim.h"

#include "xr_bind.h"

int motionAimSpeedClamp(int percent) {
    return percent < MOTION_AIM_SPEED_MIN ? MOTION_AIM_SPEED_MIN
            : percent > MOTION_AIM_SPEED_MAX ? MOTION_AIM_SPEED_MAX : percent;
}

static int within(int v, int min, int max) {
    return v < min ? min : v > max ? max : v;
}

GyroMouseTune motionAimTune(int vertical, int accel, int deadzone) {
    return (GyroMouseTune){ within(vertical, MOTION_AIM_VERTICAL_MIN, MOTION_AIM_VERTICAL_MAX),
                            within(accel, 0, MOTION_AIM_ACCEL_MAX), within(deadzone, 0, MOTION_AIM_DEADZONE_MAX) };
}

int motionAimShortcut(int mode, int setting) {
    if (mode != XR_BIND_MODE_POINTER) {
        return XR_BIND_MODE_POINTER;
    }
    return setting ? XR_BIND_MODE_MOTION : XR_BIND_MODE_GAMEPAD;
}

static void stop(MotionAim* m) {
    m->ready = 0;
    gyroMouseReset(&m->turn);
}

int motionAimLive(MotionAim* m, const MotionAimGate* gate) {
    m->live = m->on && !gate->gamepad && gate->streaming && !gate->panel && !gate->grab && gate->worn
            && gate->controller;
    if (!m->live) {
        stop(m);
    }
    return m->live;
}

int motionAimReady(MotionAim* m, int neutral, int tracked) {
    if (!m->live || !tracked) {
        stop(m);
    }
    else if (neutral) {
        m->ready = 1;
    }
    return m->ready;
}

void motionAimTurn(MotionAim* m, int hold, int fine, float yaw, float pitch, int64_t timeNs, int* outDx,
                   int* outDy) {
    int speed = fine ? m->speed * MOTION_AIM_FINE_PERCENT / 100 : m->speed;
    GyroMouseTune tune = m->tune;
    if (fine) {
        tune.accel = 0;
    }
    gyroMouseStepTuned(&m->turn, &tune, GYRO_MOUSE_ON, speed, 1, m->ready, yaw, pitch, 0.0f, !hold, timeNs, outDx,
                       outDy);
}
