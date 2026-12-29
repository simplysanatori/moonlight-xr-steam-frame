// Moonlight XR Native (lane steam-controller): see xr_steam.h. GPLv3.
#include "xr_steam.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "Limelight.h"
#include "sc_pad.h"
#include "xr_native.h"
#include "xr_renderer.h"
#include "xr_steamtrack.h"

_Static_assert(SC_STICK_DEADZONE == SCROLL_DEADZONE, "scPadTilt puts on the dead zone the scroll takes off");

// The recentre's distance: the picture's, within these
#define RECENTRE_NEAR_M 0.5f
#define RECENTRE_FAR_M 8.0f

static const char* srcName(int src) {
    return src == SC_SRC_TRACKED ? "tracked by Controller Utils" : src == SC_SRC_GYRO ? "by its gyroscope" : "off";
}

void xrSteamSetting(XrCtx* ctx, int setting) {
    if (setting < 0 || setting >= SC_POINTER_COUNT) setting = SC_POINTER_OFF;
    ctx->steam.setting = setting;
}

void xrSteamRecentre(XrCtx* ctx, XrTime at) { ctx->steam.recentreAt = at; }

void xrSteamKeepsHand(XrCtx* ctx, int h, const ScRuntimeHand* runtime) { ctx->steam.runtime[h] = *runtime; }

static void setProfile(XrCtx* ctx, int h, const ScRuntimeHand* r) {
    ctx->profileKind[h] = r->kind;
    ctx->usingHands[h] = r->usingHands;
    ctx->onExtHands[h] = r->ext;
    ctx->onMsftHands[h] = r->msft;
    ctx->onFrame[h] = r->frame;
    controllerClockReset(&ctx->aimClock[h]);
}

// The Steam Controller onto a hand, or off it and what the runtime has there back
static void takeHand(XrCtx* ctx, int h, int on) {
    XrSteamCtl* s = &ctx->steam;
    if (s->hand[h].on == on) return;
    if (on) {
        s->runtime[h] = (ScRuntimeHand){ ctx->profileKind[h], ctx->usingHands[h], ctx->onExtHands[h],
                                         ctx->onMsftHands[h], ctx->onFrame[h] };
        const ScRuntimeHand ours = { PROFILE_CONTROLLER, 0, 0, 0, 1 };
        setProfile(ctx, h, &ours);
    }
    else {
        setProfile(ctx, h, &s->runtime[h]);
        memset(&s->hand[h], 0, sizeof(s->hand[h]));
    }
    s->hand[h].on = on;
    // The ray comes from somewhere else now: nothing of the last one's is carried over
    poseHoldReset(&ctx->aimHold[h]);
    poseHoldReset(&ctx->gripHold[h]);
    ctx->poseSeen[h] = 0;
    for (int i = 0; i < 3; i++) ctx->aimFilterPos[h][i].valid = 0;
    ctx->aimFilterRot[h].valid = 0;
}

static XrPosef poseOf(const float v[7]) {
    XrPosef p;
    p.position = (XrVector3f){ v[0], v[1], v[2] };
    p.orientation = quatNorm((XrQuaternionf){ v[3], v[4], v[5], v[6] });
    return p;
}

static int runtimeKind(const XrCtx* ctx, int h) {
    return ctx->steam.hand[h].on ? ctx->steam.runtime[h].kind : ctx->profileKind[h];
}

static float unit(float v) { return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v); }

// The tracked controller's hand off a sample. Pulls and presses held since before it pointed are left out
// until everything has been let go once
static void trackedHand(XrCtx* ctx, const ScWire* w, float dt, ScHand* hand) {
    XrSteamCtl* s = &ctx->steam;
    hand->body = scSpaceApply(&s->space, poseOf(w->body));
    hand->aim = scAnchorRay(scSpaceApply(&s->space, poseOf(w->cursor)), hand->body);
    int touch = (w->flags & SC_WIRE_PAD) != 0;
    float px = touch && s->padTouch ? w->pad[0] - s->padWas[0] : 0.0f;
    float py = touch && s->padTouch ? w->pad[1] - s->padWas[1] : 0.0f;
    s->padTouch = touch;
    s->padWas[0] = w->pad[0];
    s->padWas[1] = w->pad[1];
    int pressed = (w->flags & (SC_WIRE_BUMPER | SC_WIRE_BACK | SC_WIRE_STICK)) != 0 || w->trigger > 0.1f || w->grip > 0.1f;
    if (!s->trackArmed) {
        s->trackArmed = !pressed;
        return;
    }
    // As Controller Utils has it on SteamVR's own panels: the bumper and the cursor pad click as the
    // trigger does, the stick pressed is the right button (a binding here), B goes back, which is the
    // settings panel's button
    hand->trigger = (w->flags & SC_WIRE_BUMPER) ? 1.0f : w->trigger;
    hand->grip = w->grip;
    hand->stickClick = (w->flags & SC_WIRE_STICK) != 0;
    hand->menu = (w->flags & SC_WIRE_BACK) != 0;
    hand->stick.x = unit(w->stick[0]);
    hand->stick.y = unit(w->stick[1]);
    if (fabsf(hand->stick.x) < SC_STICK_DEADZONE && fabsf(hand->stick.y) < SC_STICK_DEADZONE && touch) {
        hand->stick.x = scPadTilt(px, dt);
        hand->stick.y = scPadTilt(py, dt);
    }
}

