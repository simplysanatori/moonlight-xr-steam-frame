// Moonlight XR Native launcher: the hand-off from moonlight-qt's stream start to the
// native OpenXR client (moonlight-xr). New file, added to app/ by launcher/build.sh. GPLv3.
//
//   enabled()        the native client is found (MLXR_NATIVE_CLIENT, else next to this binary)
//   exportPairing()  writes this launcher's client identity, the host and its pinned server
//                    certificate into the native client's config dir (hosts.ini, servercerts/)
//   makePlan()       the exact command line: --host UUID --app ID --mode WxHxFPS --bitrate KBPS ...
//   run()            runs it, keeps the Qt UI alive meanwhile, reports how it ended
//   seedLauncherConfig()   first run only: copies Moonlight Qt's (flatpak) config
//   (lane artemis-settings) the Artemis-style Settings page's own settings: mlxrprefs.h
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

#include "mlxrprofiles.h"

class QObject;
class QProcess;
class QQmlApplicationEngine;
class QWindow;
class NvComputer;
class NvApp;
class StreamingPreferences;

namespace MlxrHandoff {

struct Plan {
    QString program;
    QStringList arguments;
    QString workingDir;
    bool clipboardSync = false; // Artemis's Smart Clipboard Sync (Apollo): the clipboard files below
    // Native (lane refresh): the display rate picked on the Settings page (72, 90, 120 or 144), which
    // run() sets as SteamVR's per-app preferredRefreshRate before the client starts; 0 leaves it
    // ("Match headset", a custom rate, 30 or 60 fps)
    int steamVrRefreshRate = 0;
    // The Settings page's own fixed rate, 0 for none: SteamVR's again once a profile's stream has ended
    int pageRefreshRate = 0;
    // Native (lane wave4-launcher): the settings profile in force for this stream (mlxrprofiles.h); the settings
    // go back when the last copy of the Plan is gone. Null for the Default.
    std::shared_ptr<MlxrProfiles::Applied> profile;
    // What the check before the stream found (mlxrpreflight.h), one hint to a line; shown as a toast and added to an
    // error dialog if the stream fails
    QStringList hints;
    // More environment for the VR client: MLXR_APP_UUID, the app's UUID from an Apollo host (launch by appuuid), and
    // MLXR_3D_SOURCE_FROM=profile when the settings profile in force has sbs or top-bottom as its 3D source,
    // and MLXR_STREAM_PC and MLXR_STREAM_APP, their names, with [screen] per_app_look on
    QMap<QString, QString> extraEnv;
    // For the client's exit code 5: gives the Plan the id the PC has the app under now, or says no
    std::function<bool(Plan*)> findApp;
    // Native (lane flatvr-140): the client may show its flat window and switch (--flat-vr --mode-stdin): its
    // MLXR_MODE lines are answered here and the window docked in SteamVR's theater
    bool flatVr = false;
};

// A VR client is running (run() is inside a stream, its flat window included)
bool streamRunning();

// Native (lane flatvr-140): flatvr.ini next to the client's config.ini (ui/flatvr_mode.h): Start Streams In
// (last, vr, flat) and the Flat window switch. Read and written whole; unknown lines are kept out.
QString flatVrStartMode();               // "last" (default), "vr" or "flat"
bool flatVrWindowOn();                   // flat_window, default on
bool setFlatVrStartMode(const QString& mode);
bool setFlatVrWindow(bool on);
// The app tile's Start in VR / Start in Flat: the next stream (within two minutes) starts there (--start vr|flat)
void setNextStart(const QString& mode);

struct Result {
    int exitCode = 0;          // the client's exit code; 0 normal
    bool startFailed = false;  // the process did not start
    bool crashed = false;      // killed by a signal
    bool dryRun = false;
    bool disconnected = false; // left with the disconnect chord: the host's app still runs (exit code 11)
    bool ok() const { return exitCode == 0 || disconnected; }
    QString message;           // for the error dialog; empty when exitCode == 0
};

// The hand-off is used when the native client is found and MLXR_HANDOFF is not 0
bool enabled();
// MLXR_NATIVE_CLIENT, else <dir of this binary>/moonlight-xr, else empty
QString clientPath();
// $MLXR_CONFIG_DIR, else ~/.config/moonlight-xr (the native client's own rule)
QString nativeConfigDir();

Plan makePlan(const NvComputer& computer, const NvApp& app, const StreamingPreferences& prefs);
// "program arg arg ...", quoted for a shell (logs, the dry run)
QString commandLine(const Plan& plan);

bool exportPairing(const NvComputer& computer, QString* error);

// onStarted() is called once the child runs (or at once in a dry run); onStreaming() once the
// client prints "MLXR_STREAMING" (the headset shows the picture; at once in a dry run)
Result run(const Plan& plan, const std::function<void()>& onStarted,
           const std::function<void()>& onStreaming = nullptr);

// Moonlight XR Native (lane launcher-return): the flat window around a hand-off.
// watchFlatWindow() is called for each hand-off. The first call starts the watch: from then on
// the window's visibility, exposure, activation, platform surface and the first frame after each
// show are logged ("flat window ..." Qt Info lines). Later calls cancel what a previous return
// still had pending, so it never touches the new stream.
// flatWindowReturn() is called right after sessionFinished(), once the stock handler has shown the
// window again. It waits until the window is exposed and has drawn a frame and logs how long that
// took. In Game Mode (gamescope) it hides and shows the window again if that has not happened
// after 1 s, once more 2 s later, and asks Steam for the flat screen again once the window drew.
// In Game Mode SteamVR is then asked whether the window really shows in the headset and its frame is
// docked again when it does not (mlxr-frame-tools cef --show); MLXR_LAUNCHER_FLAT_CHECK=0 leaves that out.
// On a desktop it only logs. MLXR_LAUNCHER_TEST_RETURN_MISS=N (tests): the first N checks count
// as missed and the Game Mode steps run anywhere.
void watchFlatWindow(QWindow* window);
// The flat window when the QML segue could not name it (its Window.window is null in Qt 6.8.3): the
// application's first Qt Quick window (patch 0020)
QWindow* mainWindow();
void flatWindowReturn(QWindow* window);

// Game Mode: the flat window during a stream (owner's crash 2026-10-27). Hiding (unmapping) it
// destroys its surface, and gamescope then has no keyboard focus: a volume or power key restores
// that empty focus after handing the key to Steam, and wlroots aborts gamescope ("Assertion
// `surface' failed" in wlr_seat_keyboard_notify_enter), which takes Steam and SteamVR with it.
// So in Game Mode the window stays mapped at opacity 0 instead. gamescope rebuilds the list of
// windows it shows and focuses every frame, and a window at opacity 0 is left off it. The overlay
// goes away on the next frame, while the keyboard focus keeps its live wl_surface. At opacity 1
// the window comes back as a fresh overlay whose focus starts dirty. Needs Qt on xcb (warns
// otherwise). fadeFlatWindow(w, true) fades it out, fadeFlatWindow(w, false) brings it back
// (a no-op unless it was faded). MLXR_LAUNCHER_FADE_WINDOW=0 hides it as before.
// 1.4.0 (Dev 5): while the client's own flat window shows (its "MLXR_MODE flat" line) every launcher window is
// unmapped instead, since the client's window holds the keyboard focus then; it is mapped again (at opacity 0 once
// faded, never raised or activated) when the client says "to-vr" or ends. fadeFlatWindow(w, false) does nothing
// meanwhile. MLXR_LAUNCHER_FLAT_ASIDE=0 keeps Dev 4's behaviour.
bool fadesFlatWindow();
void fadeFlatWindow(QWindow* window, bool out);

// Copies Moonlight Qt's config into this launcher's on its first run (no-op later).
// Call after the application and organization names are set, before any QSettings use.
void seedLauncherConfig();

// MLXR_LAUNCHER_SELFTEST="<host name|uuid>:<app name|id>": no UI. Starts a Session for it
// from the saved hosts and exits with the hand-off's result. For tests/launcher.
// Also (lane launcher2): "bitrate:<W>x<H>x<FPS>[x444]" prints the default bitrate
// StreamingPreferences::getDefaultBitrate gives, "scale" prints the Game Mode UI scale.
// (lane launcher-bundle) "vrkeys" prints MlxrPrefs::vrKeyTable(), "update" runs the update check (mlxrupdate.h),
// "onstart[:running app id]" the On start decision (mlxronstart.h).
int selfTest(const QString& spec);

// Moonlight XR Native (lane refresh): the Steam Frame's display rates. The VR client never streams
// above the rate SteamVR runs the display at, 144 at most.
constexpr int kMaxHeadsetFps = 144;
// The rate SteamVR's per-app setting is set to for this frame rate choice, or 0 to leave it:
// 72, 90, 120 and 144 are display rates; "Match headset" (match), a custom rate and 30 or 60
// fps leave SteamVR's own rate alone.
int steamVrRateFor(int fps, bool match, bool customRate);
// Sets steam.app.<SteamAppId>.preferredRefreshRate to hz through vrcmd, the way
// packaging/install.sh sets the app's rate, and logs what happened. Needs SteamAppId (the Steam
// shortcut's appid) and a running SteamVR; vrcmd missing or failing is logged and the stream goes
// on at the rate SteamVR reports. MLXR_VRCMD: another vrcmd (tests; no SteamVR check then). In a
// dry run without MLXR_VRCMD nothing runs. Returns true when vrcmd set it.
bool setSteamVrRefreshRate(int hz);
// Native (lane rate-match): the same, written ahead of the stream (the Refresh rate picked on the Settings
// page, the saved one when the launcher starts) so SteamVR has it before the VR client's session begins,
// without holding the flat UI: vrcmd runs in the background and its result is logged, why saying what
// asked for it. A rate already written by this launcher run is not written again; the hand-off still writes
// it before the client starts (a profile may pick another one). Not before the event loop runs.
void setSteamVrRefreshRateEarly(int hz, const QString& why);
// The app's own rate in steamvr.vrsettings (MLXR_VRSETTINGS: another file, tests): 0 when it has none there, -1 when the
// file cannot be read
int steamVrRateNow();
// The rate a settings profile's stream took the place of goes back into SteamVR. run() does it when that stream has
// ended; the launcher's start does it (in the background) after a launcher that was killed during one. A rate picked in
// SteamVR meanwhile stays.
void steamVrRateBack(bool launcherStart);

// Moonlight XR Native (lane launcher2): the default video bitrate in hand-off mode is
// twice stock's getDefaultBitrate for the same resolution and frame rate (stock's resolution
// table and square-root frame-rate factor included), rounded to 500 kbps and capped at the
// Settings slider's maximum. `stockMbps` is stock's figure before it is rounded to whole Mbps.
// 1080p60 40000, 1080p90 49000, 1440p60 80000, 1440p72 87500, 1440p90 98000, 4K 150000;
// (lane refresh) 1440p120 113000, 1440p144 124000.
// The cap is the default's only: every bitrate the Settings page sets (slider, Custom bitrate, the connection rows) goes
// to 500000 kbps and is passed as it is (lane flat-input).
constexpr int kMaxDefaultBitrateKbps = 150000; // the default curve's cap (stock's slider maximum), not the setting's
constexpr int kMaxBitrateKbps = 500000;        // the setting's, the VR client's MLXR_BITRATE_MAX_KBPS
int headsetDefaultBitrateKbps(double stockMbps);

// Moonlight XR Native (lane launcher2): the UI scale in Game Mode (XDG_CURRENT_DESKTOP is
// gamescope), where the flat UI is a 1920x1080 window shown on the headset's flat screen. 1.5 by
// default, MLXR_LAUNCHER_SCALE overrides it (a number, clamped 1.0..2.5); 1.0 outside Game Mode.
double gameModeScale();
// Sets QT_SCALE_FACTOR from gameModeScale() in Game Mode. Call before the QGuiApplication exists.
// An existing QT_SCALE_FACTOR is kept unless MLXR_LAUNCHER_SCALE is set.
void applyGameModeScale();

// Moonlight XR Native (lane wave6-kofi): opens a web page for the person using the headset.
// QDesktopServices may not reach a browser in Game Mode (gamescope), so there the page opens in
// Steam's own browser, which SteamVR shows in the dashboard: `steam steam://openurl/<url>`,
// started detached, logged. Elsewhere (or when `steam` is not on PATH) it is the normal openUrl.
// Same page, same Steam URL as the headset's Ko-fi sheet (xr/core/xr_kofi.c).
// openExternalCommand is the choice by itself: {"steam", "steam://openurl/<url>"}, or empty for
// QDesktopServices (not a web address, not Game Mode, or no steam).
QStringList openExternalCommand(const QString& url, bool gameMode, bool steamOnPath);
void openExternalUrl(const QString& url);

// Test hooks for the UI, called after main.qml loaded:
//   MLXR_LAUNCHER_SCREENSHOT, MLXR_LAUNCHER_PAGE: see uihooks.h (QT_QPA_PLATFORM=offscreen
//                           QT_QUICK_BACKEND=software to run headless)
//   MLXR_LAUNCHER_DEMO="host:app"  opens the stream segue for that saved PC and app, as clicking it would
//   MLXR_LAUNCHER_DEMO_AGAIN=MS     once more, that many ms after the start
void installTestHooks(QQmlApplicationEngine& engine);

}
