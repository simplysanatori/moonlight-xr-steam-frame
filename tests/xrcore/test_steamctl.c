// The 2026 Steam Controller as a pointer (xr_steamctl.h): the filter over made-up sensor data (lying
// still with a bias, a slow turn, a fast one, an hour of drift with the bias known, a tilt), the arm, the
// recentre, who has the pad, and another process's space into ours. New in this fork.
#include <math.h>
#include <string.h>

#include "check.h"
#include "xr_steamctl.h"

#define DEG (57.2957795f)
#define DT 0.004f
#define MS 1000000LL

static const Vec3 kAhead = { 0.0f, 0.0f, -1.0f };
static const Vec3 kUp = { 0.0f, 1.0f, 0.0f };

static unsigned g_seed = 1;
static float noise(float size) {
    g_seed = g_seed * 1103515245u + 12345u;
    return size * ((float)((g_seed >> 16) & 0x7fff) / 16383.5f - 1.0f);
}

// A pad really at q turning at w (its own axes): what its sensors read, with a bias and noise
typedef struct { XrQuaternionf q; Vec3 bias; float gyroNoise, accelNoise; } Pad;

static void padStep(Pad* p, ScOrient* s, Vec3 w, float seconds) {
    int n = (int)lroundf(seconds / DT);
    float rate = sqrtf(vecDot(w, w));
    for (int i = 0; i < n; i++) {
        if (rate > 0.0f) {
            p->q = quatNorm(quatMul(p->q, axisAngleQuat(vecNorm(w), rate * DT)));
        }
        Vec3 up = { 0.0f, SC_GRAVITY, 0.0f };
        Vec3 a = quatRotate(quatConj(p->q), up);
        Vec3 g = { w.x + p->bias.x + noise(p->gyroNoise), w.y + p->bias.y + noise(p->gyroNoise),
                   w.z + p->bias.z + noise(p->gyroNoise) };
        a.x += noise(p->accelNoise);
        a.y += noise(p->accelNoise);
        a.z += noise(p->accelNoise);
        scOrientStep(s, g, a, DT);
    }
}

static Pad flat(void) {
    Pad p = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f }, 0.003f, 0.03f };
    return p;
}

static float yawOf(const ScOrient* s) { return scYawOf(quatRotate(s->q, kAhead)) * DEG; }
static float pitchOf(const ScOrient* s) { return scPitchOf(quatRotate(s->q, kAhead)) * DEG; }

static ScOrient fresh(void) {
    ScOrient s;
    memset(&s, 0, sizeof(s));
    scOrientReset(&s);
    return s;
}

static void testStill(void) {
    Pad p = flat();
    p.bias = (Vec3){ 0.02f, -0.03f, 0.01f };
    ScOrient s = fresh();
    CHECK(!s.valid);
    Vec3 none = { 0.0f, 0.0f, 0.0f };
    padStep(&p, &s, none, 2.0f);
    CHECK(s.valid && s.biasKnown);
    CHECK_NEAR(s.bias.x, 0.02, 1e-3);
    CHECK_NEAR(s.bias.y, -0.03, 1e-3);
    CHECK_NEAR(s.bias.z, 0.01, 1e-3);
    // Two minutes on the table: the heading stays where it is
    float was = yawOf(&s);
    padStep(&p, &s, none, 120.0f);
    CHECK_NEAR(yawOf(&s), was, 0.5);
    CHECK_NEAR(pitchOf(&s), 0.0, 0.3);
    // The bias outlives a reset, the direction does not
    scOrientReset(&s);
    CHECK(!s.valid && s.biasKnown);
    CHECK_NEAR(s.bias.y, -0.03, 1e-3);
}

static void testSlowTurn(void) {
    // 5 degrees a second, with the hand's own shake: a turn, not a bias
    Pad p = flat();
    p.gyroNoise = 0.03f;
    ScOrient s = fresh();
    Vec3 none = { 0.0f, 0.0f, 0.0f }, slow = { 0.0f, 5.0f / DEG, 0.0f };
    padStep(&p, &s, none, 0.1f);
    float was = yawOf(&s);
    padStep(&p, &s, slow, 9.0f);
    CHECK_NEAR(yawOf(&s) - was, 45.0, 1.0);
    // Even as steady as a motor, once a bias is known: 5 deg/s is past what one drifts by
    p = flat();
    s = fresh();
    padStep(&p, &s, none, 2.0f);
    was = yawOf(&s);
    padStep(&p, &s, slow, 9.0f);
    CHECK_NEAR(yawOf(&s) - was, 45.0, 1.0);
}

