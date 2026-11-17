// Moonlight XR Native: --flat-spike (flat_spike.c), a dev-only check of an SDL window on the device of
// the run and of a later XrInstance taking that device. GPLv3.
#pragma once

// seconds: the flat part (0: 10 s); vrSeconds: a VR session on a new XrInstance after it (0: none);
// resize: the window resized half way. Returns the process exit code.
int flat_spike_run(double seconds, double vrSeconds, int resize);
