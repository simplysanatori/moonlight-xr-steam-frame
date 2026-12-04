// Native (1.4.0, lane flat-click): Flat's click assist (xr/flat_click.h): the Dev 12 double click replayed, two
// separate clicks kept apart (and how near they may be before they merge), a slow second press, a drag, a slow click
// held still, a triple click, another button, the snapped place kept after the release, and that every press and
// release comes out in the step it went in. GPLv3.
#include <string.h>

#include "check.h"
#include "flat_click.h"

#define W 2560

static FlatClick C;
static int outX, outY;

static void fresh(void) {
    memset(&C, 0, sizeof(C));
    flatclick_reset(&C);
}

// One pump: the laser at x, y (-1 none), button b down / up (0 none)
static int step(int64_t t, int x, int y, int downB, int upB) {
    int down[4] = { 0 }, up[4] = { 0 };
    if (downB) down[downB] = 1;
    if (upB) up[upB] = 1;
    return flatclick_step(&C, t, W, x, y, down, up, &outX, &outY);
}

// The laser moved in a line from (x0, y0) at t0 to (x1, y1) at t1, a pump every 11 ms (the end not included); every
// place sent must be (ex, ey) (ex < 0: the laser's own), and no drag
static void glide(int64_t t0, int x0, int y0, int64_t t1, int x1, int y1, int ex, int ey) {
    for (int64_t t = t0 + 11; t < t1; t += 11) {
        int x = x0 + (int)((x1 - x0) * (t - t0) / (t1 - t0)), y = y0 + (int)((y1 - y0) * (t - t0) / (t1 - t0));
        int r = step(t, x, y, 0, 0);
        CHECK(!(r & FLATCLICK_DRAG));
        if (ex >= 0) CHECK(outX == ex && outY == ey);
        else CHECK(outX == x && outY == y);
    }
}

static void testDev12DoubleClick(void) {
    // 01:52:20.862 down 1271,561; 21.106 up 1279,665; 21.362 down 1289,727; 21.539 up (2560x1440 window)
    fresh();
    int r = step(0, 1271, 561, 1, 0);
    CHECK((r & FLATCLICK_PRESS) && !(r & FLATCLICK_SNAPPED));
    CHECK(outX == 1271 && outY == 561);
    CHECK(C.last.why == FLATCLICK_WHY_FIRST);
    glide(0, 1271, 561, 244, 1279, 665, 1271, 561); // the trigger's dip: the pointer stays
    r = step(244, 1279, 665, 0, 1);
    CHECK((r & FLATCLICK_RELEASE) && !(r & FLATCLICK_DRAG));
    CHECK(outX == 1271 && outY == 561);            // released where it was pressed
    CHECK(C.last.heldMs == 244 && C.last.travel >= 100 && !C.last.dragged);
    glide(244, 1279, 665, 500, 1289, 727, -1, -1); // between the clicks the pointer follows the laser
    r = step(500, 1289, 727, 1, 0);
    CHECK((r & FLATCLICK_SNAPPED) && (r & FLATCLICK_PRESS));
    CHECK(outX == 1271 && outY == 561);            // the second press exactly on the first
    CHECK(C.last.why == FLATCLICK_WHY_SNAPPED && C.last.sinceMs == 500);
    CHECK(C.last.toPress > 160 && C.last.toPress < 175 && C.last.toRelease > 55 && C.last.toRelease < 70);
    glide(500, 1289, 727, 677, 1292, 760, 1271, 561);
    r = step(677, 1292, 760, 0, 1);
    CHECK((r & FLATCLICK_RELEASE) && outX == 1271 && outY == 561);
    // kept FLATCLICK_AFTER_MS after the release, then the laser's again
    step(677 + 100, 1295, 770, 0, 0);
    CHECK(outX == 1271 && outY == 561);
    step(677 + FLATCLICK_AFTER_MS + 5, 1296, 771, 0, 0);
    CHECK(outX == 1296 && outY == 771);
    CHECK(C.snaps == 1 && C.presses == 2);
}

