// Moonlight XR Native, tests/m4: the Screen tab's presets and "bring here",
// Follow mode, the angular-size lock and the layout kept per PC and app
// (xr_place.c, the Screen tab's cells in xr_ui.c, xr_prefs.c's store). The
// context is the headset-free scene's, with the head pose handed to it the
// way the session's locate would. GPLv3.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "scene.h"
#include "xr_depth.h"

static float rad(float deg) { return deg * (float)M_PI / 180.0f; }

static XrQuaternionf yawPitch(float yawDeg, float pitchDeg) {
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    Vec3 right = { 1.0f, 0.0f, 0.0f };
    return quatNorm(quatMul(axisAngleQuat(up, rad(yawDeg)), axisAngleQuat(right, rad(pitchDeg))));
}

static float distFromSeat(const XrCtx* c) {
    XrVector3f p = c->screenPose.position;
    return sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
}

static void setHead(XrCtx* c, float yawDeg, float pitchDeg) {
    memset(&c->headPose, 0, sizeof(c->headPose));
    c->headPose.orientation = yawPitch(yawDeg, pitchDeg);
    c->headPoseValid = 1;
}

static float outSetting(const float* out) { return out[IN_SETTING]; }

static void freshOut(float* out) {
    memset(out, 0, sizeof(float) * IN_SLOTS);
    out[IN_SETTING] = -1.0f;
}

// The Screen tab's four rows of cells are cells, with the counts the panel draws
static void rowsAreCells(void) {
    for (int row = 0; row < COG_SCREEN_TRACK_ROWS; row++) {
        CHECK(cogRowIsTrack(COG_TAB_SCREEN, row));
    }
    for (int row = COG_SCREEN_TRACK_ROWS; row < COG_SCREEN_ROW_COUNT; row++) {
        CHECK(!cogRowIsTrack(COG_TAB_SCREEN, row));
        CHECK(cogTrackSteps(COG_TAB_SCREEN, row) == 0);
        CHECK(cogRowCells(COG_TAB_SCREEN, row) > 0);
    }
    CHECK(cogTabRowCount(COG_TAB_SCREEN) == COG_SCREEN_ROW_COUNT);
    CHECK(cogRowCells(COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == 4);
    CHECK(cogRowCells(COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP) == 3);
    CHECK(cogRowCells(COG_TAB_SCREEN, COG_SCREEN_ROW_LOCK) == 2);
    CHECK(cogRowCells(COG_TAB_SCREEN, COG_SCREEN_ROW_HEAD_LOCK) == 3 && cogOptionCells(COG_OPTION_HEAD_LOCK) == 3);
}

static void presets(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    float out[IN_SLOTS];
    // A screen off to the left and up, curved, tipped, as the presets must leave it
    Settings in = s->settings;
    in.screen_distance_cm = 300;
    in.screen_height_cm = 60;
    in.screen_azimuth_deg = 30;
    in.screen_tilt_deg = -10;
    in.screen_curve = 40;
    settings_clamp(&in);
    xrApplySettings(c, &in);
    float tilt0 = screenPitch(c);
    float curve0 = effectiveCurvature(c);
    float az0 = atan2f(-c->screenPose.position.x, -c->screenPose.position.z);
    float elev0 = asinf(c->screenPose.position.y / distFromSeat(c));
    for (int p = 0; p < LAYOUT_PRESETS; p++) {
        LayoutPreset want = layoutPresetOf(p);
        freshOut(out);
        c->poseDirty = 0;
        cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, p, out);
        CHECK_NEAR(distFromSeat(c), want.distanceCm / 100.0, 1e-3);
        CHECK_NEAR(c->screenWidth, want.widthCm / 100.0, 1e-3);
        // the way it sits, its tilt and its curve are as they were
        CHECK_NEAR(atan2f(-c->screenPose.position.x, -c->screenPose.position.z), az0, 1e-4);
        CHECK_NEAR(asinf(c->screenPose.position.y / distFromSeat(c)), elev0, 1e-4);
        CHECK_NEAR(screenPitch(c), tilt0, 1e-4);
        CHECK_NEAR(effectiveCurvature(c), curve0, 1e-4);
        // and it is saved with the placement; no setting id of its own
        CHECK(c->poseDirty);
        CHECK(outSetting(out) < 0.0f);
        CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == p);
        // the file's side of it: the placement as it would be saved reads back as the same preset
        Settings saved = in;
        float pose[POSE_VALUES] = { c->screenPose.position.x, c->screenPose.position.y, c->screenPose.position.z,
                                    c->screenPose.orientation.x, c->screenPose.orientation.y,
                                    c->screenPose.orientation.z, c->screenPose.orientation.w,
                                    c->screenWidth, c->screenRadius, c->panelCurve };
        xrPoseToSettings(pose, xrCurveSetting(c), &saved);
        CHECK(layoutPresetAt(saved.screen_distance_cm, saved.screen_width_cm) == p);
    }
    // Moved off a preset it is none of them
    cogApplySlider(c, COG_TAB_SCREEN, COG_SLIDER_DISTANCE, cogRunU(0.2f));
    CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == -1);
    scene_free(s);
}

static void bringHere(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    float out[IN_SLOTS];
    c->headPos = (XrVector3f){ 0, 0, 0 };
    float width = c->screenWidth;
    float dist0 = distFromSeat(c);
    // Nothing to go by until the head has been located
    c->headPoseValid = 0;
    CHECK(xrBringScreenHere(c) == 0);
    setHead(c, 50.0f, 10.0f);

    // From the panel's cell
    freshOut(out);
    c->poseDirty = 0;
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, COG_SCREEN_CELL_BRING, out);
    Vec3 gaze = layoutGazeDir(c->headPose.orientation);
    CHECK_NEAR(c->screenPose.position.x, gaze.x * dist0, 1e-3);
    CHECK_NEAR(c->screenPose.position.y, gaze.y * dist0, 1e-3);
    CHECK_NEAR(c->screenPose.position.z, gaze.z * dist0, 1e-3);
    CHECK_NEAR(c->screenWidth, width, 1e-6);
    CHECK(c->poseDirty);
    CHECK(outSetting(out) < 0.0f);
    // It faces the head: its forward axis points back at the seat
    Vec3 back = { 0, 0, 1 };
    Vec3 fwd = quatRotate(c->screenPose.orientation, back);
    CHECK_NEAR(atan2f(fwd.x, fwd.z), atan2f(-c->screenPose.position.x, -c->screenPose.position.z), 1e-3);

    // Head locked: the screen is where you look already, nothing moves
    XrPosef was = c->screenPose;
    c->headLockedPref = 1;
    setHead(c, -70.0f, 0.0f);
    CHECK(xrBringScreenHere(c) == 0);
    CHECK(c->screenPose.position.x == was.position.x && c->screenPose.position.z == was.position.z);
    c->headLockedPref = 0;
    // Called the way the binding does, with nothing else set up
    CHECK(xrBringScreenHere(c) == 1);
    CHECK(c->screenPose.position.x > 0.0f);   // 70 degrees to the right
    scene_free(s);
}

static void switchesAndStore(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    float out[IN_SLOTS];

    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP, 0, out);
    CHECK((int)out[IN_SETTING] == SETTING_PER_APP && (int)out[IN_SETTING_VALUE] == 0);
    CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP) == 0);
    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP, 1, out);
    CHECK((int)out[IN_SETTING] == SETTING_PER_APP && (int)out[IN_SETTING_VALUE] == 1);
    CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP) == 1);
    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP, COG_SCREEN_CELL_FORGET, out);
    CHECK((int)out[IN_SETTING] == SETTING_FORGET_LAYOUT);
    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_LOCK, 0, out);
    CHECK((int)out[IN_SETTING] == SETTING_ANGULAR_LOCK && (int)out[IN_SETTING_VALUE] == 0);
    CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_LOCK) == 0);

    // The Head locked row's third cell
    freshOut(out);
    scene_press_option(c, COG_OPTION_HEAD_LOCK, 2, out);
    CHECK((int)out[IN_SETTING] == SETTING_HEAD_LOCK && (int)out[IN_SETTING_VALUE] == 2);
    CHECK(c->followOn);
    CHECK(cogOptionValue(c, COG_OPTION_HEAD_LOCK, 0) == 2);
    CHECK(cogOptionValue(c, COG_OPTION_HEAD_LOCK, 1) == 1);
    freshOut(out);
    scene_press_option(c, COG_OPTION_HEAD_LOCK, 0, out);
    CHECK(!c->followOn && cogOptionValue(c, COG_OPTION_HEAD_LOCK, 0) == 0);

    // What gets stored
    Settings st;
    settings_defaults(&st);
    CHECK(xrStoreSetting(c, &st, SETTING_HEAD_LOCK, 2) && st.head_follow == 1 && st.head_locked == 0);
    CHECK(settings_option_cell(&st, &(SessionToggles){ 0 }, COG_OPTION_HEAD_LOCK) == 2);
    CHECK(xrStoreSetting(c, &st, SETTING_HEAD_LOCK, 1) && st.head_follow == 0 && st.head_locked == 1);
    CHECK(xrStoreSetting(c, &st, SETTING_HEAD_LOCK, 0) && st.head_follow == 0 && st.head_locked == 0);
    CHECK(xrStoreSetting(c, &st, SETTING_PER_APP, 0) && st.per_app == 0);
    CHECK(xrStoreSetting(c, &st, SETTING_PER_APP, 1) && st.per_app == 1);
    CHECK(xrStoreSetting(c, &st, SETTING_ANGULAR_LOCK, 0) && st.angular_lock == 0);
    CHECK(!xrStoreSetting(c, &st, SETTING_ANGULAR_LOCK, 0));
    // Forgetting with nothing kept changes nothing; with something kept drops it
    c->layoutHash = settings_app_hash("PC", "App");
    CHECK(!xrStoreSetting(c, &st, SETTING_FORGET_LAYOUT, 0));
    AppLayout l;
    settings_layout_snapshot(&st, &l);
    CHECK(settings_layout_store(&st, c->layoutHash, &l));
    CHECK(xrStoreSetting(c, &st, SETTING_FORGET_LAYOUT, 0) && st.layout_count == 0);
    scene_free(s);
}

