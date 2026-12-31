// Moonlight XR for Frame: the controller's button that opened Steam's keyboard, read while that keyboard has the
// controllers. GPLv3. See kbbutton.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vr {
class IVRApplications;
class IVRInput;
}

namespace mlxr {
namespace steamkb {

extern const char* const kButtonAppKey;

// SteamVR's path of a control by the client's name for it ("right.y"), NULL for one that isn't watched
const char* buttonPath(const std::string& name);
// The names out of "right.y,left.view", without the ones that aren't watched
std::vector<std::string> buttonNames(const std::string& list);

// The three files SteamVR is given, as text
std::string buttonManifest(const std::string& program, const std::string& actionsPath);
std::string buttonActions(const std::string& bindingPath);
std::string buttonBinding();

// One press, over once it is let go of. A button that was down before the first look at it is the press that opened
// the keyboard, and doesn't count
struct Press {
    int live = -1;      // whether SteamVR gives it to us; -1 before the first look
    bool up = false;    // seen up since
    bool down = false;
    bool look(bool active, bool state);
};

class Buttons {
public:
    struct One {
        std::string name;
        uint64_t action = 0;
        Press press;
    };
    // What went wrong in why: then there is nothing to read, and the keyboard goes on without it
    bool start(vr::IVRApplications* apps, vr::IVRInput* in, const std::vector<std::string>& names, std::string& why);
    // The name of the one that was let go of, or NULL. changed: the ones whose live did
    const char* look(std::vector<const One*>& changed);

private:
    vr::IVRInput* in_ = nullptr;
    uint64_t set_ = 0;
    std::vector<One> all_;
};

}  // namespace steamkb
}  // namespace mlxr
