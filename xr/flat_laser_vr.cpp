// Moonlight XR Native (1.4.0, lane flat-laser): see flat_laser_vr.h. The interfaces are the C++ ones of Valve's
// openvr.h (third_party/openvr, BSD-3-Clause), reached through VR_GetGenericInterface of the library loaded here:
// nothing links against libopenvr_api. Where SteamVR's laser starts (the render model's "tip", read with
// GetComponentState and a blank controller state, which unlike GetComponentStateForDevicePath works while a VR game
// runs) and that the overlay's UVs count from the bottom left follow Frametop's findings (screens/vr.cpp LaserPose,
// MIT; no code taken). GPLv3.
#include "flat_laser_vr.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "openvr.h"

static_assert(sizeof(vr::HmdMatrix34_t) == 48, "HmdMatrix34_t layout");
static_assert(sizeof(vr::VROverlayIntersectionParams_t) == 28, "VROverlayIntersectionParams_t layout");

namespace {

typedef uint32_t (*InitFn)(vr::EVRInitError*, vr::EVRApplicationType, const char*);
typedef void* (*GetIfFn)(const char*, vr::EVRInitError*);
typedef void (*ShutFn)();
typedef const char* (*ErrNameFn)(vr::EVRInitError);
typedef bool (*IfValidFn)(const char*);

struct Tip {
    char model[128];
    vr::HmdMatrix34_t offset;
    int origin;          // FLVR_ORIGIN_TIP / _AIM, NONE when the model has neither (asked again after 5 s)
    int64_t askedMs;     // the components asked
    int64_t modelMs;     // the model's name read (once a second)
    bool asked;
};

struct State {
    void* lib = nullptr;
    InitFn init = nullptr;
    GetIfFn getIf = nullptr;
    ShutFn shut = nullptr;
    ErrNameFn errName = nullptr;
    IfValidFn ifValid = nullptr;
    bool up = false;
    vr::IVRSystem* sys = nullptr;
    vr::IVROverlay* ovl = nullptr;
    vr::IVRRenderModels* models = nullptr;
    char runtime[64] = "";
    Tip tips[vr::k_unMaxTrackedDeviceCount];
    vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
    // native (lane flatbtn): the right hand's device as flvr_rays last found it, and when it was asked by itself
    vr::TrackedDeviceIndex_t rightDev = vr::k_unTrackedDeviceIndexInvalid;
    int64_t rightAskedMs = 0;
};
State g;

int64_t nowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

vr::HmdMatrix34_t identity() {
    vr::HmdMatrix34_t m;
    memset(&m, 0, sizeof(m));
    m.m[0][0] = m.m[1][1] = m.m[2][2] = 1.0f;
    return m;
}

vr::HmdMatrix34_t mul(const vr::HmdMatrix34_t& a, const vr::HmdMatrix34_t& b) {
    vr::HmdMatrix34_t r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (j == 3 ? a.m[i][3] : 0.0f);
    return r;
}

// The device's laser offset from its pose: the render model's tip, else its OpenXR aim; asked again when the model
// changes (its name read once a second), and every 5 s while it has neither (a model SteamVR hasn't loaded yet)
const Tip& tipOf(vr::TrackedDeviceIndex_t dev) {
    Tip& t = g.tips[dev];
    int64_t now = nowMs();
    if (t.asked && now - t.modelMs < 1000) return t;
    t.modelMs = now;
    char model[sizeof(t.model)] = "";
    vr::ETrackedPropertyError pe = vr::TrackedProp_Success;
    g.sys->GetStringTrackedDeviceProperty(dev, vr::Prop_RenderModelName_String, model, sizeof(model), &pe);
    if (t.asked && strcmp(t.model, model) == 0 && (t.origin != FLVR_ORIGIN_NONE || now - t.askedMs < 5000)) return t;
    snprintf(t.model, sizeof(t.model), "%s", model);
    t.asked = true;
    t.askedMs = now;
    t.origin = FLVR_ORIGIN_NONE;
    t.offset = identity();
    if (!model[0] || !g.models) return t;
    const char* names[2] = { vr::k_pch_Controller_Component_Tip, vr::k_pch_Controller_Component_OpenXR_Aim };
    for (int i = 0; i < 2; i++) {
        vr::RenderModel_ControllerMode_State_t mode;
        vr::RenderModel_ComponentState_t cs;
        vr::VRControllerState_t buttons;
        memset(&mode, 0, sizeof(mode));
        memset(&cs, 0, sizeof(cs));
        memset(&buttons, 0, sizeof(buttons));
        if (g.models->GetComponentState(model, names[i], &buttons, &mode, &cs)) {
            t.offset = cs.mTrackingToComponentLocal;
            t.origin = i == 0 ? FLVR_ORIGIN_TIP : FLVR_ORIGIN_AIM;
            break;
        }
    }
    return t;
}

} // namespace