// The head turns inside the leash and nothing moves; past it the screen comes
// after the gaze in about FOLLOW_EASE_SEC and stays; the screen keeps its
// distance from the head, its size and its tilt
static void follow(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    Settings* st = &s->settings;
    st->head_follow = 1;
    st->follow_leash_deg = 25;
    c->headPos = (XrVector3f){ 0, 0, 0 };
    scene_frame(s, NULL);
    CHECK(xrLayoutFrame(c, st, 1000000000LL) == 0);
    CHECK(c->followOn);
    XrPosef start = c->screenPose;
    float dist0 = distFromSeat(c);
    float width = c->screenWidth;
    float tilt = screenPitch(c);
    int64_t now = 1000000000LL;
    int64_t dt = 11111111LL;

    // 20 degrees to the side for two seconds: still
    setHead(c, 20.0f, 0.0f);
    c->poseDirty = 0;
    for (int i = 0; i < 180; i++) {
        now += dt;
        xrLayoutFrame(c, st, now);
    }
    CHECK(c->screenPose.position.x == start.position.x && c->screenPose.position.z == start.position.z);
    CHECK(!c->follow.easing && !c->poseDirty);

    // 60 degrees: it eases, and not all at once
    setHead(c, 60.0f, 0.0f);
    now += dt;
    xrLayoutFrame(c, st, now);
    CHECK(c->follow.easing);
    Vec3 gaze = layoutGazeDir(c->headPose.orientation);
    Vec3 first = { c->screenPose.position.x, c->screenPose.position.y, c->screenPose.position.z };
    first = vecNorm(first);
    CHECK(vecDot(first, gaze) < 0.99f);
    int frames = 1;
    while (c->follow.easing && frames < 200) {
        now += dt;
        xrLayoutFrame(c, st, now);
        frames++;
    }
    CHECK(!c->follow.easing);
    CHECK(frames >= 50 && frames <= 60);   // 0.6 s at 90 Hz
    Vec3 at = { c->screenPose.position.x, c->screenPose.position.y, c->screenPose.position.z };
    CHECK_NEAR(sqrtf(vecDot(at, at)), dist0, 1e-3);
    CHECK_NEAR(vecDot(vecNorm(at), gaze), 1.0, 1e-4);
    CHECK_NEAR(c->screenWidth, width, 1e-6);
    CHECK_NEAR(screenPitch(c), tilt, 1e-4);
    // landed: saved like a moved screen, then still
    CHECK(c->poseDirty);
    XrPosef landed = c->screenPose;
    c->poseDirty = 0;
    for (int i = 0; i < 90; i++) {
        now += dt;
        xrLayoutFrame(c, st, now);
    }
    CHECK(c->screenPose.position.x == landed.position.x && !c->poseDirty);

    // Not while a panel is up, locked to the head, held, or in the launcher
    setHead(c, -60.0f, 0.0f);
    c->cogOpen = 1;
    now += dt;
    xrLayoutFrame(c, st, now);
    CHECK(!c->follow.easing && c->screenPose.position.x == landed.position.x);
    c->cogOpen = 0;
    c->grabMode = GRAB_MOVE;
    now += dt;
    xrLayoutFrame(c, st, now);
    CHECK(!c->follow.easing);
    c->grabMode = GRAB_NONE;
    st->head_locked = 1;
    c->headLockedPref = 1;
    now += dt;
    xrLayoutFrame(c, st, now);
    CHECK(!c->follow.easing && !c->followOn);
    st->head_locked = 0;
    c->headLockedPref = 0;
    // and with Follow off it never starts
    st->head_follow = 0;
    now += dt;
    xrLayoutFrame(c, st, now);
    CHECK(!c->follow.easing && !c->followOn);
    // Follow on again with the head already out: it comes after it
    st->head_follow = 1;
    now += dt;
    xrLayoutFrame(c, st, now);
    CHECK(c->follow.easing);
    scene_free(s);
}

// Pushing or pulling the held screen keeps its size in the view
static void angularLock(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    Settings* st = &s->settings;
    c->headPos = (XrVector3f){ 0, 0, 0 };
    scene_frame(s, NULL);
    // a screen 2 m off and 2 m wide, held, as the grab leaves it
    c->screenPose.position = (XrVector3f){ 0, 0, -2.0f };
    c->screenWidth = 2.0f;
    c->screenRadius = 6.0f;
    c->grabMode = GRAB_MOVE;
    c->grabPush = 0.0f;
    xrLayoutFrame(c, st, 1000000000LL);
    CHECK_NEAR(c->screenWidth, 2.0, 1e-6);

    // pushed 2 m further out: the input pass has moved it to 4 m and says so
    c->screenPose.position.z = -4.0f;
    c->grabPush = 2.0f;
    xrLayoutFrame(c, st, 1011111111LL);
    CHECK_NEAR(c->screenWidth, 4.0, 1e-5);
    CHECK_NEAR(c->screenRadius, 12.0, 1e-4);
    // the angle it covers is what it was
    CHECK_NEAR(c->screenWidth / 4.0, 2.0 / 2.0, 1e-5);
    // pulled back to 3 m (a push of 1): the width is the starting width times 3 over 2
    c->screenPose.position.z = -3.0f;
    c->grabPush = 1.0f;
    xrLayoutFrame(c, st, 1022222222LL);
    CHECK_NEAR(c->screenWidth, 3.0, 1e-5);
    // let go: the width stays, and the next hold starts from it
    c->grabMode = GRAB_NONE;
    xrLayoutFrame(c, st, 1033333333LL);
    CHECK_NEAR(c->screenWidth, 3.0, 1e-5);
    CHECK(!c->lockActive);

    // moved by a hand, not pushed: untouched
    c->grabMode = GRAB_MOVE;
    c->grabPush = 0.0f;
    c->screenPose.position.z = -5.0f;
    xrLayoutFrame(c, st, 1044444444LL);
    CHECK_NEAR(c->screenWidth, 3.0, 1e-5);

    // switched off: pushing changes the distance and nothing else
    st->angular_lock = 0;
    c->screenPose.position.z = -6.0f;
    c->grabPush = 1.0f;
    xrLayoutFrame(c, st, 1055555555LL);
    CHECK_NEAR(c->screenWidth, 3.0, 1e-5);
    st->angular_lock = 1;

    // held to the widths a screen may have
    c->grabMode = GRAB_NONE;
    xrLayoutFrame(c, st, 1066666666LL);
    c->grabMode = GRAB_MOVE;
    c->screenWidth = 5.0f;
    c->screenPose.position.z = -7.9f;
    c->grabPush = 6.0f;   // from 1.9 m to 7.9 m: about 4x
    xrLayoutFrame(c, st, 1077777777LL);
    CHECK_NEAR(c->screenWidth, SCREEN_MAX_WIDTH, 1e-5);
    scene_free(s);
}

// Each PC and app keeps its own layout, found again by name
static void perApp(void) {
    Scene* sc = scene_new();
    XrCtx* c = sc->ctx;
    Settings* s = &sc->settings;
    int64_t now = 5000000000LL;
    scene_frame(sc, NULL);

    xrSetStreamIdentity("Desk PC", "Desktop");
    CHECK(xrLayoutFrame(c, s, now) == 0);
    CHECK(c->layoutHash == settings_app_hash("Desk PC", "Desktop"));
    CHECK(s->layout_count == 0);

    // The user lays the screen out for the desktop: the placement lands in the
    // settings (the session does that from the pose), and a moment later it is kept
    s->screen_distance_cm = 120;
    s->screen_width_cm = 160;
    s->stereo = 0;
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0);
    now += 400000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0);   // still inside the debounce
    s->screen_height_cm = 20;   // a drag still going moves the end of it on
    now += 500000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0);
    now += 800000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1);
    CHECK(s->layout_count == 1);
    const AppLayout* kept = settings_layout_find(s, c->layoutHash);
    CHECK(kept != NULL && kept->distance_cm == 120 && kept->width_cm == 160 && kept->height_cm == 20);
    CHECK(kept->stereo == 0);
    now += 2000000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0);   // once only

    // Another app starts from what is in force, and is kept on its own
    xrSetStreamIdentity("Desk PC", "Cyberpunk 2077");
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0);
    CHECK(s->screen_distance_cm == 120);
    s->screen_distance_cm = 400;
    s->screen_width_cm = 500;
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    now += 900000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1);
    CHECK(s->layout_count == 2);

    // Back to the first: its layout is put back in the settings and the screen
    xrSetStreamIdentity("Desk PC", "Desktop");
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1);
    CHECK(s->screen_distance_cm == 120 && s->screen_width_cm == 160 && s->screen_height_cm == 20);
    CHECK_NEAR(c->screenWidth, 1.6, 1e-5);
    CHECK_NEAR(distFromSeat(c), sqrtf(1.2f * 1.2f), 0.05);
    CHECK_NEAR(c->screenPose.position.y, 0.20, 1e-3);
    // it is not kept again for having been put back
    now += 2000000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0);
    CHECK(s->layout_count == 2);

    // Switching before the debounce is up still keeps the last change
    s->screen_distance_cm = 180;
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    xrSetStreamIdentity("Desk PC", "Cyberpunk 2077");
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1);
    CHECK(settings_layout_find(s, settings_app_hash("Desk PC", "Desktop"))->distance_cm == 180);
    CHECK(s->screen_distance_cm == 400);

    // Forget: this app's layout goes, the screen stays where it is, and nothing is kept until it changes
    CHECK(xrStoreSetting(c, s, SETTING_FORGET_LAYOUT, 0));
    CHECK(s->layout_count == 1 && s->screen_distance_cm == 400);
    for (int i = 0; i < 6; i++) {
        now += 500000000LL;
        CHECK(xrLayoutFrame(c, s, now) == 0);
    }
    CHECK(s->layout_count == 1);
    s->screen_distance_cm = 410;
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    now += 900000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1 && s->layout_count == 2);

    // Switched off: nothing is kept and nothing is put back
    s->per_app = 0;
    int count = s->layout_count;
    s->screen_distance_cm = 250;
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    now += 2000000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0 && s->layout_count == count);
    xrSetStreamIdentity("Desk PC", "Desktop");
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0 && s->screen_distance_cm == 250);
    s->per_app = 1;

    // No app, nothing to key by
    xrSetStreamIdentity("Desk PC", "");
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    CHECK(c->layoutHash == 0);
    s->screen_distance_cm = 260;
    now += 2000000000LL;
    xrLayoutFrame(c, s, now);
    now += 2000000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0 && s->layout_count == count);
    scene_free(sc);
}

