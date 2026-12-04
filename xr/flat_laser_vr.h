// Moonlight XR Native (1.4.0, lane flat-laser): the OpenVR side of the window's laser (xr/flat_laser.h). SteamVR's
// libopenvr_api.so is loaded at run time (MLXR_OPENVR_LIB, else /opt/steamvr/bin/linuxarm64/libopenvr_api.so) and
// joined as a background application (it never starts SteamVR, and makes no overlay of its own); gamescope's overlay
// for this app is found by its key, and each hand controller's laser is tested against it with
// IVROverlay::ComputeOverlayIntersection. The laser starts where SteamVR's does: the controller's render model "tip"
// component (on the Frame's controllers it points about 40 degrees below the pose's -Z, as Frametop found), else its
// "openxr_aim"; a controller with neither has no ray unless the caller allows the pose's -Z. One thread only (the flat
// presenter's; native lane flat-perf: the laser thread's, flat_laser_run.c). Only reads: nothing here sets any
// state of SteamVR's or of gamescope's overlay. Nothing is allocated per call. GPLv3.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { FLVR_ORIGIN_NONE = 0, FLVR_ORIGIN_TIP, FLVR_ORIGIN_AIM, FLVR_ORIGIN_POSE };

typedef struct FlvrRay {
    uint32_t device;  // OpenVR device index
    int role;         // 1 left hand, 2 right hand
    int origin;       // FLVR_ORIGIN_: where the ray starts (NONE: no ray, hit 0)
    int hit;          // ComputeOverlayIntersection said yes
    float u, v;       // its UVs, as SteamVR gives them
    float dist;       // metres
    int trigger;      // 0 (the legacy controller state is no longer read: kept for the rules' tests)
    int asked;        // ComputeOverlayIntersection was asked for this ray
} FlvrRay;

// Joins SteamVR as a background application (VR_InitInternal2, then IVRSystem::SetSDKVersion as VR_Init does).
// 0 up; else why in why.
int flvr_init(char* why, size_t whyCap);
int flvr_up(void);
// SteamVR's version (for the log), "" when not up
const char* flvr_runtime(void);
// Leaves SteamVR (the library stays loaded for the next time)
void flvr_shutdown(void);

// An overlay by its key: 1 found (*handle), 0 not (its error named in err)
int flvr_find(const char* key, uint64_t* handle, char* err, size_t errCap);
// The overlay's mouse scale (what its UVs span, in pixels) and texture bounds (uMin, vMin, uMax, vMax). 0 read; -1
// not (the error named in err: a permission error says the overlay is another process's to read)
int flvr_shape(uint64_t handle, float* mouseW, float* mouseH, float bounds[4], char* err, size_t errCap);
// The hand controllers' lasers against the overlay: up to max rays (left, then right), the count returned. *primary:
// the device that owns SteamVR's laser (IVROverlay::GetPrimaryDashboardDevice; 0xFFFFFFFF none). *hover: SteamVR's
// laser was last over this overlay (IVROverlay::IsHoverTargetOverlay; it may say no for another process's overlay).
// allowPose: a controller with no tip or aim component points along its pose's -Z. onlyPrimary: when the laser owner
// is one of the hands, only its ray is tested (the other comes back with hit 0, asked 0). One pose read per call.
int flvr_rays(uint64_t handle, FlvrRay* out, int max, uint32_t* primary, int* hover, int allowPose, int onlyPrimary);
// Native (1.4.0, lane flat-click): only IVROverlay::IsHoverTargetOverlay for the overlay (SteamVR's laser over it),
// with no pose read: the laser thread's idle turns ask it for the pad's keyboard button (xr/flat_padkb.h)
int flvr_hover(uint64_t handle);
// SteamVR's events for this client drained (a client that never reads them lets its queue fill); *quit when SteamVR
// asks its apps to quit (the caller then leaves). The count read.
// Native (lane flatfix2): what the drained events said, for the pad's keyboard button (xr/flat_padkb.h): grip presses
// (VREvent_ButtonPress, k_EButton_Grip, any device: the owner's switch between SteamVR's laser and gamepad modes),
// and the event types this call saw that no call before it did (for the log), up to FLVR_NEW_TYPES
#define FLVR_NEW_TYPES 8
typedef struct FlvrEvents {
    int gripPresses;
    uint32_t gripDevice;          // the last grip press's device
    int newTypes;
    uint32_t newType[FLVR_NEW_TYPES];
} FlvrEvents;
int flvr_pump_events(int* quit, FlvrEvents* ev);
// An event type's name for the log (OpenVR's, "VREvent_<n>" for one it doesn't name)
const char* flvr_event_name(uint32_t type);

#ifdef __cplusplus
}
#endif
