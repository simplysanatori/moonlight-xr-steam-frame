// Moonlight XR Native: the context and config.ini. Upstream's renderer got its
// starting state from nativeInit's arguments and a row of JNI setters, and
// handed every change back to Java (IN_SETTING, IN_POSE) to store in the
// Android preferences (XrRenderer.applySetting, saveScreenPose). Here both
// directions go through ui/settings.c's Settings, which is config.ini. No
// OpenXR calls, so the tests reach all of it. GPLv3.
#include "xr_native.h"
#include "xr_pad_bridge.h"
#include "../input/gamepads.h"
#include "xr_keyboard.h"
#include "xr_host.h"
#include "xr_depth.h"
#include "mlxr_log.h"
#include "xr_stream_prefs.h"
#include "../video/vk_import.h"

#include <stdatomic.h>

// Native (lane wave1-burst): [stream] rfi_idr_ms for the stream session (xr_stream_prefs.h)
static atomic_int g_rfiIdrMs = MLXR_RFI_IDR_MS_DEFAULT;

void xrStreamPrefsSetRfiIdrMs(int ms) { atomic_store(&g_rfiIdrMs, ms < 0 ? 0 : ms); }
int xrStreamPrefsRfiIdrMs(void) { return atomic_load(&g_rfiIdrMs); }

// Native (lane wave1-failover): [stream] failover and failover_burst_ms (off, 3000 ms until the settings are applied)
static atomic_int g_failover = 0, g_failoverBurstMs = 3000;

void xrStreamPrefsSetFailover(int on, int burstMs) {
    atomic_store(&g_failover, on != 0);
    atomic_store(&g_failoverBurstMs, burstMs);
}
int xrStreamPrefsFailover(void) { return atomic_load(&g_failover); }
int xrStreamPrefsFailoverBurstMs(void) { return atomic_load(&g_failoverBurstMs); }

void xrStreamPrefsFromSettings(const Settings* s) {
    xrStreamPrefsSetRfiIdrMs(s->rfi_idr_ms); // Native (lane wave1-burst): read at the next stream start
    xrStreamPrefsSetFailover(s->failover, s->failover_burst_ms); // Native (lane wave1-failover): read every second
}

// ---- what nativeInit set ---------------------------------------------------

