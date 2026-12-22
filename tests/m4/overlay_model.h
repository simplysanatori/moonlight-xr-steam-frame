// Moonlight XR Native, tests/m4: a model of what SteamVR draws of a frame's quads (lane hover-line).
// The i-th quad of each xrEndFrame is overlay i, whose transform, texture with its rect, width, texel
// aspect and visibility are set in calls of their own (docs/dev/ray-debug.md). Here each of the five may
// be drawn as it was 0, 1 or 2 frames ago, in every combination, and a hidden overlay keeps the values it
// had. The height drawn is the width times the texture rect's shape over the texel aspect.
//
// A combination is a line when it is over 20 cm long and sticks out more than 20 cm from every quad the
// app asked for in those frames with the same art, and from the one asked for where it is drawn. It reads
// the lists only, none of xr_settle.c. GPLv3.
#pragma once
#include <stdio.h>
#include <string.h>
#include "scene.h"

#define OM_LATE 2
#define OM_FRAMES (OM_LATE + 1)
#define OM_LINE_M 0.20f
#define OM_KINDS 96

typedef struct { XrCompositionLayerQuad q; int set, shown; } OmPlace;
typedef struct { char what[96]; int frames; float longest; char how[96]; } OmKind;

typedef struct {
    // [0] this frame, [1] and [2] the ones before
    OmPlace at[OM_FRAMES][XR_FRAME_MAX_LAYERS];
    XrCompositionLayerQuad asked[OM_FRAMES][XR_FRAME_MAX_LAYERS];
    int askedCount[OM_FRAMES];
    // The two arts a place last held, for the names, and the frame it changed
    int art[XR_FRAME_MAX_LAYERS], artWas[XR_FRAME_MAX_LAYERS], beamJump[XR_FRAME_MAX_LAYERS];
    int frame, lineFrames, lines;       // frames with a line, places with one
    float longest;                      // the longest side of any line
    float longestSwap, longestBeam;     // of a place that changed hands, and of the beam's own length
    int fresh;                          // lines of an overlay's first frames (SteamVR's own defaults)
    OmKind kinds[OM_KINDS];
    int kindCount;
    // What the settle costs: frames a quad was asked for and went in small, by art; the longest run; runs
    int smallFrames[64], smallRun[64], smallWorst[64], smallRuns[64], partFrames;
    int smallQuadRun[XR_FRAME_MAX_LAYERS], smallQuadWorst;
    int most;
} OverlayModel;

static const char* omArtName(int art) {
    static const struct { int slot; const char* name; } NAMES[] = {
        { ATLAS_BEAM, "beam" }, { ATLAS_BEAM_FAINT, "faint beam" }, { ATLAS_DOT, "dot" }, { ATLAS_OUTLINE, "ring" },
        { ATLAS_CORNER, "corner" }, { ATLAS_HANDLE, "move bar" }, { ATLAS_OVERLAY, "stats" },
        { UI_PANEL_BUTTON_ATLAS, "button" }, { UI_PANEL_COG, "settings" }, { UI_PANEL_CLOCK, "clock" },
        { UI_PANEL_KEYBOARD, "keyboard" }, { UI_PANEL_PICKER, "room grid" }, { UI_PANEL_EXIT, "exit prompt" },
        { UI_PANEL_STEREO_PICK, "3D menu" },
        { UI_PANEL_TOAST, "toast" }, { UI_PANEL_REPORT, "report" }, { UI_PANEL_HINT, "hint" },
        { UI_PANEL_KOFI, "ko-fi" }, { UI_PANEL_HOST, "host" }, { UI_PANEL_PC_LIST, "PC list" },
        { UI_PANEL_APP_LIST, "app list" },
    };
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        if (NAMES[i].slot == art) return NAMES[i].name;
    }
    return art == -2 ? "picture" : (art == -1 ? "nothing" : "other");
}

static int omArt(const XrCompositionLayerQuad* q) {
    if (q->subImage.swapchain == SCENE_VIDEO_SWAPCHAIN) return -2;
    const XrOffset2Di* o = &q->subImage.imageRect.offset;
    for (int slot = 0; slot < 64 && slot <= ATLAS_SPLASH; slot++) {
        UiRectPx r = xrAtlasRect(slot);
        if (r.w > 0 && o->x >= r.x && o->x < r.x + r.w && o->y >= r.y && o->y < r.y + r.h) return slot;
    }
    return 63;
}

