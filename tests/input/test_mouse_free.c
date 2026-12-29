// The mouse's free pointer mode on evmouse's side (mouse_free.h) and the hold that switches modes
// (mouse_switch.h): a fake evdev source (pipes), a recording sink and a clock the test moves. What the
// host sees of the hold, what cancels it and what does not, that nothing is left held at a switch, an
// unplug, a focus loss or lost events, the queue the frame loop takes from, and the parked filter. GPLv3.
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "Limelight.h"
#include "evmouse.h"
#include "mouse_switch.h"

#define MS 1000000LL
static int64_t g_now = 1000 * MS;
static int64_t fakeNow(void) { return g_now; }
static int fakeGrab(int fd, int on) { (void)fd; (void)on; return 0; }

typedef struct { int kind, a, b; } Rec; // 1 move, 2 button, 3 scroll, 4 hscroll, 5 mode
static Rec rec[256];
static int nrec, usedCalls;
static unsigned hostDown; // as the host has it
static int badRelease, badPress;
static void add(int k, int a, int b) { if (nrec < 256) rec[nrec++] = (Rec){k, a, b}; }
static void onMove(int dx, int dy, void* u) { (void)u; add(1, dx, dy); }
static void onButton(int b, int down, void* u) {
    (void)u;
    unsigned bit = 1u << b;
    badPress += down && (hostDown & bit);
    badRelease += !down && !(hostDown & bit);
    hostDown = down ? hostDown | bit : hostDown & ~bit;
    add(2, b, down);
}
static void onScroll(int a, void* u) { (void)u; add(3, a, 0); }
static void onHScroll(int a, void* u) { (void)u; add(4, a, 0); }
static void onUsed(void* u) { (void)u; usedCalls++; }
static void onMode(int f, void* u) { (void)u; add(5, f, 0); }

static int p[2];
static void put(int type, int code, int value) {
    struct input_event e;
    memset(&e, 0, sizeof(e));
    e.type = (unsigned short)type;
    e.code = (unsigned short)code;
    e.value = value;
    CHECK(write(p[1], &e, sizeof(e)) == (ssize_t)sizeof(e));
}
static void pump(void) { while (evmouse_step(0) > 0) {} }
static void key(int code, int down) { put(EV_KEY, code, down); put(EV_SYN, SYN_REPORT, 0); pump(); }
static void move(int dx, int dy) {
    if (dx) put(EV_REL, REL_X, dx);
    if (dy) put(EV_REL, REL_Y, dy);
    put(EV_SYN, SYN_REPORT, 0);
    pump();
}
static void wait(int64_t ms) { g_now += ms * MS; pump(); }
static int isFree(void) { // without taking what waits
    return evmouse_free_button(BUTTON_X2, 1) ? (evmouse_free_button(BUTTON_X2, 0), nrec -= 2, 1) : 0;
}
static void plug(void) {
    CHECK(pipe(p) == 0);
    CHECK(evmouse_add_fd(p[0], "fake mouse", 0) >= 0);
}
static void start(void) {
    static const EvMouseSink sink = {onMove, onButton, onScroll, onHScroll, onUsed, onMode};
    EvMouseCfg cfg = {fakeGrab, 0, fakeNow};
    evmouse_init(&sink, NULL, &cfg);
    hostDown = 0;
    plug();
    evmouse_free_allow(1);
    evmouse_set_active(1);
    pump();
    nrec = 0;
}
static void stop(void) {
    evmouse_set_active(0);
    close(p[1]);
    pump();
    CHECK(hostDown == 0 && evmouse_device_count() == 0);
    evmouse_pin();
}
static void toFree(void) {
    key(BTN_MIDDLE, 1);
    wait(3000);
    key(BTN_MIDDLE, 0);
    CHECK(isFree());
    nrec = 0;
}
static EvMouseFree take(void) { EvMouseFree f; evmouse_free_take(&f); return f; }