void xrCtxDefaults(XrCtx* ctx, int videoWidth, int videoHeight, int fps) {
    ctx->videoWidth = videoWidth > 0 ? videoWidth : 1920;
    ctx->videoHeight = videoHeight > 0 ? videoHeight : 1080;
    ctx->streamFps = fps;
    ctx->perfLevel = PERF_LEVEL_SUSTAINED_HIGH;
    ctx->depthRateSetting = DEPTH_RATE_DEFAULT;
    depthGovernorStart(&ctx->depthGov, DEPTH_RATE_DEFAULT);
    // Flat until config.ini's depth_source says otherwise (xrDepthConfigure,
    // from xrApplySettings)
    ctx->stereoMode = DEPTH_MODE_OFF;
    ctx->stereoLive = 0;
    ctx->drawnEyes = 1;
    ctx->zoomPct = ZOOM_MIN_PCT;
    ctx->zoomX = ZOOM_PAN_DEFAULT;
    ctx->zoomY = ZOOM_PAN_DEFAULT;
    ctx->glowPart[2] = ctx->glowPart[3] = 1.0f;
    ctx->depthModel = -1;
    ctx->depthTexW = 512;
    ctx->depthTexH = 288;
    atomic_init(&ctx->depthStagedIndex, 0);
    atomic_init(&ctx->depthGaveUp, 0);
    // 0.25 measured best on a captured frame: same 5 px edge as tighter
    // values with a tenth of the speckle
    ctx->upsampleSigmaR = 0.25f;
    ctx->upsampleEnabled = 1;
    ctx->occlusionEnabled = 1;
    // Native (lane wave5-depth, PLAN 5.2): on, as it fixes the fur on one
    // side of a subject in one eye (#36, #46)
    ctx->holeFill = 1;
    ctx->depthGlobal = 1.0f;
    ctx->depthLocal = 1.0f;
    ctx->depthThreads = DEPTH_THREADS_DEFAULT;
    // The warp's edges: sample held inside the frame, shift faded out over
    // the last few pixels each side, and each eye's rectangle a texel clear
    // of the seam between them. The cubic depth read is off for its cost.
    ctx->srcInsetOn = 1;
    ctx->edgeFadePx = EDGE_FADE_PX;
    ctx->depthCubic = 0;
    // Off until it earns its place in a blind comparison on device
    ctx->depthSharp = 0.0f;
    ctx->separationOverride = -1.0f;
    ctx->separationPref = 0.006f;
    // Native: upstream's debug properties as environment variables
    // (MLXR_SEPARATION in tenths of a percent, MLXR_DEPTH_CUBIC,
    // MLXR_OCCLUSION, MLXR_UPSAMPLE, MLXR_EDGE_FADE in pixels, MLXR_HOLE_FILL)
    const char* knob = getenv("MLXR_SEPARATION");
    if (knob != NULL && *knob) ctx->separationOverride = (float)atof(knob) / 1000.0f;
    knob = getenv("MLXR_DEPTH_CUBIC");
    if (knob != NULL && *knob) ctx->depthCubic = atoi(knob) != 0;
    knob = getenv("MLXR_OCCLUSION");
    if (knob != NULL && *knob) ctx->occlusionEnabled = atoi(knob) != 0;
    knob = getenv("MLXR_UPSAMPLE");
    if (knob != NULL && *knob) ctx->upsampleEnabled = atoi(knob) != 0;
    knob = getenv("MLXR_HOLE_FILL");
    if (knob != NULL && *knob) ctx->holeFill = atoi(knob) != 0;
    knob = getenv("MLXR_EDGE_FADE");
    if (knob != NULL && *knob) {
        int px = atoi(knob);
        ctx->edgeFadePx = px < 0 ? 0 : (px > EDGE_FADE_MAX_PX ? EDGE_FADE_MAX_PX : px);
    }
    ctx->sessionState = XR_SESSION_STATE_UNKNOWN;
    ctx->seamInset = 1;
    ctx->panelCurve = -1.0f;
    ctx->panelSeparation = -1.0f;
    ctx->separationCurrent = 0.005f;
    ctx->defaultSeparation = 0.005f;
    ctx->defaultConvergence = 0.5f;
    ctx->convergence = 0.5f;
    ctx->presetUnits[COG_PRESET_COMFORT] = 2;
    ctx->presetUnits[COG_PRESET_BALANCED] = 5;
    ctx->presetUnits[COG_PRESET_STRONG] = 8;
    ctx->cogDragSlider = -1;
    ctx->cogDragHand = -1;
    ctx->cogDragFace = -1;
    ctx->cogHoverSlider = -1;
    ctx->cogHoverCell = -1;
    ctx->fadeNs = FADE_NS;
    // Native: no splash is drawn (nothing to wait for that takes long), so it
    // starts gone, which is also what lets input and notices through
    ctx->splash.phase = SPLASH_GONE;
    noticeInit(&ctx->notices);
    ctx->toastDrawnKind = -1;
    ctx->kbHoverKey = -1;
    kbfInit(&ctx->kbFull);
    kbHoldInit(&ctx->kbHold);
    ctx->kbLayoutShown = -1;
    ctx->pickerHover = -1;
    ctx->pickerPick = -1;
    // Native: the pointer's smoothing as M2 shipped it, see xr_renderer.h
    ctx->pointerMinCutoff = nativePointerTunable("MLXR_POINTER_MIN_CUTOFF", NATIVE_POINTER_MIN_CUTOFF);
    ctx->pointerBetaPerPx = nativePointerTunable("MLXR_POINTER_BETA", NATIVE_POINTER_BETA_PER_PX);
    ctx->pointerBeta = ctx->pointerBetaPerPx * (float)ctx->videoWidth;
    ctx->clickHoldPx = clickHoldPixelsFromEnv();
    clickHoldReset(&ctx->clickHold);
    // Native (lane pointer-clicks)
    ctx->pressCfg.stabilise = pressStabiliseFromEnv();
    ctx->pressCfg.doublePx = doubleClickPxFromEnv();
    ctx->doubleClickDeg = doubleClickDegFromEnv();
    // Native (lane double-click): the double-click time, press to press
    ctx->pressCfg.doubleNs = (int64_t)(doubleClickMsFromEnv() * 1000000.0f);
    ctx->stickRightClick = stickRightClickFromEnv();
    // Native (lane wave2-lightgun-gyro): the recoil is on unless config.ini says otherwise
    ctx->lightgunRecoilSetting = 1;
    ctx->padGyroPrevWho = -2;
    // Native (lane wave2-bind-wire): the variables above are the Normal level
    // with any that is set taken in, until config.ini says otherwise
    ctx->clickSteady = CLICK_STEADY_NORMAL;
    ctx->scrollSpeed = SCROLL_SPEED_DEFAULT;
    ctx->stickMouseSpeed = STICK_MOUSE_SPEED_DEFAULT;
    pressFixReset(&ctx->pressFix);
    ctx->aimMinCutoff = NATIVE_AIM_MIN_CUTOFF;
    ctx->aimBeta = AIM_BETA;
    ctx->pointerWake = POINTER_WAKE_SEC;
    ctx->pointerSleep = POINTER_SLEEP_SEC;
    ctx->beamWidth = 0.010f;
    ctx->raySetting = 1;
    ctx->rayDrawnSaid = -1;
    ctx->dotOn = 1;
    ctx->headAimSensitivity = HEAD_AIM_SENSITIVITY_DEFAULT;
    ctx->headAimDeadZone = HEAD_AIM_DEADZONE_DEFAULT;
    headAimReset(&ctx->headAim);
    pointerNudgeReset(&ctx->headAimNudge);
    ctx->headAimSaid = -1;
    ctx->mouseSpeed = MOUSE_SPEED_DEFAULT;
    ctx->motion.speed = MOTION_AIM_SPEED_DEFAULT;   // native (lane motionaim-160)
    ctx->steamKb.in = ctx->steamKb.out = -1;   // native (lane steamkb-160)
    ctx->headLookPxDeg = HEAD_AIM_SENSITIVITY_DEFAULT;
    ctx->opentrackPort = OPENTRACK_PORT_DEFAULT;
    ctx->dwellFraction = -1.0f;
    ctx->mouse.ring = -1.0f;   // native (lane laser-mouse)
    ctx->gazeValid = -1;
    ctx->gazeSupportFlag = -1;
    ctx->assistDotSize = ACCESS_DOT_DEFAULT;   // native (lane a11y-2)
    ctx->cogPointV = -1.0f;
    ctx->eyeCalResult = -1;   // native (lane eye-calibration): no run this session
    ctx->gazeRaw.orientation.w = 1.0f;
    auxDevInit(&ctx->auxDev);
    auxClickReset(&ctx->auxGest);
    assistPlayReset(&ctx->assistPlay);
    gazeFallReset(&ctx->gazeFall);
    ctx->padDeadzone = PAD_STICK_DEADZONE_DEFAULT;
    padTuneInit(&ctx->padTune);
    ctx->padShortcut = PAD_SHORTCUT_MENU_GRIP;
    padToggleReset(&ctx->padToggle);
    padChordReset(&ctx->padChord, 0);
    padRest(&ctx->pad);
    ctx->padResting = 1;
    ctx->ambiOverride = -1;
    for (int row = 0; row < PICTURE_VALUES; row++) {
        ctx->pictureUnits[row] = pictureDefault(row);
    }
    ctx->grade = pictureGradeFor(ctx->pictureUnits);
    ctx->gradeOn = 0;
    // The room's own light off the picture, and each room's own rows as its
    // table row starts them, until the preferences are handed down
    roomLevelsFromTable(ctx);
    // Same for the room, which the picker sets and a property can force, and
    // its scale and brightness (native: environment variables stand in for
    // upstream's debug properties)
    const char* room = getenv("MLXR_ROOM");
    const char* roomScale = getenv("MLXR_ROOM_SCALE");
    const char* roomDim = getenv("MLXR_ROOM_DIM");
    ctx->roomOverride = room != NULL && *room ? atoi(room) : -1;
    ctx->roomScaleOverride = roomScale != NULL && *roomScale ? (float)atof(roomScale) : -1.0f;
    ctx->roomDimOverride = roomDim != NULL && *roomDim ? (float)atof(roomDim) : -1.0f;
    // Roughly ten frames to cross a scene cut, which reads as the glow
    // following the picture rather than flickering with it
    ctx->ambiSmooth = 0.08f;
    // Letterbox detection on, starting from the whole frame
    ctx->ambiBarDetect = 1;
    ctx->ambiCrop[0] = 0.0f;
    ctx->ambiCrop[1] = 0.0f;
    ctx->ambiCrop[2] = 1.0f;
    ctx->ambiCrop[3] = 1.0f;
    ctx->envResTier = ENV_RES_STANDARD;
    ctx->loggedChoice = -1;
    // Every cell of the picker: passthrough, the void and the three rooms
    ctx->pickerCells = ENV_CELL_COUNT;
    ctx->maxLayerCount = 16;
    ctx->launcherHoverHit = -1;
    ctx->launcherPressHit = -1;
    ctx->lastHand = -1;
}

