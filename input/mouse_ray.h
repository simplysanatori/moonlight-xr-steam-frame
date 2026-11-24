// Moonlight XR Native: the C face of mouse_pointer.h (C++, adapted from Frametop), for the frame loop.
// Poses are OpenXR's (floats x, y, z, w of the orientation, then x, y, z). GPLv3.
#ifndef MLXR_MOUSE_RAY_H
#define MLXR_MOUSE_RAY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float q[4];
    float p[3];
} MouseRayPose;

typedef struct {
    int present;        // free mode, a mouse, and the stream has the input
    int wake;           // the mode was switched on this frame
    float dx, dy;       // counts, right and down
    int used;           // a press or the wheel
    int held;           // one of its buttons is held
    int other;          // something else that points was pressed
    int controller[2];  // a controller live in that hand
    MouseRayPose controllerAim[2];
    int headValid;
    MouseRayPose head;
    int64_t idleNs;     // without the mouse for this long, what else points has the pointer
    int64_t nowNs;
} MouseRayIn;

typedef struct MouseRay MouseRay;
MouseRay* mouse_ray_new(void);
void mouse_ray_free(MouseRay* r);
// The frame the poses are in changed: it starts again where the head looks
void mouse_ray_recentre(MouseRay* r);
// One frame. 1 while the mouse has the pointer, with its ray in *aim; *took is 1 on the frame it got it
int mouse_ray_step(MouseRay* r, const MouseRayIn* in, MouseRayPose* aim, int* took);

#ifdef __cplusplus
}
#endif

#endif
