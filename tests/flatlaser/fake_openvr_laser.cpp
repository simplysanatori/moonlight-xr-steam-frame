// A stand-in libopenvr_api.so for the window laser's tests (lane flat-laser): VR_InitInternal2 (background apps
// only), VR_GetGenericInterface with IVRSystem, IVROverlay and IVRRenderModels objects whose vtables are built from the
// real openvr.h (each method's slot read from its pointer to member, as tests/flatovl's stand-in does),
// VR_ShutdownInternal. gamescope's panel is one overlay (key from FAKE_LASER_KEY, else valve.steam.desktopgame.4242),
// flat at z = -2 m in the standing universe, centred at x 0, y 1.5 m, 2 m wide and as tall as its mouse scale says
// (FAKE_LASER_SCALE=WxH, else 1920x804). ComputeOverlayIntersection is a real ray/rectangle test, and its UVs count
// from the bottom left: that and the controllers' "tip" (40 degrees below the pose's -Z, 5 cm ahead) are this
// stand-in's conventions, taken from Frametop's findings, not checked against SteamVR. Devices: 0 the head, 1 the left
// hand, 2 the right. Tests move them with fake_laser_pose. GPLv3.
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "openvr.h"

using namespace vr;

namespace {

template <typename F> size_t slotOf(F pmf) {
    struct Raw {
        uintptr_t ptr;
        ptrdiff_t adj;
    } raw;
    static_assert(sizeof(F) == sizeof(Raw), "pointer to member layout");
    memcpy(&raw, &pmf, sizeof(raw));
#if defined(__aarch64__) || defined(__arm__)
    return raw.ptr / sizeof(void*);
#else
    return (raw.ptr - 1) / sizeof(void*);
#endif
}

#define SLOTS 320
struct FakeObj {
    void** vtbl;
};
void* g_sysTable[SLOTS];
void* g_ovlTable[SLOTS];
void* g_rmTable[SLOTS];
FakeObj g_sys = { g_sysTable }, g_ovl = { g_ovlTable }, g_rm = { g_rmTable };

bool g_up = false;
int g_inits = 0, g_shutdowns = 0, g_sdkSet = 0, g_appType = -1;
int g_intersections = 0, g_finds = 0;
// Native (lane flat-perf): what the laser thread asks, for the rate checks; a quit event to hand out
int g_poseReads = 0, g_controllerStates = 0, g_polls = 0, g_quitPending = 0;
int g_deny = 0;               // ComputeOverlayIntersection always says no (another process's overlay)
int g_noTip = 0;              // the render models have no tip
int g_hover = 0;              // IsHoverTargetOverlay's answer for the panel
uint32_t g_primary = k_unTrackedDeviceIndexInvalid;
float g_scaleW = 1920, g_scaleH = 804;
char g_key[128] = "valve.steam.desktopgame.4242";
const VROverlayHandle_t kPanel = 7;
HmdMatrix34_t g_pose[3];
bool g_valid[3] = { true, true, true };
bool g_trigger[3];
bool g_aButton[3];            // native (lane flatbtn): A (k_EButton_A) held, in the legacy state
// button events to hand out (type, device, button)
uint32_t g_btnEv[8][3];
int g_btnEvN = 0;
// FAKE_LASER_A="FROM-TO,..." (ms after VR_Init): the right hand's A held then (mock runs)
long g_aSpans[8][2];
int g_aSpanN = 0;
struct timespec g_initAt;

const float kPanelZ = -2.0f, kPanelX = 0.0f, kPanelY = 1.5f, kPanelW = 2.0f;
const float kTipPitch = -40.0f * 3.14159265f / 180.0f, kTipAhead = 0.05f;

// Yaw about +Y, then pitch about +X (positive pitch raises -Z), at (x, y, z)
HmdMatrix34_t poseOf(float x, float y, float z, float yaw, float pitch) {
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    HmdMatrix34_t m;
    // R = Ry(yaw) * Rx(pitch)
    m.m[0][0] = cy;  m.m[0][1] = sy * sp;  m.m[0][2] = sy * cp;  m.m[0][3] = x;
    m.m[1][0] = 0;   m.m[1][1] = cp;       m.m[1][2] = -sp;      m.m[1][3] = y;
    m.m[2][0] = -sy; m.m[2][1] = cy * sp;  m.m[2][2] = cy * cp;  m.m[2][3] = z;
    return m;
}

uint64_t stub(void*) { return 0; }

// ---- IVRSystem ----
EVRInitError sysSdk(void*, uint32_t, uint32_t, uint32_t) {
    g_sdkSet++;
    return VRInitError_None;
}
const char* sysRuntime(void*) { return "fake-2.15.6"; }
void sysPoses(void*, ETrackingUniverseOrigin origin, float, TrackedDevicePose_t* poses, uint32_t n) {
    g_poseReads++;
    for (uint32_t i = 0; i < n; i++) {
        memset(&poses[i], 0, sizeof(poses[i]));
        if (i < 3 && origin == TrackingUniverseStanding) {
            poses[i].mDeviceToAbsoluteTracking = g_pose[i];
            poses[i].bPoseIsValid = g_valid[i];
            poses[i].bDeviceIsConnected = true;
            poses[i].eTrackingResult = TrackingResult_Running_OK;
        }
    }
}
TrackedDeviceIndex_t sysRoleIndex(void*, ETrackedControllerRole role) {
    return role == TrackedControllerRole_LeftHand ? 1 : role == TrackedControllerRole_RightHand ? 2 : k_unTrackedDeviceIndexInvalid;
}
uint32_t sysStringProp(void*, TrackedDeviceIndex_t dev, ETrackedDeviceProperty prop, char* out, uint32_t cap,
                       ETrackedPropertyError* err) {
    if (err) *err = TrackedProp_Success;
    const char* s = "";
    if (prop == Prop_RenderModelName_String && dev == 1) s = "fake_frame_controller_left";
    else if (prop == Prop_RenderModelName_String && dev == 2) s = "fake_frame_controller_right";
    else if (err) *err = TrackedProp_UnknownProperty;
    if (out && cap) snprintf(out, cap, "%s", s);
    return (uint32_t)strlen(s) + 1;
}
bool sysControllerState(void*, TrackedDeviceIndex_t dev, VRControllerState_t* st, uint32_t size) {
    g_controllerStates++;
    if (size != sizeof(VRControllerState_t) || dev > 2) return false;
    memset(st, 0, sizeof(*st));
    if (g_trigger[dev]) st->ulButtonPressed = ButtonMaskFromId(k_EButton_SteamVR_Trigger);
    bool aHeld = g_aButton[dev];
    if (dev == 2 && g_aSpanN) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        long ms = (long)(ts.tv_sec - g_initAt.tv_sec) * 1000 + (ts.tv_nsec - g_initAt.tv_nsec) / 1000000;
        for (int i = 0; i < g_aSpanN; i++)
            if (ms >= g_aSpans[i][0] && ms < g_aSpans[i][1]) aHeld = true;
    }
    if (aHeld) st->ulButtonPressed |= ButtonMaskFromId(k_EButton_A);
    if (aHeld) st->ulButtonTouched |= ButtonMaskFromId(k_EButton_A);
    return true;
}

