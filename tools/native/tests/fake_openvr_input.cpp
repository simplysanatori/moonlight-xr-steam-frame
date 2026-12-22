// A stand-in libopenvr_api.so for the steam-controller test: an overlay application with IVRSystem, IVRApplications
// and IVRInput objects whose vtables are built from the real openvr.h (as tests/flatlaser's stand-in does). It has one
// controller, of the type in FAKE_SC_TYPE (else controllerutils_sc26) on the hand in FAKE_SC_HAND (else right), and
// gives its actions only to a process identified as itself with an action manifest loaded. SteamVR quits after
// FAKE_SC_POLLS looks. GPLv3.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "openvr.h"

using namespace vr;

namespace {
template <typename F> size_t slotOf(F pmf) {
    struct Raw { uintptr_t ptr; ptrdiff_t adj; } raw;
    static_assert(sizeof(F) == sizeof(Raw), "pointer to member layout");
    std::memcpy(&raw, &pmf, sizeof raw);
#if defined(__aarch64__) || defined(__arm__)
    return raw.ptr / sizeof(void*);
#else
    return (raw.ptr - 1) / sizeof(void*);
#endif
}

#define SLOTS 320
struct FakeObj { void** vtbl; };
void *g_sysT[SLOTS], *g_appT[SLOTS], *g_inT[SLOTS];
FakeObj g_sys = { g_sysT }, g_app = { g_appT }, g_in = { g_inT };
std::string g_key, g_names[64];
bool g_loaded = false, g_updated = false;
int g_polls = 0, g_nnames = 0;

const char* env(const char* n, const char* d) { const char* v = getenv(n); return v && *v ? v : d; }
uint64_t handHandle() { return std::strcmp(env("FAKE_SC_HAND", "right"), "left") == 0 ? 1001 : 1002; }

uint64_t stub(void*) { std::fprintf(stderr, "fake openvr: a method nobody made\n"); std::abort(); }

EVRInitError SetSDKVersion(void*, uint32_t, uint32_t, uint32_t) { return VRInitError_None; }
void HeadPose(void*, ETrackingUniverseOrigin, float, TrackedDevicePose_t* p, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) std::memset(&p[i], 0, sizeof p[i]);
    HmdMatrix34_t& m = p[0].mDeviceToAbsoluteTracking;
    m.m[0][0] = m.m[1][1] = m.m[2][2] = 1;
    m.m[1][3] = 1.7f;
    p[0].bPoseIsValid = p[0].bDeviceIsConnected = true;
    p[0].eTrackingResult = TrackingResult_Running_OK;
}
bool PollNextEvent(void*, VREvent_t* ev, uint32_t size) {
    std::memset(ev, 0, size);
    ev->eventType = VREvent_Quit;
    return ++g_polls == atoi(env("FAKE_SC_POLLS", "20"));
}
uint32_t StringProp(void*, TrackedDeviceIndex_t dev, ETrackedDeviceProperty prop, char* out, uint32_t size, ETrackedPropertyError* e) {
    bool ok = dev == 3 && prop == Prop_ControllerType_String;
    if (e) *e = ok ? TrackedProp_Success : TrackedProp_UnknownProperty;
    std::snprintf(out, size, "%s", ok ? env("FAKE_SC_TYPE", "controllerutils_sc26") : "");
    return (uint32_t)std::strlen(out) + 1;
}
EVRApplicationError AddManifest(void*, const char* path, bool temporary) {
    FILE* f = std::fopen(path, "r");
    if (!f || !temporary) return VRApplicationError_InvalidManifest;
    std::fclose(f);
    return VRApplicationError_None;
}
EVRApplicationError Identify(void*, uint32_t, const char* key) {
    if (!getenv("FAKE_SC_GAME")) g_key = key;
    return VRApplicationError_None;
}
EVRApplicationError KeyOf(void*, uint32_t, char* out, uint32_t size) {
    std::snprintf(out, size, "%s", getenv("FAKE_SC_GAME") ? "steam.app.1" : g_key.c_str());
    return VRApplicationError_None;
}
const char* AppErr(void*, EVRApplicationError) { return "VRApplicationError_Fake"; }