// ---- the placement ----------------------------------------------------------

static int iround(float v) {
    return (int)lroundf(v);
}

void xrDefaultPlacement(float* distance, float* width, float* curvature) {
    Settings d;
    settings_defaults(&d);
    *distance = (float)d.screen_distance_cm / 100.0f;
    *width = (float)d.screen_width_cm / 100.0f;
    *curvature = (float)d.screen_curve / 100.0f;
}

void xrPoseToSettings(const float* p, float curve, Settings* s) {
    // screenPitch and screenRoll read the pose off a context; one kept for it
    // (the frame loop's thread only)
    static XrCtx* tmp;
    if (tmp == NULL && (tmp = calloc(1, sizeof(XrCtx))) == NULL) {
        return;
    }
    tmp->screenPose.position.x = p[0];
    tmp->screenPose.position.y = p[1];
    tmp->screenPose.position.z = p[2];
    tmp->screenPose.orientation.x = p[3];
    tmp->screenPose.orientation.y = p[4];
    tmp->screenPose.orientation.z = p[5];
    tmp->screenPose.orientation.w = p[6];
    tmp->screenPose.orientation = quatNorm(tmp->screenPose.orientation);
    float d = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    const float deg = 180.0f / (float)M_PI;
    s->screen_distance_cm = iround(d * 100.0f);
    s->screen_height_cm = iround(p[1] * 100.0f);
    // The direction it sits in, left of straight ahead; straight overhead has none
    s->screen_azimuth_deg = p[0] * p[0] + p[2] * p[2] > 1e-6f ? iround(atan2f(-p[0], -p[2]) * deg) : 0;
    s->screen_tilt_deg = iround(screenPitch(tmp) * deg);
    // Clockwise as the viewer sees it, which lowers the right edge screenRoll
    // counts as positive
    s->screen_rotate_deg = iround(-screenRoll(tmp) * deg);
    s->screen_curve = iround((curve >= 0.0f ? curve : 0.0f) * 100.0f);
    s->screen_width_cm = iround(p[7] * 100.0f);
    settings_clamp(s);
}

void xrPoseFromSettings(const Settings* s, float* p) {
    const float rad = (float)M_PI / 180.0f;
    float d = (float)s->screen_distance_cm / 100.0f;
    float y = (float)s->screen_height_cm / 100.0f;
    if (y > d) y = d;
    if (y < -d) y = -d;
    float h = sqrtf(d * d - y * y);
    float az = (float)s->screen_azimuth_deg * rad;
    XrQuaternionf q = screenOrient(az, (float)s->screen_tilt_deg * rad, -(float)s->screen_rotate_deg * rad);
    float curve = (float)s->screen_curve / 100.0f;
    p[0] = -h * sinf(az);
    p[1] = y;
    p[2] = -h * cosf(az);
    p[3] = q.x;
    p[4] = q.y;
    p[5] = q.z;
    p[6] = q.w;
    p[7] = (float)s->screen_width_cm / 100.0f;
    // updatePlacement's radius for this curve: 4x the distance gently curved,
    // down to the distance itself wrapped round the viewer
    p[8] = (d > 0.01f ? d : 0.01f) * (1.0f + 3.0f * (1.0f - curve));
    p[9] = curve;
}

// ---- config.ini -> context ------------------------------------------------------

// The picker's cell for a stored environment id and back (settings.h ENV_ID_*,
// the environment key's 1 passthrough, 2 void, 3..5 the rooms)
int xrCellForEnvironment(int env) {
    switch (env) {
    case ENV_ID_PASSTHROUGH: return ENV_CELL_PASSTHROUGH;
    case ENV_ID_HOME_THEATER: return ENV_CELL_HOME_THEATER;
    case ENV_ID_GRAND_CINEMA: return ENV_CELL_GRAND_CINEMA;
    case ENV_ID_SYNTHWAVE: return ENV_CELL_SYNTHWAVE;
    default: return ENV_CELL_VOID;
    }
}

int xrEnvironmentSetting(int cell) {
    switch (cell) {
    case ENV_CELL_PASSTHROUGH: return 1;
    case ENV_CELL_HOME_THEATER: return 3;
    case ENV_CELL_GRAND_CINEMA: return 4;
    case ENV_CELL_SYNTHWAVE: return 5;
    default: return 2;
    }
}

// Native (lane wave6-i18n): the headset UI's language ([ui] language, PLAN 6.1). Read once, at
// the first xrApplySettings of the process (the session's start) or the flat window's start, so every
// panel is drawn in one language; a change in config.ini or the launcher takes effect at the next start.
void xrLanguageStart(const Settings* s) {
    static int done;
    if (done) {
        return;
    }
    done = 1;
    int want = settings_ui_language(s);
    char msg[768];
    int got = ui_lang_start(want, msg, sizeof msg);
    if (got == want) {
        LOGI("%s, %s", msg, s->language == 0 ? "auto: the locale" : "from [ui] language");
    } else {
        LOGW("%s", msg);
    }
    if (s->keyboard_keymap == KB_MAP_KOREAN) {
        int has = ui_kb_hangul_start(msg, sizeof msg);
        if (has) LOGI("%s", msg);
        else LOGW("%s", msg);
    }
    if (s->keyboard_keymap == KB_MAP_JAPANESE) {
        int has = ui_kb_japanese_start(msg, sizeof msg);
        if (has) LOGI("%s", msg);
        else LOGW("%s", msg);
    }
}

