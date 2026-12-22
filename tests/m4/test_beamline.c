// Moonlight XR Native, tests/m4: is there a line through a bar button in what we submit ourselves (lane
// hover-line). Rays go through the real input code (xrUpdateInput, the controllers read through the seams as
// in test_grabpath) and xrBuildLayers at 144 Hz: picture to button, button to button, off everything and
// back, corners, keys and the room grid, flat, curved, head locked and in a room, either hand, both, and the
// head pointing, from three heights of the hand. Each frame's quads are checked against each other: the beam
// is as long as its ends are apart, ends on the thing that is hot, in its plane, starts at the hand and
// clear of the eyes, points where the hand does, and runs through nothing of ours on its way.
// Head locked reaches only the room, cog and keyboard buttons here, and head aim's is never drawn: the count
// per place is printed. The beam trails the hand in fast swings (the filter on its pose), printed, no check.
// MLXR_BEAMLINE_PNG=dir writes the first frame of each kind of trouble, and a hover on each button. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "overlay_model.h"

XrResult XRAPI_CALL xrSyncActions(XrSession session, const XrActionsSyncInfo* info) {
    (void)session; (void)info;
    return XR_SUCCESS;
}

#define FRAME_NS 6944444LL
#define FAKE(n) ((uintptr_t)(n))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define L 0
#define R 1

static struct { int live; XrPosef pose; } hand[2];
static XrPosef head;
static int64_t nowT = 1000000000LL;
int clock_gettime(clockid_t id, struct timespec* ts) {
    if (id != CLOCK_MONOTONIC) return (int)syscall(SYS_clock_gettime, id, ts);
    ts->tv_sec = (time_t)(nowT / 1000000000LL);
    ts->tv_nsec = (long)(nowT % 1000000000LL);
    return 0;
}

// Poses are kept in the space the picture is in (the head's own when it is head locked)
static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* o) {
    (void)ctx; (void)time;
    int h = space == LEFT_AIM ? 0 : (space == RIGHT_AIM ? 1 : -1);
    if (space == VIEW) {
        o->locationFlags = 0xf;
        o->pose = head;
        if (base == VIEW) {
            memset(&o->pose, 0, sizeof(o->pose));
            o->pose.orientation.w = 1.0f;
        }
        return XR_SUCCESS;
    }
    if (h < 0 || !hand[h].live) return XR_ERROR_RUNTIME_FAILURE;
    o->locationFlags = 0xf;
    o->pose = hand[h].pose;
    return XR_SUCCESS;
}
static int fakePoseActive(XrCtx* ctx, XrAction a, int h) { (void)ctx; (void)a; return h >= 0 && h < 2 && hand[h].live; }
static float fakeFloat(XrCtx* ctx, XrAction a, int h) { (void)ctx; (void)a; (void)h; return 0.0f; }
static int fakeBool(XrCtx* ctx, XrAction a, int h) { (void)ctx; (void)a; (void)h; return 0; }
static XrVector2f fakeVec2(XrCtx* ctx, XrAction a, int h) { XrVector2f z = { 0, 0 }; (void)ctx; (void)a; (void)h; return z; }

static XrPosef aimAt(Vec3 from, Vec3 target) {
    Vec3 d = vecNorm(vecSub(target, from)), up = { 0, 1, 0 };
    Vec3 z = { -d.x, -d.y, -d.z }, x = vecNorm(vecCross(up, z)), y = vecCross(z, x);
    return (XrPosef){ quatFromBasis(x, y, z), { from.x, from.y, from.z } };
}
static Vec3 at(XrPosef p, Vec3 l) {
    Vec3 o = quatRotate(p.orientation, l);
    return (Vec3){ p.position.x + o.x, p.position.y + o.y, p.position.z + o.z };
}
static Vec3 into(XrPosef p, Vec3 w) {
    return quatRotate(quatConj(p.orientation), (Vec3){ w.x - p.position.x, w.y - p.position.y, w.z - p.position.z });
}
static float len(Vec3 v) { return sqrtf(vecDot(v, v)); }

static Scene* s;
static XrCtx* c;
static float curveNow;
static int lockedNow, useHand, headPoints;
static Vec3 from[2];
static Vec3 target;
static char where[96];
static const char* png;
static int placeNow, seen[5][16], statsSeen[5], bentOver[40];
static float bentMost[40];

