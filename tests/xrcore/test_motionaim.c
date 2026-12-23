// Moonlight XR Native, tests/xrcore: motion aim's state and motion (xr/core/xr_motionaim.h, config.ini
// motion_aim). GPLv3.
#include <math.h>
#include <string.h>

#include "check.h"
#include "xr_bind.h"
#include "xr_motionaim.h"

#define FRAME_NS 10000000LL   // 100 Hz, so a degree a frame is 100 degrees a second
#define RAD (3.14159265f / 180.0f)

typedef struct {
    MotionAim m;
    MotionAimGate gate;
    int neutral, tracked, hold, fine;
    float yaw, pitch;
    int64_t t;
    long x, y;
} Rig;

static void step(Rig* r) {
    r->t += FRAME_NS;
    if (!motionAimLive(&r->m, &r->gate) || !motionAimReady(&r->m, r->neutral, r->tracked)) {
        return;
    }
    int dx, dy;
    motionAimTurn(&r->m, r->hold, r->fine, r->yaw * RAD, r->pitch * RAD, r->t, &dx, &dy);
    r->x += dx;
    r->y += dy;
}
static void turn(Rig* r, int frames, float yaw, float pitch) {
    r->x = r->y = 0;
    while (frames-- > 0) {
        r->yaw += yaw;
        r->pitch += pitch;
        step(r);
    }
}
static Rig rig(void) {
    Rig r;
    memset(&r, 0, sizeof(r));
    r.m.on = r.gate.streaming = r.gate.worn = r.gate.controller = 1;
    r.m.speed = MOTION_AIM_SPEED_DEFAULT;
    r.neutral = r.tracked = 1;
    r.t = 1000000000LL;
    step(&r);
    r.neutral = 0;   // playing
    return r;
}

// Stopped by *stop being value: nothing moves meanwhile, nor after with a control still held, and the first
// frame back measures from itself
static void stops(int* stop, int value, Rig* r) {
    int was = *stop;
    turn(r, 10, -1.0f, 0.0f);
    CHECK(r->x > 90 && r->m.ready);
    *stop = value;
    turn(r, 10, -1.0f, 0.5f);
    CHECK(r->x == 0 && r->y == 0 && !r->m.ready);
    *stop = was;
    turn(r, 10, -1.0f, 0.5f);
    CHECK(r->x == 0 && r->y == 0 && !r->m.ready);
    r->neutral = 1;
    turn(r, 1, -5.0f, 0.0f);
    CHECK(r->x == 0 && r->m.ready);
    r->neutral = 0;
    turn(r, 10, -1.0f, 0.0f);
    CHECK(r->x >= 98 && r->x <= 100);
}

int main(void) {
    // The gyro mouse's ten pixels a degree, right and up
    Rig r = rig();
    turn(&r, 20, -1.0f, 0.5f);
    CHECK(r.x >= 196 && r.x <= 199 && r.y <= -97 && r.y >= -100);
    // the speed, and what the finer aim leaves of it, which starts and stops without a jump
    r.m.speed = 200;
    turn(&r, 20, -1.0f, 0.0f);
    CHECK(r.x >= 394 && r.x <= 397);
    r.fine = 1;
    turn(&r, 20, -1.0f, 0.0f);
    CHECK(r.x >= 157 && r.x <= 160);
    r.fine = 0;
    turn(&r, 1, -1.0f, 0.0f);
    CHECK(r.x >= 19 && r.x <= 21);
    // A slow turn is not lost to rounding: 0.05 degrees a frame is half a pixel, less the dead zone's
    r.m.speed = 100;
    turn(&r, 100, -0.05f, 0.0f);
    CHECK(r.x >= 38 && r.x <= 41);
    // A hand held still sends nothing
    turn(&r, 100, 0.0f, 0.0f);
    CHECK(r.x == 0 && r.y == 0);

    // The hold brings the hand back: nothing while it is down nor on the frame it ends, and it stays ready
    r.hold = 1;
    turn(&r, 20, 1.5f, -1.0f);
    CHECK(r.x == 0 && r.y == 0 && r.m.ready);
    r.hold = 0;
    turn(&r, 1, 1.5f, 0.0f);
    CHECK(r.x == 0 && r.y == 0);
    turn(&r, 10, -1.0f, 0.0f);
    CHECK(r.x >= 98 && r.x <= 100);

    // Nothing until every control has been let go
    r = rig();
    memset(&r.m.turn, 0, sizeof(r.m.turn));
    r.m.ready = 0;
    turn(&r, 20, -1.0f, 0.0f);
    CHECK(r.x == 0 && r.m.live && !r.m.ready);

    // What stops it
    r = rig();
    stops(&r.tracked, 0, &r);
    stops(&r.gate.panel, 1, &r);
    stops(&r.gate.worn, 0, &r);
    stops(&r.gate.gamepad, 1, &r);
    stops(&r.gate.streaming, 0, &r);
    stops(&r.gate.grab, 1, &r);
    stops(&r.gate.controller, 0, &r);
    stops(&r.m.on, 0, &r);
    // a frame that never came is no turn either
    r.t += 200000000LL;
    turn(&r, 1, -5.0f, 0.0f);
    CHECK(r.x == 0 && r.m.ready);

    // Live says who has the controllers, ready or not
    MotionAim m = { .on = 1, .speed = 100 };
    MotionAimGate g = { .streaming = 1, .worn = 1, .controller = 1 };
    CHECK(motionAimLive(&m, &g) == 1 && m.live && !m.ready);
    m.on = 0;
    CHECK(motionAimLive(&m, &g) == 0 && !m.live);

    // The shortcut: the gamepad and the pointer as ever with the setting off, motion aim and the pointer with it on
    CHECK(motionAimShortcut(XR_BIND_MODE_POINTER, 0) == XR_BIND_MODE_GAMEPAD);
    CHECK(motionAimShortcut(XR_BIND_MODE_GAMEPAD, 0) == XR_BIND_MODE_POINTER);
    CHECK(motionAimShortcut(XR_BIND_MODE_POINTER, 1) == XR_BIND_MODE_MOTION);
    CHECK(motionAimShortcut(XR_BIND_MODE_MOTION, 1) == XR_BIND_MODE_POINTER);
    CHECK(motionAimShortcut(XR_BIND_MODE_GAMEPAD, 1) == XR_BIND_MODE_POINTER);

    CHECK(motionAimSpeedClamp(0) == MOTION_AIM_SPEED_MIN && motionAimSpeedClamp(1000) == MOTION_AIM_SPEED_MAX);
    CHECK(motionAimSpeedClamp(130) == 130);
    return checksDone("motionaim");
}
