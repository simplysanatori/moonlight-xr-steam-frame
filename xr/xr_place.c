// Where the screen goes on its own: Follow mode (the screen stays in the world
// until the head turns past the leash, then eases after the gaze), the
// angular-size lock (pushing or pulling the held screen keeps its size in the
// view), "bring here", and the layout kept per PC and app. The arithmetic is
// xr_layout.c's; this is the glue to the context, the head and the settings
// that the session saves. GPLv3.
#include <stdlib.h>
#include <string.h>

#include "xr_depth.h"
#include "xr_native.h"

// A change to the layout has to sit this long before it is written, so a drag
// is one write and not a hundred
#define LAYOUT_DEBOUNCE_NS 750000000LL

_Static_assert(sizeof(AppLayout) == sizeof(((XrCtx*)0)->layoutSeen), "layoutSeen holds an AppLayout");

// ---- the PC and app now streaming ----------------------------------------------------------

static pthread_mutex_t g_identityLock = PTHREAD_MUTEX_INITIALIZER;
static char g_identityHost[UI_STR_MAX];
static char g_identityApp[UI_STR_MAX];
static unsigned g_identityGen;
static int g_identityOver;   // native (lane perapp-160): the stream they named is over

void xrSetStreamIdentity(const char* host, const char* app) {
    pthread_mutex_lock(&g_identityLock);
    snprintf(g_identityHost, sizeof(g_identityHost), "%s", host ? host : "");
    snprintf(g_identityApp, sizeof(g_identityApp), "%s", app ? app : "");
    g_identityGen++;
    g_identityOver = 0;
    pthread_mutex_unlock(&g_identityLock);
}

void xrStreamIdentityEnd(void) {
    pthread_mutex_lock(&g_identityLock);
    g_identityOver = 1;
    pthread_mutex_unlock(&g_identityLock);
}

// Native (lane perapp-160): the flat window (launcher/src/mlxrhandoff.cpp) and a fresh process (app/main.c) hand the
// names over before the PC has said them, so that the first frame has the app's own room and picture
void xrLookStart(Settings* s) {
    char host[UI_STR_MAX], app[UI_STR_MAX];
    pthread_mutex_lock(&g_identityLock);
    int named = g_identityGen != 0, over = g_identityOver;
    snprintf(host, sizeof(host), "%s", g_identityHost);
    snprintf(app, sizeof(app), "%s", g_identityApp);
    pthread_mutex_unlock(&g_identityLock);
    if (!named) {
        const char* pc = getenv("MLXR_STREAM_PC");
        const char* name = getenv("MLXR_STREAM_APP");
        if (pc == NULL || name == NULL || !*pc || !*name) return;
        snprintf(host, sizeof(host), "%s", pc);
        snprintf(app, sizeof(app), "%s", name);
    }
    if (over) {
        settings_look_begin(s, 0);   // the last app's may still be in force
        return;
    }
    settings_look_begin(s, settings_app_hash(host, app));
    if (s->look_app && settings_look_find(s, s->look_app)) LOGEV("look kept for this app in force from the start");
}

void xrStreamIdentityHost(char* out, size_t cap) {
    pthread_mutex_lock(&g_identityLock);
    snprintf(out, cap, "%s", g_identityHost);
    pthread_mutex_unlock(&g_identityLock);
}

uint64_t xrStreamIdentityKey(void) {
    pthread_mutex_lock(&g_identityLock);
    uint64_t key = diagStreamKey(g_identityHost, g_identityApp);
    pthread_mutex_unlock(&g_identityLock);
    return key;
}

// ---- the head ------------------------------------------------------------------------------------