// ---- the checks ----
enum { T_LENGTH, T_OFF, T_BEHIND, T_EYE, T_BENT, T_THROUGH, T_FLIP, T_GONE, T_PLACE, T_BIG, T_COUNT };
static const char* const T_NAMES[T_COUNT] = {
    "the beam's length is not its ends'", "the beam's end is off the hot thing", "the beam ends behind the hot thing",
    "the beam starts at the eyes", "the beam is over 2 degrees off the hand's aim", "the beam runs through a quad of ours",
    "the beam changes hands and back in 10 frames", "the beam goes for under 10 frames",
    "a button is not where the picture has it this frame", "a quad over 70 cm that is no panel",
};
static struct { int frames, episodes, last; float worst; char first[160]; } trouble[T_COUNT];
static int frameNo, pictures;
static int flipFrom = -1, flipFrame = -100, lastHand = -1, goneSince = -1, seenBeam;

static void picture(const char* name) {
    if (png == NULL) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.png", png, name);
    // from the head, turned to what the ray is on
    XrPosef eye = aimAt((Vec3){ 0, 0, 0 }, target);
    XrFrameOut keep = s->out;
    static XrCompositionLayerQuad turned[XR_FRAME_MAX_LAYERS];
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD) continue;
        turned[i] = *q;
        Vec3 p = into(eye, (Vec3){ q->pose.position.x, q->pose.position.y, q->pose.position.z });
        turned[i].pose.position = (XrVector3f){ p.x, p.y, p.z };
        turned[i].pose.orientation = quatMul(quatConj(eye.orientation), q->pose.orientation);
        s->out.order[i] = (const XrCompositionLayerBaseHeader*)&turned[i];
    }
    scene_render(s, 900, 700, 34.0f, path);
    s->out = keep;
    pictures++;
}

static void say(int t, float how) {
    if (trouble[t].last != frameNo - 1) {
        trouble[t].episodes++;
        if (trouble[t].episodes == 1) {
            snprintf(trouble[t].first, sizeof(trouble[t].first), "%s, over %s, frame %d", where,
                     xrHoverKindName(c->hoverKind), frameNo);
            char name[32];
            snprintf(name, sizeof(name), "trouble-%d", t);
            picture(name);
        }
    }
    static int told[T_COUNT];
    static const char* trace;
    if (trace == NULL) trace = getenv("MLXR_BEAMLINE_TRACE") != NULL ? "1" : "0";
    if (trace[0] == '1' && t != T_BENT && told[t]++ < 200) {
        printf("%6d %-28.28s how %.3f, over %s, hand %d, beam %.2f to %.2f %.2f %.2f, picker %d keys %d stats %d, %s\n",
               frameNo, T_NAMES[t], how, xrHoverKindName(c->hoverKind), c->beamHand, len(vecSub((Vec3){ c->beamEnd.x, c->beamEnd.y, c->beamEnd.z }, (Vec3){ c->beamStart.x, c->beamStart.y, c->beamStart.z })),
               c->beamEnd.x, c->beamEnd.y, c->beamEnd.z, c->pickerOpen, c->kbOpen, c->overlayVisible, where);
    }
    trouble[t].last = frameNo;
    trouble[t].frames++;
    if (how > trouble[t].worst) trouble[t].worst = how;
}

typedef struct { int hover, slot, cell; const char* name; } Button;
static const Button BUTTONS[] = {
    { HOVER_ENVBUTTON, BAR_SLOT_ENV, BTN_CELL_ENV, "room" }, { HOVER_COGBUTTON, BAR_SLOT_COG, BTN_CELL_COG, "cog" },
    { HOVER_KBBUTTON, BAR_SLOT_KB, BTN_CELL_KB, "keyboard" }, { HOVER_EXITBUTTON, BAR_SLOT_EXIT, BTN_CELL_EXIT, "exit" },
    { HOVER_PADBUTTON, BAR_SLOT_PAD, BTN_CELL_PAD, "gamepad" }, { HOVER_RAYBUTTON, BAR_SLOT_RAY, BTN_CELL_RAY, "ray" },
    { HOVER_STEREOBUTTON, BAR_SLOT_STEREO, BTN_CELL_STEREO, "3d" }, { HOVER_HOSTBUTTON, BAR_SLOT_HOST, BTN_CELL_HOST, "host" },
    { HOVER_AIMBUTTON, BAR_SLOT_AIM, BTN_CELL_AIM, "head-aim" }, { HOVER_HEREBUTTON, BAR_SLOT_HERE, BTN_CELL_HERE, "bring-here" },
};
#define BUTTON_N ((int)(sizeof(BUTTONS) / sizeof(BUTTONS[0])))