static void testFastTurn(void) {
    Pad p = flat();
    ScOrient s = fresh();
    Vec3 none = { 0.0f, 0.0f, 0.0f };
    padStep(&p, &s, none, 1.0f);
    // A quarter turn to the right in a tenth of a second and back, ten times
    Vec3 right = { 0.0f, -900.0f / DEG, 0.0f }, left = { 0.0f, 900.0f / DEG, 0.0f };
    float was = yawOf(&s);
    padStep(&p, &s, right, 0.1f);
    CHECK_NEAR(yawOf(&s) - was, -90.0, 1.0);
    padStep(&p, &s, left, 0.1f);
    for (int i = 0; i < 9; i++) {
        padStep(&p, &s, right, 0.1f);
        padStep(&p, &s, left, 0.1f);
    }
    CHECK_NEAR(yawOf(&s), was, 1.5);
    // Up by 40 degrees, held there: the tilt is gravity's and stays
    Vec3 upward = { 400.0f / DEG, 0.0f, 0.0f };
    padStep(&p, &s, upward, 0.1f);
    CHECK_NEAR(pitchOf(&s), 40.0, 1.0);
    padStep(&p, &s, none, 20.0f);
    CHECK_NEAR(pitchOf(&s), 40.0, 0.5);
}

static void testDrift(void) {
    // In the hand: never still, a bias left over of 0.1 deg/s about every axis. The heading goes with
    // it, no more; the tilt does not
    Pad p = flat();
    p.gyroNoise = 0.05f;
    p.accelNoise = 0.3f;
    p.bias = (Vec3){ 0.1f / DEG, 0.1f / DEG, 0.1f / DEG };
    ScOrient s = fresh();
    Vec3 none = { 0.0f, 0.0f, 0.0f };
    padStep(&p, &s, none, 0.6f);
    float was = yawOf(&s);
    padStep(&p, &s, none, 60.0f);
    CHECK_NEAR(yawOf(&s) - was, 6.0, 1.5);
    CHECK_NEAR(pitchOf(&s), 0.0, 1.0);
    // Put down: the bias is learnt, and the heading stops
    p.gyroNoise = 0.003f;
    p.accelNoise = 0.03f;
    padStep(&p, &s, none, 2.0f);
    CHECK(s.biasKnown);
    was = yawOf(&s);
    padStep(&p, &s, none, 60.0f);
    CHECK_NEAR(yawOf(&s), was, 0.5);
}

static void testBadSamples(void) {
    Pad p = flat();
    ScOrient s = fresh();
    Vec3 none = { 0.0f, 0.0f, 0.0f }, w = { 0.0f, 1.0f, 0.0f }, g = { 0.0f, SC_GRAVITY, 0.0f };
    Vec3 nan3 = { NAN, 0.0f, 0.0f };
    // No accelerometer yet: no direction
    scOrientStep(&s, w, none, DT);
    CHECK(!s.valid);
    padStep(&p, &s, none, 0.2f);
    XrQuaternionf was = s.q;
    scOrientStep(&s, nan3, g, DT);
    scOrientStep(&s, w, nan3, DT);
    scOrientStep(&s, w, g, 0.0f);
    scOrientStep(&s, w, g, -1.0f);
    scOrientStep(&s, w, g, 5.0f);   // the pad slept: not five seconds of turn
    CHECK(memcmp(&was, &s.q, sizeof(was)) == 0);
    // Shaken: the accelerometer is not gravity then, and the tilt is left alone
    Vec3 shake = { 0.0f, 0.0f, 3.0f * SC_GRAVITY };
    for (int i = 0; i < 50; i++) scOrientStep(&s, none, shake, DT);
    CHECK_NEAR(pitchOf(&s), 0.0, 0.5);
    // Upside down from the start is a direction too
    ScOrient u = fresh();
    Vec3 down = { 0.0f, -SC_GRAVITY, 0.0f };
    scOrientStep(&u, none, down, DT);
    CHECK(u.valid);
    CHECK_NEAR(quatRotate(u.q, kUp).y, -1.0, 1e-3);
}

