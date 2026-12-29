// trackpad: the gestures of [vr] pad_trackpad = mouse, with made-up touches, a hand-run clock and a
// recording sink.
#include <string.h>

#include "check.h"
#include "trackpad.h"

#define MS 1000000LL

static struct { int kind, a, b; } ev[256]; // 1 button (a, down b), 2 move, 3 scroll, 4 hscroll
static int n, moveX, moveY, wheel, hwheel;

static void rec(int kind, int a, int b) {
    if (n < 256) ev[n].kind = kind, ev[n].a = a, ev[n].b = b, n++;
}
static void onMove(void* u, int dx, int dy) { (void)u; moveX += dx; moveY += dy; rec(2, dx, dy); }
static void onButton(void* u, int b, int down) { (void)u; rec(1, b, down); }
static void onScroll(void* u, int a) { (void)u; wheel += a; rec(3, a, 0); }
static void onHScroll(void* u, int a) { (void)u; hwheel += a; rec(4, a, 0); }
static const PadMouseSink sink = { onMove, onButton, onScroll, onHScroll, NULL, NULL, NULL, NULL };

static Trackpad t;
static int64_t now;

static void reset(void) {
    memset(&t, 0, sizeof(t));
    now = 1000 * MS;
    n = moveX = moveY = wheel = hwheel = 0;
}

static void at(int ms) { now += ms * MS; trackpadTick(&t, now, &sink); }
static void down(int f, float x, float y) { trackpadTouch(&t, (uint32_t)f, TRACKPAD_DOWN, x, y, 1.0f, now, &sink); }
static void move(int f, float x, float y) { trackpadTouch(&t, (uint32_t)f, TRACKPAD_MOVE, x, y, 1.0f, now, &sink); }
static void up(int f, float x, float y) { trackpadTouch(&t, (uint32_t)f, TRACKPAD_UP, x, y, 1.0f, now, &sink); }
static void click(int d) { trackpadClick(&t, d, 1, now, &sink); }

// The button events alone, as "L+ L- R+": returns 1 when they are exactly want
static int buttons(const char* want) {
    char got[256] = "";
    size_t len = 0;
    for (int i = 0; i < n; i++) {
        if (ev[i].kind != 1 || len + 4 >= sizeof(got)) continue;
        if (len) got[len++] = ' ';
        got[len++] = ev[i].a == PADMOUSE_BTN_LEFT ? 'L' : ev[i].a == PADMOUSE_BTN_RIGHT ? 'R' : 'M';
        got[len++] = ev[i].b ? '+' : '-';
        got[len] = 0;
    }
    return strcmp(got, want) == 0;
}

static void test_taps(void) {
    reset(); // one finger
    down(0, 0.5f, 0.5f);
    at(80);
    up(0, 0.5f, 0.5f);
    CHECK(buttons("L+") && trackpadWantsTick(&t));
    at(170);
    CHECK(buttons("L+"));
    at(20);
    CHECK(buttons("L+ L-") && !trackpadWantsTick(&t) && moveX == 0 && moveY == 0);

    // two and three fingers, lifted in either order
    for (int first = 0; first < 2; first++) {
        reset();
        down(0, 0.3f, 0.5f);
        at(20);
        down(1, 0.6f, 0.5f);
        at(60);
        up(first, 0.3f, 0.5f);
        at(10);
        up(!first, 0.6f, 0.5f);
        at(50);
        CHECK(buttons("R+ R-") && wheel == 0 && moveX == 0);
    }
    reset();
    down(0, 0.2f, 0.5f);
    down(1, 0.5f, 0.5f);
    down(2, 0.8f, 0.5f);
    at(60);
    up(1, 0.5f, 0.5f);
    up(2, 0.8f, 0.5f);
    up(0, 0.2f, 0.5f);
    at(50);
    CHECK(buttons("M+ M-"));

    // too slow for a tap, and a palm that rests long
    reset();
    down(0, 0.5f, 0.5f);
    at(300);
    up(0, 0.5f, 0.5f);
    at(500);
    CHECK(n == 0);
    reset();
    down(0, 0.1f, 0.9f);
    at(3000);
    down(1, 0.5f, 0.5f); // a tap beside a resting palm is no tap either
    at(50);
    up(1, 0.5f, 0.5f);
    at(50);
    up(0, 0.1f, 0.9f);
    at(500);
    CHECK(n == 0);
    // a quick flick is a move, not a tap
    reset();
    down(0, 0.2f, 0.5f);
    at(20);
    move(0, 0.3f, 0.5f);
    at(20);
    up(0, 0.4f, 0.5f);
    at(500);
    CHECK(buttons("") && moveX > 0);
    // a cancelled touch is no tap
    reset();
    down(0, 0.5f, 0.5f);
    trackpadTouch(&t, 0, TRACKPAD_CANCEL, 0.5f, 0.5f, 1.0f, now, &sink);
    at(500);
    CHECK(n == 0);
}