void xrApplySettings(XrCtx* ctx, const Settings* s) {
    xrLanguageStart(s);
    ctx->overlayVisible = s->stats;
    ctx->statsStyle = s->stats_style >= STATS_STYLE_FULL && s->stats_style <= STATS_STYLE_GRAPHS ? s->stats_style : STATS_STYLE_FULL;
    // Native (lane stats-view)
    ctx->statsPosition = s->stats_position >= STATS_POS_LEFT && s->stats_position <= STATS_POS_BOTH ? s->stats_position : STATS_POS_FRONT;
    xrHostPosition(ctx, s->pc_keys_position);   // native (lane deck-160)
    ctx->pcKeysWrist = s->pc_keys_wrist == PC_KEYS_WRIST_RIGHT ? PC_KEYS_WRIST_RIGHT : PC_KEYS_WRIST_LEFT;
    ctx->statsWristSide = s->stats_wrist_side == STATS_WRIST_INSIDE ? STATS_WRIST_INSIDE : STATS_WRIST_BACK;
    ctx->sharpenMode = s->sharpening;
    ctx->supersampleMode = s->supersampling;
    ctx->pictureFilter = s->picture_filter;
    ctx->chromaFromLuma = s->chroma_from_luma;
    ctx->diagHistoryOn = s->session_history != 0;   // native (lane diag-160)
    ctx->ambilightOn = s->glow;
    ctx->ambiIntensity = (float)s->glow_level / 100.0f;
    ctx->glowSpread = s->glow_spread;   // native (issue #7)
    ctx->foveated = s->foveated;   // native (1.3.4): the row's value; the layer was set at the start
    ctx->flatvrStart = s->flatvr_start;   // native (lane flatvr-140)
    ctx->flatvrWindow = s->flatvr_window;
    ctx->cpuAllCores = s->cpu_all_cores != 0;   // native (1.4.0)
    ctx->hotspotOff = s->hotspot_off != 0;   // native (lane flatfix2)
    ctx->vrRateRestart = s->vr_rate_restart != 0;   // native (lane vrrate)
    xrSplitFromSettings(ctx, s);   // native (lane screens-160)
    xrPassWinFromSettings(ctx, s);   // native (lane pass-160)
    ctx->tenBitOn = s->ten_bit != 0;   // native (lane hdr10)
    ctx->hdrOn = s->hdr != 0;
    ctx->hdrWhite = settings_hdr_white_nits(s->hdr_white);
    ctx->hdrBlack = s->hdr_black;
    ctx->hdrSaturation = s->hdr_saturation;
    mlxr_vkimp_set_hdr_white((float)ctx->hdrWhite);
    mlxr_vkimp_set_hdr_look(ctx->hdrBlack, ctx->hdrSaturation);
    if (!ctx->foveatedStartKnown) {
        ctx->foveatedStartOn = s->foveated == FOVEATED_AUTO ? FOVEATED_AUTO_IS_ON : s->foveated == FOVEATED_ON;
        ctx->foveatedStartKnown = 1;
    }
    xrZoomFromSettings(ctx, s);
    ctx->bgDim = s->bg_dim;
    settings_void_rgb(s, ctx->voidColor);
    ctx->eyeBalance = (float)s->eye_balance / 100.0f;
    ctx->roomLightOn = s->screen_light;
    for (int style = ROOM_STYLE_FIRST; style <= ROOM_STYLE_LAST; style++) {
        const RoomSettings* r = &s->room[style - ROOM_STYLE_FIRST];
        ctx->roomBrightness[style] = r->brightness;
        ctx->roomGlow[style] = r->glow;
        ctx->roomLightLevel[style] = r->light;
        ctx->roomScreen[style] = r->screen;
        ctx->roomSeat[style] = r->seat;
    }
    ctx->headLockedPref = s->head_locked;
    // Native (lane layout): Follow, its leash, the angular-size lock and the per app switch
    ctx->followOn = s->head_follow && !s->head_locked;
    ctx->followLeashDeg = s->follow_leash_deg;
    ctx->angularLockOn = s->angular_lock;
    ctx->perAppOn = s->per_app;
    ctx->perAppLookOn = s->per_app_look;
    ctx->pointerSleepOn = s->pointer_sleep;
    ctx->modelKind = s->controller_model;
    ctx->modelOn = s->controller_model != CONTROLLER_MODEL_OFF;
    xrSetClickSound(ctx, s->click_sound);
    noticeSetLevel(&ctx->notices, s->notices);
    // Native (1.3.4): the file keeps the nearest of its own tab names (cogTabToFile), so a panel already
    // on a tab that is written as that name stays on it
    if (cogTabToFile(ctx->cogTab) != s->cog_tab) {
        ctx->cogTab = cogTabFromFile(s->cog_tab);
    }
    xrSetShowRay(ctx, s->show_ray);
    ctx->dotOn = s->pointer_dot;
    ctx->kbLayout = s->keyboard_layout == KB_LAYOUT_FULL ? KB_LAYOUT_FULL : KB_LAYOUT_COMPACT;
    ctx->kbMap = s->keyboard_keymap;
    ctx->typeText = kbTypesText(s->type_text, s->accent_keys, s->keyboard_keymap, 0);
    kbfSetHoldMs(&ctx->kbFull, s->keyboard_hold_ms);
    xrSetHeadAim(ctx, s->head_aim, s->head_aim_sensitivity, s->head_aim_deadzone);
    // The stick dead zone is the launcher slider's when it was moved, else Moonlight's own
    // default of 7 percent, the preference upstream hands down
    ctx->padStartMode = s->controllers_start;   // native (lane ft-aim)
    ctx->stickMouseSpeed = s->stick_mouse_speed;
    xrSetGamepad(ctx, s->gamepad_toggle, padDeadzonePercentFromLauncher(gamepadsGetDeadzone()));
    xrSetPadGrip(ctx, s->pad_grip);
    // Native (1.6.0): each controller's own tuning
    PadTune tune = { { s->pad_deadzone_left, s->pad_deadzone_right }, { s->pad_trigger_left, s->pad_trigger_right },
                     { s->pad_curve_left, s->pad_curve_right }, { s->pad_rumble_left, s->pad_rumble_right } };
    xrSetPadTune(ctx, &tune);
    xrSetClickSteadiness(ctx, s->click_steadiness);
    ctx->mouseSwitch = s->mouse_switching;   // native (lane laser-mouse): from the next frame
    xrSteamSetting(ctx, s->steam_controller_pointer);   // native (lane steam-controller)
    // Native (lane wave2-lightgun-gyro): the lightgun pointer policy, and the gamepad's gyro
    xrSetLightgun(ctx, s->lightgun, s->lightgun_reload, s->lightgun_recoil);
    xrSetPadGyro(ctx, s->pad_gyro, s->pad_gyro_ratchet);
    xrSetGyroMouse(ctx, s->gyro_mouse, s->gyro_mouse_speed);   // native (1.6.0)
    xrSetMotionAimHand(ctx, s->motion_aim_hand);   // native (lane ft-aim)
    xrSetMotionAimTune(ctx, s->motion_aim_vertical, s->motion_aim_accel, s->motion_aim_deadzone);
    xrSetMotionAim(ctx, s->motion_aim, s->motion_aim_speed);   // native (lane motionaim-160)
    ctx->steamKb.setting = s->keyboard == KEYBOARD_STEAM || s->keyboard == KEYBOARD_FULLKB ? s->keyboard : KEYBOARD_OURS;   // native (lane steamkb-160)
    ctx->wristGlanceOn = s->wrist_glance != 0;   // native (lane wristglance-160)
    // Native (lane wave4-headinput): head-look (PLAN 4.4)
    xrSetHeadLook(ctx, s->head_look, s->head_look_px_deg);
    xrSetOpentrack(ctx, s->opentrack, s->opentrack_host, s->opentrack_port); // PLAN 4.5
    xrSetPointerSource(ctx, s->pointer_source, s->head_dwell_ms);              // PLAN 6.5
    ctx->assistDotSize = accessDotClamp(s->assist_dot_size);                   // native (lane a11y-2)
    ctx->assistDwellStyle = s->assist_dwell_style == DWELL_STYLE_RADIAL ? DWELL_STYLE_RADIAL : DWELL_STYLE_SIMPLE;
    xrEyeCalFromSettings(ctx, s->eye_calibration);   // native (lane eye-calibration)
    // native (lane a11y-final): assist_headset_button and assist_click_path are a future feature's
    // (docs/dev/accessibility.md): still keys of config.ini, so a file with them reads as before, but
    // not read here, so the app never takes the headset button or reads that path
    xrSetMouseMode(ctx, s->mouse_mode);           // native (lane headinput-finish, PLAN 4b.10)
    xrSetPointHand(ctx, s->point_hand);           // native (lane onehand-160)
    xrSetMouseSpeed(ctx, s->mouse_speed);
    xrPadBridgeSetBackAsGuide(s->back_as_guide);  // native (lane headinput-finish, PLAN 4b.10)
    xrSetScrollSpeed(ctx, s->scroll_speed);
    // Native (lane mouse-160): the other way round, the mouse and the trackpads on one switch and every stick on the other
    ctx->scrollRev = s->reverse_scroll_sticks;
    evmouse_set_reverse_scroll(s->reverse_scroll_mouse);
    evmouse_set_swap_buttons(s->swap_mouse_buttons);
    gamepadsSetReverseScroll(s->reverse_scroll_mouse, s->reverse_scroll_sticks);
    xrPadBridgeSetFlip(s->flip_face_buttons);
    // Native (lane wave2b-padmouse): the same switch for the physical pads, live (the stream start
    // sets it too), and the pad-as-mouse and pad arbitration settings
    gamepadsSetFlipFaceButtons(s->flip_face_buttons);
    gamepadsSetPadMouse(s->pad_mouse_chord, s->pad_mouse_scroll);
    gamepadsSetArbitration(s->pad_arbitration);
    gamepadsSetPadTrackpad(s->pad_trackpad); // native (1.6.0)
    xrPadBridgeSetRumble(s->rumble_mix, s->rumble_intensity);
    xrStreamPrefsFromSettings(s);
    int picture[PICTURE_VALUES];
    for (int row = 0; row < PICTURE_VALUES; row++) {
        picture[row] = settings_picture_value(s, row);
    }
    xrSetPicture(ctx, picture);
    int presets[COG_PRESET_CELLS];
    ui_presets_for(s, presets);
    xrSetDepthDefaults(ctx, settings_model_default_separation(s), 50, presets);
    ctx->separationPref = separationOf(settings_separation_units(s));
    ctx->separationCurrent = ctx->separationPref;
    ctx->convergence = (float)settings_convergence_percent(s) / 100.0f;
    // Native (lane wave5-depth, PLAN 5.1): the Edge setting is the upsample's
    // two knobs; 0 leaves them as upstream has them
    depthEdgeParams(s->edge_sharpness, &ctx->upsampleSigmaR, &ctx->depthSharp);
    // PLAN 5.4: the motion reset, percent of luma to a fraction; 0 off
    ctx->depthMotion = (float)s->motion_reset / 100.0f;
    ctx->depthSteady = s->steady_depth;
    ctx->swapEyes = s->swap_eyes;   // native (lane depth3d-160)
    ctx->ipdAware = s->ipd_aware;   // native (lane sbs-ipd)
    // PLAN 5.6: upstream's depth scale (depthLocal = vrDepthScale / 100) and
    // the overall shape's gain
    ctx->depthGlobal = (float)s->depth_global / 100.0f;
    ctx->depthLocal = (float)s->depth_scale / 100.0f;
    // PLAN 5.5: the model's threads, for the next time it starts
    ctx->depthThreads = s->depth_threads;
    xrSetDepthRate(ctx, s->depth_rate);
    // M6: the depth model or test pattern, and the 3D switch as last left
    xrDepthConfigure(ctx, s);
    // Native (lane picture-160): a pair's or a crop's shape before any width is taken from the file, so a Size is not held at
    // the double wide frame's
    xrPictureEdgesFrom(ctx, s);
    if (ctx->stereoMode == DEPTH_MODE_SBS || ctx->pictureShape || ctx->cropPct[0] || ctx->cropPct[1] || ctx->cropPct[2] || ctx->cropPct[3]) {
        xrPictureShape(ctx, ctx->frameWidth > 0 ? ctx->frameWidth : ctx->videoWidth,
                       ctx->frameHeight > 0 ? ctx->frameHeight : ctx->videoHeight);
    }
    xrBringBackFromSettings(ctx, s); // the bar's Bring here: the placement it goes back to
    // The placement saved last time, which the first frame keeps
    float pose[POSE_VALUES];
    xrPoseFromSettings(s, pose);
    xrSetScreenPose(ctx, pose);
    float distance, width, curvature;
    xrDefaultPlacement(&distance, &width, &curvature);
    ctx->prefCurvature = curvature;
    // Where the picture starts: passthrough, the void or a room
    int cell = xrCellForEnvironment(settings_environment_id(s));
    ctx->envResTier = s->env_res;
    ctx->roomAuto = s->env_res_auto;
    if (!ctx->roomAuto) {
        ctx->roomReduced = ctx->roomPressure = 0;
        ctx->roomWait = (QualityWait){ 0 };
    }
    xrSetEnvironment(ctx, cell);
    ctx->passthrough = cell == ENV_CELL_PASSTHROUGH;
    ctx->ptControllersOk = s->passthrough_controllers_ok;   // native (1.3.4): the passthrough sheets' answers
    ctx->ptGlowOk = s->passthrough_glow_ok;
    ctx->handsEnabled = s->hand_tracking;
    xrSetHandHint(ctx, s->hand_tracking && !s->hand_hint_seen);
    // Native (lane wave3-cards): the first-run card and the pad card
    xrCardsApplySettings(ctx, s);
}

