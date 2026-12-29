// Native (lane onehand-160): [vr] point_hand's rule (xr_onehand.h) and [onehand] in bindings.ini
// (xr_bind.h). GPLv3.
#include <string.h>

#include "check.h"
#include "xr_bind.h"
#include "xr_onehand.h"

static OneHandGate gate(int setting) {
    OneHandGate g = { .setting = setting, .apply = 1, .there = { 1, 1 }, .dt = 1.0f };
    return g;
}

static void rule(void) {
    OneHand s = { 0 };
    OneHandGate g = gate(POINT_HAND_EITHER);
    OneHandOut o = oneHandStep(&s, &g);
    CHECK(o.keys == -1 && o.off == -1 && !o.woke);
    g = gate(POINT_HAND_RIGHT);
    o = oneHandStep(&s, &g);
    CHECK(o.keys == 0 && o.off == 0);
    g.setting = POINT_HAND_LEFT;
    o = oneHandStep(&s, &g);
    CHECK(o.keys == 1 && o.off == 1);
    // a panel up: both point
    g.apply = 0;
    o = oneHandStep(&s, &g);
    CHECK(o.keys == -1 && o.off == -1);
    // either controller gone
    for (int h = 0; h < 2; h++) {
        g = gate(POINT_HAND_RIGHT);
        g.there[h] = 0;
        o = oneHandStep(&s, &g);
        CHECK(o.keys == -1 && o.off == -1);
    }
    // lying there: keys until the other's trigger is pulled, and never by itself
    memset(&s, 0, sizeof(s));
    g = gate(POINT_HAND_RIGHT);
    for (int i = 0; i < 60; i++) {
        o = oneHandStep(&s, &g);
        CHECK(o.keys == 0);
    }
    g.press = 1;
    o = oneHandStep(&s, &g);
    CHECK(o.woke && o.keys == -1 && o.off == 1);
    g.press = 0;
    o = oneHandStep(&s, &g);
    CHECK(!o.woke && o.keys == -1 && o.off == 1);
    g.moved = 1;
    o = oneHandStep(&s, &g);
    CHECK(o.keys == 0 && o.off == 0);
    // taken, a gap in its tracking is not its being touched; the other one gone starts again
    g.moved = 0;
    for (int i = 0; i < 11; i++) oneHandStep(&s, &g);
    g.press = 1;
    o = oneHandStep(&s, &g);
    CHECK(o.woke && o.off == 1);
    g.press = 0;
    g.there[1] = 0;
    o = oneHandStep(&s, &g);
    CHECK(o.keys == -1 && o.off == -1);
    g.there[1] = 1;
    o = oneHandStep(&s, &g);
    CHECK(o.keys == -1 && o.off == 1);
    g.there[0] = 0;
    o = oneHandStep(&s, &g);
    CHECK(o.keys == -1 && o.off == -1);
    g.there[0] = 1;
    o = oneHandStep(&s, &g);
    CHECK(o.keys == 0 && o.off == 0);
    // a button it holds on the PC is let go of before the ray goes back, whatever the pointing one does
    for (int how = 0; how < 2; how++) {
        memset(&s, 0, sizeof(s));
        g = gate(POINT_HAND_RIGHT);
        g.hold = 1;
        g.moved = how == 0;
        g.there[1] = how == 0;
        o = oneHandStep(&s, &g);
        CHECK(o.keys == -1 && o.off == 1);
        g.hold = 0;
        g.moved = 1;
        g.there[1] = 1;
        o = oneHandStep(&s, &g);
        CHECK(o.keys == 0 && o.off == 0);
    }
    g = gate(POINT_HAND_RIGHT);
    // a pull before it has lain there is a key like any other
    g.moved = 0;
    g.press = 1;
    g.dt = 0.5f;
    o = oneHandStep(&s, &g);
    CHECK(!o.woke && o.keys == 0);
}

static int is(const XrBindTable* t, int src, const char* want) {
    char text[64];
    xrBindActionFormat(&t->single[src], text, sizeof(text));
    return strcmp(text, want) == 0;
}