static float omShape(const XrCompositionLayerQuad* q) {
    return (float)q->subImage.imageRect.extent.height / (float)q->subImage.imageRect.extent.width;
}

// The furthest corner of a w x h quad at a pose from another quad
static float omOut(const XrCompositionLayerQuad* at, float w, float h, const XrCompositionLayerQuad* in) {
    if (at->space != in->space) return 1e6f;
    float worst = 0.0f;
    for (int c = 0; c < 4; c++) {
        Vec3 v = { (c & 1 ? 0.5f : -0.5f) * w, (c & 2 ? 0.5f : -0.5f) * h, 0 };
        v = quatRotate(at->pose.orientation, v);
        Vec3 d = { v.x + at->pose.position.x - in->pose.position.x, v.y + at->pose.position.y - in->pose.position.y,
                   v.z + at->pose.position.z - in->pose.position.z };
        Vec3 x = quatRotate(in->pose.orientation, (Vec3){ 1, 0, 0 }), y = quatRotate(in->pose.orientation, (Vec3){ 0, 1, 0 });
        Vec3 z = vecCross(x, y);
        float ox = fmaxf(0.0f, fabsf(vecDot(d, x)) - in->size.width * 0.5f);
        float oy = fmaxf(0.0f, fabsf(vecDot(d, y)) - in->size.height * 0.5f), oz = vecDot(d, z);
        worst = fmaxf(worst, sqrtf(ox * ox + oy * oy + oz * oz));
    }
    return worst;
}

static int omAskedCovers(const OverlayModel* m, const XrCompositionLayerQuad* at, const XrCompositionLayerQuad* tex,
                         float w, float h) {
    for (int f = 0; f < OM_FRAMES; f++) {
        for (int i = 0; i < m->askedCount[f]; i++) {
            const XrCompositionLayerQuad* a = &m->asked[f][i];
            int sameArt = !memcmp(&a->subImage, &tex->subImage, sizeof(a->subImage));
            float dx = a->pose.position.x - at->pose.position.x, dy = a->pose.position.y - at->pose.position.y,
                  dz = a->pose.position.z - at->pose.position.z;
            int there = a->space == at->space && dx * dx + dy * dy + dz * dz < 0.02f * 0.02f;
            if ((sameArt || there) && omOut(at, w, h, a) <= OM_LINE_M) return 1;
        }
    }
    return 0;
}

static void omCount(OverlayModel* m, const char* what, float longest, const char* how) {
    int k = 0;
    while (k < m->kindCount && strcmp(m->kinds[k].what, what)) k++;
    if (k == OM_KINDS) return;
    if (k == m->kindCount) {
        m->kindCount++;
        snprintf(m->kinds[k].what, sizeof(m->kinds[k].what), "%s", what);
    }
    m->kinds[k].frames++;
    if (longest > m->kinds[k].longest) {
        m->kinds[k].longest = longest;
        snprintf(m->kinds[k].how, sizeof(m->kinds[k].how), "%s", how);
    }
}

