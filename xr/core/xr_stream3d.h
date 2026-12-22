// Native (lane sbs-ipd): the 3D a stream starts with, from a tag in the PC app's name. "[SBS]" is a side by side
// pair with a full size picture per eye, "[HSBS]" a half size one, "[TAB]" and "[HTAB]" the same top and bottom;
// any case, brackets and all. A tag is for its stream only: it is never written into the settings. A settings
// profile set to the PC's own pair (sbs or top-bottom) wins over it, and it wins over the settings.
//
// What the user changes in the headset during such a stream holds until the stream ends (a reconnect and the flat
// window do not end it), and is kept in the settings the way a profile's keys are (launcher mlxrprofiles.cpp,
// Applied::end): a value left where the tag had it leaves the setting as it was, any other becomes the setting.
// The next stream of the app starts from its tag again.
//
// Plain logic, no context and no lock (tests/xrcore/test_stream3d.c); xr_depth.c holds the one in force.

#ifndef XR_STREAM3D_H
#define XR_STREAM3D_H

// Where a stream's 3D source came from
#define STREAM3D_FROM_SETTINGS 0
#define STREAM3D_FROM_PROFILE 1
#define STREAM3D_FROM_TAG 2

// The first tag in an app's name: its text ("[HSBS]"), with source a STEREO_SOURCE_* and full 1 for a full size
// pair. NULL, both left alone, when there is none.
const char* stream3dTag(const char* name, int* source, int* full);

// One stream. Zeroed: no tag, everything is the settings'.
typedef struct {
    int tagged;
    int source, full;             // what the tag says (its 3D switch is on)
    int nowSource, nowStereo;     // and what is in force, after the headset's changes
    int movedSource, movedStereo; // the headset has changed it: the setting as it was before is below
    int oldSource, oldStereo;
} Stream3d;

// A stream of an app begins, profileSets when its settings profile has a 3D source. Returns STREAM3D_FROM_*.
int stream3dStart(Stream3d* t, const char* app, int profileSets);
void stream3dEnd(Stream3d* t);

// The three settings as they are in the file, in; as they are in force, out
void stream3dInForce(const Stream3d* t, int* source, int* full, int* stereo);
// Whether a source picked now has a full size pair: the tag's word for the tag's own source, else the setting's
int stream3dFull(const Stream3d* t, int source, int settingFull);

// The headset has the 3D source, or the 3D switch, at now, and the settings hold setting: what they should hold
int stream3dKeepSource(Stream3d* t, int now, int setting);
int stream3dKeepStereo(Stream3d* t, int now, int setting);

#endif