bool sysPollEvent(void*, VREvent_t* e, uint32_t size) {
    g_polls++;
    if (g_btnEvN > 0 && size == sizeof(VREvent_t)) {
        memset(e, 0, sizeof(*e));
        e->eventType = g_btnEv[0][0];
        e->trackedDeviceIndex = g_btnEv[0][1];
        e->data.controller.button = g_btnEv[0][2];
        memmove(g_btnEv[0], g_btnEv[1], sizeof(g_btnEv[0]) * (size_t)(--g_btnEvN));
        return true;
    }
    if (!g_quitPending || size != sizeof(VREvent_t)) return false;
    g_quitPending = 0;
    memset(e, 0, sizeof(*e));
    e->eventType = VREvent_Quit;
    return true;
}

// ---- IVROverlay ----
EVROverlayError ovlFind(void*, const char* key, VROverlayHandle_t* h) {
    g_finds++;
    if (strcmp(key, g_key) == 0) {
        *h = kPanel;
        return VROverlayError_None;
    }
    *h = k_ulOverlayHandleInvalid;
    return VROverlayError_UnknownOverlay;
}
const char* ovlErrName(void*, EVROverlayError e) {
    switch (e) {
    case VROverlayError_None: return "VROverlayError_None";
    case VROverlayError_UnknownOverlay: return "VROverlayError_UnknownOverlay";
    case VROverlayError_PermissionDenied: return "VROverlayError_PermissionDenied";
    default: return "VROverlayError_Other";
    }
}
EVROverlayError ovlMouseScale(void*, VROverlayHandle_t h, HmdVector2_t* s) {
    if (h != kPanel) return VROverlayError_InvalidHandle;
    s->v[0] = g_scaleW;
    s->v[1] = g_scaleH;
    return VROverlayError_None;
}
EVROverlayError ovlBounds(void*, VROverlayHandle_t h, VRTextureBounds_t* b) {
    if (h != kPanel) return VROverlayError_InvalidHandle;
    b->uMin = b->vMin = 0;
    b->uMax = b->vMax = 1;
    return VROverlayError_None;
}
TrackedDeviceIndex_t ovlPrimary(void*) { return g_primary; }
bool ovlHover(void*, VROverlayHandle_t h) { return h == kPanel && g_hover; }
bool ovlIntersect(void*, VROverlayHandle_t h, const VROverlayIntersectionParams_t* p, VROverlayIntersectionResults_t* r) {
    g_intersections++;
    if (h != kPanel || g_deny || p->eOrigin != TrackingUniverseStanding) return false;
    float dz = p->vDirection.v[2];
    if (dz >= -1e-6f) return false;
    float t = (kPanelZ - p->vSource.v[2]) / dz;
    if (t <= 0) return false;
    float x = p->vSource.v[0] + t * p->vDirection.v[0], y = p->vSource.v[1] + t * p->vDirection.v[1];
    float height = kPanelW * g_scaleH / g_scaleW;
    float u = (x - (kPanelX - kPanelW / 2)) / kPanelW, v = (y - (kPanelY - height / 2)) / height;
    if (u < 0 || u > 1 || v < 0 || v > 1) return false;
    float len = sqrtf(p->vDirection.v[0] * p->vDirection.v[0] + p->vDirection.v[1] * p->vDirection.v[1] + dz * dz);
    r->vPoint = { { x, y, kPanelZ } };
    r->vNormal = { { 0, 0, 1 } };
    r->vUVs = { { u, v } };
    r->fDistance = t * len;
    return true;
}

