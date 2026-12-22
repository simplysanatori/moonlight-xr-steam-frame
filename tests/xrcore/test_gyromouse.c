// Moonlight XR Native, tests/xrcore: the controller's turn as the PC's mouse in gamepad mode
// (xr/core/xr_gyromouse.h, config.ini gyro_mouse). GPLv3.
#include <math.h>
#include <string.h>

#include "check.h"
#include "xr_gyromouse.h"

#define FRAME_NS 10000000LL   // 100 Hz, so a degree a frame is 100 degrees a second
#define RAD (3.14159265f / 180.0f)

typedef struct {
    GyroMouse g;
    int mode, speed, neutral, tracked, open;
    float trigger, yaw, pitch;
    int64_t t;
    int dx, dy;
    long x, y;
} Rig;

static void step(Rig* r) {
    r->t += FRAME_NS;
    gyroMouseStep(&r->g, r->mode, r->speed, r->neutral, r->tracked, r->yaw * RAD, r->pitch * RAD, r->trigger,
                  r->open, r->t, &r->dx, &r->dy);
    r->x += r->dx;
    r->y += r->dy;
}
static void turn(Rig* r, int frames, float yaw, float pitch) {
    while (frames-- > 0) {
        r->yaw += yaw;
        r->pitch += pitch;
        step(r);
    }
}
static Rig rig(int mode) {
    Rig r;
    memset(&r, 0, sizeof(r));
    r.mode = mode;
    r.speed = 100;
    r.neutral = r.tracked = r.open = 1;
    r.t = 1000000000LL;
    step(&r);
    return r;
}
static void none(Rig* r) { r->x = r->y = 0; }

int main(void) {
    // Ten pixels a degree, right and down positive, less the degree a second of the dead zone
    Rig r = rig(GYRO_MOUSE_ON);
    turn(&r, 20, -1.0f, 0.0f);
    CHECK(r.x >= 197 && r.x <= 199 && r.y == 0);
    none(&r);
    turn(&r, 20, 0.0f, 1.0f);
    CHECK(r.y <= -197 && r.y >= -199 && r.x == 0);
    r.speed = 250;
    none(&r);
    turn(&r, 20, -1.0f, 0.0f);
    CHECK(r.x >= 494 && r.x <= 496);

    // A hand held still sends nothing; a slow turn is not lost to rounding
    r = rig(GYRO_MOUSE_ON);
    for (int i = 0; i < 200; i++) turn(&r, 1, i & 1 ? 0.004f : -0.004f, 0.0f);
    CHECK(r.x == 0 && r.y == 0);
    r.speed = 10;
    turn(&r, 1000, -0.03f, 0.0f);   // 3 degrees a second, a fiftieth of a pixel a frame
    CHECK(r.x >= 19 && r.x <= 21);

    // Through behind the short way round
    r = rig(GYRO_MOUSE_ON);
    r.yaw = 179.5f;
    r.g.seeded = 0;
    step(&r);
    r.yaw = -179.5f;
    step(&r);
    CHECK(r.dx <= -9 && r.dx >= -10);
    // near straight up only the pitch counts
    r = rig(GYRO_MOUSE_ON);
    r.pitch = 82.0f;
    r.g.seeded = 0;
    step(&r);
    turn(&r, 1, -8.0f, -1.0f);
    CHECK(r.dx == 0 && r.dy >= 9);

    // Not before every control has been let go once, and then through any press
    r = rig(GYRO_MOUSE_ON);
    gyroMouseReset(&r.g);
    r.neutral = 0;
    turn(&r, 10, -1.0f, 0.0f);
    CHECK(r.x == 0 && !r.g.armed);
    r.neutral = 1;
    step(&r);
    r.neutral = 0;
    turn(&r, 10, -1.0f, 0.0f);
    CHECK(r.x > 90 && r.g.armed);

    // Tracking gone and back somewhere else, a stalled frame, a jump: nothing is thrown, and it goes on
    none(&r);
    r.tracked = 0;
    turn(&r, 3, -5.0f, 0.0f);
    r.tracked = 1;
    turn(&r, 1, -5.0f, 0.0f);
    CHECK(r.x == 0);
    r.t += 200000000LL;
    turn(&r, 1, -5.0f, 0.0f);
    CHECK(r.x == 0);
    turn(&r, 1, -40.0f, 0.0f);
    CHECK(r.x == 0);
    turn(&r, 1, -1.0f, 0.0f);
    CHECK(r.x >= 9);
    r.yaw = NAN;
    step(&r);
    CHECK(r.dx == 0 && r.dy == 0);
    r.yaw = 0.0f;
    step(&r);
    CHECK(r.dx == 0);
    turn(&r, 1, -1.0f, 0.0f);
    CHECK(r.dx >= 9);

    // The ratchet: lifted, turned back and put down, and nothing of the turn it was put down in
    r = rig(GYRO_MOUSE_ON);
    turn(&r, 10, -1.0f, 0.0f);
    long there = r.x;
    r.open = 0;
    turn(&r, 5, 2.0f, 0.0f);
    r.open = 1;
    turn(&r, 1, 2.0f, 0.0f);
    CHECK(r.x == there);
    turn(&r, 1, -1.0f, 0.0f);
    CHECK(r.x > there);

    // Only while the left trigger is held, letting go under where it was taken
    r = rig(GYRO_MOUSE_TRIGGER);
    turn(&r, 10, -1.0f, 0.0f);
    CHECK(r.x == 0);
    r.neutral = 0;
    r.trigger = 0.5f;
    turn(&r, 5, -1.0f, 0.0f);
    CHECK(r.x == 0);
    r.trigger = 0.7f;
    turn(&r, 1, -1.0f, 0.0f);
    CHECK(r.x == 0);
    r.trigger = 0.5f;
    turn(&r, 5, -1.0f, 0.0f);
    CHECK(r.x >= 48);
    r.trigger = 0.2f;
    none(&r);
    turn(&r, 5, -1.0f, 0.0f);
    CHECK(r.x == 0);

    // Off sends nothing and starts over
    r.mode = GYRO_MOUSE_OFF;
    step(&r);
    CHECK(!r.g.armed && !r.g.seeded && r.dx == 0);

    PadHand h;
    memset(&h, 0, sizeof(h));
    CHECK(gyroMouseNeutral(&h));
    h.stickX = 0.2f;
    h.trigger = 0.1f;
    CHECK(gyroMouseNeutral(&h));
    h.stickX = 0.5f;
    CHECK(!gyroMouseNeutral(&h));
    h.stickX = NAN;
    CHECK(!gyroMouseNeutral(&h));
    h.stickX = 0.0f;
    h.bumper = 1;
    CHECK(!gyroMouseNeutral(&h));
    CHECK(gyroMouseClamp(-1) == 0 && gyroMouseClamp(2) == 2 && gyroMouseClamp(3) == 0);
    CHECK(gyroMouseSpeedClamp(1) == 10 && gyroMouseSpeedClamp(999) == 400);
    return checksDone("xr_gyromouse");
}
