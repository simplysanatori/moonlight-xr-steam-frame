// Moonlight XR Native, tests/xrcore: motion aim's state and motion (xr/core/xr_motionaim.h, config.ini
// motion_aim). GPLv3.
#include <math.h>
#include <string.h>

#include "check.h"
#include "xr_bind.h"
#include "xr_headaim.h"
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
    r.m.tune = motionAimTune(MOTION_AIM_VERTICAL_DEFAULT, MOTION_AIM_ACCEL_DEFAULT, MOTION_AIM_DEADZONE_DEFAULT);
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

// ---- Native (lane ft-aim): the tuning. 1.6.0's aim before it, as it was, to hold the defaults to ----------
static int wasPayOut(float* carry) {
    float whole = roundf(*carry);
    *carry -= whole;
    return (int)whole;
}
static void wasStep(GyroMouse* g, int speedPercent, int ready, float yaw, float pitch, int open, int64_t timeNs,
                    int* outDx, int* outDy) {
    *outDx = 0;
    *outDy = 0;
    g->armed |= 1;
    g->trigger = padGripDown(0.0f, g->trigger);
    if (!ready || !open) {
        g->seeded = 0;
        g->carryX = 0.0f;
        g->carryY = 0.0f;
        return;
    }
    float x = headAimWrap(g->yaw - yaw) * 57.295779513f;
    float y = (g->pitch - pitch) * 57.295779513f;
    if (fmaxf(fabsf(pitch), fabsf(g->pitch)) * 57.295779513f > HEAD_AIM_PITCH_LIMIT_DEG) {
        x = 0.0f;
    }
    int64_t gap = timeNs - g->timeNs;
    int measured = g->seeded && gap > 0 && gap < 100000000LL;
    g->seeded = 1;
    g->timeNs = timeNs;
    g->yaw = yaw;
    g->pitch = pitch;
    if (!measured) {
        g->carryX = 0.0f;
        g->carryY = 0.0f;
        return;
    }
    float turned = hypotf(x, y);
    float speed = turned / ((float)gap * 1e-9f);
    if (!(speed > 1.0f) || speed > 1800.0f || turned > 35.0f) {
        return;
    }
    float gain = (speed - 1.0f) / speed * 10.0f * (float)speedPercent / 100.0f;
    g->carryX += x * gain;
    g->carryY += y * gain;
    *outDx = wasPayOut(&g->carryX);
    *outDy = wasPayOut(&g->carryY);
}
static void wasTurn(MotionAim* m, int hold, int fine, float yaw, float pitch, int64_t timeNs, int* outDx, int* outDy) {
    int speed = fine ? m->speed * 40 / 100 : m->speed;
    wasStep(&m->turn, speed, m->ready, yaw, pitch, !hold, timeNs, outDx, outDy);
}

static unsigned seed = 12345;
static float rnd(float from, float to) {
    seed = seed * 1103515245u + 12345u;
    return from + (to - from) * (float)((seed >> 8) & 0xffff) / 65535.0f;
}

