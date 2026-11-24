// The free pointer's ray (mouse_ray.h, mouse_pointer.cpp): where it starts, which way the mouse turns it,
// that the head leaves it where it is, waking, the controllers' way of taking the pointer back (last used
// wins), never during a press, and resting. GPLv3.
#include <math.h>
#include <string.h>

#include "check.h"
#include "mouse_ray.h"

#define MS 1000000LL
static MouseRay* g_ray;
static MouseRayIn in;
static MouseRayPose aim;
static int took;

static int step(int ms, float dx, float dy) {
    in.nowNs += ms * MS;
    in.dx = dx;
    in.dy = dy;
    int r = mouse_ray_step(g_ray, &in, &aim, &took);
    in.wake = in.used = 0;
    return r;
}
static void dir(const MouseRayPose* p, float* x, float* y, float* z) {
    const float* q = p->q;
    *x = -2.0f * (q[0] * q[2] + q[3] * q[1]);
    *y = -2.0f * (q[1] * q[2] - q[3] * q[0]);
    *z = -(1.0f - 2.0f * (q[0] * q[0] + q[1] * q[1]));
}
static MouseRayPose yawed(float deg, float x, float y, float z) {
    float h = deg * 3.14159265f / 360.0f;
    MouseRayPose p = {{0.0f, sinf(h), 0.0f, cosf(h)}, {x, y, z}};
    return p;
}
static float angleTo(float yawDeg) {
    float x, y, z, r = yawDeg * 3.14159265f / 180.0f;
    dir(&aim, &x, &y, &z);
    float d = x * -sinf(r) + z * -cosf(r);
    return acosf(d > 1.0f ? 1.0f : d) * 180.0f / 3.14159265f;
}
static void begin(void) {
    mouse_ray_free(g_ray);
    g_ray = mouse_ray_new();
    memset(&in, 0, sizeof(in));
    in.nowNs = 1000 * MS;
    in.idleNs = 30000 * MS;
    in.headValid = 1;
    in.head = yawed(20.0f, 0.1f, 1.6f, 0.2f);
    in.present = in.wake = 1;
    CHECK(step(10, 0, 0) == 1 && took == 1);
}

int main(void) {
    // pinned: nothing
    g_ray = mouse_ray_new();
    memset(&in, 0, sizeof(in));
    CHECK(step(10, 500, 0) == 0);
    // switched on: from the eye, where the head looks
    begin();
    CHECK_NEAR(aim.p[0], 0.1, 1e-5);
    CHECK_NEAR(aim.p[1], 1.6, 1e-5);
    CHECK_NEAR(angleTo(20.0f), 0.0, 0.05);
    CHECK(step(10, 0, 0) == 1 && took == 0);
    // 100 counts right: 3 degrees right (yaw down); 100 down: 3 degrees down, its x axis level
    CHECK(step(10, 100, 0) == 1);
    CHECK_NEAR(angleTo(17.0f), 0.0, 0.05);
    CHECK(step(10, 0, 100) == 1);
    float x, y, z;
    dir(&aim, &x, &y, &z);
    CHECK_NEAR(asinf(y) * 180.0f / 3.14159265f, -3.0, 0.05);
    CHECK_NEAR(2.0f * (aim.q[0] * aim.q[1] + aim.q[3] * aim.q[2]), 0.0, 1e-5);
    // the head turning and leaning leaves it
    MouseRayPose was = aim;
    in.head = yawed(-10.0f, 0.2f, 1.6f, 0.2f);
    CHECK(step(10, 0, 0) == 1 && !memcmp(&was, &aim, sizeof(aim)));
    // never past 85 degrees up
    CHECK(step(10, 0, -9000) == 1);
    dir(&aim, &x, &y, &z);
    CHECK_NEAR(asinf(y) * 180.0f / 3.14159265f, 85.0, 0.1);

    // a controller moved on purpose has the pointer back, half a second after the mouse at the least
    begin();
    in.controller[0] = 1;
    in.controllerAim[0] = yawed(0.0f, 0, 1, 0);
    CHECK(step(10, 1, 0) == 1);
    for (int i = 0; i < 30; i++) { // 300 ms of it: too soon
        in.controllerAim[0].p[0] += 0.01f;
        CHECK(step(10, 0, 0) == 1);
    }
    for (int i = 0; i < 40; i++) step(10, 0, 0); // held still past the quiet time: the mouse keeps it
    CHECK(step(10, 0, 0) == 1);
    int left = 0;
    for (int i = 0; i < 20 && !left; i++) {
        in.controllerAim[0].p[0] += 0.01f;
        left = step(10, 0, 0) == 0;
    }
    CHECK(left);
    // a resting mouse's jitter does not take it back, a deliberate move does, where it was
    for (int i = 0; i < 20; i++) CHECK(step(100, 1, 0) == 0);
    float before = 20.0f - 0.03f;
    CHECK(step(1500, 0, 0) == 0);
    CHECK(step(10, 30, 0) == 0);
    CHECK(step(10, 20, 0) == 1 && took == 1);
    CHECK(angleTo(before) < 1.0f);
    // turned well away meanwhile, it comes up where the head looks
    in.other = 1;
    CHECK(step(10, 0, 0) == 0);
    in.other = 0;
    in.head = yawed(90.0f, 0.1f, 1.6f, 0.2f);
    in.used = 1;
    CHECK(step(3000, 0, 0) == 1 && took == 1);
    CHECK_NEAR(angleTo(90.0f), 0.0, 0.05);

    // a press elsewhere takes it at once, but never while one of the mouse's buttons is held
    begin();
    in.held = 1;
    in.other = 1;
    CHECK(step(60000, 0, 0) == 1);
    in.held = 0;
    CHECK(step(10, 0, 0) == 0);

    // idle: rests; sooner where the head points
    begin();
    CHECK(step(29000, 0, 0) == 1 && step(1100, 0, 0) == 0);
    begin();
    in.idleNs = 5000 * MS;
    CHECK(step(5100, 0, 0) == 0);

    // the mode or the mouse gone; and the frame changed under it
    begin();
    in.present = 0;
    CHECK(step(10, 5, 5) == 0);
    in.present = in.wake = 1;
    CHECK(step(10, 0, 0) == 1);
    in.head = yawed(-40.0f, 0, 0, 0);
    mouse_ray_recentre(g_ray);
    CHECK(step(10, 0, 0) == 1);
    CHECK_NEAR(angleTo(-40.0f), 0.0, 0.05);
    // no head yet: nothing to start from
    begin();
    in.present = 0;
    step(10, 0, 0);
    in.present = in.wake = 1;
    in.headValid = 0;
    CHECK(step(10, 0, 0) == 0);
    in.headValid = 1;
    CHECK(step(10, 0, 0) == 1);
    mouse_ray_free(g_ray);
    return checksDone("mouse_ray");
}
