// Moonlight XR Native, tests/m4: the wrist glance (lane wristglance-160) through the same seams the input code
// reads: a controller's aim and a bare hand's joints, what keeps it away, when its picture is drawn, and its
// layer. GPLv3.
//   test_m4_wristglance DIR   also saves the strip into DIR
#include "check.h"
#include "scene.h"

#include "stb_image_write.h"

#include <stdlib.h>

#define FAKE(n) ((uintptr_t)(n))
#define LEFT_AIM ((XrSpace)FAKE(0x201))
#define RIGHT_AIM ((XrSpace)FAKE(0x202))
#define VIEW ((XrSpace)FAKE(0x203))
#define LOCAL ((XrSpace)FAKE(0x204))
#define MS 1000000LL
#define MIN (60000LL * MS)

static XrPosef aims[2];
static unsigned aimFlags[2];
static int locates, jointLocates;
static int handSeen[2];
static float handTurn[2];

static XrResult fakeLocate(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    (void)ctx; (void)time;
    CHECK(base == LOCAL);
    int h = space == RIGHT_AIM;
    locates++;
    out->locationFlags = aimFlags[h];
    out->pose = aims[h];
    return XR_SUCCESS;
}
static int fakeActive(XrCtx* ctx, XrAction a, int hand) {
    (void)ctx; (void)a;
    return hand == HAND_LEFT || hand == HAND_RIGHT;
}

// Palm toward the head, fingers up, turned by handTurn
static XrResult XRAPI_CALL fakeJoints(XrHandTrackerEXT tracker, const XrHandJointsLocateInfoEXT* info,
                                      XrHandJointLocationsEXT* out) {
    int h = tracker == (XrHandTrackerEXT)FAKE(0x302);
    CHECK(info->baseSpace == LOCAL);
    jointLocates++;
    out->isActive = handSeen[h];
    float a = handTurn[h] * (float)M_PI / 180.0f, side = h == HAND_RIGHT ? 1.0f : -1.0f;
    for (uint32_t j = 0; j < out->jointCount; j++) {
        XrHandJointLocationEXT* p = &out->jointLocations[j];
        memset(p, 0, sizeof(*p));
        p->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
        float x = j == XR_HAND_JOINT_INDEX_PROXIMAL_EXT ? side * 0.03f
                : j == XR_HAND_JOINT_LITTLE_PROXIMAL_EXT ? -side * 0.03f : 0.0f;
        float y = j == XR_HAND_JOINT_WRIST_EXT ? 0.0f : 0.09f;
        p->pose.orientation.w = 1.0f;
        p->pose.position = (XrVector3f){ x * cosf(a), y, -0.4f - x * sinf(a) };
    }
    return XR_SUCCESS;
}

static void seams(XrCtx* c) {
    c->viewSpace = VIEW;
    c->localSpace = LOCAL;
    c->aimSpaces[HAND_LEFT] = LEFT_AIM;
    c->aimSpaces[HAND_RIGHT] = RIGHT_AIM;
    c->aimAction = (XrAction)FAKE(0x401);
    c->locateSpace = fakeLocate;
    c->poseActive = fakeActive;
    c->pfnLocateHandJoints = fakeJoints;
    c->handTrackers[HAND_LEFT] = (XrHandTrackerEXT)FAKE(0x301);
    c->handTrackers[HAND_RIGHT] = (XrHandTrackerEXT)FAKE(0x302);
    c->jointTracking = 1;
    c->handsEnabled = 1;
    c->profileKind[0] = c->profileKind[1] = PROFILE_CONTROLLER;
    c->headPose.orientation.w = 1.0f;
    c->headPoseValid = 1;
}

// A controller held so that the strip on the inside of its wrist faces the head, turned away by deg
static void turnHand(XrCtx* c, int h, float deg) {
    XrPosef local = wristGlanceLocal(h);
    Vec3 up = { 0, 1, 0 };
    aims[h].orientation = quatNorm(quatMul(axisAngleQuat(up, deg * (float)M_PI / 180.0f), quatConj(local.orientation)));
    Vec3 l = { local.position.x, local.position.y, local.position.z };
    Vec3 o = quatRotate(aims[h].orientation, l);
    aims[h].position = (XrVector3f){ c->headPose.position.x - o.x, c->headPose.position.y - o.y,
                                     c->headPose.position.z - 0.42f - o.z };
    aimFlags[h] = 0xF;
}

