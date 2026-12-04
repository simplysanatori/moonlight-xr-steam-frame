// Native (1.4.0, lane flat-laser): the window laser's rules with no OpenVR or SDL (xr/flat_laser.h): the panel's UV to
// window pixels (v from the bottom, the window's own shape, a letterboxing panel), which controller's laser counts,
// when the rays are read, and the check against gamescope's pointer. GPLv3.
#include <string.h>

#include "check.h"
#include "flat_laser.h"

static void testUv(void) {
    int x = -1, y = -1;
    // A 21:9 stream fitted in gamescope's 1920x1080 output: the window and the panel's mouse scale are 1920x804
    CHECK(flatlaser_uv_to_window(0.5f, 0.5f, 0, 1920, 804, 1920, 804, &x, &y) == 1);
    CHECK(x == 960 && y == 402);
    // v counts from the bottom: v near 0 is the window's bottom row (the strip gamescope can't reach)
    CHECK(flatlaser_uv_to_window(0.25f, 0.001f, 0, 1920, 804, 1920, 804, &x, &y) == 1);
    CHECK(x == 480 && y == 803);
    CHECK(flatlaser_uv_to_window(0.0f, 1.0f, 0, 1920, 804, 1920, 804, &x, &y) == 1);
    CHECK(x == 0 && y == 0);
    // MLXR_FLAT_LASER_V=down: v from the top
    CHECK(flatlaser_uv_to_window(0.25f, 0.001f, 1, 1920, 804, 1920, 804, &x, &y) == 1);
    CHECK(x == 480 && y == 0);
    // u = 1, v = 0 exactly: just past the far corner, held on its last pixel
    CHECK(flatlaser_uv_to_window(1.0f, 0.0f, 0, 1920, 804, 1920, 804, &x, &y) == 2);
    CHECK(x == 1919 && y == 803);
    // No mouse scale (unread): the window's own size
    CHECK(flatlaser_uv_to_window(0.5f, 0.75f, 0, 0, 0, 1920, 804, &x, &y) == 1);
    CHECK(x == 960 && y == 201);
    // The panel scaled (a 3440x1440 window shown at 1920x804): the window's pixels
    CHECK(flatlaser_uv_to_window(0.5f, 0.25f, 0, 1920, 804, 3440, 1440, &x, &y) == 1);
    CHECK(x == 1720 && y == 1080);
    // gamescope's 16:9 backing: the panel is the output, the window centred in it (letterboxed)
    CHECK(flatlaser_uv_to_window(0.5f, 0.5f, 0, 1920, 1080, 1920, 804, &x, &y) == 1);
    CHECK(x == 960 && y == 402);
    // the backing's top bar (138 rows) is off the window: held at its top edge
    CHECK(flatlaser_uv_to_window(0.5f, 0.95f, 0, 1920, 1080, 1920, 804, &x, &y) == 2);
    CHECK(x == 960 && y == 0);
    // the window's bottom row through the backing: 1080 - 138 - 1 from the top of the panel
    CHECK(flatlaser_uv_to_window(0.5f, (138.0f + 0.5f) / 1080.0f, 0, 1920, 1080, 1920, 804, &x, &y) == 1);
    CHECK(x == 960 && y == 803);
    // pillarbox: a 4:3 window in a 16:9 panel
    CHECK(flatlaser_uv_to_window(0.5f, 0.5f, 0, 1920, 1080, 1440, 1080, &x, &y) == 1);
    CHECK(x == 720 && y == 540);
    CHECK(flatlaser_uv_to_window(0.1f, 0.5f, 0, 1920, 1080, 1440, 1080, &x, &y) == 2);
    CHECK(x == 0);
    // A panel smaller than the window and of another shape: no pointer
    CHECK(flatlaser_uv_to_window(0.5f, 0.5f, 0, 800, 800, 1920, 804, &x, &y) == 0);
    // Nonsense in: no pointer
    CHECK(flatlaser_uv_to_window(0.5f, 0.5f, 0, 1920, 804, 0, 804, &x, &y) == 0);
    CHECK(flatlaser_uv_to_window(NAN, 0.5f, 0, 1920, 804, 1920, 804, &x, &y) == 0);
}

static void testPick(void) {
    FlatLaserPick p;
    flatlaser_pick_reset(&p);
    FlatLaserRay r[2];
    memset(r, 0, sizeof(r));
    r[0].device = 1;
    r[1].device = 2;
    // Neither meets the panel
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 0) == -1);
    // The left alone
    r[0].hit = 1, r[0].u = 0.5f, r[0].v = 0.5f;
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 10) == 0);
    // Both: the right just came onto the panel, the newest
    r[1].hit = 1, r[1].u = 0.2f, r[1].v = 0.2f;
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 20) == 1);
    // Both still, nothing moves: the last pick stays
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 30) == 1);
    // The left moves (more than a hand's tremor): it is the one
    r[0].u = 0.52f;
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 40) == 0);
    // The right trembles (under the threshold): the left stays
    r[1].u = 0.2f + FLATLASER_MOVE_UV * 0.5f;
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 50) == 0);
    // The right's trigger goes down: clicked, it is the one
    r[1].trigger = 1;
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 60) == 1);
    // ... held is no new click: the left moving takes it back
    r[0].u = 0.6f;
    CHECK(flatlaser_pick(&p, r, 2, 0xFFFFFFFFu, 70) == 0);
    // SteamVR's laser is the right's: it wins while its ray meets the panel
    CHECK(flatlaser_pick(&p, r, 2, 2, 80) == 1);
    r[0].u = 0.7f;
    CHECK(flatlaser_pick(&p, r, 2, 2, 90) == 1);
    // ... and when it leaves the panel, the other one
    r[1].hit = 0;
    CHECK(flatlaser_pick(&p, r, 2, 2, 100) == 0);
    // A device index OpenVR can't have is skipped
    FlatLaserRay bad = { 900, 1, 0.5f, 0.5f, 0 };
    CHECK(flatlaser_pick(&p, &bad, 1, 0xFFFFFFFFu, 110) == -1);
    CHECK(p.last == -1);
}

