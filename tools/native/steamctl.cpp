// Moonlight XR for Frame: "mlxr-frame-tools steam-controller", started by the client (xr/xr_steamtrack.c)
// while Controller Utils' driver is one of SteamVR's. The driver's controller is of a type of its own,
// controllerutils_sc26, for which SteamVR takes no binding from an OpenXR app; an OpenVR app can ship one, so
// this is one: an overlay application without an overlay, with its own actions and its own binding for that
// type and no other. What it reads goes to stdout as ScWire samples (xr/core/xr_steamwire.h), until the other
// end of the pipe goes or SteamVR quits. It asks SteamVR and nothing else: no camera, no hidraw, nothing of
// Controller Utils' own. That an application of its own, identified by its key, gets its bindings follows
// FramePassthrough (MIT, the owner's; no code taken). openvr.h is Valve's (third_party/openvr, BSD-3-Clause),
// reached as xr/flat_laser_vr.cpp does. GPLv3.
#include "steamctl.h"

#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <unistd.h>

#include "json.h"
#include "openvr.h"
#include "util.h"
#include "xr_steamwire.h"

namespace mlxr {
namespace steamctl {

const char* const kControllerType = "controllerutils_sc26";
const char* const kAppKey = "moonlight-xr.steam-controller";

namespace {

const char* const kSet = "/actions/pointer";
enum { TRIGGER, GRIP, STICK, PAD, STICK_CLICK, PAD_TOUCH, BUMPER, BACK, BODY, CURSOR, ACTIONS };
struct Action {
    const char* name;   // under kSet/in/
    const char* type;
    const char* source; // under /user/hand/X
    const char* mode;   // nullptr: a pose
    const char* input;
};
const Action kActions[ACTIONS] = {
    { "trigger", "vector1", "/input/trigger", "trigger", "pull" },
    { "grip", "vector1", "/input/grip", "trigger", "pull" },
    { "stick", "vector2", "/input/thumbstick", "joystick", "position" },
    { "pad", "vector2", "/input/trackpad", "trackpad", "position" },
    { "stick_click", "boolean", "/input/thumbstick", "joystick", "click" },
    { "pad_touch", "boolean", "/input/trackpad", "trackpad", "touch" },
    { "bumper", "boolean", "/input/bumper", "button", "click" },
    { "back", "boolean", "/input/b", "button", "click" },
    { "body", "pose", "/pose/raw", nullptr, nullptr },
    { "cursor", "pose", "/pose/cursor", nullptr, nullptr },
};

// Ahead of now: about when a frame that reads this is seen
const float kAheadS = 0.02f;

std::string actionPath(int a) { return std::string(kSet) + "/in/" + kActions[a].name; }

int64_t nowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

typedef uint32_t (*InitFn)(vr::EVRInitError*, vr::EVRApplicationType, const char*);
typedef void* (*GetIfFn)(const char*, vr::EVRInitError*);
typedef void (*ShutFn)();
typedef const char* (*ErrNameFn)(vr::EVRInitError);

struct Reader {
    vr::IVRSystem* sys = nullptr;
    vr::IVRInput* in = nullptr;
    vr::VRActionSetHandle_t set = vr::k_ulInvalidActionSetHandle;
    vr::VRActionHandle_t act[ACTIONS] = {};
    vr::VRInputValueHandle_t hand[2] = {};
    vr::TrackedDeviceIndex_t device = vr::k_unTrackedDeviceIndexInvalid;   // the last one asked for its type
    bool ours = false;