// ---- IVRRenderModels ----
bool rmComponent(void*, const char* model, const char* component, const VRControllerState_t*,
                 const RenderModel_ControllerMode_State_t*, RenderModel_ComponentState_t* cs) {
    if (g_noTip || strncmp(model, "fake_frame_controller_", 22) != 0 || strcmp(component, k_pch_Controller_Component_Tip) != 0)
        return false;
    memset(cs, 0, sizeof(*cs));
    HmdMatrix34_t t = poseOf(0, 0, 0, 0, kTipPitch);
    // 5 cm along the tip's own -Z
    t.m[0][3] = -t.m[0][2] * kTipAhead;
    t.m[1][3] = -t.m[1][2] * kTipAhead;
    t.m[2][3] = -t.m[2][2] * kTipAhead;
    cs->mTrackingToComponentLocal = t;
    cs->mTrackingToComponentRenderModel = t;
    cs->uProperties = VRComponentProperty_IsStatic | VRComponentProperty_IsVisible;
    return true;
}

template <typename F, typename G> void put(void** table, F pmf, G fn) { table[slotOf(pmf)] = (void*)fn; }

void buildTables() {
    for (int i = 0; i < SLOTS; i++) g_sysTable[i] = g_ovlTable[i] = g_rmTable[i] = (void*)stub;
    put(g_sysTable, &IVRSystem::SetSDKVersion, sysSdk);
    put(g_sysTable, &IVRSystem::GetRuntimeVersion, sysRuntime);
    put(g_sysTable, &IVRSystem::GetDeviceToAbsoluteTrackingPose, sysPoses);
    put(g_sysTable, &IVRSystem::GetTrackedDeviceIndexForControllerRole, sysRoleIndex);
    put(g_sysTable, &IVRSystem::GetStringTrackedDeviceProperty, sysStringProp);
    put(g_sysTable, &IVRSystem::GetControllerState, sysControllerState);
    put(g_sysTable, &IVRSystem::PollNextEvent, sysPollEvent);
    put(g_ovlTable, &IVROverlay::FindOverlay, ovlFind);
    put(g_ovlTable, &IVROverlay::GetOverlayErrorNameFromEnum, ovlErrName);
    put(g_ovlTable, &IVROverlay::GetOverlayMouseScale, ovlMouseScale);
    put(g_ovlTable, &IVROverlay::GetOverlayTextureBounds, ovlBounds);
    put(g_ovlTable, &IVROverlay::GetPrimaryDashboardDevice, ovlPrimary);
    put(g_ovlTable, &IVROverlay::IsHoverTargetOverlay, ovlHover);
    put(g_ovlTable, &IVROverlay::ComputeOverlayIntersection, ovlIntersect);
    put(g_rmTable, &IVRRenderModels::GetComponentState, rmComponent);
}

} // namespace

