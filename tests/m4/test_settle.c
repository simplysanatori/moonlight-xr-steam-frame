// Moonlight XR Native, tests/m4: the long line through an icon (lane hover-line). The real layer lists
// (xrBuildLayers, xrSettleLayers) go through a model of SteamVR's overlays (overlay_model.h) while the ray
// goes over the picture, off it, onto each of the bar's buttons, over the keyboard and the room grid, and
// the panels open and shut. With MLXR_QUAD_SETTLE=0 the model draws the line; with it on, never; with 2 only
// where the beam's own length jumps. Counts what the settle costs: the frames the beam, the dot and the
// rest go in small. GPLv3.
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "overlay_model.h"
#include "xr_host.h"

static const Vec3 HAND = { 0.25f, -0.35f, -0.3f };
#define FREE_M 4.0f

static Scene* s;
static XrCtx* c;
static OverlayModel model;
static Vec3 at = { 0.0f, 0.0f, -2.5f };
static const char* when = "";
static int openSet;   // the panels open, for the names

static Vec3 onPlane(XrPosef pose, float w, float h, float u, float v) {
    Vec3 off = quatRotate(pose.orientation, (Vec3){ (u - 0.5f) * w, (0.5f - v) * h, 0.0f });
    return (Vec3){ pose.position.x + off.x, pose.position.y + off.y, pose.position.z + off.z };
}

static void frame(void) {
    scene_frame(s, NULL);
    omFrame(&model, &s->asked, &s->out, when);
    CHECK(s->out.count <= 16 && s->out.count <= (uint32_t)c->maxLayerCount);
}

// The ray goes to a point in so many frames, what it is over changing half way, and stays for the rest
static void ray(int hover, Vec3 to, int travel, int frames) {
    Vec3 from = at;
    int was = c->hoverKind;
    for (int i = 0; i < frames; i++) {
        float u = travel > 0 && i + 1 < travel ? (float)(i + 1) / (float)travel : 1.0f;
        at = (Vec3){ from.x + (to.x - from.x) * u, from.y + (to.y - from.y) * u, from.z + (to.z - from.z) * u };
        c->hoverKind = u >= 0.5f ? hover : was;
        Vec3 end = at;
        if (c->hoverKind == HOVER_NONE) {
            Vec3 d = vecNorm(vecSub(at, HAND));
            end = (Vec3){ HAND.x + d.x * FREE_M, HAND.y + d.y * FREE_M, HAND.z + d.z * FREE_M };
        }
        scene_ray_to(s, HAND, end);
        c->beamFree = c->hoverKind == HOVER_NONE;
        c->envButtonHot = c->hoverKind == HOVER_ENVBUTTON;
        c->cogButtonHot = c->hoverKind == HOVER_COGBUTTON;
        c->kbButtonHot = c->hoverKind == HOVER_KBBUTTON;
        c->exitButtonHot = c->hoverKind == HOVER_EXITBUTTON;
        frame();
    }
}

typedef struct { int hover, slot; const char* name; } Icon;
static const Icon ICONS[] = {
    { HOVER_ENVBUTTON, BAR_SLOT_ENV, "room" }, { HOVER_COGBUTTON, BAR_SLOT_COG, "cog" },
    { HOVER_KBBUTTON, BAR_SLOT_KB, "keyboard" }, { HOVER_EXITBUTTON, BAR_SLOT_EXIT, "exit" },
    { HOVER_PADBUTTON, BAR_SLOT_PAD, "gamepad" }, { HOVER_RAYBUTTON, BAR_SLOT_RAY, "ray" },
    { HOVER_HOSTBUTTON, BAR_SLOT_HOST, "host" },
};
#define ICON_COUNT ((int)(sizeof(ICONS) / sizeof(ICONS[0])))

static Vec3 iconPoint(int slot) {
    BarFrame f = barFrame(c);
    Vec3 local;
    float side;
    barSlotPlacement(slot, f.width, f.height, &local, &side);
    Vec3 off = quatRotate(f.pose.orientation, local);
    return (Vec3){ f.pose.position.x + off.x, f.pose.position.y + off.y, f.pose.position.z + off.z };
}

static Vec3 picturePoint(float u, float v) {
    return onPlane(c->screenPose, c->screenWidth, c->screenWidth * 9.0f / 16.0f, u, v);
}

static void still(int frames) {
    ray(c->hoverKind, at, 0, frames);
}

