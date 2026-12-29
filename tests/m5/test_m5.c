// Moonlight XR Native, tests/m5: the rooms, the glow, the models and the click
// through the ported functions, without a GPU or a headset. Groups (one ctest
// entry each):
//   room    where each room hangs the picture (applyRoomPlacement against
//           rooms/room_logic's roomPlacement and upstream's own numbers),
//           the hold and restore of the user's placement, the levels and
//           their clamps, the Room tab's rows, config.ini
//   env     the environment state machine: void, passthrough and each room,
//           in every order, with the blend mode, the layers and the
//           placement checked at each step
//   budget  the layers of the busiest frames with the room, the glow, the
//           models, the UI and the picture (flat and curved), the drop order,
//           and the swapchains the session makes at most
//   click   the click hook (IN_CLICK, the setting, the Controls tab's row)
//   room_panels  a stats window or keyboard the user moved goes back by the
//           screen when a room takes the screen or hands it back
// GPLv3.
#include <stdlib.h>

#include "check.h"
#include "scene.h"
#include "xr_world.h"

// Stand ins for the swapchains the session would have made
#define FAKE_ROOM ((XrSwapchain)(uintptr_t)0x7001)
#define FAKE_MODEL ((XrSwapchain)(uintptr_t)0x7002)
// Native (lane eye-swapchains): each eye's own swapchain
#define FAKE_ROOM_RIGHT ((XrSwapchain)(uintptr_t)0x7011)
#define FAKE_MODEL_RIGHT ((XrSwapchain)(uintptr_t)0x7012)
#define FAKE_GLOW ((XrSwapchain)(uintptr_t)0x7003)

static const float ASPECTS[] = { 9.0f / 16.0f, 3.0f / 4.0f, 9.0f / 21.0f, 16.0f / 9.0f };

static int hasSwapchain(const XrFrameOut* out, XrSwapchain sc) {
    for (uint32_t i = 0; i < out->count; i++) {
        const XrCompositionLayerBaseHeader* b = out->order[i];
        if (b->type == XR_TYPE_COMPOSITION_LAYER_QUAD
                && ((const XrCompositionLayerQuad*)b)->subImage.swapchain == sc) return 1;
        if (b->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION && ((const XrCompositionLayerProjection*)b)->views
                && ((const XrCompositionLayerProjection*)b)->views[0].subImage.swapchain == sc) return 1;
    }
    return 0;
}

// What the session's GPU side would have up: the room drawn, the glow drawn
// and copied, the models drawn
static void fakeWorld(XrCtx* c) {
    c->roomSwapchain[0] = FAKE_ROOM;
    c->roomSwapchain[1] = FAKE_ROOM_RIGHT;
    c->roomRendered = 1;
    c->roomViewsValid = 1;
    c->roomEyeWidth = c->roomEyeHeight = 1728;
    c->roomDrawWidth = c->roomDrawHeight = 1728;
    for (int e = 0; e < 2; e++) {
        c->roomViews[e].pose.orientation.w = 1.0f;
        c->modelViews[e].pose.orientation.w = 1.0f;
    }
    c->glowSwapchain = FAKE_GLOW;
    c->glowSwapchainFilled = 1;
    c->glowRendered = 1;
    c->modelSwapchain[0] = FAKE_MODEL;
    c->modelSwapchain[1] = FAKE_MODEL_RIGHT;
    c->modelsShowing = 1;
    c->modelRendered = 1;
    c->modelEyeWidth = c->modelEyeHeight = 1728;
}

// ---- room --------------------------------------------------------------------------