// Where the head is in the local space, which is what the screen's pose is in.
// A session that is not running, or a runtime that cannot say, leaves the last
// answer marked stale.
static void locateHead(XrCtx* ctx) {
    if (!ctx->sessionRunning || ctx->viewSpace == XR_NULL_HANDLE || ctx->localSpace == XR_NULL_HANDLE) {
        return;
    }
    XrSpaceLocation head = { XR_TYPE_SPACE_LOCATION };
    ctx->headPoseValid = 0;
    if (XR_SUCCEEDED(xrLocateSpace(ctx->viewSpace, ctx->localSpace, ctx->predictedDisplayTime, &head))
            && (head.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0
            && (head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0) {
        ctx->headPose = head.pose;
        ctx->headPoseValid = 1;
    }
}

// ---- bring here ------------------------------------------------------------------------------------

// A screen locked to the head is already where you look, and a room hangs
// its picture on a wall
// Native (lane screens-160): and a split is not one placement to bring
int xrBringHereCanAct(XrCtx* ctx) {
    return ctx != NULL && !ctx->split.live && !ctx->headLockedPref && roomEffective(ctx) <= 0;
}

int xrBringScreenHere(XrCtx* ctx) {
    if (ctx == NULL || !ctx->placementValid || !ctx->headPoseValid) {
        return 0;
    }
    if (!xrBringHereCanAct(ctx)) {
        return 0;
    }
    ctx->screenPose = layoutBringHere(ctx->screenPose, ctx->headPose);
    ctx->grabMode = GRAB_NONE;
    followReset(&ctx->follow);
    ctx->poseDirty = 1;
    Vec3 d = { ctx->screenPose.position.x - ctx->headPose.position.x,
               ctx->screenPose.position.y - ctx->headPose.position.y,
               ctx->screenPose.position.z - ctx->headPose.position.z };
    LOGEV("screen brought here: %.2f m away, %.2f m wide", sqrtf(vecDot(d, d)), ctx->screenWidth);
    return 1;
}

// The bar's button: a switch between the Screen tab's Desk preset and the
// placement the screen left for it (bringSwitchNext). Desk and Cinema go
// through the Screen tab's own preset code; the way back puts the remembered
// pose, width, radius and curve back as they were. Nothing here follows the
// head: the head pose is not read.
int xrBringHereToggle(XrCtx* ctx) {
    if (ctx == NULL || !ctx->placementValid || !xrBringHereCanAct(ctx)) {
        return -1;
    }
    int next = bringSwitchNext(xrScreenPresetNow(ctx), ctx->bringBackValid);
    if (next == BRING_TO_DESK) {
        ctx->bringBackValid = 1;
        ctx->bringBackPose = ctx->screenPose;
        ctx->bringBackWidth = ctx->screenWidth;
        ctx->widthKept[SCREEN_SLOT_BACK] = ctx->widthKept[SCREEN_SLOT_SHOWN];   // native (lane picture-160)
        ctx->bringBackRadius = ctx->screenRadius;
        ctx->bringBackCurve = ctx->panelCurve;
        xrScreenApplyPreset(ctx, LAYOUT_PRESET_DESK);
    }
    else if (next == BRING_BACK) {
        ctx->screenPose = ctx->bringBackPose;
        ctx->screenWidth = ctx->bringBackWidth;
        ctx->widthKept[SCREEN_SLOT_SHOWN] = ctx->widthKept[SCREEN_SLOT_BACK];
        ctx->screenRadius = ctx->bringBackRadius;
        ctx->panelCurve = ctx->bringBackCurve;
    }
    else {
        xrScreenApplyPreset(ctx, LAYOUT_PRESET_CINEMA);
    }
    ctx->grabMode = GRAB_NONE;
    followReset(&ctx->follow);
    ctx->poseDirty = 1;
    XrVector3f p = ctx->screenPose.position;
    LOGEV("screen from the bar's Bring here: %s, %.2f m from the seat, %.2f m wide",
          next == BRING_TO_DESK ? "Desk (the placement before it remembered)"
          : next == BRING_BACK ? "back where it was" : "Cinema (nothing remembered)",
          sqrtf(p.x * p.x + p.y * p.y + p.z * p.z), ctx->screenWidth);
    return next;
}

// The remembered placement into and out of config.ini, [screen] back_*: the
// same keys and sums as the screen's own placement (xrPoseToSettings and
// xrPoseFromSettings, through a copy of the settings), back_width_cm 0 for
// none
void xrBringBackToSettings(XrCtx* ctx, Settings* s) {
    if (!ctx->bringBackValid) {
        s->screen_back_distance_cm = s->screen_back_height_cm = s->screen_back_azimuth_deg = 0;
        s->screen_back_tilt_deg = s->screen_back_rotate_deg = s->screen_back_curve = s->screen_back_width_cm = 0;
        return;
    }
    Settings* tmp = malloc(sizeof(Settings));
    if (tmp == NULL) {
        return;
    }
    *tmp = *s;
    float pose[POSE_VALUES] = {
        ctx->bringBackPose.position.x, ctx->bringBackPose.position.y, ctx->bringBackPose.position.z,
        ctx->bringBackPose.orientation.x, ctx->bringBackPose.orientation.y, ctx->bringBackPose.orientation.z,
        ctx->bringBackPose.orientation.w, xrScreenSize(ctx, SCREEN_SLOT_BACK), ctx->bringBackRadius,
        ctx->bringBackCurve
    };
    xrPoseToSettings(pose, ctx->bringBackCurve >= 0.0f ? ctx->bringBackCurve : ctx->prefCurvature, tmp);
    s->screen_back_distance_cm = tmp->screen_distance_cm;
    s->screen_back_height_cm = tmp->screen_height_cm;
    s->screen_back_azimuth_deg = tmp->screen_azimuth_deg;
    s->screen_back_tilt_deg = tmp->screen_tilt_deg;
    s->screen_back_rotate_deg = tmp->screen_rotate_deg;
    s->screen_back_curve = tmp->screen_curve;
    s->screen_back_width_cm = tmp->screen_width_cm;
    free(tmp);
}

void xrBringBackFromSettings(XrCtx* ctx, const Settings* s) {
    ctx->bringBackValid = 0;
    if (s->screen_back_width_cm <= 0 || s->screen_back_distance_cm <= 0) {
        return;
    }
    Settings* tmp = malloc(sizeof(Settings));
    if (tmp == NULL) {
        return;
    }
    *tmp = *s;
    tmp->screen_distance_cm = s->screen_back_distance_cm;
    tmp->screen_height_cm = s->screen_back_height_cm;
    tmp->screen_azimuth_deg = s->screen_back_azimuth_deg;
    tmp->screen_tilt_deg = s->screen_back_tilt_deg;
    tmp->screen_rotate_deg = s->screen_back_rotate_deg;
    tmp->screen_curve = s->screen_back_curve;
    tmp->screen_width_cm = s->screen_back_width_cm;
    float p[POSE_VALUES];
    xrPoseFromSettings(tmp, p);
    free(tmp);
    if (p[7] < SCREEN_MIN_WIDTH || p[7] > SCREEN_MAX_WIDTH || p[8] <= 0.0f) {
        return;
    }
    ctx->bringBackPose.position = (XrVector3f){ p[0], p[1], p[2] };
    ctx->bringBackPose.orientation = quatNorm((XrQuaternionf){ p[3], p[4], p[5], p[6] });
    ctx->bringBackWidth = xrScreenWidthFor(ctx, SCREEN_SLOT_BACK, p[7]);
    ctx->bringBackRadius = p[8];
    ctx->bringBackCurve = p[9];
    ctx->bringBackValid = 1;
}

// ---- the picture's shape (native, lane aspect-ratio) ------------------------------------------------------

float xrScreenWidthScale(const XrCtx* ctx) {
    return layoutAspectWidthScale(xrScreenPictureWidth(ctx), ctx->videoHeight);
}

float xrScreenWidthHeld(const XrCtx* ctx, float width) {
    if (ctx->split.live) {
        // Native (lane screens-160): the Size row's range, by height, so a narrow screen may be as small as a wide one
        float k = xrScreenWidthScale(ctx);
        return fminf(fmaxf(width, SCREEN_MIN_WIDTH * k), SCREEN_MAX_WIDTH * k);
    }
    return layoutAspectWidthHeld(width, xrScreenWidthScale(ctx), SCREEN_MIN_WIDTH, SCREEN_MAX_WIDTH);
}

// A width kept (0 for none) held at a picture k times a 16:9 one's width
static float widthHeldAt(float width, float k) {
    return width > 0.0f ? layoutAspectWidthHeld(width, k, SCREEN_MIN_WIDTH, SCREEN_MAX_WIDTH) : width;
}

// Before ctx->videoWidth and videoHeight take a new picture's shape: every width in force (the screen's, the
// one a room keeps behind it, Bring here's and the angular lock's) is rescaled so the screen keeps its height,
// so an ultrawide picture grows wider rather than shorter, held at 8 m (xrScreenWidthHeld: width_cm can say no
// more, and the next launch would show 8 m). The curve's radius stays, so a curved screen wraps
// further round, as a curved ultrawide monitor does (cylinderFit only shrinks one past a full circle). A room
// fits the picture to its own wall every frame and is not changed here.
void xrPictureShapeChanged(XrCtx* ctx, int pictureWidth, int pictureHeight) {
    float before = layoutAspectWidthScale(ctx->videoWidth, ctx->videoHeight);
    float after = layoutAspectWidthScale(pictureWidth, pictureHeight);
    if (fabsf(after - before) < 1e-4f * before) {
        return;
    }
    float f = after / before;
    ctx->screenWidth = widthHeldAt(ctx->screenWidth * f, after);
    ctx->savedScreenWidth = widthHeldAt(ctx->savedScreenWidth * f, after);
    ctx->bringBackWidth = widthHeldAt(ctx->bringBackWidth * f, after);
    ctx->lockBaseWidth = widthHeldAt(ctx->lockBaseWidth * f, after);
    LOGEV("picture %dx%d to %dx%d: the screen keeps its height, %.2f m wide", ctx->videoWidth, ctx->videoHeight,
          pictureWidth, pictureHeight, ctx->screenWidth);
}

// ---- the picture as shown (native, lane picture-160) -------------------------------------------------------
// The screen's Size is kept for one shape, the picture with its 3D on (ctx->baseWidth x baseHeight, 0 when that is
// the shape shown). What is shown can have another, a pair whole with the 3D off or a picture cropped, and is held
// at 8 m in that one; widthKept has, for each width in force, the width it stands for at the kept shape, so going back
// gives the screen there was and config.ini never sees the other. A width changed by hand meanwhile matches
// nothing kept, and counts as what it is.

void xrPictureBase(const XrCtx* ctx, int* w, int* h) {
    int own = ctx->baseWidth > 0 && ctx->baseHeight > 0;
    *w = own ? ctx->baseWidth : ctx->videoWidth;
    *h = own ? ctx->baseHeight : ctx->videoHeight;
}

static float baseScale(const XrCtx* ctx) {
    int w, h;
    xrPictureBase(ctx, &w, &h);
    return layoutAspectWidthScale(w, h);
}

static float* slotWidth(XrCtx* ctx, int slot) {
    return slot == SCREEN_SLOT_SAVED ? &ctx->savedScreenWidth : slot == SCREEN_SLOT_BACK ? &ctx->bringBackWidth
         : slot == SCREEN_SLOT_LOCK ? &ctx->lockBaseWidth : &ctx->screenWidth;
}

// A slot's width at the kept shape
static float slotBase(const XrCtx* ctx, int slot) {
    float width = *slotWidth((XrCtx*)ctx, slot);
    if (ctx->baseWidth <= 0) {
        return width;
    }
    const float* kept = ctx->widthKept[slot].at;
    if (kept[1] > 0.0f && kept[0] == width) {
        return kept[1];
    }
    float k = baseScale(ctx);
    return widthHeldAt(width / xrScreenWidthScale(ctx) * k, k);
}

float xrScreenSize(const XrCtx* ctx, int slot) {
    if (ctx->split.live && (slot == SCREEN_SLOT_SHOWN || slot == SCREEN_SLOT_LOCK)) {
        return *slotWidth((XrCtx*)ctx, slot) / xrScreenWidthScale(ctx);   // native (lane screens-160)
    }
    return slotBase(ctx, slot) / baseScale(ctx);
}

float xrScreenWidthFor(XrCtx* ctx, int slot, float size) {
    float shown = xrScreenWidthHeld(ctx, size * xrScreenWidthScale(ctx));
    if (ctx->split.live && slot == SCREEN_SLOT_SHOWN) {
        return shown;   // native (lane screens-160)
    }
    float k = baseScale(ctx);
    ctx->widthKept[slot].at[0] = shown;
    ctx->widthKept[slot].at[1] = ctx->baseWidth > 0 ? widthHeldAt(size * k, k) : 0.0f;
    return shown;
}

typedef struct PictureShape {
    int base[2];     // the shape kept
    int full[2];     // the picture as drawn
    int px[4];       // what the crop leaves of it, x, y, w, h: the picture shown
} PictureShape;

// The picture a frame of fw x fh is shown as
static void shapeOf(XrCtx* ctx, int fw, int fh, PictureShape* s) {
    xrDepthPairShape(ctx, fw, fh, &s->base[0], &s->base[1]);
    xrDepthPictureSize(ctx, fw, fh, &s->full[0], &s->full[1]);
    pictureCropPx(s->full[0], s->full[1], ctx->cropPct, s->px);
}

static int shapeSame(const XrCtx* ctx, const PictureShape* s) {
    int base[2], full[2];
    xrPictureBase(ctx, &base[0], &base[1]);
    xrPictureFull(ctx, &full[0], &full[1]);
    return s->px[2] == ctx->videoWidth && s->px[3] == ctx->videoHeight && s->px[0] == ctx->cropX && s->px[1] == ctx->cropY
            && s->full[0] == full[0] && s->full[1] == full[1] && s->base[0] == base[0] && s->base[1] == base[1];
}

void xrPictureEdgesFrom(XrCtx* ctx, const Settings* s) {
    ctx->pictureFade = ctx->split.live ? 0.0f   // native (lane screens-160): a split's screens have none
                     : (float)s->screen_edge_fade / 200.0f;   // 100: the two sides' fades meet in the middle
    ctx->pictureCorner = (float)s->screen_corner_radius / 100.0f;   // native (lane looks-160): a split's screens too
    ctx->cropPct[0] = s->screen_crop_left;
    ctx->cropPct[1] = s->screen_crop_right;
    ctx->cropPct[2] = s->screen_crop_top;
    ctx->cropPct[3] = s->screen_crop_bottom;
}

int xrPictureShapeStale(XrCtx* ctx, int fw, int fh) {
    PictureShape s;
    shapeOf(ctx, fw, fh, &s);
    return !shapeSame(ctx, &s);
}

int xrPictureShape(XrCtx* ctx, int fw, int fh) {
    ctx->frameWidth = fw;
    ctx->frameHeight = fh;
    PictureShape s;
    shapeOf(ctx, fw, fh, &s);
    if (shapeSame(ctx, &s)) {
        return 0;
    }
    int split = xrSplitHold(ctx);   // native (lane screens-160): the widths kept are the single screen's
    const int *base = s.base, *pic = &s.px[2];
    int was[2], shown[2] = { ctx->videoWidth, ctx->videoHeight };
    // Back to the shape kept, over to the new one as any stream's change of picture, and out to the one shown
    float widths[SCREEN_SLOTS];
    for (int i = 0; i < SCREEN_SLOTS; i++) widths[i] = slotBase(ctx, i);
    for (int i = 0; i < SCREEN_SLOTS; i++) *slotWidth(ctx, i) = widths[i];
    xrPictureBase(ctx, &was[0], &was[1]);
    ctx->videoWidth = was[0];
    ctx->videoHeight = was[1];
    xrPictureShapeChanged(ctx, base[0], base[1]);
    int other = pic[0] != base[0] || pic[1] != base[1];
    ctx->baseWidth = other ? base[0] : 0;
    ctx->baseHeight = other ? base[1] : 0;
    ctx->videoWidth = pic[0];
    ctx->videoHeight = pic[1];
    int cropped = pic[0] != s.full[0] || pic[1] != s.full[1];
    ctx->picWidth = cropped ? s.full[0] : 0;
    ctx->picHeight = cropped ? s.full[1] : 0;
    ctx->cropX = s.px[0];
    ctx->cropY = s.px[1];
    memset(ctx->widthKept, 0, sizeof(ctx->widthKept));
    for (int i = 0; i < SCREEN_SLOTS && other; i++) {
        float* w = slotWidth(ctx, i);
        if (*w > 0.0f) {
            *w = xrScreenWidthFor(ctx, i, *w / layoutAspectWidthScale(base[0], base[1]));
        }
    }
    // A room hangs the picture on its wall by its shape: at once, not at the layers' next pass
    int style = roomEffective(ctx);
    if (style > 0 && ctx->roomHoldingScreen) {
        applyRoomPlacement(ctx, style, (float)pic[1] / (float)pic[0], 0);
    }
    LOGEV("picture shown: %dx%d of a %dx%d frame, was %dx%d, the screen %.2f m wide", pic[0], pic[1], fw, fh, shown[0],
          shown[1], ctx->screenWidth);
    xrSplitRelease(ctx, split);
    return 1;
}

// ---- Follow -------------------------------------------------------------------------------------------

static void followFrame(XrCtx* ctx, int64_t now) {
    float dt = ctx->followNs > 0 ? (float)(now - ctx->followNs) * 1e-9f : 0.0f;
    ctx->followNs = now;
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    // Only a screen in the world, with nothing in the way: not in a room, not
    // under a panel, not while the screen is held, and not before there is a
    // head to go by
    int ok = ctx->followOn && !ctx->headLockedPref && ctx->placementValid && ctx->headPoseValid
            && roomEffective(ctx) <= 0 && ctx->launcher == LAUNCHER_NONE && !panelUp(ctx)
            && ctx->grabMode == GRAB_NONE && ctx->sessionState == XR_SESSION_STATE_FOCUSED;
    if (!ok) {
        followReset(&ctx->follow);
        return;
    }
    Vec3 hp = { ctx->headPose.position.x, ctx->headPose.position.y, ctx->headPose.position.z };
    Vec3 d = { ctx->screenPose.position.x - hp.x, ctx->screenPose.position.y - hp.y,
               ctx->screenPose.position.z - hp.z };
    float dist = sqrtf(vecDot(d, d));
    if (dist < 0.3f) {
        followReset(&ctx->follow);
        return;
    }
    Vec3 screenDir = { d.x / dist, d.y / dist, d.z / dist };
    Vec3 gaze = layoutGazeDir(ctx->headPose.orientation);
    float leash = (float)(ctx->followLeashDeg > 0 ? ctx->followLeashDeg : FOLLOW_LEASH_DEFAULT_DEG)
            * (float)M_PI / 180.0f;
    int was = ctx->follow.easing;
    Vec3 dir = followStep(&ctx->follow, screenDir, gaze, dt, leash);
    if (was || ctx->follow.easing) {
        ctx->screenPose = layoutScreenAlong(ctx->screenPose, hp, dir);
    }
    if (!was && ctx->follow.easing) {
        LOGEV("follow: the head is past the leash, the screen comes after it");
    }
    if (was && !ctx->follow.easing) {
        // Landed: kept where it is, like a screen that was moved
        ctx->poseDirty = 1;
    }
}

// ---- the angular-size lock -------------------------------------------------------------------------

// While the held screen is pushed or pulled along the line from the head, its
// width follows its distance, so it keeps the size it has in the view. The
// input pass has moved it by grabPush this frame; the width it had before the
// push began is the one to scale.
static void angularLockFrame(XrCtx* ctx) {
    if (!ctx->angularLockOn || ctx->grabMode != GRAB_MOVE || ctx->grabPush == 0.0f
            || !ctx->placementValid) {
        ctx->lockActive = 0;
        return;
    }
    Vec3 d = { ctx->screenPose.position.x - ctx->headPos.x, ctx->screenPose.position.y - ctx->headPos.y,
               ctx->screenPose.position.z - ctx->headPos.z };
    float len = sqrtf(vecDot(d, d));
    float before = len - ctx->grabPush;
    if (before < 0.05f) {
        return;
    }
    if (!ctx->lockActive) {
        ctx->lockActive = 1;
        ctx->lockBaseWidth = ctx->screenWidth;
        ctx->lockBaseRadius = ctx->screenRadius;
    }
    float k = xrScreenWidthScale(ctx);
    float w = xrScreenWidthHeld(ctx, layoutAngularWidth(ctx->lockBaseWidth, before, len, SCREEN_MIN_WIDTH * k,
                                                        SCREEN_MAX_WIDTH * k));
    if (ctx->lockBaseWidth > 0.01f) {
        // The arc keeps its shape as the width changes, the rule every resize follows
        ctx->screenRadius = ctx->lockBaseRadius * w / ctx->lockBaseWidth;
    }
    ctx->screenWidth = w;
}

// ---- the layout per PC and app -------------------------------------------------------------------

static void seenSet(XrCtx* ctx, const AppLayout* l) {
    memcpy(ctx->layoutSeen, l, sizeof(*l));
    ctx->layoutSeenValid = 1;
}

static void seenGet(const XrCtx* ctx, AppLayout* l) {
    memcpy(l, ctx->layoutSeen, sizeof(*l));
}

// A remembered layout put in force: the settings first, then the context from
// them the way a session start does
static void layoutIntoContext(XrCtx* ctx, Settings* s) {
    float pose[POSE_VALUES];
    xrPoseFromSettings(s, pose);
    if (ctx->roomHoldingScreen) {
        // A room has the screen; this is the placement waiting behind it
        if (pose[7] >= SCREEN_MIN_WIDTH && pose[7] <= SCREEN_MAX_WIDTH && pose[8] > 0.0f) {
            ctx->savedScreenPose.position.x = pose[0];
            ctx->savedScreenPose.position.y = pose[1];
            ctx->savedScreenPose.position.z = pose[2];
            ctx->savedScreenPose.orientation.x = pose[3];
            ctx->savedScreenPose.orientation.y = pose[4];
            ctx->savedScreenPose.orientation.z = pose[5];
            ctx->savedScreenPose.orientation.w = pose[6];
            ctx->savedScreenPose.orientation = quatNorm(ctx->savedScreenPose.orientation);
            ctx->savedScreenWidth = xrScreenWidthFor(ctx, SCREEN_SLOT_SAVED, pose[7]);
            ctx->savedScreenRadius = pose[8];
            ctx->panelCurve = (pose[9] >= 0.0f && pose[9] <= 1.0f) ? pose[9] : -1.0f;
        }
    }
    else {
        xrSetScreenPose(ctx, pose);
    }
    ctx->grabMode = GRAB_NONE;
    followReset(&ctx->follow);
    ctx->followOn = s->head_follow && !s->head_locked;
    // The part of the picture shown (PLAN 4b.6)
    xrZoomFromSettings(ctx, s);
    // The 3D state, where there is a 3D to set
    if (ctx->stereoMode != DEPTH_MODE_OFF) {
        int source, stereo;
        xrStream3dInForce(s, &source, &stereo);   // native (lane sbs-ipd): a tag in the app's name wins
        setStereoLive(ctx, stereo, "the layout kept for this app");
        ctx->panelSeparation = separationOf(settings_separation_units(s));
        ctx->separationCurrent = ctx->panelSeparation;
        ctx->convergence = (float)settings_convergence_percent(s) / 100.0f;
    }
}

// Native (lane perapp-160): what a look holds (settings.c LOOK_KEYS) and the context has a copy of. The rest, such as
// the crop's shape and the Size, is read from the settings each frame.
void xrLookIntoContext(XrCtx* ctx, const Settings* s) {
    int picture[PICTURE_VALUES];
    for (int row = 0; row < PICTURE_VALUES; row++) picture[row] = settings_picture_value(s, row);
    xrSetPicture(ctx, picture);
    ctx->ambilightOn = s->glow;
    ctx->ambiIntensity = (float)s->glow_level / 100.0f;
    ctx->glowSpread = s->glow_spread;
    for (int style = ROOM_STYLE_FIRST; style <= ROOM_STYLE_LAST; style++) {
        ctx->roomGlow[style] = s->room[style - ROOM_STYLE_FIRST].glow;
        ctx->roomSeat[style] = s->room[style - ROOM_STYLE_FIRST].seat;
    }
    int cell = xrCellForEnvironment(settings_environment_id(s));
    if (cell != ctx->pickerChoice) {
        xrSetEnvironment(ctx, cell);
        ctx->passthrough = cell == ENV_CELL_PASSTHROUGH;
        resetDepthGovernor(ctx, "environment changed");
    }
    // The same room from another seat: the picture with it at once, as at the Seat press (cogApplyOption)
    int style = roomEffective(ctx);
    if (style > 0 && ctx->roomHoldingScreen && style == ctx->roomPlacedStyle) {
        applyRoomPlacement(ctx, style, (float)ctx->videoHeight / (float)ctx->videoWidth, 0);
    }
    xrPictureEdgesFrom(ctx, s);
    int presets[COG_PRESET_CELLS];
    ui_presets_for(s, presets);
    xrSetDepthDefaults(ctx, settings_model_default_separation(s), 50, presets);
    ctx->separationPref = ctx->panelSeparation = ctx->separationCurrent = separationOf(settings_separation_units(s));
    ctx->convergence = (float)settings_convergence_percent(s) / 100.0f;
    if (ctx->swapEyes != s->swap_eyes) {   // native (lane depth3d-160)
        ctx->swapEyes = s->swap_eyes;
        ctx->warpRedraw = 1;
    }
    ctx->split.want = s->screen_split;   // native (1.6.0): up or away at the end of the input, as from its row (xrSplitStep)
    xrDepthLook(ctx, s);
}

// Native (lane perapp-160): the look the app now streaming should have against the one in force: another app, the
// stream over, or a switch turned. One comparison on every other frame.
static void lookFrame(XrCtx* ctx, Settings* s, int over) {
    unsigned want = over || !settings_look_wanted(s) ? 0 : ctx->identityGen ? ctx->layoutHash : s->look_app;
    if (want == s->look_app) return;
    settings_look_begin(s, want);
    // Off mid-stream: the depth the layout has for this app is in force again, as with the look never on
    const AppLayout* kept = !want && !over && s->per_app ? settings_layout_find(s, ctx->layoutHash) : NULL;
    if (kept != NULL && ctx->layoutSeenValid) {
        AppLayout now, seen;
        settings_layout_snapshot(s, &now);
        seenGet(ctx, &seen);
        now.separation = seen.separation = kept->separation;
        now.convergence = seen.convergence = kept->convergence;
        settings_layout_apply(s, &now);
        seenSet(ctx, &seen);
    }
    xrLookIntoContext(ctx, s);
    LOGEV("look: %s", !want ? "the general settings" : settings_look_find(s, want) ? "the one kept for this app"
                                                                                   : "this app has none, the general settings");
}

// A new stream's PC and app: what was kept for the last one is written first,
// then the layout kept for this one, if there is one, is put in force. An app
// with none starts from what is in force.
static int identityFrame(XrCtx* ctx, Settings* s) {
    pthread_mutex_lock(&g_identityLock);
    unsigned gen = g_identityGen;
    int over = g_identityOver;
    char host[UI_STR_MAX], app[UI_STR_MAX];
    snprintf(host, sizeof(host), "%s", g_identityHost);
    snprintf(app, sizeof(app), "%s", g_identityApp);
    pthread_mutex_unlock(&g_identityLock);
    if (gen == ctx->identityGen) {
        lookFrame(ctx, s, over);
        return 0;
    }
    ctx->identityGen = gen;
    int changed = 0;
    if (ctx->layoutHash && ctx->layoutPending && s->per_app) {
        AppLayout was;
        seenGet(ctx, &was);
        changed |= settings_layout_store(s, ctx->layoutHash, &was);
    }
    ctx->layoutPending = 0;
    ctx->layoutHash = settings_app_hash(host, app);
    lookFrame(ctx, s, over);   // before the layout, which leaves the look's own alone
    const AppLayout* kept = s->per_app ? settings_layout_find(s, ctx->layoutHash) : NULL;
    if (kept != NULL) {
        AppLayout copy = *kept;
        settings_layout_apply(s, &copy);
        layoutIntoContext(ctx, s);
        changed = 1;
        LOGEV("layout kept for this app put back: %d cm away, %d cm wide, head lock %d, follow %d",
              s->screen_distance_cm, s->screen_width_cm, s->head_locked, s->head_follow);
    }
    AppLayout now;
    settings_layout_snapshot(s, &now);
    seenSet(ctx, &now);
    return changed;
}

// The layout in force against the one last seen: a change starts the debounce,
// and when it has sat still long enough it is kept under the app's hash
static int syncFrame(XrCtx* ctx, Settings* s, int64_t now) {
    if (!s->per_app || !ctx->layoutHash) {
        ctx->layoutPending = 0;
        ctx->layoutSeenValid = 0;
        return 0;
    }
    AppLayout cur;
    settings_layout_snapshot(s, &cur);
    if (!ctx->layoutSeenValid) {
        seenSet(ctx, &cur);
        return 0;
    }
    AppLayout seen;
    seenGet(ctx, &seen);
    if (!settings_layout_same(&cur, &seen)) {
        seenSet(ctx, &cur);
        ctx->layoutPending = 1;
        ctx->layoutDirtyNs = now;
    }
    if (ctx->layoutPending && now - ctx->layoutDirtyNs >= LAYOUT_DEBOUNCE_NS) {
        ctx->layoutPending = 0;
        seenGet(ctx, &seen);
        if (settings_layout_store(s, ctx->layoutHash, &seen)) {
            LOGEV("layout kept for this app: %d cm away, %d cm wide, zoom %d%%", seen.distance_cm, seen.width_cm,
                  seen.zoom);
            return 1;
        }
    }
    return 0;
}

int xrLayoutFrame(XrCtx* ctx, Settings* s, int64_t now) {
    ctx->followOn = s->head_follow && !s->head_locked;
    ctx->followLeashDeg = s->follow_leash_deg;
    ctx->angularLockOn = s->angular_lock;
    ctx->perAppOn = s->per_app;
    ctx->perAppLookOn = s->per_app_look;
    xrPictureEdgesFrom(ctx, s);
    locateHead(ctx);
    int save = identityFrame(ctx, s);
    // Native (PLAN 4b.6): a zoom step the bindings took, into the settings before the layout is compared
    save |= xrZoomSync(ctx, s);
    angularLockFrame(ctx);
    // Native (lane picture-160): a width set by hand since stands for itself
    for (int i = 0; i < SCREEN_SLOTS; i++) {
        if (ctx->widthKept[i].at[0] != *slotWidth(ctx, i)) ctx->widthKept[i].at[1] = 0.0f;
    }
    followFrame(ctx, now);
    save |= syncFrame(ctx, s, now);
    return save;
}
