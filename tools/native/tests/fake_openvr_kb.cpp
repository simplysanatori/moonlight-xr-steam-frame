// A stand-in libopenvr_api.so for the steam-keyboard test, its vtables built from the real openvr.h as
// fake_openvr_input.cpp's are. FAKE_KB is what comes on the overlay's events once the keyboard is open, FAKE_KB_APP
// on the application's: tHEX (a character event), closed, done, one a look. FAKE_KB_ERR: the error the call gives.
// FAKE_KB_NO_OVERLAY: no IVROverlay. FAKE_KB_OTHER: another keyboard's overlay is up for so many looks, FAKE_KB_PANEL:
// Full Keyboard's. FAKE_KB_BUTTON: the button's looks, a letter each: d down, u up, x not given, the last one stays;
// without it there is no IVRInput. FAKE_KB_KEY: the application SteamVR takes the process for. The calls go to stderr.
// GPLv3.
#include <cstddef>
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
void *g_sysT[SLOTS], *g_ovT[SLOTS], *g_appT[SLOTS], *g_inT[SLOTS];
FakeObj g_sys = { g_sysT }, g_ov = { g_ovT }, g_apps = { g_appT }, g_in = { g_inT };
bool g_open = false;
std::string g_key;

const char* env(const char* n, const char* d) { const char* v = getenv(n); return v && *v ? v : d; }
uint64_t stub(void*) { std::fprintf(stderr, "fake openvr: a method nobody made\n"); std::abort(); }

struct Script {
    const char* name;
    std::string left;
    bool read = false, gap = false;
    bool next(VREvent_t* ev, uint32_t size) {
        if (!g_open) return false;
        if (!read) left = env(name, "");
        read = true;
        if ((gap = !gap) || left.empty()) return false;   // one a look
        size_t c = left.find(',');
        std::string it = left.substr(0, c);
        left = c == std::string::npos ? "" : left.substr(c + 1);
        std::memset(ev, 0, size);
        VREvent_Keyboard_t k = {};   // copied in: VREvent_t is packed to 4 bytes on Linux
        k.uUserValue = 0x4d4c5852;
        k.overlayHandle = 42;
        if (it[0] == 't') {
            ev->eventType = VREvent_KeyboardCharInput;
            for (size_t i = 1, n = 0; i + 1 < it.size() && n < 7; i += 2) k.cNewInput[n++] = (char)std::stoi(it.substr(i, 2), nullptr, 16);
        } else {
            ev->eventType = it == "done" ? VREvent_KeyboardDone : VREvent_KeyboardClosed;
            g_open = false;
        }
        std::memcpy((char*)ev + offsetof(VREvent_t, data), &k, sizeof k);
        return true;
    }
} g_own = { "FAKE_KB", "" }, g_app = { "FAKE_KB_APP", "" };