// One frame: what was asked for (before the settle) and what went to xrEndFrame
static __attribute__((unused)) void omFrame(OverlayModel* m, const XrFrameOut* asked, const XrFrameOut* out, const char* when) {
    memmove(m->at[1], m->at[0], sizeof(m->at[0]) * OM_LATE);
    memmove(m->asked[1], m->asked[0], sizeof(m->asked[0]) * OM_LATE);
    memmove(&m->askedCount[1], &m->askedCount[0], sizeof(int) * OM_LATE);
    m->askedCount[0] = 0;
    for (uint32_t i = 0; i < asked->count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)asked->order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD) m->asked[0][m->askedCount[0]++] = *q;
    }
    int n = 0, smallNow[64] = { 0 };
    for (uint32_t i = 0; i < out->count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)out->order[i];
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD) continue;
        int small = q->size.width < 1e-4f;
        if (n < m->askedCount[0]) {
            const XrCompositionLayerQuad* a = &m->asked[0][n];
            int art = omArt(a);
            if (small && a->size.width > 1e-4f) smallNow[art < 0 ? 62 : art] = 1;
            m->partFrames += !small && (art == ATLAS_BEAM || art == ATLAS_BEAM_FAINT) && q->size.height < a->size.height * 0.99f;
        }
        m->smallQuadRun[n] = small ? m->smallQuadRun[n] + 1 : 0;
        if (m->smallQuadRun[n] > m->smallQuadWorst) m->smallQuadWorst = m->smallQuadRun[n];
        m->at[0][n].q = *q;
        m->at[0][n].set = m->at[0][n].shown = 1;
        int art = omArt(q);
        m->beamJump[n] = art == m->art[n];
        if (art != m->art[n]) {
            m->artWas[n] = m->art[n];
            m->art[n] = art;
        }
        n++;
    }
    for (int i = n; i < XR_FRAME_MAX_LAYERS; i++) {   // hidden: the overlay keeps its values
        m->at[0][i].shown = 0;
        m->smallQuadRun[i] = 0;
    }
    for (int a = 0; a < 64; a++) {
        m->smallFrames[a] += smallNow[a];
        m->smallRun[a] = smallNow[a] ? m->smallRun[a] + 1 : 0;
        m->smallRuns[a] += m->smallRun[a] == 1;
        if (m->smallRun[a] > m->smallWorst[a]) m->smallWorst[a] = m->smallRun[a];
    }
    if ((int)out->count > m->most) m->most = (int)out->count;

    int any = 0;
    for (int i = 0; i < XR_FRAME_MAX_LAYERS; i++) {
        const OmPlace* p[OM_FRAMES] = { &m->at[0][i], &m->at[1][i], &m->at[2][i] };
        if (!p[0]->set || !(p[0]->shown || p[1]->shown || p[2]->shown)) continue;
        float longest = 0.0f;
        int bt = 0, bx = 0, bw = 0, ba = 0, fresh = 0;
        for (int k = 0; k < 81; k++) {
            int t = k % 3, x = k / 3 % 3, w = k / 9 % 3, a = k / 27;
            if (!p[x]->set) continue;         // no texture yet: nothing drawn
            // an overlay SteamVR has just made: 1 m wide, square texels
            float dw = p[w]->set ? p[w]->q.size.width : 1.0f;
            float texel = p[a]->set ? p[a]->q.size.width / p[a]->q.size.height * omShape(&p[a]->q) : 1.0f;
            float dh = dw * omShape(&p[x]->q) / texel, side = fmaxf(dw, dh);
            if (side <= OM_LINE_M || side <= longest || !p[t]->set) continue;
            if (omAskedCovers(m, &p[t]->q, &p[x]->q, dw, dh)) continue;
            if (!p[w]->set || !p[a]->set) { fresh = 1; continue; }
            longest = side; bt = t; bx = x; bw = w; ba = a;
        }
        m->fresh += fresh;
        if (longest <= 0.0f) continue;
        any = 1;
        m->lines++;
        int own = p[0]->set && p[1]->set && p[2]->set && omArt(&p[1]->q) == omArt(&p[0]->q)
                && omArt(&p[2]->q) == omArt(&p[0]->q);
        char what[96], how[96];
        if (own) snprintf(what, sizeof(what), "%s: %s alone", when, omArtName(omArt(&p[0]->q)));
        else snprintf(what, sizeof(what), "%s: %s -> %s", when, omArtName(m->artWas[i]), omArtName(m->art[i]));
        snprintf(how, sizeof(how), "place %d, frames late: pose %d, texture %d, width %d, aspect %d", i, bt, bx, bw, ba);
        omCount(m, what, longest, how);
        if (longest > m->longest) m->longest = longest;
        if (own && longest > m->longestBeam) m->longestBeam = longest;
        if (!own && longest > m->longestSwap) m->longestSwap = longest;
    }
    m->lineFrames += any;
    m->frame++;
}

static __attribute__((unused)) void omPrint(const OverlayModel* m) {
    printf("overlay model: %d frames, a line possible on %d (%d places), the longest %.2f m (a place changing hands %.2f, "
           "the same quad %.2f); %d from overlays just made; at most %d layers\n", m->frame, m->lineFrames, m->lines,
           m->longest, m->longestSwap, m->longestBeam, m->fresh, m->most);
    for (int k = 0; k < m->kindCount; k++) {
        printf("  %5d x  %6.2f m  %s  (%s)\n", m->kinds[k].frames, m->kinds[k].longest, m->kinds[k].what, m->kinds[k].how);
    }
    for (int a = 0; a < 64; a++) {
        if (m->smallFrames[a]) {
            printf("  held small: %-12s %4d frames in %3d goes, %d at the longest\n", a == 62 ? "picture" : omArtName(a),
                   m->smallFrames[a], m->smallRuns[a], m->smallWorst[a]);
        }
    }
    printf("  the beam part length on %d frames; a place small for %d frames in a row at the most\n", m->partFrames,
           m->smallQuadWorst);
}
