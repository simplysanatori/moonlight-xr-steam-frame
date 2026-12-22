// Native (lane steam-controller): see xr_steamctl.h. GPLv3.
#include "xr_steamctl.h"

#include <string.h>

static const Vec3 UP = { 0.0f, 1.0f, 0.0f };
static const Vec3 RIGHT = { 1.0f, 0.0f, 0.0f };
static const Vec3 AHEAD = { 0.0f, 0.0f, -1.0f };

static float wrap(float a) {
    while (a > (float)M_PI) a -= 2.0f * (float)M_PI;
    while (a <= -(float)M_PI) a += 2.0f * (float)M_PI;
    return a;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static int finite3(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }

int scIsSteamController(unsigned vendor, unsigned product) {
    return vendor == 0x28de && product >= 0x1302 && product <= 0x1305;
}

// ---- orientation ----------------------------------------------------------------------------------

static void windowReset(ScOrient* s) {
    s->stillFor = 0.0f;
    s->samples = 0;
    memset(&s->gyroSum, 0, sizeof(s->gyroSum));
}

void scOrientReset(ScOrient* s) {
    Vec3 bias = s->bias;
    int known = s->biasKnown;
    memset(s, 0, sizeof(*s));
    s->q.w = 1.0f;
    s->bias = bias;
    s->biasKnown = known;
}

static void grow(Vec3* lo, Vec3* hi, Vec3 v) {
    lo->x = fminf(lo->x, v.x); lo->y = fminf(lo->y, v.y); lo->z = fminf(lo->z, v.z);
    hi->x = fmaxf(hi->x, v.x); hi->y = fmaxf(hi->y, v.y); hi->z = fmaxf(hi->z, v.z);
}

static float span(Vec3 lo, Vec3 hi) {
    return fmaxf(hi.x - lo.x, fmaxf(hi.y - lo.y, hi.z - lo.z));
}

static float length(Vec3 v) { return sqrtf(vecDot(v, v)); }

// The bias while the pad lies still: the mean of a window in which nothing moved
static void biasStep(ScOrient* s, Vec3 gyro, Vec3 accel, float dt) {
    if (s->samples == 0) {
        s->gyroMin = s->gyroMax = gyro;
        s->accelMin = s->accelMax = accel;
    }
    grow(&s->gyroMin, &s->gyroMax, gyro);
    grow(&s->accelMin, &s->accelMax, accel);
    s->gyroSum.x += gyro.x; s->gyroSum.y += gyro.y; s->gyroSum.z += gyro.z;
    s->samples++;
    s->stillFor += dt;
    if (span(s->gyroMin, s->gyroMax) > SC_STILL_GYRO_SPAN || span(s->accelMin, s->accelMax) > SC_STILL_ACCEL_SPAN) {
        windowReset(s);
        return;
    }
    if (s->stillFor < SC_STILL_SEC) {
        return;
    }
    float n = 1.0f / (float)s->samples;
    Vec3 mean = { s->gyroSum.x * n, s->gyroSum.y * n, s->gyroSum.z * n };
    Vec3 step = vecSub(mean, s->bias);
    if (s->biasKnown ? length(step) < SC_STILL_GYRO_STEP : length(mean) < SC_STILL_GYRO_MAX) {
        s->bias = mean;
        s->biasKnown = 1;
    }
    windowReset(s);
}

void scOrientStep(ScOrient* s, Vec3 gyro, Vec3 accel, float dt) {
    if (!finite3(gyro) || !finite3(accel)) {
        return;
    }
    float g = length(accel);
    int steady = fabsf(g - SC_GRAVITY) < SC_TILT_G_BAND * SC_GRAVITY;
    if (!s->valid) {
        // The tilt gravity gives, whichever way the pad faces
        if (g < 0.5f * SC_GRAVITY) {
            return;
        }
        Vec3 a = vecNorm(accel);
        Vec3 axis = vecCross(a, UP);
        float sine = length(axis);
        s->q = (XrQuaternionf){ 0.0f, 0.0f, 0.0f, 1.0f };
        if (sine > 1e-5f) {
            s->q = axisAngleQuat(vecNorm(axis), atan2f(sine, vecDot(a, UP)));
        }
        else if (a.y < 0.0f) {
            s->q = axisAngleQuat(AHEAD, (float)M_PI);
        }
        s->valid = 1;
        s->age = 0.0f;
        windowReset(s);
        return;
    }
    if (!(dt > 0.0f) || dt > SC_GAP_SEC) {
        windowReset(s);
        return;
    }
    biasStep(s, gyro, accel, dt);
    s->age += dt;
    Vec3 w = vecSub(gyro, s->bias);
    float rate = length(w);
    if (rate > 1e-6f) {
        s->q = quatNorm(quatMul(s->q, axisAngleQuat(vecNorm(w), rate * dt)));
    }
    if (steady) {
        // Which way the accelerometer says is up, in the level frame; turned back towards y
        Vec3 up = quatRotate(s->q, vecNorm(accel));
        Vec3 axis = vecCross(up, UP);
        float sine = length(axis);
        if (sine > 1e-5f) {
            float gain = s->age < SC_TILT_START_SEC ? SC_TILT_GAIN_START : SC_TILT_GAIN;
            float angle = atan2f(sine, vecDot(up, UP)) * fminf(gain * dt, 1.0f);
            s->q = quatNorm(quatMul(axisAngleQuat(vecNorm(axis), angle), s->q));
        }
    }
}

// ---- where the ray starts and points ----------------------------------------------------------------

float scYawOf(Vec3 d) { return atan2f(-d.x, -d.z); }
float scPitchOf(Vec3 d) { return atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z)); }

