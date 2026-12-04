// Native (1.4.0, lane flat-laser): the window laser's OpenVR side (xr/flat_laser_vr.cpp) and the two together
// (xr/flat_laser_run.c, flatlaser_frame) against a stand-in libopenvr_api.so (fake_openvr_laser.cpp, whose panel and
// tip conventions are its own, not SteamVR's). "off": the run with MLXR_FLAT_LASER=0. GPLv3.
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "flat_laser.h"
#include "flat_laser_vr.h"

// The app's log, kept for the checks
static char g_log[1 << 16];
static size_t g_logLen;
void mlxr_logf(char level, const char* fmt, ...) {
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    printf("[%c] %s\n", level, line);
    int n = snprintf(g_log + g_logLen, sizeof(g_log) - g_logLen, "%s\n", line);
    if (n > 0 && g_logLen + (size_t)n < sizeof(g_log)) g_logLen += (size_t)n;
}
static int logHas(const char* s) { return strstr(g_log, s) != NULL; }
static void logClear(void) {
    g_log[0] = 0;
    g_logLen = 0;
}

static void (*fakePose)(int, float, float, float, float, float);
static void (*fakeValid)(int, int);
static void (*fakeTrigger)(int, int);
static void (*fakePrimary)(uint32_t);
static void (*fakeDeny)(int);
static void (*fakeNoTip)(int);
static void (*fakeHover)(int);
static void (*fakeCounts)(int[6]);
static int (*fakeExpect)(int, float*, float*);

static void loadFake(void) {
    void* h = dlopen(FAKE_OPENVR_SO, RTLD_NOW | RTLD_LOCAL);
    CHECK(h != NULL);
    if (!h) {
        fprintf(stderr, "%s\n", dlerror());
        exit(1);
    }
    fakePose = (void (*)(int, float, float, float, float, float))dlsym(h, "fake_laser_pose");
    fakeValid = (void (*)(int, int))dlsym(h, "fake_laser_valid");
    fakeTrigger = (void (*)(int, int))dlsym(h, "fake_laser_trigger");
    fakePrimary = (void (*)(uint32_t))dlsym(h, "fake_laser_primary");
    fakeDeny = (void (*)(int))dlsym(h, "fake_laser_deny");
    fakeNoTip = (void (*)(int))dlsym(h, "fake_laser_no_tip");
    fakeHover = (void (*)(int))dlsym(h, "fake_laser_hover");
    fakeCounts = (void (*)(int[6]))dlsym(h, "fake_laser_counts");
    fakeExpect = (int (*)(int, float*, float*))dlsym(h, "fake_laser_expect");
    CHECK(fakePose && fakeValid && fakeTrigger && fakePrimary && fakeDeny && fakeNoTip && fakeHover && fakeCounts && fakeExpect);
}

// The left hand pitched up 40 degrees, so its tip (40 degrees below the pose) points straight at the panel: aimed at
// panel height y (metres; the panel spans 1.081..1.919 m)
static void aimLeft(float x, float y) { fakePose(1, x, y, -0.5f, 0, 40); }

