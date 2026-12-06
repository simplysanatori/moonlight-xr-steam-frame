// Moonlight XR Native (1.4.0, lane flat-laser): the window's laser with SteamVR (flat_laser.h, flatlaser_frame).
// Native (lane flat-perf): every OpenVR call is on one thread of its own (the laser thread): it joins SteamVR, finds
// gamescope's panel and reads its shape, drains SteamVR's events, and reads the rays only while the presenter wants
// them (gamescope's pointer active, a button held, its pointer stuck on the edge) or SteamVR says its laser is over
// the panel: at most 60 a second, 20 once nothing has changed for half a second, none at all otherwise. One pose
// read a tick, an intersection only for the laser owner's ray. The newest rays are published under a lock; the
// presenter's pump only reads them. MLXR_FLAT_LASER_SYNC=1 (tests): the same work on the caller's thread. GPLv3.
#define _GNU_SOURCE // pthread_setname_np
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "flat_laser.h"
#include "flat_laser_vr.h"
#include "mlxr_log.h"

#define LASER_RAYS 2
#define LASER_HITS_LOGGED 8
#define LASER_BUTTONS_LOGGED 6
#define LASER_FIND_EVERY_MS 1000
#define LASER_SHAPE_EVERY_MS 2000
#define LASER_SHAPE_FAST_MS 200     // while mouse scale differs from window size (e.g. gamescope mode switch)
#define LASER_SHAPE_FAST_READS 5    // ... for this many unchanged reads; then every LASER_SHAPE_EVERY_MS (letterboxed)
#define LASER_NO_HIT_EVENTS 120     // gamescope's pointer events on the panel with no ray meeting it: said once
#define LASER_TICK_MS 17            // the thread's period while the rays are wanted (about 60 a second)
#define LASER_SLOW_TICK_MS 50       // ... once they haven't changed for LASER_SAME_TICKS
#define LASER_SAME_TICKS 30
#define LASER_IDLE_MS 250           // not wanted: events drained, the panel looked for, no rays
#define LASER_WANT_MS 150           // a want from the presenter lasts this long
#define LASER_STALE_MS 100          // rays older than this are not used

// The OpenVR side, the laser thread's alone (or the caller's with MLXR_FLAT_LASER_SYNC=1)
static struct {
    int tried;                      // joining SteamVR was tried this Flat
    uint64_t handle;
    char key[96];
    int64_t nextFindMs;
    unsigned finds;
    int findSaid;
    float msW, msH;
    int shapeWinW, shapeWinH;
    int64_t nextShapeMs;
    int shapeSaid;
    int shapeSame;                  // reads in a row that found the same shape
    int sameTicks;
    FlvrRay last[LASER_RAYS];
    int lastN;
} V;

// Between the two, under S.lock
static struct {
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_t thread;
    int running, quit;
    // presenter -> thread
    int64_t wantUntilMs;
    int winW, winH;
    int refind;                     // look the panel up again
    char why[64];                   // why Flat ends (the thread's last line)
    // thread -> presenter
    int state;                      // 0 not yet, 1 SteamVR joined, -1 not joined (or left)
    uint64_t handle;
    char key[96];
    float msW, msH;
    unsigned seq;                   // a new read of the rays
    int64_t atMs;
    int n;
    FlvrRay rays[LASER_RAYS];
    uint32_t primary;
    int hover;
    int64_t hoverTrueMs;            // native (lane flat-click): SteamVR last said its laser is over the panel (0 never)
    // native (lane flatfix2): for the pad's keyboard button, laser mode or gamepad mode (xr/flat_padkb.h)
    int64_t gripMs;                 // SteamVR's events said a grip went down (0 never)
    int64_t pointerMs;              // gamescope's pointer moved or clicked over the window (0 never)
    unsigned grips;                 // grip presses since the last stats
    // counts for the stats line (taken by flatlaser_take_stats)
    unsigned ticks, rayReads, intersections, events;
    int64_t worstMs;                // the longest tick's OpenVR calls
} S = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER };

static int64_t monoMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static struct {
    int envRead;
    int disabled, vDown, allowPose, checkOn, sync;
    int started;                    // the thread started (or sync's first tick) this Flat
    unsigned seenSeq;
    int fitSaid;
    FlatLaserPick pick;
    FlatLaserFollow follow;
    FlatLaserCheck check;
    int vFlip;                      // the check found v counts the other way: kept through later size changes
    float checkMsW, checkMsH;
    int checkWinW, checkWinH;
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
    e = getenv("MLXR_FLAT_LASER_SYNC");
    L.sync = e && strcmp(e, "1") == 0;
    if (L.disabled) MLOG_I("flat laser: off (MLXR_FLAT_LASER=0): gamescope's pointer, corrected, as before");
}

static void resetFlat(void) {
    L.started = 0;
    L.seenSeq = 0;
    L.fitSaid = 0;
    flatlaser_pick_reset(&L.pick);
    memset(&L.follow, 0, sizeof(L.follow));
    memset(&L.check, 0, sizeof(L.check));
    L.vFlip = 0;
    L.checkMsW = L.checkMsH = 0;
    L.checkWinW = L.checkWinH = 0;
    L.hitsLogged = L.buttonsLogged = 0;
    L.noHitEvents = L.hits = 0;
    L.noHitSaid = 0;
    L.hoverWorks = 0;
    L.lastX = L.lastY = -1;
    L.prevX = L.prevY = -1;
    L.prevMs = 0;
    memset(&V, 0, sizeof(V));
    pthread_mutex_lock(&S.lock);
    S.quit = 0;
    S.wantUntilMs = 0;
    S.refind = 0;
    S.why[0] = 0;
    S.state = 0;
    S.handle = 0;
    S.key[0] = 0;
    S.msW = S.msH = 0;
    S.seq = 0;
    S.atMs = 0;
    S.hoverTrueMs = 0;
    S.gripMs = S.pointerMs = 0;
    S.n = 0;
    S.ticks = S.rayReads = S.intersections = S.events = S.grips = 0;
    S.worstMs = 0;
    pthread_mutex_unlock(&S.lock);
}

// gamescope's overlay for this app: valve.steam.desktopgame.<app id> (its PerAppId virtual connectors; the app id is
// the window's STEAM_GAME, which is Steam's SteamAppId for this process)
static void findOverlay(int64_t now) {
    if (now < V.nextFindMs) return;
    V.nextFindMs = now + LASER_FIND_EVERY_MS;
    V.finds++;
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
            V.handle = h;
            snprintf(V.key, sizeof(V.key), "%s", keys[i]);
            MLOG_I("flat laser: gamescope's panel is overlay %s (handle 0x%llx), found at try %u", V.key,
                   (unsigned long long)h, V.finds);
            V.nextShapeMs = 0;
            return;
        }
        s += (size_t)snprintf(said + s, s < sizeof(said) ? sizeof(said) - s : 0, "%s%s: %s", s ? "; " : "", keys[i], err);
        if (s >= sizeof(said)) s = sizeof(said) - 1;
    }
    if (!V.findSaid || V.finds % 30 == 0) {
        // The app id gamescope may have used when this process has none of its own (a window without STEAM_GAME)
        uint64_t h0 = 0;
        char err0[96] = "";
        int zero = flvr_find("valve.steam.desktopgame.0", &h0, err0, sizeof(err0));
        MLOG_I("flat laser: gamescope's panel not found yet (try %u; %s; valve.steam.desktopgame.0: %s); asked again "
               "each second", V.finds, nk ? said : "no SteamAppId, no MLXR_FLAT_LASER_KEY", zero ? "there, not used" : err0);
        V.findSaid = 1;
    }
}