static Vec3 buttonPoint(int slot) {
    BarFrame f = barFrame(c);
    Vec3 local;
    float side;
    barSlotPlacement(slot, f.width, f.height, &local, &side);
    local.z = 0.0f;
    curveLocal(&local, f.radius, f.curved, NULL);
    return at(f.pose, local);
}
static Vec3 picturePoint(float u, float v) {
    float h = c->screenWidth * (float)c->videoHeight / (float)c->videoWidth;
    int curved = effectiveCurvature(c) > 0.01f && roomEffective(c) <= 0;
    return screenPoint(u, v, c->screenPose, c->screenWidth, h, c->screenRadius, curved);
}

#define HOVERS 40
static int goes[HOVERS][2];   // onto a button from each kind of hover, and off one to it

// The desktop runtime was seen to show two frames' quads at once, each whole. Every such mix of this frame's
// list and the last's, cut at each place either way round: is there a bar button in it with a beam that
// goes past the button's plane and lies across the button
static XrCompositionLayerQuad lastQuads[XR_FRAME_MAX_LAYERS];
static uint32_t lastCount;
static int mixFrames, mixIn, mixOut, mixPrefix;
static float mixWorst;

// How much of a beam past a button's plane lies across the button as the head sees it, in metres of beam
static float seenAcross(const XrCompositionLayerQuad* q, Vec3 start, Vec3 end) {
    Vec3 a = into(q->pose, start), e = into(q->pose, end), eye = into(q->pose, (Vec3){ c->headPos.x, c->headPos.y, c->headPos.z });
    if (a.z <= 0 || e.z >= -0.05f || eye.z <= 0) return 0.0f;
    float across = 0.0f, l = len(vecSub(end, start));
    for (int i = 0; i <= 200; i++) {
        float t = (float)i / 200.0f * 0.94f;   // the art has faded out over the last of it
        Vec3 p = { a.x + (e.x - a.x) * t, a.y + (e.y - a.y) * t, a.z + (e.z - a.z) * t };
        if (p.z > -0.02f) continue;
        float k = eye.z / (eye.z - p.z);
        if (fabsf(eye.x + (p.x - eye.x) * k) < q->size.width * 0.5f && fabsf(eye.y + (p.y - eye.y) * k) < q->size.height * 0.5f)
            across += l * 0.94f / 200.0f;
    }
    return across;
}

static void mixes(void) {
    XrCompositionLayerQuad now[XR_FRAME_MAX_LAYERS];
    uint32_t n = 0;
    int bad = 0, prefix = 0;
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD) now[n++] = *q;
    }
    uint32_t most = n > lastCount ? n : lastCount;
    for (int way = 0; way < 2; way++) {
        for (uint32_t cut = 1; cut < most; cut++) {
            const XrCompositionLayerQuad* list[XR_FRAME_MAX_LAYERS];
            uint32_t c2 = 0;
            for (uint32_t i = 0; i < most; i++) {
                int fresh = way == 0 ? i < cut : i >= cut;
                const XrCompositionLayerQuad* from2 = fresh ? now : lastQuads;
                if (i < (fresh ? n : lastCount)) list[c2++] = &from2[i];
            }
            for (uint32_t i = 0; i < c2; i++) {
                if (omArt(list[i]) != ATLAS_BEAM) continue;
                Vec3 half = { 0, list[i]->size.height * 0.5f, 0 }, back = { 0, -half.y, 0 };
                Vec3 end = at(list[i]->pose, half), start = at(list[i]->pose, back);
                for (uint32_t k = 0; k < c2; k++) {
                    if (omArt(list[k]) != UI_PANEL_BUTTON_ATLAS) continue;
                    float past = seenAcross(list[k], start, end);
                    if (past <= 0) continue;
                    if (past > mixWorst) mixWorst = past;
                    prefix |= way == 0;
                    if (!bad && mixFrames == 0) {
                        XrFrameOut keep = s->out;
                        for (uint32_t m = 0; m < c2; m++) s->out.order[m] = (const XrCompositionLayerBaseHeader*)list[m];
                        s->out.count = c2;
                        picture("half-list");
                        s->out = keep;
                    }
                    bad = 1;
                }
            }
        }
    }
    if (bad) {
        mixFrames++;
        mixPrefix += prefix;
        if (c->hoverKind == HOVER_NONE) mixOut++; else mixIn++;
    }
    memcpy(lastQuads, now, sizeof(now));
    lastCount = n;
}