static XrBindTable tableFor(const XrBindSet* set, const char* app, int keysLeft) {
    XrBindTable p, o, t;
    xrBindResolve(set, XR_BIND_MODE_POINTER, app, &p);
    xrBindResolve(set, XR_BIND_MODE_ONEHAND, app, &o);
    xrBindOneHandTable(&p, &o, keysLeft, &t);
    return t;
}

static void bindings(void) {
    // the defaults: the pointing hand's are pointer mode's
    XrBindTable t = tableFor(NULL, NULL, 1);
    CHECK(t.mode == XR_BIND_MODE_POINTER);
    CHECK(is(&t, XR_BIND_SRC_LEFT_STICK, "stick:wasd") && is(&t, XR_BIND_SRC_LEFT_TRIGGER, "mouse:right"));
    CHECK(is(&t, XR_BIND_SRC_LEFT_GRIP, "key:space") && is(&t, XR_BIND_SRC_LEFT_DPAD_UP, "key:1"));
    CHECK(is(&t, XR_BIND_SRC_RIGHT_TRIGGER, "mouse:left") && is(&t, XR_BIND_SRC_RIGHT_STICK, "stick:scroll"));
    CHECK(is(&t, XR_BIND_SRC_RIGHT_MENU, "app:cog") && is(&t, XR_BIND_SRC_RIGHT_Y, "app:keyboard"));
    t = tableFor(NULL, NULL, 0);
    CHECK(is(&t, XR_BIND_SRC_RIGHT_STICK, "stick:wasd") && is(&t, XR_BIND_SRC_RIGHT_TRIGGER, "mouse:right"));
    CHECK(is(&t, XR_BIND_SRC_RIGHT_Y, "key:1") && is(&t, XR_BIND_SRC_RIGHT_B, "key:2"));
    CHECK(is(&t, XR_BIND_SRC_RIGHT_MENU, "app:cog"));
    CHECK(is(&t, XR_BIND_SRC_LEFT_TRIGGER, "mouse:left") && is(&t, XR_BIND_SRC_LEFT_STICK, "stick:scroll"));

    static XrBindSet set;
    static XrBindErrors errs;
    static const char text[] =
        "[pointer]\n"
        "left.trigger = key:F\n"
        "left.bumper = key:G\n"
        "left.view+right.menu = key:H\n"
        "[onehand]\n"
        "left.bumper = key:I\n"
        "left.stick_up = key:up\n"
        "[app \"Game\"]\n"
        "pointer.left.bumper = key:J\n"
        "onehand.left.trigger = key:K\n";
    CHECK(xrBindParse(&set, text, &errs) == 0);
    // [pointer] over the other controller's defaults, [onehand] over [pointer]
    t = tableFor(&set, NULL, 1);
    CHECK(is(&t, XR_BIND_SRC_LEFT_TRIGGER, "key:F") && t.from[XR_BIND_SRC_LEFT_TRIGGER] == XR_BIND_FROM_MODE);
    CHECK(is(&t, XR_BIND_SRC_LEFT_BUMPER, "key:I") && is(&t, XR_BIND_SRC_LEFT_STICK_UP, "key:up"));
    CHECK(t.chordCount == 1);
    // and the app's lines over both
    t = tableFor(&set, "Game", 1);
    CHECK(is(&t, XR_BIND_SRC_LEFT_BUMPER, "key:J") && is(&t, XR_BIND_SRC_LEFT_TRIGGER, "key:K"));
    // [onehand] is nothing to Either
    xrBindResolve(&set, XR_BIND_MODE_POINTER, "Game", &t);
    CHECK(is(&t, XR_BIND_SRC_LEFT_TRIGGER, "key:F") && is(&t, XR_BIND_SRC_LEFT_STICK_UP, "none"));
    // the pointing hand keeps [pointer]'s
    t = tableFor(&set, NULL, 0);
    CHECK(is(&t, XR_BIND_SRC_LEFT_BUMPER, "key:G"));
    // pointer mode's reserved chords are [onehand]'s too, and there is no pad
    CHECK(xrBindParse(&set, "[onehand]\nleft.grip+right.a = key:A\n", &errs) == 1);
    CHECK(xrBindParse(&set, "[onehand]\nleft.trigger = pad:a\n", &errs) == 1);
}

int main(void) {
    rule();
    bindings();
    return checksDone("xrcore onehand");
}
