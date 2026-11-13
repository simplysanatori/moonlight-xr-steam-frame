// Moonlight XR for Frame: what makes the app's icon show in SteamVR's dock. Replaces
// packaging/dock_icon.py with the same files and the same text. GPLv3.
//
//   mlxr-frame-tools dock-icon install DEST [--appid N] [--art DIR]
//   mlxr-frame-tools dock-icon remove  DEST [--appid N]
//
// The VR client runs as SteamVR app "steam.app.<appid>"; SteamVR serves an app's picture from the
// image_path of an app manifest, so this writes DEST/moonlight-xr.vrmanifest (is_internal) and
// registers it with SteamVR. The flat launcher's window class is moonlight-xr-launcher; the dock looks
// that name up in the icon theme, so PNGs go to ~/.local/share/icons/hicolor/NxN/apps and a NoDisplay
// .desktop file ties the name to the Steam shortcut. Everything is under $HOME.
// Environment: MLXR_VRCMD (default /opt/steamvr/bin/linuxarm64/vrcmd), MLXR_VRSERVER_RUNNING (0/1,
// for the tests), XDG_DATA_HOME, HOME.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "json.h"

namespace mlxr {
namespace dockicon {

std::string desktopText(unsigned appid);
Json manifestObject(const std::string& dest, unsigned appid, const std::string& art, bool launcherExists, bool portraitExists);
// appconfig.json with `add` appended to manifest_paths and `drop` taken out; nullopt when nothing changes.
std::optional<std::string> appconfigEdited(const std::string& current, const std::string& add, const std::string& drop);

int run(const std::vector<std::string>& args);

}  // namespace dockicon
}  // namespace mlxr
