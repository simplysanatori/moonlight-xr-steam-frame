// Moonlight XR Native: the C face of mouse_pointer.h, see mouse_ray.h. GPLv3.
#include "mouse_ray.h"

#include <new>

#include "mouse_pointer.h"

struct MouseRay {
    mlxr::MousePointer pointer;
};

static mlxr::Posef fromC(const MouseRayPose& p) {
    return {{p.q[0], p.q[1], p.q[2], p.q[3]}, {p.p[0], p.p[1], p.p[2]}};
}

MouseRay* mouse_ray_new(void) {
    return new (std::nothrow) MouseRay;
}

void mouse_ray_free(MouseRay* r) {
    delete r;
}

void mouse_ray_recentre(MouseRay* r) {
    if (r) r->pointer.Recentre();
}

int mouse_ray_step(MouseRay* r, const MouseRayIn* in, MouseRayPose* aim, int* took) {
    *took = 0;
    if (!r) return 0;
    mlxr::MousePointer::Input i;
    i.present = in->present != 0;
    i.wake = in->wake != 0;
    i.dx = in->dx;
    i.dy = in->dy;
    i.used = in->used != 0;
    i.held = in->held != 0;
    i.other = in->other != 0;
    for (int h = 0; h < 2; h++) {
        i.controller[h] = in->controller[h] != 0;
        i.controller_aim[h] = fromC(in->controllerAim[h]);
    }
    i.head_valid = in->headValid != 0;
    i.head = fromC(in->head);
    i.idle_ns = in->idleNs;
    i.now = in->nowNs;
    const mlxr::MousePointer::Result out = r->pointer.Update(i);
    if (!out.active) return 0;
    *took = out.took ? 1 : 0;
    *aim = {{out.aim.orientation.x, out.aim.orientation.y, out.aim.orientation.z, out.aim.orientation.w},
            {out.aim.position.x, out.aim.position.y, out.aim.position.z}};
    return 1;
}
