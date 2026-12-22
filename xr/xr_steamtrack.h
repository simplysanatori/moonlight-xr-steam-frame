// Moonlight XR Native (lane steam-controller): the Steam Controller that Controller Utils tracks, read by a
// process of our own ("mlxr-frame-tools steam-controller", tools/native/steamctl.cpp) and sent down a
// pipe. Another process, because the reading is OpenVR's IVRInput with a manifest and a binding of its
// own: in this one that would be the same SteamVR client library the OpenXR session runs on. Started
// only where Controller Utils' driver is one of SteamVR's; it ends when this end of the pipe goes. Frame
// loop only. GPLv3.
#ifndef MLXR_XR_STEAMTRACK_H
#define MLXR_XR_STEAMTRACK_H

#include <stdint.h>

#include "xr_steamwire.h"

typedef struct ScTrack ScTrack;

// Older than this a sample says nothing
#define SC_TRACK_FRESH_NS 150000000LL

ScTrack* scTrackNew(void);
void scTrackFree(ScTrack* t);
// Starts the helper when it is wanted and there is something for it to read, stops it when not. 1 with
// the newest sample in *out, 0 when there is none that is fresh
int scTrackRead(ScTrack* t, int wanted, int64_t now, ScWire* out);
void scTrackTest(ScTrack* t, const ScWire* sample);

// Whether SteamVR has Controller Utils' driver, off openvrpaths.vrpath (its path in *vrpath, NULL for the
// usual one)
int scTrackDriverThere(const char* vrpath);
// The newest whole sample out of bytes as they came off the pipe; what is left of a part stays in buf.
// Returns 1 with one, 0 with none, -1 when the bytes are not samples
int scTrackTake(unsigned char* buf, int* len, ScWire* out);

#endif
