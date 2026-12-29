// [vr] point_hand frame to frame. See xr_onehand.h. GPLv3.
#include "xr_onehand.h"

OneHandOut oneHandStep(OneHand* s, const OneHandGate* g) {
    OneHandOut out = { -1, -1, 0 };
    if (g->setting != POINT_HAND_RIGHT && g->setting != POINT_HAND_LEFT) {
        s->restSec = 0.0f;
        s->taken = 0;
        return out;
    }
    int point = g->setting == POINT_HAND_RIGHT ? 1 : 0;
    int other = 1 - point;
    // Off, asleep or lost: the other one points, as with Either. A gap in the pointing one's tracking is not
    // its being picked up, so a ray taken from it stays taken
    if (!g->there[other]) {
        s->restSec = 0.0f;
        s->taken = 0;
        return out;
    }
    if (g->apply && g->hold) {
        out.off = point;
        return out;
    }
    if (!g->there[point]) {
        return out;
    }
    if (g->moved) {
        s->restSec = 0.0f;
        s->taken = 0;
    }
    else if (s->restSec < ONE_HAND_REST_SEC) {
        s->restSec += g->dt;
    }
    if (!g->apply) {
        return out;
    }
    if (!s->taken && g->press && s->restSec >= ONE_HAND_REST_SEC) {
        s->taken = 1;
        out.woke = 1;
    }
    if (s->taken) {
        out.off = point;
    }
    else {
        out.keys = other;
        out.off = other;
    }
    return out;
}