// Two quick clicks n px apart (the laser still while each is held): merged into a double click or not
static int merges(int n) {
    fresh();
    step(0, 1000, 700, 1, 0);
    step(120, 1000, 700, 0, 1);
    step(300, 1000 + n, 700, 0, 0);
    int r = step(400, 1000 + n, 700, 1, 0);
    step(500, 1000 + n, 700, 0, 1);
    return (r & FLATCLICK_SNAPPED) != 0;
}

static void testSeparateClicks(void) {
    int snapPx = W * FLATCLICK_SNAP_PERMILLE / 1000;
    CHECK(merges(0) && merges(snapPx));
    CHECK(!merges(snapPx + 1));
    CHECK(!merges(200));
    printf("click assist: two quick clicks merge up to %d px apart at %d wide (%.1f %%)\n", snapPx, W,
           FLATCLICK_SNAP_PERMILLE / 10.0);
    // A far second press goes out at the laser, as said
    fresh();
    step(0, 1000, 700, 1, 0);
    step(120, 1000, 700, 0, 1);
    int r = step(400, 1300, 700, 1, 0);
    CHECK(!(r & FLATCLICK_SNAPPED) && outX == 1300 && outY == 700);
    CHECK(C.last.why == FLATCLICK_WHY_FAR);
}

static void testSlowSecondPress(void) {
    fresh();
    step(0, 1000, 700, 1, 0);
    step(150, 1000, 700, 0, 1);
    int r = step(FLATCLICK_DOUBLE_MS + 1, 1005, 702, 1, 0);
    CHECK(!(r & FLATCLICK_SNAPPED) && outX == 1005 && outY == 702);
    CHECK(C.last.why == FLATCLICK_WHY_SLOW);
    // ... and at exactly the double-click time it snaps
    fresh();
    step(0, 1000, 700, 1, 0);
    step(150, 1000, 700, 0, 1);
    r = step(FLATCLICK_DOUBLE_MS, 1005, 702, 1, 0);
    CHECK((r & FLATCLICK_SNAPPED) && outX == 1000 && outY == 700);
}

static void testDrag(void) {
    fresh();
    step(0, 500, 500, 1, 0);
    // within the dead zone at first: held
    int dead = W * FLATCLICK_DEAD_PERMILLE / 1000;
    int r = step(30, 500 + dead, 500, 0, 0);
    CHECK(!(r & FLATCLICK_DRAG) && outX == 500 && outY == 500);
    // past it: a drag, the pointer follows the laser from now on
    r = step(60, 500 + dead + 2, 500, 0, 0);
    CHECK((r & FLATCLICK_DRAG) && outX == 500 + dead + 2);
    step(90, 700, 520, 0, 0);
    CHECK(outX == 700 && outY == 520);
    r = step(120, 900, 540, 0, 1);
    CHECK((r & FLATCLICK_RELEASE) && outX == 900 && outY == 540 && C.last.dragged);
    // a quick press back at the drag's start is no double click
    r = step(300, 502, 500, 1, 0);
    CHECK(!(r & FLATCLICK_SNAPPED) && outX == 502);
    CHECK(C.last.why == FLATCLICK_WHY_DRAGGED);
}

static void testSlowClickHeldStill(void) {
    // Pressed, dipped 80 px (between the late zone and the dead zone) by hold ms, then held there with a hand's
    // tremor for 400 ms more: still a click, released at the press's place, and the next press snaps
    fresh();
    step(0, 1200, 600, 1, 0);
    glide(0, 1200, 600, FLATCLICK_HOLD_MS - 10, 1200, 680, 1200, 600);
    int late = W * FLATCLICK_LATE_PERMILLE / 1000;
    for (int64_t t = FLATCLICK_HOLD_MS; t < FLATCLICK_HOLD_MS + 400; t += 11) {
        int jit = (int)((t / 11) % 5) - 2;
        int r = step(t, 1200 + jit * (late / 3), 680 + jit, 0, 0);
        CHECK(!(r & FLATCLICK_DRAG) && outX == 1200 && outY == 600);
    }
    int r = step(FLATCLICK_HOLD_MS + 400, 1201, 681, 0, 1);
    CHECK((r & FLATCLICK_RELEASE) && outX == 1200 && outY == 600 && !C.last.dragged);
    // past hold ms, moving on from where it rested is a drag
    fresh();
    step(0, 1200, 600, 1, 0);
    step(FLATCLICK_HOLD_MS, 1200, 680, 0, 0);
    CHECK(outX == 1200 && outY == 600);
    r = step(FLATCLICK_HOLD_MS + 20, 1200 + late + 2, 680, 0, 0);
    CHECK((r & FLATCLICK_DRAG) && outX == 1200 + late + 2 && outY == 680);
}