// The defaults are that aim to the pixel and to the bit of what is carried, over every kind of frame
static void defaultsAreAsBefore(void) {
    long moved = 0, still = 0, fineFrames = 0, held = 0;
    for (int run = 0; run < 40; run++) {
        MotionAim now, was;
        memset(&now, 0, sizeof(now));
        now.ready = 1;
        now.speed = motionAimSpeedClamp(10 * (1 + (int)rnd(0.0f, 39.99f)));
        was = now;
        now.tune = motionAimTune(MOTION_AIM_VERTICAL_DEFAULT, MOTION_AIM_ACCEL_DEFAULT, MOTION_AIM_DEADZONE_DEFAULT);
        GyroMouse gyro = now.turn;
        int64_t t = 1000000000LL;
        float yaw = rnd(-3.0f, 3.0f), pitch = 0.0f, rate = 0.0f;
        int hold = 0, fine = 0;
        for (int i = 0; i < 5000; i++) {
            float kind = rnd(0.0f, 1.0f);
            t += kind < 0.01f ? 150000000LL : kind < 0.02f ? 0 : (int64_t)rnd(6000000.0f, 14000000.0f);
            if (rnd(0.0f, 1.0f) < 0.05f) {
                // still, slow, playing, a flick, or the tracking jumping
                static const float RATES[] = { 0.0f, 0.02f, 0.12f, 1.0f, 6.0f, 30.0f };
                rate = RATES[(int)rnd(0.0f, 5.99f)] * rnd(0.5f, 1.5f);
            }
            hold = rnd(0.0f, 1.0f) < 0.02f ? !hold : hold;
            fine = rnd(0.0f, 1.0f) < 0.02f ? !fine : fine;
            now.ready = was.ready = rnd(0.0f, 1.0f) >= 0.01f;
            yaw = headAimWrap(yaw + rnd(-rate, rate) * RAD);
            pitch = fmaxf(-1.55f, fminf(1.55f, pitch + rnd(-rate, rate) * RAD));
            int ax, ay, bx, by, cx, cy;
            motionAimTurn(&now, hold, fine, yaw, pitch, t, &ax, &ay);
            wasTurn(&was, hold, fine, yaw, pitch, t, &bx, &by);
            // the gyro mouse goes through the same step, and stays what it was too
            gyroMouseStep(&gyro, GYRO_MOUSE_ON, fine ? now.speed * MOTION_AIM_FINE_PERCENT / 100 : now.speed, 1,
                          now.ready, yaw, pitch, 0.0f, !hold, t, &cx, &cy);
            CHECK(ax == bx && ay == by && memcmp(&now.turn, &was.turn, sizeof(now.turn)) == 0);
            CHECK(cx == bx && cy == by && memcmp(&gyro, &was.turn, sizeof(gyro)) == 0);
            moved += bx != 0 || by != 0;
            still += bx == 0 && by == 0;
            fineFrames += fine && bx != 0;
            held += hold;
        }
    }
    CHECK(moved > 40000 && still > 20000 && fineFrames > 10000 && held > 10000);
}

static void tuning(void) {
    // Up and down on its own, left and right untouched
    Rig r = rig();
    r.m.tune.vertical = 50;
    turn(&r, 20, -1.0f, 1.0f);
    long x = r.x;
    CHECK(x >= 196 && x <= 199 && r.y <= -98 && r.y >= -100);
    r.fine = 1;
    turn(&r, 20, -1.0f, 1.0f);
    CHECK(r.x >= 78 && r.x <= 80 && r.y <= -39 && r.y >= -40);
    r.fine = 0;
    // The acceleration: nothing at 20 degrees a second, half of it at 135, all of it from 240, none in fine aim
    static const struct { float deg; float times; } AT[] = { { 0.2f, 1.0f }, { 1.35f, 1.5f }, { 2.4f, 2.0f }, { 4.0f, 2.0f } };
    for (int i = 0; i < 4; i++) {
        long plain[2], fast[2];
        for (int fine = 0; fine < 2; fine++) {
            r = rig();
            r.fine = fine;
            turn(&r, 50, -AT[i].deg, 0.0f);
            plain[fine] = r.x;
            r = rig();
            r.fine = fine;
            r.m.tune.accel = 100;
            turn(&r, 50, -AT[i].deg, 0.0f);
            fast[fine] = r.x;
        }
        CHECK(fabsf((float)fast[0] - (float)plain[0] * AT[i].times) <= 2.0f && fast[1] == plain[1]);
    }
    // The dead zone: at 0 the slowest turn counts whole, at 10 a slow one is nothing and a fast one loses 10 a second
    r = rig();
    r.m.tune.deadzone = 0;
    turn(&r, 100, -0.05f, 0.0f);
    CHECK(r.x >= 49 && r.x <= 50);
    turn(&r, 100, 0.0f, 0.0f);
    CHECK(r.x == 0 && r.y == 0);
    r.m.tune.deadzone = 10;
    turn(&r, 100, -0.09f, 0.0f);
    CHECK(r.x == 0);
    turn(&r, 20, -1.0f, 0.0f);
    CHECK(r.x >= 178 && r.x <= 181);
    // Out of range is the nearest there is
    GyroMouseTune t = motionAimTune(0, -1, -5);
    CHECK(t.vertical == MOTION_AIM_VERTICAL_MIN && t.accel == 0 && t.deadzone == 0);
    t = motionAimTune(900, 900, 900);
    CHECK(t.vertical == 200 && t.accel == 200 && t.deadzone == 10);
    CHECK(memcmp(&(GyroMouseTune){ 100, 0, 1 }, &GYRO_MOUSE_TUNE_DEFAULT, sizeof(t)) == 0);
}

int main(void) {
    defaultsAreAsBefore();
    tuning();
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