static void roomGroup(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;

    // The table's own values (upstream roomLevelsFromTable; xr_shared.h)
    roomLevelsFromTable(c);
    int bright[4] = { 0, ROOM_THEATER_BRIGHTNESS, ROOM_GRAND_CINEMA_BRIGHTNESS, ROOM_SYNTHWAVE_BRIGHTNESS };
    int glow[4] = { 0, ROOM_THEATER_GLOW, ROOM_GRAND_CINEMA_GLOW, ROOM_SYNTHWAVE_GLOW };
    int screen[4] = { 0, ROOM_THEATER_SCREEN, ROOM_GRAND_CINEMA_SCREEN, ROOM_SYNTHWAVE_SCREEN };
    for (int st = ROOM_STYLE_FIRST; st <= ROOM_STYLE_LAST; st++) {
        CHECK(c->roomBrightness[st] == bright[st]);
        CHECK(c->roomGlow[st] == glow[st]);
        CHECK(c->roomLightLevel[st] == ROOM_LIGHT_DEFAULT);
        CHECK(c->roomScreen[st] == screen[st]);
        // ... and they are what config.ini starts from
        const RoomSettings* r = &s->settings.room[st - ROOM_STYLE_FIRST];
        CHECK(r->brightness == bright[st] && r->glow == glow[st] && r->light == ROOM_LIGHT_DEFAULT
              && r->screen == screen[st]);
    }
    CHECK(roomResizable(ROOM_STYLE_THEATER) && !roomResizable(ROOM_STYLE_GRAND_CINEMA)
          && roomResizable(ROOM_STYLE_SYNTHWAVE) && !roomResizable(0));

    // nativeSetRoomLevels' clamps, by picker cell
    xrSetRoomLevels(c, ENV_CELL_HOME_THEATER, 999, 7, -5, 10);
    CHECK(c->roomBrightness[1] == ROOM_BRIGHTNESS_MAX && c->roomGlow[1] == 1 && c->roomLightLevel[1] == 0
          && c->roomScreen[1] == ROOM_SCREEN_MIN);
    xrSetRoomLevels(c, ENV_CELL_GRAND_CINEMA, 1, 0, 500, 50);
    CHECK(c->roomBrightness[2] == ROOM_BRIGHTNESS_MIN && c->roomLightLevel[2] == ROOM_LIGHT_MAX);
    CHECK(c->roomScreen[2] == ROOM_SCREEN_MAX); // a fixed room keeps the whole anchor
    xrSetRoomLevels(c, ENV_CELL_VOID, 50, 1, 50, 50); // not a room: ignored
    CHECK(roomScreenPercent(c, 0) == ROOM_SCREEN_MAX);
    roomLevelsFromTable(c);

    // The glow's switch: a room's own in a room, the app wide one elsewhere
    c->ambilightOn = 0;
    CHECK(roomGlowOn(c, ROOM_STYLE_THEATER) == 0 && roomGlowOn(c, ROOM_STYLE_GRAND_CINEMA) == 0);
    c->roomGlow[ROOM_STYLE_THEATER] = 1;
    CHECK(roomGlowOn(c, ROOM_STYLE_THEATER) == 1);
    roomLevelsFromTable(c);
    CHECK(roomGlowOn(c, 0) == 0);
    c->ambilightOn = 1;
    CHECK(roomGlowOn(c, 0) == 1);

    // Where each room hangs the picture, against the pure core and the
    // numbers upstream's comments give (theater 2.88 m, cinema 22 m wide,
    // synthwave 14 m, at 16:9)
    c->roomOverride = -1;
    for (int st = ROOM_STYLE_FIRST; st <= ROOM_STYLE_LAST; st++) {
        for (unsigned a = 0; a < sizeof(ASPECTS) / sizeof(ASPECTS[0]); a++) {
            int pcts[3] = { 100, 50, 25 };
            for (int p = 0; p < 3; p++) {
                c->roomScreen[st] = pcts[p];
                c->roomHoldingScreen = 0;
                applyRoomPlacement(c, st, ASPECTS[a], 0);
                RoomPlacement want = roomPlacement(st, roomScaleFor(-1.0f, st), ASPECTS[a],
                                                   roomScreenPercentOf(pcts[p], st));
                CHECK_NEAR(c->screenPose.position.x, want.x, 1e-5);
                CHECK_NEAR(c->screenPose.position.y, want.y, 1e-5);
                CHECK_NEAR(c->screenPose.position.z, want.z, 1e-5);
                CHECK_NEAR(c->screenWidth, want.width, 1e-5);
                CHECK(c->screenPose.orientation.w == 1.0f && c->screenPose.orientation.x == 0.0f);
                applyRoomPlacement(c, 0, ASPECTS[a], 0);
            }
        }
    }
    roomLevelsFromTable(c);
    float expectW[4] = { 0, 2.88f, 22.0f, 14.0f };
    for (int st = ROOM_STYLE_FIRST; st <= ROOM_STYLE_LAST; st++) {
        applyRoomPlacement(c, st, 9.0f / 16.0f, 0);
        CHECK_NEAR(c->screenWidth, expectW[st], 1e-3);
        applyRoomPlacement(c, 0, 9.0f / 16.0f, 0);
    }
    // A fixed room ignores a size saved for it
    c->roomScreen[ROOM_STYLE_GRAND_CINEMA] = 40;
    applyRoomPlacement(c, ROOM_STYLE_GRAND_CINEMA, 9.0f / 16.0f, 0);
    CHECK_NEAR(c->screenWidth, 22.0f, 1e-3);
    applyRoomPlacement(c, 0, 9.0f / 16.0f, 0);
    roomLevelsFromTable(c);

    // The hold and restore of the user's own placement
    XrPosef mine = { { 0.0f, 0.2588f, 0.0f, 0.9659f }, { -1.2f, 0.3f, -2.5f } };
    c->screenPose = mine;
    c->screenWidth = 2.2f;
    c->screenRadius = 9.0f;
    c->grabMode = GRAB_MOVE;
    applyRoomPlacement(c, ROOM_STYLE_THEATER, 9.0f / 16.0f, 0);
    CHECK(c->roomHoldingScreen == 1 && c->grabMode == GRAB_NONE);
    CHECK(memcmp(&c->savedScreenPose, &mine, sizeof(mine)) == 0 && c->savedScreenWidth == 2.2f
          && c->savedScreenRadius == 9.0f);
    // Moving between rooms keeps what was put aside
    applyRoomPlacement(c, ROOM_STYLE_SYNTHWAVE, 9.0f / 16.0f, 0);
    CHECK(memcmp(&c->savedScreenPose, &mine, sizeof(mine)) == 0);
    // The panel's reset while in a room: the reseeded placement waits instead
    XrPosef reseed = { { 0, 0, 0, 1 }, { 0, 0, -3.0f } };
    c->screenPose = reseed;
    c->screenWidth = 3.0f;
    applyRoomPlacement(c, ROOM_STYLE_SYNTHWAVE, 9.0f / 16.0f, 1);
    CHECK(memcmp(&c->savedScreenPose, &reseed, sizeof(reseed)) == 0 && c->savedScreenWidth == 3.0f);
    // Leaving hands it back, with a recentre in the room saved on the way out
    c->savedScreenPose = mine;
    c->savedScreenWidth = 2.2f;
    c->recentredInRoom = 1;
    c->poseDirty = 0;
    c->grabMode = GRAB_RESIZE;
    applyRoomPlacement(c, 0, 9.0f / 16.0f, 0);
    CHECK(c->roomHoldingScreen == 0 && c->grabMode == GRAB_NONE && c->poseDirty == 1 && c->recentredInRoom == 0);
    CHECK(memcmp(&c->screenPose, &mine, sizeof(mine)) == 0 && c->screenWidth == 2.2f && c->screenRadius == 9.0f);
    CHECK(c->roomPlacedStyle == 0);

    // The Room tab, its rows all live in a room, and the Screen tab's Size the
    // room's (only where the room lets the picture be resized), the values
    // stored under the room showing
    xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
    c->cogTab = COG_TAB_ROOM;
    // (the seat row only where the room has more than one row of seats, the passthrough window with passthrough)
    c->alphaBlendSupported = 1;
    for (int row = 0; row < COG_ROOM_ROW_COUNT; row++) CHECK(cogRowLive(c, COG_TAB_ROOM, row));
    CHECK(cogRowLive(c, COG_TAB_SCREEN, COG_SLIDER_SIZE) && !cogRowLive(c, COG_TAB_SCREEN, COG_SLIDER_DISTANCE));
    CHECK(cogRowLive(c, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP) && !cogRowLive(c, COG_TAB_SCREEN, COG_SCREEN_ROW_LOCK));
    xrSetEnvironment(c, ENV_CELL_GRAND_CINEMA);
    CHECK(!cogRowLive(c, COG_TAB_SCREEN, COG_SLIDER_SIZE) && cogRowLive(c, COG_TAB_ROOM, COG_ROOM_ROW_BRIGHTNESS));
    xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
    cogApplySlider(c, COG_TAB_ROOM, COG_ROOM_ROW_BRIGHTNESS, 0.95f);
    int b = c->roomBrightness[ROOM_STYLE_THEATER];
    CHECK(b > ROOM_THEATER_BRIGHTNESS);
    CHECK(xrStoreSetting(c, &s->settings, SETTING_ROOM_BRIGHTNESS, b) == 1);
    CHECK(s->settings.room[0].brightness == b && s->settings.room[1].brightness == ROOM_GRAND_CINEMA_BRIGHTNESS);
    float out[IN_SLOTS];
    memset(out, 0, sizeof(out));
    cogApplyCell(c, COG_TAB_ROOM, COG_ROOM_ROW_GLOW, 1, out);
    CHECK((int)out[IN_SETTING] == SETTING_ROOM_GLOW && c->roomGlow[ROOM_STYLE_THEATER] == 1);
    CHECK(xrStoreSetting(c, &s->settings, SETTING_ROOM_GLOW, 1) == 1 && s->settings.room[0].glow == 1);
    CHECK(xrStoreSetting(c, &s->settings, SETTING_ROOM_SCREEN, 60) == 1 && s->settings.room[0].screen == 60);
    CHECK(xrStoreSetting(c, &s->settings, SETTING_ROOM_LIGHT_LEVEL, 90) == 1 && s->settings.room[0].light == 90);
    xrSetEnvironment(c, ENV_CELL_VOID);
    CHECK(xrStoreSetting(c, &s->settings, SETTING_ROOM_LIGHT_LEVEL, 10) == 0); // no room up
    // ... and they come back from config.ini
    Settings back = s->settings;
    back.environment = 3;
    XrCtx* d = calloc(1, sizeof(XrCtx));
    xrCtxDefaults(d, 1920, 1080, 60);
    xrApplySettings(d, &back);
    CHECK(roomEffective(d) == ROOM_STYLE_THEATER && d->roomBrightness[1] == b && d->roomGlow[1] == 1
          && d->roomScreen[1] == 60 && d->roomLightLevel[1] == 90 && !d->passthrough);
    Settings again = back;
    xrSettingsFromCtx(d, &again);
    CHECK(again.room[0].brightness == b && again.room[0].screen == 60);
    free(d);

    // Native (lane seat-rows): the Grand Cinema's two rows
    {
        float aspect = 9.0f / 16.0f;
        xrSetEnvironment(c, ENV_CELL_GRAND_CINEMA);
        int st = ROOM_STYLE_GRAND_CINEMA;
        // The room's own seat is where it has always been, to the bit
        c->roomSeat[st] = 0;
        applyRoomPlacement(c, st, aspect, 0);
        RoomPlacement was = roomPlacement(st, 1.0f, aspect, roomScreenPercent(c, st));
        Vec3 own = { c->screenPose.position.x, c->screenPose.position.y, c->screenPose.position.z };
        float width = c->screenWidth;
        CHECK(own.x == was.x && own.y == was.y && own.z == was.z && width == was.width);
        CHECK(cogCellInForce(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT) == COG_SEAT_CELL_BACK);
        // Front: the picture stays in its place in the room, the panels at the viewer
        XrPosef menu = furniturePose(c);
        float out2[IN_SLOTS];
        memset(out2, 0, sizeof(out2));
        c->kbMoved = 1;
        cogApplyCell(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT, COG_SEAT_CELL_FRONT, out2);
        CHECK((int)out2[IN_SETTING] == SETTING_ROOM_SEAT && c->roomSeat[st] == 1);
        applyRoomPlacement(c, st, aspect, 0);
        Vec3 sit = roomSeatOffset(st, 1.0f, 1);
        CHECK_NEAR(c->screenPose.position.x + sit.x, own.x, 1e-5);
        CHECK_NEAR(c->screenPose.position.y + sit.y, own.y, 1e-5);
        CHECK_NEAR(c->screenPose.position.z + sit.z, own.z, 1e-5);
        CHECK(sit.z < 0.0f && c->screenPose.position.z > own.z && c->screenWidth == width && c->kbMoved == 0);
        XrPosef after = furniturePose(c);
        CHECK(memcmp(&menu, &after, sizeof(menu)) == 0);
        CHECK(cogCellInForce(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT) == COG_SEAT_CELL_FRONT);
        // The store takes the room's row, not the cell pressed, and it comes back from config.ini
        CHECK(xrStoreSetting(c, &s->settings, SETTING_ROOM_SEAT, COG_SEAT_CELL_FRONT) == 1);
        CHECK(s->settings.room[1].seat == 1 && s->settings.room[0].seat == 0 && s->settings.room[2].seat == 0);
        const char* ini = "test_m5_seat.ini";
        Settings read;
        CHECK(settings_save(&s->settings, ini) == 0);
        CHECK(settings_load(&read, ini, NULL) == 0 && read.room[1].seat == 1 && read.room[0].seat == 0);
        remove(ini);
        XrCtx* d = calloc(1, sizeof(XrCtx));
        xrCtxDefaults(d, 1920, 1080, 60);
        CHECK(d->roomSeat[st] == 0);
        xrApplySettings(d, &read);
        Settings kept = read;
        kept.room[1].seat = 0;
        xrSettingsFromCtx(d, &kept);
        CHECK(d->roomSeat[st] == 1 && kept.room[1].seat == 1);
        free(d);
        // Past the back row is the back row
        c->roomSeat[st] = 9;
        applyRoomPlacement(c, st, aspect, 0);
        CHECK(c->screenPose.position.y == own.y && c->screenPose.position.z == own.z);
        CHECK(cogCellInForce(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT) == COG_SEAT_CELL_BACK);
        // Back again, to the bit; a room with one row takes any number as its own seat
        cogApplyCell(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT, COG_SEAT_CELL_BACK, out2);
        CHECK(c->roomSeat[st] == 0);
        applyRoomPlacement(c, st, aspect, 0);
        CHECK(c->screenPose.position.y == own.y && c->screenPose.position.z == own.z);
        xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
        c->roomSeat[ROOM_STYLE_THEATER] = 0;
        applyRoomPlacement(c, ROOM_STYLE_THEATER, aspect, 0);
        RoomPlacement small = roomPlacement(ROOM_STYLE_THEATER, 1.0f, aspect, roomScreenPercent(c, ROOM_STYLE_THEATER));
        CHECK(c->screenPose.position.y == small.y && c->screenPose.position.z == small.z);
        // Native (lane sofa-seat): the middle is where it always was; a cushion moves the picture sideways only
        CHECK(c->screenPose.position.x == small.x && cogCellInForce(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT) == COG_SEAT_CELL_MIDDLE);
        for (int cell = COG_SEAT_CELL_LEFT; cell <= COG_SEAT_CELL_RIGHT; cell += 2) {
            cogApplyCell(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT, cell, out2);
            CHECK((int)out2[IN_SETTING] == SETTING_ROOM_SEAT && c->roomSeat[ROOM_STYLE_THEATER] == (cell == COG_SEAT_CELL_LEFT ? 1 : 2));
            applyRoomPlacement(c, ROOM_STYLE_THEATER, aspect, 0);
            float side = cell == COG_SEAT_CELL_LEFT ? -1.0f : 1.0f;
            CHECK(c->screenPose.position.x * side < small.x * side - 0.4f);
            CHECK(c->screenPose.position.y == small.y && c->screenPose.position.z == small.z);
            CHECK(cogCellInForce(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT) == cell);
        }
        c->roomSeat[ROOM_STYLE_THEATER] = 0;
        // ui/settings.c's row counts are the rooms' own
        for (int style = ROOM_STYLE_FIRST; style <= ROOM_STYLE_LAST; style++) {
            static const int ENV[] = { 0, ENV_ID_HOME_THEATER, ENV_ID_GRAND_CINEMA, ENV_ID_SYNTHWAVE };
            CHECK(settings_room_seat_rows(ENV[style]) == roomSeatRows(style));
        }
        xrSetEnvironment(c, ENV_CELL_VOID);
    }

    // Every row of the Picture tab is live (lane hdr10: HDR's three tracks only with HDR on)
    for (int row = 0; row < cogTabRowCount(COG_TAB_PICTURE); row++) {
        int hdrTrack = row >= COG_PICTURE_ROW_HDR_WHITE && row <= COG_PICTURE_ROW_HDR_SATURATION;
        CHECK(cogRowLive(c, COG_TAB_PICTURE, row) == (!hdrTrack || c->hdrOn));
    }
    int hdrWas = c->hdrOn;
    c->hdrOn = 1;
    for (int row = COG_PICTURE_ROW_HDR_WHITE; row <= COG_PICTURE_ROW_HDR_SATURATION; row++)
        CHECK(cogRowLive(c, COG_TAB_PICTURE, row));
    c->hdrOn = hdrWas;
    // Every picker cell is live
    CHECK(c->pickerCells == ENV_CELL_COUNT);
    // The panel names the room up (UiView.room_env)
    xrSetEnvironment(c, ENV_CELL_SYNTHWAVE);
    c->cogOpen = 1;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    scene_frame(s, NULL);
    CHECK(xrPanelsLastView(c) != NULL && xrPanelsLastView(c)->room_env == ENV_ID_SYNTHWAVE);
    c->cogOpen = 0;
    scene_free(s);
}

