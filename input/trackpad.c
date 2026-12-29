// A gamepad's touchpad as the PC's mouse, see trackpad.h. GPLv3.
#include "trackpad.h"

#include <math.h>
#include <string.h>

static void button(const PadMouseSink* s, int b, int down) {
    if (s && s->button) s->button(s->user, b, down);
}

static void endTap(Trackpad* t, const PadMouseSink* sink) {
    if (t->tapButton) button(sink, t->tapButton, 0);
    t->tapButton = 0;
    t->drag = 0;
}

static void startTap(Trackpad* t, int b, int64_t nowNs, const PadMouseSink* sink) {
    button(sink, b, 1);
    t->tapButton = b;
    t->tapUpNs = nowNs + (b == PADMOUSE_BTN_LEFT ? TRACKPAD_DRAG_NS : TRACKPAD_PRESS_NS);
}

static void endClick(Trackpad* t, const PadMouseSink* sink) {
    if (t->clickButton) button(sink, t->clickButton, 0);
    t->clickButton = 0;
}

void trackpadTick(Trackpad* t, int64_t nowNs, const PadMouseSink* sink) {
    if (t->tapButton && !t->drag && nowNs >= t->tapUpNs) endTap(t, sink);
}

int trackpadWantsTick(const Trackpad* t) { return t->tapButton || t->clickButton; }

static void middle(const Trackpad* t, float* x, float* y) {
    float sx = 0, sy = 0;
    for (int i = 0; i < TRACKPAD_FINGERS; i++)
        if (t->finger[i].down) sx += t->finger[i].x, sy += t->finger[i].y;
    *x = t->fingers ? sx / (float)t->fingers : 0;
    *y = t->fingers ? sy / (float)t->fingers : 0;
}

static void restartScroll(Trackpad* t) {
    t->scrolling = 0;
    middle(t, &t->midX, &t->midY);
}

// The whole part of v plus the remainder, which keeps the rest
static int carry(float* rem, float v) {
    v += *rem;
    int whole = (int)v;
    *rem = v - (float)whole;
    return whole;
}

static void scroll(Trackpad* t, const PadMouseSink* sink) {
    float x, y;
    middle(t, &x, &y);
    float dx = x - t->midX, dy = y - t->midY;
    if (!t->scrolling) {
        if (hypotf(dx, dy) <= TRACKPAD_SCROLL_DEAD) return;
        t->scrolling = 1; // from here: the dead zone itself is not scrolled
    } else {
        // What the fingers are on follows them: down scrolls up, left scrolls right
        int v = carry(&t->remScroll, dy * TRACKPAD_WHEEL);
        int h = carry(&t->remHScroll, -dx * TRACKPAD_WHEEL);
        if (t->scrollRev) v = -v, h = -h;
        if (v && sink && sink->scroll) sink->scroll(sink->user, v);
        if (h && sink && sink->hscroll) sink->hscroll(sink->user, h);
    }
    t->midX = x;
    t->midY = y;
}

static void point(Trackpad* t, float dx, float dy, int64_t dtNs, const PadMouseSink* sink) {
    // Events read in one go share a time; a finger held still sends none
    if (dtNs < 4000000LL) dtNs = 4000000LL;
    if (dtNs > 50000000LL) dtNs = 50000000LL;
    float speed = hypotf(dx, dy) / ((float)dtNs / 1e9f);
    float gain = TRACKPAD_GAIN_MIN + TRACKPAD_GAIN_PER_SPEED * speed;
    if (gain > TRACKPAD_GAIN_MAX) gain = TRACKPAD_GAIN_MAX;
    int x = carry(&t->remX, dx * TRACKPAD_PIXELS * gain);
    int y = carry(&t->remY, dy * TRACKPAD_PIXELS * gain);
    if ((x || y) && sink && sink->move) sink->move(sink->user, x, y);
}

static void fingerDown(Trackpad* t, TrackpadFinger* f, float x, float y, int64_t nowNs, const PadMouseSink* sink) {
    if (!t->fingers) {
        t->most = t->moved = t->spoiled = t->multi = 0;
        t->startNs = nowNs;
        t->remX = t->remY = t->remScroll = t->remHScroll = 0;
        if (t->tapButton == PADMOUSE_BTN_LEFT) t->drag = 1; // back in time: the button stays down
        else endTap(t, sink);
    } else if (t->drag && !t->moved) {
        endTap(t, sink); // a second finger before any movement is not a drag
    }
    memset(f, 0, sizeof(*f));
    f->down = 1;
    f->order = ++t->order;
    f->x = f->startX = x;
    f->y = f->startY = y;
    f->startNs = f->lastNs = nowNs;
    t->fingers++;
    if (t->fingers > t->most) t->most = t->fingers;
    if (t->fingers >= 2) {
        t->multi = 1;
        restartScroll(t);
    }
}