static void testVr(void) {
    int c[6];
    char why[256] = "";
    // No SteamVR (VR_Init refuses a background app with no server)
    setenv("FAKE_OPENVR_FAIL", "1", 1);
    CHECK(flvr_init(why, sizeof(why)) != 0);
    CHECK(strstr(why, "NoServerForBackgroundApp") != NULL);
    CHECK(!flvr_up());
    unsetenv("FAKE_OPENVR_FAIL");
    // Joined as a background app, with SetSDKVersion as VR_Init calls it
    CHECK(flvr_init(why, sizeof(why)) == 0 && flvr_up());
    fakeCounts(c);
    CHECK(c[3] == 3); // VRApplication_Background
    CHECK(c[2] == 1);
    CHECK(strcmp(flvr_runtime(), "fake-2.15.6") == 0);
    // gamescope's panel by its key; another key named in the error
    uint64_t h = 0;
    char err[96] = "";
    CHECK(flvr_find("valve.steam.desktopgame.4242", &h, err, sizeof(err)) == 1 && h == 7);
    CHECK(flvr_find("valve.steam.desktopgame.1", &h, err, sizeof(err)) == 0 && h == 0);
    CHECK(strcmp(err, "VROverlayError_UnknownOverlay") == 0);
    float mw = 0, mh = 0, b[4];
    CHECK(flvr_shape(7, &mw, &mh, b, err, sizeof(err)) == 0 && mw == 1920 && mh == 804 && b[2] == 1 && b[3] == 1);
    CHECK(flvr_shape(99, &mw, &mh, b, err, sizeof(err)) == -1 && strstr(err, "mouse scale") != NULL);

    // The left hand at the panel's lower part, the right pointing behind
    aimLeft(-0.3f, 1.10f);
    fakePose(2, 0.3f, 1.1f, -0.5f, 180, 40);
    FlvrRay rays[4];
    uint32_t primary = 0;
    int hover = 1;
    int n = flvr_rays(7, rays, 4, &primary, &hover, 0);
    CHECK(n == 2 && primary == 0xFFFFFFFFu && hover == 0);
    float eu = 0, ev = 0;
    CHECK(fakeExpect(1, &eu, &ev) == 1);
    CHECK(rays[0].device == 1 && rays[0].role == 1 && rays[0].origin == FLVR_ORIGIN_TIP && rays[0].hit == 1);
    CHECK_NEAR(rays[0].u, eu, 1e-4);
    CHECK_NEAR(rays[0].v, ev, 1e-4);
    CHECK_NEAR(rays[0].u, (-0.3 + 1.0) / 2.0, 0.01); // straight ahead: the tip, not the pose's -Z (40 degrees up)
    CHECK(ev < 0.05f);                               // near the panel's bottom (UV from the bottom)
    CHECK_NEAR(rays[0].dist, 1.45, 0.02);
    CHECK(rays[1].device == 2 && rays[1].role == 2 && rays[1].hit == 0);
    // SteamVR's laser owner and a trigger come through
    fakePrimary(2);
    fakeTrigger(1, 1);
    fakeHover(1);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0);
    CHECK(primary == 2 && hover == 1 && rays[0].trigger == 1 && rays[1].trigger == 0);
    fakeHover(0);
    fakeTrigger(1, 0);
    fakePrimary(0xFFFFFFFFu);
    // A pose SteamVR doesn't trust: no ray
    fakeValid(1, 0);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0);
    CHECK(rays[0].hit == 0 && rays[0].origin == FLVR_ORIGIN_NONE);
    fakeValid(1, 1);
    // ComputeOverlayIntersection refused (another process's overlay): no hit, nothing else to tell
    fakeDeny(1);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0);
    CHECK(n == 2 && rays[0].hit == 0 && rays[0].origin == FLVR_ORIGIN_TIP);
    fakeDeny(0);
    flvr_shutdown();
    fakeCounts(c);
    CHECK(c[1] == 1 && !flvr_up());

    // A model with no tip: no ray, unless the pose's -Z is allowed (which here points 40 degrees up, over the panel)
    fakeNoTip(1);
    CHECK(flvr_init(why, sizeof(why)) == 0);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0);
    CHECK(rays[0].origin == FLVR_ORIGIN_NONE && rays[0].hit == 0);
    n = flvr_rays(7, rays, 4, &primary, &hover, 1);
    CHECK(rays[0].origin == FLVR_ORIGIN_POSE && rays[0].hit == 0);
    fakePose(1, -0.3f, 1.10f, -0.5f, 0, 0); // held level, the pose's -Z meets it
    n = flvr_rays(7, rays, 4, &primary, &hover, 1);
    CHECK(rays[0].origin == FLVR_ORIGIN_POSE && rays[0].hit == 1);
    flvr_shutdown();
    fakeNoTip(0);
}

static FlatLaserInput input(int activity, int rawX, int rawY) {
    FlatLaserInput in;
    memset(&in, 0, sizeof(in));
    in.winW = 1920;
    in.winH = 804;
    in.activity = activity;
    in.rawFresh = activity;
    in.rawX = rawX;
    in.rawY = rawY;
    // flatui_pointer_fix for 1920x804 in 1920x1080: 138 up
    in.fixX = rawX;
    in.fixY = rawY < 0 ? -1 : rawY - 138 < 0 ? 0 : rawY - 138;
    return in;
}

static void expectedPointer(int* x, int* y) {
    float u = 0, v = 0;
    CHECK(fakeExpect(1, &u, &v) == 1);
    flatlaser_uv_to_window(u, v, 0, 1920, 804, 1920, 804, x, y);
}

