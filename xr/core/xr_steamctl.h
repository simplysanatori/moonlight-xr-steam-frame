// Native (lane steam-controller): the 2026 Steam Controller as a pointer, the arithmetic of it. Two
// sources feed one ray (xr/xr_steam.c): Controller Utils' SteamVR driver, which tracks the
// controller with the headset's cameras (its poses come from another process, in SteamVR's own
// space), and the controller's own gyroscope and accelerometer, which give a direction and no place.
//
//   - scOrient: gyroscope and accelerometer to an orientation: the gyroscope integrated, its bias
//     learnt while the controller lies still, the tilt pulled back to gravity. Nothing measures the
//     heading, so it drifts slowly and is set again by a recentre.
//   - scArm: where the ray starts, from the head's pose: a pad held in both hands in front of the
//     body, which comes round with the head only once the head has turned well away from it.
//   - scRecentre: the ray put on the point the head looks at, however the controller is held then.
//   - scGate: whether the controller is the pointer or a gamepad, so no press is ever both.
//   - scSpace: another process's poses (y up, its own origin and heading) into ours, by the head,
//     which both sides know.
//
// Plain arithmetic over values handed in, no clock and no calls. Axes are SDL's for a pad, which are
// OpenXR's for a hand: x right, y up, z towards you, so the pad points along its own -z. GPLv3.
#ifndef MLXR_XR_STEAMCTL_H
#define MLXR_XR_STEAMCTL_H

#include <stdint.h>

#include "xr_math.h"

// The steam_controller_pointer setting's values, in the order it lists them: never a pointer; one while
// Controller Utils tracks it; and from its own gyroscope as well when nothing tracks it
#define SC_POINTER_OFF 0
#define SC_POINTER_TRACKED 1
#define SC_POINTER_GYRO 2
#define SC_POINTER_COUNT 3

// Valve's 2026 Steam Controller: by cable, over Bluetooth, and its two wireless receivers
int scIsSteamController(unsigned vendor, unsigned product);

// ---- orientation ----------------------------------------------------------------------------------

#define SC_GRAVITY 9.80665f
// Still: over this long neither sensor moved by more than its limit (from least to most on any axis)
// and the turn read is one a bias can be. A hand never holds a pad that still.
#define SC_STILL_SEC 0.6f
#define SC_STILL_GYRO_SPAN 0.02f    // rad/s, about 1.1 deg/s
#define SC_STILL_ACCEL_SPAN 0.25f   // m/s^2
#define SC_STILL_GYRO_MAX 0.09f     // rad/s, about 5 deg/s, before a bias is known
#define SC_STILL_GYRO_STEP 0.026f   // and how far from the known one after that, about 1.5 deg/s
// How much of the way to gravity the tilt is pulled a second, and how far from 1 g the accelerometer
// may read for it: past that the hand is moving the pad, not holding it
#define SC_TILT_GAIN 1.0f
#define SC_TILT_GAIN_START 8.0f     // for the first SC_TILT_START_SEC
#define SC_TILT_START_SEC 0.5f
#define SC_TILT_G_BAND 0.12f
// Samples further apart than this are a gap: nothing is turned across it
#define SC_GAP_SEC 0.1f

typedef struct {
    int valid;             // q is a direction (an accelerometer sample came)
    XrQuaternionf q;       // the pad in a level frame of its own: y up, any heading
    Vec3 bias;             // rad/s, taken off every reading
    int biasKnown;
    float age;             // seconds since q was first set
    // The window stillness is read over
    float stillFor;
    Vec3 gyroMin, gyroMax, accelMin, accelMax, gyroSum;
    int samples;
} ScOrient;

void scOrientReset(ScOrient* s);   // the bias is kept: it is the pad's, not the session's
// One sample: gyro rad/s, accel m/s^2 (a pad lying flat reads 0, 9.81, 0), dt seconds since the last
void scOrientStep(ScOrient* s, Vec3 gyro, Vec3 accel, float dt);

// ---- where the ray starts and points ----------------------------------------------------------------

// The hands below and in front of the eyes, metres, and the pad from the elbows out along the ray
#define SC_ARM_DOWN 0.36f
#define SC_ARM_AHEAD 0.12f
#define SC_ARM_REACH 0.22f
// How far the head turns before the body is taken to have turned too
#define SC_ARM_FREE_RAD 0.61f       // 35 degrees