extern "C" {

int flvr_init(char* why, size_t whyCap) {
    if (g.up) return 0;
    if (!g.lib) {
        const char* path = getenv("MLXR_OPENVR_LIB");
        if (!path || !*path) path = "/opt/steamvr/bin/linuxarm64/libopenvr_api.so";
        g.lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!g.lib) {
            snprintf(why, whyCap, "%s not loaded: %s", path, dlerror());
            return -1;
        }
        g.init = (InitFn)dlsym(g.lib, "VR_InitInternal2");
        g.getIf = (GetIfFn)dlsym(g.lib, "VR_GetGenericInterface");
        g.shut = (ShutFn)dlsym(g.lib, "VR_ShutdownInternal");
        g.errName = (ErrNameFn)dlsym(g.lib, "VR_GetVRInitErrorAsSymbol");
        g.ifValid = (IfValidFn)dlsym(g.lib, "VR_IsInterfaceVersionValid");
        if (!g.init || !g.getIf || !g.shut) {
            snprintf(why, whyCap, "%s has no VR_InitInternal2/VR_GetGenericInterface/VR_ShutdownInternal", path);
            dlclose(g.lib);
            g.lib = nullptr;
            return -1;
        }
    }
    vr::EVRInitError err = vr::VRInitError_None;
    // Background: never starts SteamVR (Flat without it keeps gamescope's pointer)
    g.init(&err, vr::VRApplication_Background, nullptr);
    if (err != vr::VRInitError_None) {
        snprintf(why, whyCap, "VR_Init (background): %s (%d)", g.errName ? g.errName(err) : "error", (int)err);
        return -1;
    }
    g.up = true;
    if (g.ifValid && !g.ifValid(vr::IVRSystem_Version)) {
        snprintf(why, whyCap, "SteamVR has no %s", vr::IVRSystem_Version);
        flvr_shutdown();
        return -1;
    }
    g.sys = (vr::IVRSystem*)g.getIf(vr::IVRSystem_Version, &err);
    g.ovl = (vr::IVROverlay*)g.getIf(vr::IVROverlay_Version, &err);
    g.models = (vr::IVRRenderModels*)g.getIf(vr::IVRRenderModels_Version, &err);
    if (!g.sys || !g.ovl) {
        snprintf(why, whyCap, "SteamVR has no %s", !g.sys ? vr::IVRSystem_Version : vr::IVROverlay_Version);
        flvr_shutdown();
        return -1;
    }
    // As VR_Init does after VR_InitInternal2
    err = g.sys->SetSDKVersion(vr::k_nSteamVRVersionMajor, vr::k_nSteamVRVersionMinor, vr::k_nSteamVRVersionBuild);
    if (err != vr::VRInitError_None) {
        snprintf(why, whyCap, "SetSDKVersion: %s (%d)", g.errName ? g.errName(err) : "error", (int)err);
        flvr_shutdown();
        return -1;
    }
    const char* rt = g.sys->GetRuntimeVersion();
    snprintf(g.runtime, sizeof(g.runtime), "%s", rt ? rt : "?");
    for (uint32_t i = 0; i < vr::k_unMaxTrackedDeviceCount; i++) g.tips[i].asked = false;
    g.rightDev = vr::k_unTrackedDeviceIndexInvalid;
    g.rightAskedMs = 0;
    if (!g.models) snprintf(why, whyCap, "SteamVR has no %s: no tip component", vr::IVRRenderModels_Version);
    return 0;
}