static void testFrame(void) {
    setenv("SteamAppId", "4242", 1);
    logClear();
    fakePose(2, 0.3f, 1.1f, -0.5f, 180, 40);
    int x = -1, y = -1, ex = 0, ey = 0;
    // The laser in the bottom strip (gamescope's pointer stuck at row 803, corrected to 665)
    aimLeft(-0.3f, 1.09f);
    FlatLaserInput in = input(1, 672, 803);
    CHECK(flatlaser_frame(&in, 1000, &x, &y) == 1);
    CHECK(logHas("SteamVR fake-2.15.6 joined as a background app"));
    CHECK(logHas("valve.steam.desktopgame.4242 (handle 0x7)"));
    CHECK(logHas("mouse scale 1920x804"));
    CHECK(logHas("hit 1: left controller 1 (ray from its tip)"));
    expectedPointer(&ex, &ey);
    CHECK(x == ex && y == ey && y > 780);
    // The laser moves down in the strip, gamescope sends nothing (its pointer can't move): followed all the same
    aimLeft(-0.3f, 1.085f);
    in = input(0, 672, 803);
    CHECK(flatlaser_frame(&in, 1100, &x, &y) == 1);
    expectedPointer(&ex, &ey);
    CHECK(x == ex && y == ey);
    // Nothing moves: nothing to send
    CHECK(flatlaser_frame(&in, 1200, &x, &y) == 0);
    // Long after gamescope's last event, still stuck on the edge: followed for FLATLASER_EDGE_MS
    aimLeft(-0.31f, 1.085f);
    CHECK(flatlaser_frame(&in, 1000 + FLATLASER_EDGE_MS - 1, &x, &y) == 1);
    aimLeft(-0.32f, 1.085f);
    CHECK(flatlaser_frame(&in, 1000 + FLATLASER_EDGE_MS + 1, &x, &y) == 0);
    // A click in the strip: gamescope's button event; the pointer is the laser's
    in = input(1, 650, 803);
    in.buttonEvent = 1;
    in.held = 1;
    CHECK(flatlaser_frame(&in, 20000, &x, &y) == 1);
    expectedPointer(&ex, &ey);
    CHECK(x == ex && y == ey);
    CHECK(logHas("button 1: gamescope's pointer 650,803 (corrected 650,665), the laser on the panel"));
    // SteamVR says when its laser is over the panel: between gamescope's events a ray on the panel while the laser is
    // elsewhere (SteamVR's keyboard in front) moves nothing; gamescope's next event does
    in.held = 0;
    in.buttonEvent = 0;
    fakeHover(1);
    CHECK(flatlaser_frame(&in, 20010, &x, &y) == 1);
    CHECK(logHas("SteamVR says when its laser is over gamescope's panel"));
    fakeHover(0);
    aimLeft(-0.25f, 1.3f);
    in = input(0, 650, 700);
    CHECK(flatlaser_frame(&in, 20020, &x, &y) == 0);
    in = input(1, 650, 700);
    CHECK(flatlaser_frame(&in, 20030, &x, &y) == 1);
    expectedPointer(&ex, &ey);
    CHECK(x == ex && y == ey);
    // The laser leaves the panel (the right hand's ray never meets it): gamescope's pointer from then on
    fakePose(1, -0.3f, 1.09f, -0.5f, 180, 40);
    in = input(1, 650, 700);
    CHECK(flatlaser_frame(&in, 20100, &x, &y) == 0);

    // The check: in the part gamescope reaches, its corrected pointer on the laser's; confirmed
    logClear();
    for (int i = 0; i <= FLATLASER_CHECK_SAMPLES; i++) { // (the first pair: no earlier point to say it is slow)
        aimLeft(-0.5f + i * 0.02f, 1.5f + i * 0.005f);
        expectedPointer(&ex, &ey);
        in = input(1, ex + 3, ey + 138 - 4);
        CHECK(flatlaser_frame(&in, 30000 + i * 10, &x, &y) == 1);
        CHECK(x == ex && y == ey);
    }
    CHECK(logHas(" of 30 agree, ")); // (one pair from the hover test above disagrees; near the middle v either way agrees)
    CHECK(logHas("(within 48 px): the laser's pointer is used"));
    flatlaser_end("test");
    CHECK(logHas("SteamVR left (test;"));

    // A second Flat where gamescope's pointer says v counts from the top: flipped after the check
    logClear();
    int fx = 0, fy = 0;
    for (int i = 0; i <= FLATLASER_CHECK_SAMPLES; i++) { // (the first pair: no earlier point to say it is slow)
        aimLeft(-0.5f + i * 0.02f, 1.2f + i * 0.004f);
        float u = 0, v = 0;
        fakeExpect(1, &u, &v);
        flatlaser_uv_to_window(u, v, 1, 1920, 804, 1920, 804, &fx, &fy);
        in = input(1, fx, fy + 138);
        CHECK(flatlaser_frame(&in, 40000 + i * 10, &x, &y) == 1);
    }
    CHECK(logHas("v counts the other way from now on"));
    CHECK(x == fx && y == fy);
    aimLeft(-0.2f, 1.3f);
    float u = 0, v = 0;
    fakeExpect(1, &u, &v);
    flatlaser_uv_to_window(u, v, 1, 1920, 804, 1920, 804, &fx, &fy);
    in = input(1, 100, 300);
    CHECK(flatlaser_frame(&in, 41000, &x, &y) == 1 && x == fx && y == fy);
    flatlaser_end("test");

    // A third: a laser swept fast (gamescope's events trail it) is not checked; then gamescope's pointer somewhere
    // else entirely while it moves slowly: the laser's pointer is given up
    logClear();
    for (int i = 0; i < 40; i++) {
        aimLeft(i % 2 ? -0.6f : 0.6f, 1.5f);
        in = input(1, 1800, 200);
        CHECK(flatlaser_frame(&in, 45000 + i * 10, &x, &y) == 1);
    }
    CHECK(!logHas("checked against"));
    for (int i = 0; i <= FLATLASER_CHECK_SAMPLES; i++) { // (the first pair: no earlier point to say it is slow)
        aimLeft(-0.5f + i * 0.02f, 1.5f);
        in = input(1, 1800, 200);
        flatlaser_frame(&in, 50000 + i * 10, &x, &y);
    }
    CHECK(logHas("they disagree: gamescope's pointer, corrected, is used from now on"));
    in = input(1, 1800, 200);
    CHECK(flatlaser_frame(&in, 51000, &x, &y) == 0);
    flatlaser_end("test");

    // ComputeOverlayIntersection refused: said once after enough of gamescope's events, and the overlay looked up again
    logClear();
    fakeDeny(1);
    aimLeft(0.0f, 1.5f);
    int c0[6], c1[6];
    fakeCounts(c0);
    for (int i = 0; i < 130; i++) {
        in = input(1, 900, 500);
        CHECK(flatlaser_frame(&in, 60000 + i * 10, &x, &y) == 0);
    }
    CHECK(logHas("120 of gamescope's pointer events and no controller's ray meets valve.steam.desktopgame.4242 (left 1 "
                 "from its tip, right 2 from its tip; 0 hits so far)"));
    fakeCounts(c1);
    CHECK(c1[5] >= c0[5] + 2); // found, then looked up again
    fakeDeny(0);
    flatlaser_end("test");

    // The overlay not there yet (the window not mapped): asked again each second, said once
    logClear();
    setenv("SteamAppId", "77", 1);
    in = input(1, 900, 500);
    CHECK(flatlaser_frame(&in, 70000, &x, &y) == 0);
    CHECK(logHas("gamescope's panel not found yet (try 1; valve.steam.desktopgame.77: VROverlayError_UnknownOverlay; "
                 "valve.steam.desktopgame.0: VROverlayError_UnknownOverlay)"));
    fakeCounts(c0);
    CHECK(flatlaser_frame(&in, 70500, &x, &y) == 0);
    fakeCounts(c1);
    CHECK(c1[5] == c0[5]); // not asked again within the second
    // MLXR_FLAT_LASER_KEY names it
    setenv("MLXR_FLAT_LASER_KEY", "valve.steam.desktopgame.4242", 1);
    aimLeft(0.0f, 1.5f);
    CHECK(flatlaser_frame(&in, 71100, &x, &y) == 1);
    CHECK(logHas("found at try 2"));
    unsetenv("MLXR_FLAT_LASER_KEY");
    flatlaser_end("test");

    // No SteamVR: gamescope's pointer, and not asked again within the same Flat
    logClear();
    setenv("FAKE_OPENVR_FAIL", "1", 1);
    int before[6], after[6];
    fakeCounts(before);
    CHECK(flatlaser_frame(&in, 80000, &x, &y) == 0);
    CHECK(flatlaser_frame(&in, 90000, &x, &y) == 0);
    fakeCounts(after);
    CHECK(logHas("SteamVR not joined (VR_Init (background): VRInitError_Init_NoServerForBackgroundApp"));
    CHECK(after[3] == 3 && after[0] == before[0]);
    unsetenv("FAKE_OPENVR_FAIL");
    flatlaser_end("test");
}

static void testOff(void) {
    int c[6];
    FlatLaserInput in = input(1, 900, 500);
    int x, y;
    CHECK(flatlaser_frame(&in, 1000, &x, &y) == 0);
    fakeCounts(c);
    CHECK(c[0] == 0 && c[3] == -1); // SteamVR never asked
    CHECK(logHas("flat laser: off (MLXR_FLAT_LASER=0)"));
}

int main(int argc, char** argv) {
    setenv("MLXR_OPENVR_LIB", FAKE_OPENVR_SO, 1);
    loadFake();
    if (argc > 1 && strcmp(argv[1], "off") == 0) {
        testOff();
        return checksDone("flatlaser_vr_off");
    }
    unsetenv("MLXR_FLAT_LASER");
    testVr();
    testFrame();
    return checksDone("flatlaser_vr");
}
