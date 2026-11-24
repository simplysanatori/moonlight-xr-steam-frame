// Native (lane laser-mouse): a physical mouse's free pointer, see xr_mouse.h. GPLv3.
#include <string.h>

#include "xr_renderer.h"
#include "xr_native.h"

#include "Limelight.h"

static MouseRayPose toRay(XrPosef p) {
    MouseRayPose r = { { p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w },
                       { p.position.x, p.position.y, p.position.z } };
    return r;
}

static void noHold(XrMouse* m) {
    m->uiDown = 0;
    m->pcDown = 0;
    m->outButton = 0;
    m->outWheel = m->outHwheel = 0;
}

// The hold that switches modes, as the dwell's circle; dropped, it fades as that does
static void ringStep(XrMouse* m, int64_t now) {
    float f = evmouse_switch_fraction();
    if (f < 0.0f && m->ring >= 0.0f && m->in.epoch == m->epoch) {
        m->ringWas = m->ring;
        m->fadeNs = now;
    }
    if (f >= 0.0f || m->in.epoch != m->epoch) {
        m->fadeNs = 0;
    }
    m->ring = f;
    m->nowNs = now;
}

int xrMouseRingFrame(const XrCtx* ctx) {
    const XrMouse* m = &ctx->mouse;
    if (m->ring >= 0.0f) {
        return radialRingFrame(m->ring);
    }
    int64_t faded = m->nowNs - m->fadeNs;
    return m->fadeNs != 0 && faded < RADIAL_RING_FADE_NS ? radialFadeFrame(m->ringWas, faded) : -1;
}

int xrMouseStep(XrCtx* ctx, const XrMouseIn* in, XrPosef* aim) {
    XrMouse* m = &ctx->mouse;
    evmouse_free_take(&m->in);
    ringStep(m, in->now);
    if (m->in.epoch != m->epoch) {
        m->epoch = m->in.epoch;
        noHold(m);
    }
    if (m->in.free && m->ray == NULL) {
        m->ray = mouse_ray_new();
    }
    if (m->toHead != in->toHead) {
        m->toHead = in->toHead;
        mouse_ray_recentre(m->ray);
    }
    MouseRayIn r;
    memset(&r, 0, sizeof(r));
    r.present = m->in.free && m->in.active && m->in.mice > 0;
    r.wake = m->in.free && !m->wasFree;
    m->wasFree = m->in.free;
    r.dx = (float)m->in.dx;
    r.dy = (float)m->in.dy;
    r.used = (m->in.hasButton && m->in.down) || m->in.wheel != 0 || m->in.hwheel != 0;
    r.held = m->uiDown || m->pcDown != 0;
    if (r.used || r.held || m->in.hasButton || m->in.dx != 0 || m->in.dy != 0) {
        m->usedNs = in->now;
    }
    r.other = in->other;
    for (int h = 0; h < HAND_COUNT; h++) {
        r.controller[h] = in->controller[h];
        r.controllerAim[h] = toRay(in->controllerAim[h]);
    }
    r.headValid = in->headValid;
    r.head = toRay(in->head);
    r.idleNs = in->headPoints ? MOUSE_IDLE_HEAD_NS : MOUSE_IDLE_NS;
    r.nowNs = in->now;
    MouseRayPose a;
    int was = m->points;
    m->points = mouse_ray_step(m->ray, &r, &a, &m->took);
    if (m->points) {
        aim->orientation = (XrQuaternionf){ a.q[0], a.q[1], a.q[2], a.q[3] };
        aim->position = (XrVector3f){ a.p[0], a.p[1], a.p[2] };
    }
    if (m->points != was) {
        LOGI("mouse: the free pointer %s", m->points ? "points" : "rests");
        if (!was) {
            m->distance = MOUSE_FREE_DISTANCE_M;
        }
    }
    evmouse_free_points(m->points);
    return m->points;
}

void xrMouseRoute(XrCtx* ctx, int toPc, int leftOurs) {
    XrMouse* m = &ctx->mouse;
    const EvMouseFree* in = &m->in;
    int edge = 0;
    m->outButton = 0;
    m->outWheel = m->outHwheel = 0;
    if (in->hasButton && in->down) {
        // What woke the pointer lands on nothing: there was no dot to aim it with
        if (m->points && !m->took) {
            if (toPc && !(leftOurs && in->button == BUTTON_LEFT)) {
                m->pcDown |= 1u << in->button;
                m->outButton = in->button;
                m->outDown = 1;
            }
            else if (in->button == BUTTON_LEFT) {
                m->uiDown = 1;
                edge = 1;
            }
        }
    }
    else if (in->hasButton) {
        if (m->pcDown & (1u << in->button)) {
            m->pcDown &= ~(1u << in->button);
            m->outButton = in->button;
            m->outDown = 0;
        }
        else if (in->button == BUTTON_LEFT) {
            m->uiDown = 0;
        }
    }
    if (m->points && !m->took && toPc) {
        m->outWheel = in->wheel;
        m->outHwheel = in->hwheel;
    }
    // Off the picture the wheels are nobody's: nothing of ours scrolls
    ctx->triggerDown[SRC_MOUSE] = m->uiDown && m->points;
    ctx->triggerEdge[SRC_MOUSE] = edge;
}

void xrMouseFlush(XrCtx* ctx) {
    XrMouse* m = &ctx->mouse;
    if (m->outButton != 0) {
        evmouse_free_button(m->outButton, m->outDown);
    }
    if (m->outWheel != 0 || m->outHwheel != 0) {
        evmouse_free_scroll(m->outWheel, m->outHwheel);
    }
    m->outButton = 0;
    m->outWheel = m->outHwheel = 0;
}

void xrMouseOff(XrCtx* ctx) {
    XrMouse* m = &ctx->mouse;
    evmouse_free_drop();
    evmouse_free_points(0);
    noHold(m);
    m->points = 0;
    m->took = 0;
    m->ring = -1.0f;
    m->fadeNs = 0;
    ctx->triggerDown[SRC_MOUSE] = 0;
    ctx->triggerEdge[SRC_MOUSE] = 0;
}

void xrMouseDestroy(XrCtx* ctx) {
    xrMouseOff(ctx);
    mouse_ray_free(ctx->mouse.ray);
    ctx->mouse.ray = NULL;
}
