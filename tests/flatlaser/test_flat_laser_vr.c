// Native (1.4.0, lane flat-laser): the window laser's OpenVR side (xr/flat_laser_vr.cpp) and the two together
// (xr/flat_laser_run.c, flatlaser_frame) against a stand-in libopenvr_api.so (fake_openvr_laser.cpp, whose panel and
// tip conventions are its own, not SteamVR's). "off": the run with MLXR_FLAT_LASER=0. GPLv3.
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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
static void (*fakeScale)(float, float);
static void (*fakeCounts)(int[6]);
static int (*fakeExpect)(int, float*, float*);
static void (*fakeCounts2)(int[4]);
static void (*fakeQuit)(void);
static void (*fakeGrip)(int);
static int (*fakeScaleFail)(int);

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
    fakeScale = (void (*)(float, float))dlsym(h, "fake_laser_scale");
    fakeCounts = (void (*)(int[6]))dlsym(h, "fake_laser_counts");
    fakeExpect = (int (*)(int, float*, float*))dlsym(h, "fake_laser_expect");
    fakeCounts2 = (void (*)(int[4]))dlsym(h, "fake_laser_counts2");
    fakeQuit = (void (*)(void))dlsym(h, "fake_laser_quit");
    fakeGrip = (void (*)(int))dlsym(h, "fake_laser_grip");
    fakeScaleFail = (int (*)(int))dlsym(h, "fake_laser_scale_fail");
    CHECK(fakeScaleFail != NULL);
    CHECK(fakeCounts2 && fakeQuit);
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
    int n = flvr_rays(7, rays, 4, &primary, &hover, 0, 0);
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
    // SteamVR's laser owner comes through; the legacy controller state is never read (trigger 0)
    int c2[4], d2[4];
    fakeCounts2(c2);
    fakePrimary(2);
    fakeTrigger(1, 1);
    fakeHover(1);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0, 0);
    CHECK(primary == 2 && hover == 1 && rays[0].trigger == 0 && rays[1].trigger == 0);
    CHECK(rays[0].asked == 1 && rays[1].asked == 1);
    // only the owner's ray (the right hand) tested: one pose read, one intersection
    n = flvr_rays(7, rays, 4, &primary, &hover, 0, 1);
    fakeCounts2(d2);
    CHECK(n == 2 && rays[0].asked == 0 && rays[0].hit == 0 && rays[1].asked == 1);
    CHECK(d2[0] - c2[0] == 2 && d2[1] == c2[1] && d2[3] - c2[3] == 3);
    // an owner that is not a hand: both tested
    fakePrimary(0);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0, 1);
    CHECK(rays[0].asked == 1 && rays[1].asked == 1 && rays[0].hit == 1);
    // the events drained; SteamVR's quit said
    int quit = 1;
    FlvrEvents fe;
    CHECK(flvr_pump_events(&quit, &fe) == 0 && quit == 0 && fe.gripPresses == 0);
    fakeQuit();
    CHECK(flvr_pump_events(&quit, NULL) == 1 && quit == 1);
    // native (lane flatfix2): grip presses counted, each event type's first sighting said once
    fakeGrip(2);
    CHECK(flvr_pump_events(&quit, &fe) == 2 && quit == 0 && fe.gripPresses == 2 && fe.gripDevice == 2);
    CHECK(fe.newTypes == 1 && fe.newType[0] == 200 && strcmp(flvr_event_name(200), "VREvent_ButtonPress") == 0);
    fakeGrip(1);
    CHECK(flvr_pump_events(&quit, &fe) == 1 && fe.gripPresses == 1 && fe.newTypes == 0);
    CHECK(strcmp(flvr_event_name(9999), "VREvent_9999") == 0);
    fakeHover(0);
    fakeTrigger(1, 0);
    fakePrimary(0xFFFFFFFFu);
    // A pose SteamVR doesn't trust: no ray
    fakeValid(1, 0);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0, 0);
    CHECK(rays[0].hit == 0 && rays[0].origin == FLVR_ORIGIN_NONE);
    fakeValid(1, 1);
    // ComputeOverlayIntersection refused (another process's overlay): no hit, nothing else to tell
    fakeDeny(1);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0, 0);
    CHECK(n == 2 && rays[0].hit == 0 && rays[0].origin == FLVR_ORIGIN_TIP);
    fakeDeny(0);
    flvr_shutdown();
    fakeCounts(c);
    CHECK(c[1] == 1 && !flvr_up());

    // A model with no tip: no ray, unless the pose's -Z is allowed (which here points 40 degrees up, over the panel)
    fakeNoTip(1);
    CHECK(flvr_init(why, sizeof(why)) == 0);
    n = flvr_rays(7, rays, 4, &primary, &hover, 0, 0);
    CHECK(rays[0].origin == FLVR_ORIGIN_NONE && rays[0].hit == 0);
    n = flvr_rays(7, rays, 4, &primary, &hover, 1, 0);
    CHECK(rays[0].origin == FLVR_ORIGIN_POSE && rays[0].hit == 0);
    fakePose(1, -0.3f, 1.10f, -0.5f, 0, 0); // held level, the pose's -Z meets it
    n = flvr_rays(7, rays, 4, &primary, &hover, 1, 0);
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
    // A blip: the mouse scale unreadable at the next shape read (2 s on), read again 200 ms later. Not a new size:
    // nothing checked again, and v still counts the other way, during the blip and after it
    fakeScaleFail(1);
    aimLeft(-0.25f, 1.35f);
    fakeExpect(1, &u, &v);
    flatlaser_uv_to_window(u, v, 1, 1920, 804, 1920, 804, &fx, &fy);
    in = input(1, 120, 320);
    CHECK(flatlaser_frame(&in, 43100, &x, &y) == 1 && x == fx && y == fy);
    CHECK(logHas("mouse scale unread, 0x0"));
    fakeScaleFail(0);
    aimLeft(-0.22f, 1.4f);
    fakeExpect(1, &u, &v);
    flatlaser_uv_to_window(u, v, 1, 1920, 804, 1920, 804, &fx, &fy);
    in = input(1, 140, 340);
    CHECK(flatlaser_frame(&in, 43400, &x, &y) == 1 && x == fx && y == fy);
    CHECK(!logHas("checking again"));
    // A real new size checks again, starting from the flip found: still flipped while it checks
    fakeScale(1920, 1080);
    aimLeft(-0.2f, 1.45f);
    fakeExpect(1, &u, &v);
    flatlaser_uv_to_window(u, v, 1, 1920, 1080, 1920, 804, &fx, &fy);
    in = input(1, 160, 360);
    CHECK(flatlaser_frame(&in, 45600, &x, &y) == 1 && x == fx && y == fy);
    CHECK(logHas("panel or window size changed (1920x1080 / 1920x804): checking again"));
    fakeScale(1920, 804);
    flatlaser_end("test");

    // The shape while gamescope's mouse scale stays off the window's (a letterboxed mode): read quickly a few times,
    // then every 2 s like a matched one
    logClear();
    fakeScale(1920, 1080);
    aimLeft(-0.2f, 1.5f);
    int reads0 = fakeScaleFail(-1);
    for (int t = 0; t <= 6000; t += 100) {
        in = input(1, 900, 500);
        flatlaser_frame(&in, 46000 + t, &x, &y);
    }
    int reads = fakeScaleFail(-1) - reads0;
    CHECK(reads >= 6 && reads <= 9);
    fakeScale(1920, 804);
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

    // Stale mouse scale (1920x1080) right after ultrawide resize (1920x804) disagrees, then recovers once
    // gamescope updates the overlay's mouse scale to 1920x804
    logClear();
    fakeScale(1920, 1080);
    for (int i = 0; i <= FLATLASER_CHECK_SAMPLES; i++) {
        aimLeft(-0.5f + i * 0.01f, 1.15f + i * 0.002f);
        expectedPointer(&ex, &ey);
        in = input(1, ex, ey + 138);
        flatlaser_frame(&in, 52000 + i * 10, &x, &y);
    }
    CHECK(logHas("they disagree: gamescope's pointer, corrected, is used from now on"));
    fakeScale(1920, 804);
    for (int i = 0; i <= FLATLASER_CHECK_SAMPLES; i++) {
        aimLeft(-0.5f + i * 0.01f, 1.35f + i * 0.002f);
        expectedPointer(&ex, &ey);
        in = input(1, ex, ey + 138);
        CHECK(flatlaser_frame(&in, 54000 + i * 10, &x, &y) == 1);
        CHECK(x == ex && y == ey);
    }
    CHECK(logHas("panel or window size changed (1920x804 / 1920x804): checking again"));
    CHECK(logHas("the laser's pointer is used"));
    aimLeft(-0.3f, 1.09f);
    in = input(1, 672, 803);
    CHECK(flatlaser_frame(&in, 55000, &x, &y) == 1 && y > 780);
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

