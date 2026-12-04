// Moonlight XR Native (1.4.0, lane flat-laser): the window's laser rules (flat_laser.h). GPLv3.
#include "flat_laser.h"

#include <math.h>
#include <string.h>

static int clampi(int a, int lo, int hi) { return a < lo ? lo : a > hi ? hi : a; }

int flatlaser_uv_to_window(float u, float v, int vDown, float panelW, float panelH, int winW, int winH, int* x,
                           int* y) {
    if (winW <= 0 || winH <= 0 || !isfinite(u) || !isfinite(v)) return 0;
    if (panelW <= 0 || panelH <= 0) {
        panelW = (float)winW;
        panelH = (float)winH;
    }
    // From the top left, as the window counts
    double fx = u, fy = vDown ? v : 1.0 - v;
    double px, py;
    double pa = (double)panelW / panelH, wa = (double)winW / winH;
    if (pa > wa * 0.99 && pa < wa * 1.01) {
        // The panel is the window (gamescope's own size for it, or a scaled one)
        px = fx * winW;
        py = fy * winH;
    }
    else if (panelW >= winW && panelH >= winH) {
        // The window centred on a larger panel
        px = fx * panelW - (panelW - winW) / 2.0;
        py = fy * panelH - (panelH - winH) / 2.0;
    }
    else {
        return 0;
    }
    int ix = (int)floor(px), iy = (int)floor(py);
    int inside = ix >= 0 && iy >= 0 && ix < winW && iy < winH;
    *x = clampi(ix, 0, winW - 1);
    *y = clampi(iy, 0, winH - 1);
    return inside ? 1 : 2;
}

void flatlaser_pick_reset(FlatLaserPick* p) {
    memset(p, 0, sizeof(*p));
    p->last = -1;
}

int flatlaser_pick(FlatLaserPick* p, const FlatLaserRay* rays, int n, uint32_t primary, int64_t nowMs) {
    for (int i = 0; i < n; i++) {
        const FlatLaserRay* r = &rays[i];
        if (r->device >= FLATLASER_DEVICES) continue;
        uint32_t d = r->device;
        if (r->hit) {
            // Came onto the panel, or moved on it
            if (!p->hit[d] || fabsf(r->u - p->u[d]) > FLATLASER_MOVE_UV || fabsf(r->v - p->v[d]) > FLATLASER_MOVE_UV) {
                p->activeMs[d] = nowMs;
                p->u[d] = r->u;
                p->v[d] = r->v;
            }
        }
        if (r->trigger && !p->trig[d]) p->activeMs[d] = nowMs;
        p->hit[d] = (uint8_t)(r->hit != 0);
        p->trig[d] = (uint8_t)(r->trigger != 0);
    }
    int best = -1;
    for (int i = 0; i < n; i++) {
        const FlatLaserRay* r = &rays[i];
        if (!r->hit || r->device >= FLATLASER_DEVICES) continue;
        if (r->device == primary) {
            best = i;
            break;
        }
        if (best < 0) {
            best = i;
            continue;
        }
        int64_t a = p->activeMs[r->device], b = p->activeMs[rays[best].device];
        if (a > b || (a == b && (int64_t)r->device == p->last)) best = i;
    }
    p->last = best >= 0 ? (int64_t)rays[best].device : -1;
    return best;
}

int flatlaser_follow(FlatLaserFollow* f, int activity, int held, int edge, int64_t nowMs) {
    if (activity) {
        f->on = 1;
        f->lastActivityMs = nowMs;
    }
    if (!f->on) return 0;
    if (held || activity) return 1;
    int64_t quiet = nowMs - f->lastActivityMs;
    if (quiet <= FLATLASER_FOLLOW_MS || (edge && quiet <= FLATLASER_EDGE_MS)) return 1;
    f->on = 0;
    return 0;
}

void flatlaser_follow_result(FlatLaserFollow* f, int hit, int held) {
    if (!hit && !held) f->on = 0;
}

int flatlaser_check_add(FlatLaserCheck* c, int x, int y, int yFlipped, int gx, int gy, int tol) {
    if (c->state != FLATLASER_CHECKING) return -1;
    int xOk = x - gx <= tol && gx - x <= tol;
    c->n++;
    if (xOk && y - gy <= tol && gy - y <= tol) c->agree++;
    if (xOk && yFlipped - gy <= tol && gy - yFlipped <= tol) c->agreeFlipped++;
    if (c->n < FLATLASER_CHECK_SAMPLES) return -1;
    if (c->agree * 2 >= c->n) c->state = FLATLASER_CONFIRMED;
    else if (c->agreeFlipped * 2 >= c->n) c->state = FLATLASER_FLIPPED;
    else c->state = FLATLASER_DISAGREES;
    return c->state;
}