static Vec3 direction(float yaw, float pitch) {
    Vec3 d = { -sinf(yaw) * cosf(pitch), sinf(pitch), -cosf(yaw) * cosf(pitch) };
    return d;
}

// The way the head faces; straight up or down it is the crown's or the chin's
static float headYaw(XrQuaternionf q) {
    Vec3 f = quatRotate(q, AHEAD);
    if (fabsf(f.y) > 0.95f) {
        Vec3 up = quatRotate(q, UP);
        float s = f.y > 0.0f ? -1.0f : 1.0f;
        f = (Vec3){ up.x * s, 0.0f, up.z * s };
    }
    return scYawOf(f);
}

void scArmStep(ScArm* a, XrPosef head) {
    float yaw = headYaw(head.orientation);
    if (!a->valid) {
        a->bodyYaw = yaw;
        a->valid = 1;
        return;
    }
    float off = wrap(yaw - a->bodyYaw);
    a->bodyYaw = wrap(a->bodyYaw + off - clampf(off, -SC_ARM_FREE_RAD, SC_ARM_FREE_RAD));
}

Vec3 scArmOrigin(const ScArm* a, Vec3 head, Vec3 dir) {
    Vec3 body = direction(a->bodyYaw, 0.0f);
    return (Vec3){ head.x + body.x * SC_ARM_AHEAD + dir.x * SC_ARM_REACH,
                   head.y - SC_ARM_DOWN + dir.y * SC_ARM_REACH,
                   head.z + body.z * SC_ARM_AHEAD + dir.z * SC_ARM_REACH };
}

XrPosef scAimPose(const ScArm* a, const ScAim* aim, XrQuaternionf q, XrPosef head) {
    XrPosef p;
    p.orientation = quatNorm(quatMul(quatMul(axisAngleQuat(UP, aim->yaw), q), axisAngleQuat(RIGHT, aim->pitch)));
    Vec3 at = { head.position.x, head.position.y, head.position.z };
    Vec3 o = scArmOrigin(a, at, quatRotate(p.orientation, AHEAD));
    p.position = (XrVector3f){ o.x, o.y, o.z };
    return p;
}

void scRecentre(ScArm* a, ScAim* aim, XrQuaternionf q, XrPosef head, float distance) {
    a->bodyYaw = headYaw(head.orientation);
    a->valid = 1;
    Vec3 at = { head.position.x, head.position.y, head.position.z };
    Vec3 look = quatRotate(head.orientation, AHEAD);
    Vec3 target = { at.x + look.x * distance, at.y + look.y * distance, at.z + look.z * distance };
    // The start of the ray goes with its direction, so a few rounds
    Vec3 dir = look;
    for (int i = 0; i < 6; i++) {
        dir = vecNorm(vecSub(target, scArmOrigin(a, at, dir)));
    }
    // The tilt off the pad's own -z that gives the ray that height, then the heading. A tilt about the
    // pad's x and a roll of the pad mix, so the tilt is searched for rather than read off
    float want = clampf(scPitchOf(dir), -1.3f, 1.3f);
    float pitch = clampf(want - scPitchOf(quatRotate(q, AHEAD)), -1.5f, 1.5f);
    Vec3 f = AHEAD;
    for (int i = 0; i < 8; i++) {
        f = quatRotate(quatMul(q, axisAngleQuat(RIGHT, pitch)), AHEAD);
        pitch = clampf(pitch + want - scPitchOf(f), -1.5f, 1.5f);
    }
    aim->pitch = pitch;
    f = quatRotate(quatMul(q, axisAngleQuat(RIGHT, pitch)), AHEAD);
    aim->yaw = wrap(scYawOf(dir) - scYawOf(f));
}