// PLAN 4b.6: the zoom and the pan are part of the layout kept per PC and app
static void zoomMemory(void) {
    Scene* sc = scene_new();
    XrCtx* c = sc->ctx;
    Settings* s = &sc->settings;
    int64_t now = 5000000000LL;
    scene_frame(sc, NULL);
    CHECK(c->zoomPct == 100 && c->zoomX == 50 && c->zoomY == 50);

    xrSetStreamIdentity("Desk PC", "Desktop");
    CHECK(xrLayoutFrame(c, s, now) == 0);
    // Zoom in on the top right corner of the desktop, three presses aimed at it
    c->zoomHitValid = 1;
    c->zoomHitU = 1.0f;
    c->zoomHitV = 0.0f;
    for (int i = 0; i < 4; i++) CHECK(xrZoomStep(c, 1) == 1);
    CHECK(c->zoomPct == 200 && c->zoomX == 100 && c->zoomY == 0);
    // The settings take it on the next frame (and want saving), then it is kept after the debounce
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1);
    CHECK(s->zoom == 200 && s->zoom_x == 100 && s->zoom_y == 0);
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0);
    now += 900000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1 && s->layout_count == 1);
    const AppLayout* kept = settings_layout_find(s, c->layoutHash);
    CHECK(kept != NULL && kept->zoom == 200 && kept->zoom_x == 100 && kept->zoom_y == 0);
    // The pointer at the screen's corner is the desktop's corner, and the middle is the middle of that corner part
    float u = 1.0f, v = 0.0f;
    xrDepthPointerUv(c, &u, &v);
    CHECK_NEAR(u, 1.0, 1e-5);
    CHECK_NEAR(v, 0.0, 1e-5);
    u = 0.5f;
    v = 0.5f;
    xrDepthPointerUv(c, &u, &v);
    CHECK_NEAR(u, 0.75, 1e-5);
    CHECK_NEAR(v, 0.25, 1e-5);
    // The file has it, and reads back the same
    char* text = settings_to_text(s);
    CHECK(strstr(text, "zoom = 200") != NULL && strstr(text, "zoom_x = 100") != NULL);
    Settings back;
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    free(text);
    const AppLayout* again = settings_layout_find(&back, c->layoutHash);
    CHECK(again != NULL && again->zoom == 200 && again->zoom_x == 100 && again->zoom_y == 0);
    CHECK(back.zoom == 200 && back.zoom_x == 100 && back.zoom_y == 0);

    // Another app: it starts from what is in force; zoomed back out it is kept as the whole picture
    xrSetStreamIdentity("Desk PC", "Video Player");
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    CHECK(c->zoomPct == 200);
    CHECK(xrZoomStep(c, 0) == 1);
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    now += 900000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1 && s->layout_count == 2);
    CHECK(settings_layout_find(s, c->layoutHash)->zoom == 100);
    CHECK(c->zoomPct == 100 && s->zoom == 100);

    // Back to the desktop: its zoom and place are put back in the settings and the context, and the picture
    xrSetStreamIdentity("Desk PC", "Desktop");
    now += 100000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 1);
    CHECK(c->zoomPct == 200 && c->zoomX == 100 && c->zoomY == 0);
    CHECK(s->zoom == 200 && s->zoom_x == 100 && s->zoom_y == 0);
    now += 2000000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0 && s->layout_count == 2);   // not kept again for having been put back

    // Quitting right after a press still keeps it: the next app's identity writes what was pending
    CHECK(xrZoomStep(c, 1) == 1 && c->zoomPct == 250);
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    xrSetStreamIdentity("Desk PC", "Video Player");
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    CHECK(settings_layout_find(s, settings_app_hash("Desk PC", "Desktop"))->zoom == 250);
    CHECK(c->zoomPct == 100);

    // Forget drops the app's entry and the zoom stays in force; per app off keeps nothing and puts nothing back
    CHECK(xrStoreSetting(c, s, SETTING_FORGET_LAYOUT, 0));
    CHECK(s->layout_count == 1 && c->zoomPct == 100);
    s->per_app = 0;
    xrSetStreamIdentity("Desk PC", "Desktop");
    now += 100000000LL;
    xrLayoutFrame(c, s, now);
    CHECK(c->zoomPct == 100);
    xrZoomStep(c, 1);
    now += 2000000000LL;
    xrLayoutFrame(c, s, now);
    now += 2000000000LL;
    CHECK(xrLayoutFrame(c, s, now) == 0 && s->layout_count == 1 && s->zoom == 125);
    s->per_app = 1;

    // The settings' limits: the file's values are held to range
    Settings wild;
    settings_defaults(&wild);
    settings_from_text(&wild, "[display]\nzoom = 900\nzoom_x = -5\nzoom_y = 300\n", NULL);
    CHECK(wild.zoom == 400 && wild.zoom_x == 0 && wild.zoom_y == 100);
    xrApplySettings(c, &wild);
    CHECK(c->zoomPct == 400 && c->zoomX == 0 && c->zoomY == 100);
    Settings out = wild;
    out.zoom = 100;
    xrSettingsFromCtx(c, &out);
    CHECK(out.zoom == 400 && out.zoom_x == 0 && out.zoom_y == 100);
    scene_free(sc);
}

// The screen's whole placement, to compare one with another exactly
typedef struct {
    XrPosef pose;
    float width, radius, curve;
} Placement;

static Placement placementOf(const XrCtx* c) {
    Placement p = { c->screenPose, c->screenWidth, c->screenRadius, c->panelCurve };
    return p;
}

static int samePlacement(Placement a, Placement b) {
    return memcmp(&a.pose, &b.pose, sizeof(a.pose)) == 0 && a.width == b.width && a.radius == b.radius
        && a.curve == b.curve;
}

// The placement a Screen tab cell gives from where the screen is now
static Placement cellResult(XrCtx* c, int preset) {
    Placement was = placementOf(c);
    float out[IN_SLOTS];
    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, preset, out);
    Placement got = placementOf(c);
    c->screenPose = was.pose;
    c->screenWidth = was.width;
    c->screenRadius = was.radius;
    c->panelCurve = was.curve;
    return got;
}

