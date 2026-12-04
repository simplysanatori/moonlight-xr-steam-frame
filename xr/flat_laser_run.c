// Moonlight XR Native (1.4.0, lane flat-laser): the window's laser with SteamVR (flat_laser.h, flatlaser_frame).
// GPLv3.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flat_laser.h"
#include "flat_laser_vr.h"
#include "mlxr_log.h"

#define LASER_RAYS 2
#define LASER_HITS_LOGGED 8
#define LASER_BUTTONS_LOGGED 6
#define LASER_FIND_EVERY_MS 1000
#define LASER_SHAPE_EVERY_MS 2000
#define LASER_NO_HIT_EVENTS 120     // gamescope's pointer events on the panel with no ray meeting it: said once

static struct {
    int envRead;
    int disabled, vDown, allowPose, checkOn;
    int tried;                      // joining SteamVR was tried this Flat
    uint64_t handle;
    char key[96];
    int64_t nextFindMs;
    unsigned finds;
    int findSaid;
    float msW, msH;
    int shapeWinW, shapeWinH;
    int64_t nextShapeMs;
    int shapeSaid, fitSaid;
    FlatLaserPick pick;
    FlatLaserFollow follow;
    FlatLaserCheck check;
    unsigned hitsLogged, buttonsLogged;
    unsigned noHitEvents, hits;
    int noHitSaid;
    int hoverWorks;                 // IsHoverTargetOverlay said yes once: from then on it says when the laser left
    int lastX, lastY;
    int prevX, prevY;               // the laser's point at the last pump that had one
    int64_t prevMs;
    FlvrRay rays[LASER_RAYS];
    FlatLaserRay picks[LASER_RAYS];
} L;

static const char* originName(int o) {
    return o == FLVR_ORIGIN_TIP ? "tip" : o == FLVR_ORIGIN_AIM ? "openxr_aim" : o == FLVR_ORIGIN_POSE ? "pose -Z" : "none";
}

static void readEnv(void) {
    if (L.envRead) return;
    L.envRead = 1;
    const char* e = getenv("MLXR_FLAT_LASER");
    L.disabled = e && strcmp(e, "0") == 0;
    e = getenv("MLXR_FLAT_LASER_V");
    L.vDown = e && strcmp(e, "down") == 0;
    e = getenv("MLXR_FLAT_LASER_RAY");
    L.allowPose = e && strcmp(e, "pose") == 0;
    e = getenv("MLXR_FLAT_LASER_CHECK");
    L.checkOn = !(e && strcmp(e, "0") == 0);
    if (L.disabled) MLOG_I("flat laser: off (MLXR_FLAT_LASER=0): gamescope's pointer, corrected, as before");
}

static void resetFlat(void) {
    L.tried = 0;
    L.handle = 0;
    L.key[0] = 0;
    L.nextFindMs = 0;
    L.finds = 0;
    L.findSaid = 0;
    L.msW = L.msH = 0;
    L.shapeWinW = L.shapeWinH = 0;
    L.nextShapeMs = 0;
    L.shapeSaid = L.fitSaid = 0;
    flatlaser_pick_reset(&L.pick);
    memset(&L.follow, 0, sizeof(L.follow));
    memset(&L.check, 0, sizeof(L.check));
    L.hitsLogged = L.buttonsLogged = 0;
    L.noHitEvents = L.hits = 0;
    L.noHitSaid = 0;
    L.hoverWorks = 0;
    L.lastX = L.lastY = -1;
    L.prevX = L.prevY = -1;
    L.prevMs = 0;
}

// gamescope's overlay for this app: valve.steam.desktopgame.<app id> (its PerAppId virtual connectors; the app id is
// the window's STEAM_GAME, which is Steam's SteamAppId for this process)
static void findOverlay(int64_t now) {
    if (now < L.nextFindMs) return;
    L.nextFindMs = now + LASER_FIND_EVERY_MS;
    L.finds++;
    char keys[3][96];
    int nk = 0;
    const char* named = getenv("MLXR_FLAT_LASER_KEY");
    if (named && *named) snprintf(keys[nk++], sizeof(keys[0]), "%s", named);
    const char* app = getenv("SteamAppId");
    unsigned long long appId = app && *app ? strtoull(app, NULL, 10) : 0;
    if (appId) snprintf(keys[nk++], sizeof(keys[0]), "valve.steam.desktopgame.%llu", appId);
    // A non-Steam shortcut's SteamGameId carries its app id in the top 32 bits
    const char* game = getenv("SteamGameId");
    unsigned long long gameId = game && *game ? strtoull(game, NULL, 10) : 0;
    if ((gameId >> 32) && (gameId >> 32) != appId)
        snprintf(keys[nk++], sizeof(keys[0]), "valve.steam.desktopgame.%llu", gameId >> 32);
    char said[512] = "";
    size_t s = 0;
    for (int i = 0; i < nk; i++) {
        uint64_t h = 0;
        char err[96] = "";
        if (flvr_find(keys[i], &h, err, sizeof(err))) {
            L.handle = h;
            snprintf(L.key, sizeof(L.key), "%s", keys[i]);
            MLOG_I("flat laser: gamescope's panel is overlay %s (handle 0x%llx), found at try %u", L.key,
                   (unsigned long long)h, L.finds);
            L.nextShapeMs = 0;
            return;
        }
        s += (size_t)snprintf(said + s, s < sizeof(said) ? sizeof(said) - s : 0, "%s%s: %s", s ? "; " : "", keys[i], err);
        if (s >= sizeof(said)) s = sizeof(said) - 1;
    }
    if (!L.findSaid || L.finds % 30 == 0) {
        // The app id gamescope may have used when this process has none of its own (a window without STEAM_GAME)
        uint64_t h0 = 0;
        char err0[96] = "";
        int zero = flvr_find("valve.steam.desktopgame.0", &h0, err0, sizeof(err0));
        MLOG_I("flat laser: gamescope's panel not found yet (try %u; %s; valve.steam.desktopgame.0: %s); asked again "
               "each second", L.finds, nk ? said : "no SteamAppId, no MLXR_FLAT_LASER_KEY", zero ? "there, not used" : err0);
        L.findSaid = 1;
    }
}