EVRInputError SetManifest(void*, const char*) { g_loaded = !g_key.empty(); return g_loaded ? VRInputError_None : VRInputError_InvalidParam; }
EVRInputError Handle(void*, const char* name, uint64_t* h) {
    if (std::strcmp(name, "/user/hand/left") == 0) *h = 1001;
    else if (std::strcmp(name, "/user/hand/right") == 0) *h = 1002;
    else { g_names[++g_nnames] = std::strrchr(name, '/') + 1; *h = (uint64_t)g_nnames; }
    return VRInputError_None;
}
EVRInputError Update(void*, VRActiveActionSet_t*, uint32_t size, uint32_t n) {
    g_updated = g_loaded && size == sizeof(VRActiveActionSet_t) && n == 1;
    return VRInputError_None;
}
EVRInputError Digital(void*, uint64_t a, InputDigitalActionData_t* d, uint32_t size, uint64_t hand) {
    if (size != sizeof *d) return VRInputError_InvalidParam;
    d->bActive = g_updated && hand == handHandle();
    d->bState = d->bActive && (g_names[a] == "bumper" || g_names[a] == "pad_touch");
    return VRInputError_None;
}
EVRInputError Analog(void*, uint64_t a, InputAnalogActionData_t* d, uint32_t size, uint64_t hand) {
    if (size != sizeof *d) return VRInputError_InvalidParam;
    d->bActive = g_updated && hand == handHandle();
    if (!d->bActive) return VRInputError_None;
    const std::string& n = g_names[a];
    d->x = n == "trigger" ? 0.75f : n == "grip" ? 0.25f : n == "stick" ? -0.5f : 1.5f;
    d->y = n == "stick" ? 1.0f : n == "pad" ? -2.0f : 0.0f;
    return VRInputError_None;
}
EVRInputError Pose(void*, uint64_t a, ETrackingUniverseOrigin o, float, InputPoseActionData_t* d, uint32_t size, uint64_t hand) {
    if (size != sizeof *d || o != TrackingUniverseStanding) return VRInputError_InvalidParam;
    d->bActive = g_updated && hand == handHandle();
    if (!d->bActive) return VRInputError_None;
    d->activeOrigin = 77;
    d->pose.bPoseIsValid = d->pose.bDeviceIsConnected = true;
    d->pose.eTrackingResult = TrackingResult_Running_OK;
    HmdMatrix34_t& m = d->pose.mDeviceToAbsoluteTracking;   // a quarter turn left, the cursor half that
    float yaw = g_names[a] == "body" ? 1.5707963f : 0.7853982f;
    m.m[0][0] = m.m[2][2] = std::cos(yaw);
    m.m[0][2] = std::sin(yaw);
    m.m[2][0] = -std::sin(yaw);
    m.m[1][1] = 1;
    m.m[0][3] = 0.1f;
    m.m[1][3] = 1.2f;
    m.m[2][3] = -0.3f;
    return VRInputError_None;
}
EVRInputError Origin(void*, uint64_t origin, InputOriginInfo_t* info, uint32_t size) {
    if (size != sizeof *info || origin != 77) return VRInputError_InvalidHandle;
    info->trackedDeviceIndex = 3;
    return VRInputError_None;
}

void build() {
    for (int i = 0; i < SLOTS; i++) g_sysT[i] = g_appT[i] = g_inT[i] = (void*)stub;
    g_sysT[slotOf(&IVRSystem::SetSDKVersion)] = (void*)SetSDKVersion;
    g_sysT[slotOf(&IVRSystem::GetDeviceToAbsoluteTrackingPose)] = (void*)HeadPose;
    g_sysT[slotOf(&IVRSystem::PollNextEvent)] = (void*)PollNextEvent;
    g_sysT[slotOf(&IVRSystem::GetStringTrackedDeviceProperty)] = (void*)StringProp;
    g_appT[slotOf(&IVRApplications::AddApplicationManifest)] = (void*)AddManifest;
    g_appT[slotOf(&IVRApplications::IdentifyApplication)] = (void*)Identify;
    g_appT[slotOf(&IVRApplications::GetApplicationKeyByProcessId)] = (void*)KeyOf;
    g_appT[slotOf(&IVRApplications::GetApplicationsErrorNameFromEnum)] = (void*)AppErr;
    g_inT[slotOf(&IVRInput::SetActionManifestPath)] = (void*)SetManifest;
    g_inT[slotOf(&IVRInput::GetActionSetHandle)] = (void*)Handle;
    g_inT[slotOf(&IVRInput::GetActionHandle)] = (void*)Handle;
    g_inT[slotOf(&IVRInput::GetInputSourceHandle)] = (void*)Handle;
    g_inT[slotOf(&IVRInput::UpdateActionState)] = (void*)Update;
    g_inT[slotOf(&IVRInput::GetDigitalActionData)] = (void*)Digital;
    g_inT[slotOf(&IVRInput::GetAnalogActionData)] = (void*)Analog;
    g_inT[slotOf(&IVRInput::GetPoseActionDataRelativeToNow)] = (void*)Pose;
    g_inT[slotOf(&IVRInput::GetOriginTrackedDeviceInfo)] = (void*)Origin;
}
}  // namespace

extern "C" {
uint32_t VR_InitInternal2(EVRInitError* e, EVRApplicationType type, const char*) {
    *e = type == VRApplication_Overlay ? VRInitError_None : VRInitError_Init_InvalidApplicationType;
    build();
    std::puts("SteamVR's library says something on stdout");
    std::fflush(stdout);
    return 1;
}
void* VR_GetGenericInterface(const char* name, EVRInitError* e) {
    *e = VRInitError_None;
    if (std::strcmp(name, IVRSystem_Version) == 0) return &g_sys;
    if (std::strcmp(name, IVRApplications_Version) == 0) return &g_app;
    if (std::strcmp(name, IVRInput_Version) == 0) return &g_in;
    *e = VRInitError_Init_InterfaceNotFound;
    return nullptr;
}
void VR_ShutdownInternal() {}
}