EVRInitError SetSDKVersion(void*, uint32_t, uint32_t, uint32_t) { return VRInitError_None; }
void HeadPose(void*, ETrackingUniverseOrigin, float, TrackedDevicePose_t* p, uint32_t) {
    std::memset(p, 0, sizeof *p);
    HmdMatrix34_t& m = p->mDeviceToAbsoluteTracking;
    m.m[0][0] = m.m[1][1] = m.m[2][2] = 1;
    m.m[1][3] = 1.7f;
    p->bPoseIsValid = true;
}
bool PollApp(void*, VREvent_t* ev, uint32_t size) { return g_app.next(ev, size); }
bool PollOverlay(void*, VROverlayHandle_t h, VREvent_t* ev, uint32_t size) { return h == 42 && g_own.next(ev, size); }
EVROverlayError Create(void*, const char* key, const char*, VROverlayHandle_t* h) {
    g_key = key;
    *h = 42;
    return VROverlayError_None;
}
EVROverlayError Destroy(void*, VROverlayHandle_t) { std::fprintf(stderr, "DestroyOverlay\n"); return VROverlayError_None; }
EVROverlayError Find(void*, const char* key, VROverlayHandle_t* h) {
    *h = std::strcmp(key, "valve.steam.gamepadui.keyboard") == 0 ? 7 : std::strcmp(key, "betterframe.keyboard") == 0 && getenv("FAKE_KB_OTHER") ? 8
            : std::strcmp(key, "org.framekeyboard.panel") == 0 && getenv("FAKE_KB_PANEL") ? 9 : 0;
    return *h ? VROverlayError_None : VROverlayError_UnknownOverlay;
}
int g_looks = 0;   // at Steam's keyboard, said at the end
bool Visible(void*, VROverlayHandle_t h) {
    g_looks += h == 7;
    static int looks = atoi(env("FAKE_KB_OTHER", "0")), panel = atoi(env("FAKE_KB_PANEL", "0"));
    return h == 7 ? g_open : h == 9 ? panel-- > 0 : looks-- > 0;
}
const char* ErrName(void*, EVROverlayError e) { return e == VROverlayError_KeyboardAlreadyInUse ? "VROverlayError_KeyboardAlreadyInUse" : "VROverlayError_Fake"; }
// FAKE_KB_DASH: the dashboard is open from the second look on, for so many looks
bool Dash(void*) {
    static int looks = -1;
    return ++looks > 0 && looks <= atoi(env("FAKE_KB_DASH", "0"));
}
EVROverlayError show() {
    EVROverlayError e = (EVROverlayError)atoi(env("FAKE_KB_ERR", "0"));
    g_open = e == VROverlayError_None;
    return e;
}
EVROverlayError Show(void*, EGamepadTextInputMode, EGamepadTextInputLineMode, uint32_t flags, const char*, uint32_t, const char*, uint64_t) {
    std::fprintf(stderr, "ShowKeyboard flags=%u\n", flags);
    return show();
}
EVROverlayError ShowFor(void*, VROverlayHandle_t, EGamepadTextInputMode, EGamepadTextInputLineMode, uint32_t flags, const char*, uint32_t, const char*, uint64_t) {
    std::fprintf(stderr, "ShowKeyboardForOverlay key=%s flags=%u\n", g_key.c_str(), flags);
    return show();
}
void Hide(void*) { std::fprintf(stderr, "HideKeyboard\n"); g_open = false; }
void Place(void*, ETrackingUniverseOrigin, const HmdMatrix34_t* m) { std::fprintf(stderr, "place %.2f %.2f %.2f\n", m->m[0][3], m->m[1][3], m->m[2][3]); }

// The button: only for a process known as itself, with its actions loaded
std::string g_appKey, g_action;
bool g_loaded = false;
int g_buttonLooks = 0;
EVRApplicationError AddManifest(void*, const char* path, bool) {
    FILE* f = std::fopen(path, "r");
    if (f) std::fclose(f);
    return f ? VRApplicationError_None : VRApplicationError_InvalidManifest;
}
EVRApplicationError Identify(void*, uint32_t, const char* key) {
    g_appKey = env("FAKE_KB_KEY", key);
    return VRApplicationError_None;
}
EVRApplicationError KeyOf(void*, uint32_t, char* out, uint32_t size) {
    std::snprintf(out, size, "%s", g_appKey.c_str());
    return VRApplicationError_None;
}
EVRInputError SetManifest(void*, const char* path) {
    FILE* f = std::fopen(path, "r");
    if (f) std::fclose(f);
    g_loaded = f != nullptr;
    return f ? VRInputError_None : VRInputError_NameNotFound;
}
EVRInputError SetHandle(void*, const char*, VRActionSetHandle_t* h) { *h = 1; return VRInputError_None; }
EVRInputError ActionHandle(void*, const char* name, VRActionHandle_t* h) {
    std::fprintf(stderr, "action %s\n", name);
    *h = 2;
    return VRInputError_None;
}
EVRInputError Update(void*, VRActiveActionSet_t* s, uint32_t, uint32_t n) {
    g_buttonLooks++;
    return g_loaded && n == 1 && s->ulActionSet == 1 ? VRInputError_None : VRInputError_InvalidHandle;
}
EVRInputError Digital(void*, VRActionHandle_t, InputDigitalActionData_t* d, uint32_t size, VRInputValueHandle_t) {
    std::memset(d, 0, size);
    std::string s = env("FAKE_KB_BUTTON", "x");
    char c = s[(size_t)g_buttonLooks < s.size() ? (size_t)g_buttonLooks - 1 : s.size() - 1];
    d->bActive = c != 'x';
    d->bState = c == 'd';
    return VRInputError_None;
}

