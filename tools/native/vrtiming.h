// Moonlight XR for Frame: SteamVR's compositor frame timing, a line a second, for whatever app has the
// scene (IVRCompositor::GetFrameTimings and GetCumulativeStats). Replaces tools/vrtiming.py with the
// same lines in vrtiming.log. Read-only: it connects as a background app and changes nothing. Our own
// "missed refreshes" only count frames the client was late for; this shows what the compositor did with
// them (frames reused, dropped, reprojected). GPLv3.
//
//   mlxr-frame-tools vrtiming SECONDS [out.txt]      (run without LD_LIBRARY_PATH)
//
// MLXR_OPENVR_LIB names another libopenvr_api.so than /opt/steamvr/bin/linuxarm64/libopenvr_api.so (tests).
#pragma once

#include <string>
#include <vector>

namespace mlxr {
namespace vrtiming {

// What one frame contributes to a second's line.
struct Sample {
    unsigned index;
    unsigned presents, mispresented, dropped, reprojFlags;
    float compGpuMs, intervalMs, appMs;   // appMs: new frame ready minus new poses ready
    unsigned vsyncs;
};

// The window's row (without the time): the printf of vrtiming.py's per-second line after the clock.
std::string rowText(const std::string& clock, const std::vector<Sample>& win);

// When the row after this one is due, on a clock in seconds. A row's lateness is made up for, but not seconds with no
// frames to write (the headset asleep, no scene): those rows would come four a second
inline double nextRow(double due, double now) { return now > due + 1.0 ? now + 1.0 : due + 1.0; }

int run(const std::vector<std::string>& args);

}  // namespace vrtiming
}  // namespace mlxr