// The bar's Bring here button, as its press calls it: from anywhere but Desk it
// remembers the placement and applies Desk exactly as the Desk cell does; at
// Desk it puts that placement back exactly, or applies Cinema as the Cinema
// cell does when none is remembered. The head plays no part. The remembered
// placement is kept in the settings; nothing moves in a room or head locked.
static void bringHereSwitch(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    // A screen off to the left and up, curved, tipped and rolled, as the owner may have put it
    Settings in = s->settings;
    in.screen_distance_cm = 300;
    in.screen_height_cm = 60;
    in.screen_azimuth_deg = 30;
    in.screen_tilt_deg = -10;
    in.screen_rotate_deg = 4;
    in.screen_curve = 40;
    in.screen_width_cm = 330;
    settings_clamp(&in);
    xrApplySettings(c, &in);
    CHECK(!c->bringBackValid);
    Placement far0 = placementOf(c);
    // the head looks somewhere else entirely, and is not there at all for one press: neither matters
    setHead(c, -70.0f, 35.0f);

    // Desk from anywhere: exactly the Desk cell's result, and the placement before it remembered
    Placement deskCell = cellResult(c, LAYOUT_PRESET_DESK);
    c->poseDirty = 0;
    CHECK(xrBringHereToggle(c) == BRING_TO_DESK);
    CHECK(c->poseDirty);
    CHECK(samePlacement(placementOf(c), deskCell));
    CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == LAYOUT_PRESET_DESK);
    CHECK(c->bringBackValid && memcmp(&c->bringBackPose, &far0.pose, sizeof(far0.pose)) == 0
          && c->bringBackWidth == far0.width && c->bringBackRadius == far0.radius && c->bringBackCurve == far0.curve);

    // At Desk: back exactly where it was (not re-centred where the head looks)
    c->headPoseValid = 0;
    CHECK(xrBringHereToggle(c) == BRING_BACK);
    CHECK(samePlacement(placementOf(c), far0));
    setHead(c, 20.0f, 0.0f);
    // and the switch goes on: Desk, back, Desk
    CHECK(xrBringHereToggle(c) == BRING_TO_DESK && samePlacement(placementOf(c), deskCell));
    CHECK(xrBringHereToggle(c) == BRING_BACK && samePlacement(placementOf(c), far0));

    // The remembered placement goes into the settings beside the screen's, in the screen's own units
    CHECK(xrBringHereToggle(c) == BRING_TO_DESK);
    Settings st = s->settings;
    xrSettingsFromCtx(c, &st);
    CHECK(st.screen_back_distance_cm == in.screen_distance_cm && st.screen_back_height_cm == in.screen_height_cm
          && st.screen_back_azimuth_deg == in.screen_azimuth_deg && st.screen_back_tilt_deg == in.screen_tilt_deg
          && st.screen_back_rotate_deg == in.screen_rotate_deg && st.screen_back_curve == in.screen_curve
          && st.screen_back_width_cm == in.screen_width_cm);
    CHECK(layoutPresetAt(st.screen_distance_cm, st.screen_width_cm) == LAYOUT_PRESET_DESK);
    // and survives the file: written, read back, and a restart (a fresh context from it) goes back there
    char* text = settings_to_text(&st);
    CHECK(text != NULL && strstr(text, "back_width_cm = 330") != NULL);
    Settings reread;
    settings_defaults(&reread);
    settings_from_text(&reread, text ? text : "", NULL);
    free(text);
    Scene* s2 = scene_new();
    XrCtx* c2 = s2->ctx;
    xrApplySettings(c2, &reread);
    CHECK(c2->bringBackValid);
    CHECK(cogCellInForce(c2, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == LAYOUT_PRESET_DESK);
    CHECK(xrBringHereToggle(c2) == BRING_BACK);
    Settings fromFile = reread;
    xrSettingsFromCtx(c2, &fromFile);
    CHECK(fromFile.screen_distance_cm == in.screen_distance_cm && fromFile.screen_height_cm == in.screen_height_cm
          && fromFile.screen_azimuth_deg == in.screen_azimuth_deg && fromFile.screen_tilt_deg == in.screen_tilt_deg
          && fromFile.screen_rotate_deg == in.screen_rotate_deg && fromFile.screen_curve == in.screen_curve
          && fromFile.screen_width_cm == in.screen_width_cm);
    scene_free(s2);

    // Cinema when nothing is remembered: a file without the keys (or with the old far_distance_cm and
    // far_width_cm, which load as unknown keys), at Desk, goes to exactly what the Cinema cell gives
    Settings old;
    settings_defaults(&old);
    SettingsLoadInfo info;
    memset(&info, 0, sizeof info);
    settings_from_text(&old, "[screen]\ndistance_cm = 120\nwidth_cm = 160\nfar_distance_cm = 250\nfar_width_cm = 300\n", &info);
    CHECK(old.screen_back_width_cm == 0 && info.unknown == 2);
    Scene* s3 = scene_new();
    XrCtx* c3 = s3->ctx;
    xrApplySettings(c3, &old);
    CHECK(!c3->bringBackValid);
    CHECK(xrScreenPresetNow(c3) == LAYOUT_PRESET_DESK);
    Placement cinemaCell = cellResult(c3, LAYOUT_PRESET_CINEMA);
    CHECK(xrBringHereToggle(c3) == BRING_TO_CINEMA);
    CHECK(samePlacement(placementOf(c3), cinemaCell));
    CHECK(cogCellInForce(c3, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == LAYOUT_PRESET_CINEMA);
    // from Cinema the next press remembers it and goes to Desk, and the one after comes back to Cinema
    Placement cinema = placementOf(c3);
    CHECK(xrBringHereToggle(c3) == BRING_TO_DESK);
    CHECK(xrBringHereToggle(c3) == BRING_BACK && samePlacement(placementOf(c3), cinema));
    scene_free(s3);

    // A move while at Desk that takes it off the preset: the next press remembers that new placement and
    // goes to Desk, and the one after comes back to it, not to the older one
    CHECK(xrScreenPresetNow(c) == LAYOUT_PRESET_DESK);
    cogApplySlider(c, COG_TAB_SCREEN, COG_SLIDER_DISTANCE, cogRunU(0.6f));
    c->screenPose.position.y += 0.25f;
    CHECK(xrScreenPresetNow(c) != LAYOUT_PRESET_DESK);
    Placement moved = placementOf(c);
    Placement deskFromMoved = cellResult(c, LAYOUT_PRESET_DESK);
    CHECK(xrBringHereToggle(c) == BRING_TO_DESK && samePlacement(placementOf(c), deskFromMoved));
    CHECK(xrBringHereToggle(c) == BRING_BACK && samePlacement(placementOf(c), moved));
    CHECK(!samePlacement(moved, far0));

    // Nothing moves head locked
    c->headLockedPref = 1;
    Placement was = placementOf(c);
    CHECK(xrBringHereToggle(c) == -1);
    CHECK(samePlacement(placementOf(c), was));
    c->headLockedPref = 0;
    scene_free(s);
}

// Native (lane aspect-ratio): a picture of another shape keeps the screen's height and changes its width; the
// size (the Size row, the presets, width_cm) stays that of a 16:9 picture of the same height, so the file and
// the presets are the same for every shape and switching back gives the screen it had
static void aspectKeepsHeight(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    float out[IN_SLOTS];
    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, LAYOUT_PRESET_COUCH, out);
    float w169 = c->screenWidth, h169 = w169 * (float)c->videoHeight / (float)c->videoWidth;
    float r169 = c->screenRadius;
    CHECK(c->videoWidth == 2560 && c->videoHeight == 1440);
    CHECK_NEAR(xrScreenWidthScale(c), 1.0, 1e-6);
    // a 3440x1440 stream: the same height, 43/32 as wide, the same curve
    xrPictureShapeChanged(c, 3440, 1440);
    c->videoWidth = 3440;
    c->videoHeight = 1440;
    CHECK_NEAR(c->screenWidth * (float)c->videoHeight / (float)c->videoWidth, h169, 1e-4);
    CHECK_NEAR(c->screenWidth, w169 * 3440.0 / 2560.0, 1e-4);
    CHECK_NEAR(c->screenRadius, r169, 1e-6);
    // it is still the Couch preset, the Size track has not moved and the file keeps the 16:9 size
    CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == LAYOUT_PRESET_COUCH);
    Settings saved = s->settings;
    xrSettingsFromCtx(c, &saved);
    CHECK(saved.screen_width_cm == layoutPresetOf(LAYOUT_PRESET_COUCH).widthCm);
    CHECK_NEAR(cogSliderValue(c, COG_TAB_SCREEN, COG_SLIDER_SIZE),
               (w169 - SCREEN_MIN_WIDTH) / (SCREEN_MAX_WIDTH - SCREEN_MIN_WIDTH), 1e-4);
    // a preset picked now is the same height as at 16:9
    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, LAYOUT_PRESET_CINEMA, out);
    CHECK_NEAR(c->screenWidth * 1440.0f / 3440.0f, layoutPresetOf(LAYOUT_PRESET_CINEMA).widthCm / 100.0 * 9.0 / 16.0, 1e-3);
    CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == LAYOUT_PRESET_CINEMA);
    // the size row's drag sets the size, the picture keeps its shape
    cogApplySlider(c, COG_TAB_SCREEN, COG_SLIDER_SIZE, cogRunU(0.5f));
    CHECK_NEAR(c->screenWidth, (SCREEN_MIN_WIDTH + 0.5f * (SCREEN_MAX_WIDTH - SCREEN_MIN_WIDTH)) * 3440.0f / 2560.0f, 1e-4);
    CHECK_NEAR(cogSliderValue(c, COG_TAB_SCREEN, COG_SLIDER_SIZE), 0.5, 1e-4);
    // a grab let go at 21:9 hands config.ini the Size, not the real width (1.3.3 dev build: 8 m saved as Size 800
    // beside width_cm 800, so the next start showed 10.75 m)
    {
        float pose[10];
        xrScreenPoseOut(c, pose);
        CHECK_NEAR(pose[7] * xrScreenWidthScale(c), c->screenWidth, 1e-4);
        Settings fromGrab = s->settings;
        xrPoseToSettings(pose, 0.0f, &fromGrab);
        CHECK(abs(fromGrab.screen_width_cm - (int)lroundf(c->screenWidth / xrScreenWidthScale(c) * 100.0f)) <= 1);
        // near the 8 m cap: a real 8 m is Size 595, written back as width_cm 800 and size_cm 595
        float was = c->screenWidth;
        c->screenWidth = 8.0f;
        xrScreenPoseOut(c, pose);
        settings_defaults(&fromGrab);
        settings_screen_picture(&fromGrab, 3440, 1440);
        xrPoseToSettings(pose, 0.0f, &fromGrab);
        CHECK(fromGrab.screen_width_cm == 595);
        char* text = settings_to_text(&fromGrab);
        Settings file;
        settings_defaults(&file);
        settings_from_text(&file, text, NULL);
        free(text);
        CHECK(file.screen_width_cm == 800 && file.screen_size_cm == 595);
        c->screenWidth = was;
    }
    // a session that starts in 21:9 puts the saved size back at the same height
    xrSettingsFromCtx(c, &saved);
    Scene* s2 = scene_new();
    XrCtx* c2 = s2->ctx;
    c2->videoWidth = 3440;
    c2->videoHeight = 1440;
    xrApplySettings(c2, &saved);
    CHECK_NEAR(c2->screenWidth, c->screenWidth, 2e-3);
    // and back to 16:9: the width it had at that size before
    float size = c->screenWidth / xrScreenWidthScale(c);
    xrPictureShapeChanged(c, 2560, 1440);
    c->videoWidth = 2560;
    c->videoHeight = 1440;
    CHECK_NEAR(c->screenWidth, size, 1e-4);
    // a super ultrawide 32:9 picture is twice as wide at the same height, held at 8 m (Size 4.4 is 8.8 m); 4:3
    // three quarters of the Size it then has
    CHECK(size > 4.0f);
    xrPictureShapeChanged(c, 5120, 1440);
    CHECK_NEAR(c->screenWidth, SCREEN_MAX_WIDTH, 1e-4);
    c->videoWidth = 5120;
    xrPictureShapeChanged(c, 1600, 1200);
    CHECK_NEAR(c->screenWidth, 0.75f * SCREEN_MAX_WIDTH / 2.0f, 1e-4);
    scene_free(s2);
    scene_free(s);
}

// Native (lane aspect-ratio): the screen is never wider than 8 m, what config.ini's width_cm can say, at any shape.
// The 1.3.3 candidate showed Size 800 saved at 16:9 10.75 m wide at 21:9, then 8 m the start after. Every way the
// width is set holds it: a start, the picture changing shape, the Size row, the presets, the angular lock and a
// corner pulled out; a normal Size is the same at every shape.
static XrPosef aimFrom(Vec3 from, Vec3 target) {
    Vec3 d = vecNorm(vecSub(target, from));
    Vec3 z = { -d.x, -d.y, -d.z };
    Vec3 up = { 0, 1, 0 };
    Vec3 x = vecNorm(vecCross(up, z));
    Vec3 y = vecCross(z, x);
    XrPosef p = { quatFromBasis(x, y, z), { from.x, from.y, from.z } };
    return p;
}

static void shape(XrCtx* c, int w, int h) {
    xrPictureShapeChanged(c, w, h);
    c->videoWidth = w;
    c->videoHeight = h;
}