void build() {
    for (int i = 0; i < SLOTS; i++) g_sysT[i] = g_ovT[i] = g_appT[i] = g_inT[i] = (void*)stub;
    g_appT[slotOf(&IVRApplications::AddApplicationManifest)] = (void*)AddManifest;
    g_appT[slotOf(&IVRApplications::IdentifyApplication)] = (void*)Identify;
    g_appT[slotOf(&IVRApplications::GetApplicationKeyByProcessId)] = (void*)KeyOf;
    g_inT[slotOf(&IVRInput::SetActionManifestPath)] = (void*)SetManifest;
    g_inT[slotOf(&IVRInput::GetActionSetHandle)] = (void*)SetHandle;
    g_inT[slotOf(&IVRInput::GetActionHandle)] = (void*)ActionHandle;
    g_inT[slotOf(&IVRInput::UpdateActionState)] = (void*)Update;
    g_inT[slotOf(&IVRInput::GetDigitalActionData)] = (void*)Digital;
    g_sysT[slotOf(&IVRSystem::SetSDKVersion)] = (void*)SetSDKVersion;
    g_sysT[slotOf(&IVRSystem::GetDeviceToAbsoluteTrackingPose)] = (void*)HeadPose;
    g_sysT[slotOf(&IVRSystem::PollNextEvent)] = (void*)PollApp;
    g_ovT[slotOf(&IVROverlay::PollNextOverlayEvent)] = (void*)PollOverlay;
    g_ovT[slotOf(&IVROverlay::CreateOverlay)] = (void*)Create;
    g_ovT[slotOf(&IVROverlay::DestroyOverlay)] = (void*)Destroy;
    g_ovT[slotOf(&IVROverlay::FindOverlay)] = (void*)Find;
    g_ovT[slotOf(&IVROverlay::IsOverlayVisible)] = (void*)Visible;
    g_ovT[slotOf(&IVROverlay::GetOverlayErrorNameFromEnum)] = (void*)ErrName;
    g_ovT[slotOf(&IVROverlay::IsDashboardVisible)] = (void*)Dash;
    g_ovT[slotOf(&IVROverlay::ShowKeyboard)] = (void*)Show;
    g_ovT[slotOf(&IVROverlay::ShowKeyboardForOverlay)] = (void*)ShowFor;
    g_ovT[slotOf(&IVROverlay::HideKeyboard)] = (void*)Hide;
    g_ovT[slotOf(&IVROverlay::SetKeyboardTransformAbsolute)] = (void*)Place;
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
    if (std::strcmp(name, IVRApplications_Version) == 0 && getenv("FAKE_KB_BUTTON")) return &g_apps;
    if (std::strcmp(name, IVRInput_Version) == 0 && getenv("FAKE_KB_BUTTON")) return &g_in;
    if (std::strcmp(name, IVROverlay_Version) == 0 && !getenv("FAKE_KB_NO_OVERLAY")) return &g_ov;
    *e = VRInitError_Init_InterfaceNotFound;
    return nullptr;
}
void VR_ShutdownInternal() { std::fprintf(stderr, "looks %d\n", g_looks); }
}