// ---- pointer or gamepad -----------------------------------------------------------------------------

void scGateReset(ScGate* g) { memset(g, 0, sizeof(*g)); }

int scGateStep(ScGate* g, int wanted, int able, int held, int64_t now) {
    if (able) {
        g->lostNs = now;
    }
    int pointer = wanted && (able || (g->pointer && now - g->lostNs < SC_LINGER_NS));
    g->hostHeld &= held;
    g->pointHeld &= held;
    if (pointer == g->pointer) {
        return 0;
    }
    g->pointer = pointer;
    if (pointer) {
        g->pointHeld = held;
        g->hostHeld = 0;
    }
    else {
        g->hostHeld = held;
        g->pointHeld = 0;
    }
    return 1;
}

int scGateHostKeeps(ScGate* g, int held) {
    g->hostHeld &= held;
    return g->pointer ? held : g->hostHeld;
}

int scGatePointKeeps(ScGate* g, int held) {
    g->pointHeld &= held;
    return g->pointer ? g->pointHeld : held;
}

int scChordStep(ScChord* c, int held, int parts, int64_t now, int64_t hold) {
    if ((held & parts) != parts) {
        c->since = 0;
        c->fired = 0;
        return 0;
    }
    if (c->since == 0) {
        c->since = now;
    }
    if (c->fired || now - c->since < hold) {
        return 0;
    }
    c->fired = 1;
    return 1;
}

// ---- another process's space ------------------------------------------------------------------------

static Vec3 turned(float yaw, XrVector3f p) {
    Vec3 v = { p.x, p.y, p.z };
    return quatRotate(axisAngleQuat(UP, yaw), v);
}

void scSpaceStep(ScSpace* s, XrPosef theirs, XrPosef ours) {
    float yaw = wrap(headYaw(ours.orientation) - headYaw(theirs.orientation));
    float off = s->valid ? wrap(yaw - s->yaw) : 0.0f;
    // Where the estimate puts their head, against ours
    Vec3 h = turned(s->yaw, theirs.position);
    Vec3 miss = { ours.position.x - h.x - s->offset.x, ours.position.y - h.y - s->offset.y,
                  ours.position.z - h.z - s->offset.z };
    int jump = !s->valid || fabsf(off) > SC_SPACE_JUMP_RAD || length(miss) > SC_SPACE_JUMP_M;
    s->offFor = s->valid && jump ? s->offFor + 1 : 0;
    if (s->valid && jump && s->offFor < SC_SPACE_JUMP_FRAMES) {
        return;
    }
    float ease = jump ? 1.0f : SC_SPACE_EASE;
    s->yaw = s->valid ? wrap(s->yaw + off * ease) : yaw;
    h = turned(s->yaw, theirs.position);
    Vec3 to = { ours.position.x - h.x, ours.position.y - h.y, ours.position.z - h.z };
    s->offset.x += (to.x - s->offset.x) * ease;
    s->offset.y += (to.y - s->offset.y) * ease;
    s->offset.z += (to.z - s->offset.z) * ease;
    s->offFor = 0;
    s->valid = 1;
}

XrPosef scSpaceApply(const ScSpace* s, XrPosef theirs) {
    XrPosef p;
    Vec3 at = turned(s->yaw, theirs.position);
    p.position = (XrVector3f){ at.x + s->offset.x, at.y + s->offset.y, at.z + s->offset.z };
    p.orientation = quatNorm(quatMul(axisAngleQuat(UP, s->yaw), theirs.orientation));
    return p;
}

XrPosef scAnchorRay(XrPosef cursor, XrPosef body) {
    Vec3 to = { body.position.x - cursor.position.x, body.position.y - cursor.position.y,
                body.position.z - cursor.position.z };
    if (length(to) > SC_ANCHOR_FAR_M) {
        Vec3 d = quatRotate(cursor.orientation, AHEAD);
        float along = vecDot(to, d);
        cursor.position.x += d.x * along;
        cursor.position.y += d.y * along;
        cursor.position.z += d.z * along;
    }
    return cursor;
}

float scPadTilt(float travel, float dt) {
    if (!(dt > 0.0f) || !isfinite(travel)) {
        return 0.0f;
    }
    // travel of 2 is the whole pad
    float v = clampf(travel * 0.5f * SC_PAD_NOTCHES / dt / 7.5f, -1.0f, 1.0f);
    if (fabsf(v) < 0.005f) {
        return 0.0f;
    }
    // The stick's dead zone is taken off again where it is read, so it is put on here
    return (v > 0.0f ? SC_STICK_DEADZONE : -SC_STICK_DEADZONE) + v * (1.0f - SC_STICK_DEADZONE);
}
