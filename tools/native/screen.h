// Moonlight XR for Frame (lane flatvr-140): where SteamVR shows the client's flat window. Azahar for Frame's
// steam_cef --screen (v1.5.0 src/core/steam_cef.cpp Screen), the owner's code, for the flat <-> VR switch:
//
//   mlxr-frame-tools screen theater APPID [SECONDS] [--after-vr]
//       waits (SECONDS, 8) until gamescope's overlay valve.steam.desktopgame.APPID has a picture and the
//       VisibleInDashboard flag (vrcmd --overlays; before that the dashboard has no frame for it and a dock moves
//       Steam's library instead), then docks it in the theater (vrcmd --dock-overlay theater). The dashboard is
//       never opened (while it is open Steam Input gives the controller to Steam's UI). --after-vr: when it is
//       still not visible after the move, docks it to the world and back to the theater once.
//       Exit 0 docked, 1 not showable in time (nothing moved), 2 docked but not visible (--after-vr).
//   mlxr-frame-tools screen dashboard APPID
//       before VR again: its frame back into the dashboard, the dashboard hidden. Exit 0, 1 no such overlay.
//
// MLXR_VRCMD: the vrcmd to run (default /opt/steamvr/bin/linuxarm64/vrcmd). GPLv3.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace mlxr {
namespace screen {

struct OverlayState {
    bool picture = false;      // size=WxH with both above 0
    bool inDashboard = false;  // flags bit 0x8000 (VisibleInDashboard)
    bool visible = false;      // "visible VROverlayType"
};

OverlayState parseOverlayLine(const std::string& line);
// The line of `listing` (vrcmd --overlays) for the overlay key, if there is one
std::optional<std::string> findOverlayLine(const std::string& listing, const std::string& key);

// Through Steam, or vrcmd without its port
void hideDashboard();

int run(const std::vector<std::string>& args);

}  // namespace screen
}  // namespace mlxr