static void test_pointer(void) {
    reset();
    down(0, 0.2f, 0.5f);
    at(250);
    // a slow finger: the gain's floor, and fractions add up
    for (int i = 1; i <= 100; i++) {
        at(20);
        move(0, 0.2f + 0.001f * (float)i, 0.5f);
    }
    int slow = moveX;
    CHECK(slow >= 60 && slow <= 80 && moveY == 0); // 0.1 pad widths, about 0.73 gain
    up(0, 0.3f, 0.5f);
    CHECK(buttons(""));
    reset();
    down(0, 0.2f, 0.5f);
    at(250);
    move(0, 0.2f, 0.5f);
    at(20);
    move(0, 0.3f, 0.5f); // the same distance at once: 5 widths a second, the gain's ceiling
    CHECK(moveX >= 199 && moveX <= 200);
    CHECK(moveX > 2 * slow);
    // the pad's shape: aspect halves y
    reset();
    trackpadTouch(&t, 0, TRACKPAD_DOWN, 0.5f, 0.2f, 0.5f, now, &sink);
    at(20);
    trackpadTouch(&t, 0, TRACKPAD_MOVE, 0.5f, 0.4f, 0.5f, now, &sink);
    CHECK(moveY >= 199 && moveY <= 200 && moveX == 0);
    // a finger added late stops the pointer, and the one left over does not move it
    reset();
    down(0, 0.2f, 0.5f);
    at(300);
    move(0, 0.3f, 0.5f);
    int before = moveX;
    down(1, 0.7f, 0.5f);
    at(20);
    move(0, 0.31f, 0.5f);
    move(1, 0.71f, 0.5f);
    up(1, 0.71f, 0.5f);
    at(20);
    move(0, 0.5f, 0.5f);
    CHECK(before > 0 && moveX == before);
    up(0, 0.5f, 0.5f);
    CHECK(buttons("") && !trackpadWantsTick(&t));
}

static void test_scroll(void) {
    reset();
    down(0, 0.3f, 0.3f);
    down(1, 0.6f, 0.3f);
    at(20);
    move(0, 0.3f, 0.33f); // inside the dead zone
    move(1, 0.6f, 0.33f);
    CHECK(wheel == 0);
    at(20);
    move(0, 0.3f, 0.4f);
    move(1, 0.6f, 0.4f);
    int dead = wheel;
    at(20);
    move(0, 0.3f, 0.5f);
    move(1, 0.6f, 0.5f);
    CHECK(wheel > dead && wheel > 0 && hwheel == 0 && moveX == 0 && moveY == 0); // fingers down: up
    CHECK(wheel - dead >= 118 && wheel - dead <= 120);
    at(20);
    move(0, 0.2f, 0.5f);
    move(1, 0.5f, 0.5f);
    CHECK(hwheel >= 118 && hwheel <= 120); // fingers left: right
    up(0, 0.2f, 0.5f);
    up(1, 0.5f, 0.5f);
    at(500);
    CHECK(buttons(""));
}

// [vr] reverse_scroll_mouse: the same distance the other way, and the pointer as ever
static void test_scroll_reversed(void) {
    int up_[2], right[2], x[2];
    for (int rev = 0; rev < 2; rev++) {
        reset();
        t.scrollRev = rev;
        down(0, 0.3f, 0.3f);
        down(1, 0.6f, 0.3f);
        for (int i = 1; i <= 4; i++) {
            at(20);
            move(0, 0.3f - 0.05f * (float)i, 0.3f + 0.1f * (float)i);
            move(1, 0.6f - 0.05f * (float)i, 0.3f + 0.1f * (float)i);
        }
        up_[rev] = wheel;
        right[rev] = hwheel;
        up(0, 0.1f, 0.7f);
        up(1, 0.4f, 0.7f);
        down(0, 0.3f, 0.3f);
        for (int i = 1; i <= 4; i++) {
            at(20);
            move(0, 0.3f + 0.05f * (float)i, 0.3f);
        }
        x[rev] = moveX;
        up(0, 0.5f, 0.3f);
    }
    CHECK(up_[0] > 200 && up_[1] == -up_[0] && right[0] > 100 && right[1] == -right[0]);
    CHECK(x[0] > 0 && x[1] == x[0]);
}

