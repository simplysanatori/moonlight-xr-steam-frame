// Moonlight XR for Frame: talks to Steam's CEF debugging port (HTTP /json, then a websocket to the
// SharedJSContext page) to run JavaScript in the Steam client: the Steam shortcut, its art and icon,
// and the flat window's return after a stream. Replaces packaging/steam_cef.py (plain sockets, no
// Qt, no other library). STEAM_CEF_PORT names another port than 8080 (the tests do). GPLv3.
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

#include "json.h"

namespace mlxr {
namespace cef {

constexpr int kDefaultPort = 8080;
enum { kExitFailed = 1, kExitUsage = 2, kExitUnreachable = 3, kExitNoApi = 4 };
// cef --show / --look: no frame for the window, not shown, cannot tell, the dashboard closed, Steam's overlay page of
// the app in its place (see below)
enum { kExitNoFrame = 10, kExitNotShown = 11, kExitCannotTell = 12, kExitClosed = 13, kExitOverlayPage = 14 };

// Steam answered, but not with what was asked for.
struct CefError : std::runtime_error { using std::runtime_error::runtime_error; };
// Nothing answers on the port (or the connection broke).
struct CefUnreachable : CefError { using CefError::CefError; };

int port();   // STEAM_CEF_PORT or 8080

// One masked client text frame (RFC 6455), and the reader for server frames.
std::string wsTextFrame(const std::string& text, const unsigned char mask[4]);
// Parses one frame from the start of `buf`: its opcode, final bit, unmasked payload; returns the
// bytes it used, or 0 when the buffer does not hold a whole frame yet.
size_t wsParseFrame(const std::string& buf, int& opcode, bool& fin, std::string& payload);

// Evaluates `expr` (a promise is awaited) in SharedJSContext of the Steam on this machine at `port`;
// the result's value as JSON (null when there is none). Throws CefError / CefUnreachable.
Json evaluate(const std::string& expr, int port);
inline Json evaluate(const std::string& expr) { return evaluate(expr, port()); }

// The preflight: the JS that reports the calls the flat launcher needs, the one-line hint, the probe.
std::string jsApiCheck();
std::string probeHint(const Json& result);
Json probe(int port);

// ---- the flat window in the headset (cef --show APPID [SECONDS], cef --look APPID) -------------------------
// gamescope gives SteamVR the app's window as the overlay valve.steam.desktopgame.APPID; `vrcmd --overlays` says
// what SteamVR has of it. Shown = the overlay is "visible" and so is one of its layers (KEY.layer1 ...); its size
// says nothing (0x0 on the Frame with the window on show). MLXR_VRCMD names another vrcmd (the tests' fake).
struct OverlayLines { bool listed = false; std::string own; int layers = 0; };
// The overlay's own line of a listing (trimmed; listed false when it is not there) and how many of its layers
// are visible.
OverlayLines overlayLines(const std::string& listing, const std::string& key);
// Of an overlay's line: in the dashboard (OpenVR's VisibleInDashboard flag) and visible (-1 when the line
// does not say, 0 not visible, 1 visible).
struct OverlayState { bool inDashboard = false; int visible = -1; };
OverlayState overlayState(const std::string& line);
// Whether the dashboard is open, from the dashboard overlays that are not the app's own: one of them visible
// is open (1), all of them not visible is closed (0), none listed is -1. `by` gets "NAME visible|not_visible"
// for each, the visible ones first.
int dashboardOpen(const std::string& listing, const std::string& key, std::vector<std::string>* by = nullptr);
// The commands: one line a step on stdout (the time first). look: one reading, nothing asked or moved;
// show: waits up to `seconds` for SteamVR to have a frame for it, then, while the dashboard is open, asks Steam
// for it (ShowDashboard) and docks its frame into the dashboard again, three tries at the most.
int look(const std::string& appid);
int show(const std::string& appid, double seconds);

// ---- what the installer sends to Steam (strings only: built here, unit-tested) -------------------
// Every string put into the JavaScript is a JSON string literal; an app id is digits.
bool validAppId(const std::string& s);
// The main shortcut: found by `known` (its appid, "" for none), then by name, then by oldname; added
// when none; then name, exe, start folder and launch options ('') are set. Returns its appid.
std::string mainShortcutJs(const std::string& name, const std::string& oldname, const std::string& exe,
                           const std::string& dir, const std::string& known);
// A shortcut found by its name only, with launch options.
std::string namedShortcutJs(const std::string& name, const std::string& exe, const std::string& dir,
                            const std::string& opts);
std::string setIconJs(const std::string& appid, const std::string& iconPath);
// cef --resolution APPID [WxH|Default]: Steam's game resolution for an app (gamescope's size for it). WxH: digits,
// 320..16384 by 200..16384. The JS sets it when size is not empty, then reads back what Steam keeps.
bool validResolution(const std::string& s);
std::string resolutionJs(const std::string& appid, const std::string& size);
// kind: 0 portrait, 1 hero, 2 logo, 3 wide. mime: "png" or "jpeg". Throws on a bad appid or kind.
std::string customArtworkJs(const std::string& appid, const std::string& base64, const std::string& mime,
                            const std::string& kind);

// ---- Steam's shortcuts.vdf ---------------------------------------------------------------------
struct VdfShortcut { unsigned appid; std::string name, exe; };
// What the Python regex \x02appid\x00(....)\x01AppName\x00([^\x00]*)\x00\x01Exe\x00([^\x00]*)\x00 finds.
std::vector<VdfShortcut> parseShortcutsVdf(const std::string& data);
// The appid of the shortcut (in any user's shortcuts.vdf under ~/.local/share/Steam) whose Exe is DEST's
// launcher or VR wrapper, skipping the one called `skipName`; "" when none.
std::string findShortcutAppid(const std::string& dest, const std::string& skipName);

// The PC the "Desktop in VR" shortcut is for: [mlxr] last_pc, else the only [hosts] hostname, else "".
std::string desktopPcFromConf(const std::string& confText);

// The command line: `mlxr-frame-tools cef ...`, `steam-shortcut ...`, `steam-art ...`, `last-pc ...`.
int runCefCli(const std::vector<std::string>& args);
int runShortcutCli(const std::vector<std::string>& args);
int runArtCli(const std::vector<std::string>& args);
int runLastPcCli(const std::vector<std::string>& args);

}  // namespace cef
}  // namespace mlxr