static void wideHeldAt8m(void) {
    static const int SHAPES[][2] = { { 1600, 1200 }, { 2560, 1440 }, { 1920, 1200 }, { 3440, 1440 }, { 5120, 1440 } };
    float out[IN_SLOTS];
    for (int i = 0; i < (int)(sizeof SHAPES / sizeof SHAPES[0]); i++) {
        int w = SHAPES[i][0], h = SHAPES[i][1];
        // the start (main.c's order): Size 800 saved at 16:9, the Size from the file at this picture, the session
        Scene* s = scene_new();
        XrCtx* c = s->ctx;
        Settings in;
        settings_defaults(&in);
        settings_from_text(&in, "[screen]\ndistance_cm = 477\nwidth_cm = 800\nsize_cm = 800\nsize_shape = 2560x1440\n", NULL);
        settings_screen_picture(&in, w, h);
        shape(c, w, h);
        xrApplySettings(c, &in);
        float k = xrScreenWidthScale(c);
        CHECK_NEAR(c->screenWidth, fminf(SCREEN_MAX_WIDTH, SCREEN_MAX_WIDTH * k), 0.01);   // 4:3 6 m, 21:9 8 m
        // saved, and the next start: the same screen
        Settings saved = in;
        xrSettingsFromCtx(c, &saved);
        char* text = settings_to_text(&saved);
        Settings next;
        settings_defaults(&next);
        settings_from_text(&next, text, NULL);
        free(text);
        CHECK(settings_screen_picture(&next, w, h) == 0);
        Scene* s2 = scene_new();
        shape(s2->ctx, w, h);
        xrApplySettings(s2->ctx, &next);
        CHECK_NEAR(s2->ctx->screenWidth, c->screenWidth, 0.01);
        scene_free(s2);
        // the Size row at its end, and at 3 m
        cogApplySlider(c, COG_TAB_SCREEN, COG_SLIDER_SIZE, cogRunU(1.0f));
        CHECK_NEAR(c->screenWidth, fminf(SCREEN_MAX_WIDTH, SCREEN_MAX_WIDTH * k), 1e-4);
        cogApplySlider(c, COG_TAB_SCREEN, COG_SLIDER_SIZE,
                       cogRunU((3.0f - SCREEN_MIN_WIDTH) / (SCREEN_MAX_WIDTH - SCREEN_MIN_WIDTH)));
        CHECK_NEAR(c->screenWidth, 3.0f * k, 1e-3);
        // the presets: Cinema's 5 m Size is 10 m at 32:9, held at 8; the others as they are
        for (int p = 0; p < LAYOUT_PRESETS; p++) {
            freshOut(out);
            cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, p, out);
            CHECK_NEAR(c->screenWidth, fminf(SCREEN_MAX_WIDTH, layoutPresetOf(p).widthCm / 100.0f * k), 1e-3);
        }
        scene_free(s);
    }

    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    Settings* st = &s->settings;
    // the picture changing shape: Size 8 at 16:9, then 21:9 and 32:9 at 8 m; back to 16:9 the Size it was held at
    c->screenWidth = 8.0f;
    shape(c, 3440, 1440);
    CHECK_NEAR(c->screenWidth, SCREEN_MAX_WIDTH, 1e-4);
    shape(c, 5120, 1440);
    CHECK_NEAR(c->screenWidth, SCREEN_MAX_WIDTH, 1e-4);
    shape(c, 2560, 1440);
    CHECK_NEAR(c->screenWidth, 4.0f, 1e-4);
    // a real 8 m handed back where 800 / k is not whole (3840x1600, k 1.35: 592.6) is Size 592, under 8 m
    shape(c, 3840, 1600);
    {
        float pose[10];
        c->screenWidth = SCREEN_MAX_WIDTH;
        xrScreenPoseOut(c, pose);
        Settings fromGrab;
        settings_defaults(&fromGrab);
        settings_screen_picture(&fromGrab, 3840, 1600);
        xrPoseToSettings(pose, 0.0f, &fromGrab);
        CHECK(fromGrab.screen_width_cm == 592);
    }
    // the angular lock at 21:9: pushed far, 8 m, not 10.75
    shape(c, 3440, 1440);
    c->headPos = (XrVector3f){ 0, 0, 0 };
    scene_frame(s, NULL);
    c->screenPose.position = (XrVector3f){ 0, 0, -2.0f };
    c->screenWidth = 5.0f;
    c->screenRadius = 6.0f;
    c->grabMode = GRAB_MOVE;
    c->grabPush = 0.0f;
    xrLayoutFrame(c, st, 1000000000LL);
    c->screenPose.position.z = -6.0f;
    c->grabPush = 4.0f;   // 3x: 15 m
    xrLayoutFrame(c, st, 1011111111LL);
    CHECK_NEAR(c->screenWidth, SCREEN_MAX_WIDTH, 1e-5);
    c->grabMode = GRAB_NONE;
    xrLayoutFrame(c, st, 1022222222LL);
    // a corner pulled far out at 21:9: 8 m, not 10.75
    c->kbOpen = 0;
    c->panelCurve = 0.0f;
    memset(&c->screenPose, 0, sizeof(c->screenPose));
    c->screenPose.orientation.w = 1.0f;
    c->screenPose.position.z = -5.0f;
    c->screenWidth = 7.0f;
    c->screenRadius = 20.0f;
    const Vec3 hand = { 0.25f, -0.35f, -0.3f };
    float side = cornerSide(c);
    float ph = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
    Vec3 corner = { -c->screenWidth * 0.5f - side * 0.25f, -ph * 0.5f - side * 0.25f, -5.0f };
    XrPosef aim = aimFrom(hand, corner);
    CHECK(xrGrabStepAt(c, aim, 0, 0, 0.0f) == HOVER_CORNER);
    xrGrabStepAt(c, aim, 0, 1, 0.0f);
    CHECK(c->grabMode == GRAB_RESIZE);
    Vec3 far = { corner.x - 6.0f, corner.y - 2.5f, -5.0f };
    xrGrabStepAt(c, aimFrom(hand, far), 0, 1, 0.0f);
    CHECK_NEAR(c->screenWidth, SCREEN_MAX_WIDTH, 1e-4);
    // and pulled in to a normal size: the width it is pulled to
    Vec3 in = { -2.0f, -0.8f, -5.0f };
    xrGrabStepAt(c, aimFrom(hand, in), 0, 1, 0.0f);
    CHECK(c->screenWidth > 3.0f && c->screenWidth < 6.0f);
    xrGrabStepAt(c, aimFrom(hand, in), 0, 0, 0.0f);
    CHECK(c->grabMode == GRAB_NONE);
    scene_free(s);
}

// A room's wall fit is the room's: nothing a grab lets go of in a room hands it to config.ini as the user's
// placement, and leaving the room puts the user's screen back (the 1.3.3 test: Home Theater's 3.6 m wall at
// 21:9 was kept as the app's layout, 268 cm, and the screen came back from the room that size)
static void roomFitNotSaved(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    xrPictureShapeChanged(c, 3440, 1440);
    c->videoWidth = 3440;
    c->videoHeight = 1440;
    Settings in = s->settings;
    in.screen_distance_cm = 477;
    in.screen_width_cm = 595;   // the Size of an 8 m 21:9 screen
    settings_clamp(&in);
    xrApplySettings(c, &in);
    XrPosef userPose = c->screenPose;
    float userWidth = c->screenWidth, userRadius = c->screenRadius;
    CHECK_NEAR(userWidth, 5.95f * xrScreenWidthScale(c), 1e-3);
    // the room on: it hangs the picture on its wall
    applyRoomPlacement(c, 1, 1440.0f / 3440.0f, 0);
    CHECK(c->roomHoldingScreen);
    c->screenWidth = 3.60f;   // the wall's fit, as the room's frames set it
    c->screenPose.position.z = -4.15f;
    // a grab let go in the room (a corner, focus lost, the hands locked): the user's placement, not the wall's
    float pose[10];
    xrScreenPoseOut(c, pose);
    CHECK_NEAR(pose[7] * xrScreenWidthScale(c), userWidth, 1e-4);
    CHECK_NEAR(pose[2], userPose.position.z, 1e-5);
    CHECK_NEAR(pose[8], userRadius, 1e-5);
    Settings saved = s->settings;
    xrPoseToSettings(pose, 0.0f, &saved);
    CHECK(saved.screen_width_cm == 595 && saved.screen_distance_cm == 477);
    // the room off: the user's screen back, the same size and distance
    applyRoomPlacement(c, 0, 1440.0f / 3440.0f, 0);
    CHECK(!c->roomHoldingScreen);
    CHECK_NEAR(c->screenWidth, userWidth, 1e-5);
    CHECK_NEAR(c->screenPose.position.z, userPose.position.z, 1e-5);
    CHECK_NEAR(c->screenRadius, userRadius, 1e-5);
    // and what a grab then hands back is that screen
    xrScreenPoseOut(c, pose);
    xrPoseToSettings(pose, 0.0f, &saved);
    CHECK(saved.screen_width_cm == 595 && saved.screen_distance_cm == 477);
    scene_free(s);
}