int flvr_up(void) { return g.up ? 1 : 0; }

const char* flvr_runtime(void) { return g.up ? g.runtime : ""; }

void flvr_shutdown(void) {
    if (!g.up) return;
    g.shut();
    g.up = false;
    g.sys = nullptr;
    g.ovl = nullptr;
    g.models = nullptr;
    g.runtime[0] = 0;
}

int flvr_find(const char* key, uint64_t* handle, char* err, size_t errCap) {
    *handle = 0;
    if (!g.up) {
        snprintf(err, errCap, "not up");
        return 0;
    }
    vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid;
    vr::EVROverlayError e = g.ovl->FindOverlay(key, &h);
    if (e != vr::VROverlayError_None || h == vr::k_ulOverlayHandleInvalid) {
        snprintf(err, errCap, "%s", e != vr::VROverlayError_None ? g.ovl->GetOverlayErrorNameFromEnum(e) : "no handle");
        return 0;
    }
    *handle = h;
    return 1;
}

int flvr_shape(uint64_t handle, float* mouseW, float* mouseH, float bounds[4], char* err, size_t errCap) {
    if (!g.up) {
        snprintf(err, errCap, "not up");
        return -1;
    }
    vr::HmdVector2_t scale = { { 0, 0 } };
    vr::EVROverlayError e = g.ovl->GetOverlayMouseScale(handle, &scale);
    if (e != vr::VROverlayError_None) {
        snprintf(err, errCap, "mouse scale: %s", g.ovl->GetOverlayErrorNameFromEnum(e));
        return -1;
    }
    *mouseW = scale.v[0];
    *mouseH = scale.v[1];
    vr::VRTextureBounds_t b = { 0, 0, 1, 1 };
    e = g.ovl->GetOverlayTextureBounds(handle, &b);
    bounds[0] = b.uMin;
    bounds[1] = b.vMin;
    bounds[2] = b.uMax;
    bounds[3] = b.vMax;
    if (e != vr::VROverlayError_None) snprintf(err, errCap, "texture bounds: %s", g.ovl->GetOverlayErrorNameFromEnum(e));
    return 0;
}

int flvr_hover(uint64_t handle) {
    if (!g.up || !handle) return 0;
    return g.ovl->IsHoverTargetOverlay(handle) ? 1 : 0;
}