// A panel up or down, in one frame as the app does it (its fades are cuts)
enum { P_COG, P_PICKER, P_EXIT, P_KOFI, P_HOST, P_HINT, P_REPORT, P_KB, P_COUNT };
static const char* const P_NAMES[P_COUNT] = { "settings", "room grid", "exit prompt", "ko-fi", "host sheet", "hint",
                                              "report", "keyboard" };
static void panel(int which, int open) {
    if (open) {
        switch (which) {
        case P_COG: c->cogTab = COG_TAB_ACCESS; c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH); break;
        case P_EXIT: c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH); break;
        case P_KOFI: c->kofiPose = kofiSheetPose(c, &c->kofiW, &c->kofiH); break;
        case P_HOST: c->hostReady = 1; c->hostPose = hostSheetPose(c, &c->hostW, &c->hostH); break;
        case P_HINT: c->hintPose = handHintPose(c, &c->hintW, &c->hintH); break;
        case P_REPORT: c->reportReady = 1; c->reportPose = reportSheetPose(c, &c->reportW, &c->reportH); break;
        case P_KB: c->kbMoved = 0; break;
        default: break;
        }
    }
    int* flags[P_COUNT] = { &c->cogOpen, &c->pickerOpen, &c->exitConfirmOpen, &c->kofiOpen, &c->hostOpen, &c->hintOpen,
                            &c->reportOpen, &c->kbOpen };
    *flags[which] = open;
    if (which == P_KB && open) kbPlace(c);
    openSet = open ? openSet | 1 << which : openSet & ~(1 << which);
}

static int settleOnInTest(void) {
    const char* v = getenv("MLXR_QUAD_SETTLE");
    return v == NULL || v[0] != '0';
}

static int beamHeld(void) { return model.smallFrames[ATLAS_BEAM] + model.partFrames; }
static int dotHeld(void) { return model.smallFrames[ATLAS_DOT]; }

// Pointing at the picture and along the bar, 60 frames across: the beam and the dot are never touched
static void pointing(void) {
    int beam = beamHeld(), dot = dotHeld();
    when = "over the picture";
    for (int k = 0; k < 6; k++) {
        ray(HOVER_SCREEN, picturePoint(k & 1 ? 0.97f : 0.03f, 0.1f + 0.15f * (float)k), k < 3 ? 60 : 14, 70);
    }
    when = "picture -> bar -> buttons";
    for (int k = 0; k < ICON_COUNT; k++) {
        ray(HOVER_BAR, iconPoint(ICONS[k].slot), 12, 16);
        ray(ICONS[k].hover, iconPoint(ICONS[k].slot), 0, 12);
        if (k % 3 == 2) ray(HOVER_SCREEN, picturePoint(0.5f, 0.8f), 12, 20);
    }
    when = "corners and halo";
    for (int k = 0; k < 4; k++) {
        c->hoverCorner = k;
        ray(HOVER_CORNER, picturePoint(k & 1 ? 1.02f : -0.02f, k & 2 ? 1.02f : -0.02f), 20, 24);
        ray(HOVER_HALO, picturePoint(k & 1 ? 1.05f : -0.05f, 0.5f), 10, 14);
        ray(k & 1 ? HOVER_COGBUTTON : HOVER_BAR, iconPoint(BAR_SLOT_COG), 20, 24);
        ray(HOVER_SCREEN, picturePoint(0.5f, 0.5f), 20, 24);
    }
    if (settleOnInTest()) {
        CHECK(beamHeld() == beam && dotHeld() == dot);
    }
}

// The ray off everything, 4 m long, and back onto a button, the picture or the halo, at three speeds
static void offAndOn(void) {
    static const int TRAVEL[] = { 2, 8, 30 };
    for (int t = 0; t < 3; t++) {
        for (int k = 0; k < ICON_COUNT; k++) {
            when = "off everything <-> a button";
            Vec3 below = iconPoint(ICONS[k].slot);
            below.y -= 0.4f;
            ray(HOVER_NONE, below, TRAVEL[t], TRAVEL[t] + 12);
            ray(ICONS[k].hover, iconPoint(ICONS[k].slot), TRAVEL[t], TRAVEL[t] + 12);
        }
        when = "off everything <-> the picture";
        ray(HOVER_NONE, (Vec3){ 2.4f, 0.2f, -2.5f }, TRAVEL[t], TRAVEL[t] + 12);
        ray(HOVER_HALO, picturePoint(1.05f, 0.5f), TRAVEL[t], TRAVEL[t] + 4);
        ray(HOVER_SCREEN, picturePoint(0.6f, 0.5f), TRAVEL[t], TRAVEL[t] + 12);
        // no pointer at all, then one again
        when = "the pointer hidden and back";
        c->beamVisible = 0;
        c->hoverKind = HOVER_NONE;
        for (int i = 0; i < 1 + 4 * t; i++) frame();
        ray(HOVER_SCREEN, picturePoint(0.2f, 0.2f), 0, 8);
    }
}