static void check(void) {
    const XrCompositionLayerQuad *beam = NULL, *hot = NULL;
    const Button* b = NULL;
    for (int k = 0; k < BUTTON_N; k++) if (BUTTONS[k].hover == c->hoverKind) b = &BUTTONS[k];
    float hotSide = 0.0f;
    if (b != NULL) {
        BarFrame f = barFrame(c);
        Vec3 l;
        barSlotPlacement(b->slot, f.width, f.height, &l, &hotSide);
    }
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD) continue;
        int art = omArt(q);
        if (art == ATLAS_BEAM || art == ATLAS_BEAM_FAINT) beam = q;
        if (b != NULL && art == UI_PANEL_BUTTON_ATLAS) {
            Vec3 d = vecSub((Vec3){ q->pose.position.x, q->pose.position.y, q->pose.position.z }, buttonPoint(b->slot));
            if (len(d) < 0.02f) hot = q;
        }
        float side = fmaxf(q->size.width, q->size.height);
        if (!statsShown(c) && side > 0.7f && (art == UI_PANEL_BUTTON_ATLAS || (art >= ATLAS_BEAM && art != ATLAS_BEAM && art != ATLAS_BEAM_FAINT)))
            say(T_BIG, side);
    }
    if (b != NULL && hot != NULL) seen[placeNow][b - BUTTONS]++;
    if (statsShown(c)) statsSeen[placeNow]++;
    static int gridShown;
    if (c->pickerOpen && c->beamFree && !gridShown
            && len(vecSub((Vec3){ c->beamEnd.x, c->beamEnd.y, c->beamEnd.z }, (Vec3){ c->beamStart.x, c->beamStart.y, c->beamStart.z })) < 3.9f) {
        gridShown = 1;
        picture("grid-between-tiles");
    }
    if (b != NULL && hot == NULL) say(T_PLACE, 1.0f);
    static int lastHover, lastButton;
    int button = b != NULL;
    if (button && !lastButton) goes[lastHover < HOVERS ? lastHover : 0][0]++;
    if (!button && lastButton) goes[c->hoverKind < HOVERS ? c->hoverKind : 0][1]++;
    lastHover = c->hoverKind;
    lastButton = button;
    mixes();

    int shown = beam != NULL;
    if (!headPoints) {
        if (shown && goneSince >= 0 && frameNo - goneSince < 10 && seenBeam) say(T_GONE, (float)(frameNo - goneSince));
        if (!shown && goneSince < 0) goneSince = frameNo;
        if (shown) { goneSince = -1; seenBeam = 1; }
    }
    if (!shown) return;
    if (c->beamHand != lastHand) {
        if (c->beamHand == flipFrom && frameNo - flipFrame < 10) say(T_FLIP, (float)(frameNo - flipFrame));
        flipFrom = lastHand;
        flipFrame = frameNo;
        lastHand = c->beamHand;
    }
    Vec3 half = { 0, beam->size.height * 0.5f, 0 }, back = { 0, -beam->size.height * 0.5f, 0 };
    Vec3 end = at(beam->pose, half), start = at(beam->pose, back);
    Vec3 wantEnd = { c->beamEnd.x, c->beamEnd.y, c->beamEnd.z }, wantStart = { c->beamStart.x, c->beamStart.y, c->beamStart.z };
    float off = fmaxf(len(vecSub(end, wantEnd)), len(vecSub(start, wantStart)));
    if (off > 0.10f) say(T_LENGTH, off);   // the clip at the eyes (beamClipAhead) takes a few cm off a beam that starts by them
    Vec3 eye = { c->headPos.x, c->headPos.y, c->headPos.z };
    if (len(vecSub(start, eye)) < 0.12f) say(T_EYE, len(vecSub(start, eye)));
    if (c->beamHand >= 0 && c->beamHand < 2) {
        Vec3 aim = quatRotate(hand[c->beamHand].pose.orientation, (Vec3){ 0, 0, -1 });
        float cosine = vecDot(aim, vecNorm(vecSub(end, start)));
        float deg = acosf(cosine > 1 ? 1 : cosine) * 57.29578f;
        if (deg > 2.0f) {
            say(T_BENT, deg);
            int k = c->hoverKind < 40 ? c->hoverKind : 0;
            bentOver[k]++;
            if (deg > bentMost[k]) bentMost[k] = deg;
        }
    }
    if (hot != NULL) {
        Vec3 e = into(hot->pose, end);
        float reach = hotSide * HOVER_MARGIN * 0.5f + 0.003f;
        if (fabsf(e.x) > reach || fabsf(e.y) > reach) say(T_OFF, fmaxf(fabsf(e.x), fabsf(e.y)));
        if (e.z < -0.02f) say(T_BEHIND, -e.z);
    }
    // through anything of ours on the way, 5 cm or more before its end
    // (not the stats window, which the ray goes through on purpose)
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        Vec3 off2 = vecSub((Vec3){ q->pose.position.x, q->pose.position.y, q->pose.position.z },
                           (Vec3){ c->statsPose.position.x, c->statsPose.position.y, c->statsPose.position.z });
        if (statsShown(c) && len(off2) < 0.01f) continue;
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD || q == beam || q->subImage.swapchain == SCENE_VIDEO_SWAPCHAIN) continue;
        Vec3 a = into(q->pose, start), e = into(q->pose, end);
        if ((a.z > 0) == (e.z > 0)) continue;
        float t = a.z / (a.z - e.z);
        float x = a.x + (e.x - a.x) * t, y = a.y + (e.y - a.y) * t;
        if (fabsf(x) < q->size.width * 0.5f && fabsf(y) < q->size.height * 0.5f && (1.0f - t) * beam->size.height > 0.05f)
            say(T_THROUGH, (1.0f - t) * beam->size.height);
    }
}

