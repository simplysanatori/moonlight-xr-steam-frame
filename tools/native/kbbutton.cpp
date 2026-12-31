// Moonlight XR for Frame: the button that opened Steam's keyboard closes it too. SteamVR takes the controllers from
// the client while that keyboard is up, so the helper reads the button itself: with an application key, actions and a
// binding of its own, as steamctl.cpp does for the Steam Controller. The old input calls would not do: they have one
// button for B, X and Y together. An overlay application may be given nothing while SteamVR's own ray has the
// controllers; then the keyboard has only its own button, and the log says so. GPLv3.
#include "kbbutton.h"

#include <cerrno>
#include <cstring>
#include <unistd.h>

#include "json.h"
#include "openvr.h"
#include "util.h"

namespace mlxr {
namespace steamkb {

const char* const kButtonAppKey = "moonlight-xr.steam-keyboard";

namespace {

const char* const kSet = "/actions/keyboard";
const char* const kController = "frame_controller";
// Not the trigger and the bumper: they press the keys
const struct { const char* name; const char* path; } kControls[] = {
    { "left.grip", "/user/hand/left/input/grip" },
    { "left.stick_click", "/user/hand/left/input/thumbstick" },
    { "left.view", "/user/hand/left/input/view" },
    { "left.dpad_up", "/user/hand/left/input/dpad_up" },
    { "left.dpad_down", "/user/hand/left/input/dpad_down" },
    { "left.dpad_left", "/user/hand/left/input/dpad_left" },
    { "left.dpad_right", "/user/hand/left/input/dpad_right" },
    { "right.grip", "/user/hand/right/input/grip" },
    { "right.stick_click", "/user/hand/right/input/thumbstick" },
    { "right.a", "/user/hand/right/input/a" },
    { "right.b", "/user/hand/right/input/b" },
    { "right.x", "/user/hand/right/input/x" },
    { "right.y", "/user/hand/right/input/y" },
    { "right.menu", "/user/hand/right/input/menu" },
};

std::string actionOf(std::string name) {
    name[name.find('.')] = '_';
    return std::string(kSet) + "/in/" + name;
}

}  // namespace

const char* buttonPath(const std::string& name) {
    for (const auto& c : kControls) {
        if (name == c.name) return c.path;
    }
    return nullptr;
}

std::vector<std::string> buttonNames(const std::string& list) {
    std::vector<std::string> names;
    for (size_t at = 0; at < list.size();) {
        size_t end = list.find(',', at);
        if (end == std::string::npos) end = list.size();
        std::string name = list.substr(at, end - at);
        if (buttonPath(name)) names.push_back(name);
        at = end + 1;
    }
    return names;
}

std::string buttonManifest(const std::string& program, const std::string& actionsPath) {
    Json app = Json::object();
    app.set("app_key", Json::str(kButtonAppKey));
    app.set("launch_type", Json::str("binary"));
    app.set("binary_path_linux", Json::str(program));
    app.set("binary_path_linux_arm", Json::str(program));
    app.set("arguments", Json::str("steam-keyboard overlay"));
    app.set("is_dashboard_overlay", Json::boolean(true));
    app.set("is_internal", Json::boolean(true));   // no tile in the library
    app.set("action_manifest_path", Json::str(actionsPath));
    Json en = Json::object(), strings = Json::object();
    en.set("name", Json::str("Moonlight XR keyboard"));
    en.set("description", Json::str("Reads the button that closes Steam's keyboard, for Moonlight XR"));
    strings.set("en_us", en);
    app.set("strings", strings);
    Json list = Json::array(), out = Json::object();
    list.push(app);
    out.set("source", Json::str("builtin"));
    out.set("applications", list);
    return out.dump(2) + "\n";
}

std::string buttonActions(const std::string& bindingPath) {
    Json out = Json::object(), sets = Json::array(), set = Json::object(), acts = Json::array();
    out.set("version", Json::number(1));
    out.set("minimum_required_version", Json::number(1));
    set.set("name", Json::str(kSet));
    set.set("usage", Json::str("single"));
    sets.push(set);
    out.set("action_sets", sets);
    for (const auto& c : kControls) {
        Json j = Json::object();
        j.set("name", Json::str(actionOf(c.name)));
        j.set("type", Json::str("boolean"));
        j.set("requirement", Json::str("optional"));
        acts.push(j);
    }
    out.set("actions", acts);
    Json def = Json::object(), defs = Json::array();
    def.set("controller_type", Json::str(kController));
    def.set("binding_url", Json::str(bindingPath));
    defs.push(def);
    out.set("default_bindings", defs);
    return out.dump(2) + "\n";
}

std::string buttonBinding() {
    Json sources = Json::array();
    for (const auto& c : kControls) {
        Json output = Json::object(), inputs = Json::object(), s = Json::object();
        output.set("output", Json::str(actionOf(c.name)));
        inputs.set("click", output);
        s.set("path", Json::str(c.path));
        s.set("mode", Json::str("button"));
        s.set("inputs", inputs);
        sources.push(s);
    }
    Json set = Json::object(), sets = Json::object(), out = Json::object();
    for (const char* k : { "chords", "haptics", "poses", "skeleton" }) set.set(k, Json::array());
    set.set("sources", sources);
    sets.set(kSet, set);
    out.set("action_manifest_version", Json::number(1));
    out.set("alias_info", Json::object());
    out.set("app_key", Json::str(kButtonAppKey));
    out.set("bindings", sets);
    out.set("controller_type", Json::str(kController));
    out.set("description", Json::str("The button that closes Steam's keyboard"));
    out.set("name", Json::str("Moonlight XR keyboard"));
    out.set("options", Json::object());
    out.set("simulated_actions", Json::array());
    return out.dump(2) + "\n";
}

bool Press::look(bool active, bool state) {
    live = active;
    if (!active) {
        up = down = false;
        return false;
    }
    bool over = down && !state;
    down = state && up;
    up |= !state;
    return over;
}

bool Buttons::start(vr::IVRApplications* apps, vr::IVRInput* in, const std::vector<std::string>& names, std::string& why) {
    if (!apps || !in) {
        why = std::string("SteamVR has no ") + (!apps ? vr::IVRApplications_Version : vr::IVRInput_Version);
        return false;
    }
    char self[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0) {
        why = std::string("/proc/self/exe: ") + std::strerror(errno);
        return false;
    }
    self[n] = 0;
    std::string dir = joinPath(getEnv("XDG_CACHE_HOME", joinPath(homeDir(), ".cache")), "moonlight-xr/steam-keyboard");
    std::string manifest = joinPath(dir, "app.vrmanifest"), actions = joinPath(dir, "actions.json");
    std::string file = std::string(kController) + ".json";
    bool failed = false;
    writeIfChanged(joinPath(dir, file), buttonBinding(), failed);
    writeIfChanged(actions, buttonActions(file), failed);
    writeIfChanged(manifest, buttonManifest(self, actions), failed);
    if (failed) {
        why = "cannot write " + dir;
        return false;
    }
    apps->AddApplicationManifest(manifest.c_str(), true);
    vr::EVRApplicationError ae = apps->IdentifyApplication((uint32_t)getpid(), kButtonAppKey);
    char key[vr::k_unMaxApplicationKeyLength] = "";
    apps->GetApplicationKeyByProcessId((uint32_t)getpid(), key, sizeof key);
    // Under another key these would be that one's actions
    if (std::strcmp(key, kButtonAppKey) != 0) {
        why = std::string("SteamVR takes this process for ") + (key[0] ? key : "nobody") + " (" + std::to_string((int)ae) + ")";
        return false;
    }
    vr::VRActionSetHandle_t set = vr::k_ulInvalidActionSetHandle;
    vr::EVRInputError ie = in->SetActionManifestPath(actions.c_str());
    if (ie == vr::VRInputError_None) ie = in->GetActionSetHandle(kSet, &set);
    std::vector<One> all;
    for (const std::string& name : names) {
        vr::VRActionHandle_t action = vr::k_ulInvalidActionHandle;
        if (ie == vr::VRInputError_None) ie = in->GetActionHandle(actionOf(name).c_str(), &action);
        One o;
        o.name = name;
        o.action = action;
        all.push_back(o);
    }
    if (ie != vr::VRInputError_None) {
        why = "the actions (" + std::to_string((int)ie) + ")";
        return false;
    }
    in_ = in;
    set_ = set;
    all_ = all;
    return true;
}

const char* Buttons::look(std::vector<const One*>& changed) {
    if (!in_) return nullptr;
    vr::VRActiveActionSet_t s;
    std::memset(&s, 0, sizeof s);
    s.ulActionSet = set_;
    bool ok = in_->UpdateActionState(&s, sizeof s, 1) == vr::VRInputError_None;
    const char* over = nullptr;
    for (One& o : all_) {
        vr::InputDigitalActionData_t d;
        std::memset(&d, 0, sizeof d);
        bool active = ok && in_->GetDigitalActionData(o.action, &d, sizeof d, vr::k_ulInvalidInputValueHandle) == vr::VRInputError_None
                && d.bActive;
        int was = o.press.live;
        if (o.press.look(active, d.bState) && !over) over = o.name.c_str();
        if (o.press.live != was) changed.push_back(&o);
    }
    return over;
}

}  // namespace steamkb
}  // namespace mlxr