// ---- env ----------------------------------------------------------------------------

typedef struct {
    int cell;
    const char* name;
} Step;

static void envStep(Scene* s, int cell) {
    XrCtx* c = s->ctx;
    // What dispatchInput does with IN_PICKER_PICK
    xrSetEnvironment(c, cell);
    c->passthrough = cell == ENV_CELL_PASSTHROUGH;
    s->settings.environment = xrEnvironmentSetting(cell);
    s->settings.passthrough = c->passthrough;
    scene_frame(s, NULL);
}

static void envGroup(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    c->alphaBlendSupported = 1;
    c->focusedFrames = 5;
    c->overlayVisible = 1;
    fakeWorld(c);
    scene_frame(s, NULL);
    XrPosef mine = c->screenPose;
    float mineW = c->screenWidth;
    CHECK(mineW > 0.5f);

    // Every ordered pair of environments, both ways
    for (int from = 0; from < ENV_CELL_COUNT; from++) {
        for (int to = 0; to < ENV_CELL_COUNT; to++) {
            int seq[3] = { from, to, from };
            for (int k = 0; k < 3; k++) {
                int cell = seq[k];
                envStep(s, cell);
                int style = roomStyleForCell(cell);
                int pt = cell == ENV_CELL_PASSTHROUGH;
                CHECK(roomEffective(c) == style);
                CHECK(c->passthrough == pt);
                // Alpha blend only in passthrough, opaque in the void and a room
                CHECK(s->out.blend == (pt ? XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND : XR_ENVIRONMENT_BLEND_MODE_OPAQUE));
                // The room's layer only in a room, first, and never with passthrough
                CHECK(hasSwapchain(&s->out, FAKE_ROOM) == (style > 0));
                if (style > 0) CHECK(s->out.order[0]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION);
                // No models over passthrough (upstream: the real hands show)
                CHECK(hasSwapchain(&s->out, FAKE_MODEL) == !pt);
                // The picture where the room hangs it, the user's own elsewhere
                if (style > 0) {
                    RoomPlacement want = roomPlacement(style, 1.0f, (float)c->videoHeight / c->videoWidth,
                                                       roomScreenPercent(c, style));
                    CHECK_NEAR(c->screenPose.position.z, want.z, 1e-5);
                    CHECK_NEAR(c->screenWidth, want.width, 1e-5);
                }
                else {
                    CHECK(memcmp(&c->screenPose, &mine, sizeof(mine)) == 0 && c->screenWidth == mineW);
                }
                // The config.ini value goes back to the same cell
                CHECK(xrCellForEnvironment(settings_environment_id(&s->settings)) == cell);
            }
        }
    }
    // The glow: the app wide switch outside a room, the room's own inside
    c->ambilightOn = 0;
    envStep(s, ENV_CELL_VOID);
    CHECK(!hasSwapchain(&s->out, FAKE_GLOW));
    envStep(s, ENV_CELL_HOME_THEATER);
    CHECK(!hasSwapchain(&s->out, FAKE_GLOW));
    c->roomGlow[ROOM_STYLE_THEATER] = 1;
    envStep(s, ENV_CELL_HOME_THEATER);
    CHECK(hasSwapchain(&s->out, FAKE_GLOW));
    envStep(s, ENV_CELL_GRAND_CINEMA);
    CHECK(!hasSwapchain(&s->out, FAKE_GLOW));
    c->ambilightOn = 1;
    envStep(s, ENV_CELL_PASSTHROUGH);
    // Native (1.3.4): passthrough draws no glow until "Glow in Passthrough?" is answered I Understand
    CHECK(c->passthrough && !hasSwapchain(&s->out, FAKE_GLOW));
    c->ptGlowOk = 1;
    scene_frame(s, NULL);
    CHECK(hasSwapchain(&s->out, FAKE_GLOW));
    // The glow never stands in for a missing picture (the launcher's list)
    s->launcher.mode = LAUNCHER_PCS;
    scene_frame(s, NULL);
    CHECK(c->launcher == LAUNCHER_PCS && !hasSwapchain(&s->out, FAKE_GLOW));
    s->launcher.mode = LAUNCHER_NONE;
    scene_frame(s, NULL);
    CHECK(c->launcher == LAUNCHER_NONE && hasSwapchain(&s->out, FAKE_GLOW));
    // A head locked picture is world locked in a room
    s->settings.head_locked = 1;
    c->headLockedPref = 1;
    envStep(s, ENV_CELL_SYNTHWAVE);
    for (uint32_t i = 0; i < s->out.count; i++) {
        if (s->out.order[i]->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
            const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
            if (q->subImage.swapchain == SCENE_VIDEO_SWAPCHAIN) CHECK(q->space == c->localSpace);
        }
    }
    s->settings.head_locked = 0;
    c->headLockedPref = 0;
    envStep(s, ENV_CELL_VOID);
    CHECK(memcmp(&c->screenPose, &mine, sizeof(mine)) == 0);
    scene_free(s);
}

