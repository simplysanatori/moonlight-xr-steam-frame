// Native (lane pass-160): the passthrough window ([vr] passthrough_window, issue 12), the glue to the context. A
// rounded, soft-edged opening onto the real world that stays where it is put in the room, in the void and in every
// room. It adds no projection layer to a frame that has one: it is taken out of the curved or 3D picture's own layer
// (xr_session.c curveRecord) or the room's (xr_room.c renderRoom), and with neither up one is made for it out of the
// controller models' two images, which they are then drawn into as well (xr_model.c). The glow of a flat picture is
// drawn into that layer under the opening, as a quad would cover it. The picture is always in front of it.
// The arithmetic is core/xr_passwin.c's.
#include "xr_world.h"

#include "xr_native.h"

#include <string.h>

static PassWinAsk askNow(XrCtx* ctx) {
    PassWinAsk a;
    memset(&a, 0, sizeof(a));
    a.on = ctx->passWinOn;
    a.canBlend = ctx->alphaBlendSupported;
    a.passthrough = ctx->passthrough;
    a.oneProjection = xrOneProjection();
    a.roomDrawn = roomEffective(ctx) > 0 && ctx->roomReady;
    a.noPicture = !ctx->videoShown && ctx->launcher == LAUNCHER_NONE && !ctx->modelPassReady;
    return a;
}

int xrPassWinShows(XrCtx* ctx) {
    PassWinAsk a = askNow(ctx);
    return passwinShows(&a);
}

int xrPassWinWhy(const XrCtx* ctx) {
    return !ctx->alphaBlendSupported ? COG_DEAD_NO_PASSTHROUGH : ctx->passthrough ? COG_DEAD_ALL_PASSTHROUGH : COG_LIVE;
}

void xrPassWinPlan(XrCtx* ctx, int pictureProjected) {
    PassWinAsk a = askNow(ctx);
    a.pictureProjected = pictureProjected;
    int was = ctx->passWinHost;
    ctx->passWinHost = passwinHost(&a);
    if (ctx->passWinHost == PASSWIN_HOST_BACKDROP && ctx->modelPassFailed) {
        ctx->passWinHost = PASSWIN_HOST_NONE;
    }
    if (ctx->passWinHost != was) {
        static const char* const names[] = { "off", "in the picture's layer", "in the room's layer", "in a layer of its own" };
        LOGEV("passthrough window: %s", names[ctx->passWinHost]);
    }
}

void xrPassWinCut(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views) {
    MlxrPanelParams pp;
    memset(&pp, 0, sizeof(pp));
    pp.width = ctx->passWin.width;
    pp.height = passwinHeight(&ctx->passWin);
    pp.segments = 1;
    pp.color[0] = pp.color[1] = pp.color[2] = pp.color[3] = 1.0f;
    pp.feather = PASSWIN_FEATHER;
    pp.corner = PASSWIN_CORNER;
    pp.erase = 1;
    for (int e = 0; e < ROOM_EYES; e++) {
        xrCurveMvp(views[e].fov, views[e].pose, ctx->passWin.pose, pp.mvp[e]);
        pp.uvRect[e][2] = pp.uvRect[e][3] = 1.0f;
    }
    xrEyesPanel(ctx, cmd, target, &pp, NULL);
}

// A flat picture's glow, the quad's size and place (addGlowLayer). Locked to the head, its pose is the head's
static int glowInto(XrCtx* ctx, const XrEyeTargets* target, const XrView* views) {
    if (!xrWorldGlowShown(ctx) || xrPictureProjected(ctx) || xrGlowPanelSource(ctx) == VK_NULL_HANDLE) {
        return 0;
    }
    XrPosef held = ctx->screenPose;
    if (ctx->headLockedPref && roomEffective(ctx) <= 0) {
        if (!ctx->headPoseValid) {
            return 0;
        }
        ctx->screenPose = poseFromFrame(ctx->headPose, held);
    }
    xrWorldFlatGlowInto(ctx, target, views);
    ctx->screenPose = held;
    return 1;
}

