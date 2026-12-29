// Moonlight XR Native, tests/m4: mlxr-ui-snapshot DIR. Puts the in-headset UI
// in each of its states without a headset (a CPU UI atlas and the ported
// xr_ui/xr_input/xr_layers code), builds the frame's layers as the session
// would, and composes them from one eye into DIR/<state>.png, with the layer
// count of each. Exits 1 if a state would go over SteamVR's 16 layers.
// GPLv3.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "scene.h"
#include "xr_host.h"
#include "xr_keyboard.h"

static const char* g_dir;
static int g_over;

static void shot(Scene* s, const char* name, const char* stats) {
    xrPanelsStats(s->ctx, &(int){ 0 }, &(double){ 0 });
    scene_frame(s, stats);
    int draws = 0;
    double ms = 0.0;
    xrPanelsStats(s->ctx, &draws, &ms);
    char path[600];
    snprintf(path, sizeof(path), "%s/%s.png", g_dir, name);
    int quads = scene_render(s, 1600, 1200, 84.0f, path);
    printf("%-22s %2u layers (%d quads), %d panel drawings %.1f ms avg -> %s\n", name, s->out.count, quads, draws,
           ms, path);
    if (s->out.count > 16) g_over = 1;
}

static Vec3 hand(void) {
    Vec3 h = { 0.25f, -0.35f, -0.3f };
    return h;
}

// Where a bar slot's button sits in the space
static Vec3 barButtonPoint(XrCtx* ctx, int slot) {
    BarFrame f = barFrame(ctx);
    Vec3 local;
    float side;
    barSlotPlacement(slot, f.width, f.height, &local, &side);
    Vec3 off = quatRotate(f.pose.orientation, local);
    Vec3 p = { f.pose.position.x + off.x, f.pose.position.y + off.y, f.pose.position.z + off.z };
    return p;
}

// A point of a panel at (u, v) of it
static Vec3 panelPoint(XrPosef pose, float w, float h, float u, float v) {
    Vec3 local = { (u - 0.5f) * w, (0.5f - v) * h, 0.0f };
    Vec3 off = quatRotate(pose.orientation, local);
    Vec3 p = { pose.position.x + off.x, pose.position.y + off.y, pose.position.z + off.z };
    return p;
}

