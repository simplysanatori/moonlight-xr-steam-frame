// Moonlight XR Native (1.4.0, lane flat-click): Flat's click assist (flat_click.h). GPLv3.
#include "flat_click.h"

#include <math.h>
#include <string.h>

void flatclick_defaults(FlatClickParams* p) {
    p->doubleMs = FLATCLICK_DOUBLE_MS;
    p->snapPermille = FLATCLICK_SNAP_PERMILLE;
    p->holdMs = FLATCLICK_HOLD_MS;
    p->deadPermille = FLATCLICK_DEAD_PERMILLE;
    p->latePermille = FLATCLICK_LATE_PERMILLE;
}

void flatclick_reset(FlatClick* c) {
    FlatClickParams p = c->p;
    memset(c, 0, sizeof(*c));
    if (p.doubleMs <= 0 && p.snapPermille <= 0 && p.holdMs <= 0 && p.deadPermille <= 0 && p.latePermille <= 0)
        flatclick_defaults(&p);
    c->p = p;
    c->curX = c->curY = c->relX = c->relY = c->lastX = c->lastY = c->downX = c->downY = -1;
}

const char* flatclick_why(int why) {
    switch (why) {
    case FLATCLICK_WHY_SNAPPED: return "snapped";
    case FLATCLICK_WHY_FIRST: return "no press of that button before it";
    case FLATCLICK_WHY_SLOW: return "too long after the last press";
    case FLATCLICK_WHY_DRAGGED: return "the last press was a drag";
    case FLATCLICK_WHY_FAR: return "too far from the last press";
    default: return "?";
    }
}

static int zoneOf(int winW, int permille) {
    int z = winW > 0 ? winW * permille / 1000 : 0;
    return z < FLATCLICK_MIN_PX ? FLATCLICK_MIN_PX : z;
}

static int distOf(int x0, int y0, int x1, int y1) {
    double dx = x1 - x0, dy = y1 - y0;
    return (int)(sqrt(dx * dx + dy * dy) + 0.5);
}

int flatclick_step(FlatClick* c, int64_t nowMs, int winW, int x, int y, const int down[4], const int up[4], int* ox,
                   int* oy) {
    int r = 0;
    if (x >= 0 && y >= 0) {
        c->curX = x;
        c->curY = y;
    }
    // A released press's place kept long enough
    if (c->pinned && !(c->held & (1u << c->pinButton)) && nowMs >= c->pinUntilMs) c->pinned = 0;
    for (int b = 1; b <= 3; b++) {
        if (!down[b]) continue;
        c->held |= 1u << b;
        r |= FLATCLICK_PRESS;
        c->presses++;
        FlatClickPress* lp = &c->last;
        memset(lp, 0, sizeof(*lp));
        lp->sinceMs = c->lastButton ? nowMs - c->lastDownMs : -1;
        lp->toPress = lp->toRelease = -1;
        if (c->curX < 0) {
            // no place known yet: nothing to keep
            lp->why = FLATCLICK_WHY_FIRST;
            c->lastButton = 0;
            continue;
        }
        int px = c->curX, py = c->curY;
        if (c->lastButton == b && c->lastX >= 0) lp->toPress = distOf(c->lastX, c->lastY, px, py);
        if (c->lastButton == b && c->relX >= 0) lp->toRelease = distOf(c->relX, c->relY, px, py);
        int snapR = zoneOf(winW, c->p.snapPermille);
        if (c->lastButton != b || c->lastX < 0) lp->why = FLATCLICK_WHY_FIRST;
        else if (nowMs - c->lastDownMs > c->p.doubleMs) lp->why = FLATCLICK_WHY_SLOW;
        else if (!c->lastClick) lp->why = FLATCLICK_WHY_DRAGGED;
        else if (lp->toPress > snapR && (lp->toRelease < 0 || lp->toRelease > snapR)) lp->why = FLATCLICK_WHY_FAR;
        else lp->why = FLATCLICK_WHY_SNAPPED;
        int snap = lp->why == FLATCLICK_WHY_SNAPPED;
        if (snap) {
            c->snaps++;
            px = c->lastX;
            py = c->lastY;
            r |= FLATCLICK_SNAPPED;
        }
        c->downX = c->curX;
        c->downY = c->curY;
        c->pinned = 1;
        c->pinX = px;
        c->pinY = py;
        c->pinButton = b;
        c->pinSnap = snap;
        c->pinDownMs = nowMs;
        c->pinUntilMs = 0;
        c->anchored = 0;
        c->lastButton = b;
        c->lastX = px;
        c->lastY = py;
        c->relX = c->relY = -1;
        c->lastDownMs = nowMs;
        c->lastClick = 0;
        c->pressDragged = 0;
        c->travel = 0;
    }
    // Held: how far the laser went from its place at the press (a snapped press's pin is elsewhere); past the zone it is a drag, and the pointer follows it from now on
    if (c->lastButton && (c->held & (1u << c->lastButton)) && x >= 0 && y >= 0 && c->downX >= 0) {
        int d = distOf(c->downX, c->downY, x, y);
        if (d > c->travel) c->travel = d;
    }
    if (c->pinned && (c->held & (1u << c->pinButton)) && x >= 0 && y >= 0) {
        int drag;
        if (nowMs - c->pinDownMs < c->p.holdMs) {
            drag = distOf(c->downX, c->downY, x, y) > zoneOf(winW, c->p.deadPermille);
        }
        else {
            // held still past hold ms (a slow click): the laser's place then is where it rests
            if (!c->anchored) {
                c->anchored = 1;
                c->anchorX = x;
                c->anchorY = y;
            }
            drag = distOf(c->anchorX, c->anchorY, x, y) > zoneOf(winW, c->p.latePermille);
        }
        if (drag) {
            c->pinned = 0;
            c->pressDragged = 1;
            r |= FLATCLICK_DRAG;
        }
    }
    int pinOut = c->pinned, pinOutX = c->pinX, pinOutY = c->pinY;
    for (int b = 1; b <= 3; b++) {
        if (!up[b]) continue;
        c->held &= ~(1u << b);
        if (c->lastButton == b) {
            c->lastClick = !c->pressDragged;
            c->relX = c->curX;
            c->relY = c->curY;
            c->last.heldMs = nowMs - c->lastDownMs;
            c->last.travel = c->travel;
            c->last.dragged = c->pressDragged;
            r |= FLATCLICK_RELEASE;
        }
        // The release goes out at the press's place; a snapped one's place is kept a moment after it
        if (c->pinned && c->pinButton == b) c->pinUntilMs = nowMs + (c->pinSnap ? FLATCLICK_AFTER_MS : 0);
    }
    if (pinOut && (x >= 0 || (r & FLATCLICK_SNAPPED))) {
        *ox = pinOutX;
        *oy = pinOutY;
    }
    else {
        *ox = x;
        *oy = y;
    }
    return r;
}