void xrPassWinRecord(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views, int room,
                     int models) {
    XrEyeTargets tg = *target;
    tg.chain = 1;
    tg.clear = 1;
    // The void's own colour, or black, opaque: the opening is all there is to see through
    float backdrop[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    if (!room && xrBackdropColor(ctx, 0, backdrop)) {
        for (int i = 0; i < 3; i++) tg.clearColor[i] = srgbToLinear(backdrop[i]);
    }
    tg.clearColor[3] = 1.0f;
    if ((room || models) && tg.depthView == VK_NULL_HANDLE && !xrEyesWorldDepth(ctx, &tg)) {
        room = models = 0;
    }
    // One rendering for each eye's image, as the curved picture's
    int chains = xrEyesShared(&tg) ? 1 : ROOM_EYES;
    for (int c = 0; c < chains; c++) {
        XrEyeTargets et = tg;
        if (chains > 1) {
            et.eyeMask = 1 << c;
            if (c > 0 && et.depthImage != VK_NULL_HANDLE) {
                mlxr_barrier(cmd, et.depthImage, VK_IMAGE_ASPECT_DEPTH_BIT,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            }
        }
        if (room) {
            xrRoomRecord(ctx, cmd, &et, views);
            et.clear = 0;
        }
        if (glowInto(ctx, &et, views)) {
            et.clear = 0;
        }
        xrPassWinCut(ctx, cmd, &et, views);
        et.clear = 0;
        if (models) {
            xrModelRecordOver(ctx, cmd, &et, views);
        }
        mlxr_pass_chain_end(ctx->passes, cmd);
    }
}

// ---- the setting ---------------------------------------------------------------------------------

_Static_assert(sizeof(((Settings*)0)->passthrough_window_place) == PASSWIN_TEXT_MAX, "its place fits its setting");

static int samePlace(const PassWin* a, const PassWin* b) {
    char ta[PASSWIN_TEXT_MAX], tb[PASSWIN_TEXT_MAX];
    return passwinFormat(a, ta, sizeof(ta)) && passwinFormat(b, tb, sizeof(tb)) && strcmp(ta, tb) == 0;
}

static void putAt(XrCtx* ctx, PassWin at) {
    if (!samePlace(&at, &ctx->passWin)) {
        ctx->passWin = at;
        ctx->passWinDirty = 1;
    }
}

void xrPassWinRecentre(XrCtx* ctx, float yaw) {
    PassWin at = ctx->passWin, start = passwinDefault();
    // In a room the screen shown is the wall's, which neither recentre turns in this space. Off and never moved, it
    // has no place yet (xrPassWinSet)
    if (ctx->roomHoldingScreen || (!ctx->passWinOn && samePlace(&at, &start))) {
        return;
    }
    if (!ctx->placementValid || ctx->headLockedPref) {
        at.pose = poseRecentredTo(at.pose, yaw);   // no screen in the room to go by
        putAt(ctx, at);
        return;
    }
    const XrSplit* split = &ctx->split;
    float was;
    if (split->live) {
        was = splitHeading(&split->layout[split->live], split->live);
    }
    else {
        Vec3 back = quatRotate(ctx->screenPose.orientation, (Vec3){ 0.0f, 0.0f, 1.0f });
        was = atan2f(back.x, back.z);
    }
    XrPosef turn = { quatFromAngles(yaw - was, 0.0f, 0.0f), { 0.0f, 0.0f, 0.0f } };
    at.pose = poseFromFrame(turn, at.pose);
    putAt(ctx, at);
}

float xrPassWinHeading(const XrCtx* ctx) {
    Vec3 right = { ctx->headRight.x, ctx->headRight.y, ctx->headRight.z };
    if (ctx->headPoseValid) {
        right = quatRotate(ctx->headPose.orientation, (Vec3){ 1.0f, 0.0f, 0.0f });
    }
    return atan2f(-right.z, right.x);
}

void xrPassWinReset(XrCtx* ctx) {
    if (!ctx->passWinOn) {
        return;
    }
    PassWin at = passwinDefault();
    if (ctx->headPoseValid) {
        XrPosef eyes = { quatFromAngles(xrPassWinHeading(ctx), 0.0f, 0.0f), ctx->headPose.position };
        at.pose = poseFromFrame(eyes, at.pose);
    }
    putAt(ctx, at);
}

void xrPassWinSet(XrCtx* ctx, int on) {
    PassWin start = passwinDefault();
    int fresh = on && !ctx->passWinOn && samePlace(&ctx->passWin, &start);
    ctx->passWinOn = on;
    if (fresh) xrPassWinReset(ctx);   // never moved: where the viewer is and faces, not where the space does
}

void xrPassWinFromSettings(XrCtx* ctx, const Settings* s) {
    ctx->passWinOn = s->passthrough_window;
    ctx->passWin = passwinDefault();
    ctx->passWinDirty = 0;
    if (s->passthrough_window_place[0] != 0 && !passwinParse(s->passthrough_window_place, &ctx->passWin)) {
        LOGW("passthrough window: the place kept for it cannot be read, it starts where it does");
    }
}

int xrPassWinSave(XrCtx* ctx, Settings* s) {
    if (!ctx->passWinDirty || ctx->grabMode != GRAB_NONE) {
        return 0;
    }
    ctx->passWinDirty = 0;
    PassWin start = passwinDefault();
    if (samePlace(&ctx->passWin, &start)) {
        s->passthrough_window_place[0] = 0;
        return 1;
    }
    return passwinFormat(&ctx->passWin, s->passthrough_window_place, sizeof(s->passthrough_window_place));
}