static void testTripleAndOtherButton(void) {
    fresh();
    step(0, 800, 400, 1, 0);
    step(100, 806, 410, 0, 1);
    int r = step(250, 812, 420, 1, 0);
    CHECK((r & FLATCLICK_SNAPPED) && outX == 800 && outY == 400);
    step(350, 815, 425, 0, 1);
    r = step(500, 820, 430, 1, 0);     // the third press: 250 ms after the second, on the same place
    CHECK((r & FLATCLICK_SNAPPED) && outX == 800 && outY == 400);
    step(600, 820, 430, 0, 1);
    CHECK(C.snaps == 2);
    // the right button after a left click: its own place
    fresh();
    step(0, 800, 400, 1, 0);
    step(100, 800, 400, 0, 1);
    r = step(250, 805, 404, 3, 0);
    CHECK(!(r & FLATCLICK_SNAPPED) && outX == 805 && outY == 404);
    CHECK(C.last.why == FLATCLICK_WHY_FIRST);
    step(350, 805, 404, 0, 3);
    // and a left press after that: the right click was the last press
    r = step(450, 801, 401, 1, 0);
    CHECK(!(r & FLATCLICK_SNAPPED) && outX == 801);
}

static void testNeverDelayed(void) {
    // Every press and release comes out in its own step, with a place to send; a down and an up in one pump too
    fresh();
    int r = step(0, 300, 300, 1, 1);
    CHECK((r & FLATCLICK_PRESS) && (r & FLATCLICK_RELEASE) && outX == 300 && outY == 300);
    r = step(100, 305, 300, 1, 0);
    CHECK((r & FLATCLICK_PRESS) && (r & FLATCLICK_SNAPPED) && outX == 300);
    // a pump with no place while held sends no place
    r = step(120, -1, -1, 0, 0);
    CHECK(r == 0 && outX == -1 && outY == -1);
    r = step(140, -1, -1, 0, 1);
    CHECK((r & FLATCLICK_RELEASE) && outX == -1);
    // a snapped press with no place this pump still goes out at the snapped place
    fresh();
    step(0, 300, 300, 1, 0);
    step(50, 300, 300, 0, 1);
    step(100, 310, 300, 0, 0);
    r = step(150, -1, -1, 1, 0);
    CHECK((r & FLATCLICK_SNAPPED) && outX == 300 && outY == 300);
    // no place ever: nothing kept, nothing sent
    fresh();
    r = step(0, -1, -1, 1, 0);
    CHECK((r & FLATCLICK_PRESS) && outX == -1);
    r = step(50, -1, -1, 0, 1);
    CHECK(outX == -1);
}

static void testParams(void) {
    // The brief's first numbers through the parameters (1.5 %, 200 ms): the Dev 12 double click isn't merged
    fresh();
    C.p.snapPermille = 15;
    C.p.deadPermille = 10;
    C.p.holdMs = 200;
    step(0, 1271, 561, 1, 0);
    int r = step(150, 1276, 620, 0, 0); // the dip, 59 px at 150 ms: past 1 %
    CHECK(r & FLATCLICK_DRAG);
    step(244, 1279, 665, 0, 1);
    CHECK(C.last.dragged);
    r = step(500, 1289, 727, 1, 0);
    CHECK(!(r & FLATCLICK_SNAPPED));
    // reset keeps the parameters
    flatclick_reset(&C);
    CHECK(C.p.snapPermille == 15 && C.p.holdMs == 200);
    CHECK(flatclick_why(FLATCLICK_WHY_FAR)[0] != '?');
}

int main(void) {
    testDev12DoubleClick();
    testSeparateClicks();
    testSlowSecondPress();
    testDrag();
    testSlowClickHeldStill();
    testTripleAndOtherButton();
    testNeverDelayed();
    testParams();
    return checksDone("flatclick");
}