// ---- room_panels ---------------------------------------------------------------------

static float gap(XrPosef a, XrPosef b) {
    float dx = a.position.x - b.position.x, dy = a.position.y - b.position.y, dz = a.position.z - b.position.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

// The picker's step with the stats window up, so it is placed every frame
static void panelsStep(Scene* s, int cell) {
    XrCtx* c = s->ctx;
    xrSetEnvironment(c, cell);
    c->passthrough = cell == ENV_CELL_PASSTHROUGH;
    s->settings.environment = xrEnvironmentSetting(cell);
    s->settings.passthrough = c->passthrough;
    scene_frame(s, "stats");
    statsPlace(c);
}

// What the grips leave: the stats window and the keyboard each a metre off
// to one side of where they were, hung in the world
static void movePanels(XrCtx* c) {
    c->statsMoved = 1;
    c->statsMovedPose = c->statsPose;
    c->statsMovedPose.position.x += 1.0f;
    c->statsMovedH = c->statsH;
    c->kbMoved = 1;
    c->kbMovedPose = c->kbPose;
    c->kbMovedPose.position.x -= 1.0f;
    kbPlace(c);
    statsPlace(c);
}

// Home Theater with the stats window moved, then back to the void: the window
// was left at the room's spot, in the face, with the screen 8 m off (the
// owner's report, 1.3.2 and 1.3.3). The screen moving onto a wall or back
// takes a moved stats window and keyboard back to their places by it.
static void roomPanelsGroup(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    c->focusedFrames = 5;
    c->overlayVisible = 1;
    c->alphaBlendSupported = 1;
    fakeWorld(c);
    c->kbOpen = 1;
    c->kbMoved = 0;
    c->statsMoved = 0;
    panelsStep(s, ENV_CELL_VOID);
    CHECK(statsShown(c));
    XrPosef mine = c->screenPose;
    XrPosef statsHome = c->statsPose;
    kbPlace(c);
    XrPosef kbHome = c->kbPose;

    // Void and passthrough: the screen stays where it is, and so does what was moved
    movePanels(c);
    XrPosef statsLeft = c->statsPose, kbLeft = c->kbPose;
    CHECK(gap(statsLeft, statsHome) > 0.9f && gap(kbLeft, kbHome) > 0.9f);
    panelsStep(s, ENV_CELL_PASSTHROUGH);
    panelsStep(s, ENV_CELL_VOID);
    CHECK(c->statsMoved && c->kbMoved);
    CHECK(gap(c->statsPose, statsLeft) < 1e-5f && gap(c->kbPose, kbLeft) < 1e-5f);

    // Into a room: both back by the room's picture (the stats window in its
    // corner, the keyboard under the stand in), the keyboard at once
    panelsStep(s, ENV_CELL_HOME_THEATER);
    CHECK(c->roomHoldingScreen && !c->statsMoved && !c->kbMoved);
    XrPosef kbRoom = kbPanelPose(c, &c->kbW, &c->kbH);
    CHECK(gap(c->kbPose, kbRoom) < 1e-5f);
    CHECK(gap(c->statsPose, c->screenPose) < c->screenWidth * 0.6f);
    XrPosef statsRoom = c->statsPose;

    // Moved in the room and left alone while the room stays up
    movePanels(c);
    statsLeft = c->statsPose;
    panelsStep(s, ENV_CELL_HOME_THEATER);
    panelsStep(s, ENV_CELL_HOME_THEATER);
    CHECK(c->statsMoved && c->kbMoved && gap(c->statsPose, statsLeft) < 1e-5f);

    // Out of the room (the report): both back by the user's own screen
    panelsStep(s, ENV_CELL_VOID);
    CHECK(!c->roomHoldingScreen && memcmp(&c->screenPose, &mine, sizeof(mine)) == 0);
    CHECK(!c->statsMoved && !c->kbMoved);
    CHECK(gap(c->statsPose, statsHome) < 1e-4f && gap(c->kbPose, kbHome) < 1e-4f);
    CHECK(gap(c->statsPose, statsRoom) > 0.5f);

    // Straight into passthrough from a room does the same
    panelsStep(s, ENV_CELL_SYNTHWAVE);
    movePanels(c);
    panelsStep(s, ENV_CELL_PASSTHROUGH);
    CHECK(!c->statsMoved && !c->kbMoved && gap(c->statsPose, statsHome) < 1e-4f);

    // Another seat takes the picture along at the press, before any layer is built: the room is drawn from there
    // already (3D on: into the picture's own layer)
    for (int cell = ENV_CELL_HOME_THEATER; cell <= ENV_CELL_GRAND_CINEMA; cell++) {
        panelsStep(s, cell);
        int st = roomEffective(c);
        CHECK(st > 0 && c->roomPlacedSeat == 0);
        XrPosef was = c->screenPose;
        XrPosef own = c->savedScreenPose;
        float width = c->screenWidth, out[IN_SLOTS];
        cogApplyCell(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT, COG_SEAT_CELL_FRONT, out);
        int seat = c->roomSeat[st];
        Vec3 sit = roomSeatOffset(st, roomScaleFor(-1.0f, st), seat);
        CHECK(seat != 0 && c->roomPlacedSeat == seat && fabsf(sit.x) + fabsf(sit.y) + fabsf(sit.z) > 0.5f);
        CHECK(fabsf(c->screenPose.position.x - (was.position.x - sit.x)) < 1e-5f
              && fabsf(c->screenPose.position.y - (was.position.y - sit.y)) < 1e-5f
              && fabsf(c->screenPose.position.z - (was.position.z - sit.z)) < 1e-5f && c->screenWidth == width);
        XrPosef hung = c->screenPose;
        panelsStep(s, cell);
        CHECK(memcmp(&c->screenPose, &hung, sizeof(hung)) == 0 && memcmp(&c->savedScreenPose, &own, sizeof(own)) == 0);
        // And with a look kept for an app that has another seat, there and back
        int* kept = &s->settings.room[st - ROOM_STYLE_FIRST].seat;
        *kept = 0;
        xrLookIntoContext(c, &s->settings);
        CHECK(c->roomPlacedSeat == 0 && memcmp(&c->screenPose, &was, sizeof(was)) == 0);
        *kept = seat;
        xrLookIntoContext(c, &s->settings);
        CHECK(c->roomPlacedSeat == seat && memcmp(&c->screenPose, &hung, sizeof(hung)) == 0
              && memcmp(&c->savedScreenPose, &own, sizeof(own)) == 0);
        *kept = 0;
        c->roomSeat[st] = 0;
        // Not a room that isn't up yet: the picture is still the user's own
        panelsStep(s, ENV_CELL_VOID);
        xrSetEnvironment(c, cell);
        XrPosef free = c->screenPose;
        cogApplyCell(c, COG_TAB_ROOM, COG_ROOM_ROW_SEAT, COG_SEAT_CELL_FRONT, out);
        CHECK(!c->roomHoldingScreen && memcmp(&c->screenPose, &free, sizeof(free)) == 0);
        c->roomSeat[st] = 0;
        panelsStep(s, ENV_CELL_VOID);
    }

    // From one room to another the picture goes to the other room's wall
    panelsStep(s, ENV_CELL_HOME_THEATER);
    movePanels(c);
    panelsStep(s, ENV_CELL_GRAND_CINEMA);
    CHECK(c->roomHoldingScreen && !c->statsMoved && !c->kbMoved);
    CHECK(gap(c->statsPose, c->screenPose) < c->screenWidth * 0.6f);

    // A keyboard put away keeps nothing of the room either: up again in the
    // void, it hangs under the screen
    movePanels(c);
    c->kbOpen = 0;
    panelsStep(s, ENV_CELL_VOID);
    CHECK(!c->kbMoved);
    c->kbOpen = 1;
    kbPlace(c);
    CHECK(gap(c->kbPose, kbHome) < 1e-4f);
    c->kbOpen = 0;
    scene_free(s);
}

// ---- budget --------------------------------------------------------------------------

static int frameLayers(Scene* s, const char* what, int passthroughExtra) {
    scene_frame(s, "stats");
    int n = (int)s->out.count + passthroughExtra;
    printf("  %-62s %2d layers%s\n", what, n, passthroughExtra ? " (incl. passthrough)" : "");
    CHECK(n <= 16);
    return n;
}

static void toastUp(XrCtx* c) {
    noticePush(&c->notices, TOAST_3D_ON, 0);
    Notice up;
    if (noticeAdvance(&c->notices, nowNs(), 0, &up)) xrPanelsToast(c, up.kind, up.arg);
}

static void budgetGroup(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    c->alphaBlendSupported = 1;
    c->focusedFrames = 5;
    c->overlayVisible = 1;
    c->padButtonReady = 1;
    c->ambilightOn = 1;
    fakeWorld(c);
    Vec3 hand = { 0.2f, -0.3f, -0.3f }, at = { 0, -1.0f, -3.0f };
    scene_ray_to(s, hand, at);
    printf("busiest frames (SteamVR takes 16):\n");

    // The void, head locked (head aim's button too): the bar at its fullest
    s->settings.head_locked = 1;
    c->headLockedPref = 1;
    c->hoverKind = HOVER_BAR;
    toastUp(c);
    int worst = frameLayers(s, "void, head locked, bar, glow, models, stats, ray, dot, toast", 0);
    CHECK(hasSwapchain(&s->out, FAKE_GLOW) && hasSwapchain(&s->out, FAKE_MODEL));
    // The same in passthrough (no models there, its own layer instead)
    envStep(s, ENV_CELL_PASSTHROUGH);
    c->hoverKind = HOVER_BAR;
    toastUp(c);
    int n = frameLayers(s, "passthrough, head locked, bar, glow, stats, ray, dot, toast", 1);
    worst = n > worst ? n : worst;
    envStep(s, ENV_CELL_VOID);
    // Curved: the glow is drawn into the curved picture's layer
    XrCompositionLayerProjection curvedLayer;
    memset(&curvedLayer, 0, sizeof(curvedLayer));
    curvedLayer.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    c->panelCurve = 0.6f;
    c->hoverKind = HOVER_BAR;
    {
        s->live = s->settings;
        XrFrameIn in;
        memset(&in, 0, sizeof(in));
        xrDefaultPlacement(&in.distance, &in.quadWidth, &in.curvature);
        in.headLocked = 1;
        in.curved = &curvedLayer;
        xrPanelsUpdate(c, &s->live, &s->launcher, "stats", "10:42", nowNs());
        xrBuildLayers(c, &in, &s->out);
        printf("  %-62s %2u layers\n", "void, curved, bar, glow in the curve's layer, models, ray, dot", s->out.count);
        CHECK(s->out.count <= 16 && !hasSwapchain(&s->out, FAKE_GLOW));
        int curvedSeen = 0;
        for (uint32_t i = 0; i < s->out.count; i++) curvedSeen += s->out.order[i] == (void*)&curvedLayer;
        CHECK(curvedSeen == 1);
    }
    c->panelCurve = -1.0f;
    // Supersampled: the picture's quad shows the host's smaller image
    {
        XrFrameIn in;
        memset(&in, 0, sizeof(in));
        xrDefaultPlacement(&in.distance, &in.quadWidth, &in.curvature);
        in.headLocked = 1;
        in.picture = (XrSwapchain)(uintptr_t)0x7005;
        in.pictureW = 928;
        in.pictureH = 522;
        xrBuildLayers(c, &in, &s->out);
        int seen = 0;
        for (uint32_t i = 0; i < s->out.count; i++) {
            const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
            if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.swapchain == in.picture) {
                seen++;
                CHECK(q->subImage.imageRect.extent.width == 928 && q->subImage.imageRect.extent.height == 522);
                CHECK_NEAR(q->size.width, c->screenWidth, 1e-6);
            }
        }
        CHECK(seen == 1 && !hasSwapchain(&s->out, SCENE_VIDEO_SWAPCHAIN));
    }
    s->settings.head_locked = 0;
    c->headLockedPref = 0;

    // Each room: the bar (no pill in a room), then the Room tab, the Display
    // tab, the keyboard, each with the glow, the models, stats, ray, toast
    for (int cell = ENV_CELL_HOME_THEATER; cell <= ENV_CELL_SYNTHWAVE; cell++) {
        char what[96];
        envStep(s, cell);
        c->roomGlow[roomStyleForCell(cell)] = 1;
        c->hoverKind = HOVER_BAR;
        toastUp(c);
        snprintf(what, sizeof(what), "room %d, bar, glow, models, stats, ray, dot, toast", roomEffective(c));
        n = frameLayers(s, what, 0);
        worst = n > worst ? n : worst;
        CHECK(hasSwapchain(&s->out, FAKE_ROOM));
        c->hoverKind = HOVER_NONE;
        for (int tab = COG_TAB_ROOM; tab <= COG_TAB_PICTURE; tab++) {
            c->cogTab = tab;
            c->cogOpen = 1;
            c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
            toastUp(c);
            snprintf(what, sizeof(what), "room %d, %s tab, glow, models, stats, ray, dot, toast", roomEffective(c),
                     tab == COG_TAB_ROOM ? "Room" : "Display");
            n = frameLayers(s, what, 0);
            worst = n > worst ? n : worst;
        }
        c->cogOpen = 0;
        c->panelFades[FADE_COG].level = 0.0f;
        c->kbOpen = 1;
        c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
        c->kbHoverKey = 3;
        snprintf(what, sizeof(what), "room %d, keyboard, glow, models, stats, ray, dot", roomEffective(c));
        n = frameLayers(s, what, 0);
        worst = n > worst ? n : worst;
        c->kbOpen = 0;
        c->panelFades[FADE_KB].level = 0.0f;
    }
    printf("  worst case %d of 16\n", worst);

    // The drop order when a frame does go over (a runtime with fewer): the
    // toast first, then the models, as upstream. Native (lane beam-streak): the
    // places held for layers not shown (xr_layers.c holdPlace) go between them
    envStep(s, ENV_CELL_HOME_THEATER);
    c->hoverKind = HOVER_BAR;
    toastUp(c);
    scene_frame(s, "stats");
    int full = (int)s->out.count;
    CHECK(hasSwapchain(&s->out, FAKE_MODEL));
    int held = 0;
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->size.width <= 0.0011f && q->size.height <= 0.0011f) {
            held++;
        }
    }
    c->maxLayerCount = full - 1;
    toastUp(c);
    scene_frame(s, "stats");
    CHECK((int)s->out.count == full - 1 && hasSwapchain(&s->out, FAKE_MODEL));
    c->maxLayerCount = full - 2;
    toastUp(c);
    scene_frame(s, "stats");
    CHECK((int)s->out.count == full - 2 && hasSwapchain(&s->out, FAKE_MODEL) == (held > 0)
          && hasSwapchain(&s->out, FAKE_ROOM));
    printf("  over a limit of %d: the toast goes, then %s (%d -> %u)\n", full - 2,
           held > 0 ? "a held place" : "the models", full, s->out.count);
    c->maxLayerCount = full - 2 - held;
    toastUp(c);
    scene_frame(s, "stats");
    CHECK((int)s->out.count == full - 2 - held && !hasSwapchain(&s->out, FAKE_MODEL) && hasSwapchain(&s->out, FAKE_ROOM));
    c->maxLayerCount = 16;

    // Swapchains: what the session makes at most, against SteamVR's 16 a
    // session: the picture, the UI atlas, passthrough's transparent layer, the
    // curved picture's layer, the room, the models, the glow (xr_session.c,
    // xr_assets.c, xr_room.c, xr_model.c, xr_world.c each count theirs in
    // swapchainsAlive and log it)
    const char* chains[] = { "picture", "UI atlas", "passthrough", "curved picture", "supersampled picture", "room",
                             "controller models", "glow" };
    int nChains = (int)(sizeof(chains) / sizeof(chains[0]));
    printf("  swapchains at most: %d of 16 (", nChains);
    for (int i = 0; i < nChains; i++) printf("%s%s", chains[i], i + 1 < nChains ? ", " : ")\n");
    CHECK(nChains <= 16);
    scene_free(s);
}