// The pure part: thresholds, the ring's wait, one firing a press
static void pure(void) {
    MouseSwitch s;
    mouseSwitchReset(&s);
    mouseSwitchButton(&s, BUTTON_MIDDLE, 1, 0);
    CHECK(mouseSwitchFraction(&s, 499 * MS) < 0.0f);
    CHECK_NEAR(mouseSwitchFraction(&s, 500 * MS), 0.0, 1e-6);
    CHECK_NEAR(mouseSwitchFraction(&s, 1750 * MS), 0.5, 1e-4);
    CHECK_NEAR(mouseSwitchFraction(&s, 2999 * MS), 1.0, 1e-3);
    CHECK(!mouseSwitchDue(&s, 2999 * MS) && mouseSwitchDue(&s, 3000 * MS) && !mouseSwitchDue(&s, 9000 * MS));
    CHECK(mouseSwitchFraction(&s, 9000 * MS) < 0.0f);
    // a hand's jitter: 3 s of 1 and 2 counts to and fro, 500 a second, then a 30 count nudge: still due
    mouseSwitchReset(&s);
    mouseSwitchButton(&s, BUTTON_MIDDLE, 1, 0);
    for (int i = 0; i < 300; i++) mouseSwitchMotion(&s, (i & 1) ? 2 : -2, (i & 2) ? 1 : -1);
    mouseSwitchMotion(&s, 30, -20);
    CHECK(mouseSwitchDue(&s, 3000 * MS));
    // a slow pan, a count at a time: cancelled as it passes the limit, and back again does not undo it
    mouseSwitchReset(&s);
    mouseSwitchButton(&s, BUTTON_MIDDLE, 1, 0);
    for (int i = 0; i < MOUSE_SWITCH_NET; i++) mouseSwitchMotion(&s, 1, 0);
    CHECK(s.counting);
    mouseSwitchMotion(&s, 0, 1);
    CHECK(!s.counting);
    mouseSwitchMotion(&s, -MOUSE_SWITCH_NET, 0);
    CHECK(!mouseSwitchDue(&s, 9000 * MS));
    // a lot of to and fro within the limit is still motion
    mouseSwitchReset(&s);
    mouseSwitchButton(&s, BUTTON_MIDDLE, 1, 0);
    for (int i = 0; i < 40; i++) mouseSwitchMotion(&s, (i & 1) ? 30 : -30, 0);
    CHECK(!s.counting);
    // left + right, however long, is nothing
    mouseSwitchReset(&s);
    mouseSwitchButton(&s, BUTTON_RIGHT, 1, 0);
    mouseSwitchButton(&s, BUTTON_LEFT, 1, 10 * MS);
    CHECK(!mouseSwitchDue(&s, 9000 * MS) && mouseSwitchFraction(&s, 2000 * MS) < 0.0f);
}