static XrPosef headAt(float x, float y, float z, float yaw, float pitch) {
    Vec3 right = { 1.0f, 0.0f, 0.0f };
    XrPosef h;
    h.orientation = quatMul(axisAngleQuat(kUp, yaw / DEG), axisAngleQuat(right, pitch / DEG));
    h.position = (XrVector3f){ x, y, z };
    return h;
}

// How far the ray misses a point by, metres
static float missOf(XrPosef ray, Vec3 p) {
    Vec3 to = { p.x - ray.position.x, p.y - ray.position.y, p.z - ray.position.z };
    Vec3 d = quatRotate(ray.orientation, kAhead);
    float along = vecDot(to, d);
    Vec3 off = { to.x - d.x * along, to.y - d.y * along, to.z - d.z * along };
    return along > 0.0f ? sqrtf(vecDot(off, off)) : 100.0f;
}

static void testArm(void) {
    ScArm a;
    memset(&a, 0, sizeof(a));
    XrPosef head = headAt(0.0f, 1.6f, 0.0f, 0.0f, 0.0f);
    scArmStep(&a, head);
    CHECK(a.valid);
    Vec3 at = { 0.0f, 1.6f, 0.0f };
    Vec3 o = scArmOrigin(&a, at, kAhead);
    CHECK_NEAR(o.x, 0.0, 1e-5);
    CHECK_NEAR(o.y, 1.6 - SC_ARM_DOWN, 1e-5);
    CHECK_NEAR(o.z, -(SC_ARM_AHEAD + SC_ARM_REACH), 1e-5);
    // Looking about does not move the hands; turning round does, less the free part
    scArmStep(&a, headAt(0.0f, 1.6f, 0.0f, 30.0f, -20.0f));
    CHECK_NEAR(a.bodyYaw * DEG, 0.0, 1e-3);
    scArmStep(&a, headAt(0.0f, 1.6f, 0.0f, 90.0f, 0.0f));
    CHECK_NEAR(a.bodyYaw * DEG, 90.0 - SC_ARM_FREE_RAD * DEG, 0.01);
    // Over the back of the circle it goes the short way
    a.bodyYaw = 170.0f / DEG;
    scArmStep(&a, headAt(0.0f, 1.6f, 0.0f, -140.0f, 0.0f));
    CHECK_NEAR(a.bodyYaw * DEG, -140.0 - SC_ARM_FREE_RAD * DEG, 0.01);
    // Straight down (a headset looked out of at one's lap) is still a heading
    scArmStep(&a, headAt(0.0f, 1.6f, 0.0f, 0.0f, -90.0f));
    CHECK(isfinite(a.bodyYaw));
}

static void testRecentre(void) {
    static const float pads[][3] = { { 0, 0, 0 }, { 120, 35, 0 }, { -170, -40, 12 }, { 75, 60, -20 } };
    static const float heads[][2] = { { 0, 0 }, { 40, -15 }, { -160, 20 }, { 179, 5 } };
    Vec3 right = { 1.0f, 0.0f, 0.0f };
    for (int i = 0; i < 4; i++) {
        // However the pad is held: its heading, its tilt, its roll
        XrQuaternionf q = quatMul(axisAngleQuat(kUp, pads[i][0] / DEG),
                                  quatMul(axisAngleQuat(right, pads[i][1] / DEG), axisAngleQuat(kAhead, pads[i][2] / DEG)));
        for (int k = 0; k < 4; k++) {
            XrPosef head = headAt(0.3f, 1.5f, -0.4f, heads[k][0], heads[k][1]);
            ScArm a;
            ScAim aim;
            memset(&a, 0, sizeof(a));
            memset(&aim, 0, sizeof(aim));
            scRecentre(&a, &aim, q, head, 2.5f);
            Vec3 look = quatRotate(head.orientation, kAhead);
            Vec3 target = { 0.3f + look.x * 2.5f, 1.5f + look.y * 2.5f, -0.4f + look.z * 2.5f };
            XrPosef ray = scAimPose(&a, &aim, q, head);
            CHECK_NEAR(missOf(ray, target), 0.0, 0.01);
            // Turned right by 10 degrees in the room, the ray goes right by 10
            XrPosef turned = scAimPose(&a, &aim, quatMul(axisAngleQuat(kUp, -10.0f / DEG), q), head);
            float by = scYawOf(quatRotate(turned.orientation, kAhead)) - scYawOf(quatRotate(ray.orientation, kAhead));
            by = remainderf(by * DEG, 360.0f);
            CHECK_NEAR(by, -10.0, 0.05);
        }
    }
}