static void testFollow(void) {
    FlatLaserFollow f;
    memset(&f, 0, sizeof(f));
    // Nothing from gamescope yet: no reading
    CHECK(flatlaser_follow(&f, 0, 0, 0, 0) == 0);
    // gamescope's pointer moved: read, and for a while after
    CHECK(flatlaser_follow(&f, 1, 0, 0, 1000) == 1);
    CHECK(flatlaser_follow(&f, 0, 0, 0, 1000 + FLATLASER_FOLLOW_MS) == 1);
    CHECK(flatlaser_follow(&f, 0, 0, 0, 1001 + FLATLASER_FOLLOW_MS) == 0);
    CHECK(flatlaser_follow(&f, 0, 0, 1, 1002 + FLATLASER_FOLLOW_MS) == 0); // stopped: the edge alone doesn't start it
    // gamescope's pointer stuck on the edge (the strip): read for longer
    CHECK(flatlaser_follow(&f, 1, 0, 1, 5000) == 1);
    CHECK(flatlaser_follow(&f, 0, 0, 1, 5000 + FLATLASER_EDGE_MS) == 1);
    CHECK(flatlaser_follow(&f, 0, 0, 1, 5001 + FLATLASER_EDGE_MS) == 0);
    // A held button: read however long
    CHECK(flatlaser_follow(&f, 1, 1, 0, 20000) == 1);
    CHECK(flatlaser_follow(&f, 0, 1, 0, 90000) == 1);
    // The ray leaves the panel: stopped until gamescope's next event (a held button keeps it)
    flatlaser_follow_result(&f, 0, 1);
    CHECK(flatlaser_follow(&f, 0, 1, 0, 90001) == 1);
    flatlaser_follow_result(&f, 0, 0);
    CHECK(flatlaser_follow(&f, 0, 0, 0, 90002) == 0);
    CHECK(flatlaser_follow(&f, 1, 0, 0, 90003) == 1);
    flatlaser_follow_result(&f, 1, 0);
    CHECK(flatlaser_follow(&f, 0, 0, 0, 90004) == 1);
}

static void testCheck(void) {
    FlatLaserCheck c;
    // Agreeing pairs: confirmed after FLATLASER_CHECK_SAMPLES
    memset(&c, 0, sizeof(c));
    int st = -1;
    for (int i = 0; i < FLATLASER_CHECK_SAMPLES && st < 0; i++) st = flatlaser_check_add(&c, 500 + i, 300, 504, 505 + i, 290, 32);
    CHECK(st == FLATLASER_CONFIRMED && c.n == FLATLASER_CHECK_SAMPLES);
    CHECK(flatlaser_check_add(&c, 0, 0, 0, 900, 900, 32) == -1 && c.n == FLATLASER_CHECK_SAMPLES); // decided: no more
    // v read the wrong way: the flipped y agrees
    memset(&c, 0, sizeof(c));
    st = -1;
    for (int i = 0; i < FLATLASER_CHECK_SAMPLES && st < 0; i++) st = flatlaser_check_add(&c, 700, 100, 703, 700, 700, 32);
    CHECK(st == FLATLASER_FLIPPED);
    // x off by a lot: neither
    memset(&c, 0, sizeof(c));
    st = -1;
    for (int i = 0; i < FLATLASER_CHECK_SAMPLES && st < 0; i++) st = flatlaser_check_add(&c, 100, 400, 404, 600, 400, 32);
    CHECK(st == FLATLASER_DISAGREES);
    // Half agree (a fast laser lagging gamescope's events now and then): confirmed
    memset(&c, 0, sizeof(c));
    st = -1;
    for (int i = 0; i < FLATLASER_CHECK_SAMPLES && st < 0; i++)
        st = flatlaser_check_add(&c, 400, 400, 404, i % 2 ? 400 : 480, 400, 32);
    CHECK(st == FLATLASER_CONFIRMED);
    // Not enough pairs yet
    memset(&c, 0, sizeof(c));
    CHECK(flatlaser_check_add(&c, 1, 1, 1, 1, 1, 32) == -1 && c.state == FLATLASER_CHECKING);
}

int main(void) {
    testUv();
    testPick();
    testFollow();
    testCheck();
    return checksDone("flatlaser");
}