// ---- click ---------------------------------------------------------------------------

static int played;
static void player(void) { played++; }

static void clickGroup(void) {
    XrCtx* c = calloc(1, sizeof(XrCtx));
    xrCtxDefaults(c, 1920, 1080, 60);
    Settings st;
    settings_defaults(&st);
    xrApplySettings(c, &st);
    CHECK(c->clickSoundOn == st.click_sound);
    float in[IN_SLOTS];
    memset(in, 0, sizeof(in));
    xrClickPlayer = player;
    c->clickSoundOn = 1;
    CHECK(xrClickFrame(c, in) == 0 && played == 0); // nothing pressed
    in[IN_CLICK] = 1.0f;
    CHECK(xrClickFrame(c, in) == 1 && played == 1);
    // The Controls tab's row switches it, and is stored
    CHECK(cogApplyOption(c, COG_OPTION_CLICK_SOUND, 0) == SETTING_CLICK_SOUND && c->clickSoundOn == 0);
    CHECK(xrClickFrame(c, in) == 0 && played == 1);
    CHECK(xrStoreSetting(c, &st, SETTING_CLICK_SOUND, 0) == 1 && st.click_sound == 0);
    CHECK(cogApplyOption(c, COG_OPTION_CLICK_SOUND, 1) == SETTING_CLICK_SOUND && c->clickSoundOn == 1);
    CHECK(cogRowLive(c, COG_TAB_CONTROLS, COG_CONTROLS_ROW_CLICK_SOUND));
    // No player (PulseAudio unavailable): nothing happens, nothing blocks
    xrClickPlayer = NULL;
    CHECK(xrClickFrame(c, in) == 0 && played == 1);
    // The other rows M5 brings live act on the context
    CHECK(cogApplyOption(c, COG_OPTION_CONTROLLERS, 1) == SETTING_CONTROLLER_MODEL && c->modelOn == 1);
    CHECK(cogApplyOption(c, COG_OPTION_AMBILIGHT, 0) == SETTING_AMBILIGHT && c->ambilightOn == 0);
    CHECK(cogApplyOption(c, COG_OPTION_ROOM_LIGHT, 0) == SETTING_ROOM_LIGHT && c->roomLightOn == 0);
    float before = c->ambiIntensity;
    cogApplySlider(c, COG_TAB_ROOM, COG_ROOM_ROW_GLOW_LEVEL, cogRunU(0.25f));
    CHECK(c->ambiIntensity == 0.25f && before != 0.25f);
    free(c);
}