static float axis(short v) { return unit((float)v / 32767.0f); }

// The same off the pad SDL reads: right trigger the trigger, left trigger the grip, the four buttons, Menu
// and the right bumper as the right Frame controller's, either stick scrolls, either stick's click
static void gyroHand(const PadOutPacket* pk, ScHand* hand) {
    hand->trigger = (float)pk->rightTrigger / 255.0f;
    hand->grip = (float)pk->leftTrigger / 255.0f;
    int right = abs(pk->rightStickX) + abs(pk->rightStickY) >= abs(pk->leftStickX) + abs(pk->leftStickY);
    hand->stick.x = axis(right ? pk->rightStickX : pk->leftStickX);
    hand->stick.y = axis(right ? pk->rightStickY : pk->leftStickY);
    hand->stickClick = (pk->buttonFlags & (LS_CLK_FLAG | RS_CLK_FLAG)) != 0;
    hand->a = (pk->buttonFlags & A_FLAG) != 0;
    hand->b = (pk->buttonFlags & B_FLAG) != 0;
    hand->x = (pk->buttonFlags & X_FLAG) != 0;
    hand->y = (pk->buttonFlags & Y_FLAG) != 0;
    hand->menu = (pk->buttonFlags & PLAY_FLAG) != 0;
    hand->bumper = (pk->buttonFlags & RB_FLAG) != 0;
}

static float pictureDistance(XrCtx* ctx, XrPosef head) {
    XrVector3f p = ctx->screenPose.position;
    // Locked to the head the picture's pose is in the head's frame already
    int inHead = ctx->headLockedPref && roomEffective(ctx) == 0;
    Vec3 to = { p.x - (inHead ? 0.0f : head.position.x), p.y - (inHead ? 0.0f : head.position.y),
                p.z - (inHead ? 0.0f : head.position.z) };
    float d = sqrtf(vecDot(to, to));
    return d < RECENTRE_NEAR_M ? RECENTRE_NEAR_M : (d > RECENTRE_FAR_M ? RECENTRE_FAR_M : d);
}