static void pinned(void) {
    start();
    // a middle click: at once, with nothing held back
    key(BTN_MIDDLE, 1);
    CHECK(nrec == 1 && rec[0].kind == 2 && rec[0].a == BUTTON_MIDDLE && rec[0].b == 1);
    wait(80);
    key(BTN_MIDDLE, 0);
    CHECK(nrec == 2 && rec[1].b == 0 && evmouse_switch_fraction() < 0.0f);
    // what cancels: motion, the wheel, each other button (before or during), and it stays cancelled
    for (int how = 0; how < 8; how++) {
        static const int OTHER[] = {BTN_LEFT, BTN_RIGHT, BTN_SIDE, BTN_EXTRA};
        if (how >= 4) key(OTHER[how - 4], 1);
        key(BTN_MIDDLE, 1);
        wait(1500);
        CHECK((evmouse_switch_fraction() >= 0.0f) == (how < 4));
        if (how == 0) move(60, 60);
        if (how == 1) { put(EV_REL, REL_WHEEL, 1); move(0, 0); }
        if (how == 2) { put(EV_REL, REL_HWHEEL, 1); move(0, 0); }
        if (how == 3) { key(BTN_LEFT, 1); key(BTN_LEFT, 0); }
        CHECK(evmouse_switch_fraction() < 0.0f);
        wait(9000);
        key(BTN_MIDDLE, 0);
        if (how >= 4) key(OTHER[how - 4], 0);
        CHECK(!isFree() && hostDown == 0);
    }
    // aim and fire
    key(BTN_RIGHT, 1);
    key(BTN_LEFT, 1);
    wait(9000);
    CHECK(hostDown == (1u << BUTTON_LEFT | 1u << BUTTON_RIGHT));
    key(BTN_LEFT, 0);
    key(BTN_RIGHT, 0);
    CHECK(!isFree());
    // the hold, with a hand's jitter: the host has a press, then a release at 3 s, and no more
    nrec = 0;
    key(BTN_MIDDLE, 1);
    wait(1000);
    move(3, -2);
    move(-4, 1);
    wait(1990);
    CHECK(!isFree() && hostDown == 1u << BUTTON_MIDDLE);
    wait(10);
    CHECK(isFree() && hostDown == 0);
    CHECK(nrec == 5 && rec[0].kind == 2 && rec[0].b == 1 && rec[3].kind == 2 && rec[3].a == BUTTON_MIDDLE
          && rec[3].b == 0 && rec[4].kind == 5 && rec[4].a == 1);
    wait(9000); // still held: no second switch
    CHECK(isFree());
    key(BTN_MIDDLE, 0);
    EvMouseFree f = take();
    CHECK(nrec == 5 && f.free && !f.hasButton); // the physical release is nobody's
    stop();
    // not allowed (the pointer is off): no switch, no ring
    start();
    evmouse_free_allow(0);
    key(BTN_MIDDLE, 1);
    wait(2000);
    CHECK(evmouse_switch_fraction() < 0.0f);
    wait(2000);
    key(BTN_MIDDLE, 0);
    CHECK(!isFree() && hostDown == 0);
    stop();
}

// Mouse switching turned off and on, at each of the awkward moments
static void toggled(void) {
    start();
    // mid-hold: the ring goes, that hold does nothing even turned on again before its time, and the
    // middle button stays the host's own
    key(BTN_MIDDLE, 1);
    wait(2000);
    CHECK(evmouse_switch_fraction() > 0.0f);
    evmouse_free_allow(0);
    CHECK(evmouse_switch_fraction() < 0.0f && hostDown == 1u << BUTTON_MIDDLE);
    wait(500);
    evmouse_free_allow(1);
    wait(5000);
    CHECK(!isFree() && evmouse_switch_fraction() < 0.0f && hostDown == 1u << BUTTON_MIDDLE);
    key(BTN_MIDDLE, 0);
    CHECK(nrec == 2 && rec[1].a == BUTTON_MIDDLE && rec[1].b == 0);
    // turned on with the button already held: the next press, not this one
    evmouse_free_allow(0);
    key(BTN_MIDDLE, 1);
    wait(4000);
    evmouse_free_allow(0); // (the frame loop says it every frame)
    evmouse_free_allow(1);
    wait(4000);
    CHECK(!isFree());
    key(BTN_MIDDLE, 0);
    // in free mode, with a button of the host's held and one waiting: pinned at once, nothing held, the
    // physical releases nobody's
    toFree();
    key(BTN_LEFT, 1);
    take();
    evmouse_free_button(BUTTON_LEFT, 1);
    key(BTN_RIGHT, 1);
    nrec = 0;
    evmouse_free_allow(0);
    CHECK(hostDown == 0 && nrec == 1 && rec[0].a == BUTTON_LEFT && rec[0].b == 0);
    EvMouseFree f = take();
    CHECK(!f.free && !f.hasButton);
    key(BTN_LEFT, 0);
    key(BTN_RIGHT, 0);
    CHECK(nrec == 1 && !badRelease);
    key(BTN_LEFT, 1);
    CHECK(nrec == 2 && hostDown == 1u << BUTTON_LEFT); // the host's mouse again, with no delay
    key(BTN_LEFT, 0);
    // on again: pinned still, and the hold works
    evmouse_free_allow(1);
    CHECK(!isFree());
    toFree();
    stop();
}