static void test_drag(void) {
    reset(); // tap, then down again and move
    down(0, 0.5f, 0.5f);
    at(50);
    up(0, 0.5f, 0.5f);
    at(100);
    down(0, 0.5f, 0.5f);
    at(400); // held well past the window: still down
    CHECK(buttons("L+") && trackpadWantsTick(&t));
    move(0, 0.7f, 0.5f);
    CHECK(moveX > 0 && buttons("L+"));
    up(0, 0.7f, 0.5f);
    at(500);
    CHECK(buttons("L+ L-") && !trackpadWantsTick(&t));

    reset(); // two quick taps: two clicks
    down(0, 0.5f, 0.5f);
    at(50);
    up(0, 0.5f, 0.5f);
    at(60);
    down(0, 0.5f, 0.5f);
    at(50);
    up(0, 0.5f, 0.5f);
    at(300);
    CHECK(buttons("L+ L- L+ L-"));

    reset(); // a two-finger tap right after a tap: the first button goes up, then a right click
    down(0, 0.5f, 0.5f);
    at(50);
    up(0, 0.5f, 0.5f);
    at(50);
    down(0, 0.4f, 0.5f);
    down(1, 0.6f, 0.5f);
    at(50);
    up(0, 0.4f, 0.5f);
    up(1, 0.6f, 0.5f);
    at(300);
    CHECK(buttons("L+ L- R+ R-"));
}

static void test_click(void) {
    reset();
    down(0, 0.5f, 0.5f);
    at(20);
    click(1);
    CHECK(buttons("L+") && trackpadWantsTick(&t));
    move(0, 0.51f, 0.5f); // the press's wobble does not move
    CHECK(moveX == 0);
    at(20);
    click(0);
    up(0, 0.51f, 0.5f);
    at(500);
    CHECK(buttons("L+ L-")); // and is not a tap as well

    reset(); // two fingers down: the right button
    down(0, 0.3f, 0.5f);
    down(1, 0.6f, 0.5f);
    click(1);
    click(1); // the same state again is nothing
    click(0);
    up(1, 0.6f, 0.5f);
    up(0, 0.3f, 0.5f);
    at(500);
    CHECK(buttons("R+ R-"));

    reset(); // pressed with one finger, dragged with a second
    down(0, 0.5f, 0.8f);
    click(1);
    down(1, 0.2f, 0.3f);
    at(20);
    move(1, 0.4f, 0.3f);
    CHECK(moveX > 0 && wheel == 0 && hwheel == 0);
    move(0, 0.5f, 0.82f);
    CHECK(moveY == 0);
    up(1, 0.4f, 0.3f);
    up(0, 0.5f, 0.82f); // lifting lets go
    CHECK(buttons("L+ L-"));
    click(0);
    CHECK(buttons("L+ L-"));
}

static void test_release(void) {
    reset();
    down(0, 0.5f, 0.5f);
    at(50);
    up(0, 0.5f, 0.5f);
    trackpadRelease(&t, &sink);
    CHECK(buttons("L+ L-") && !trackpadWantsTick(&t));
    reset();
    down(0, 0.5f, 0.5f);
    click(1);
    trackpadRelease(&t, &sink);
    click(1); // still held: nothing is pressed again
    move(0, 0.9f, 0.5f);
    up(0, 0.9f, 0.5f);
    CHECK(buttons("L+ L-") && moveX == 0);
    click(0);
    click(1);
    CHECK(buttons("L+ L- L+"));
    reset(); // a click while the pad is not on the PC is only remembered
    trackpadClick(&t, 1, 0, now, &sink);
    trackpadClick(&t, 0, 1, now, &sink);
    CHECK(n == 0);
    down(9, 0.5f, 0.5f); // a finger id past the table is ignored
    CHECK(t.fingers == 0);
}

int main(void) {
    test_taps();
    test_pointer();
    test_scroll();
    test_scroll_reversed();
    test_drag();
    test_click();
    test_release();
    return checksDone("input_trackpad");
}