static void fingerMove(Trackpad* t, TrackpadFinger* f, float x, float y, int64_t nowNs, const PadMouseSink* sink) {
    float dx = x - f->x, dy = y - f->y;
    int64_t dt = nowNs - f->lastNs;
    f->x = x;
    f->y = y;
    f->lastNs = nowNs;
    if (hypotf(x - f->startX, y - f->startY) > TRACKPAD_SLOP) f->moved = t->moved = 1;
    int held = t->clickButton || t->drag;
    if (!held && t->fingers >= 2) {
        if (t->fingers == 2) scroll(t, sink);
        return;
    }
    if (!held && t->multi) return;
    // With a button held the newest finger points, the others rest
    for (int i = 0; i < TRACKPAD_FINGERS; i++)
        if (t->finger[i].down && t->finger[i].order > f->order) return;
    // Nothing until it is clearly not a tap (or a click's wobble)
    if (!f->moved && nowNs - f->startNs <= TRACKPAD_TAP_NS) return;
    point(t, dx, dy, dt, sink);
}

static void fingerUp(Trackpad* t, TrackpadFinger* f, int cancelled, int64_t nowNs, const PadMouseSink* sink) {
    f->down = 0;
    t->fingers--;
    if (cancelled) t->spoiled = 1;
    if (t->fingers) {
        restartScroll(t);
        return;
    }
    endClick(t, sink);
    int tap = !t->spoiled && !t->moved && nowNs - t->startNs <= TRACKPAD_TAP_NS;
    if (t->drag) {
        endTap(t, sink);
        if (tap && t->most == 1) startTap(t, PADMOUSE_BTN_LEFT, nowNs, sink); // the second of a double click
    } else if (tap) {
        startTap(t, t->most == 1 ? PADMOUSE_BTN_LEFT : t->most == 2 ? PADMOUSE_BTN_RIGHT : PADMOUSE_BTN_MIDDLE,
                 nowNs, sink);
    }
}

void trackpadTouch(Trackpad* t, uint32_t finger, int what, float x, float y, float aspect, int64_t nowNs,
                   const PadMouseSink* sink) {
    if (finger >= TRACKPAD_FINGERS) return;
    TrackpadFinger* f = &t->finger[finger];
    y *= aspect;
    trackpadTick(t, nowNs, sink);
    if (what == TRACKPAD_DOWN && !f->down) fingerDown(t, f, x, y, nowNs, sink);
    else if ((what == TRACKPAD_MOVE || what == TRACKPAD_DOWN) && f->down) fingerMove(t, f, x, y, nowNs, sink);
    else if ((what == TRACKPAD_UP || what == TRACKPAD_CANCEL) && f->down)
        fingerUp(t, f, what == TRACKPAD_CANCEL, nowNs, sink);
}

void trackpadClick(Trackpad* t, int down, int active, int64_t nowNs, const PadMouseSink* sink) {
    down = down != 0;
    if (down == t->clickDown) return;
    t->clickDown = down;
    if (!active) return;
    if (!down) {
        if (!t->clickButton) return;
        endClick(t, sink);
        restartScroll(t);
        return;
    }
    endTap(t, sink);
    t->clickButton = t->fingers >= 2 ? PADMOUSE_BTN_RIGHT : PADMOUSE_BTN_LEFT;
    t->spoiled = 1;
    // Pressing the pad rocks the fingers: each starts over
    for (int i = 0; i < TRACKPAD_FINGERS; i++) {
        TrackpadFinger* f = &t->finger[i];
        f->startX = f->x;
        f->startY = f->y;
        f->startNs = nowNs;
        f->moved = 0;
    }
    button(sink, t->clickButton, 1);
}

void trackpadRelease(Trackpad* t, const PadMouseSink* sink) {
    endTap(t, sink);
    endClick(t, sink);
    int clickDown = t->clickDown;
    memset(t, 0, sizeof(*t));
    t->clickDown = clickDown;
}