static void freeMode(void) {
    start();
    toFree();
    // motion and buttons wait, in order, a button a take; nothing goes to the host by itself
    usedCalls = 0;
    move(5, -3);
    key(BTN_LEFT, 1);
    move(7, 0);
    key(BTN_LEFT, 0); // a click within a frame
    move(1, 1);
    put(EV_REL, REL_WHEEL, 1);
    put(EV_REL, REL_HWHEEL, -2);
    move(0, 0);
    CHECK(nrec == 0 && usedCalls == 6);
    EvMouseFree f = take();
    CHECK(f.free && f.active && f.mice == 1);
    CHECK(f.dx == 5 && f.dy == -3 && f.hasButton && f.button == BUTTON_LEFT && f.down);
    CHECK(f.wheel == 120 && f.hwheel == -240);
    f = take();
    CHECK(f.dx == 7 && f.hasButton && !f.down && f.wheel == 0);
    f = take();
    CHECK(f.dx == 1 && f.dy == 1 && !f.hasButton);
    f = take();
    CHECK(f.dx == 0 && f.dy == 0 && !f.hasButton);
    // every button of it can go to the host, and the wheels
    static const int BTNS[] = {BUTTON_LEFT, BUTTON_RIGHT, BUTTON_MIDDLE, BUTTON_X1, BUTTON_X2};
    for (int i = 0; i < 5; i++) {
        CHECK(evmouse_free_button(BTNS[i], 1) && !evmouse_free_button(BTNS[i], 1));
        CHECK(evmouse_free_button(BTNS[i], 0) && !evmouse_free_button(BTNS[i], 0));
    }
    evmouse_free_scroll(40, -30);
    CHECK(nrec == 12 && rec[10].kind == 3 && rec[10].a == 40 && rec[11].kind == 4 && rec[11].a == -30);
    // Native (lane mouse-160): reversed once, not again on the way back to the host
    evmouse_set_reverse_scroll(1);
    put(EV_REL, REL_WHEEL, 1);
    put(EV_SYN, SYN_REPORT, 0);
    pump();
    f = take();
    CHECK(f.wheel == -120);
    evmouse_free_scroll(f.wheel, f.hwheel);
    CHECK(nrec == 13 && rec[12].kind == 3 && rec[12].a == -120);
    evmouse_set_reverse_scroll(0);
    // the hold back, over the picture: the host has the press and gets the release
    nrec = 0;
    key(BTN_MIDDLE, 1);
    f = take();
    CHECK(f.hasButton && f.down && evmouse_free_button(BUTTON_MIDDLE, 1));
    unsigned epoch = f.epoch;
    wait(3000);
    CHECK(!isFree() && hostDown == 0 && nrec == 3 && rec[1].a == BUTTON_MIDDLE && rec[1].b == 0 && rec[2].kind == 5
          && rec[2].a == 0);
    f = take();
    CHECK(!f.free && f.epoch != epoch && !f.hasButton);
    CHECK(!evmouse_free_button(BUTTON_LEFT, 1)); // a frame late: refused
    key(BTN_MIDDLE, 0);
    CHECK(nrec == 3);
    // over a panel: the press went nowhere, so the host hears nothing at all
    toFree();
    key(BTN_MIDDLE, 1);
    take();
    wait(3000);
    key(BTN_MIDDLE, 0);
    CHECK(!isFree() && nrec == 1 && rec[0].kind == 5);
    nrec = 0;
    key(BTN_LEFT, 1); // pinned again: straight to the host
    key(BTN_LEFT, 0);
    CHECK(nrec == 2 && rec[0].a == BUTTON_LEFT);
    stop();
}