// ---- one projection layer -------------------------------------------------------------
// Native: SteamVR on the Steam Frame shows one projection layer correctly; a
// room under the 3D picture's layer jittered and lagged the head until the
// picture's layer was withheld (owner's A/B, 2026-10-10). xrWorldPlanLayers
// folds whatever would be a second one into the first.

static int projectionLayers(const XrFrameOut* out) {
    int n = 0;
    for (uint32_t i = 0; i < out->count; i++) n += out->order[i]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    return n;
}

static void oneFrame(Scene* s, const XrCompositionLayerProjection* curved, const char* what) {
    XrCtx* c = s->ctx;
    s->live = s->settings;
    xrPanelsUpdate(c, &s->live, &s->launcher, "stats", "10:42", nowNs());
    // As the session: the plan before anything draws, from whether the
    // picture's own layer goes up
    xrWorldPlanLayers(c, curved != NULL);
    XrFrameIn in;
    memset(&in, 0, sizeof(in));
    xrDefaultPlacement(&in.distance, &in.quadWidth, &in.curvature);
    in.passthrough = c->passthrough;
    in.curved = curved;
    xrBuildLayers(c, &in, &s->out);
    printf("  %-58s %2u layers, %d projection\n", what, s->out.count, projectionLayers(&s->out));
    CHECK(s->out.count <= 16);
}

