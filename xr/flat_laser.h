// Moonlight XR Native (1.4.0, lane flat-laser): the window's laser worked out by the client. Under gamescope's
// OpenVR backend the Flat window is SteamVR's theater panel, and gamescope turns SteamVR's laser into a pointer as if
// the panel were its whole output (Backends/OpenVRBackend.cpp: x / output width, (output height - y) / output
// height; wlserver.cpp then clamps to the window): with the window fitted smaller than the output (a 21:9 stream:
// 1920x804 in 1920x1080) the pointer sits (1080-804)/2 too low and the bottom strip can't be reached. So the client
// asks SteamVR itself where each controller's laser meets gamescope's panel (xr/flat_laser_vr.h) and uses that as
// the pointer; gamescope's pointer events stay a sign that the laser is on the panel.
//
// This file: the rules, with no OpenVR or SDL (tests/flatlaser): the panel's UV to window pixels, which controller's
// laser counts, when the rays are read, and the check of the computed pointer against gamescope's where gamescope's
// is right. flatlaser_frame (xr/flat_laser_run.c) puts them together for xr/flat_window.c. GPLv3.
#pragma once

#include <stdint.h>

#define FLATLASER_DEVICES 64        // OpenVR's k_unMaxTrackedDeviceCount
#define FLATLASER_FOLLOW_MS 1500    // the rays are read this long after gamescope's last pointer event
#define FLATLASER_EDGE_MS 10000     // ... and this long while gamescope's pointer is stuck on the window's edge
#define FLATLASER_MOVE_UV 0.004f    // a laser that moved this far (UV, past a held hand's tremor) is the one in use
#define FLATLASER_CHECK_SAMPLES 30  // pointer pairs compared before the check decides

// The panel's UV (OpenVR's: 0..1, v from the bottom unless vDown) to window pixels. The UVs span the overlay's mouse
// scale (gamescope sets it to the window's size on the panel); panelW x panelH is that scale, 0 or less: the window's
// own size. A panel of the window's shape (within 1%) is the window, scaled; a larger panel of another shape holds
// the window centred (gamescope's 16:9 backing). Returns 1 inside the window, 2 off it (clamped to its edge), 0 when
// the panel's shape fits neither (no pointer).
int flatlaser_uv_to_window(float u, float v, int vDown, float panelW, float panelH, int winW, int winH, int* x,
                           int* y);

// Which controller's laser is the pointer
typedef struct FlatLaserRay {
    uint32_t device;  // OpenVR device index
    int hit;          // the ray meets the panel
    float u, v;       // where (OpenVR's UV)
    int trigger;      // the trigger is held (SteamVR's legacy controller state; 0 when it says nothing)
} FlatLaserRay;

typedef struct FlatLaserPick {
    float u[FLATLASER_DEVICES], v[FLATLASER_DEVICES];
    int64_t activeMs[FLATLASER_DEVICES];  // last moved on the panel, came onto it, or pressed its trigger
    uint8_t hit[FLATLASER_DEVICES], trig[FLATLASER_DEVICES];
    int64_t last;                         // the device picked last, -1 none
} FlatLaserPick;

void flatlaser_pick_reset(FlatLaserPick* p);
// The ray in use, an index into rays (-1: none meets the panel): the device that owns SteamVR's laser (primary, from
// IVROverlay::GetPrimaryDashboardDevice) when its ray meets the panel; else the one moved or clicked most recently;
// a tie keeps the last pick. Every ray's state is updated, picked or not.
int flatlaser_pick(FlatLaserPick* p, const FlatLaserRay* rays, int n, uint32_t primary, int64_t nowMs);

// When the rays are read: from gamescope's pointer event (activity) for FLATLASER_FOLLOW_MS, while a button is held,
// and for FLATLASER_EDGE_MS while gamescope's pointer is stuck on the window's edge (its clamp: a laser in the strip
// it can't reach moves it no more). A ray that leaves the panel stops it until gamescope's next event: a controller
// pointed at the panel with SteamVR's laser off moves nothing.
typedef struct FlatLaserFollow {
    int on;
    int64_t lastActivityMs;
} FlatLaserFollow;

int flatlaser_follow(FlatLaserFollow* f, int activity, int held, int edge, int64_t nowMs);
void flatlaser_follow_result(FlatLaserFollow* f, int hit, int held);