// Native (lane mouse-160): [vr] swap_mouse_buttons
static void swapped(void) {
    // pinned: the two are each other, the rest are themselves
    start();
    evmouse_set_swap_buttons(1);
    key(BTN_LEFT, 1);
    CHECK(hostDown == 1u << BUTTON_RIGHT);
    key(BTN_RIGHT, 1);
    CHECK(hostDown == (1u << BUTTON_RIGHT | 1u << BUTTON_LEFT));
    key(BTN_LEFT, 0);
    CHECK(hostDown == 1u << BUTTON_LEFT);
    key(BTN_RIGHT, 0);
    key(BTN_SIDE, 1);
    CHECK(hostDown == 1u << BUTTON_X1);
    key(BTN_SIDE, 0);
    // held while it is turned off, and on again: up as it went down
    key(BTN_LEFT, 1);
    evmouse_set_swap_buttons(0);
    CHECK(hostDown == 1u << BUTTON_RIGHT);
    key(BTN_LEFT, 0);
    CHECK(hostDown == 0 && !badRelease);
    key(BTN_LEFT, 1);
    CHECK(hostDown == 1u << BUTTON_LEFT);
    evmouse_set_swap_buttons(1);
    key(BTN_LEFT, 0);
    CHECK(hostDown == 0 && !badRelease);
    // let go of by a focus loss: the late release says nothing, and the next press is swapped
    key(BTN_RIGHT, 1);
    CHECK(hostDown == 1u << BUTTON_LEFT);
    evmouse_set_active(0);
    CHECK(hostDown == 0);
    pump();
    evmouse_set_swap_buttons(0);
    evmouse_set_active(1);
    int before = nrec;
    key(BTN_RIGHT, 0);
    CHECK(nrec == before && !badRelease);
    // free: the headset's own click is the physical right button too
    toFree();
    evmouse_set_swap_buttons(1);
    key(BTN_RIGHT, 1);
    EvMouseFree f = take();
    CHECK(f.hasButton && f.button == BUTTON_LEFT && f.down);
    evmouse_set_swap_buttons(0);
    key(BTN_RIGHT, 0);
    f = take();
    CHECK(f.hasButton && f.button == BUTTON_LEFT && !f.down);
    stop();
}

// Nothing is left held, whatever ends a mode
static void letGo(void) {
    for (int mode = 0; mode < 2; mode++) {
        // the focus goes: released in the call itself
        start();
        if (mode) toFree();
        key(BTN_SIDE, 1);
        if (mode) { take(); evmouse_free_button(BUTTON_X1, 1); }
        CHECK(hostDown == 1u << BUTTON_X1);
        unsigned epoch = take().epoch;
        move(4, 4);
        evmouse_set_active(0);
        CHECK(hostDown == 0);
        EvMouseFree f = take();
        CHECK(f.epoch != epoch && f.dx == 0 && !f.active && !evmouse_free_button(BUTTON_X1, 1));
        pump();
        evmouse_set_active(1);
        CHECK(isFree() == mode); // the mode outlives a focus loss
        key(BTN_SIDE, 0);
        f = take();
        CHECK(hostDown == 0 && !badRelease);
        stop();
        // unplugged with a button down, half way through a hold
        start();
        if (mode) toFree();
        key(BTN_LEFT, 1);
        if (mode) { take(); evmouse_free_button(BUTTON_LEFT, 1); }
        CHECK(hostDown != 0);
        close(p[1]);
        pump();
        if (mode) {
            f = take();
            CHECK(f.mice == 0 && f.hasButton && !f.down && f.button == BUTTON_LEFT);
            evmouse_free_button(f.button, 0);
        }
        CHECK(hostDown == 0 && evmouse_device_count() == 0);
        plug();
        pump();
        key(BTN_MIDDLE, 1);
        wait(2000);
        close(p[1]);
        pump();
        wait(5000);
        CHECK(isFree() == mode);
        while (take().hasButton) {}
        plug();
        stop();
        // events lost: a button whose release may be among them is let go
        start();
        if (mode) toFree();
        key(BTN_RIGHT, 1);
        if (mode) { take(); evmouse_free_button(BUTTON_RIGHT, 1); }
        put(EV_SYN, SYN_DROPPED, 0);
        put(EV_SYN, SYN_REPORT, 0);
        pump();
        if (mode) { f = take(); evmouse_free_button(f.button, f.down); }
        CHECK(hostDown == 0);
        key(BTN_RIGHT, 0);
        stop();
    }
    // a new stream: pinned, and what free mode had down is up
    start();
    toFree();
    evmouse_free_button(BUTTON_LEFT, 1);
    evmouse_pin();
    CHECK(hostDown == 0 && !isFree());
    stop();
    // the frame loop stops reading: what it would have let go of is let go
    start();
    toFree();
    evmouse_free_button(BUTTON_LEFT, 1);
    for (int i = 0; i < 40; i++) key(BTN_RIGHT, !(i & 1));
    CHECK(hostDown == 0);
    evmouse_free_button(BUTTON_LEFT, 1);
    evmouse_free_drop();
    CHECK(hostDown == 0 && !take().hasButton);
    stop();
    CHECK(badPress == 0 && badRelease == 0);
}