static void testGate(void) {
    enum { A = 0x1000, B = 0x2000 };
    ScGate g;
    scGateReset(&g);
    int64_t t = 1000 * MS;
    // Nothing asks for it: the game's, whatever is pressed
    CHECK(scGateStep(&g, 0, 1, A, t) == 0 && !g.pointer);
    CHECK(scGateHostKeeps(&g, A) == 0);
    CHECK(scGatePointKeeps(&g, A) == A);
    // Asked, with nothing to point with (no sensors, no tracking): still the game's
    CHECK(scGateStep(&g, 1, 0, A, t) == 0 && !g.pointer);
    // The pointer's now. A was down for the game: it is let go there and is no click here
    CHECK(scGateStep(&g, 1, 1, A, t) == 1 && g.pointer);
    CHECK(scGateHostKeeps(&g, A) == A);
    CHECK(scGatePointKeeps(&g, A) == A);
    CHECK(scGatePointKeeps(&g, A | B) == A);
    CHECK(scGatePointKeeps(&g, 0) == 0);
    CHECK(scGatePointKeeps(&g, A) == 0);   // pressed again: a click
    // Tracking gone for a moment: nobody's but the pointer's
    CHECK(scGateStep(&g, 1, 0, A, t + 900 * MS) == 0 && g.pointer);
    CHECK(scGateHostKeeps(&g, A) == A);
    // For good: the game's, once A is let go
    CHECK(scGateStep(&g, 1, 0, A, t + 1100 * MS) == 1 && !g.pointer);
    CHECK(scGateHostKeeps(&g, A | B) == A);
    CHECK(scGateHostKeeps(&g, B) == 0);
    CHECK(scGateHostKeeps(&g, A | B) == 0);
    // Never both: whatever is down, at every step of the way, one side or neither has it
    unsigned seed = 7;
    for (int i = 0; i < 5000; i++) {
        seed = seed * 1103515245u + 12345u;
        int held = (int)((seed >> 16) & 7) * A;
        scGateStep(&g, (seed >> 20) & 1, (seed >> 21) & 1, held, t + i * 30 * MS);
        int host = held & ~scGateHostKeeps(&g, held), point = held & ~scGatePointKeeps(&g, held);
        CHECK((host & point) == 0);
        CHECK(!(g.pointer && host) && !(!g.pointer && point));
    }
}

static void testChord(void) {
    ScChord c = { 0, 0 };
    int parts = 0x30000;
    int64_t t = 5000 * MS;
    CHECK(!scChordStep(&c, 0x10000, parts, t, 500 * MS));
    CHECK(!scChordStep(&c, parts, parts, t, 500 * MS));
    CHECK(!scChordStep(&c, parts, parts, t + 499 * MS, 500 * MS));
    CHECK(scChordStep(&c, parts | 1, parts, t + 500 * MS, 500 * MS));
    CHECK(!scChordStep(&c, parts, parts, t + 2000 * MS, 500 * MS));
    CHECK(!scChordStep(&c, 0, parts, t + 2100 * MS, 500 * MS));
    CHECK(!scChordStep(&c, parts, parts, t + 2200 * MS, 500 * MS));
    CHECK(scChordStep(&c, parts, parts, t + 2700 * MS, 500 * MS));
}