static void frameAt(Scene* s, int64_t now) {
    XrCtx* c = s->ctx;
    s->live = s->settings;
    xrSettingsFromCtx(c, &s->live);
    xrStatsWristFrame(c, now);
    xrWristGlanceFrame(c, now);
    xrPanelsUpdate(c, &s->live, &s->launcher, "Decode 4 ms", "10:42", now);
    XrFrameIn in;
    memset(&in, 0, sizeof(in));
    xrDefaultPlacement(&in.distance, &in.quadWidth, &in.curvature);
    in.headLocked = s->settings.head_locked;
    memset(&s->out, 0, sizeof(s->out));
    xrBuildLayers(c, &in, &s->out);
}

static const XrCompositionLayerQuad* glanceQuad(Scene* s) {
    for (uint32_t i = 0; i < s->out.count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)s->out.order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->size.width == WRIST_GLANCE_W) {
            CHECK(i == s->out.count - 1);   // the last: it moves no other layer's place
            return q;
        }
    }
    return NULL;
}

static uint32_t stripSum(XrCtx* c, const char* dir, const char* name) {
    UiRectPx r = xrAtlasRect(UI_PANEL_CLOCK);
    const uint8_t* px = xrAtlasPixels(c);
    uint32_t sum = 2166136261u;
    for (int y = r.y; y < r.y + r.h; y++) {
        const uint8_t* row = px + ((size_t)y * UI_ATLAS_W + (size_t)r.x) * 4;
        for (int x = 0; x < r.w * 4; x++) sum = (sum ^ row[x]) * 16777619u;
    }
    if (dir != NULL) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.png", dir, name);
        stbi_write_png(path, r.w, r.h, 4, px + ((size_t)r.y * UI_ATLAS_W + (size_t)r.x) * 4, UI_ATLAS_W * 4);
    }
    return sum;
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : NULL;
    Scene* s = scene_new();
    CHECK(s != NULL);
    XrCtx* c = s->ctx;
    seams(c);
    c->batteryPresent = 1;
    c->batteryPercent = 76;
    int64_t t = 1000 * MIN;
    c->playStartNs = t - 75 * MIN;

    // ---- off, the default: nothing is read, drawn or added
    CHECK(s->settings.wrist_glance == 0);
    turnHand(c, HAND_LEFT, 0.0f);
    turnHand(c, HAND_RIGHT, 90.0f);
    frameAt(s, t);
    frameAt(s, t);
    int before = locates;
    uint32_t count = s->out.count;
    CHECK(glanceQuad(s) == NULL && !xrWristGlanceUp(c) && jointLocates == 0);
    frameAt(s, t);
    CHECK(locates == before);

    // ---- on: a controller turned to the face
    s->settings.wrist_glance = 1;
    c->wristGlanceOn = 1;
    frameAt(s, t);
    frameAt(s, t);
    const XrCompositionLayerQuad* q = glanceQuad(s);
    CHECK(q != NULL && xrWristGlanceUp(c) && c->glanceHand == HAND_LEFT && s->out.count == count + 1);
    CHECK(q != NULL && q->space == LOCAL && jointLocates == 0);
    int draws;
    double ms;
    xrPanelsStats(c, &draws, &ms);
    CHECK(draws > 0);
    uint32_t art = stripSum(c, dir, "glance");
    frameAt(s, t + 10 * MS);
    frameAt(s, t + 20 * MS);
    xrPanelsStats(c, &draws, &ms);
    CHECK(draws == 0);   // nothing shown changed
    frameAt(s, t + MIN);
    frameAt(s, t + MIN);
    xrPanelsStats(c, &draws, &ms);
    CHECK(draws == 1 && stripSum(c, dir, "glance-later") != art);
    // no stream: the time and the battery
    c->playStartNs = 0;
    frameAt(s, t);
    frameAt(s, t);
    stripSum(c, dir, "glance-nostream");
    c->playStartNs = t - 5 * MIN;
    // turned away
    turnHand(c, HAND_LEFT, 38.0f);
    frameAt(s, t);
    CHECK(glanceQuad(s) != NULL);
    turnHand(c, HAND_LEFT, 45.0f);
    frameAt(s, t);
    CHECK(glanceQuad(s) == NULL);
    turnHand(c, HAND_LEFT, 38.0f);
    frameAt(s, t);
    CHECK(glanceQuad(s) == NULL);
    turnHand(c, HAND_LEFT, 0.0f);

    // ---- back up with the time moved on: never the old picture
    art = stripSum(c, NULL, NULL);
    turnHand(c, HAND_LEFT, 90.0f);
    frameAt(s, t + 2 * MIN);
    turnHand(c, HAND_LEFT, 0.0f);
    frameAt(s, t + 2 * MIN);
    CHECK(glanceQuad(s) == NULL || stripSum(c, NULL, NULL) != art);
    frameAt(s, t + 2 * MIN);
    CHECK(glanceQuad(s) != NULL && stripSum(c, NULL, NULL) != art);
    // and with nothing new, at once
    turnHand(c, HAND_LEFT, 90.0f);
    frameAt(s, t + 2 * MIN);
    turnHand(c, HAND_LEFT, 0.0f);
    xrPanelsStats(c, &draws, &ms);
    frameAt(s, t + 2 * MIN);
    xrPanelsStats(c, &draws, &ms);
    CHECK(glanceQuad(s) != NULL && draws == 0);

    // ---- what keeps it away
    int* open[] = { &c->cogOpen, &c->kbOpen, &c->hostOpen, &c->exitConfirmOpen, &c->pickerOpen, &c->padMode };
    for (size_t i = 0; i < sizeof(open) / sizeof(open[0]); i++) {
        frameAt(s, t);
        CHECK(xrWristGlanceUp(c));
        *open[i] = 1;
        frameAt(s, t);
        CHECK(glanceQuad(s) == NULL && !xrWristGlanceUp(c));
        *open[i] = 0;
        c->panelFades[FADE_COG].level = 0.0f;   // closed, and faded out
    }
    // the cog's clock is its own picture again, and the glance's comes back after it
    c->cogOpen = 1;
    frameAt(s, t);
    CHECK(!c->glanceDrawn);
    uint32_t cog = stripSum(c, dir, "cog");
    c->cogOpen = 0;
    c->panelFades[FADE_COG].level = 0.0f;
    frameAt(s, t);
    frameAt(s, t);
    CHECK(c->glanceDrawn && glanceQuad(s) != NULL && stripSum(c, NULL, NULL) != cog);

    // ---- what is set for the wrist: it gives way there, and the other keeps it
    c->pcKeysPosition = PC_KEYS_WRIST;
    c->pcKeysWrist = PC_KEYS_WRIST_LEFT;
    frameAt(s, t);
    CHECK(!xrWristGlanceUp(c));
    turnHand(c, HAND_RIGHT, 0.0f);
    turnHand(c, HAND_LEFT, 90.0f);
    frameAt(s, t);
    CHECK(xrWristGlanceUp(c) && c->glanceHand == HAND_RIGHT);
    c->pcKeysPosition = PC_KEYS_PANEL;
    c->overlayVisible = 1;
    c->statsPosition = STATS_POS_RIGHT;
    frameAt(s, t);
    CHECK(!xrWristGlanceUp(c));
    c->statsPosition = STATS_POS_BOTH;
    turnHand(c, HAND_LEFT, 0.0f);
    frameAt(s, t);
    CHECK(!xrWristGlanceUp(c));
    c->overlayVisible = 0;
    c->statsPosition = STATS_POS_FRONT;

    // ---- bare hands
    c->profileKind[0] = c->profileKind[1] = PROFILE_HANDS;
    handSeen[HAND_RIGHT] = 1;
    handTurn[HAND_RIGHT] = 0.0f;
    frameAt(s, t);
    CHECK(!xrWristGlanceUp(c));   // the palm has only just come round
    frameAt(s, t + 250 * MS);
    frameAt(s, t + 260 * MS);
    q = glanceQuad(s);
    CHECK(q != NULL && c->glanceHand == HAND_RIGHT);
    CHECK(q != NULL && fabsf(q->pose.position.y - WRIST_GLANCE_RISE) < 1e-4f);
    c->handsLocked = 1;
    frameAt(s, t + 270 * MS);
    CHECK(!xrWristGlanceUp(c));
    c->handsLocked = 0;
    c->handsEnabled = 0;
    frameAt(s, t + 600 * MS);
    frameAt(s, t + 900 * MS);
    CHECK(!xrWristGlanceUp(c));
    c->handsEnabled = 1;
    c->padMode = 1;   // bare hands are not the pad
    frameAt(s, t + 1000 * MS);
    frameAt(s, t + 1300 * MS);
    CHECK(xrWristGlanceUp(c));
    handTurn[HAND_RIGHT] = 180.0f;
    frameAt(s, t + 1310 * MS);
    CHECK(!xrWristGlanceUp(c));
    c->padMode = 0;

    // ---- off again
    c->wristGlanceOn = 0;
    before = jointLocates;
    frameAt(s, t + 2000 * MS);
    CHECK(glanceQuad(s) == NULL && jointLocates == before);
    scene_free(s);
    return checksDone("m4 wristglance");
}
