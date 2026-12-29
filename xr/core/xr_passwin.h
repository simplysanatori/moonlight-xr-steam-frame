// Native (lane pass-160): [vr] passthrough_window, an opening onto the real world in the void or a room
// (issue 12: a keyboard on the desk). Its place and shape, the text config.ini keeps it as, which of the
// frame's layers it is cut out of, and why its row can do nothing.
//
// SteamVR shows the real world where the one projection layer of a frame is see-through, and quads over that
// layer whatever their order, so the opening is a hole in the projection layer there is, or in one made for it.
//
// Plain arithmetic, no OpenXR calls and no context (tests/xrcore/test_passwin.c).

#ifndef XR_PASSWIN_H
#define XR_PASSWIN_H

#include <stddef.h>
#include "xr_math.h"

// In the local space, whatever the screen is locked to
typedef struct {
    XrPosef pose;
    float width;
} PassWin;

#define PASSWIN_ASPECT 2.0f          // width over height, always
#define PASSWIN_WIDTH_M 0.6f
#define PASSWIN_WIDTH_MIN_M 0.2f
#define PASSWIN_WIDTH_MAX_M 3.0f
#define PASSWIN_DOWN_M 0.45f         // where a keyboard is: below the eyes and in front of them, facing them
#define PASSWIN_AHEAD_M 0.55f
#define PASSWIN_CORNER 0.25f         // of its short side
#define PASSWIN_FEATHER 0.12f
#define PASSWIN_REACH_M 20.0f

float passwinHeight(const PassWin* w);
PassWin passwinDefault(void);

// x y z in millimetres, yaw, tilt and turn in tenths of a degree, the width in millimetres; read whole or not
// at all. "" is the default place.
#define PASSWIN_TEXT_MAX 64
int passwinFormat(const PassWin* w, char* out, size_t cap);
int passwinParse(const char* text, PassWin* w);

// What it is cut out of
#define PASSWIN_HOST_NONE 0
#define PASSWIN_HOST_PICTURE 1   // the picture's own projection layer: curved, or flat in 3D
#define PASSWIN_HOST_ROOM 2      // the room's
#define PASSWIN_HOST_BACKDROP 3  // neither is up: one of its own, in the controller models' two images

typedef struct {
    int on;
    int canBlend;          // the runtime has passthrough
    int passthrough;       // the passthrough environment is up: all of it is the real world already
    int oneProjection;     // 0 with MLXR_ONE_PROJECTION=0
    int pictureProjected;
    int roomDrawn;         // a room is picked and ready to draw
    int noPicture;         // none has come yet, and the models' two images are not made
} PassWinAsk;

// Whether it shows, wherever: the glow behind a flat picture has to know before the layers are decided
int passwinShows(const PassWinAsk* a);
int passwinHost(const PassWinAsk* a);

#endif