// Every panel: opened from the bar, the ray over it, shut, and the ray on the bar again after 0 to 12 frames,
// when the places the panel's beam and dot had are the bar's buttons
static void panels(void) {
    static const int GAP[] = { 0, 1, 2, 3, 12 };
    static char names[P_COUNT][2][48];
    static const int HOVERS[P_COUNT] = { HOVER_COGPANEL, HOVER_PICKER, HOVER_EXITPROMPT, HOVER_NONE, HOVER_NONE, HOVER_NONE,
                                         HOVER_NONE, HOVER_KBPANEL };
    for (int p = 0; p < P_COUNT; p++) {
        snprintf(names[p][0], sizeof(names[p][0]), "%s opens", P_NAMES[p]);
        snprintf(names[p][1], sizeof(names[p][1]), "bar after %s", P_NAMES[p]);
        for (size_t g = 0; g < sizeof(GAP) / sizeof(GAP[0]); g++) {
            ray(HOVER_COGBUTTON, iconPoint(BAR_SLOT_COG), 6, 14);
            when = names[p][0];
            panel(p, 1);
            still(10);
            int over = HOVERS[p] != HOVER_NONE ? HOVERS[p] : HOVER_COGPANEL;
            Vec3 mid = p == P_KB ? onPlane(c->kbPose, c->kbW, c->kbH, 0.4f, 0.5f) : picturePoint(0.45f, 0.55f);
            ray(over, mid, 10, 20);
            c->pickerHover = p == P_PICKER ? 1 : -1;
            still(5);
            c->pickerHover = -1;
            panel(p, 0);
            when = names[p][1];
            if (GAP[g] > 0) {
                ray(HOVER_SCREEN, mid, 0, GAP[g]);
            }
            ray(ICONS[g].hover, iconPoint(ICONS[g].slot), GAP[g] > 0 ? 2 : 0, 14);
        }
    }
}

static void keyboard(void) {
    when = "over the keyboard";
    ray(HOVER_SCREEN, picturePoint(0.5f, 0.5f), 6, 14);
    panel(P_KB, 1);
    still(8);
    int beam = beamHeld(), dot = dotHeld();
    for (int row = 0; row < 5; row++) {
        for (int k = 0; k < c->kbKeyCount; k++) {
            const float* r = &c->kbKeyRects[k * 4];
            if ((r[1] + r[3]) * 0.5f * 5.0f < (float)row || (r[1] + r[3]) * 0.5f * 5.0f >= (float)(row + 1)) continue;
            Vec3 key = onPlane(c->kbPose, c->kbW, c->kbH, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f);
            Vec3 gap = onPlane(c->kbPose, c->kbW, c->kbH, r[2] + 0.004f, (r[1] + r[3]) * 0.5f);
            c->kbHoverKey = k;
            ray(HOVER_KBPANEL, key, 5, 6);
            c->kbHoverKey = -1;
            ray(HOVER_KBPANEL, gap, 2, k % 3);
        }
    }
    float w, h, drop;
    kbBarGeometry(c, &w, &h, &drop);
    ray(HOVER_KBBAR, onPlane(c->kbPose, c->kbW, c->kbH, 0.5f, 0.5f + drop / c->kbH), 10, 14);
    if (settleOnInTest()) {
        CHECK(beamHeld() == beam && dotHeld() == dot);
    }
    when = "keyboard <-> picture and off";
    for (int k = 0; k < 4; k++) {
        ray(HOVER_SCREEN, picturePoint(0.3f, 0.1f), 6, 14);
        c->kbHoverKey = 20;
        ray(HOVER_KBPANEL, onPlane(c->kbPose, c->kbW, c->kbH, 0.4f, 0.4f), 6, 14);
        c->kbHoverKey = -1;
        ray(HOVER_NONE, (Vec3){ 2.0f, -1.6f, -1.5f }, 6, 14);
        ray(HOVER_KBPANEL, onPlane(c->kbPose, c->kbW, c->kbH, 0.9f, 0.6f), 6, 14);
    }
    panel(P_KB, 0);
    still(8);
}

