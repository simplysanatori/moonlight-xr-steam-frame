// Moonlight XR Native (1.4.0): the flat window's size in gamescope. gamescope gives this app's Xwayland (its X screen,
// which the fullscreen flat window fills) the app's Steam Game Resolution, 1920x1080 as the installer sets it; the
// root property GAMESCOPE_XWAYLAND_MODE_CONTROL on gamescope's server 0 (Steam's Xwayland, :0) changes it live
// (headset probe 2026-12-03). The values: ui/flat_ui.h. MLXR_FLAT_MODE_CONTROL=0 leaves it alone; without gamescope
// (a desktop, Xvfb) nothing is set and the log says so. GPLv3.
#pragma once

// The games' X screen to the stream's size (again when it changes; the same size is not set twice). The first call
// looks for gamescope and records what the property held, and the process's exit puts it back (atexit).
void flatmode_set(int width, int height);
// What was there before (else 1920x1080): when Flat ends, and at exit. Nothing when nothing was set.
void flatmode_restore(void);
// gamescope's output size (MLXR_FLAT_OUTPUT=WxH, else server 0's screen once it was found); *w, *h left as they are
// (1920x1080 by the callers) when unknown
void flatmode_output(int* w, int* h);