static void testSpace(void) {
    // Their space is ours turned by 50 degrees and moved
    ScSpace truth = { 1, 50.0f / DEG, { 1.0f, -0.2f, 2.0f }, 0 }, s;
    memset(&s, 0, sizeof(s));
    XrPosef theirs = headAt(0.1f, 1.7f, 0.2f, 20.0f, -10.0f);
    scSpaceStep(&s, theirs, scSpaceApply(&truth, theirs));
    CHECK(s.valid);
    XrPosef hand = headAt(0.4f, 1.2f, -0.3f, -35.0f, 15.0f);
    XrPosef want = scSpaceApply(&truth, hand), got = scSpaceApply(&s, hand);
    CHECK_NEAR(got.position.x, want.position.x, 1e-3);
    CHECK_NEAR(got.position.y, want.position.y, 1e-3);
    CHECK_NEAR(got.position.z, want.position.z, 1e-3);
    CHECK_NEAR(fabsf(got.orientation.x * want.orientation.x + got.orientation.y * want.orientation.y
                     + got.orientation.z * want.orientation.z + got.orientation.w * want.orientation.w), 1.0, 1e-5);
    // The head shaking, each side's reading of it a few milliseconds from the other's: the hand holds still
    float worst = 0.0f;
    for (int i = 0; i < 400; i++) {
        float yaw = 20.0f + 15.0f * sinf(i * 0.1f), later = 20.0f + 15.0f * sinf(i * 0.1f + 0.05f);
        scSpaceStep(&s, headAt(0.1f, 1.7f, 0.2f, yaw, 0.0f),
                    scSpaceApply(&truth, headAt(0.1f, 1.7f, 0.2f, later, 0.0f)));
        got = scSpaceApply(&s, hand);
        worst = fmaxf(worst, fabsf(got.position.x - want.position.x) + fabsf(got.position.z - want.position.z));
    }
    CHECK(worst < 0.01f);
    // One bad reading is not a move; a recentre is, within a fifth of a second
    scSpaceStep(&s, theirs, headAt(9.0f, 9.0f, 9.0f, 0.0f, 0.0f));
    CHECK_NEAR(scSpaceApply(&s, hand).position.x, want.position.x, 0.02);
    ScSpace moved = { 1, -80.0f / DEG, { 0.0f, 0.1f, 0.0f }, 0 };
    for (int i = 0; i < SC_SPACE_JUMP_FRAMES; i++) {
        scSpaceStep(&s, theirs, scSpaceApply(&moved, theirs));
    }
    want = scSpaceApply(&moved, hand);
    got = scSpaceApply(&s, hand);
    CHECK_NEAR(got.position.x, want.position.x, 1e-3);
    CHECK_NEAR(got.position.z, want.position.z, 1e-3);
}

static void testAnchorAndPad(void) {
    XrPosef body = headAt(0.2f, 1.1f, -0.3f, 0.0f, 0.0f);
    XrPosef near = headAt(0.2f, 1.099f, -0.306f, 10.0f, 5.0f);
    XrPosef same = scAnchorRay(near, body);
    CHECK_NEAR(same.position.z, near.position.z, 1e-6);
    // 4 m back along the same ray: started at the controller again, pointing the same way
    XrPosef far = near;
    Vec3 d = quatRotate(near.orientation, kAhead);
    far.position.x -= 4.0f * d.x;
    far.position.y -= 4.0f * d.y;
    far.position.z -= 4.0f * d.z;
    XrPosef back = scAnchorRay(far, body);
    CHECK_NEAR(back.position.x, near.position.x, 0.01);
    CHECK_NEAR(back.position.y, near.position.y, 0.01);
    CHECK_NEAR(back.position.z, near.position.z, 0.01);
    CHECK(memcmp(&back.orientation, &near.orientation, sizeof(back.orientation)) == 0);

    CHECK(scPadTilt(0.0f, 0.011f) == 0.0f && scPadTilt(0.1f, 0.0f) == 0.0f && scPadTilt(NAN, 0.01f) == 0.0f);
    CHECK(scPadTilt(0.01f, 0.011f) > SC_STICK_DEADZONE && scPadTilt(-0.01f, 0.011f) < -SC_STICK_DEADZONE);
    CHECK_NEAR(scPadTilt(5.0f, 0.011f), 1.0, 1e-6);

    CHECK(scIsSteamController(0x28de, 0x1302) && scIsSteamController(0x28de, 0x1305));
    CHECK(!scIsSteamController(0x28de, 0x1102) && !scIsSteamController(0x28de, 0x11ff)
          && !scIsSteamController(0x045e, 0x1302));
}

int main(void) {
    testStill();
    testSlowTurn();
    testFastTurn();
    testDrift();
    testBadSamples();
    testArm();
    testRecentre();
    testGate();
    testChord();
    testSpace();
    testAnchorAndPad();
    return checksDone("xr_steamctl");
}