static unsigned seed = 7;
static float jitter(void) {
    seed = seed * 1103515245u + 12345u;
    return ((float)((seed >> 16) & 0x7fff) / 16383.5f - 1.0f) * 0.0015f;
}

static void step(void) {
    nowT += FRAME_NS;
    c->predictedDisplayTime = nowT;
    // the head follows the ray some of the way
    XrPosef to = aimAt((Vec3){ 0, 0, 0 }, (Vec3){ target.x * 0.5f, target.y * 0.5f, target.z });
    head = to;
    if (headPoints) head = aimAt((Vec3){ 0, 0, 0 }, target);
    for (int h = 0; h < 2; h++) {
        if (useHand == h || useHand == 2) {
            Vec3 t = { target.x + jitter() * 3, target.y + jitter() * 3, target.z };
            if (useHand == 2 && h == L) t = (Vec3){ -0.4f + 0.1f * sinf((float)frameNo * 0.03f), 0.1f, -2.5f };
            hand[h].pose = aimAt(from[h], t);
        }
        else {
            hand[h].pose = aimAt(from[h], (Vec3){ from[h].x * 2, -2.0f, -0.6f });
        }
        if (lockedNow) {   // given in the head's space, which the aim is asked for in
            hand[h].live = 1;
        }
    }
    float out[IN_SLOTS], distance, width, curvature;
    xrDefaultPlacement(&distance, &width, &curvature);
    xrUpdateInput(c, distance, width, curveNow, lockedNow, 1, 0, 0, out);
    s->settings.head_locked = lockedNow;
    scene_frame(s, NULL);
    check();
    frameNo++;
}

static void ray(Vec3 to, int travel, int stay) {
    Vec3 a = target;
    for (int i = 0; i < travel + stay; i++) {
        float u = i + 1 < travel ? (float)(i + 1) / (float)travel : 1.0f;
        target = (Vec3){ a.x + (to.x - a.x) * u, a.y + (to.y - a.y) * u, a.z + (to.z - a.z) * u };
        step();
    }
}

static void setUp(void) {
    scene_reset(s);
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[0] = LEFT_AIM;
    c->aimSpaces[1] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x401);
    c->triggerAction = (XrAction)FAKE(0x402);
    c->grabAction = (XrAction)FAKE(0x403);
    c->scrollAction = (XrAction)FAKE(0x404);
    c->rightClickAction = (XrAction)FAKE(0x405);
    c->middleClickAction = (XrAction)FAKE(0x406);
    c->toggleAction = (XrAction)FAKE(0x407);
    c->jointTracking = 0;
    c->locateSpace = fakeLocate;
    c->poseActive = fakePoseActive;
    c->readFloat = fakeFloat;
    c->readBool = fakeBool;
    c->readVec2 = fakeVec2;
    c->pointerSleepOn = 0;
    c->padMode = 0;
    c->eyeGaze = 0;
    c->profileKind[0] = c->profileKind[1] = PROFILE_CONTROLLER;
    c->inputReady = 1;
    c->cylinderSupported = 1;   // as xrStart says on the headset
    c->stereoButtonReady = c->aimButtonReady = 1;
    c->overlayHasContent = 1;
    if (c->overlayW <= 0) { c->overlayW = 900; c->overlayH = 160; }
    c->pointerOn = 1;
    c->splash.phase = SPLASH_GONE;
    hand[0].live = hand[1].live = 1;
    goneSince = lastHand = flipFrom = -1;
    seenBeam = 0;
}