static void oneLayerGroup(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    c->alphaBlendSupported = 1;
    c->focusedFrames = 5;
    c->ambilightOn = 1;
    fakeWorld(c);
    XrCompositionLayerProjectionView cv[2];
    memset(cv, 0, sizeof(cv));
    // Native (lane eye-swapchains): the picture's layer has a swapchain per eye
    cv[0].subImage.swapchain = (XrSwapchain)(uintptr_t)0x7004;
    cv[1].subImage.swapchain = (XrSwapchain)(uintptr_t)0x7014;
    XrCompositionLayerProjection curved;
    memset(&curved, 0, sizeof(curved));
    curved.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    curved.viewCount = 2;
    curved.views = cv;
    printf("one projection layer a frame:\n");

    // The 3D picture is its own projection layer
    c->stereoMode = DEPTH_MODE_MODEL;
    c->stereoLive = 1;
    envStep(s, ENV_CELL_VOID);
    CHECK(xrPictureProjected(c));
    // Void, 3D picture, models: the models into the picture's layer
    oneFrame(s, &curved, "void, 3D picture, models");
    CHECK(projectionLayers(&s->out) == 1 && c->modelsInPicture && !hasSwapchain(&s->out, FAKE_MODEL));
    CHECK(!c->roomInPicture && !c->modelsInRoom && !c->passthroughInPicture);
    // Void, 3D picture, no models: as it was, the picture's layer alone
    c->modelsShowing = 0;
    oneFrame(s, &curved, "void, 3D picture");
    CHECK(projectionLayers(&s->out) == 1 && !c->modelsInPicture);
    c->modelsShowing = 1;
    // Each room with the 3D picture and the models: room and models into the
    // picture's layer, which goes up opaque from the host
    for (int cell = ENV_CELL_HOME_THEATER; cell <= ENV_CELL_SYNTHWAVE; cell++) {
        envStep(s, cell);
        c->roomGlow[roomStyleForCell(cell)] = 1;
        char what[80];
        snprintf(what, sizeof(what), "room %d, 3D picture, models, glow", roomEffective(c));
        oneFrame(s, &curved, what);
        CHECK(projectionLayers(&s->out) == 1 && c->roomInPicture && c->modelsInPicture);
        CHECK(!hasSwapchain(&s->out, FAKE_ROOM) && !hasSwapchain(&s->out, FAKE_MODEL));
        int curvedSeen = 0;
        for (uint32_t i = 0; i < s->out.count; i++) curvedSeen += s->out.order[i] == (void*)&curved;
        CHECK(curvedSeen == 1);
    }
    // A room with the picture flat (3D off, a quad): the models into the
    // room's layer
    c->stereoMode = DEPTH_MODE_OFF;
    envStep(s, ENV_CELL_HOME_THEATER);
    CHECK(!xrPictureProjected(c));
    oneFrame(s, NULL, "room 1, flat picture, models");
    CHECK(projectionLayers(&s->out) == 1 && c->modelsInRoom && !c->roomInPicture);
    CHECK(hasSwapchain(&s->out, FAKE_ROOM) && !hasSwapchain(&s->out, FAKE_MODEL));
    // The void with the picture flat: the models' layer alone, as before
    envStep(s, ENV_CELL_VOID);
    oneFrame(s, NULL, "void, flat picture, models");
    CHECK(projectionLayers(&s->out) == 1 && hasSwapchain(&s->out, FAKE_MODEL));
    CHECK(!c->modelsInPicture && !c->modelsInRoom);
    // Passthrough with the 3D picture: the picture's transparent layer is
    // passthrough's (no models in passthrough)
    c->stereoMode = DEPTH_MODE_MODEL;
    envStep(s, ENV_CELL_PASSTHROUGH);
    c->modelsShowing = 0;
    oneFrame(s, &curved, "passthrough, 3D picture");
    CHECK(c->passthroughInPicture && !c->roomInPicture && projectionLayers(&s->out) == 1);
    // The 3D switched off, its source still set: a flat picture as with none, one quad for both eyes on the whole of
    // the picture's chain, and no projection layer for it
    c->stereoLive = 0;
    c->modelsShowing = 1;
    for (int cell = ENV_CELL_VOID; cell <= ENV_CELL_HOME_THEATER; cell++) {
        envStep(s, cell);
        int room = roomEffective(c) > 0;
        CHECK(!xrPictureProjected(c));
        oneFrame(s, NULL, room ? "room 1, 3D switched off, models" : "void, 3D switched off, models");
        CHECK(projectionLayers(&s->out) == 1 && !c->roomInPicture && !c->modelsInPicture && c->modelsInRoom == room);
        // As it was drawn, and with the 3D's two eyes the last thing drawn (no frame at hand at the switch)
        for (int eyes = 1; eyes <= 2; eyes++) {
            c->drawnEyes = eyes;
            oneFrame(s, NULL, "");
            const XrCompositionLayerQuad* q = NULL;
            int quads = 0;
            for (uint32_t i = 0; i < s->out.count; i++) {
                const XrCompositionLayerQuad* l = (const XrCompositionLayerQuad*)s->out.order[i];
                if (l->type != XR_TYPE_COMPOSITION_LAYER_QUAD || l->subImage.swapchain != c->swapchain) continue;
                q = l;
                quads++;
            }
            CHECK(quads == 1 && q->eyeVisibility == XR_EYE_VISIBILITY_BOTH && q->subImage.imageRect.offset.x == 0
                  && q->subImage.imageRect.extent.width == c->videoWidth);
        }
        c->drawnEyes = 1;
        // Its chain with no picture yet: no layer of it, which xrEndFrame would refuse
        XrSwapchain chain = c->swapchain;
        c->swapchain = XR_NULL_HANDLE;
        uint32_t with = s->out.count;
        oneFrame(s, NULL, "");
        CHECK(s->out.count == with - 1 && !hasSwapchain(&s->out, chain));
        c->swapchain = chain;
        c->stereoLive = 1;
        CHECK(xrPictureProjected(c));
        c->stereoLive = 0;
    }
    // Curved with it off, it's projected for its curve
    envStep(s, ENV_CELL_VOID);
    c->panelCurve = 0.5f;
    CHECK(xrPictureProjected(c));
    c->panelCurve = -1.0f;
    // One picture wide whatever the 3D's switch and source, but with no projection layer to draw the 3D in
    CHECK(xrChainWhole(c));
    c->stereoLive = 1;
    CHECK(xrChainWhole(c));
    c->split.flatOnly = 1;
    CHECK(!xrChainWhole(c));
    c->split.flatOnly = 0;
    c->cylinderSupported = 0;
    CHECK(!xrChainWhole(c));
    c->cylinderSupported = 1;
    c->modelsShowing = 0;
    // Leaving it all: each its own again
    envStep(s, ENV_CELL_VOID);
    c->stereoMode = DEPTH_MODE_OFF;
    oneFrame(s, NULL, "void, flat picture");
    CHECK(!c->roomInPicture && !c->modelsInPicture && !c->modelsInRoom && !c->passthroughInPicture);
    scene_free(s);
}

