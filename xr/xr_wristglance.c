// The wrist glance's frame (core/xr_wristglance.h has the rules): what each wrist is read from, when the strip
// is kept away, and which wrist has it. Its picture is the clock strip's (xr_panels.c), its layer in
// xr_layers.c. GPLv3.
#include "xr_renderer.h"
#include "xr_host.h"
#include "xr_native.h"
#include "xr_steamkb.h"

// Nothing of ours open that the strip would be in the way of. The cog's own clock is drawn in the strip's
// place in the atlas, so not while that is still fading either.
static int glanceMay(XrCtx* ctx) {
    return ctx->headPoseValid && ctx->splash.phase == SPLASH_GONE && ctx->grabMode == GRAB_NONE && !ctx->kbOpen
            && !ctx->pickerOpen && !ctx->cogOpen && !ctx->exitConfirmOpen && !ctx->reportOpen && !ctx->hintOpen
            && !ctx->kofiOpen && !ctx->hostOpen && !ctx->stereoPickOpen && !xrSteamKbUp(ctx) && !xrEyeCalUp(ctx)
            && ctx->panelFades[FADE_COG].level <= 0.0f && !wristKeysUp(ctx);
}

// A bare hand's wrist as a window out of its palm, in the local space. 0 when its joints are not tracked.
static int glancePalm(XrCtx* ctx, int hand, XrPosef* out) {
    if (!ctx->jointTracking || ctx->handTrackers[hand] == XR_NULL_HANDLE) {
        return 0;
    }
    XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
    XrHandJointLocationsEXT locations = { XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
    locations.jointCount = XR_HAND_JOINT_COUNT_EXT;
    locations.jointLocations = joints;
    XrHandJointsLocateInfoEXT locate = { XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
    locate.baseSpace = ctx->localSpace;
    locate.time = ctx->predictedDisplayTime;
    if (XR_FAILED(ctx->pfnLocateHandJoints(ctx->handTrackers[hand], &locate, &locations)) || !locations.isActive) {
        return 0;
    }
    const XrHandJointLocationEXT* wrist = &joints[XR_HAND_JOINT_WRIST_EXT];
    const XrHandJointLocationEXT* index = &joints[XR_HAND_JOINT_INDEX_PROXIMAL_EXT];
    const XrHandJointLocationEXT* little = &joints[XR_HAND_JOINT_LITTLE_PROXIMAL_EXT];
    const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    return (wrist->locationFlags & index->locationFlags & little->locationFlags & need) == need
            && wristGlancePalm(wrist->pose.position, index->pose.position, little->pose.position,
                               hand == HAND_RIGHT, out);
}

void xrWristGlanceFrame(XrCtx* ctx, int64_t now) {
    int up[HAND_COUNT] = { 0, 0 };
    const int may = ctx->wristGlanceOn && glanceMay(ctx);
    for (int h = 0; h < HAND_COUNT; h++) {
        WristGlance* g = &ctx->glance[h];
        if (!may || !wristGlanceFree(h, ctx->statsPosition, ctx->overlayVisible,
                                     ctx->pcKeysPosition == PC_KEYS_WRIST, ctx->pcKeysWrist)) {
            if (g->source != GLANCE_NONE) {
                wristGlanceReset(g);
            }
            continue;
        }
        XrPosef aim = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
        int source = GLANCE_HAND, live = 0;
        if (ctx->profileKind[h] == PROFILE_CONTROLLER) {
            // In gamepad mode and with motion aim, turning the wrist is part of playing
            source = ctx->padMode || ctx->motion.live ? GLANCE_NONE : GLANCE_CONTROLLER;
            live = source == GLANCE_CONTROLLER && wristAimNow(ctx, h, &aim);
        }
        else if (!ctx->handsEnabled || ctx->handsLocked) {
            source = GLANCE_NONE;   // and no held pose: a locked hand's strip goes at once
        }
        else {
            live = glancePalm(ctx, h, &aim);
        }
        up[h] = wristGlanceStep(g, source, live, h, aim, ctx->headPose.position, now)
                // Stats on the other wrist: never over them
                && !(statsWristUp(ctx, HAND_LEFT + HAND_RIGHT - h)
                     && !wristGlanceClear(g->pose, ctx->statsWrist[HAND_LEFT + HAND_RIGHT - h].pose.position, ctx->glanceHand == h));
    }
    ctx->glanceHand = may ? wristGlancePick(ctx->glanceHand, up[HAND_LEFT], up[HAND_RIGHT]) : -1;
}

int xrWristGlanceUp(const XrCtx* ctx) {
    return ctx->wristGlanceOn && ctx->glanceHand >= 0 && ctx->glance[ctx->glanceHand].up;
}