// The art as it lies in the atlas: what is just outside each hover quad's rect, which a sampler that does not
// stop at the rect would mix into its edge, and whether a button's own ink reaches its cell's edge
static int ringAlpha(int x0, int y0, int x1, int y1) {
    const uint8_t* px = xrAtlasPixels(c);
    int most = 0;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            if ((x > x0 && x < x1 && y > y0 && y < y1) || x < 0 || y < 0 || x >= UI_ATLAS_W || y >= UI_ATLAS_H) continue;
            int a = px[((size_t)y * UI_ATLAS_W + (size_t)x) * 4 + 3];
            if (a > most) most = a;
        }
    }
    return most;
}

static void art(void) {
    UiRectPx strip = xrAtlasRect(UI_PANEL_BUTTON_ATLAS);
    struct { const char* name; UiRectPx r; } rects[BTN_CELLS + 5];
    int n = 0;
    static char names[BTN_CELLS][16];
    for (int k = 0; k < BTN_CELLS; k++) {
        int x, y;
        buttonCellOrigin(k, &x, &y);
        snprintf(names[k], sizeof(names[k]), "button %d", k);
        rects[n].name = names[k];
        rects[n++].r = (UiRectPx){ strip.x + x, strip.y + y, BUTTON_TEX, BUTTON_TEX };
    }
    static const int SLOTS[] = { ATLAS_BEAM, ATLAS_DOT, ATLAS_OUTLINE, ATLAS_CORNER, ATLAS_HANDLE };
    for (int k = 0; k < 5; k++) {
        rects[n].name = omArtName(SLOTS[k]);
        rects[n++].r = xrAtlasRect(SLOTS[k]);
    }
    printf("alpha on the rect's own edge, and 1 to 4 texels outside it\n");
    for (int k = 0; k < n; k++) {
        UiRectPx r = rects[k].r;
        printf("  %-10s own %3d, outside", rects[k].name, ringAlpha(r.x, r.y, r.x + r.w - 1, r.y + r.h - 1));
        for (int o = 1; o <= 4; o++) printf(" %3d", ringAlpha(r.x - o, r.y - o, r.x + r.w - 1 + o, r.y + r.h - 1 + o));
        printf("\n");
    }
    if (png == NULL) return;
    // the strip in two rows of eight on grey, 16 texels of its neighbours above and below
    char path[512];
    snprintf(path, sizeof(path), "%s/buttons.png", png);
    XrCompositionLayerQuad rows[2];
    XrFrameOut keep = s->out;
    for (int k = 0; k < 2; k++) {
        memset(&rows[k], 0, sizeof(rows[k]));
        rows[k].type = XR_TYPE_COMPOSITION_LAYER_QUAD;
        rows[k].layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        rows[k].subImage.imageRect.offset.x = strip.x + k * 8 * BUTTON_TEX;
        rows[k].subImage.imageRect.offset.y = strip.y - 16;
        rows[k].subImage.imageRect.extent.width = 8 * BUTTON_TEX;
        rows[k].subImage.imageRect.extent.height = BUTTON_TEX + 32;
        rows[k].pose.orientation.w = 1.0f;
        rows[k].pose.position = (XrVector3f){ 0, k ? -0.2f : 0.2f, -1.0f };
        rows[k].size.width = 1.9f;
        rows[k].size.height = 1.9f * (float)(BUTTON_TEX + 32) / (float)(8 * BUTTON_TEX);
        s->out.order[k] = (const XrCompositionLayerBaseHeader*)&rows[k];
    }
    s->out.count = 2;
    scene_render(s, 1100, 480, 90.0f, path);
    s->out = keep;
}