extern "C" {

__attribute__((visibility("default"))) uint32_t VR_InitInternal2(EVRInitError* err, EVRApplicationType type, const char*) {
    g_appType = (int)type;
    const char* fail = getenv("FAKE_OPENVR_FAIL");
    if (fail && fail[0] == '1') {
        *err = VRInitError_Init_NoServerForBackgroundApp;
        return 0;
    }
    if (type != VRApplication_Background) {
        *err = VRInitError_Init_InvalidApplicationType;
        return 0;
    }
    buildTables();
    const char* key = getenv("FAKE_LASER_KEY");
    if (key && *key) snprintf(g_key, sizeof(g_key), "%s", key);
    // Native (lane flat-click): SteamVR's laser over the panel from the start (mock runs)
    const char* hv = getenv("FAKE_LASER_HOVER");
    if (hv && hv[0] == '1') g_hover = 1;
    const char* as = getenv("FAKE_LASER_A");
    clock_gettime(CLOCK_MONOTONIC, &g_initAt);
    g_aSpanN = 0;
    for (const char* p = as; p && *p && g_aSpanN < 8;) {
        long a = 0, b = 0;
        if (sscanf(p, "%ld-%ld", &a, &b) == 2) {
            g_aSpans[g_aSpanN][0] = a;
            g_aSpans[g_aSpanN][1] = b;
            g_aSpanN++;
        }
        p = strchr(p, ',');
        if (p) p++;
    }
    const char* sc = getenv("FAKE_LASER_SCALE");
    if (sc && *sc) sscanf(sc, "%fx%f", &g_scaleW, &g_scaleH);
    g_up = true;
    g_inits++;
    *err = VRInitError_None;
    return 1;
}

__attribute__((visibility("default"))) void* VR_GetGenericInterface(const char* name, EVRInitError* err) {
    *err = VRInitError_None;
    if (!g_up) {
        *err = VRInitError_Init_NotInitialized;
        return nullptr;
    }
    if (!strcmp(name, IVRSystem_Version)) return &g_sys;
    if (!strcmp(name, IVROverlay_Version)) return &g_ovl;
    if (!strcmp(name, IVRRenderModels_Version)) return &g_rm;
    *err = VRInitError_Init_InterfaceNotFound;
    return nullptr;
}

__attribute__((visibility("default"))) bool VR_IsInterfaceVersionValid(const char* name) {
    return !strcmp(name, IVRSystem_Version) || !strcmp(name, IVROverlay_Version) || !strcmp(name, IVRRenderModels_Version);
}

__attribute__((visibility("default"))) void VR_ShutdownInternal() {
    g_up = false;
    g_shutdowns++;
}

__attribute__((visibility("default"))) const char* VR_GetVRInitErrorAsSymbol(EVRInitError e) {
    return e == VRInitError_Init_NoServerForBackgroundApp ? "VRInitError_Init_NoServerForBackgroundApp" : "VRInitError_Other";
}

// For the tests. A pose: position, yaw and pitch in degrees.
__attribute__((visibility("default"))) void fake_laser_pose(int dev, float x, float y, float z, float yawDeg, float pitchDeg) {
    if (dev < 0 || dev > 2) return;
    g_pose[dev] = poseOf(x, y, z, yawDeg * 3.14159265f / 180.0f, pitchDeg * 3.14159265f / 180.0f);
    g_valid[dev] = true;
}
__attribute__((visibility("default"))) void fake_laser_valid(int dev, int valid) {
    if (dev >= 0 && dev <= 2) g_valid[dev] = valid != 0;
}
__attribute__((visibility("default"))) void fake_laser_trigger(int dev, int on) {
    if (dev >= 0 && dev <= 2) g_trigger[dev] = on != 0;
}
__attribute__((visibility("default"))) void fake_laser_primary(uint32_t dev) { g_primary = dev; }
// Native (lane flatbtn): A held in the legacy state; a button event queued (200 press, 201 unpress)
__attribute__((visibility("default"))) void fake_laser_a(int dev, int on) {
    if (dev >= 0 && dev <= 2) g_aButton[dev] = on != 0;
}
__attribute__((visibility("default"))) void fake_laser_button_event(uint32_t type, uint32_t dev, uint32_t button) {
    if (g_btnEvN >= 8) return;
    g_btnEv[g_btnEvN][0] = type;
    g_btnEv[g_btnEvN][1] = dev;
    g_btnEv[g_btnEvN][2] = button;
    g_btnEvN++;
}
__attribute__((visibility("default"))) void fake_laser_deny(int on) { g_deny = on; }
__attribute__((visibility("default"))) void fake_laser_no_tip(int on) { g_noTip = on; }
__attribute__((visibility("default"))) void fake_laser_hover(int on) { g_hover = on; }
__attribute__((visibility("default"))) void fake_laser_scale(float w, float h) {
    g_scaleW = w;
    g_scaleH = h;
}
// Counters: inits, shutdowns, SetSDKVersion calls, the last application type, intersections, finds
__attribute__((visibility("default"))) void fake_laser_counts(int out[6]) {
    out[0] = g_inits;
    out[1] = g_shutdowns;
    out[2] = g_sdkSet;
    out[3] = g_appType;
    out[4] = g_intersections;
    out[5] = g_finds;
}
// Pose reads, legacy controller state reads, event polls, intersections
__attribute__((visibility("default"))) void fake_laser_counts2(int out[4]) {
    out[0] = g_poseReads;
    out[1] = g_controllerStates;
    out[2] = g_polls;
    out[3] = g_intersections;
}
// SteamVR asks its apps to quit (one VREvent_Quit)
__attribute__((visibility("default"))) void fake_laser_quit(void) { g_quitPending = 1; }
// Where a ray from device dev's tip meets the panel, as UV (what the test expects), 0 when it misses
__attribute__((visibility("default"))) int fake_laser_expect(int dev, float* u, float* v) {
    RenderModel_ComponentState_t cs;
    rmComponent(nullptr, "fake_frame_controller_x", k_pch_Controller_Component_Tip, nullptr, nullptr, &cs);
    const HmdMatrix34_t& a = g_pose[dev];
    const HmdMatrix34_t& b = cs.mTrackingToComponentLocal;
    HmdMatrix34_t m;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            m.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (j == 3 ? a.m[i][3] : 0.0f);
    VROverlayIntersectionParams_t p;
    p.vSource = { { m.m[0][3], m.m[1][3], m.m[2][3] } };
    p.vDirection = { { -m.m[0][2], -m.m[1][2], -m.m[2][2] } };
    p.eOrigin = TrackingUniverseStanding;
    VROverlayIntersectionResults_t r;
    int deny = g_deny;
    g_deny = 0;
    bool ok = ovlIntersect(nullptr, kPanel, &p, &r);
    g_deny = deny;
    g_intersections--;
    if (!ok) return 0;
    *u = r.vUVs.v[0];
    *v = r.vUVs.v[1];
    return 1;
}

} // extern "C"