// The check: where gamescope's pointer is right (the window's part it reaches, after flatui_pointer_fix), the computed
// pointer should be on it. After FLATLASER_CHECK_SAMPLES pairs: most agree -> confirmed; most agree with v read the
// other way -> flipped; else off (the client's laser disagrees: gamescope's pointer is used, as without SteamVR).
enum { FLATLASER_CHECKING = 0, FLATLASER_CONFIRMED, FLATLASER_FLIPPED, FLATLASER_DISAGREES };
typedef struct FlatLaserCheck {
    int state;
    int n, agree, agreeFlipped;
} FlatLaserCheck;

// One pair: the computed pointer (x, y), its y with v read the other way, gamescope's (gx, gy); tol in pixels.
// Returns the new state when this pair decided it, else -1.
int flatlaser_check_add(FlatLaserCheck* c, int x, int y, int yFlipped, int gx, int gy, int tol);

// ---- xr/flat_laser_run.c: the rules with SteamVR, for xr/flat_window.c (the flat presenter's thread; SteamVR is
// read on a thread of its own) ----

// One pump of the window's events, as gamescope gave them
typedef struct FlatLaserInput {
    int winW, winH;       // the window (SDL_GetWindowSize)
    int activity;         // gamescope's pointer did something this pump (moved, a button, a touch)
    int held;             // a mouse button is held
    int rawX, rawY;       // gamescope's pointer as SDL gave it, last known (-1: none yet)
    int rawFresh;         // ... and it moved this pump
    int fixX, fixY;       // the same after flatui_pointer_fix (-1: none)
    int buttonEvent;      // a button went down or up this pump (logged)
} FlatLaserInput;

// The laser's pointer in window pixels: 1 with *x, *y to use in place of gamescope's (sent when gamescope moved, or
// when the laser moved where gamescope can't follow), 0 none (gamescope's pointer stays). The first call of a Flat
// joins SteamVR (MLXR_FLAT_LASER=0: never; then always 0). Env: MLXR_FLAT_LASER_KEY names the overlay,
// MLXR_FLAT_LASER_V=down reads v from the top, MLXR_FLAT_LASER_RAY=pose lets a controller without a tip point along
// its pose, MLXR_FLAT_LASER_CHECK=0 never checks against gamescope's pointer.
int flatlaser_frame(const FlatLaserInput* in, int64_t nowMs, int* x, int* y);
// Flat ends (or the window goes): the laser thread stopped, SteamVR left, the state cleared for the next Flat.
// Nothing when not joined.
void flatlaser_end(const char* why);

// Native (lane flat-perf): what the laser thread did since the last call (for the flat presenter's 5 s line)
typedef struct FlatLaserStats {
    unsigned ticks;          // the thread's turns (idle ones too)
    unsigned rayReads;       // pose reads (one a turn while the rays are wanted)
    unsigned intersections;  // ComputeOverlayIntersection calls
    unsigned events;         // SteamVR's events drained
    int64_t worstMs;         // the longest turn's OpenVR calls
    int joined;              // 1 SteamVR joined, 0 not yet, -1 not (or left)
    unsigned buttonReads;    // native (lane flatbtn): the right controller's state read (for A)
} FlatLaserStats;
void flatlaser_take_stats(FlatLaserStats* st);
// Native (1.4.0, lane flat-click): how long ago SteamVR last said its laser was over gamescope's panel
// (IsHoverTargetOverlay; asked with every ray read, and about every 250 ms on the thread's idle turns), in ms; -1 when
// SteamVR isn't joined or the panel isn't found (or MLXR_FLAT_LASER=0), FLATLASER_HOVER_NEVER when it never said so.
// Any thread.
#define FLATLASER_HOVER_NEVER ((int64_t)1 << 40)
int64_t flatlaser_hover_ago(void);
// Native (lane flatbtn): the right controller's A as the laser thread last read it from SteamVR (its legacy state while
// SteamVR's laser was over the window lately, and its button events). *down held, *presses the presses seen so far this
// Flat (a quick press and release between two reads counts), *trigger the trigger's bit. 0 when A isn't read
// (MLXR_FLAT_A_CLICK=off, MLXR_FLAT_LASER=0, SteamVR not joined). Any thread.
int flatlaser_a_state(int* down, unsigned* presses, int* trigger);
