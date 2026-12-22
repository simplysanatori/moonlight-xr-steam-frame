// Moonlight XR for Frame: the Steam Controller that Controller Utils tracks, for the client. GPLv3.
// See steamctl.cpp.
#pragma once

#include <string>
#include <vector>

namespace mlxr {
namespace steamctl {

// SteamVR's type of the controller Controller Utils' driver makes
extern const char* const kControllerType;
extern const char* const kAppKey;

// The three files SteamVR is given, as text: the application, its actions, and its binding for that type
std::string manifestText(const std::string& program, const std::string& actionsPath);
std::string actionsText(const std::string& bindingPath);
std::string bindingText();

// A pose of SteamVR's (3 rows of 4) as position and quaternion x y z w
void poseOfMatrix(const float m[3][4], float out[7]);

int run(const std::vector<std::string>& args);

}  // namespace steamctl
}  // namespace mlxr