int main(int argc, char** argv) {
    g_dir = argc > 1 ? argv[1] : "ui-snapshots";
    mkdir(g_dir, 0755);
    Scene* s = scene_new();
    s->ctx->alphaBlendSupported = 1;   // as the Frame's runtime: passthrough is there
    XrCtx* c = s->ctx;

    shot(s, "01-picture", NULL);

    c->hoverKind = HOVER_BAR;
    BarFrame f = barFrame(c);
    Vec3 pill = { f.pose.position.x, f.pose.position.y - (f.height * 0.5f + f.width * BAR_DROP_FRAC), f.pose.position.z };
    scene_ray_to(s, hand(), pill);
    shot(s, "02-bar", NULL);

    c->hoverKind = HOVER_COGBUTTON;
    c->cogButtonHot = 1;
    scene_ray_to(s, hand(), barButtonPoint(c, BAR_SLOT_COG));
    shot(s, "03-bar-cog-hover", NULL);
    scene_reset(s);

    // Native (lane bar-glare): the bar's Bring here button, outermost on the
    // left, under the ray
    c->hoverKind = HOVER_HEREBUTTON;
    scene_ray_to(s, hand(), barButtonPoint(c, BAR_SLOT_HERE));
    shot(s, "03b-bar-here-hover", NULL);
    scene_reset(s);

    // Native (1.3.4): Room after Screen and Controls after 3D; the other tabs keep their goldens' names
    static const char* const TABS[COG_TAB_COUNT] = { "04-cog-screen", "04b-cog-room", "05-cog-picture", "06-cog-3d",
                                                     "07-cog-controls", "07b-cog-accessibility", "08-cog-about" };
    for (int tab = 0; tab < COG_TAB_COUNT; tab++) {
        scene_reset(s);
        c->cogOpen = 1;
        c->cogTab = tab;
        c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
        if (tab == COG_TAB_CONTROLS) {
            c->cogHoverSlider = COG_CONTROLS_ROW_RAY;
            c->cogHoverCell = 1;
        }
        else if (tab == COG_TAB_ROOM) {
            c->cogHoverSlider = COG_ROOM_ROW_GLOW;
            c->cogHoverCell = 1;
        }
        else if (tab == COG_TAB_SCREEN) {
            c->cogHoverSlider = COG_SLIDER_SIZE;
            c->cogHoverStep = 1;
        }
        else if (tab == COG_TAB_PICTURE) {
            c->cogHoverSlider = PICTURE_CONTRAST;
        }
        else if (tab == COG_TAB_ACCESS) {
            // the head pointing with a dwell (as config.ini holds it), the Head cell under the ray
            s->settings.pointer_source = POINTER_SOURCE_HEAD;
            s->settings.head_dwell_ms = 900;
            c->cogHoverSlider = COG_ACCESS_ROW_POINTER;
            c->cogHoverCell = 1;
        }
        scene_ray_to(s, hand(), panelPoint(c->cogPose, c->cogW, c->cogH, 0.7f, 0.55f));
        shot(s, TABS[tab], NULL);
        s->settings.pointer_source = POINTER_SOURCE_CONTROLLER;
        s->settings.head_dwell_ms = 0;
    }
    // Native (1.4.0): the Picture tab where the session gave every CPU: no Use all CPU cores row
    scene_reset(s);
    c->cogOpen = 1;
    c->cogTab = COG_TAB_PICTURE;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    c->cpuAllAlready = 1;
    scene_ray_to(s, hand(), panelPoint(c->cogPose, c->cogW, c->cogH, 0.7f, 0.55f));
    shot(s, "05b-cog-picture-all-cpus", NULL);
    c->cpuAllAlready = 0;
    // Native (lane hdr10): the Picture tab with HDR on: 10-bit video greyed On, HDR's three tracks live
    scene_reset(s);
    c->cogOpen = 1;
    c->cogTab = COG_TAB_PICTURE;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    s->settings.hdr = 1;
    s->settings.hdr_white = 200;
    c->hdrOn = 1;
    c->hdrWhite = 200;
    scene_ray_to(s, hand(), panelPoint(c->cogPose, c->cogW, c->cogH, 0.7f, 0.55f));
    shot(s, "05c-cog-picture-hdr", NULL);
    s->settings.hdr = 0;
    s->settings.hdr_white = 0;
    c->hdrOn = 0;
    c->hdrWhite = 0;

    // Native (lane eye-calibration): the Accessibility tab with eye gaze reaching the app and a
    // calibration stored (the Eye calibration row's Start, Reset and result), then a run up: its label in
    // the middle of the picture and its fourth dot
    scene_reset(s);
    c->cogOpen = 1;
    c->cogTab = COG_TAB_ACCESS;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    c->gazeOffered = c->eyeGaze = c->gazeBound = c->gazeSeen = 1;
    xrEyeCalFromSettings(c, "1 a 1.200 0.300 -0.100 -0.800 0.000 0.200 0.94 2.61 1.70 4.90");
    c->cogHoverSlider = COG_ACCESS_ROW_EYECAL;
    c->cogHoverCell = COG_ACCESS_EYECAL_START;
    scene_ray_to(s, hand(), panelPoint(c->cogPose, c->cogW, c->cogH, 0.55f, cogRowV(COG_TAB_ACCESS, COG_ACCESS_ROW_EYECAL)));
    shot(s, "07c-cog-accessibility-eyes", NULL);
    xrEyeCalStart(c);
    c->eyeCalRun.step = 3;
    c->eyeCalRun.phase = EYECAL_PHASE_COLLECT;
    c->eyeCalRun.phaseNs = nowNs();
    shot(s, "07d-eye-calibration", NULL);
    xrEyeCalCancel(c, "the snapshot");
    xrEyeCalFromSettings(c, "");
    c->gazeOffered = c->eyeGaze = c->gazeBound = c->gazeSeen = 0;

    // Native (lane wave3-hud): the clock strip over the cog with the headset's battery (charging) and the
    // slow connection badge
    scene_reset(s);
    c->cogOpen = 1;
    c->cogTab = COG_TAB_PICTURE;
    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
    c->batteryPresent = 1;
    c->batteryPercent = 87;
    c->batteryCharging = 1;
    c->slowConn = 1;
    shot(s, "08b-cog-clock-battery", NULL);
    c->batteryPresent = 0;
    c->batteryCharging = 0;
    c->slowConn = 0;

    scene_reset(s);
    c->kbOpen = 1;
    c->kbState = KB_STATE_LOWER;
    c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
    c->kbHoverKey = 12;
    const float* r = &c->kbKeyRects[12 * 4];
    scene_ray_to(s, hand(), panelPoint(c->kbPose, c->kbW, c->kbH, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f));
    shot(s, "09-keyboard", NULL);
    c->kbState = KB_STATE_FN;
    c->kbMods = KB_MOD_CTRL;
    shot(s, "10-keyboard-fn", NULL);
    c->kbMods = 0;

    // Native (owner's request): the keyboard's move bar, lit under the ray,
    // and the keyboard carried off by it and laid at an angle
    c->kbState = KB_STATE_LOWER;
    c->kbHoverKey = -1;
    c->headPos = (XrVector3f){ 0, 0, 0 };
    {
        float bw, bh, drop;
        kbBarGeometry(c, &bw, &bh, &drop);
        Vec3 pill = panelPoint(c->kbPose, c->kbW, c->kbH, 0.5f, 0.5f + drop / c->kbH);
        scene_ray_to(s, hand(), pill);
        c->hoverKind = HOVER_KBBAR;
        shot(s, "10b-keyboard-bar", NULL);

        // Taken by the pill, brought up and in toward the viewer on a wrist
        // tipped back, the left a little
        Vec3 d = vecNorm(vecSub(pill, hand()));
        Vec3 z = { -d.x, -d.y, -d.z };
        Vec3 up = { 0, 1, 0 };
        Vec3 x = vecNorm(vecCross(up, z));
        Vec3 y = vecCross(z, x);
        XrPosef aim = { quatFromBasis(x, y, z), { hand().x, hand().y, hand().z } };
        xrGrabStepAt(c, aim, 1, 0, 0.0f);
        Vec3 xAxis = { 1, 0, 0 }, yAxis = { 0, 1, 0 };
        aim.orientation = quatNorm(quatMul(axisAngleQuat(yAxis, 0.25f),
                                           quatMul(axisAngleQuat(xAxis, 0.9f), aim.orientation)));
        aim.position.x -= 0.15f;
        aim.position.y += 0.10f;
        xrGrabStepAt(c, aim, 1, 0, 0.0f);
        for (int i = 0; i < 30; i++) xrGrabStepAt(c, aim, 1, 0, 0.6f);
        printf("moved keyboard at %.2f %.2f %.2f\n", c->kbPose.position.x, c->kbPose.position.y, c->kbPose.position.z);
        scene_ray_to(s, hand(), panelPoint(c->kbPose, c->kbW, c->kbH, 0.5f, 0.5f + drop / c->kbH));
        c->hoverKind = HOVER_KBBAR;
        shot(s, "10c-keyboard-moved", NULL);
        xrGrabStepAt(c, aim, 0, 0, 0.0f);
        c->hoverKind = HOVER_NONE;
        c->kbMoved = 0;
        kbPlace(c);
    }

    scene_reset(s);
    c->exitConfirmOpen = 1;
    c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
    c->exitHoverZone = EXIT_ZONE_EXIT;
    scene_ray_to(s, hand(), panelPoint(c->exitPose, c->exitW, c->exitH, 0.3f, 0.75f));
    shot(s, "11-exit-stream", NULL);
    // Native (lane flatvr-140): a run that can show the flat window: four buttons, Switch to Flat hovered
    scene_reset(s);
    c->flatAvailable = 1;
    c->exitConfirmOpen = 1;
    c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
    c->exitHoverZone = EXIT_ZONE_FLAT;
    scene_ray_to(s, hand(), panelPoint(c->exitPose, c->exitW, c->exitH, 0.26f, 0.80f));
    shot(s, "11b-exit-stream-flat", NULL);
    c->flatAvailable = 0;
    // Native (lane input-170): the 3D button's menu, the depth model in force and Side by side under the ray
    scene_reset(s);
    int readyWas = c->stereoButtonReady;
    c->stereoButtonReady = 1;
    int stereoWas = c->stereoLive, sourceWas = c->stereoSource;
    c->stereoLive = 1;
    c->stereoSource = STEREO_SOURCE_DEPTH;
    c->stereoPickOpen = 1;
    c->stereoPickRow = STEREO_SOURCE_SBS;
    c->stereoPickPose = stereoPickPose(c, &c->stereoPickW, &c->stereoPickH);
    scene_ray_to(s, hand(), panelPoint(c->stereoPickPose, c->stereoPickW, c->stereoPickH, 0.75f, 0.375f));
    shot(s, "11c-3d-menu", NULL);
    c->stereoLive = stereoWas;
    c->stereoSource = sourceWas;
    c->stereoButtonReady = readyWas;

    scene_reset(s);
    c->pickerOpen = 1;
    c->pickerHover = 0;
    float pw, ph;
    XrPosef pp = pickerPose(c, &pw, &ph);
    scene_ray_to(s, hand(), panelPoint(pp, pw, ph, 0.1f, 0.5f));
    shot(s, "12-picker", NULL);

    scene_reset(s);
    c->overlayVisible = 1;
    // Native (owner's request): the lines as the session writes them, the
    // app's clauses wider than the window was; every one wraps inside it
    static const char LONG_STATS[] =
        "Display 90 Hz, 89 fps\nVideo 2560x1440, 60 fps\nDecoded 123456, dropped 12, decode 3.1 ms\n"
        "Bitrate 98000 kbps, units 654321, IDR requests 2, RTT 4 ms, pending 1\n"
        "HW decode 3.1 ms (last 3.2), frames 123456, skipped 12, errors 0\n"
        "Audio: 2ch, 40 ms buffered, 2 underruns, 0 lost\n"
        "network 54 Mb/s, host encode 4.2 ms, network 1.1 ms, decode 3.1 ms, present 2.0 ms, total 10.4 ms (worst 15.8)\n"
        "Depth 14.9/s (target 15), ZipDepth 512x288\nDepth inference 41.3 ms, age 88 ms, skipped 1234";
    shot(s, "13-stats", LONG_STATS);
    // and carried off by a grip: brought toward the viewer, to the right, turned
    {
        c->headPos = (XrVector3f){ 0, 0, 0 };
        statsPlace(c);
        Vec3 mid = panelPoint(c->statsPose, c->statsW, c->statsH, 0.5f, 0.5f);
        Vec3 d = vecNorm(vecSub(mid, hand()));
        Vec3 z = { -d.x, -d.y, -d.z };
        Vec3 up = { 0, 1, 0 };
        Vec3 x = vecNorm(vecCross(up, z));
        Vec3 y = vecCross(z, x);
        XrPosef aim = { quatFromBasis(x, y, z), { hand().x, hand().y, hand().z } };
        xrGrabStepAt(c, aim, 0, 1, 0.0f);
        Vec3 yAxis = { 0, 1, 0 };
        aim.orientation = quatNorm(quatMul(axisAngleQuat(yAxis, -0.5f), aim.orientation));
        aim.position.x += 0.9f;
        aim.position.y -= 0.35f;
        xrGrabStepAt(c, aim, 0, 1, 0.0f);
        for (int i = 0; i < 30; i++) xrGrabStepAt(c, aim, 0, 1, -0.5f);
        scene_ray_to(s, hand(), c->statsPose.position.x != 0.0f ? panelPoint(c->statsPose, c->statsW, c->statsH, 0.5f, 0.5f) : mid);
        shot(s, "13b-stats-moved", LONG_STATS);
        xrGrabStepAt(c, aim, 0, 0, 0.0f);
        c->statsMoved = 0;
    }
    // Native (lane wave3-hud): the HUD and Lite styles, as the session writes them from the stream's figures
    {
        MlxrHudFigures f;
        memset(&f, 0, sizeof(f));
        f.valid = 1;
        f.mbps = 54.2;
        f.hostMs = 4.2;
        f.recvMs = 1.1;
        f.queueMs = 0.4;
        f.decodeMs = 3.1;
        f.rttMs = 4.0;
        f.latencyMs = f.hostMs + f.rttMs * 0.5 + f.recvMs + f.queueMs + f.decodeMs;
        f.lossPct = 0.2;
        f.fps = 89.0;
        MlxrCompositorMetrics m;
        memset(&m, 0, sizeof(m));
        mlxr_metric_set(&m, "compositor/cpu_frametime", 1.4f);
        mlxr_metric_set(&m, "compositor/gpu_frametime", 3.2f);
        mlxr_metric_set(&m, "compositor/dropped_frame_count", 0.0f);
        char text[512];
        mlxr_hud_panel(&f, 0, &m, 90.0, text, sizeof(text));
        shot(s, "13c-stats-hud", text);
        mlxr_hud_lite(&f, 0, text, sizeof(text));
        shot(s, "13d-stats-lite", text);
        // Native (lane beam-streak): a host that sends no timing and no frame the decoder timed: n/a
        f.hostUnknown = 1;
        f.decodeUnknown = 1;
        f.hostMs = 0.0;
        f.decodeMs = 0.0;
        f.latencyMs = f.rttMs * 0.5 + f.recvMs + f.queueMs;
        mlxr_hud_panel(&f, 0, &m, 90.0, text, sizeof(text));
        shot(s, "13e-stats-hud-untimed", text);
    }
    // Native (lane stats-view): the graphs, in the corner and on the wrist
    c->statsStyle = STATS_STYLE_GRAPHS;
    scene_fake_load(c, 144);
    shot(s, "13f-stats-graphs", "");
    c->statsPosition = STATS_POS_LEFT;
    statsWristReset(&c->statsWrist[HAND_LEFT]);
    c->statsWrist[HAND_LEFT].shown = c->statsWrist[HAND_LEFT].nearly = 1;
    c->statsWrist[HAND_LEFT].pose.position = (XrVector3f){ -0.05f, -0.1f, -0.42f };
    shot(s, "13g-stats-wrist", "");
    c->statsPosition = STATS_POS_FRONT;
    c->statsStyle = STATS_STYLE_FULL;
    c->overlayVisible = 0;

    scene_reset(s);
    noticePush(&c->notices, TOAST_HEAD_AIM_ON, 0);
    Notice up;
    if (noticeAdvance(&c->notices, nowNs(), 0, &up)) {
        xrPanelsToast(c, up.kind, up.arg);
    }
    shot(s, "14-toast", NULL);
    noticeInit(&c->notices);
    c->toastFade.level = 0.0f;

    scene_reset(s);
    c->hoverKind = HOVER_CORNER;
    c->hoverCorner = 3;
    shot(s, "15-corner", NULL);

    // Native (lane radial-dwell): the head pointer's dwell on the picture at its largest dot (300 %):
    // the circle a quarter, half and three quarters of the way, then the radial menu with the right
    // click's segment lit, the dot moved right of where the dwell started. The head is at the origin
    // and the dot on the picture a little left and below its middle.
    {
        static const char* const RING[3] = { "31-dwell-ring-25", "31b-dwell-ring-50", "31c-dwell-ring-75" };
        static const float AT[3] = { 0.25f, 0.5f, 0.75f };
        scene_reset(s);
        xrSetPointerSource(c, POINTER_SOURCE_HEAD, 900);
        c->assistDotSize = ACCESS_DOT_MAX;
        c->dotOn = 1;
        c->hoverKind = HOVER_SCREEN;
        Vec3 at = { c->screenPose.position.x - 0.3f, c->screenPose.position.y - 0.15f, c->screenPose.position.z };
        for (int i = 0; i < 3; i++) {
            scene_ray_to(s, at, at);
            c->dwellFraction = AT[i];
            shot(s, RING[i], NULL);
        }
        float away = sqrtf(vecDot(at, at));
        Vec3 dot = { at.x + away * tanf(3.6f * 0.0174532925f), at.y, at.z };
        scene_ray_to(s, dot, dot);
        c->dwellFraction = -1.0f;
        c->dwellAnchorValid = 1;
        c->dwellAnchorAt = (XrVector3f){ at.x, at.y, at.z };
        memset(&c->radialView, 0, sizeof(c->radialView));
        c->radialView.fraction = -1.0f;
        c->radialView.open = 1;
        c->radialView.menu = 1.0f;
        c->radialView.sector = RADIAL_RIGHT;
        c->radialView.hold = 0.6f;
        shot(s, "32-dwell-radial-menu", NULL);
        xrSetPointerSource(c, POINTER_SOURCE_CONTROLLER, 0);
        c->dwellAnchorValid = 0;
        c->assistDotSize = ACCESS_DOT_DEFAULT;
        c->hoverKind = HOVER_NONE;
    }

    // The launcher: the lists in the picture's place
    scene_reset(s);
    c->videoShown = 0;
    c->streaming = 0; // the lists are what is shown when no stream is up (and the splash waits on one)
    const char* pcNames[3] = { "gaming-pc", "Living room PC", "Office laptop" };
    for (int i = 0; i < 3; i++) {
        memset(&s->pcs[i], 0, sizeof(s->pcs[i]));
        snprintf(s->pcs[i].name, sizeof(s->pcs[i].name), "%s", pcNames[i]);
        s->pcs[i].state = i == 0 ? UI_PC_ONLINE : (i == 1 ? UI_PC_OFFLINE : UI_PC_REFRESHING);
        s->pcs[i].paired = i != 2;
        s->pcs[i].game_running = i == 0;
    }
    s->launcher.mode = LAUNCHER_PCS;
    s->launcher.pcs = s->pcs;
    s->launcher.pcCount = 3;
    scene_frame(s, NULL); // the list's hits, for the ray to land on
    shot(s, "16-launcher-pcs", NULL);
    const char* appNames[7] = { "Desktop", "Steam Big Picture", "Cyberpunk 2077", "Half-Life: Alyx",
                                "Elden Ring", "Portal 2", "Notepad" };
    for (int i = 0; i < 7; i++) {
        memset(&s->apps[i], 0, sizeof(s->apps[i]));
        snprintf(s->apps[i].name, sizeof(s->apps[i].name), "%s", appNames[i]);
        s->apps[i].running = i == 0;
    }
    s->launcher.mode = LAUNCHER_APPS;
    s->launcher.apps = s->apps;
    s->launcher.appCount = 7;
    s->launcher.pcName = "gaming-pc";
    shot(s, "17-launcher-apps", NULL);
    c->exitConfirmOpen = 1;
    c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
    shot(s, "18-exit-launcher", NULL);

    // Native (PLAN 4b.1): the Host sheet with two macros and a cell lit, then
    // asking before it sends Alt+F4
    scene_reset(s);
    xrMacrosParse(&c->macros, "[macros]\nMute all = key:ctrl+alt+m\nSnip = win+shift+s\n");
    c->hostOpen = 1;
    c->hostReady = 1;
    c->hostConfirm = -1;
    c->hostPose = hostSheetPose(c, &c->hostW, &c->hostH);
    c->hostHoverZone = 7;
    shot(s, "19-host", NULL);
    c->hostConfirm = 10;
    c->hostHoverZone = XR_HOST_ZONE_CONFIRM_SEND;
    shot(s, "20-host-confirm", NULL);
    // Native (lane wave4-apollo): the PC page on an Apollo host with three commands, asking before one
    // runs, and on a host that is not Apollo
    c->hostConfirm = -1;
    c->hostPage = XR_HOST_PAGE_PC;
    c->hostInfo.apollo = 1;
    c->hostInfo.clipRead = c->hostInfo.clipSet = 1;
    c->hostInfo.cmdCount = 3;
    snprintf(c->hostInfo.cmd[0], XR_HOST_CMD_NAME, "Bubbles");
    snprintf(c->hostInfo.cmd[1], XR_HOST_CMD_NAME, "Sleep PC");
    snprintf(c->hostInfo.cmd[2], XR_HOST_CMD_NAME, "Lock PC");
    c->hostHoverZone = XR_HOST_PC_CMD_FIRST + 1;
    shot(s, "23-host-pc", NULL);
    c->hostConfirm = XR_HOST_PC_CMD_FIRST + 1;
    c->hostHoverZone = XR_HOST_ZONE_CONFIRM_SEND;
    shot(s, "24-host-pc-confirm", NULL);
    c->hostConfirm = -1;
    memset(&c->hostInfo, 0, sizeof(c->hostInfo));
    c->hostInfo.cmdWhy = XR_HOSTINFO_NOT_APOLLO;
    c->hostHoverZone = XR_HOST_ZONE_NONE;
    shot(s, "25-host-pc-sunshine", NULL);
    c->hostOpen = 0;
    c->hostPage = XR_HOST_PAGE_MAIN;
    c->hostConfirm = -1;
    c->hostHoverZone = XR_HOST_ZONE_NONE;
    memset(&c->hostInfo, 0, sizeof(c->hostInfo));
    xrMacrosClear(&c->macros);

    // Native (PLAN 3.11, 4b.1): the Full keyboard with its media row, waiting
    // for a combo with Ctrl and Alt lit
    scene_reset(s);
    c->kbOpen = 1;
    xrKeyboardSetLayout(c, NULL, KB_LAYOUT_FULL);
    c->kbState = KB_STATE_LOWER;
    c->kbMods = 0;
    kbPlace(c);
    xrHostChordStart(&c->hostChord);
    c->hostChord.mods = KBF_LCTRL | KBF_LALT;
    shot(s, "21-keyboard-full-chord", NULL);
    xrHostChordStop(&c->hostChord);
    xrKeyboardSetLayout(c, NULL, KB_LAYOUT_COMPACT);

    // Native (lane wave4-apollo): "Send text to PC" has the keyboard, and has been typed a line
    scene_reset(s);
    c->kbOpen = 1;
    c->kbState = KB_STATE_LOWER;
    c->kbMods = 0;
    xrHostComposeStart(&c->hostCompose);
    for (const char* t = "Meet at the usual place at noon"; *t; t++) xrHostComposeKey(&c->hostCompose, *t);
    xrKeyboardSync(c, NULL);
    kbPlace(c);
    shot(s, "26-keyboard-compose", NULL);
    xrHostComposeStop(&c->hostCompose);
    xrKeyboardSync(c, NULL);

    // Native (PLAN 4b.13): the Compact keyboard with Ctrl held down to lock
    scene_reset(s);
    c->kbOpen = 1;
    c->kbState = KB_STATE_FN;
    c->kbMods = KB_MOD_CTRL;
    c->kbSticky.locked = KB_MOD_CTRL;
    kbPlace(c);
    shot(s, "22-keyboard-locked", NULL);
    c->kbSticky.locked = 0;
    c->kbMods = 0;

    // Native (PLAN 3.9): the first-run controls card over the middle of the picture
    scene_reset(s);
    c->firstRunUp = 1;
    shot(s, "27-firstrun", NULL);
    c->firstRunUp = 0;

    // Native (PLAN 2b.6): the pad card, held in the lap. The snapshot's eye is at the origin looking
    // straight ahead, so the head is put 0.38 m up (the card is 0.45 m under the head and 0.35 m ahead)
    // to bring the lap into the picture. Idle, then with an A press, a bumper, a trigger, a stick and
    // the gyro lit, then a PlayStation pad with a finger on its touchpad.
    scene_reset(s);
    c->headPoseValid = 1;
    c->headPose.orientation = (XrQuaternionf){ 0, 0, 0, 1 };
    c->headPose.position = (XrVector3f){ 0, 0.38f, 0 };
    c->padCardUp = 1;
    memset(&c->padLive, 0, sizeof(c->padLive));
    c->padLive.present = 1;
    c->padLive.style = PADSTYLE_XBOX;
    shot(s, "28-padcard-idle", NULL);
    c->padLive.buttons = PAD_A | PAD_RB | PAD_UP;
    c->padLive.lt = 180;
    c->padLive.lx = -22000;
    c->padLive.ly = 12000;
    c->padLive.gyro = 1;
    shot(s, "29-padcard-lit", NULL);
    c->padLive.style = PADSTYLE_PLAYSTATION;
    c->padLive.buttons = PAD_B | PAD_LB;
    c->padLive.touching = 1;
    c->padLive.touchX = 0.7f;
    c->padLive.touchY = 0.4f;
    shot(s, "30-padcard-playstation", NULL);
    c->padCardUp = 0;
    c->headPoseValid = 0;
    memset(&c->padLive, 0, sizeof(c->padLive));

    // Native (PLAN 6.3): a stream is starting and no frame has come yet, so the logo and its line
    // hang in front of the eyes
    scene_reset(s);
    xrSetStreamIdentity("Desk PC", "Desktop");
    memset(&c->splashUi, 0, sizeof(c->splashUi)); // the pictures before were the same stream's: this is a new one
    c->streaming = 1;
    c->videoShown = 0;
    shot(s, "23-splash", NULL);
    c->videoShown = 1;

    scene_free(s);
    if (g_over) {
        fprintf(stderr, "a state goes over 16 layers\n");
        return 1;
    }
    return 0;
}