    bool pose(int a, int h, vr::InputPoseActionData_t& d) {
        std::memset(&d, 0, sizeof d);
        return in->GetPoseActionDataRelativeToNow(act[a], vr::TrackingUniverseStanding, kAheadS, &d, sizeof d, hand[h])
                == vr::VRInputError_None && d.bActive && d.pose.bPoseIsValid && d.pose.bDeviceIsConnected
                && d.pose.eTrackingResult == vr::TrackingResult_Running_OK;
    }
    // Only a controller of that type: a binding somebody made for another one is not for this
    bool isOurs(vr::VRInputValueHandle_t origin) {
        vr::InputOriginInfo_t info;
        std::memset(&info, 0, sizeof info);
        if (in->GetOriginTrackedDeviceInfo(origin, &info, sizeof info) != vr::VRInputError_None) return false;
        if (info.trackedDeviceIndex != device) {
            char type[128] = "";
            vr::ETrackedPropertyError e = vr::TrackedProp_Success;
            sys->GetStringTrackedDeviceProperty(info.trackedDeviceIndex, vr::Prop_ControllerType_String, type, sizeof type, &e);
            device = info.trackedDeviceIndex;
            ours = e == vr::TrackedProp_Success && std::strcmp(type, kControllerType) == 0;
        }
        return ours;
    }
    void axis(int a, int h, float* v, int n) {
        vr::InputAnalogActionData_t d;
        std::memset(&d, 0, sizeof d);
        if (in->GetAnalogActionData(act[a], &d, sizeof d, hand[h]) != vr::VRInputError_None || !d.bActive) return;
        v[0] = std::isfinite(d.x) ? d.x : 0.0f;
        if (n > 1) v[1] = std::isfinite(d.y) ? d.y : 0.0f;
    }
    bool down(int a, int h) {
        vr::InputDigitalActionData_t d;
        std::memset(&d, 0, sizeof d);
        return in->GetDigitalActionData(act[a], &d, sizeof d, hand[h]) == vr::VRInputError_None && d.bActive && d.bState;
    }