static void readShape(int winW, int winH, int64_t now) {
    if (now < V.nextShapeMs && winW == V.shapeWinW && winH == V.shapeWinH) return;
    float mw = 0, mh = 0, b[4] = { 0, 0, 1, 1 };
    char err[96] = "";
    int ok = flvr_shape(V.handle, &mw, &mh, b, err, sizeof(err)) == 0;
    int changed = mw != V.msW || mh != V.msH || winW != V.shapeWinW || winH != V.shapeWinH;
    if (!ok) mw = mh = 0;
    if (changed || !V.shapeSaid)
        MLOG_I("flat laser: the panel's mouse scale %s%.0fx%.0f, texture bounds %.3f,%.3f..%.3f,%.3f%s%s; window %dx%d",
               ok ? "" : "unread, ", mw, mh, b[0], b[1], b[2], b[3], err[0] ? ": " : "", err, winW, winH);
    V.shapeSaid = 1;
    V.shapeSame = changed ? 0 : V.shapeSame + 1;
    V.msW = mw;
    V.msH = mh;
    V.shapeWinW = winW;
    V.shapeWinH = winH;
    int matched = ok && fabsf(mw - (float)winW) <= 1.0f && fabsf(mh - (float)winH) <= 1.0f;
    int settled = matched || V.shapeSame >= LASER_SHAPE_FAST_READS;
    V.nextShapeMs = now + (settled ? LASER_SHAPE_EVERY_MS : LASER_SHAPE_FAST_MS);
}

// ---- the laser thread's work (or the caller's with MLXR_FLAT_LASER_SYNC=1) ----

// Joins SteamVR once a Flat, drains its events, finds the panel and reads its shape. 1 while it is up.
static int laserTickSide(int64_t now) {
    pthread_mutex_lock(&S.lock);
    int winW = S.winW, winH = S.winH, refind = S.refind;
    S.refind = 0;
    pthread_mutex_unlock(&S.lock);
    if (!V.tried) {
        V.tried = 1;
        char why[256] = "";
        int ok = flvr_init(why, sizeof(why)) == 0;
        if (!ok) MLOG_I("flat laser: SteamVR not joined (%s): gamescope's pointer, corrected, as before", why);
        else
            MLOG_I("flat laser: SteamVR %s joined as a background app%s%s; v counts from the %s%s%s%s", flvr_runtime(),
                   why[0] ? "; " : "", why, L.vDown ? "top (MLXR_FLAT_LASER_V=down)" : "bottom",
                   L.allowPose ? "; controllers without a tip point along their pose (MLXR_FLAT_LASER_RAY=pose)" : "",
                   L.checkOn ? "" : "; no check against gamescope's pointer (MLXR_FLAT_LASER_CHECK=0)",
                   L.sync ? "; on the caller's thread (MLXR_FLAT_LASER_SYNC=1)"
                          : "; its own thread reads SteamVR, at most 60 times a second and only while the laser is used");
        pthread_mutex_lock(&S.lock);
        S.state = ok ? 1 : -1;
        pthread_mutex_unlock(&S.lock);
    }
    if (!flvr_up()) return 0;
    int quit = 0;
    FlvrEvents fe;
    int ev = flvr_pump_events(&quit, &fe);
    // Native (lane flatfix2): each event type's first sighting (what SteamVR tells a background app), and the grips
    for (int i = 0; i < fe.newTypes; i++)
        MLOG_I("flat laser: SteamVR event %s (%u) seen for the first time", flvr_event_name(fe.newType[i]), fe.newType[i]);
    if (fe.gripPresses) {
        MLOG_I("flat laser: a grip press (device %u%s): laser or gamepad mode may have switched; the pad's Y is the "
               "PC's until gamescope's pointer moves again", fe.gripDevice, fe.gripPresses > 1 ? ", more than one" : "");
        pthread_mutex_lock(&S.lock);
        S.gripMs = now;
        S.grips += (unsigned)fe.gripPresses;
        pthread_mutex_unlock(&S.lock);
    }
    if (quit) {
        flvr_shutdown();
        MLOG_I("flat laser: SteamVR asked its apps to quit: left it (gamescope's pointer, corrected, from now on)");
        pthread_mutex_lock(&S.lock);
        S.state = -1;
        S.handle = 0;
        pthread_mutex_unlock(&S.lock);
        return 0;
    }
    if (refind) {
        V.handle = 0;
        V.nextFindMs = 0;
    }
    if (!V.handle) findOverlay(now);
    if (V.handle && winW > 0 && winH > 0) readShape(winW, winH, now);
    pthread_mutex_lock(&S.lock);
    S.events += (unsigned)ev;
    S.handle = V.handle;
    snprintf(S.key, sizeof(S.key), "%s", V.key);
    S.msW = V.msW;
    S.msH = V.msH;
    pthread_mutex_unlock(&S.lock);
    return V.handle != 0;
}