// Native (lane flat-perf): the laser thread for real: SteamVR read on it only while the laser is used, at most about
// 60 times a second, less once nothing changes, not at all when idle; the legacy controller state never; its quit
static int64_t realMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void pumpFor(int ms, int activity, int* ones, int* lastX) {
    int64_t end = realMs() + ms;
    int k = 0;
    while (realMs() < end) {
        FlatLaserInput in = input(activity, 900 + (k++ & 1), 500);
        int x = 0, y = 0;
        if (flatlaser_frame(&in, realMs(), &x, &y)) {
            (*ones)++;
            if (lastX) *lastX = x;
        }
        struct timespec ts = { 0, 11000000 }; // a 90 Hz pump
        nanosleep(&ts, NULL);
    }
}

static void testThread(void) {
    setenv("SteamAppId", "4242", 1);
    logClear();
    fakePrimary(1);
    fakePose(2, 0.3f, 1.1f, -0.5f, 180, 40);
    aimLeft(-0.2f, 1.5f);
    int a[4], b[4], ones = 0, lx = -1;
    fakeCounts2(a);
    // in use: gamescope's pointer active for a second, the laser moving
    int64_t t0 = realMs();
    for (int i = 0; i < 10; i++) {
        aimLeft(-0.2f + i * 0.01f, 1.5f);
        pumpFor(100, 1, &ones, &lx);
    }
    int64_t spent = realMs() - t0;
    fakeCounts2(b);
    int poses = b[0] - a[0], isects = b[3] - a[3];
    printf("in use %lld ms: %d pointer moves, %d pose reads, %d intersections, %d polls\n", (long long)spent, ones, poses,
           isects, b[2] - a[2]);
    CHECK(logHas("its own thread reads SteamVR"));
    CHECK(ones >= 10);
    CHECK(poses >= 20 && poses <= (int)(spent * 62 / 1000) + 3);
    CHECK(isects == poses);          // only the owner's ray (the left hand)
    CHECK(b[1] == a[1]);             // never the legacy controller state
    CHECK(b[2] > a[2]);              // the events drained
    FlatLaserStats st;
    flatlaser_take_stats(&st);
    CHECK(st.joined == 1 && st.rayReads >= 20 && st.intersections == st.rayReads);
    // still: gamescope's pointer still active, the laser not moving: down to 20 a second after half a second
    pumpFor(600, 1, &ones, NULL);
    fakeCounts2(a);
    pumpFor(1000, 1, &ones, NULL);
    fakeCounts2(b);
    printf("still 1 s: %d pose reads\n", b[0] - a[0]);
    CHECK(b[0] - a[0] <= 24);
    // idle: nothing from gamescope for longer than FLATLASER_FOLLOW_MS: no reads at all, even with SteamVR's laser
    // resting on the panel
    fakeHover(1);
    pumpFor(FLATLASER_FOLLOW_MS + 400, 0, &ones, NULL);
    fakeCounts2(a);
    pumpFor(700, 0, &ones, NULL);
    fakeCounts2(b);
    printf("idle 0.7 s: %d pose reads, %d polls\n", b[0] - a[0], b[2] - a[2]);
    CHECK(b[0] == a[0] && b[3] == a[3]);
    CHECK(b[2] - a[2] <= 5);
    // ... but whether SteamVR's laser is over the panel is still asked (the pad's keyboard button)
    int64_t ago = flatlaser_hover_ago();
    printf("idle, laser over the panel: SteamVR said so %lld ms ago\n", (long long)ago);
    CHECK(ago >= 0 && ago <= 400);
    // native (lane flatfix2): laser or gamepad mode for the pad's Y: gamescope's pointer quiet since the follow
    // stopped, no grip yet; a grip press from SteamVR's events is timed and said
    int64_t hv = -2, pt = -2, gp = -2;
    flatlaser_mode_ages(&hv, &pt, &gp);
    printf("idle: hover %lld, pointer %lld, grip %lld ms ago\n", (long long)hv, (long long)pt, (long long)gp);
    CHECK(hv >= 0 && hv <= 400 && pt >= 1000 && gp == -1);
    fakeGrip(1);
    pumpFor(400, 0, &ones, NULL);
    flatlaser_mode_ages(&hv, &pt, &gp);
    CHECK(gp >= 0 && gp <= 400 && pt >= 1400);
    CHECK(logHas("a grip press (device 2)"));
    pumpFor(50, 1, &ones, NULL);
    flatlaser_mode_ages(&hv, &pt, &gp);
    CHECK(pt >= 0 && pt < 60 && gp >= pt);
    fakeHover(0);
    pumpFor(700, 0, &ones, NULL);
    ago = flatlaser_hover_ago();
    CHECK(ago >= 600);
    // in use again: read again at once
    ones = 0;
    aimLeft(0.1f, 1.4f);
    pumpFor(200, 1, &ones, NULL);
    CHECK(ones >= 1);
    // SteamVR quits: the thread leaves it, gamescope's pointer from then on
    fakeQuit();
    pumpFor(400, 1, &ones, NULL);
    CHECK(logHas("SteamVR asked its apps to quit"));
    ones = 0;
    pumpFor(100, 1, &ones, NULL);
    CHECK(ones == 0);
    CHECK(flatlaser_hover_ago() == -1); // SteamVR left
    flatlaser_end("test");
    // a second Flat: joined again, and Flat's end leaves it from the thread
    logClear();
    ones = 0;
    pumpFor(300, 1, &ones, NULL);
    CHECK(ones >= 1);
    flatlaser_end("test");
    CHECK(logHas("SteamVR left (test;"));
    fakePrimary(0xFFFFFFFFu);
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
    if (argc > 1 && strcmp(argv[1], "thread") == 0) {
        unsetenv("MLXR_FLAT_LASER_SYNC");
        setenv("MLXR_FLAT_LASER_CHECK", "0", 1); // gamescope's pointer here is nowhere near the laser
        testThread();
        return checksDone("flatlaser_vr_thread");
    }
    setenv("MLXR_FLAT_LASER_SYNC", "1", 1); // the rules' timing driven by the test's clock
    testVr();
    testFrame();
    return checksDone("flatlaser_vr");
}