static void rooms(void) {
    when = "over the room grid";
    ray(HOVER_SCREEN, picturePoint(0.5f, 0.5f), 6, 14);
    panel(P_PICKER, 1);
    c->pickerChoice = 2;
    still(8);
    for (int cell = 0; cell < 4; cell++) {
        c->pickerHover = cell;
        ray(HOVER_PICKER, picturePoint(0.2f + 0.2f * (float)cell, 0.4f), 5, 10);
        c->pickerHover = -1;
        still(1 + cell);
    }
    panel(P_PICKER, 0);
    still(8);
}

// The stats, the toast, the launcher's list and the head lock, with the ray on the bar and off it
static void theRest(void) {
    for (int k = 0; k < 4; k++) {
        when = "stats on and off";
        c->overlayVisible = !(k & 1);
        ray(k & 2 ? HOVER_EXITBUTTON : HOVER_SCREEN, k & 2 ? iconPoint(BAR_SLOT_EXIT) : picturePoint(0.5f, 0.5f), 4, 12);
    }
    c->overlayVisible = 0;
    still(8);
    when = "a toast";
    int toast = model.smallFrames[UI_PANEL_TOAST];
    noticePush(&c->notices, TOAST_3D_ON, 0);
    Notice up;
    if (noticeAdvance(&c->notices, nowNs(), 0, &up)) xrPanelsToast(c, up.kind, up.arg);
    int seen = 0;
    for (int k = 0; k < 6; k++) {
        ray(k & 1 ? HOVER_SCREEN : HOVER_COGBUTTON, k & 1 ? picturePoint(0.5f, 0.7f) : iconPoint(BAR_SLOT_COG), 4, 10);
        for (int i = 0; i < model.askedCount[0]; i++) seen |= omArt(&model.asked[0][i]) == UI_PANEL_TOAST;
    }
    CHECK(seen);
    printf("the toast: held small on %d frames while the ray went on and off the bar\n",
           model.smallFrames[UI_PANEL_TOAST] - toast);
    noticeInit(&c->notices);
    c->toastFade.level = 0.0f;
    still(8);
    when = "head lock on and off";
    for (int k = 0; k < 2; k++) {
        s->settings.head_locked = c->headLockedPref = !k;
        still(8);
        ray(HOVER_COGBUTTON, iconPoint(BAR_SLOT_COG), 4, 10);
        ray(HOVER_SCREEN, picturePoint(0.5f, 0.5f), 4, 10);
    }
}

int main(void) {
    setenv("MLXR_QUAD_SETTLE", "1", 0);
    int off = getenv("MLXR_QUAD_SETTLE")[0] == '0', placesOnly = getenv("MLXR_QUAD_SETTLE")[0] == '2';
    s = scene_new();
    c = s->ctx;
    printf("MLXR_QUAD_SETTLE=%s\n", getenv("MLXR_QUAD_SETTLE"));
    // SteamVR's overlays are made on first use, a metre wide: the first bar and the first panels are left out
    when = "the first use";
    ray(HOVER_SCREEN, picturePoint(0.5f, 0.5f), 0, 10);
    ray(HOVER_COGBUTTON, iconPoint(BAR_SLOT_COG), 4, 10);
    ray(HOVER_SCREEN, picturePoint(0.5f, 0.5f), 4, 10);
    pointing();
    offAndOn();
    panels();
    keyboard();
    rooms();
    theRest();
    pointing();
    omPrint(&model);
    char line[512];
    xrLayerStatsLine(line, sizeof(line));
    printf("%s\n", line);
    if (off) {
        CHECK(model.longestSwap > 5.0f);
        CHECK(model.longestBeam > 1.0f);
        CHECK(model.smallQuadWorst == 0);
    }
    else {
        CHECK(model.longestSwap == 0.0f);
        CHECK(placesOnly ? model.longestBeam > 0.0f : model.lines == 0);
        // two frames for what the place held, two for what takes it, and two more where the ray jumps again
        // meanwhile (its two frame moves off everything and back)
        CHECK(model.smallWorst[ATLAS_DOT] <= 2 * OM_LATE);
        CHECK(model.smallWorst[ATLAS_BEAM] <= (placesOnly ? 2 : 3) * OM_LATE);
    }
    scene_free(s);
    return checksDone("m4 settle");
}