int flvr_rays(uint64_t handle, FlvrRay* out, int max, uint32_t* primary, int* hover, int allowPose, int onlyPrimary) {
    *primary = vr::k_unTrackedDeviceIndexInvalid;
    *hover = 0;
    if (!g.up || max <= 0) return 0;
    // One pose read for every device; the laser owner and the hover are SteamVR's own answers
    g.sys->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0.0f, g.poses, vr::k_unMaxTrackedDeviceCount);
    *primary = g.ovl->GetPrimaryDashboardDevice();
    *hover = g.ovl->IsHoverTargetOverlay(handle) ? 1 : 0;
    const vr::ETrackedControllerRole roles[2] = { vr::TrackedControllerRole_LeftHand, vr::TrackedControllerRole_RightHand };
    vr::TrackedDeviceIndex_t devs[2];
    int primaryIsHand = 0;
    for (int r = 0; r < 2; r++) {
        devs[r] = g.sys->GetTrackedDeviceIndexForControllerRole(roles[r]);
        if (devs[r] < vr::k_unMaxTrackedDeviceCount && devs[r] == *primary) primaryIsHand = 1;
    }
    g.rightDev = devs[1];
    g.rightAskedMs = nowMs();
    int n = 0;
    for (int r = 0; r < 2 && n < max; r++) {
        vr::TrackedDeviceIndex_t dev = devs[r];
        if (dev >= vr::k_unMaxTrackedDeviceCount) continue;
        FlvrRay* ray = &out[n++];
        memset(ray, 0, sizeof(*ray));
        ray->device = dev;
        ray->role = r + 1;
        // Native (lane flat-perf): only the laser owner's ray when SteamVR names a hand (the one gamescope's pointer
        // follows); the legacy controller state is no longer read (a background app asking for it may count as a
        // legacy input app to SteamVR), so trigger stays 0
        if (onlyPrimary && primaryIsHand && dev != *primary) continue;
        const vr::TrackedDevicePose_t& p = g.poses[dev];
        if (!p.bPoseIsValid || !p.bDeviceIsConnected) continue;
        const Tip& t = tipOf(dev);
        if (t.origin == FLVR_ORIGIN_NONE && !allowPose) continue;
        ray->origin = t.origin != FLVR_ORIGIN_NONE ? t.origin : FLVR_ORIGIN_POSE;
        vr::HmdMatrix34_t m = mul(p.mDeviceToAbsoluteTracking, t.offset);
        vr::VROverlayIntersectionParams_t params;
        memset(&params, 0, sizeof(params));
        params.eOrigin = vr::TrackingUniverseStanding;
        params.vSource = { { m.m[0][3], m.m[1][3], m.m[2][3] } };
        params.vDirection = { { -m.m[0][2], -m.m[1][2], -m.m[2][2] } };
        vr::VROverlayIntersectionResults_t res;
        memset(&res, 0, sizeof(res));
        ray->asked = 1;
        if (g.ovl->ComputeOverlayIntersection(handle, &params, &res)) {
            ray->hit = 1;
            ray->u = res.vUVs.v[0];
            ray->v = res.vUVs.v[1];
            ray->dist = res.fDistance;
        }
    }
    return n;
}

int flvr_pump_events(int* quit, FlvrButtonEvent* btn, int btnMax, int* btnN) {
    *quit = 0;
    if (btnN) *btnN = 0;
    if (!g.up) return 0;
    int n = 0;
    vr::VREvent_t e;
    while (n < 256 && g.sys->PollNextEvent(&e, sizeof(e))) {
        n++;
        if (e.eventType == vr::VREvent_Quit) *quit = 1;
        if (e.eventType >= vr::VREvent_ButtonPress && e.eventType <= vr::VREvent_ButtonUntouch && btn && btnN
            && *btnN < btnMax) {
            FlvrButtonEvent* b = &btn[(*btnN)++];
            b->type = e.eventType;
            b->device = e.trackedDeviceIndex;
            b->button = e.data.controller.button;
        }
    }
    return n;
}

int flvr_right_buttons(uint32_t* device, uint64_t* pressed, uint64_t* touched) {
    *device = vr::k_unTrackedDeviceIndexInvalid;
    *pressed = *touched = 0;
    if (!g.up) return 0;
    int64_t now = nowMs();
    if (g.rightDev >= vr::k_unMaxTrackedDeviceCount && now - g.rightAskedMs >= 1000) {
        g.rightAskedMs = now;
        g.rightDev = g.sys->GetTrackedDeviceIndexForControllerRole(vr::TrackedControllerRole_RightHand);
        return 0; // this turn's one call was the role's
    }
    if (g.rightDev >= vr::k_unMaxTrackedDeviceCount) return 0;
    vr::VRControllerState_t st;
    memset(&st, 0, sizeof(st));
    if (!g.sys->GetControllerState(g.rightDev, &st, sizeof(st))) {
        g.rightDev = vr::k_unTrackedDeviceIndexInvalid; // asked again (in a second, or by the next rays)
        return 0;
    }
    *device = g.rightDev;
    *pressed = st.ulButtonPressed;
    *touched = st.ulButtonTouched;
    return 1;
}

} // extern "C"