// Native (lane picture-160): a full size pair with its 3D switched off is the whole frame, 32:9, and back is the
// eye's 16:9: the screen, what waits behind a room, Bring here's and config.ini come out as they were, even where
// the whole frame's screen is held at 8 m
static void pairSwitch(void) {
    static const struct { int source, fw, fh, ow, oh; } PAIRS[] = {
        { STEREO_SOURCE_SBS, 3840, 1080, 1920, 1080 }, { STEREO_SOURCE_TB, 1920, 2160, 1920, 1080 },
        { STEREO_SOURCE_SBS, 6880, 1440, 3440, 1440 }, { STEREO_SOURCE_TB, 3440, 2880, 3440, 1440 },
    };
    float out[IN_SLOTS];
    for (int i = 0; i < 4; i++) {
        Scene* s = scene_new();
        XrCtx* c = s->ctx;
        c->stereoMode = DEPTH_MODE_SBS;
        c->stereoSource = PAIRS[i].source;
        c->sbsFull = 1;
        c->stereoLive = 1;
        int fw = PAIRS[i].fw, fh = PAIRS[i].fh;
        xrPictureShape(c, fw, fh);
        CHECK(c->videoWidth == PAIRS[i].ow && c->videoHeight == PAIRS[i].oh && !xrPictureShapeStale(c, fw, fh));
        freshOut(out);
        cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, LAYOUT_PRESET_CINEMA, out);
        c->bringBackValid = 1;
        c->bringBackPose = c->screenPose;
        c->bringBackWidth = 6.5f;
        c->bringBackRadius = c->screenRadius;
        c->bringBackCurve = 0.0f;
        float width = c->screenWidth, height = width * (float)c->videoHeight / (float)c->videoWidth;
        Settings on = s->settings, off;
        settings_screen_picture(&on, c->videoWidth, c->videoHeight);
        on.layout_count = 1;
        on.layouts[0].width_cm = 590;
        xrSettingsFromCtx(c, &on);
        off = on;
        for (int turn = 0; turn < 3; turn++) {
            c->stereoLive = 0;
            CHECK(xrPictureShapeStale(c, fw, fh) && xrPictureShape(c, fw, fh) && !xrPictureShapeStale(c, fw, fh));
            CHECK(c->videoWidth == fw && c->videoHeight == fh);
            CHECK(c->screenWidth <= SCREEN_MAX_WIDTH + 1e-4f);
            float k = (float)fw / (float)fh;
            if (height * k < SCREEN_MAX_WIDTH) CHECK_NEAR(c->screenWidth / k, height, 1e-4);   // the same height
            // saved with the 3D off, as the session does
            int bw, bh;
            xrPictureBase(c, &bw, &bh);
            CHECK(bw == PAIRS[i].ow && bh == PAIRS[i].oh);
            settings_screen_picture_now(&off, bw, bh);
            xrSettingsFromCtx(c, &off);
            CHECK(off.screen_width_cm == on.screen_width_cm && off.screen_back_width_cm == on.screen_back_width_cm);
            CHECK(off.layouts[0].width_cm == on.layouts[0].width_cm);
            CHECK(cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == LAYOUT_PRESET_CINEMA);
            c->stereoLive = 1;
            CHECK(xrPictureShape(c, fw, fh));
            CHECK_NEAR(c->screenWidth, width, 1e-4);
            CHECK_NEAR(c->bringBackWidth, 6.5, 1e-4);
        }
        char* a = settings_to_text(&on);
        char* b = settings_to_text(&off);
        CHECK(strcmp(a, b) == 0);
        free(a);
        free(b);
        // A half size pair is the frame's shape either way: nothing moves
        c->sbsFull = 0;
        xrPictureShape(c, 1920, 1080);
        float half = c->screenWidth;
        c->stereoLive = 0;
        CHECK(!xrPictureShape(c, 1920, 1080) && c->screenWidth == half);
        // Sized by hand while the whole pair is up: that is the screen from then on
        c->sbsFull = 1;
        xrPictureShape(c, fw, fh);
        c->screenWidth = 3.0f;
        scene_frame(s, NULL);
        xrLayoutFrame(c, &s->settings, 1000000000LL);
        float size = xrScreenSize(c, SCREEN_SLOT_SHOWN);
        CHECK_NEAR(size, 3.0f / xrScreenWidthScale(c), 1e-4);
        c->stereoLive = 1;
        xrPictureShape(c, fw, fh);
        CHECK_NEAR(c->screenWidth / xrScreenWidthScale(c), size, 1e-3);
        scene_free(s);
    }
    // In a room: the wall takes the new shape in the same call, and the user's screen waits unchanged
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    c->stereoMode = DEPTH_MODE_SBS;
    c->stereoSource = STEREO_SOURCE_SBS;
    c->sbsFull = c->stereoLive = 1;
    xrPictureShape(c, 3840, 1080);
    c->screenWidth = 6.0f;
    c->roomOverride = ROOM_STYLE_THEATER;
    applyRoomPlacement(c, ROOM_STYLE_THEATER, 9.0f / 16.0f, 0);
    float wall = c->screenWidth;
    c->stereoLive = 0;
    xrPictureShape(c, 3840, 1080);
    float hung = c->screenWidth;
    applyRoomPlacement(c, ROOM_STYLE_THEATER, 1080.0f / 3840.0f, 0);
    CHECK(c->screenWidth == hung);
    c->stereoLive = 1;
    xrPictureShape(c, 3840, 1080);
    CHECK_NEAR(c->screenWidth, wall, 1e-5);
    c->stereoLive = 0;
    xrPictureShape(c, 3840, 1080);
    applyRoomPlacement(c, 0, 1080.0f / 3840.0f, 0);
    c->stereoLive = 1;
    xrPictureShape(c, 3840, 1080);
    CHECK_NEAR(c->screenWidth, 6.0, 1e-4);
    scene_free(s);
}

static const XrCompositionLayerQuad* pictureQuad(Scene* s) {
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.swapchain == s->ctx->swapchain) return q;
    }
    return NULL;
}

// Native (lane picture-160): [screen] crop_*, taken from the settings as they change: the quad reads the part left
// and has its shape at the same height, the pointer and the zoom are inside it, on the uncropped PC picture, no
// layer comes with it, and the saved screen stays
static void crop(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    Settings* st = &s->settings;
    float out[IN_SLOTS];
    freshOut(out);
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET, LAYOUT_PRESET_CINEMA, out);
    xrPictureShape(c, 2560, 1440);
    float width = c->screenWidth, height = width * 9.0f / 16.0f;
    scene_frame(s, NULL);
    uint32_t layers = s->out.count;
    const XrCompositionLayerQuad* q = pictureQuad(s);
    CHECK(q != NULL && q->subImage.imageRect.offset.x == 0 && q->subImage.imageRect.extent.width == 2560
          && q->layerFlags == 0);
    Settings before = *st;
    settings_screen_picture(&before, 2560, 1440);
    xrSettingsFromCtx(c, &before);
    // a letterboxed film's bars off: 12 % top and bottom
    static const struct { int l, r, t, b, x, y, w, h; } CROPS[] = {
        { 0, 0, 12, 12, 0, 173, 2560, 1094 },
        { 25, 25, 0, 0, 640, 0, 1280, 1440 },
        { 10, 0, 0, 20, 256, 0, 2304, 1152 },
        { 25, 25, 25, 25, 640, 360, 1280, 720 },
    };
    for (int i = 0; i < 4; i++) {
        st->screen_crop_left = CROPS[i].l;
        st->screen_crop_right = CROPS[i].r;
        st->screen_crop_top = CROPS[i].t;
        st->screen_crop_bottom = CROPS[i].b;
        xrLayoutFrame(c, st, 1000000000LL + i);
        CHECK(xrPictureShapeStale(c, 2560, 1440) && xrPictureShape(c, 2560, 1440));
        CHECK(c->videoWidth == CROPS[i].w && c->videoHeight == CROPS[i].h);
        CHECK_NEAR(c->screenWidth * (float)CROPS[i].h / (float)CROPS[i].w, height, 2e-3);
        scene_frame(s, NULL);
        q = pictureQuad(s);
        CHECK(s->out.count == layers && q != NULL);
        if (q == NULL) continue;
        CHECK(q->subImage.imageRect.offset.x == CROPS[i].x && q->subImage.imageRect.offset.y == CROPS[i].y);
        CHECK(q->subImage.imageRect.extent.width == CROPS[i].w && q->subImage.imageRect.extent.height == CROPS[i].h);
        CHECK_NEAR(q->size.width, c->screenWidth, 1e-5);
        CHECK_NEAR(q->size.height, height, 2e-3);
        // the corners of the screen are the corners of the part left, on the PC's own picture
        float u = 0.0f, v = 0.0f;
        xrDepthPointerUv(c, &u, &v);
        CHECK_NEAR(u, CROPS[i].x / 2560.0, 1e-6);
        CHECK_NEAR(v, CROPS[i].y / 1440.0, 1e-6);
        u = v = 1.0f;
        xrDepthPointerUv(c, &u, &v);
        CHECK_NEAR(u, (CROPS[i].x + CROPS[i].w) / 2560.0, 1e-6);
        CHECK_NEAR(v, (CROPS[i].y + CROPS[i].h) / 1440.0, 1e-6);
        // 200 % about the middle of what is left
        c->zoomPct = 200;
        u = v = 0.0f;
        xrDepthPointerUv(c, &u, &v);
        CHECK_NEAR(u, (CROPS[i].x + 0.25 * CROPS[i].w) / 2560.0, 1e-6);
        CHECK_NEAR(v, (CROPS[i].y + 0.25 * CROPS[i].h) / 1440.0, 1e-6);
        c->zoomPct = 100;
        int fw, fh;
        xrPictureFull(c, &fw, &fh);
        CHECK(fw == 2560 && fh == 1440);
        Settings now = before;
        int bw, bh;
        xrPictureBase(c, &bw, &bh);
        settings_screen_picture_now(&now, bw, bh);
        xrSettingsFromCtx(c, &now);
        CHECK(settings_equal(&now, &before));
    }
    // A pair: each eye's half has its own edges cut, and whole, the frame has
    c->stereoMode = DEPTH_MODE_SBS;
    c->stereoSource = STEREO_SOURCE_SBS;
    c->sbsFull = c->stereoLive = 1;
    c->drawnEyes = 2;
    xrPictureShape(c, 3840, 1080);
    CHECK(c->videoWidth == 960 && c->videoHeight == 540 && c->cropX == 480 && c->picWidth == 1920);
    float u = 0.0f, v = 0.0f;
    xrDepthPointerUv(c, &u, &v);
    CHECK_NEAR(u, 0.125, 1e-6);
    CHECK_NEAR(v, 0.25, 1e-6);
    c->stereoLive = 0;
    c->drawnEyes = 1;
    xrPictureShape(c, 3840, 1080);
    CHECK(c->videoWidth == 1920 && c->videoHeight == 540 && c->cropX == 960 && c->picWidth == 3840);
    u = v = 0.0f;
    xrDepthPointerUv(c, &u, &v);
    CHECK_NEAR(u, 0.25, 1e-6);
    CHECK_NEAR(v, 0.25, 1e-6);
    // off again: as it was
    c->stereoMode = DEPTH_MODE_OFF;
    st->screen_crop_left = st->screen_crop_right = st->screen_crop_top = st->screen_crop_bottom = 0;
    xrLayoutFrame(c, st, 2000000000LL);
    xrPictureShape(c, 2560, 1440);
    CHECK(c->picWidth == 0 && c->cropX == 0 && c->cropY == 0 && c->baseWidth == 0);
    CHECK_NEAR(c->screenWidth, width, 1e-3);
    scene_free(s);
}