    void read(ScWire& w) {
        std::memset(&w, 0, sizeof w);
        w.magic = SC_WIRE_MAGIC;
        vr::VRActiveActionSet_t s;
        std::memset(&s, 0, sizeof s);
        s.ulActionSet = set;
        in->UpdateActionState(&s, sizeof s, 1);
        vr::TrackedDevicePose_t head;
        std::memset(&head, 0, sizeof head);
        sys->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, kAheadS, &head, 1);
        w.ns = nowNs();
        if (head.bPoseIsValid && head.eTrackingResult == vr::TrackingResult_Running_OK) {
            w.flags |= SC_WIRE_HEAD;
            poseOfMatrix(head.mDeviceToAbsoluteTracking.m, w.head);
        }
        for (int h = 1; h >= 0; h--) {
            vr::InputPoseActionData_t body, cursor;
            if (!pose(BODY, h, body) || !isOurs(body.activeOrigin)) continue;
            w.flags |= SC_WIRE_LIVE | (h == 0 ? SC_WIRE_LEFT : 0u);
            poseOfMatrix(body.pose.mDeviceToAbsoluteTracking.m, w.body);
            poseOfMatrix(pose(CURSOR, h, cursor) ? cursor.pose.mDeviceToAbsoluteTracking.m
                                                 : body.pose.mDeviceToAbsoluteTracking.m, w.cursor);
            axis(TRIGGER, h, &w.trigger, 1);
            axis(GRIP, h, &w.grip, 1);
            axis(STICK, h, w.stick, 2);
            axis(PAD, h, w.pad, 2);
            if (down(PAD_TOUCH, h)) w.flags |= SC_WIRE_PAD;
            if (down(BUMPER, h)) w.flags |= SC_WIRE_BUMPER;
            if (down(BACK, h)) w.flags |= SC_WIRE_BACK;
            if (down(STICK_CLICK, h)) w.flags |= SC_WIRE_STICK;
            return;
        }
    }
};

int fail(const char* what, const char* why, int code) {
    std::fprintf(stderr, "steam-controller: %s: %s (%d)\n", what, why ? why : "error", code);
    return 1;
}

// The bindings are per application, and SteamVR takes a process a game's launcher started for the game
// (which would hand the game's own bindings to this): so nothing is loaded unless the key is ours
int setUp(Reader& r, GetIfFn getIf) {
    vr::EVRInitError e = vr::VRInitError_None;
    r.sys = (vr::IVRSystem*)getIf(vr::IVRSystem_Version, &e);
    if (!r.sys) return fail("SteamVR has no", vr::IVRSystem_Version, e);
    // As VR_Init does after VR_InitInternal2
    e = r.sys->SetSDKVersion(vr::k_nSteamVRVersionMajor, vr::k_nSteamVRVersionMinor, vr::k_nSteamVRVersionBuild);
    if (e != vr::VRInitError_None) return fail("SetSDKVersion", nullptr, e);
    auto* apps = (vr::IVRApplications*)getIf(vr::IVRApplications_Version, &e);
    r.in = (vr::IVRInput*)getIf(vr::IVRInput_Version, &e);
    if (!apps || !r.in) return fail("SteamVR has no", !apps ? vr::IVRApplications_Version : vr::IVRInput_Version, e);

    char self[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0) return fail("/proc/self/exe", std::strerror(errno), errno);
    self[n] = 0;
    std::string dir = joinPath(getEnv("XDG_CACHE_HOME", joinPath(homeDir(), ".cache")), "moonlight-xr/steam-controller");
    std::string manifest = joinPath(dir, "app.vrmanifest"), actions = joinPath(dir, "actions.json");
    std::string binding = joinPath(dir, std::string(kControllerType) + ".json");
    bool failed = false;
    writeIfChanged(binding, bindingText(), failed);
    writeIfChanged(actions, actionsText(std::string(kControllerType) + ".json"), failed);
    writeIfChanged(manifest, manifestText(self, actions), failed);
    if (failed) return fail("cannot write", dir.c_str(), errno);

    vr::EVRApplicationError ae = apps->AddApplicationManifest(manifest.c_str(), true);
    if (ae != vr::VRApplicationError_None) return fail("AddApplicationManifest", apps->GetApplicationsErrorNameFromEnum(ae), ae);
    ae = apps->IdentifyApplication((uint32_t)getpid(), kAppKey);
    char key[vr::k_unMaxApplicationKeyLength] = "";
    apps->GetApplicationKeyByProcessId((uint32_t)getpid(), key, sizeof key);
    if (std::strcmp(key, kAppKey) != 0) return fail("SteamVR takes this process for", key[0] ? key : "nobody", ae);

    vr::EVRInputError ie = r.in->SetActionManifestPath(actions.c_str());
    if (ie != vr::VRInputError_None) return fail("SetActionManifestPath", actions.c_str(), ie);
    ie = r.in->GetActionSetHandle(kSet, &r.set);
    for (int a = 0; a < ACTIONS && ie == vr::VRInputError_None; a++) ie = r.in->GetActionHandle(actionPath(a).c_str(), &r.act[a]);
    if (ie == vr::VRInputError_None) ie = r.in->GetInputSourceHandle("/user/hand/left", &r.hand[0]);
    if (ie == vr::VRInputError_None) ie = r.in->GetInputSourceHandle("/user/hand/right", &r.hand[1]);
    return ie == vr::VRInputError_None ? 0 : fail("the actions", nullptr, ie);
}

bool send(int fd, const ScWire& w) {
    for (;;) {
        ssize_t n = write(fd, &w, sizeof w);   // under PIPE_BUF: whole or not at all
        if (n == (ssize_t)sizeof w) return true;
        if (n < 0 && errno == EINTR) continue;
        return false;
    }
}

}  // namespace

std::string manifestText(const std::string& program, const std::string& actionsPath) {
    Json app = Json::object();
    app.set("app_key", Json::str(kAppKey));
    app.set("launch_type", Json::str("binary"));
    // the Frame's own SteamVR reads the arm one
    app.set("binary_path_linux", Json::str(program));
    app.set("binary_path_linux_arm", Json::str(program));
    app.set("arguments", Json::str("steam-controller"));
    app.set("is_dashboard_overlay", Json::boolean(true));
    app.set("is_internal", Json::boolean(true));   // no tile in the library
    app.set("action_manifest_path", Json::str(actionsPath));
    Json en = Json::object(), strings = Json::object();
    en.set("name", Json::str("Moonlight XR Steam Controller"));
    en.set("description", Json::str("Reads the Steam Controller that Controller Utils tracks, for Moonlight XR"));
    strings.set("en_us", en);
    app.set("strings", strings);
    Json list = Json::array(), out = Json::object();
    list.push(app);
    out.set("source", Json::str("builtin"));
    out.set("applications", list);
    return out.dump(2) + "\n";
}

std::string actionsText(const std::string& bindingPath) {
    Json out = Json::object(), sets = Json::array(), set = Json::object(), acts = Json::array();
    out.set("version", Json::number(1));
    out.set("minimum_required_version", Json::number(1));
    set.set("name", Json::str(kSet));
    set.set("usage", Json::str("leftright"));
    sets.push(set);
    out.set("action_sets", sets);
    for (int a = 0; a < ACTIONS; a++) {
        Json j = Json::object();
        j.set("name", Json::str(actionPath(a)));
        j.set("type", Json::str(kActions[a].type));
        j.set("requirement", Json::str("optional"));
        acts.push(j);
    }
    out.set("actions", acts);
    Json def = Json::object(), defs = Json::array();
    def.set("controller_type", Json::str(kControllerType));
    def.set("binding_url", Json::str(bindingPath));
    defs.push(def);
    out.set("default_bindings", defs);
    return out.dump(2) + "\n";
}

std::string bindingText() {
    Json poses = Json::array(), sources = Json::array();
    for (const char* hand : { "/user/hand/left", "/user/hand/right" }) {
        for (int a = 0; a < ACTIONS; a++) {
            const Action& act = kActions[a];
            std::string path = std::string(hand) + act.source;
            if (!act.mode) {
                Json p = Json::object();
                p.set("output", Json::str(actionPath(a)));
                p.set("path", Json::str(path));
                poses.push(p);
                continue;
            }
            Json output = Json::object();
            output.set("output", Json::str(actionPath(a)));
            // One entry a source, with all that is read of it
            Json* there = nullptr;
            for (Json& s : sources.items()) {
                if (s.stringOr("path", "") == path) there = &s;
            }
            if (!there) {
                Json s = Json::object();
                s.set("path", Json::str(path));
                s.set("mode", Json::str(act.mode));
                s.set("inputs", Json::object());
                sources.push(s);
                there = &sources.items().back();
            }
            there->find("inputs")->set(act.input, output);
        }
    }
    Json set = Json::object(), sets = Json::object(), out = Json::object();
    for (const char* k : { "chords", "haptics", "skeleton" }) set.set(k, Json::array());
    set.set("poses", poses);
    set.set("sources", sources);
    sets.set(kSet, set);
    out.set("action_manifest_version", Json::number(1));
    out.set("alias_info", Json::object());
    out.set("app_key", Json::str(kAppKey));
    out.set("bindings", sets);
    out.set("controller_type", Json::str(kControllerType));
    out.set("description", Json::str("Everything Moonlight XR reads of the Steam Controller"));
    out.set("name", Json::str("Moonlight XR Steam Controller"));
    out.set("options", Json::object());
    out.set("simulated_actions", Json::array());
    return out.dump(2) + "\n";
}

void poseOfMatrix(const float m[3][4], float out[7]) {
    out[0] = m[0][3];
    out[1] = m[1][3];
    out[2] = m[2][3];
    float w = std::sqrt(std::fmax(0.0f, 1.0f + m[0][0] + m[1][1] + m[2][2])) / 2.0f;
    float x = std::sqrt(std::fmax(0.0f, 1.0f + m[0][0] - m[1][1] - m[2][2])) / 2.0f;
    float y = std::sqrt(std::fmax(0.0f, 1.0f - m[0][0] + m[1][1] - m[2][2])) / 2.0f;
    float z = std::sqrt(std::fmax(0.0f, 1.0f - m[0][0] - m[1][1] + m[2][2])) / 2.0f;
    // The largest is sure of its size, the others get their signs (and theirs) off it
    if (w >= x && w >= y && w >= z) {
        x = (m[2][1] - m[1][2]) / (4 * w);
        y = (m[0][2] - m[2][0]) / (4 * w);
        z = (m[1][0] - m[0][1]) / (4 * w);
    }
    else if (x >= y && x >= z) {
        w = (m[2][1] - m[1][2]) / (4 * x);
        y = (m[0][1] + m[1][0]) / (4 * x);
        z = (m[0][2] + m[2][0]) / (4 * x);
    }
    else if (y >= z) {
        w = (m[0][2] - m[2][0]) / (4 * y);
        x = (m[0][1] + m[1][0]) / (4 * y);
        z = (m[1][2] + m[2][1]) / (4 * y);
    }
    else {
        w = (m[1][0] - m[0][1]) / (4 * z);
        x = (m[0][2] + m[2][0]) / (4 * z);
        y = (m[1][2] + m[2][1]) / (4 * z);
    }
    out[3] = x;
    out[4] = y;
    out[5] = z;
    out[6] = w;
}

int run(const std::vector<std::string>& args) {
    (void)args;
    signal(SIGPIPE, SIG_IGN);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, nullptr);
    // The samples have the pipe to themselves: what SteamVR's library prints goes to stderr
    int fd = dup(STDOUT_FILENO);
    if (fd < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) return fail("stdout", std::strerror(errno), errno);
    if (isatty(fd)) return fail("this is for Moonlight XR's client to start", "it writes binary samples", 0);

