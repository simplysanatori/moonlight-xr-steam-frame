// See xr_gyromouse.h. GPLv3.
#include "xr_gyromouse.h"

#include <math.h>
#include <string.h>

#include "xr_headaim.h"

#define DEG_PER_RAD 57.295779513f

int gyroMouseClamp(int mode) {
    return mode > GYRO_MOUSE_OFF && mode < GYRO_MOUSE_COUNT ? mode : GYRO_MOUSE_OFF;
}

int gyroMouseSpeedClamp(int percent) {
    if (percent < GYRO_MOUSE_SPEED_MIN) {
        return GYRO_MOUSE_SPEED_MIN;
    }
    return percent > GYRO_MOUSE_SPEED_MAX ? GYRO_MOUSE_SPEED_MAX : percent;
}

void gyroMouseReset(GyroMouse* g) {
    memset(g, 0, sizeof(*g));
}

int gyroMouseNeutral(const PadHand* h) {
    return !h->lower && !h->upper && !h->menu && !h->stickClick && !h->faceX && !h->faceY && !h->dpadUp
            && !h->dpadLeft && !h->bumper && !h->start && h->trigger <= PAD_GRIP_OFF && h->grip <= PAD_GRIP_OFF
            && fabsf(h->stickX) <= 0.35f && fabsf(h->stickY) <= 0.35f;
}

static int payOut(float* carry) {
    float whole = roundf(*carry);
    *carry -= whole;
    return (int)whole;
}

void gyroMouseStep(GyroMouse* g, int mode, int speedPercent, int neutral, int tracked, float yaw, float pitch,
                   float leftTrigger, int open, int64_t timeNs, int* outDx, int* outDy) {
    *outDx = 0;
    *outDy = 0;
    if (mode == GYRO_MOUSE_OFF) {
        gyroMouseReset(g);
        return;
    }
    g->armed |= neutral;
    g->trigger = padGripDown(leftTrigger, g->trigger);
    open = open && g->armed && (mode != GYRO_MOUSE_TRIGGER || g->trigger);
    if (!tracked || !open) {
        // As a mouse lifted: the next frame measures from itself, and nothing owed goes with it
        g->seeded = 0;
        g->carryX = 0.0f;
        g->carryY = 0.0f;
        return;
    }
    float x = headAimWrap(g->yaw - yaw) * DEG_PER_RAD;
    float y = (g->pitch - pitch) * DEG_PER_RAD;
    // Near straight up or down the yaw means nothing
    if (fmaxf(fabsf(pitch), fabsf(g->pitch)) * DEG_PER_RAD > HEAD_AIM_PITCH_LIMIT_DEG) {
        x = 0.0f;
    }
    int64_t gap = timeNs - g->timeNs;
    int measured = g->seeded && gap > 0 && gap < GYRO_MOUSE_GAP_NS;
    g->seeded = 1;
    g->timeNs = timeNs;
    g->yaw = yaw;
    g->pitch = pitch;
    if (!measured) {
        g->carryX = 0.0f;
        g->carryY = 0.0f;
        return;
    }
    float turn = hypotf(x, y);
    float speed = turn / ((float)gap * 1e-9f);
    if (!(speed > GYRO_MOUSE_DEADZONE) || speed > GYRO_MOUSE_JUMP_DEG_S || turn > GYRO_MOUSE_JUMP_DEG) {
        return;
    }
    float gain = (speed - GYRO_MOUSE_DEADZONE) / speed * GYRO_MOUSE_PX_DEG * (float)speedPercent / 100.0f;
    g->carryX += x * gain;
    g->carryY += y * gain;
    *outDx = payOut(&g->carryX);
    *outDy = payOut(&g->carryY);
}