// ---- context -> config.ini ---------------------------------------------------------

void xrSettingsFromCtx(XrCtx* ctx, Settings* s) {
    s->stats = ctx->overlayVisible;
    s->stats_style = ctx->statsStyle;
    s->stats_position = ctx->statsPosition;   // native (lane stats-view)
    s->pc_keys_position = ctx->pcKeysPosition;   // native (lane deck-160)
    s->pc_keys_wrist = ctx->pcKeysWrist;         // native (lane pckeys-160)
    s->motion_aim = ctx->motion.setting;   // native (lane motionaim-160)
    s->motion_aim_speed = ctx->motion.speed;
    s->keyboard = ctx->steamKb.setting;   // native (lane steamkb-160)
    s->wrist_glance = ctx->wristGlanceOn;   // native (lane wristglance-160)
    s->sharpening = ctx->sharpenMode;
    s->supersampling = ctx->supersampleMode;
    s->picture_filter = ctx->pictureFilter;
    s->env_res_auto = ctx->roomAuto;
    s->passthrough_window = ctx->passWinOn;   // native (lane pass-160)
    s->steady_depth = ctx->depthSteady;   // native (lane depth3d-160)
    s->swap_eyes = ctx->swapEyes;
    s->chroma_from_luma = ctx->chromaFromLuma;
    s->glow = ctx->ambilightOn;
    s->glow_level = iround(ctx->ambiIntensity * 100.0f);
    s->glow_spread = ctx->glowSpread;   // native (issue #7)
    s->foveated = ctx->foveated;
    s->flatvr_start = ctx->flatvrStart;   // native (lane flatvr-140): flatvr.ini's, not config.ini's
    s->flatvr_window = ctx->flatvrWindow;
    s->cpu_all_cores = ctx->cpuAllCores;   // native (1.4.0)
    s->hotspot_off = ctx->hotspotOff;   // native (lane flatfix2)
    s->vr_rate_restart = ctx->vrRateRestart;   // native (lane vrrate)
    s->screen_split = ctx->split.want;   // native (lane screens-160)
    s->ten_bit = ctx->tenBitOn;   // native (lane hdr10)
    s->hdr = ctx->hdrOn;
    s->hdr_white = ctx->hdrWhite;
    s->hdr_black = ctx->hdrBlack;
    s->hdr_saturation = ctx->hdrSaturation;
    xrZoomToSettings(ctx, s);
    s->bg_dim = ctx->bgDim;
    s->screen_light = ctx->roomLightOn;
    for (int style = ROOM_STYLE_FIRST; style <= ROOM_STYLE_LAST; style++) {
        RoomSettings* r = &s->room[style - ROOM_STYLE_FIRST];
        r->brightness = ctx->roomBrightness[style];
        r->glow = ctx->roomGlow[style];
        r->light = ctx->roomLightLevel[style];
        r->screen = ctx->roomScreen[style];
        r->seat = ctx->roomSeat[style];
    }
    s->pointer_sleep = ctx->pointerSleepOn;
    s->controller_model = controllerModelKind(ctx->modelOn, ctx->modelKind);
    s->passthrough_controllers_ok = ctx->ptControllersOk;   // native (1.3.4)
    s->passthrough_glow_ok = ctx->ptGlowOk;
    s->click_sound = ctx->clickSoundOn;
    s->notices = ctx->notices.level;
    s->click_steadiness = ctx->clickSteady;
    s->mouse_switching = ctx->mouseSwitch;
    s->scroll_speed = ctx->scrollSpeed;
    s->mouse_mode = ctx->mouseMode;
    s->point_hand = ctx->pointHand;   // native (lane onehand-160)
    s->cog_tab = cogTabToFile(ctx->cogTab);
    s->pointer_dot = ctx->dotOn;
    s->keyboard_layout = ctx->kbLayout;
    s->keyboard_keymap = ctx->kbMap;
    s->head_aim_sensitivity = ctx->headAimSensitivity;
    s->head_aim_deadzone = ctx->headAimDeadZone;
    for (int row = 0; row < PICTURE_VALUES; row++) {
        int* v = settings_picture_ptr(s, row);
        if (v != NULL) {
            *v = ctx->pictureUnits[row];
        }
    }
    // Native (owner's request: the 3D sliders did not move until let go): the
    // 3D tab's two tracks as they stand while being dragged. The panel is
    // drawn from this, and config.ini only has the value once the drag ends,
    // so without it the thumb, readout and preset mark sat on the old value
    // for the whole drag. Left alone while they agree, so a value the file
    // leaves to the depth model's own (-1) stays that.
    if (ctx->panelSeparation >= 0.0f
            && separationUnits(ctx->panelSeparation) != settings_separation_units(s)) {
        s->separation = separationUnits(ctx->panelSeparation);
    }
    if (iround(ctx->convergence * 100.0f) != settings_convergence_percent(s)) {
        s->convergence = iround(ctx->convergence * 100.0f);
    }
    // Native (lane wave3-tidy): and the depth model's five, kept in the ctx
    // the model reads every frame, so a drag shows on the panel as it moves
    s->edge_sharpness = iround(ctx->depthSharp * 100.0f);
    s->depth_scale = iround(ctx->depthLocal * 100.0f);
    s->depth_global = iround(ctx->depthGlobal * 100.0f);
    s->motion_reset = iround(ctx->depthMotion * 100.0f);
    s->eye_balance = iround(ctx->eyeBalance * 100.0f);
    // Native (lane a11y-2): the Accessibility tab's Dot size, so its thumb moves with a drag
    s->assist_dot_size = ctx->assistDotSize;
    // Native (lane eye-calibration): the calibration in force, so the tab's row says it once a run ends
    eyeCalFormat(&ctx->eyeCal, s->eye_calibration, sizeof(s->eye_calibration));
    if (ctx->placementValid) {
        float pose[POSE_VALUES];
        pose[0] = ctx->screenPose.position.x;
        pose[1] = ctx->screenPose.position.y;
        pose[2] = ctx->screenPose.position.z;
        pose[3] = ctx->screenPose.orientation.x;
        pose[4] = ctx->screenPose.orientation.y;
        pose[5] = ctx->screenPose.orientation.z;
        pose[6] = ctx->screenPose.orientation.w;
        pose[7] = xrScreenSize(ctx, SCREEN_SLOT_SHOWN); // native (lane aspect-ratio): the size
        pose[8] = ctx->screenRadius;
        pose[9] = ctx->panelCurve;
        // Native (lane splitcurve-160): the selected screen's curve on the panel, as the rest of its place
        xrPoseToSettings(pose, ctx->split.live ? effectiveCurvature(ctx) : xrCurveSetting(ctx), s);
    }
    xrBringBackToSettings(ctx, s); // the bar's Bring here: the placement it goes back to
    settings_clamp(s);
}