// The rays read once and published; returns 1 when they changed since the last read
static int laserTickRays(int64_t now) {
    FlvrRay rays[LASER_RAYS];
    uint32_t primary = 0xFFFFFFFFu;
    int hover = 0;
    int n = flvr_rays(V.handle, rays, LASER_RAYS, &primary, &hover, L.allowPose, 1);
    unsigned asked = 0;
    for (int i = 0; i < n; i++) asked += (unsigned)rays[i].asked;
    int changed = n != V.lastN;
    for (int i = 0; i < n && !changed; i++)
        changed = rays[i].hit != V.last[i].hit || rays[i].device != V.last[i].device
                  || (rays[i].hit && (fabsf(rays[i].u - V.last[i].u) > 0.0002f || fabsf(rays[i].v - V.last[i].v) > 0.0002f));
    memcpy(V.last, rays, sizeof(rays));
    V.lastN = n;
    pthread_mutex_lock(&S.lock);
    memcpy(S.rays, rays, sizeof(rays));
    S.n = n;
    S.primary = primary;
    S.hover = hover;
    if (hover) S.hoverTrueMs = now;
    S.atMs = now;
    S.seq++;
    S.rayReads++;
    S.intersections += asked;
    pthread_mutex_unlock(&S.lock);
    return changed;
}

static void* laserThread(void* arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "flat-laser");
    int64_t hoverUntil = 0;
    for (;;) {
        int64_t t0 = monoMs();
        int up = laserTickSide(t0);
        pthread_mutex_lock(&S.lock);
        int quit = S.quit, state = S.state;
        int want = up && (S.wantUntilMs > t0 || hoverUntil > t0);
        pthread_mutex_unlock(&S.lock);
        if (quit || state < 0) break;
        int period = LASER_IDLE_MS;
        if (want) {
            if (laserTickRays(t0)) V.sameTicks = 0;
            else V.sameTicks++;
            pthread_mutex_lock(&S.lock);
            // SteamVR's laser on the panel: kept reading while the presenter wants the rays or they still change
            // (a laser resting on the panel goes idle after LASER_WANT_MS; gamescope's next event wakes it)
            if (S.hover && (S.wantUntilMs > t0 || V.sameTicks == 0)) hoverUntil = t0 + LASER_WANT_MS;
            pthread_mutex_unlock(&S.lock);
            period = V.sameTicks >= LASER_SAME_TICKS ? LASER_SLOW_TICK_MS : LASER_TICK_MS;
        }
        else {
            V.sameTicks = 0;
            // Native (lane flat-click): idle, only whether SteamVR's laser is over the panel (one call, no pose read),
            // for the pad's keyboard button
            if (up && V.handle && flvr_hover(V.handle)) {
                pthread_mutex_lock(&S.lock);
                S.hoverTrueMs = t0;
                pthread_mutex_unlock(&S.lock);
            }
        }
        int64_t spent = monoMs() - t0;
        pthread_mutex_lock(&S.lock);
        S.ticks++;
        if (spent > S.worstMs) S.worstMs = spent;
        // until the period is over, a new want (from idle) or quit
        int64_t until = t0 + period;
        while (!S.quit) {
            int64_t now = monoMs();
            if (now >= until) break;
            if (!want && S.wantUntilMs > now) break;
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            int64_t ns = ts.tv_nsec + (until - now) * 1000000LL;
            ts.tv_sec += (time_t)(ns / 1000000000LL);
            ts.tv_nsec = (long)(ns % 1000000000LL);
            pthread_cond_timedwait(&S.wake, &S.lock, &ts);
        }
        quit = S.quit;
        pthread_mutex_unlock(&S.lock);
        if (quit) break;
    }
    if (flvr_up()) {
        flvr_shutdown();
        pthread_mutex_lock(&S.lock);
        char why[64];
        snprintf(why, sizeof(why), "%s", S.why[0] ? S.why : "?");
        pthread_mutex_unlock(&S.lock);
        MLOG_I("flat laser: SteamVR left (%s; %u hits)", why, L.hits);
    }
    return NULL;
}

