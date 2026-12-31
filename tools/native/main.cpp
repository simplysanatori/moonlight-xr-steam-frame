// Moonlight XR for Frame: the native helpers the installer and the launcher run (one small program, no
// Python). GPLv3.
//
//   cef [--probe] EXPRESSION|-          run JavaScript in Steam (the old packaging/steam_cef.py)
//   cef --show|--look APPID [SECONDS]   is the flat window shown in the headset (1.3.4's steam_cef.py --show)
//   steam-shortcut find-id|main|named   the Steam library shortcut (install.sh)
//   steam-art icon|custom               shortcut icon and library art (install.sh)
//   last-pc CONFFILE                    the PC for the "Desktop in VR" shortcut (install.sh)
//   dock-icon install|remove DEST       SteamVR dock icon (the old packaging/dock_icon.py)
//   frame-models OUTDIR [DIR]           Steam Frame controller models from SteamVR (the old converter)
//   seed-moonlight-qt [...]             import the pairing from Moonlight Qt (the old seed_moonlight_qt.py)
//   vrtiming SECONDS [OUT]              SteamVR frame timing log (the old tools/vrtiming.py)
//   screen theater|dashboard APPID ...  where SteamVR shows the client's flat window (flat <-> VR)
//   steam-controller                    the Steam Controller that Controller Utils tracks, for the client's pointer
//   steam-keyboard ROUTE [BUTTONS]      Steam's own keyboard, for typing to the PC from the client
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cef.h"
#include "dockicon.h"
#include "framemodels.h"
#include "seedqt.h"
#include "steamctl.h"
#include "steamkb.h"
#include "vrtiming.h"
#include "screen.h"

int main(int argc, char** argv) {
    std::vector<std::string> args;
    for (int i = 2; i < argc; i++) args.push_back(argv[i]);
    std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "cef") return mlxr::cef::runCefCli(args);
    if (mode == "steam-shortcut") return mlxr::cef::runShortcutCli(args);
    if (mode == "steam-art") return mlxr::cef::runArtCli(args);
    if (mode == "last-pc") return mlxr::cef::runLastPcCli(args);
    if (mode == "dock-icon") return mlxr::dockicon::run(args);
    if (mode == "frame-models") return mlxr::framemodels::run(args);
    if (mode == "seed-moonlight-qt") return mlxr::seedqt::run(args);
    if (mode == "vrtiming") return mlxr::vrtiming::run(args);
    if (mode == "steam-controller") return mlxr::steamctl::run(args);
    if (mode == "steam-keyboard") return mlxr::steamkb::run(args);
    if (mode == "screen") return mlxr::screen::run(args);
    std::fprintf(stderr,
                 "usage: mlxr-frame-tools MODE ...\n"
                 "  cef [--probe] EXPRESSION|-         run JavaScript in the Steam client\n"
                 "  cef --show|--look APPID [SECONDS]  is the flat window shown in the headset\n"
                 "  steam-shortcut find-id|main|named  the Steam library shortcut\n"
                 "  steam-art icon|custom              shortcut icon and library art\n"
                 "  last-pc CONFFILE                   the PC for the Desktop in VR shortcut\n"
                 "  dock-icon install|remove DEST      SteamVR dock icon\n"
                 "  frame-models OUTDIR [DIR]          Steam Frame controller models from SteamVR\n"
                 "  seed-moonlight-qt [--conf F] [--dest D] [--force]   import the pairing from Moonlight Qt\n"
                 "  vrtiming SECONDS [OUT]             SteamVR frame timing log\n"
                 "  screen theater|dashboard APPID [SECONDS] [--after-vr]   the flat window in the theater or dashboard\n"
                 "  steam-controller                   the Steam Controller that Controller Utils tracks, for the client\n"
                 "  steam-keyboard overlay|app|window|probe   Steam's keyboard, for the client\n");
    return mode.empty() || mode == "-h" || mode == "--help" ? 0 : 2;
}