// The free pointer's own positions are never parked by the mouse's use; pinned again, the controller's are
static void filter(void) {
    start();
    evmouse_filter_config(1, 1000, 0.03f);
    evmouse_filter_reset();
    evmouse_note_use_at(20000 * MS);
    CHECK(evmouse_abs_filter(100, 100, 1920, 1080, 20010 * MS) == 1);
    evmouse_free_points(1);
    CHECK(evmouse_abs_filter(101, 100, 1920, 1080, 20020 * MS) == 0 && !evmouse_filter_parked());
    evmouse_free_points(0);
    CHECK(evmouse_abs_filter(900, 100, 1920, 1080, 20030 * MS) == 0); // a controller after it, at once
    evmouse_note_use_at(30000 * MS);
    CHECK(evmouse_abs_filter(100, 100, 1920, 1080, 30010 * MS) == 1);
    stop();
}

// Native (for the flat window): evmouse_is_free says the mode, and evmouse_pin_hold pins the mouse at once
// and keeps it pinned through the frame loop's allow and a full hold, until it is let go
static void held(void) {
    start();
    CHECK(!evmouse_is_free());
    toFree();
    CHECK(evmouse_is_free());
    key(BTN_LEFT, 1);
    take();
    evmouse_free_button(BUTTON_LEFT, 1);
    nrec = 0;
    evmouse_pin_hold(1);
    CHECK(!evmouse_is_free() && hostDown == 0 && nrec == 1 && rec[0].a == BUTTON_LEFT && rec[0].b == 0);
    key(BTN_LEFT, 0);
    evmouse_free_allow(1);   // (the frame loop says it every frame)
    key(BTN_MIDDLE, 1);
    wait(4000);
    CHECK(evmouse_switch_fraction() < 0.0f);
    key(BTN_MIDDLE, 0);
    CHECK(!evmouse_is_free() && !isFree());
    // the middle button was the host's, as an ordinary one
    int middles = 0;
    for (int i = 0; i < nrec; i++) middles += rec[i].kind == 2 && rec[i].a == BUTTON_MIDDLE;
    CHECK(middles == 2);
    // let go: the hold switches again; the mode does not come back by itself
    evmouse_pin_hold(0);
    CHECK(!evmouse_is_free());
    toFree();
    CHECK(evmouse_is_free());
    stop();
    CHECK(!evmouse_is_free());
}

int main(void) {
    pure();
    pinned();
    toggled();
    freeMode();
    swapped();
    letGo();
    filter();
    held();
    return checksDone("mouse_free");
}