int flatlaser_frame(const FlatLaserInput* in, int64_t nowMs, int* x, int* y) {
    readEnv();
    if (L.disabled || in->winW <= 0 || in->winH <= 0) return 0;
    if (!L.started) {
        resetFlat();
        L.started = 1;
        pthread_mutex_lock(&S.lock);
        S.winW = in->winW;
        S.winH = in->winH;
        pthread_mutex_unlock(&S.lock);
        if (!L.sync) {
            if (pthread_create(&S.thread, NULL, laserThread, NULL) == 0) S.running = 1;
            else MLOG_W("flat laser: its thread could not start: gamescope's pointer, corrected, as before");
        }
    }
    pthread_mutex_lock(&S.lock);
    S.winW = in->winW;
    S.winH = in->winH;
    // Native (lane flatfix2): gamescope's pointer moves (or clicks) only while SteamVR's laser mouse is on: laser mode
    if (in->activity) S.pointerMs = monoMs();
    pthread_mutex_unlock(&S.lock);
    if (L.sync && !laserTickSide(nowMs)) return 0;
    pthread_mutex_lock(&S.lock);
    int state = S.state;
    uint64_t handle = S.handle;
    float msW = S.msW, msH = S.msH;
    char key[96];
    snprintf(key, sizeof(key), "%s", S.key);
    pthread_mutex_unlock(&S.lock);
    if (state <= 0 || !handle) return 0;
    // A mouse scale read as 0 (unread for a moment) is a blip, not a new size: the last one read stays, and so
    // does the check's verdict
    if ((msW <= 0 || msH <= 0) && L.checkMsW > 0 && L.checkMsH > 0) {
        msW = L.checkMsW;
        msH = L.checkMsH;
    }
    if (msW != L.checkMsW || msH != L.checkMsH || in->winW != L.checkWinW || in->winH != L.checkWinH) {
        if (L.checkWinW > 0) {
            if (L.check.state != FLATLASER_CHECKING)
                MLOG_I("flat laser: panel or window size changed (%.0fx%.0f / %dx%d): checking again",
                       msW, msH, in->winW, in->winH);
            memset(&L.check, 0, sizeof(L.check));
            L.fitSaid = 0;
            L.hitsLogged = 0;
            L.prevX = L.prevY = -1;
        }
        L.checkMsW = msW;
        L.checkMsH = msH;
        L.checkWinW = in->winW;
        L.checkWinH = in->winH;
    }
    if (L.check.state == FLATLASER_DISAGREES) return 0;

    int edge = in->rawX >= 0 && (in->rawY >= in->winH - 1 || in->rawX <= 0 || in->rawX >= in->winW - 1);
    if (!flatlaser_follow(&L.follow, in->activity, in->held, edge, nowMs)) return 0;

    // The rays wanted: the thread reads them (woken from idle); this pump takes the newest it has
    if (L.sync) {
        S.wantUntilMs = nowMs + LASER_WANT_MS;
        laserTickRays(nowMs);
    }
    pthread_mutex_lock(&S.lock);
    int64_t wakeAt = monoMs();
    int wasIdle = S.wantUntilMs <= wakeAt;
    if (!L.sync) S.wantUntilMs = wakeAt + LASER_WANT_MS;
    if (wasIdle) pthread_cond_signal(&S.wake);
    unsigned seq = S.seq;
    int64_t at = S.atMs;
    int n = S.n;
    memcpy(L.rays, S.rays, sizeof(L.rays));
    uint32_t primary = S.primary;
    int hover = S.hover;
    pthread_mutex_unlock(&S.lock);
    // none read yet, or too old (the thread was idle): the next pump has them
    if (!seq || (L.sync ? nowMs : wakeAt) - at > LASER_STALE_MS) return 0;
    // nothing new since the last pump and nothing from gamescope: nothing to do
    if (seq == L.seenSeq && !in->activity && !in->buttonEvent) return 0;
    L.seenSeq = seq;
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
                   L.noHitEvents, key, n ? rays : "no hand controllers", L.hits);
            pthread_mutex_lock(&S.lock);
            S.refind = 1;
            S.handle = 0;
            pthread_mutex_unlock(&S.lock);
        }
        return 0;
    }
    L.noHitEvents = 0;
    L.hits++;
    const FlvrRay* r = &L.rays[idx];
    int vDown = L.vDown ^ L.vFlip;
    int px = 0, py = 0;
    int where = flatlaser_uv_to_window(r->u, r->v, vDown, msW, msH, in->winW, in->winH, &px, &py);
    if (!where) {
        if (!L.fitSaid)
            MLOG_W("flat laser: the panel's mouse scale %.0fx%.0f fits neither the window %dx%d's shape nor around it: "
                   "gamescope's pointer is used", msW, msH, in->winW, in->winH);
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
        flatlaser_uv_to_window(r->u, r->v, !vDown, msW, msH, in->winW, in->winH, &qx, &qy);
        int st = flatlaser_check_add(&L.check, px, py, qy, in->fixX, in->fixY, tol);
        if (st >= 0) {
            MLOG_I("flat laser: checked against gamescope's pointer where it is right: %d of %d agree, %d with v the "
                   "other way (within %d px): %s", L.check.agree, L.check.n, L.check.agreeFlipped, tol,
                   st == FLATLASER_CONFIRMED ? "the laser's pointer is used"
                   : st == FLATLASER_FLIPPED ? "v counts the other way from now on"
                                             : "they disagree: gamescope's pointer, corrected, is used from now on");
            if (st == FLATLASER_DISAGREES) return 0;
            if (st == FLATLASER_FLIPPED) {
                // checked with the flip so far: a second flip undoes it
                L.vFlip ^= 1;
                flatlaser_uv_to_window(r->u, r->v, !vDown, msW, msH, in->winW, in->winH, &px, &py);
            }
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
    if (S.running) {
        pthread_mutex_lock(&S.lock);
        S.quit = 1;
        snprintf(S.why, sizeof(S.why), "%s", why);
        pthread_cond_broadcast(&S.wake);
        pthread_mutex_unlock(&S.lock);
        pthread_join(S.thread, NULL);
        S.running = 0;
    }
    else if (flvr_up()) {
        flvr_shutdown();   // MLXR_FLAT_LASER_SYNC=1: the caller's thread is the OpenVR one
        MLOG_I("flat laser: SteamVR left (%s; %u hits)", why, L.hits);
    }
    L.started = 0;
}

int64_t flatlaser_hover_ago(void) {
    int64_t now = monoMs();
    pthread_mutex_lock(&S.lock);
    int64_t ago = S.state <= 0 || !S.handle ? -1 : S.hoverTrueMs ? now - S.hoverTrueMs : FLATLASER_HOVER_NEVER;
    pthread_mutex_unlock(&S.lock);
    return ago < -1 ? 0 : ago;
}

void flatlaser_mode_ages(int64_t* hoverAgoMs, int64_t* pointerAgoMs, int64_t* gripAgoMs) {
    int64_t now = monoMs();
    pthread_mutex_lock(&S.lock);
    int up = S.state > 0 && S.handle;
    int64_t hover = !up ? -1 : S.hoverTrueMs ? now - S.hoverTrueMs : FLATLASER_HOVER_NEVER;
    int64_t pointer = S.pointerMs ? now - S.pointerMs : -1;
    int64_t grip = S.gripMs ? now - S.gripMs : -1;
    pthread_mutex_unlock(&S.lock);
    if (hoverAgoMs) *hoverAgoMs = hover < -1 ? 0 : hover;
    if (pointerAgoMs) *pointerAgoMs = pointer < -1 ? 0 : pointer;
    if (gripAgoMs) *gripAgoMs = grip < -1 ? 0 : grip;
}

void flatlaser_take_stats(FlatLaserStats* st) {
    memset(st, 0, sizeof(*st));
    pthread_mutex_lock(&S.lock);
    st->ticks = S.ticks;
    st->rayReads = S.rayReads;
    st->intersections = S.intersections;
    st->events = S.events;
    st->grips = S.grips;
    st->worstMs = S.worstMs;
    st->joined = S.state;
    S.ticks = S.rayReads = S.intersections = S.events = S.grips = 0;
    S.worstMs = 0;
    pthread_mutex_unlock(&S.lock);
}