typedef struct {
    int valid;
    float bodyYaw;   // radians, a turn about +y
} ScArm;

typedef struct {
    float yaw;       // the pad's own frame's heading in ours
    float pitch;     // how far the ray is tilted from the pad's -z, about its x
} ScAim;

// The heading and the tilt of a direction, and back: 0 and 0 is -z
float scYawOf(Vec3 dir);
float scPitchOf(Vec3 dir);
// Turns the body with the head; the head's yaw read off its -z
void scArmStep(ScArm* a, XrPosef head);
// Where the ray starts for a direction of aim
Vec3 scArmOrigin(const ScArm* a, Vec3 head, Vec3 dir);
// The whole ray: q off scOrient through the last recentre, from the arm
XrPosef scAimPose(const ScArm* a, const ScAim* aim, XrQuaternionf q, XrPosef head);
// The ray put on the point distance metres along where the head looks. The body comes round too.
void scRecentre(ScArm* a, ScAim* aim, XrQuaternionf q, XrPosef head, float distance);

// ---- pointer or gamepad -----------------------------------------------------------------------------

// Bits of the pad beside its buttons' own flags (Limelight's, which stay below bit 24)
#define SC_HELD_LT (1 << 24)
#define SC_HELD_RT (1 << 25)
#define SC_HELD_LS (1 << 26)
#define SC_HELD_RS (1 << 27)

// The pointer gone (tracking lost) but still the pointer's for this long, so a moment behind a knee
// does not hand the pad to the game with a finger on the trigger
#define SC_LINGER_NS 1000000000LL

typedef struct {
    int pointer;        // the pad is the pointer's: the host has it at rest
    int64_t lostNs;     // when the pointer last had something to point with
    int hostHeld;       // down since before the pad was the host's: not the game's until let go
    int pointHeld;      // the same the other way
} ScGate;

void scGateReset(ScGate* g);
// Once a frame. wanted: the setting, pointer mode and our own window say pointer. able: there is a ray
// this frame. held: what is down on the pad (flags and SC_HELD_). Returns 1 on a change of hands.
int scGateStep(ScGate* g, int wanted, int able, int held, int64_t now);
// What of held is still the other side's, for the side asking: nothing but what was let go since
int scGateHostKeeps(ScGate* g, int held);
int scGatePointKeeps(ScGate* g, int held);

// A chord held: 1 once, when all of parts have been down for hold ns
typedef struct { int64_t since; int fired; } ScChord;
int scChordStep(ScChord* c, int held, int parts, int64_t now, int64_t hold);

// ---- another process's space ------------------------------------------------------------------------

typedef struct {
    int valid;
    float yaw;         // ours from theirs: a turn about y, then an offset
    Vec3 offset;
    int offFor;        // frames in a row the head disagreed by more than a jump
} ScSpace;

// Past this the two spaces were moved against each other (a recentre), taken over after
// SC_SPACE_JUMP_FRAMES in a row; under it the estimate is eased towards what is read
#define SC_SPACE_JUMP_M 0.10f
#define SC_SPACE_JUMP_RAD 0.09f
#define SC_SPACE_JUMP_FRAMES 12
#define SC_SPACE_EASE 0.03f

void scSpaceStep(ScSpace* s, XrPosef headTheirs, XrPosef headOurs);
XrPosef scSpaceApply(const ScSpace* s, XrPosef theirs);

// Controller Utils moves its cursor pose 4 m back along the ray while the pad aims windows: the same ray
// started where it passes the controller itself
#define SC_ANCHOR_FAR_M 0.5f
XrPosef scAnchorRay(XrPosef cursor, XrPosef body);

// A finger's travel on the scroll pad this frame (its own -1..1 units) as the thumbstick tilt that
// scrolls as far: 7.5 notches a second at full tilt, SC_PAD_NOTCHES for the pad's whole width
#define SC_PAD_NOTCHES 8.0f
#define SC_STICK_DEADZONE 0.30f   // SCROLL_DEADZONE (xr_renderer.h), checked in xr/xr_steam.c
float scPadTilt(float travel, float dt);

#endif