// XrRenderer.applySetting: one value the panel changed, into the file
int xrStoreSetting(XrCtx* ctx, Settings* s, int setting, int value) {
    Settings before = *s;
    switch (setting) {
    case SETTING_KEYBOARD_LAYOUT: s->keyboard_layout = value == KB_LAYOUT_FULL; break;
    case SETTING_SHARPEN: s->sharpening = value; break;
    case SETTING_SUPERSAMPLE: s->supersampling = value; break;
    case SETTING_STATS:
        // Native (1.3.4): the Stats row's cell. Off keeps the style for the next time.
        s->stats = value != 0;
        if (value > 0) s->stats_style = STATS_STYLE_FULL + value - 1;
        break;
    case SETTING_STATS_POS: s->stats_position = value >= STATS_POS_LEFT && value <= STATS_POS_BOTH ? value : STATS_POS_FRONT; break;   // native (lane stats-view)
    case SETTING_PC_KEYS_POS: s->pc_keys_position = value == PC_KEYS_WRIST || value == PC_KEYS_FLOAT ? value : PC_KEYS_PANEL; break;   // native (lane deck-160)
    case SETTING_MOTION_AIM: s->motion_aim = value != 0; break;   // native (lane motionaim-160)
    case SETTING_MOTION_AIM_SPEED: s->motion_aim_speed = value; break;
    case SETTING_KEYBOARD: s->keyboard = value == KEYBOARD_STEAM || value == KEYBOARD_FULLKB ? value : KEYBOARD_OURS; break;   // native (lane steamkb-160)
    case SETTING_WRIST_GLANCE: s->wrist_glance = value != 0; break;   // native (lane wristglance-160)
    case SETTING_STEADY_DEPTH: s->steady_depth = value != 0; break;   // native (lane depth3d-160)
    case SETTING_SWAP_EYES: s->swap_eyes = value != 0; break;
    case SETTING_LIGHTER_ROOMS: s->env_res_auto = value != 0; break;
    case SETTING_PASSWIN: s->passthrough_window = value != 0; break;   // native (lane pass-160)
    case SETTING_AMBILIGHT: s->glow = value != 0; break;
    case SETTING_ROOM_LIGHT: s->screen_light = value != 0; break;
    case SETTING_HEAD_LOCK:
        // The Head locked row's cell: Off 0, On 1, Follow 2
        s->head_locked = value == 1;
        s->head_follow = value == 2;
        break;
    case SETTING_PER_APP: s->per_app = value != 0; break;
    case SETTING_PER_APP_LOOK: s->per_app_look = value != 0; break;   // native (lane perapp-160)
    case SETTING_ANGULAR_LOCK: s->angular_lock = value != 0; break;
    case SETTING_FORGET_LAYOUT:
        // The layout kept for the app streaming now, and nothing kept again
        // until something about it changes
        if (ctx != NULL && settings_layout_forget(s, ctx->layoutHash)) {
            AppLayout now;
            settings_layout_snapshot(s, &now);
            _Static_assert(sizeof(AppLayout) == sizeof(ctx->layoutSeen), "layoutSeen holds an AppLayout");
            memcpy(ctx->layoutSeen, &now, sizeof(now));
            ctx->layoutSeenValid = 1;
            ctx->layoutPending = 0;
        }
        // Native (lane perapp-160): and its look, with the general settings in force again if it was
        if (ctx != NULL && settings_look_forget(s, ctx->layoutHash) && s->look_app) xrLookIntoContext(ctx, s);
        break;
    case SETTING_POINTER_SLEEP: s->pointer_sleep = value != 0; break;
    case SETTING_CLICK_SOUND: s->click_sound = value != 0; break;
    case SETTING_NOTICES: s->notices = value; break;
    case SETTING_CLICK_STEADY: s->click_steadiness = value; break;
    case SETTING_COG_TAB: s->cog_tab = cogTabToFile(value); break;
    case SETTING_MOUSE_MODE: s->mouse_mode = value; break;
    case SETTING_POINT_HAND: s->point_hand = value > 0 && value < POINT_HAND_COUNT ? value : POINT_HAND_EITHER; break;   // native (lane onehand-160)
    case SETTING_SCROLL_SPEED: s->scroll_speed = value; break;
    case SETTING_MOUSE_SWITCH: s->mouse_switching = value != 0; break;   // native (lane laser-mouse)
    case SETTING_CONTROLLER_MODEL:
        s->controller_model = value > CONTROLLER_MODEL_OFF && value < CONTROLLER_MODEL_COUNT ? value : CONTROLLER_MODEL_OFF;
        break;
    case SETTING_HEAD_AIM_SENSITIVITY: s->head_aim_sensitivity = value; break;
    case SETTING_HEAD_AIM_DEADZONE: s->head_aim_deadzone = value; break;
    case SETTING_AMBI_LEVEL: s->glow_level = value; break;
    case SETTING_SEPARATION: s->separation = value; break;
    case SETTING_CONVERGENCE: s->convergence = value; break;
    case SETTING_RESET_3D: settings_reset_3d(s); break;
    case SETTING_STEREO_SOURCE: s->stereo_source = xrStream3dStoreSource(ctx, value, s->stereo_source); break;
    case SETTING_DEPTH_SOURCE:   // native (1.3.3): the 3D tab's Depth model row, its three models only
        if (value == DEPTH_SOURCE_FULL || value == DEPTH_SOURCE_LIGHT || value == DEPTH_SOURCE_EDGEPAD) {
            s->depth_source = value;
        }
        break;
    case SETTING_EDGE: s->edge_sharpness = value; break;
    case SETTING_DEPTH_DETAIL: s->depth_scale = value; break;
    case SETTING_DEPTH_SHAPE: s->depth_global = value; break;
    case SETTING_MOTION_RESET: s->motion_reset = value; break;
    case SETTING_EYE_BALANCE: s->eye_balance = value; break;
    // Native (lane a11y-tab): the Accessibility tab
    case SETTING_POINTER_SOURCE:
        s->pointer_source = value >= 0 && value < POINTER_SOURCE_COUNT ? value : POINTER_SOURCE_CONTROLLER;
        break;
    case SETTING_HEAD_DWELL: s->head_dwell_ms = dwellMsClamp(value); break;
    case SETTING_ASSIST_DOT_SIZE: s->assist_dot_size = accessDotClamp(value); break;   // native (lane a11y-2)
    case SETTING_ASSIST_HEADSET_BUTTON: s->assist_headset_button = value != 0; break;
    case SETTING_ASSIST_DWELL_STYLE:   // native (lane radial-dwell)
        s->assist_dwell_style = value == DWELL_STYLE_RADIAL ? DWELL_STYLE_RADIAL : DWELL_STYLE_SIMPLE;
        break;
    case SETTING_EYE_CAL:   // native (lane eye-calibration): 1 the calibration in force, 0 none (Reset)
        if (value == 0 || ctx == NULL || !eyeCalFormat(&ctx->eyeCal, s->eye_calibration, sizeof(s->eye_calibration))) {
            s->eye_calibration[0] = 0;
        }
        break;
    case SETTING_PICTURE_BRIGHTNESS: s->picture_brightness = value; break;
    case SETTING_PICTURE_CONTRAST: s->picture_contrast = value; break;
    case SETTING_PICTURE_GAMMA: s->picture_gamma = value; break;
    case SETTING_PICTURE_SATURATION: s->picture_saturation = value; break;
    case SETTING_RESET_PICTURE: settings_reset_picture(s); break;
    case SETTING_RESET_ROOM: settings_reset_room(s); break;
    case SETTING_BG_DIM: s->bg_dim = value; break;
    case SETTING_GLOW_SPREAD: s->glow_spread = value; break;   // native (issue #7)
    case SETTING_PT_CONTROLLERS_OK: s->passthrough_controllers_ok = value != 0; break;   // native (1.3.4)
    case SETTING_PT_GLOW_OK:
        // I Understand on "Glow in Passthrough?" is also the glow's On that opened it
        s->passthrough_glow_ok = value != 0;
        if (value != 0) s->glow = 1;
        break;
    case SETTING_FLATVR_START: s->flatvr_start = value >= 0 && value <= 2 ? value : 0; break;   // native (lane flatvr-140)
    case SETTING_FLAT_WINDOW: s->flatvr_window = value != 0; break;
    case SETTING_CPU_CORES: s->cpu_all_cores = value != 0; break;   // native (1.4.0)
    case SETTING_HOTSPOT: s->hotspot_off = value != 0; break;   // native (lane flatfix2)
    case SETTING_VR_RATE: s->vr_rate_restart = value != 0; break;   // native (lane vrrate)
    case SETTING_SPLIT: s->screen_split = value > SPLIT_OFF && value < SPLIT_MODES ? value : SPLIT_OFF; break;   // native (lane screens-160)
    case SETTING_TEN_BIT: s->ten_bit = value != 0; break;   // native (lane hdr10)
    case SETTING_HDR: s->hdr = value != 0; break;
    case SETTING_HDR_WHITE: s->hdr_white = settings_hdr_white_nits(value); break;
    case SETTING_HDR_BLACK: s->hdr_black = value < HDR_BLACK_MIN ? HDR_BLACK_MIN : value > HDR_BLACK_MAX ? HDR_BLACK_MAX : value; break;
    case SETTING_HDR_SATURATION:
        s->hdr_saturation = value < HDR_SATURATION_MIN ? HDR_SATURATION_MIN : value > HDR_SATURATION_MAX ? HDR_SATURATION_MAX : value;
        break;
    case SETTING_FOVEATED:   // native (1.3.4): the row's cell, a choice made: 0 off, 1 on (auto is never chosen)
        s->foveated = value != 0 ? FOVEATED_ON : FOVEATED_OFF;
        break;
    case SETTING_POINTER_DOT:
        // The Controls tab's Ray row: both halves are saved. The bar's ray
        // button only flips the session (ctx->rayFlipped), which is not stored.
        s->pointer_dot = ctx != NULL ? ctx->dotOn : value >= 1;
        if (ctx != NULL) s->show_ray = ctx->raySetting != 0;
        break;
    case SETTING_ROOM_BRIGHTNESS:
    case SETTING_ROOM_GLOW:
    case SETTING_ROOM_LIGHT_LEVEL:
    case SETTING_ROOM_SCREEN:
    case SETTING_ROOM_SEAT: {
        // A room's own value, stored under the room showing (upstream
        // IN_SETTING_ROOM, which the input pass fills from the same)
        int style = ctx != NULL ? roomEffective(ctx) : 0;
        if (style < ROOM_STYLE_FIRST || style > ROOM_STYLE_LAST) {
            return 0;
        }
        RoomSettings* r = &s->room[style - ROOM_STYLE_FIRST];
        if (setting == SETTING_ROOM_BRIGHTNESS) r->brightness = value;
        else if (setting == SETTING_ROOM_GLOW) r->glow = value != 0;
        else if (setting == SETTING_ROOM_LIGHT_LEVEL) r->light = value;
        else if (setting == SETTING_ROOM_SEAT) r->seat = ctx->roomSeat[style];   // native: not the cell pressed
        else r->screen = value;
        break;
    }
    default:
        return 0;
    }
    settings_clamp(s);
    return !settings_equal(&before, s);
}

// ---- the bitrate a stream starts with (Native, lane wave4b-abr) ----------------

int xrStreamBitrate(const Settings* s, int pathKind, int argKbps, int width, int height, int fps, char* why, size_t whyCap) {
    int overrides[MLXR_ABR_KINDS];
    settings_abr_overrides(s, overrides);
    MlxrAbrStart st = mlxr_abr_start(pathKind, argKbps, s->bitrate_kbps, settings_default_bitrate_kbps(width, height, fps),
                                     overrides);
    char line[256];
    mlxr_abr_start_line(&st, line, sizeof(line));
    MLOG_I("%s", line);
    if (why != NULL && whyCap > 0) mlxr_abr_source_text(&st, why, whyCap);
    return st.kbps;
}