int main(void) {
    png = getenv("MLXR_BEAMLINE_PNG");
    setenv("XR_LOADER_DEBUG", "none", 1);
    s = scene_new();
    c = s->ctx;
    static const struct { const char* name; float curve; int locked, room; float width, away; } PLACES[] = {
        { "flat", 0.0f, 0, 0, 2.4f, 2.5f }, { "flat, large and near", 0.0f, 0, 0, 3.0f, 1.8f },
        { "curved", 0.6f, 0, 0, 2.4f, 2.5f }, { "head locked", 0.0f, 1, 0, 1.6f, 2.0f },
        { "in a room", 0.0f, 0, ROOM_STYLE_FIRST, 2.4f, 2.5f },
    };
    static const struct { const char* name; int hands, head; } WHO[] = {
        { "right hand", R, 0 }, { "left hand", L, 0 }, { "both hands", 2, 0 }, { "the head", R, 1 },
    };
    static const struct { const char* name; float y, z; } HEIGHTS[] = {
        { "hand low", -0.45f, -0.25f }, { "hand at the chest", -0.25f, -0.35f }, { "hand at the face", 0.0f, -0.4f },
    };
    for (size_t p = 0; p < sizeof(PLACES) / sizeof(PLACES[0]); p++) {
        for (size_t w = 0; w < sizeof(WHO) / sizeof(WHO[0]); w++) {
            // a new session each time: hands that slept through the head's turn stay asleep in the old one
            scene_free(s);
            s = scene_new();
            c = s->ctx;
            lastCount = 0;
            for (size_t hy = 0; hy < sizeof(HEIGHTS) / sizeof(HEIGHTS[0]); hy++) {
                if (WHO[w].head && hy > 0) continue;
                snprintf(where, sizeof(where), "%s, %s, %s", PLACES[p].name, WHO[w].name, HEIGHTS[hy].name);
                setUp();
                placeNow = (int)p;
                float place[10] = { 0, 0, -PLACES[p].away, 0, 0, 0, 1, PLACES[p].width, 2.5f, PLACES[p].curve };
                c->roomStyle = PLACES[p].room;
                curveNow = PLACES[p].curve;
                lockedNow = PLACES[p].locked;
                c->headLockedPref = lockedNow;
                useHand = WHO[w].hands;
                headPoints = WHO[w].head;
                xrSetPointerSource(c, headPoints ? POINTER_SOURCE_HEAD : POINTER_SOURCE_CONTROLLER, 0);
                if (!PLACES[p].room) xrSetScreenPose(c, place);
                from[R] = (Vec3){ 0.25f, HEIGHTS[hy].y, HEIGHTS[hy].z };
                from[L] = (Vec3){ -0.25f, HEIGHTS[hy].y, HEIGHTS[hy].z };
                target = (Vec3){ 0, 0, -PLACES[p].away };
                for (int i = 0; i < 20; i++) step();
                if (getenv("MLXR_BEAMLINE_AIMS") != NULL)
                    printf("aim start %s: source %d, awake %d, pad %d, pointer %d, head aim %d, hand %d, over %s\n", where, c->pointerSource,
                           c->pointerAwake, c->padMode, c->pointerOn, c->headAimFlipped, c->beamHand, xrHoverKindName(c->hoverKind));
                static const int TRAVEL[] = { 4, 14, 50 };
                for (int t = 0; t < 3; t++) {
                    for (int k = 0; k < BUTTON_N; k++) {
                        Vec3 icon = buttonPoint(BUTTONS[k].slot), below = icon;
                        ray(icon, TRAVEL[t], 6);
                        if (getenv("MLXR_BEAMLINE_AIMS") != NULL && t == 1 && w == 0 && hy == 1)
                            printf("aim %s at %s (%.2f %.2f %.2f): over %s, a ray there is over %s, hand %d, beam %d, picture %.2f %.2f %.2f, %.2f wide\n",
                                   PLACES[p].name, BUTTONS[k].name, icon.x, icon.y, icon.z, xrHoverKindName(c->hoverKind),
                                   xrHoverKindName(xrHoverAt(c, aimAt(from[R], buttonPoint(BUTTONS[k].slot)), NULL, NULL, NULL)), c->beamHand,
                                   c->beamVisible, c->screenPose.position.x, c->screenPose.position.y, c->screenPose.position.z, c->screenWidth);
                        if (png != NULL && t == 1 && hy == 1 && w == 0 && c->hoverKind == BUTTONS[k].hover) {
                            char name[64];
                            snprintf(name, sizeof(name), "hover-%zu-%s", p, BUTTONS[k].name);
                            picture(name);
                        }
                        if (k % 3 == 0) ray(picturePoint(0.5f, 0.85f), TRAVEL[t], 3);
                        if (k % 3 == 1) {
                            below.y -= 0.8f;
                            ray(below, TRAVEL[t], 3);
                        }
                    }
                    for (int k = 0; k < 4; k++) {
                        ray(picturePoint(k & 1 ? 1.02f : -0.02f, k & 2 ? 1.02f : -0.02f), TRAVEL[t], 6);
                        ray(picturePoint(k & 1 ? 1.2f : -0.2f, 0.5f), TRAVEL[t], 3);
                    }
                    ray(picturePoint(0.5f, 0.5f), TRAVEL[t], 6);
                    // the keyboard, its keys and gaps, and the room grid
                    c->kbOpen = 1;
                    c->kbMoved = 0;
                    kbPlace(c);
                    for (int k = 0; k < c->kbKeyCount; k += 5) {
                        const float* r = &c->kbKeyRects[k * 4];
                        ray(at(c->kbPose, (Vec3){ ((r[0] + r[2]) * 0.5f - 0.5f) * c->kbW, (0.5f - (r[1] + r[3]) * 0.5f) * c->kbH, 0 }),
                            TRAVEL[t] / 2 + 1, 3);
                    }
                    ray(picturePoint(0.3f, 0.1f), TRAVEL[t], 6);
                    // the bar's row under it, which is not drawn now
                    for (int k = 0; k < BUTTON_N; k += 3) ray(buttonPoint(BUTTONS[k].slot), TRAVEL[t], 6);
                    ray(picturePoint(0.3f, 0.1f), TRAVEL[t], 6);
                    c->kbOpen = 0;
                    c->pickerOpen = 1;
                    ray(picturePoint(0.35f, 0.4f), TRAVEL[t], 6);
                    ray(picturePoint(0.65f, 0.6f), TRAVEL[t], 6);
                    c->pickerOpen = 0;
                    c->cogOpen = 1;
                    c->cogPose = cogPanelPose(c, &c->cogW, &c->cogH);
                    ray(picturePoint(0.35f, 0.4f), TRAVEL[t], 6);
                    ray(picturePoint(0.65f, 0.6f), TRAVEL[t], 6);
                    c->cogOpen = 0;
                    c->exitConfirmOpen = 1;
                    c->exitPose = exitPromptPose(c, &c->exitW, &c->exitH);
                    ray(picturePoint(0.4f, 0.45f), TRAVEL[t], 6);
                    ray(picturePoint(0.6f, 0.6f), TRAVEL[t], 6);
                    c->exitConfirmOpen = 0;
                    c->overlayVisible = 1;
                    ray(picturePoint(0.03f, 0.05f), TRAVEL[t], 6);
                    c->overlayVisible = 0;
                }
            }
        }
    }
    printf("%d frames, %d pictures\n", frameNo, pictures);
    for (int t = 0; t < T_COUNT; t++) {
        printf("  %-55s %6d frames in %5d goes, worst %.3f%s%s\n", T_NAMES[t], trouble[t].frames, trouble[t].episodes,
               trouble[t].worst, trouble[t].episodes ? "; first: " : "", trouble[t].first);
    }
    for (size_t p = 0; p < sizeof(PLACES) / sizeof(PLACES[0]); p++) {
        printf("  %s: frames with the button hot and drawn:", PLACES[p].name);
        for (int k = 0; k < BUTTON_N; k++) printf(" %s %d", BUTTONS[k].name, seen[p][k]);
        printf(", stats up %d\n", statsSeen[p]);
    }
    for (int k = 0; k < 40; k++) if (bentOver[k]) printf("  off the hand's aim over %s: %d, %.1f degrees at most\n", xrHoverKindName(k), bentOver[k], bentMost[k]);
    for (int k = 0; k < HOVERS; k++) {
        if (goes[k][0] + goes[k][1] > 0)
            printf("  onto a button from %s %d times, off one to it %d\n", xrHoverKindName(k), goes[k][0], goes[k][1]);
    }
    printf("  half-updated lists with a beam through a button: %d frames (%d onto it, %d off it, %d with the new list's start and the old one's end), up to %.2f m of beam across it\n",
           mixFrames, mixIn, mixOut, mixPrefix, mixWorst);
    art();
    CHECK(trouble[T_THROUGH].frames == 0);
    CHECK(trouble[T_FLIP].frames == 0);
    CHECK(trouble[T_OFF].frames == 0);
    CHECK(trouble[T_BEHIND].frames == 0);
    CHECK(trouble[T_EYE].frames == 0);
    CHECK(trouble[T_PLACE].frames == 0);
    CHECK(trouble[T_BIG].frames == 0);
    scene_free(s);
    return checksDone("m4 beamline");
}