// Native (lane picture-160): [screen] edge_fade. The picture's quad blends once the image it shows was drawn with
// the fade, not before, and no layer comes with it
static void edgeFade(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    CHECK(s->settings.screen_edge_fade == 0);
    scene_frame(s, NULL);
    uint32_t layers = s->out.count;
    const XrCompositionLayerQuad* q = pictureQuad(s);
    CHECK(q != NULL && q->layerFlags == 0);
    s->settings.screen_edge_fade = 20;
    xrLayoutFrame(c, &s->settings, 1000000000LL);
    CHECK_NEAR(c->pictureFade, 0.1, 1e-6);
    scene_frame(s, NULL);
    q = pictureQuad(s);
    CHECK(q != NULL && q->layerFlags == 0);
    c->pictureFaded = 1;
    scene_frame(s, NULL);
    q = pictureQuad(s);
    CHECK(q != NULL && q->layerFlags == XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    CHECK(s->out.count == layers);
    s->settings.screen_edge_fade = 0;
    xrLayoutFrame(c, &s->settings, 2000000000LL);
    CHECK(c->pictureFade == 0.0f);
    scene_free(s);
}

// Native (lane perapp-160): [screen] per_app_look. One pass of the session's frame (dispatchInput): a setting stored and
// what changed taken by the look, as its saveSettings does, then the layout's turn
static void lookStep(XrCtx* c, Settings* s, int setting, int value, int64_t* now) {
    if (setting >= 0) CHECK(xrStoreSetting(c, s, setting, value));
    settings_look_keep(s);
    *now += 1000000000LL;
    if (xrLayoutFrame(c, s, *now)) settings_look_keep(s);
    CHECK(settings_look_keep(s) == 0);
}

static void perAppLook(void) {
    Scene* sc = scene_new();
    XrCtx* c = sc->ctx;
    Settings* s = &sc->settings;
    int64_t now = 900000000000LL;
    unsigned a = settings_app_hash("Desk PC", "Look A"), b = settings_app_hash("Desk PC", "Look B");
    scene_frame(sc, NULL);
    s->environment = xrEnvironmentSetting(ENV_CELL_VOID);
    s->passthrough = 0;
    xrApplySettings(c, s);

    // Off: a change is the general setting's, and another app has it
    xrSetStreamIdentity("Desk PC", "Look A");
    lookStep(c, s, SETTING_PICTURE_GAMMA, 120, &now);
    CHECK(s->look_app == 0 && s->look_count == 0 && s->picture_gamma == 120);

    // On from the row: the app has none, so nothing moves; then what is pressed is its own
    float out[IN_SLOTS];
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    cogApplyCell(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP_LOOK, 1, out);
    CHECK(out[IN_SETTING] == (float)SETTING_PER_APP_LOOK && cogCellInForce(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP_LOOK) == 1);
    lookStep(c, s, SETTING_PER_APP_LOOK, 1, &now);
    CHECK(s->look_app == a && s->look_count == 0 && s->picture_gamma == 120);
    lookStep(c, s, SETTING_PICTURE_GAMMA, 80, &now);
    lookStep(c, s, SETTING_AMBILIGHT, 1, &now);
    lookStep(c, s, SETTING_SEPARATION, 13, &now);
    s->environment = xrEnvironmentSetting(ENV_CELL_HOME_THEATER);   // the picker
    xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
    lookStep(c, s, -1, 0, &now);
    CHECK(s->look_count == 1 && settings_look_find(s, a) != NULL);

    // Another app: the general picture and room are back in the context, and its own change stays with it
    xrSetStreamIdentity("Desk PC", "Look B");
    lookStep(c, s, -1, 0, &now);
    CHECK(s->look_app == b && c->pictureUnits[PICTURE_GAMMA] == 120 && !c->ambilightOn);
    CHECK(c->pickerChoice == ENV_CELL_VOID && c->separationPref == separationOf(settings_separation_units(s)) && s->separation != 13);
    lookStep(c, s, SETTING_PICTURE_CONTRAST, 70, &now);
    xrSetStreamIdentity("Desk PC", "Look A");
    lookStep(c, s, -1, 0, &now);
    CHECK(c->pictureUnits[PICTURE_GAMMA] == 80 && c->pictureUnits[PICTURE_CONTRAST] == 100 && c->ambilightOn);
    CHECK(c->pickerChoice == ENV_CELL_HOME_THEATER && !c->passthrough && c->separationPref == separationOf(13));

    // Nothing for it on the frames after, and a reconnect (the same names again) is the same app
    xrSetStreamIdentity("Desk PC", "Look A");
    Settings before = *s;
    for (int i = 0; i < 4; i++) lookStep(c, s, -1, 0, &now);
    CHECK(settings_equal(&before, s) && s->look_app == a);

    // The next session of the same process (the flat window's turn) has it from its first frame
    Scene* two = scene_new();
    xrLookStart(s);
    xrApplySettings(two->ctx, s);
    CHECK(two->ctx->pictureUnits[PICTURE_GAMMA] == 80 && two->ctx->pickerChoice == ENV_CELL_HOME_THEATER);
    scene_free(two);

    // The stream over, back in the headset's list: general, and a change there is everyone's
    xrStreamIdentityEnd();
    lookStep(c, s, -1, 0, &now);
    CHECK(s->look_app == 0 && c->pictureUnits[PICTURE_GAMMA] == 120 && c->pickerChoice == ENV_CELL_VOID);
    lookStep(c, s, SETTING_PICTURE_GAMMA, 110, &now);
    xrSetStreamIdentity("Desk PC", "Look B");
    lookStep(c, s, -1, 0, &now);
    CHECK(c->pictureUnits[PICTURE_GAMMA] == 110 && c->pictureUnits[PICTURE_CONTRAST] == 70);

    // The switch off and on again mid-stream, by either row
    lookStep(c, s, SETTING_PER_APP_LOOK, 0, &now);
    CHECK(s->look_app == 0 && c->pictureUnits[PICTURE_CONTRAST] == 100 && s->look_count == 2);
    lookStep(c, s, SETTING_PER_APP_LOOK, 1, &now);
    CHECK(s->look_app == b && c->pictureUnits[PICTURE_CONTRAST] == 70);
    lookStep(c, s, SETTING_PER_APP, 0, &now);
    CHECK(s->look_app == 0 && c->pictureUnits[PICTURE_CONTRAST] == 100);
    lookStep(c, s, SETTING_PER_APP, 1, &now);
    CHECK(c->pictureUnits[PICTURE_CONTRAST] == 70);

    // Forget: this app's look, seen at once; the other's stays
    lookStep(c, s, SETTING_FORGET_LAYOUT, 0, &now);
    CHECK(c->pictureUnits[PICTURE_CONTRAST] == 100 && s->look_app == b);
    CHECK(settings_look_find(s, b) == NULL && settings_look_find(s, a) != NULL);
    xrStreamIdentityEnd();
    lookStep(c, s, -1, 0, &now);
    scene_free(sc);
}

// The names handed over in the environment (the flat window, a fresh process), before any stream: runs first, while no
// stream has had a name
static void lookFromTheStart(void) {
    Scene* sc = scene_new();
    Settings* s = &sc->settings;
    unsigned hash = settings_app_hash("Desk PC", "Early");
    s->per_app_look = 1;
    s->picture_gamma = 100;
    settings_look_begin(s, hash);
    s->picture_gamma = 70;
    s->swap_eyes = 1;   // native (lane depth3d-160)
    s->screen_split = SPLIT_TWO;   // native (1.6.0)
    s->environment = xrEnvironmentSetting(ENV_CELL_HOME_THEATER);
    s->passthrough = 0;
    settings_look_keep(s);
    settings_look_begin(s, 0);
    xrLookStart(s);
    CHECK(s->look_app == 0);   // no names, no look
    setenv("MLXR_STREAM_PC", "desk pc", 1);
    setenv("MLXR_STREAM_APP", "Early", 1);
    xrLookStart(s);
    CHECK(s->look_app == hash && s->picture_gamma == 70);
    xrApplySettings(sc->ctx, s);
    CHECK(sc->ctx->pictureUnits[PICTURE_GAMMA] == 70 && sc->ctx->pickerChoice == ENV_CELL_HOME_THEATER);
    CHECK(sc->ctx->swapEyes == 1 && sc->ctx->split.want == SPLIT_TWO);
    // it stays until the stream has its names, and no stream after all puts the general settings back
    xrLayoutFrame(sc->ctx, s, 800000000000LL);
    CHECK(s->look_app == hash && sc->ctx->pictureUnits[PICTURE_GAMMA] == 70);
    xrStreamIdentityEnd();
    xrLayoutFrame(sc->ctx, s, 801000000000LL);
    CHECK(s->look_app == 0 && sc->ctx->pictureUnits[PICTURE_GAMMA] == 100 && sc->ctx->swapEyes == 0);
    CHECK(sc->ctx->split.want == SPLIT_OFF);
    xrLookStart(s);
    CHECK(s->look_app == 0);
    unsetenv("MLXR_STREAM_PC");
    unsetenv("MLXR_STREAM_APP");
    scene_free(sc);
}

// Native (lane detect-160): [screen] shape: whatever the PC sends, the screen, its layer, a crop's part, the pointer,
// a pair's halves and the flat window all have the shape asked for, and going back gives the screen there was
static void pictureShape(void) {
    static const char* const NAMES[] = { "auto", "4:3", "16:10", "16:9", "21:9", "32:9" };
    static const double WANT[] = { 0.0, 4.0 / 3.0, 1.6, 16.0 / 9.0, 64.0 / 27.0, 32.0 / 9.0 };
    static const struct { int fw, fh, mode, source, full; } SENT[] = {
        { 1920, 1080, DEPTH_MODE_OFF, STEREO_SOURCE_DEPTH, 0 }, { 1280, 1024, DEPTH_MODE_OFF, STEREO_SOURCE_DEPTH, 0 },
        { 1920, 1080, DEPTH_MODE_SBS, STEREO_SOURCE_SBS, 0 }, { 3840, 1080, DEPTH_MODE_SBS, STEREO_SOURCE_SBS, 1 },
        { 1920, 2160, DEPTH_MODE_SBS, STEREO_SOURCE_TB, 1 },
    };
    const SettingDesc* d = settings_find("screen.shape");
    CHECK(d != NULL && d->nnames == PICTURE_SHAPE_COUNT);
    for (int i = 0; i < 5; i++) {
        Scene* s = scene_new();
        XrCtx* c = s->ctx;
        Settings* st = &s->settings;
        int fw = SENT[i].fw, fh = SENT[i].fh;
        c->stereoMode = SENT[i].mode;
        st->stereo_source = c->stereoSource = SENT[i].source;
        st->sbs_full = c->sbsFull = SENT[i].full;
        CHECK(st->screen_shape == PICTURE_SHAPE_SENT && c->pictureShape == 0);
        c->stereoLive = 1;
        xrPictureShape(c, fw, fh);
        c->screenWidth = 2.0f * xrScreenWidthScale(c);
        int sentW = c->videoWidth, sentH = c->videoHeight;
        for (int k = PICTURE_SHAPE_COUNT; k-- > 0;) {
            st->screen_shape = k;
            xrLayoutFrame(c, st, 1000000000LL + k);
            CHECK(c->pictureShape == k);
            double want = k ? WANT[k] : (double)sentW / sentH;
            for (int live = 0; live < 2; live++) {
                c->stereoLive = live;
                c->drawnEyes = live && c->stereoMode == DEPTH_MODE_SBS ? 2 : 1;
                xrPictureShape(c, fw, fh);
                CHECK(!xrPictureShapeStale(c, fw, fh));
                // The stats and the History name the size the PC sends, whatever it is stretched to
                int nameW, nameH;
                xrPictureSent(c, &nameW, &nameH);
                CHECK(k ? nameW == fw && nameH == fh : nameW == c->videoWidth && nameH == c->videoHeight);
                // A full pair with its 3D off is both halves, each in the shape
                int two = SENT[i].full && !live;
                double shown = !two ? want : SENT[i].source == STEREO_SOURCE_TB ? want / 2.0 : want * 2.0;
                CHECK_NEAR((double)c->videoWidth / c->videoHeight / shown, 1.0, 0.021);
                CHECK_NEAR(c->screenWidth / xrScreenHeight(c), (double)c->videoWidth / c->videoHeight, 1e-3);
                scene_frame(s, NULL);
                const XrCompositionLayerQuad* q = pictureQuad(s);
                CHECK((q != NULL) == !xrPictureProjected(c));   // a pair's 3D is in the projection layer
                if (q != NULL) {
                    XrRect2Di at = q->subImage.imageRect;
                    CHECK(at.extent.width == c->videoWidth && at.extent.height == c->videoHeight);
                    CHECK_NEAR(q->size.width / q->size.height, (double)at.extent.width / at.extent.height, 1e-3);
                }
                // the far corner of the screen is the far corner of the PC's picture, or of the left (top) eye's half
                float u = 1.0f, v = 1.0f;
                xrDepthPointerUv(c, &u, &v);
                int half = c->drawnEyes == 2;
                CHECK_NEAR(u, half && SENT[i].source == STEREO_SOURCE_SBS ? 0.5 : 1.0, 1e-6);
                CHECK_NEAR(v, half && SENT[i].source == STEREO_SOURCE_TB ? 0.5 : 1.0, 1e-6);
                // the saved Size is at one eye's shape, 3D on or off, which is what the launch takes it at
                int bw, bh, sw, sh;
                xrPictureBase(c, &bw, &bh);
                xrStream3dPictureSize(st, fw, fh, &sw, &sh);
                CHECK(bw == sw && bh == sh);
                CHECK_NEAR((double)bw / bh / want, 1.0, 0.021);
            }
            // The flat window has the whole frame, stretched as much
            int ew, eh, ww, wh;
            xrStream3dPictureSize(st, fw, fh, &ew, &eh);
            xrStream3dWholeSize(st, fw, fh, &ww, &wh);
            int across = SENT[i].full && SENT[i].source == STEREO_SOURCE_SBS ? 2 : 1;
            CHECK_NEAR((double)ww / ew, across, 1e-2);
            CHECK_NEAR((double)wh / eh, SENT[i].full && across == 1 ? 2 : 1, 1e-2);
            // A crop is of the stretched picture: half its width is half the shape
            st->screen_crop_left = st->screen_crop_right = 25;
            xrLayoutFrame(c, st, 1500000000LL + k);
            xrPictureShape(c, fw, fh);
            CHECK_NEAR((double)c->videoWidth / c->videoHeight / want, 0.5, 0.012);
            st->screen_crop_left = st->screen_crop_right = 0;
            xrLayoutFrame(c, st, 1600000000LL + k);
            xrPictureShape(c, fw, fh);
            // and in config.ini as its name
            char* text = settings_to_text(st);
            char line[32];
            snprintf(line, sizeof(line), "shape = %s\n", NAMES[k]);
            CHECK(text != NULL && strstr(text, line) != NULL);
            free(text);
        }
        // As sent again, with the height it had all along
        c->stereoLive = 1;
        xrPictureShape(c, fw, fh);
        CHECK(c->videoWidth == sentW && c->videoHeight == sentH);
        CHECK_NEAR(xrScreenHeight(c), 2.0 * 9.0 / 16.0, 2e-3);
        scene_free(s);
    }
    // The Size and the shape survive a save and the next launch
    Scene* s = scene_new();
    s->settings.screen_shape = PICTURE_SHAPE_4_3;
    xrLayoutFrame(s->ctx, &s->settings, 1000000000LL);
    xrPictureShape(s->ctx, 1920, 1080);
    int bw, bh;
    xrPictureBase(s->ctx, &bw, &bh);
    s->ctx->screenWidth = xrScreenWidthFor(s->ctx, SCREEN_SLOT_SHOWN, 2.4f);
    Settings first = s->settings;
    settings_screen_picture(&first, bw, bh);
    xrSettingsFromCtx(s->ctx, &first);
    char* text = settings_to_text(&first);
    Settings next;
    settings_defaults(&next);
    CHECK(text != NULL);
    settings_from_text(&next, text ? text : "", NULL);
    int w, h;
    pictureShownSize(next.screen_shape, next.stereo_source, next.sbs_full, 0, 1920, 1080, &w, &h);
    settings_screen_picture(&next, w, h);
    CHECK(next.screen_shape == PICTURE_SHAPE_4_3 && next.screen_width_cm == 240 && next.screen_width_cm == first.screen_width_cm);
    free(text);
    Scene* again = scene_new();
    again->settings = next;
    again->ctx->frameWidth = 1920;
    again->ctx->frameHeight = 1080;
    xrApplySettings(again->ctx, &again->settings);
    CHECK_NEAR(again->ctx->screenWidth, 2.4 * 0.75, 6e-3);
    CHECK_NEAR(xrScreenHeight(again->ctx), 2.4 * 9.0 / 16.0, 6e-3);
    scene_free(again);
    scene_free(s);
}

// Native (lane looks-160): [screen] corner_radius, the same way, and with it the corner the ray is on where nothing
// of the picture is left (the bracket and the held ray: test_split.c, rounded)
static void corners(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    CHECK(s->settings.screen_corner_radius == 0 && c->pictureCorner == 0.0f);
    scene_frame(s, NULL);
    uint32_t layers = s->out.count;
    const XrCompositionLayerQuad* q = pictureQuad(s);
    CHECK(q != NULL && q->layerFlags == 0);
    s->settings.screen_corner_radius = 25;
    xrLayoutFrame(c, &s->settings, 1000000000LL);
    CHECK_NEAR(c->pictureCorner, 0.25, 1e-6);
    CHECK(c->pictureFade == 0.0f);
    c->pictureFaded = 1;
    scene_frame(s, NULL);
    q = pictureQuad(s);
    CHECK(q != NULL && q->layerFlags == XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    CHECK(s->out.count == layers);
    float h = xrScreenHeight(c), r = 0.25f * h;
    for (int k = 0; k < 4; k++) {
        // 0.2 of the radius in from two edges is outside the arc, 0.4 inside it
        for (int in = 0; in < 2; in++) {
            float d = (in ? 0.4f : 0.2f) * r, u = d / c->screenWidth, v = d / h;
            Vec3 at = screenPoint(k & 1 ? 1.0f - u : u, k & 2 ? 1.0f - v : v, c->screenPose, c->screenWidth, h, 0.0f, 0);
            XrPosef aim = c->screenPose;
            Vec3 off = quatRotate(c->screenPose.orientation, (Vec3){ 0.0f, 0.0f, 1.0f });
            aim.position = (XrVector3f){ at.x + off.x, at.y + off.y, at.z + off.z };
            int corner = -1;
            int hover = xrHoverAt(c, aim, NULL, NULL, &corner);
            CHECK(hover == (in ? HOVER_SCREEN : HOVER_CORNER));
            CHECK(in || corner == k);
        }
    }
    scene_free(s);
}

int main(void) {
    lookFromTheStart();   // while no stream has had a name
    corners();
    rowsAreCells();
    pairSwitch();
    crop();
    pictureShape();
    edgeFade();
    aspectKeepsHeight();
    wideHeldAt8m();
    roomFitNotSaved();
    presets();
    bringHere();
    bringHereSwitch();
    switchesAndStore();
    follow();
    angularLock();
    perApp();
    perAppLook();
    zoomMemory();
    return checksDone("m4 place");
}