    std::string path = getEnv("MLXR_OPENVR_LIB", "/opt/steamvr/bin/linuxarm64/libopenvr_api.so");
    void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) return fail("no OpenVR library", dlerror(), 0);
    auto init = (InitFn)dlsym(lib, "VR_InitInternal2");
    auto getIf = (GetIfFn)dlsym(lib, "VR_GetGenericInterface");
    auto shut = (ShutFn)dlsym(lib, "VR_ShutdownInternal");
    auto errName = (ErrNameFn)dlsym(lib, "VR_GetVRInitErrorAsSymbol");
    if (!init || !getIf || !shut) return fail("not an OpenVR library", path.c_str(), 0);
    vr::EVRInitError e = vr::VRInitError_None;
    init(&e, vr::VRApplication_Overlay, nullptr);
    if (e != vr::VRInitError_None) return fail("VR_Init", errName ? errName(e) : nullptr, e);

    Reader r;
    int code = setUp(r, getIf);
    if (code == 0) std::fprintf(stderr, "steam-controller: reading %s\n", kControllerType);
    bool quit = code != 0;
    while (!quit) {
        ScWire w;
        r.read(w);
        if (!send(fd, w)) break;
        vr::VREvent_t ev;
        while (r.sys->PollNextEvent(&ev, sizeof ev)) {
            if (ev.eventType == vr::VREvent_Quit) quit = true;
            // Another controller under the same number
            if (ev.eventType == vr::VREvent_TrackedDeviceActivated || ev.eventType == vr::VREvent_TrackedDeviceDeactivated
                    || ev.eventType == vr::VREvent_TrackedDeviceUpdated) r.device = vr::k_unTrackedDeviceIndexInvalid;
        }
        usleep((w.flags & SC_WIRE_LIVE) ? 4000 : 50000);
    }
    shut();
    return code;
}

}  // namespace steamctl
}  // namespace mlxr