static void readShape(const FlatLaserInput* in, int64_t now) {
    if (now < L.nextShapeMs && in->winW == L.shapeWinW && in->winH == L.shapeWinH) return;
    L.nextShapeMs = now + LASER_SHAPE_EVERY_MS;
    float mw = 0, mh = 0, b[4] = { 0, 0, 1, 1 };
    char err[96] = "";
    int ok = flvr_shape(L.handle, &mw, &mh, b, err, sizeof(err)) == 0;
    int changed = mw != L.msW || mh != L.msH || in->winW != L.shapeWinW || in->winH != L.shapeWinH;
    if (!ok) mw = mh = 0;
    if (changed || !L.shapeSaid)
        MLOG_I("flat laser: the panel's mouse scale %s%.0fx%.0f, texture bounds %.3f,%.3f..%.3f,%.3f%s%s; window %dx%d",
               ok ? "" : "unread, ", mw, mh, b[0], b[1], b[2], b[3], err[0] ? ": " : "", err, in->winW, in->winH);
    L.shapeSaid = 1;
    L.msW = mw;
    L.msH = mh;
    L.shapeWinW = in->winW;
    L.shapeWinH = in->winH;
}

int flatlaser_frame(const FlatLaserInput* in, int64_t nowMs, int* x, int* y) {
    readEnv();
    if (L.disabled || in->winW <= 0 || in->winH <= 0) return 0;
    if (!L.tried) {
        resetFlat();
        L.tried = 1;
        char why[256] = "";
        if (flvr_init(why, sizeof(why)) != 0) {
            MLOG_I("flat laser: SteamVR not joined (%s): gamescope's pointer, corrected, as before", why);
            return 0;
        }
        MLOG_I("flat laser: SteamVR %s joined as a background app%s%s; v counts from the %s%s%s", flvr_runtime(),
               why[0] ? "; " : "", why, L.vDown ? "top (MLXR_FLAT_LASER_V=down)" : "bottom",
               L.allowPose ? "; controllers without a tip point along their pose (MLXR_FLAT_LASER_RAY=pose)" : "",
               L.checkOn ? "" : "; no check against gamescope's pointer (MLXR_FLAT_LASER_CHECK=0)");
    }
    if (!flvr_up()) return 0;
    if (!L.handle) findOverlay(nowMs);
    if (!L.handle) return 0;
    readShape(in, nowMs);
    if (L.check.state == FLATLASER_DISAGREES) return 0;

    int edge = in->rawX >= 0 && (in->rawY >= in->winH - 1 || in->rawX <= 0 || in->rawX >= in->winW - 1);
    if (!flatlaser_follow(&L.follow, in->activity, in->held, edge, nowMs)) return 0;

    uint32_t primary = 0xFFFFFFFFu;
    int hover = 0;
    int n = flvr_rays(L.handle, L.rays, LASER_RAYS, &primary, &hover, L.allowPose);
    if (hover && !L.hoverWorks) {
        L.hoverWorks = 1;
        MLOG_I("flat laser: SteamVR says when its laser is over gamescope's panel (IsHoverTargetOverlay): between "
               "gamescope's events the laser is followed only while it is");
    }
    for (int i = 0; i < n; i++) {
        L.picks[i].device = L.rays[i].device;
        L.picks[i].hit = L.rays[i].hit;
        L.picks[i].u = L.rays[i].u;
        L.picks[i].v = L.rays[i].v;
        L.picks[i].trigger = L.rays[i].trigger;
    }
    int idx = flatlaser_pick(&L.pick, L.picks, n, primary, nowMs);
    // Between gamescope's events, a ray on the panel while SteamVR's laser is on something else (its keyboard in
    // front, say) moves nothing
    if (idx >= 0 && L.hoverWorks && !hover && !in->activity && !in->held) idx = -1;
    flatlaser_follow_result(&L.follow, idx >= 0, in->held);

    if (in->buttonEvent && L.buttonsLogged < LASER_BUTTONS_LOGGED) {
        L.buttonsLogged++;
        MLOG_I("flat laser: button %u: gamescope's pointer %d,%d (corrected %d,%d), the laser %s", L.buttonsLogged,
               in->rawX, in->rawY, in->fixX, in->fixY, idx >= 0 ? "on the panel" : "off it (gamescope's is used)");
    }
    if (idx < 0) {
        // gamescope says the laser is on its panel and no ray meets it: a ray from elsewhere, a stale handle, or
        // ComputeOverlayIntersection refused for another process's overlay (it says only yes or no)
        if (in->rawFresh && ++L.noHitEvents >= LASER_NO_HIT_EVENTS && !L.noHitSaid) {
            L.noHitSaid = 1;
            char rays[160] = "";
            size_t s = 0;
            for (int i = 0; i < n && s < sizeof(rays); i++)
                s += (size_t)snprintf(rays + s, sizeof(rays) - s, "%s%s %u from its %s", i ? ", " : "",
                                      L.rays[i].role == 1 ? "left" : "right", L.rays[i].device, originName(L.rays[i].origin));
            MLOG_W("flat laser: %u of gamescope's pointer events and no controller's ray meets %s (%s; %u hits so far): "
                   "gamescope's pointer, corrected, is used; the overlay is looked up again",
                   L.noHitEvents, L.key, n ? rays : "no hand controllers", L.hits);
            L.handle = 0;
            L.nextFindMs = 0;
        }
        return 0;
    }
    L.noHitEvents = 0;
    L.hits++;
    const FlvrRay* r = &L.rays[idx];
    int vDown = L.vDown ^ (L.check.state == FLATLASER_FLIPPED);
    int px = 0, py = 0;
    int where = flatlaser_uv_to_window(r->u, r->v, vDown, L.msW, L.msH, in->winW, in->winH, &px, &py);
    if (!where) {
        if (!L.fitSaid)
            MLOG_W("flat laser: the panel's mouse scale %.0fx%.0f fits neither the window %dx%d's shape nor around it: "
                   "gamescope's pointer is used", L.msW, L.msH, in->winW, in->winH);
        L.fitSaid = 1;
        return 0;
    }
    if (L.hitsLogged < LASER_HITS_LOGGED) {
        L.hitsLogged++;
        MLOG_I("flat laser: hit %u: %s controller %u (ray from its %s%s) uv %.4f,%.4f at %.2f m -> window %d,%d%s; "
               "gamescope's pointer %d,%d (corrected %d,%d)%s", L.hitsLogged, r->role == 1 ? "left" : "right",
               r->device, originName(r->origin), r->device == primary ? ", SteamVR's laser" : "", r->u, r->v, r->dist,
               px, py, where == 2 ? " (off the window, held at its edge)" : "", in->rawX, in->rawY, in->fixX, in->fixY,
               in->rawFresh ? "" : " (not moved this pump)");
    }
    // The check, where gamescope's pointer reaches (not held at the window's edge), while the laser moves slowly
    // (gamescope's event trails the pose read here by a frame or so)
    int tol = in->winW / 40 > 32 ? in->winW / 40 : 32;
    int slow = L.prevX >= 0 && nowMs - L.prevMs <= 100 && abs(px - L.prevX) <= tol / 2 && abs(py - L.prevY) <= tol / 2;
    L.prevX = px;
    L.prevY = py;
    L.prevMs = nowMs;
    if (L.checkOn && L.check.state == FLATLASER_CHECKING && in->rawFresh && in->fixX >= 0 && !edge && where == 1 && slow) {
        int qx = 0, qy = 0;
        flatlaser_uv_to_window(r->u, r->v, !vDown, L.msW, L.msH, in->winW, in->winH, &qx, &qy);
        int st = flatlaser_check_add(&L.check, px, py, qy, in->fixX, in->fixY, tol);
        if (st >= 0) {
            MLOG_I("flat laser: checked against gamescope's pointer where it is right: %d of %d agree, %d with v the "
                   "other way (within %d px): %s", L.check.agree, L.check.n, L.check.agreeFlipped, tol,
                   st == FLATLASER_CONFIRMED ? "the laser's pointer is used"
                   : st == FLATLASER_FLIPPED ? "v counts the other way from now on"
                                             : "they disagree: gamescope's pointer, corrected, is used from now on");
            if (st == FLATLASER_DISAGREES) return 0;
            if (st == FLATLASER_FLIPPED) flatlaser_uv_to_window(r->u, r->v, !vDown, L.msW, L.msH, in->winW, in->winH, &px, &py);
        }
    }
    if (!in->activity && px == L.lastX && py == L.lastY) return 0;
    L.lastX = px;
    L.lastY = py;
    *x = px;
    *y = py;
    return 1;
}

void flatlaser_end(const char* why) {
    if (flvr_up()) {
        flvr_shutdown();
        MLOG_I("flat laser: SteamVR left (%s; %u hits)", why, L.hits);
    }
    L.tried = 0;
    L.handle = 0;
}