// ---- native (lane eye-swapchains): a swapchain per eye ------------------------------------

// The first projection layer of the frame
static const XrCompositionLayerProjection* firstProjection(const XrFrameOut* out) {
    for (uint32_t i = 0; i < out->count; i++) {
        if (out->order[i]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
            return (const XrCompositionLayerProjection*)out->order[i];
        }
    }
    return NULL;
}

// Both views of a projection layer on two swapchains, the whole of each,
// neither past SteamVR's 3458
static int eyesOwn(const XrCompositionLayerProjection* p, XrSwapchain left, XrSwapchain right, int w, int h) {
    if (p == NULL || !xrProjectionEyesOwn(p)) return 0;
    for (int e = 0; e < 2; e++) {
        const XrSwapchainSubImage* si = &p->views[e].subImage;
        if (si->swapchain != (e == 0 ? left : right) || si->imageRect.offset.x != 0 || si->imageRect.offset.y != 0
                || si->imageRect.extent.width != w || si->imageRect.extent.height != h || si->imageArrayIndex != 0) {
            return 0;
        }
    }
    return 1;
}

static void eyeSwapchainsGroup(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    c->alphaBlendSupported = 1;
    c->focusedFrames = 5;
    fakeWorld(c);
    // The Frame's recommended 2160 per eye: side by side that was 4320 wide,
    // which SteamVR downsampled every frame
    c->roomEyeWidth = c->roomEyeHeight = 2160;
    c->roomDrawWidth = c->roomDrawHeight = 2160;
    c->modelEyeWidth = c->modelEyeHeight = 2160;
    printf("a swapchain per eye:\n");

    // A room with the picture flat: the room's layer (the models in it)
    c->stereoMode = DEPTH_MODE_OFF;
    envStep(s, ENV_CELL_HOME_THEATER);
    oneFrame(s, NULL, "room 1, flat picture");
    CHECK(eyesOwn(firstProjection(&s->out), FAKE_ROOM, FAKE_ROOM_RIGHT, 2160, 2160));
    // The room's image drawn reduced ([vr] env_res_auto): only that part goes up
    c->roomDrawWidth = c->roomDrawHeight = 1620;
    oneFrame(s, NULL, "room 1, flat picture, drawn reduced");
    CHECK(eyesOwn(firstProjection(&s->out), FAKE_ROOM, FAKE_ROOM_RIGHT, 1620, 1620));
    c->roomDrawWidth = c->roomDrawHeight = 2160;
    // The void with the picture flat: the models' layer
    envStep(s, ENV_CELL_VOID);
    oneFrame(s, NULL, "void, flat picture, models");
    CHECK(eyesOwn(firstProjection(&s->out), FAKE_MODEL, FAKE_MODEL_RIGHT, 2160, 2160));
    // The view filler the picture's own layer uses (xr_session.c curveRecord)
    XrView views[2];
    memset(views, 0, sizeof(views));
    XrCompositionLayerProjectionView pv[2];
    XrSwapchain pic[2] = { (XrSwapchain)(uintptr_t)0x7004, (XrSwapchain)(uintptr_t)0x7014 };
    for (int e = 0; e < 2; e++) {
        views[e].pose.orientation.w = 1.0f;
        views[e].pose.position.x = e ? 0.032f : -0.032f;
        views[e].fov = (XrFovf){ -0.9f, 0.8f, 0.85f, -0.95f };
        xrProjectionEye(&pv[e], &views[e], pic[e], 3456, 3456);
        CHECK(pv[e].type == XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW);
        CHECK(pv[e].pose.position.x == views[e].pose.position.x && pv[e].fov.angleLeft == views[e].fov.angleLeft);
    }
    XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
    layer.viewCount = 2;
    layer.views = pv;
    CHECK(eyesOwn(&layer, pic[0], pic[1], 3456, 3456));
    // What the check refuses: one swapchain for both eyes, the old halves of a
    // double wide image, an eye past 3458
    pv[1].subImage.swapchain = pic[0];
    CHECK(!xrProjectionEyesOwn(&layer));
    pv[1].subImage.swapchain = pic[1];
    pv[1].subImage.imageRect.offset.x = 2160;
    pv[1].subImage.imageRect.extent.width = 2160;
    CHECK(!xrProjectionEyesOwn(&layer));
    xrProjectionEye(&pv[1], &views[1], pic[1], 3459, 2160);
    CHECK(!xrProjectionEyesOwn(&layer));
    xrProjectionEye(&pv[1], &views[1], pic[1], 3458, 3458);
    CHECK(xrProjectionEyesOwn(&layer));
    layer.viewCount = 1;
    CHECK(!xrProjectionEyesOwn(&layer));
    scene_free(s);
}

int main(int argc, char** argv) {
    // The held places are opt-in since issue #5 (xr_layers.c holdPlace); these checks cover them
    setenv("MLXR_HOLD_PLACES", "1", 1);
    const char* g = argc > 1 ? argv[1] : "all";
    int all = !strcmp(g, "all");
    if (all || !strcmp(g, "room")) roomGroup();
    if (all || !strcmp(g, "env")) envGroup();
    if (all || !strcmp(g, "budget")) budgetGroup();
    if (all || !strcmp(g, "click")) clickGroup();
    if (all || !strcmp(g, "room_panels")) roomPanelsGroup();
    if (all || !strcmp(g, "one_layer")) oneLayerGroup();
    if (all || !strcmp(g, "eye_swapchains")) eyeSwapchainsGroup();
    char name[32];
    snprintf(name, sizeof(name), "m5 %s", g);
    return checksDone(name);
}