void xrSteamFrame(XrCtx* ctx, int64_t now, XrPosef head, int headOk, int allowed) {
    XrSteamCtl* s = &ctx->steam;
    float dt = s->lastNs != 0 ? (float)(now - s->lastNs) / 1e9f : 0.0f;
    s->lastNs = now;
    ScPad* pad = scPadGlobal();
    if (s->recentreAt != 0 && ctx->predictedDisplayTime >= s->recentreAt) {
        s->recentreAt = 0;
        s->centred = 0;
        memset(&s->space, 0, sizeof(s->space));
    }

    // The two sources
    ScWire w;
    memset(&w, 0, sizeof(w));
    int sample = 0;
    if (s->track == NULL && s->setting != SC_POINTER_OFF) s->track = scTrackNew();
    if (s->track != NULL) sample = scTrackRead(s->track, s->setting != SC_POINTER_OFF, now, &w);
    if (sample && (w.flags & SC_WIRE_HEAD) && headOk) scSpaceStep(&s->space, poseOf(w.head), head);
    int tracked = sample && (w.flags & SC_WIRE_LIVE) && s->space.valid;
    int trackedOn = (w.flags & SC_WIRE_LEFT) ? HAND_LEFT : HAND_RIGHT;
    if (tracked && runtimeKind(ctx, trackedOn) == PROFILE_CONTROLLER) {
        // SteamVR gives us the controller itself (or another one there): that is the one to use
        if (!s->saidClash) {
            s->saidClash = 1;
            LOGI("steam controller: the runtime has a controller on its hand itself, the helper's is left out");
        }
        tracked = 0;
    }
    ScPadView v;
    scpWant(pad, s->setting == SC_POINTER_GYRO);
    scpView(pad, now, &v);
    int gyro = s->setting == SC_POINTER_GYRO && v.fresh && headOk;
    if (s->setting == SC_POINTER_GYRO && v.present && !v.sensors && !s->saidNoSensors) {
        s->saidNoSensors = 1;
        LOGI("steam controller: SDL gives no gyroscope of it, so it stays a gamepad");
    }

    // The mode: the one the Frame's controllers have, and L4 with R4 changes it from here. Only where the
    // controller can point, so nobody is left in pointer mode with nothing to point with
    if (scChordStep(&s->modeChord, v.held, PADDLE1_FLAG | PADDLE2_FLAG, now, SC_MODE_HOLD_NS)
            && (tracked || gyro) && allowed && (ctx->padButtonReady || ctx->padMode)) {
        setPadMode(ctx, !ctx->padMode, "L4 and R4 on the Steam Controller");
    }
    int wanted = s->setting != SC_POINTER_OFF && allowed && !ctx->padMode;
    PadOutPacket pk;
    int pointer = 0;
    scpGate(pad, wanted, tracked || gyro, now, &pk, &pointer);
    int src = !wanted ? SC_SRC_NONE : tracked ? SC_SRC_TRACKED : (gyro && pointer) ? SC_SRC_GYRO : SC_SRC_NONE;
    if (src != s->src) {
        LOGI("steam controller: pointer %s", srcName(src));
        s->src = src;
        s->trackArmed = 0;
        s->padTouch = 0;
        if (src != SC_SRC_NONE) s->arm.valid = 0;
    }
    if (!pointer) s->centred = 0;

    int hand = -1;
    ScHand h;
    memset(&h, 0, sizeof(h));
    if (src == SC_SRC_TRACKED) {
        hand = trackedOn;
        trackedHand(ctx, &w, dt, &h);
    }
    else if (src == SC_SRC_GYRO) {
        // The hand it has already while no controller of the runtime's comes to it, else one with none in
        // it, the right first. With both there (put down, as like as not) it is the right one's place
        int had = s->hand[HAND_LEFT].on ? HAND_LEFT : HAND_RIGHT;
        hand = runtimeKind(ctx, had) != PROFILE_CONTROLLER ? had
                : runtimeKind(ctx, 1 - had) != PROFILE_CONTROLLER ? 1 - had : HAND_RIGHT;
        int view = (pk.buttonFlags & BACK_FLAG) != 0;
        if (!s->centred || (view && !s->viewWas)) {
            scRecentre(&s->arm, &s->aim, v.q, head, pictureDistance(ctx, head));
            LOGI("steam controller: the ray is where you look%s", s->centred ? " (View)" : "");
            s->centred = 1;
        }
        s->viewWas = view;
        scArmStep(&s->arm, head);
        h.aim = scAimPose(&s->arm, &s->aim, v.q, head);
        h.body = h.aim;
        gyroHand(&pk, &h);
    }
    for (int i = 0; i < HAND_COUNT; i++) {
        takeHand(ctx, i, i == hand);
    }
    if (hand >= 0) {
        h.on = 1;
        s->hand[hand] = h;
    }
}

void xrSteamRest(XrCtx* ctx) {
    XrSteamCtl* s = &ctx->steam;
    takeHand(ctx, HAND_LEFT, 0);
    takeHand(ctx, HAND_RIGHT, 0);
    s->src = SC_SRC_NONE;
}

void xrSteamDestroy(XrCtx* ctx) {
    // The gate is the process's: the PC has the controller back, or it would get a pad at rest for all of Flat
    PadOutPacket pk;
    int pointer;
    scpWant(scPadGlobal(), 0);
    scpGate(scPadGlobal(), 0, 0, nowNs(), &pk, &pointer);
    scTrackFree(ctx->steam.track);
    ctx->steam.track = NULL;
}

void xrSteamTestSample(XrCtx* ctx, const ScWire* sample) {
    if (ctx->steam.track == NULL) ctx->steam.track = scTrackNew();
    if (ctx->steam.track != NULL) scTrackTest(ctx->steam.track, sample);
}
