// The hover zones, the stand in screen, the Room tab's lanes and the 3D tab's
// depth track and presets, checked against answers that can be worked out by
// hand
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "xr_layout.h"
#include "xr_shared.h"

// A 3 m picture at the video's usual shape, the size a screen starts at
static const float W = 3.0f;
static const float H = 3.0f * 9.0f / 16.0f;

static void testCornersFollowTheirArt(void) {
    float side = CORNER_FRAC * W;
    // The bracket is drawn centred half a bracket outside each corner, and
    // its centre is where the zone is centred too
    float outU = side * 0.5f / W;
    float outV = side * 0.5f / H;
    int corner = -1;
    CHECK(hoverTest(-outU, -outV, W, H, side, &corner) == HOVER_CORNER && corner == 0);
    CHECK(hoverTest(1.0f + outU, -outV, W, H, side, &corner) == HOVER_CORNER && corner == 1);
    CHECK(hoverTest(-outU, 1.0f + outV, W, H, side, &corner) == HOVER_CORNER && corner == 2);
    CHECK(hoverTest(1.0f + outU, 1.0f + outV, W, H, side, &corner) == HOVER_CORNER
          && corner == 3);

    // The corner itself, where the bracket's inner tip touches, is inside the
    // zone and so is the picture a little in from it
    CHECK(hoverTest(0.0f, 0.0f, W, H, side, &corner) == HOVER_CORNER && corner == 0);
    CHECK(hoverTest(0.004f, 0.004f, W, H, side, &corner) == HOVER_CORNER);
    // Native (lane beam-streak): but only a little, now the trigger takes hold of a corner: under
    // 2 cm and 16 px of a 2560 x 1440 desktop, where it was a quarter bracket (5.6 cm, 48 px, the
    // Start button)
    float inM = side * CORNER_INSIDE;
    printf("a corner's zone over the picture: %.1f cm, %.0f x %.0f px of 2560 x 1440\n", inM * 100.0f,
           inM / W * 2560.0f, inM / H * 1440.0f);
    CHECK(inM < 0.02f && inM / W * 2560.0f < 16.0f && inM / H * 1440.0f < 16.0f);
    CHECK(hoverTest(inM / W * 0.9f, inM / H * 0.9f, W, H, side, &corner) == HOVER_CORNER && corner == 0);
    CHECK(hoverTest(inM / W * 1.1f, 0.0f, W, H, side, &corner) == HOVER_SCREEN);
    CHECK(hoverTest(0.0f, inM / H * 1.1f, W, H, side, &corner) == HOVER_SCREEN);
    CHECK(hoverTest(1.0f - inM / W * 0.9f, 1.0f - inM / H * 0.9f, W, H, side, &corner) == HOVER_CORNER
          && corner == 3);
    CHECK(hoverTest(1.0f - inM / W * 1.1f, 1.0f, W, H, side, &corner) == HOVER_SCREEN);
    CHECK(hoverTest(0.01f, 0.01f, W, H, side, &corner) == HOVER_SCREEN);

    // The zone reaches CORNER_HOVER halves of a bracket each way from its
    // centre and no further
    float reachU = side * CORNER_HOVER * 0.5f / W;
    CHECK(hoverTest(-outU - reachU * 0.98f, -outV, W, H, side, &corner) == HOVER_CORNER);
    CHECK(hoverTest(-outU - reachU * 1.02f, -outV, W, H, side, &corner) != HOVER_CORNER);
    CHECK(hoverTest(-outU + reachU * 1.02f, -outV, W, H, side, &corner) != HOVER_CORNER);

    // Along an edge away from the corners is the picture or its margin
    CHECK(hoverTest(0.5f, 0.0f, W, H, side, &corner) == HOVER_SCREEN);
    CHECK(hoverTest(0.5f, -outV, W, H, side, &corner) == HOVER_HALO);
}

static void testNoCornersWhereThereAreNone(void) {
    // A room that keeps its picture whole has no brackets, so the ray falls
    // through to the picture and its margin
    int corner = -1;
    float side = CORNER_FRAC * W;
    float outU = side * 0.5f / W;
    float outV = side * 0.5f / H;
    CHECK(hoverTest(-outU, -outV, W, H, 0.0f, &corner) == HOVER_HALO);
    CHECK(hoverTest(0.0f, 0.0f, W, H, 0.0f, &corner) == HOVER_SCREEN);
    CHECK(hoverTest(1.0f + outU, 1.0f + outV, W, H, 0.0f, &corner) == HOVER_HALO);
    CHECK(corner == -1);
}

static void testTheRestOfThePicture(void) {
    int corner = -1;
    float side = CORNER_FRAC * W;
    CHECK(hoverTest(0.5f, 0.5f, W, H, side, &corner) == HOVER_SCREEN);
    // The bar's zone under the bottom edge, and past the halo nothing at all
    CHECK(hoverTest(0.5f, 1.05f, W, H, side, &corner) == HOVER_BAR);
    CHECK(hoverTest(0.5f, 2.0f, W, H, side, &corner) == HOVER_NONE);
    CHECK(hoverTest(-0.6f, 0.5f, W, H, side, &corner) == HOVER_NONE);
}

static void testTheStandIn(void) {
    // Straight ahead of the seat at eye level, square to it, 3 m wide
    XrPosef pose = standInPose();
    CHECK_NEAR(pose.position.x, 0.0f, 1e-6);
    CHECK_NEAR(pose.position.y, 0.0f, 1e-6);
    CHECK_NEAR(pose.position.z, -STAND_IN_DISTANCE_M, 1e-6);
    CHECK_NEAR(pose.orientation.w, 1.0f, 1e-6);
    CHECK_NEAR(STAND_IN_WIDTH_M, 3.0f, 1e-6);

    // A ray from the seat lands on it where the placement says it should, so
    // the furniture hit tests follow what is drawn: straight ahead is the
    // middle, and aimed at the bar's place under it is the bar's zone
    XrPosef aim;
    aim.position.x = 0.0f;
    aim.position.y = 0.0f;
    aim.position.z = 0.0f;
    aim.orientation.x = 0.0f;
    aim.orientation.y = 0.0f;
    aim.orientation.z = 0.0f;
    aim.orientation.w = 1.0f;
    float u, v;
    CHECK(screenProject(aim, pose, STAND_IN_WIDTH_M, H, 0.0f, 0, &u, &v));
    CHECK_NEAR(u, 0.5f, 1e-5);
    CHECK_NEAR(v, 0.5f, 1e-5);

    float barY = -(H * 0.5f + STAND_IN_WIDTH_M * (BAR_GAP_FRAC + BAR_HEIGHT_FRAC * 0.5f));
    float pitch = atan2f(barY, STAND_IN_DISTANCE_M);
    aim.orientation.x = sinf(pitch * 0.5f);
    aim.orientation.w = cosf(pitch * 0.5f);
    CHECK(screenProject(aim, pose, STAND_IN_WIDTH_M, H, 0.0f, 0, &u, &v));
    int corner;
    CHECK(hoverTest(u, v, STAND_IN_WIDTH_M, H, 0.0f, &corner) == HOVER_BAR);
}

static XrPosef poseAt(float x, float y, float z) {
    XrPosef pose;
    pose.orientation.x = 0.0f;
    pose.orientation.y = 0.0f;
    pose.orientation.z = 0.0f;
    pose.orientation.w = 1.0f;
    pose.position.x = x;
    pose.position.y = y;
    pose.position.z = z;
    return pose;
}

static Vec3 posOf(XrPosef pose) {
    Vec3 p = { pose.position.x, pose.position.y, pose.position.z };
    return p;
}

static float lengthOf(Vec3 v) {
    return sqrtf(vecDot(v, v));
}

// A point in a frame's own flat coordinates, out in the space it hangs in
static Vec3 framePoint(const BarFrame* frame, Vec3 local) {
    Vec3 r = quatRotate(frame->pose.orientation, local);
    Vec3 p = { frame->pose.position.x + r.x, frame->pose.position.y + r.y,
               frame->pose.position.z + r.z };
    return p;
}

// The middle of the move bar, where the row of buttons is centred
static Vec3 barMiddle(const BarFrame* frame) {
    Vec3 local = { 0.0f, -(frame->height * 0.5f + frame->width * BAR_DROP_FRAC), 0.0f };
    return framePoint(frame, local);
}

// A ray from the seat straight at a point
static XrPosef aimAt(Vec3 target) {
    Vec3 dir = vecNorm(target);
    // -z turned onto dir: the axis is their cross product
    Vec3 fwd = { 0.0f, 0.0f, -1.0f };
    Vec3 axis = vecCross(fwd, dir);
    float s = lengthOf(axis);
    float angle = atan2f(s, vecDot(fwd, dir));
    XrPosef aim = poseAt(0.0f, 0.0f, 0.0f);
    if (s > 1e-6f) {
        aim.orientation = axisAngleQuat(vecNorm(axis), angle);
    }
    return aim;
}

// How wide the bar looks from the seat: its width over its distance
static float barLooks(const BarFrame* frame) {
    return frame->width * BAR_WIDTH_FRAC / lengthOf(barMiddle(frame));
}

// Head aim and Bring here: one place on the bar for the two
static int sharesPlace(int slot) {
    return slot == BAR_SLOT_AIM || slot == BAR_SLOT_HERE;
}

// Each button aimed at from the seat is hit, on the frame it was placed on,
// and none of the others is
static void checkButtonsHitWhereTheyHang(const BarFrame* frame) {
    for (int slot = 0; slot < BAR_SLOTS; slot++) {
        Vec3 local;
        float side;
        barSlotPlacement(slot, frame->width, frame->height, &local, &side);
        float yaw = 0.0f;
        curveLocal(&local, frame->radius, frame->curved, &yaw);
        float u, v;
        CHECK(screenProject(aimAt(framePoint(frame, local)), frame->pose, frame->width,
                            frame->height, frame->radius, frame->curved, &u, &v));
        for (int other = 0; other < BAR_SLOTS; other++) {
            // Bring here hangs in head aim's place (lane bar-glare); the two
            // never show together
            int same = other == slot || (sharesPlace(slot) && sharesPlace(other));
            CHECK(barSlotHit(other, u, v, frame->width, frame->height) == same);
        }
    }
    // And the middle of the row is the move bar's zone
    float u, v;
    int corner;
    CHECK(screenProject(aimAt(barMiddle(frame)), frame->pose, frame->width, frame->height,
                        frame->radius, frame->curved, &u, &v));
    CHECK(hoverTest(u, v, frame->width, frame->height, 0.0f, &corner) == HOVER_BAR);
}

static void testTheBarUnderARoomsPicture(void) {
    const float aspect = 9.0f / 16.0f;
    // A room picture that is the stand in hangs the bar exactly where the
    // stand in did
    BarFrame same = roomBarFrame(standInPose(), STAND_IN_WIDTH_M * aspect, aspect);
    CHECK_NEAR(same.width, STAND_IN_WIDTH_M, 1e-4);
    CHECK_NEAR(same.height, STAND_IN_WIDTH_M * aspect, 1e-4);
    CHECK_NEAR(same.pose.position.y, 0.0f, 1e-5);
    CHECK_NEAR(same.pose.position.z, -STAND_IN_DISTANCE_M, 1e-6);
    CHECK(!same.curved);
    float standInLooks = barLooks(&same);

    // The Home Theater at 100 and 50 percent and Synthwave at 25 and 100, as
    // the rooms hang them from the seat
    struct { float x, y, z, width; } rooms[] = {
        { 0.0f, 0.05f, -4.152f, 3.6f },
        { 0.0f, 0.05f, -4.152f, 1.8f },
        { 0.0f, 0.05f, -4.152f, 2.88f },
        { 0.0f, 2.95f, -13.9f, 3.5f },
        { 0.0f, 2.95f, -13.9f, 14.0f },
    };
    float lastBarY = 1e9f;
    for (int i = 0; i < (int)(sizeof(rooms) / sizeof(rooms[0])); i++) {
        float pictureH = rooms[i].width * aspect;
        XrPosef picture = poseAt(rooms[i].x, rooms[i].y, rooms[i].z);
        BarFrame frame = roomBarFrame(picture, pictureH, aspect);
        // Flat, in the picture's plane, centred on it, its bottom edge the
        // picture's bottom edge
        CHECK(!frame.curved);
        CHECK_NEAR(frame.pose.position.z, rooms[i].z, 1e-5);
        CHECK_NEAR(frame.pose.position.x, rooms[i].x, 1e-5);
        CHECK_NEAR(frame.pose.position.y - frame.height * 0.5f,
                   rooms[i].y - pictureH * 0.5f, 1e-4);
        CHECK_NEAR(frame.height, frame.width * aspect, 1e-5);
        // The bar looks the size it does on the stand in
        CHECK_NEAR(barLooks(&frame) / standInLooks, 1.0f, 1e-3);
        // Just under the picture: the gap to the bar is the stand in's gap at
        // this distance, not the full size picture's
        Vec3 bar = barMiddle(&frame);
        float bottom = rooms[i].y - pictureH * 0.5f;
        CHECK(bar.y < bottom);
        CHECK_NEAR(bottom - bar.y, frame.width * BAR_DROP_FRAC, 1e-4);
        checkButtonsHitWhereTheyHang(&frame);
        // The first two are the same room, 100 then 50 percent: the smaller
        // picture brings the bar up with its bottom edge
        if (i == 1) {
            CHECK(bar.y > lastBarY + 0.4f);
        }
        lastBarY = bar.y;
    }

    // Further off it is larger, by the distance
    BarFrame near = roomBarFrame(poseAt(0.0f, 0.0f, -4.0f), 1.0f, aspect);
    BarFrame far = roomBarFrame(poseAt(0.0f, 0.0f, -16.0f), 1.0f, aspect);
    CHECK(far.width > 3.5f * near.width && far.width < 4.5f * near.width);
    CHECK_NEAR(barLooks(&near), barLooks(&far), 1e-4);
}

// A picture turned and tipped keeps the frame in its own plane and the two
// bottom edges together
static void testTheBarUnderATurnedPicture(void) {
    const float aspect = 9.0f / 16.0f;
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    Vec3 right = { 1.0f, 0.0f, 0.0f };
    XrPosef picture = poseAt(-2.0f, 0.6f, -5.0f);
    picture.orientation = quatMul(axisAngleQuat(up, 0.4f), axisAngleQuat(right, 0.2f));
    float pictureH = 2.0f * aspect;
    BarFrame frame = roomBarFrame(picture, pictureH, aspect);

    Vec3 back = { 0.0f, 0.0f, 1.0f };
    Vec3 normal = quatRotate(picture.orientation, back);
    Vec3 offset = vecSub(posOf(frame.pose), posOf(picture));
    CHECK_NEAR(vecDot(offset, normal), 0.0f, 1e-5);
    CHECK_NEAR(frame.pose.orientation.x, picture.orientation.x, 1e-6);
    CHECK_NEAR(frame.pose.orientation.w, picture.orientation.w, 1e-6);

    Vec3 down = { 0.0f, -1.0f, 0.0f };
    Vec3 pictureDown = quatRotate(picture.orientation, down);
    Vec3 pictureEdge = { picture.position.x + pictureDown.x * pictureH * 0.5f,
                         picture.position.y + pictureDown.y * pictureH * 0.5f,
                         picture.position.z + pictureDown.z * pictureH * 0.5f };
    Vec3 frameEdgeLocal = { 0.0f, -frame.height * 0.5f, 0.0f };
    Vec3 frameEdge = framePoint(&frame, frameEdgeLocal);
    CHECK_NEAR(lengthOf(vecSub(frameEdge, pictureEdge)), 0.0f, 1e-4);
    checkButtonsHitWhereTheyHang(&frame);
}

// Outside a room the frame is the picture as drawn. A cylinder held under a
// full turn draws it smaller, and the row comes up with the picture's bottom
// edge rather than staying where the full size picture would have put it.
static void testTheBarOnACurvedPicture(void) {
    const float aspect = 9.0f / 16.0f;
    // Wrapped right round at 0.2 m, which the clamp draws at 42 percent
    float width = 3.0f;
    float radius = 0.2f;
    float fit = cylinderFit(width, radius);
    CHECK(fit < 0.5f && fit > 0.4f);
    BarFrame frame;
    frame.pose = poseAt(0.0f, 0.0f, -0.2f);
    frame.width = width * fit;
    frame.height = frame.width * aspect;
    frame.radius = radius;
    frame.curved = 1;
    checkButtonsHitWhereTheyHang(&frame);

    // A full curve at 2 m, no clamp: the outer buttons follow the surface, so
    // a ray at each lands on it
    frame.pose = poseAt(0.0f, 0.0f, -2.0f);
    frame.width = 3.0f;
    frame.height = frame.width * aspect;
    frame.radius = 2.0f;
    checkButtonsHitWhereTheyHang(&frame);
    // On the surface the outermost lands in the middle of its zone. Where the
    // flat row used to hang it, a ray at it landed a good way off the middle,
    // near the zone's edge.
    Vec3 flat;
    float side;
    barSlotPlacement(BAR_SLOT_STEREO, frame.width, frame.height, &flat, &side);
    float cu = 0.5f + flat.x / frame.width;
    float cv = 0.5f - flat.y / frame.height;
    float halfU = side * HOVER_MARGIN * 0.5f / frame.width;
    float halfV = side * HOVER_MARGIN * 0.5f / frame.height;
    Vec3 curved = flat;
    curveLocal(&curved, frame.radius, 1, NULL);
    float u, v;
    CHECK(screenProject(aimAt(framePoint(&frame, curved)), frame.pose, frame.width,
                        frame.height, frame.radius, 1, &u, &v));
    // Within the 5 mm the button stands proud of the surface
    CHECK_NEAR(u, cu, 3e-3);
    CHECK_NEAR(v, cv, 3e-3);
    CHECK(screenProject(aimAt(framePoint(&frame, flat)), frame.pose, frame.width, frame.height,
                        frame.radius, 1, &u, &v));
    CHECK(fabsf(u - cu) > 0.3f * halfU && fabsf(v - cv) > 0.5f * halfV);

    // Flat, the frame is the picture and the row is where it always was
    frame.radius = 0.0f;
    frame.curved = 0;
    checkButtonsHitWhereTheyHang(&frame);
}

// The row's order and spacing: the pill in the middle, the picker and cog
// either side of it, then two each side further out, all on one line under
// the frame and never overlapping
static void testTheRowsOrder(void) {
    const float w = 3.0f, h = w * 9.0f / 16.0f;
    static const int LEFT_OUT[4] = { BAR_SLOT_ENV, BAR_SLOT_EXIT, BAR_SLOT_PAD, BAR_SLOT_AIM };
    static const int RIGHT_OUT[4] = { BAR_SLOT_COG, BAR_SLOT_KB, BAR_SLOT_RAY, BAR_SLOT_STEREO };
    float lastL = -w * BAR_WIDTH_FRAC * 0.5f, lastR = w * BAR_WIDTH_FRAC * 0.5f;
    for (int i = 0; i < 4; i++) {
        Vec3 l, r;
        float sideL, sideR;
        barSlotPlacement(LEFT_OUT[i], w, h, &l, &sideL);
        barSlotPlacement(RIGHT_OUT[i], w, h, &r, &sideR);
        CHECK_NEAR(l.x, -r.x, 1e-6);
        CHECK_NEAR(l.y, -(h * 0.5f + w * BAR_DROP_FRAC), 1e-6);
        CHECK_NEAR(r.y, l.y, 1e-6);
        CHECK(l.x + sideL * 0.5f < lastL && r.x - sideR * 0.5f > lastR);
        lastL = l.x - sideL * 0.5f;
        lastR = r.x + sideR * 0.5f;
    }
    // Native (lane wave2-bind-wire): the Host sheet's past the 3D, on the right
    Vec3 host;
    float hostSide;
    barSlotPlacement(BAR_SLOT_HOST, w, h, &host, &hostSide);
    CHECK(host.x - hostSide * 0.5f > lastR);
    CHECK_NEAR(host.y, -(h * 0.5f + w * BAR_DROP_FRAC), 1e-6);
    // Native (lane bar-glare): Bring here in head aim's place, the fourth out
    // on the left
    Vec3 here, aim;
    float hereSide, aimSide;
    barSlotPlacement(BAR_SLOT_HERE, w, h, &here, &hereSide);
    barSlotPlacement(BAR_SLOT_AIM, w, h, &aim, &aimSide);
    CHECK_NEAR(here.x, aim.x, 1e-6);
    CHECK_NEAR(here.y, aim.y, 1e-6);
    CHECK_NEAR(hereSide, aimSide, 1e-6);
    CHECK(here.x < 0.0f);
    // Every button is clear of the frame's bottom edge
    for (int slot = 0; slot < BAR_SLOTS; slot++) {
        Vec3 p;
        float side;
        barSlotPlacement(slot, w, h, &p, &side);
        CHECK(p.y + side * HOVER_MARGIN * 0.5f < -h * 0.5f);
    }
}

// Native (lane bar-glare): the whole of the bar's row is the bar. Where no
// button claims it (under the pill, under and between the buttons, a hidden
// button's place) it is the move bar's zone, not the picture's margin, so the
// ray along the bar is on something all the way and no other controller takes
// the pointer off it. Past the row's ends and under it is the margin still.
static void testTheWholeRowIsTheBar(void) {
    const float w = 2.4f, h = w * 9.0f / 16.0f;
    int corner = -1;
    float side = CORNER_FRAC * w;
    float rowV = 0.5f + (h * 0.5f + w * BAR_DROP_FRAC) / h;
    // Under the pill, past the reach its own zone had and within the buttons'
    float pillBottom = 1.0f + (BAR_GAP_FRAC + BAR_HEIGHT_FRAC * 3.0f) * w / h;
    float buttonBottom = rowV + COG_BUTTON_FRAC * HOVER_MARGIN * 0.5f * w / h;
    CHECK(pillBottom < buttonBottom);
    float under = (pillBottom + buttonBottom) * 0.5f;
    for (float u = 0.45f; u <= 0.55f; u += 0.01f) {
        CHECK(hoverTest(u, under, w, h, side, &corner) == HOVER_BAR);
    }
    // Every slot's place, shown or not, in the row's middle and at its foot
    for (int slot = 0; slot < BAR_SLOTS; slot++) {
        Vec3 local;
        float s;
        barSlotPlacement(slot, w, h, &local, &s);
        float u = 0.5f + local.x / w;
        CHECK(hoverTest(u, rowV, w, h, side, &corner) == HOVER_BAR);
        CHECK(hoverTest(u, buttonBottom - 0.002f, w, h, side, &corner) == HOVER_BAR);
        CHECK(barRowHolds(u, rowV, w, h));
    }
    // Between every pair of neighbours along the row
    for (float u = 0.12f; u <= 0.88f; u += 0.005f) {
        if (barRowHolds(u, rowV, w, h)) {
            CHECK(hoverTest(u, rowV, w, h, side, &corner) == HOVER_BAR);
        }
    }
    CHECK(barRowHolds(0.2f, rowV, w, h) && barRowHolds(0.85f, rowV, w, h));
    // Past its ends, under it and on the picture it is not
    float leftEnd = 0.5f, rightEnd = 0.5f;
    for (int slot = 0; slot < BAR_SLOTS; slot++) {
        Vec3 local;
        float s;
        barSlotPlacement(slot, w, h, &local, &s);
        leftEnd = fminf(leftEnd, 0.5f + (local.x - s * HOVER_MARGIN * 0.5f) / w);
        rightEnd = fmaxf(rightEnd, 0.5f + (local.x + s * HOVER_MARGIN * 0.5f) / w);
    }
    CHECK(hoverTest(rightEnd + 0.01f, rowV, w, h, side, &corner) == HOVER_HALO);
    CHECK(hoverTest(leftEnd - 0.01f, rowV, w, h, side, &corner) == HOVER_HALO);
    CHECK(hoverTest(0.5f, buttonBottom + 0.01f, w, h, side, &corner) == HOVER_HALO);
    CHECK(hoverTest(0.3f, buttonBottom + 0.01f, w, h, side, &corner) == HOVER_HALO);
    CHECK(hoverTest(0.3f, 0.99f, w, h, side, &corner) == HOVER_SCREEN);
    CHECK(!barRowHolds(0.3f, 0.99f, w, h));
    // The bottom corners' brackets keep their zones
    float outU = side * 0.5f / w, outV = side * 0.5f / h;
    CHECK(hoverTest(1.0f + outU, 1.0f + outV, w, h, side, &corner) == HOVER_CORNER && corner == 3);
    CHECK(hoverTest(-outU, 1.0f + outV, w, h, side, &corner) == HOVER_CORNER && corner == 2);
}

static void testRoomCornersLookTheSameEverywhere(void) {
    // At the stand in's distance a bracket is the size one is on a 3 m screen
    CHECK_NEAR(roomCornerSide(STAND_IN_DISTANCE_M), CORNER_FRAC * STAND_IN_WIDTH_M, 1e-6);
    // Further off it grows with the distance, so it subtends the same angle
    CHECK_NEAR(roomCornerSide(14.0f), CORNER_FRAC * STAND_IN_WIDTH_M * 14.0f / 3.0f, 1e-5);
    CHECK_NEAR(roomCornerSide(4.15f) / 4.15f, roomCornerSide(14.0f) / 14.0f, 1e-6);
    CHECK_NEAR(roomCornerSide(0.0f), 0.0f, 1e-6);
}

static void testLanes(void) {
    // Each room's starting brightness reads as the percent of the lane it sits at
    CHECK(lanePercent(ROOM_THEATER_BRIGHTNESS, ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX) == 20);
    CHECK(lanePercent(ROOM_GRAND_CINEMA_BRIGHTNESS, ROOM_BRIGHTNESS_MIN,
                      ROOM_BRIGHTNESS_MAX) == 10);
    CHECK(lanePercent(ROOM_SYNTHWAVE_BRIGHTNESS, ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX) == 30);
    CHECK(lanePercent(ROOM_LIGHT_DEFAULT, ROOM_LIGHT_MIN, ROOM_LIGHT_MAX) == 75);

    // Both ends, and a place off either end held at it
    CHECK(laneUnits(0.0f, ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX) == ROOM_BRIGHTNESS_MIN);
    CHECK(laneUnits(1.0f, ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX) == ROOM_BRIGHTNESS_MAX);
    CHECK(laneUnits(-0.3f, ROOM_SCREEN_MIN, ROOM_SCREEN_MAX) == ROOM_SCREEN_MIN);
    CHECK(laneUnits(1.4f, ROOM_SCREEN_MIN, ROOM_SCREEN_MAX) == ROOM_SCREEN_MAX);
    CHECK_NEAR(lanePlace(ROOM_BRIGHTNESS_MIN - 3, ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX),
               0.0f, 1e-6);
    CHECK_NEAR(lanePlace(ROOM_LIGHT_MAX + 30, ROOM_LIGHT_MIN, ROOM_LIGHT_MAX), 1.0f, 1e-6);

    // Every unit on each lane survives the trip to a thumb's place and back,
    // which is what lets a thumb show exactly what gets written
    int lanes[3][2] = { { ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX },
                        { ROOM_LIGHT_MIN, ROOM_LIGHT_MAX },
                        { ROOM_SCREEN_MIN, ROOM_SCREEN_MAX } };
    int trips = 0;
    for (int lane = 0; lane < 3; lane++) {
        int min = lanes[lane][0];
        int max = lanes[lane][1];
        for (int units = min; units <= max; units++) {
            trips += laneUnits(lanePlace(units, min, max), min, max) == units;
        }
    }
    CHECK(trips == (ROOM_BRIGHTNESS_MAX - ROOM_BRIGHTNESS_MIN + 1)
                   + (ROOM_LIGHT_MAX - ROOM_LIGHT_MIN + 1)
                   + (ROOM_SCREEN_MAX - ROOM_SCREEN_MIN + 1));
}

static void testTheSizeClamp(void) {
    CHECK(roomScreenClamp(80, 1) == 80);
    CHECK(roomScreenClamp(10, 1) == ROOM_SCREEN_MIN);
    CHECK(roomScreenClamp(-40, 1) == ROOM_SCREEN_MIN);
    CHECK(roomScreenClamp(130, 1) == ROOM_SCREEN_MAX);
    // A room that keeps its picture whole hangs all of it whatever was saved
    CHECK(roomScreenClamp(40, 0) == ROOM_SCREEN_MAX);
    CHECK(roomScreenClamp(ROOM_SCREEN_MIN, 0) == ROOM_SCREEN_MAX);
}

static void testTheCornerDrag(void) {
    // Scaled from where the drag started, in whole percent
    CHECK(roomResizePercent(80, 1.0f, 1.0f) == 80);
    CHECK(roomResizePercent(80, 1.0f, 0.5f) == 40);
    CHECK(roomResizePercent(80, 1.0f, 1.1f) == 88);
    CHECK(roomResizePercent(60, 1.0f, 1.333f) == 80);
    // Taking hold of a bracket out past the corner moves nothing until the
    // hand does, however far out it was taken hold of
    CHECK(roomResizePercent(25, 1.41f, 1.41f) == 25);
    CHECK(roomResizePercent(25, 2.03f, 2.03f) == 25);
    CHECK(roomResizePercent(40, 2.0f, 1.0f) == ROOM_SCREEN_MIN);
    CHECK(roomResizePercent(40, 2.0f, 3.0f) == 60);
    // Never under a quarter of the room's screen or over all of it
    CHECK(roomResizePercent(80, 1.0f, 0.1f) == ROOM_SCREEN_MIN);
    CHECK(roomResizePercent(100, 1.0f, 0.25f) == ROOM_SCREEN_MIN);
    CHECK(roomResizePercent(100, 1.0f, 0.2f) == ROOM_SCREEN_MIN);
    CHECK(roomResizePercent(80, 1.0f, 2.0f) == ROOM_SCREEN_MAX);
    CHECK(roomResizePercent(25, 1.0f, 4.0f) == ROOM_SCREEN_MAX);
    // A ray behind the centre, or a grab begun on it, holds rather than
    // flipping the picture or dividing by nothing
    CHECK(roomResizePercent(80, 1.0f, -0.5f) == ROOM_SCREEN_MIN);
    CHECK(roomResizePercent(80, 0.0f, 0.05f) == 80);
    // Every step between lands on a whole percent inside the lane
    int inside = 1;
    for (int i = 1; i <= 400; i++) {
        int p = roomResizePercent(60, 1.2f, i * 0.01f);
        inside &= p >= ROOM_SCREEN_MIN && p <= ROOM_SCREEN_MAX;
    }
    CHECK(inside);
}

static void testTheDepthTrack(void) {
    // Every step of the track survives the trip to the fraction the warp
    // takes and back, and to a thumb's place and back, so what the thumb
    // shows is what gets written
    int trips = 0;
    for (int units = 0; units <= COG_SEP_STEPS; units++) {
        trips += separationUnits(separationOf(units)) == units;
        trips += laneUnits(lanePlace(units, 0, COG_SEP_STEPS), 0, COG_SEP_STEPS) == units;
    }
    CHECK(trips == 2 * (COG_SEP_STEPS + 1));
    CHECK(separationUnits(COG_SEP_MAX) == COG_SEP_STEPS);
    CHECK_NEAR(separationOf(5), 0.005f, 1e-7);

    // A drag lands on the nearest step and never off either end
    CHECK(laneUnits(0.39f, 0, COG_SEP_STEPS) == 6);
    CHECK(laneUnits(0.36f, 0, COG_SEP_STEPS) == 5);
    CHECK(laneUnits(-0.2f, 0, COG_SEP_STEPS) == 0);
    CHECK(laneUnits(1.3f, 0, COG_SEP_STEPS) == COG_SEP_STEPS);

    // The debug property can ask for more than the track shows, and that is
    // read as it is rather than pulled back onto the track
    CHECK(separationUnits(0.04f) == 40);
}

static void testThePresetAccent(void) {
    // ZipDepth's three (around the default 6), and another set of cells
    int zip[COG_PRESET_CELLS] = { 3, 6, 9 };
    int other[COG_PRESET_CELLS] = { 2, 5, 8 };
    CHECK(cogPresetAt(3, zip) == COG_PRESET_COMFORT);
    CHECK(cogPresetAt(6, zip) == COG_PRESET_BALANCED);
    CHECK(cogPresetAt(9, zip) == COG_PRESET_STRONG);
    CHECK(cogPresetAt(2, other) == COG_PRESET_COMFORT);
    CHECK(cogPresetAt(5, other) == COG_PRESET_BALANCED);
    CHECK(cogPresetAt(8, other) == COG_PRESET_STRONG);

    // Anywhere else on the track, or past it, rings nothing
    int elsewhere = 0;
    for (int units = 0; units <= COG_SEP_STEPS; units++) {
        if (units != 3 && units != 6 && units != 9) {
            elsewhere += cogPresetAt(units, zip) == -1;
        }
    }
    CHECK(elsewhere == COG_SEP_STEPS + 1 - 3);
    CHECK(cogPresetAt(40, zip) == -1);

    // A default at an end clamps another preset onto it, and that is Balanced
    int low[COG_PRESET_CELLS] = { 0, 0, 3 };
    int high[COG_PRESET_CELLS] = { 12, 15, 15 };
    CHECK(cogPresetAt(0, low) == COG_PRESET_BALANCED);
    CHECK(cogPresetAt(15, high) == COG_PRESET_BALANCED);
    CHECK(cogPresetAt(3, low) == COG_PRESET_STRONG);

    // Read back off the fraction the warp holds, the way the ring reads it
    CHECK(cogPresetAt(separationUnits(separationOf(9)), zip) == COG_PRESET_STRONG);
    CHECK(cogPresetAt(separationUnits(0.0061f), zip) == COG_PRESET_BALANCED);
    CHECK(cogPresetAt(separationUnits(0.0068f), zip) == -1);
}

// Every tab's rows fit inside the panel below the tab bar, with their hit
// bands apart and every cell drawn inside its own band, clear of the reset
// button where there is one and with a gap between neighbouring thumbs
static void testTheRowsFit(void) {
    static const int COUNTS[COG_TAB_COUNT] = { 12, 10, 20, 13, 18, 5, 0 };
    static const int RESET[COG_TAB_COUNT] = { 1, 1, 1, 1, 0, 0, 0 };
    for (int tab = 0; tab < COG_TAB_COUNT; tab++) {
        CHECK(cogTabRowCount(tab) == COUNTS[tab]);
        CHECK(cogTabHasReset(tab) == RESET[tab]);
        // The About tab has no rows, only its buttons
        if (COUNTS[tab] == 0) {
            continue;
        }
        float half = cogRowHalf(tab), step = cogRowV(tab, 1) - cogRowV(tab, 0);
        CHECK(cogCellHalf(tab) < half);
        CHECK(2.0f * half <= step + 1e-6f);
        CHECK(cogThumbSize(tab) < step);
        CHECK(cogRowV(tab, 0) - half >= COG_TAB_BAR_B);
        for (int row = 1; row < COUNTS[tab]; row++) {
            CHECK(cogRowV(tab, row) - half >= cogRowV(tab, row - 1) + half - 1e-6f);
        }
        float last = cogRowV(tab, COUNTS[tab] - 1);
        CHECK(last + cogThumbSize(tab) * 0.5f < 1.0f - 0.03f);
        CHECK(last + half <= (RESET[tab] ? COG_RESET_T : 1.0f));
    }
    // The order of the tabs, and of every tab's rows
    CHECK(COG_TAB_SCREEN == 0 && COG_TAB_ROOM == 1 && COG_TAB_PICTURE == 2 && COG_TAB_3D == 3 && COG_TAB_CONTROLS == 4
          && COG_TAB_ACCESS == 5 && COG_TAB_ABOUT == 6 && COG_TAB_COUNT == 7);
    CHECK(MARK_VALUES == COG_OPTION_COUNT);
    static const struct { int tab, row, option, cells; } OPTIONS[] = {
        { COG_TAB_SCREEN, 7, COG_OPTION_HEAD_LOCK, 3 },
        { COG_TAB_SCREEN, 9, COG_OPTION_PER_APP_LOOK, 2 },   // native (lane perapp-160)
        { COG_TAB_SCREEN, 11, COG_OPTION_VR_RATE, 2 },   // native (lane vrrate)
        { COG_TAB_ROOM, 1, COG_OPTION_AMBILIGHT, 2 },
        { COG_TAB_ROOM, 5, COG_OPTION_ROOM_LIGHT, 2 },
        { COG_TAB_ROOM, 7, COG_OPTION_SEAT, 2 },   // native (lane seat-rows)
        { COG_TAB_ROOM, 8, COG_OPTION_LIGHTER_ROOMS, 2 },   // native (lane depth3d-160)
        { COG_TAB_ROOM, 9, COG_OPTION_PASSWIN, 2 },   // native (lane pass-160)
        { COG_TAB_3D, 11, COG_OPTION_STEADY_DEPTH, 2 },
        { COG_TAB_3D, 12, COG_OPTION_SWAP_EYES, 2 },
        { COG_TAB_PICTURE, 4, COG_OPTION_SHARPEN, 3 },
        { COG_TAB_PICTURE, 5, COG_OPTION_SUPERSAMPLE, 3 },
        { COG_TAB_PICTURE, 6, COG_OPTION_FOVEATED, 2 },
        { COG_TAB_PICTURE, 7, COG_OPTION_STATS, 5 },
        { COG_TAB_PICTURE, 8, COG_OPTION_STATS_POS, 4 },   // native (lane stats-view)
        { COG_TAB_PICTURE, 9, COG_OPTION_NOTICES, 3 },
        { COG_TAB_PICTURE, 10, COG_OPTION_START_IN, 3 },
        { COG_TAB_PICTURE, 11, COG_OPTION_FLAT_WINDOW, 2 },
        { COG_TAB_PICTURE, 12, COG_OPTION_TEN_BIT, 2 },   // native (lane hdr10)
        { COG_TAB_PICTURE, 13, COG_OPTION_HDR, 2 },
        { COG_TAB_PICTURE, 17, COG_OPTION_HOTSPOT, 2 },   // native (lane flatfix2)
        { COG_TAB_PICTURE, 18, COG_OPTION_SPLIT, 4 },   // native (lane screens-160)
        { COG_TAB_PICTURE, 19, COG_OPTION_CPU_CORES, 2 },
        { COG_TAB_CONTROLS, 0, COG_OPTION_GAMEPAD, 2 },
        { COG_TAB_CONTROLS, 1, COG_OPTION_MOUSE_MODE, 2 },
        { COG_TAB_CONTROLS, 2, COG_OPTION_CONTROLLERS, 3 },
        { COG_TAB_CONTROLS, 3, COG_OPTION_RAY, 3 },
        { COG_TAB_CONTROLS, 4, COG_OPTION_POINTER_SLEEP, 2 },
        { COG_TAB_CONTROLS, 5, COG_OPTION_CLICK_STEADY, 3 },
        { COG_TAB_CONTROLS, 6, COG_OPTION_CLICK_SOUND, 2 },
        { COG_TAB_CONTROLS, 8, COG_OPTION_MOUSE_SWITCH, 2 },
        { COG_TAB_CONTROLS, 9, COG_OPTION_PC_KEYS_POS, 3 },   // native (lane deck-160)
        { COG_TAB_CONTROLS, 10, COG_OPTION_HEAD_AIM, 2 },
        { COG_TAB_CONTROLS, 13, COG_OPTION_MOTION_AIM, 2 },   // native (lane motionaim-160)
        { COG_TAB_CONTROLS, 15, COG_OPTION_KEYBOARD, 3 },   // native (lane steamkb-160)
        { COG_TAB_CONTROLS, 16, COG_OPTION_WRIST_GLANCE, 2 },   // native (lane wristglance-160)
        { COG_TAB_CONTROLS, 17, COG_OPTION_POINT_HAND, 3 },   // native (lane onehand-160)
    };
    int seen[COG_OPTION_COUNT] = { 0 };
    for (size_t i = 0; i < sizeof OPTIONS / sizeof OPTIONS[0]; i++) {
        int tab = -1, row = -1;
        CHECK(cogRowOption(OPTIONS[i].tab, OPTIONS[i].row) == OPTIONS[i].option);
        CHECK(cogOptionRow(OPTIONS[i].option, &tab, &row) && tab == OPTIONS[i].tab && row == OPTIONS[i].row);
        CHECK(cogRowCells(tab, row) == OPTIONS[i].cells && cogOptionCells(OPTIONS[i].option) == OPTIONS[i].cells);
        seen[OPTIONS[i].option]++;
    }
    // Every option has one row, and no tab has another
    int rows = 0;
    for (int tab = 0; tab < COG_TAB_COUNT; tab++) {
        for (int row = 0; row < cogTabRowCount(tab); row++) {
            rows += cogRowOption(tab, row) >= 0;
            // a track or a row of cells, never both
            CHECK(cogRowIsTrack(tab, row) == (cogRowCells(tab, row) == 0));
            CHECK(cogRowIsTrack(tab, row) == (cogTrackSteps(tab, row) > 0));
        }
        CHECK(cogRowOf(tab, -1) == NULL && cogRowOf(tab, cogTabRowCount(tab)) == NULL);
        CHECK(cogTrackSteps(tab, cogTabRowCount(tab)) == 0 && cogRowCells(tab, -1) == 0);
    }
    CHECK(rows == COG_OPTION_COUNT);
    for (int o = 0; o < COG_OPTION_COUNT; o++) {
        CHECK(seen[o] == 1);
    }
    int none;
    CHECK(!cogOptionRow(-1, &none, &none) && !cogOptionRow(COG_OPTION_COUNT, &none, &none));
    CHECK(COG_SLIDER_SIZE == 5 && COG_SCREEN_TRACK_ROWS == COG_SLIDER_COUNT);
    CHECK(COG_SCREEN_ROW_PRESET == 6 && COG_SCREEN_ROW_PER_APP == 8 && COG_SCREEN_ROW_PER_APP_LOOK == 9
          && COG_SCREEN_ROW_LOCK == 10 && COG_SCREEN_ROW_VR_RATE == 11);
    CHECK(COG_ROOM_ROW_BG_DIM == 0 && COG_ROOM_ROW_GLOW_LEVEL == 2 && COG_ROOM_ROW_GLOW_SPREAD == 3
          && COG_ROOM_ROW_BRIGHTNESS == 4 && COG_ROOM_ROW_LIGHT_LEVEL == 6);
    CHECK(PICTURE_VALUES == 4 && COG_PICTURE_ROW_SHARPEN == PICTURE_VALUES);
    CHECK(COG_PICTURE_ROW_FOVEATED == 6 && COG_PICTURE_ROW_FLAT_WINDOW == 11 && COG_PICTURE_ROW_TEN_BIT == 12
          && COG_PICTURE_ROW_HDR == 13 && COG_PICTURE_ROW_HDR_WHITE == 14 && COG_PICTURE_ROW_HDR_BLACK == 15
          && COG_PICTURE_ROW_HDR_SATURATION == 16 && COG_PICTURE_ROW_HOTSPOT == 17
          && COG_PICTURE_ROW_SPLIT == 18 && COG_PICTURE_ROW_CPU_CORES == 19 && COG_PICTURE_ROW_COUNT == 20);
    CHECK(COG_ROW3D_SWITCH == 0 && COG_ROW3D_SOURCE == 1 && COG_ROW3D_MODEL == 2 && COG_ROW3D_PRESET == 3
          && COG_ROW3D_SEPARATION == 4 && COG_ROW3D_CONVERGENCE == 5 && COG_ROW3D_EDGE == 6 && COG_ROW3D_BALANCE == 10
          && COG_ROW3D_STEADY == 11 && COG_ROW3D_SWAP == 12);
    CHECK(COG_CONTROLS_ROW_SCROLL == 7 && COG_CONTROLS_ROW_MOUSE_SWITCH == 8 && COG_CONTROLS_ROW_PC_KEYS == 9 && COG_CONTROLS_ROW_HEAD_AIM == 10
          && COG_CONTROLS_ROW_AIM_SENSITIVITY == 11 && COG_CONTROLS_ROW_AIM_DEADZONE == 12
          && COG_CONTROLS_ROW_MOTION_AIM == 13 && COG_CONTROLS_ROW_MOTION_SPEED == 14
          && COG_CONTROLS_ROW_KEYBOARD == 15 && COG_CONTROLS_ROW_WRIST_GLANCE == 16 && COG_CONTROLS_ROW_POINT_HAND == 17);
    // The tab bar's slots run left to right with nothing between them
    for (int t = 0; t < COG_TAB_COUNT; t++) {
        CHECK(cogTabRight(t) - cogTabLeft(t) > 0.07f);
        CHECK(t == 0 ? cogTabLeft(t) == 0.0f : cogTabLeft(t) == cogTabRight(t - 1));
    }
    CHECK(cogTabRight(COG_TAB_COUNT - 1) == 1.0f);
}

// Which rows can do something, on every tab in every state: the table's one
// rule, which the hit test and the drawing both ask
static void testWhichRowsAreLive(void) {
    const CogState VOID_ = { .curveOk = 1, .stereoOk = 1, .stereoSource = STEREO_SOURCE_DEPTH };
    CogState s = VOID_;
    for (int tab = 0; tab < COG_TAB_COUNT; tab++) {
        CHECK(cogResetLive(&s, tab) == cogTabHasReset(tab));
        for (int row = 0; row < cogTabRowCount(tab); row++) {
            int why = tab == COG_TAB_ROOM && row >= 4 && row != COG_ROOM_ROW_PASSWIN ? COG_DEAD_ONLY_IN_ROOM
                    : tab == COG_TAB_CONTROLS && row >= 10 && row <= 12 ? COG_DEAD_HEAD_LOCK
                    : tab == COG_TAB_3D && row == COG_ROW3D_SWAP ? COG_DEAD_NEEDS_PAIR   // native (lane depth3d-160)
                    // native (lane hdr10): HDR's tracks only with HDR on
                    : tab == COG_TAB_PICTURE && row >= COG_PICTURE_ROW_HDR_WHITE && row <= COG_PICTURE_ROW_HDR_SATURATION
                        ? COG_DEAD_GREYED : COG_LIVE;
            CHECK(cogRowWhy(&s, tab, row) == why);
        }
        CHECK(cogRowWhy(&s, tab, cogTabRowCount(tab)) == COG_DEAD_NO_ROW && cogRowWhy(&s, tab, -1) == COG_DEAD_NO_ROW);
    }
    s.headLocked = 1;
    for (int row = 0; row < COG_CONTROLS_ROW_COUNT; row++) {
        CHECK(cogRowWhy(&s, COG_TAB_CONTROLS, row) == COG_LIVE);
    }
    s.gun = 1;
    for (int row = 0; row < COG_CONTROLS_ROW_COUNT; row++) {
        CHECK(cogRowWhy(&s, COG_TAB_CONTROLS, row) == (row == 4 || row == 5 ? COG_DEAD_BY_GUN : COG_LIVE));
    }
    s = VOID_;
    s.curveOk = 0;
    CHECK(cogRowWhy(&s, COG_TAB_SCREEN, COG_SLIDER_CURVE) == COG_DEAD_NO_CURVE);
    // Native (1.4.0): Use all CPU cores is hidden where the session gave every CPU, and only it, in and out of a room
    for (int room = 0; room < 2; room++) {
        s = VOID_;
        s.inRoom = room;
        s.cpuAllAlready = 1;
        for (int row = 0; row < COG_PICTURE_ROW_COUNT; row++) {
            CHECK(cogRowWhy(&s, COG_TAB_PICTURE, row) == (row == COG_PICTURE_ROW_CPU_CORES ? COG_DEAD_HIDDEN
                                                          : row == COG_PICTURE_ROW_SPLIT && room ? COG_DEAD_NOT_IN_ROOM   // (lane screens-160)
                                                          : row >= COG_PICTURE_ROW_HDR_WHITE && row <= COG_PICTURE_ROW_HDR_SATURATION ? COG_DEAD_GREYED
                                                                                                  : COG_LIVE));
        }
        // Native (lane hdr10): with HDR on, 10-bit video is greyed (HDR is 10-bit) and HDR brightness live
        s.hdrOn = 1;
        CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_TEN_BIT) == COG_DEAD_GREYED);
        CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_HDR) == COG_LIVE);
        CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_HDR_WHITE) == COG_LIVE);
        CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_HDR_SATURATION) == COG_LIVE);
        s.hdrOn = 0;
        CHECK(cogResetLive(&s, COG_TAB_PICTURE));
        s.cpuAllAlready = 0;
        CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_CPU_CORES) == COG_LIVE);
    }
    // Native (lane screens-160): what keeps the split away, the room first, and what it keeps away itself, only while
    // it shows
    s = VOID_;
    s.zoomed = 1;
    CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_SPLIT) == COG_DEAD_BY_ZOOM);
    s.threeDOn = 1;
    CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_SPLIT) == COG_DEAD_BY_3D);
    s.headFollow = 1;
    CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_SPLIT) == COG_DEAD_BY_HEAD);
    s.headFollow = 0;
    s.headLocked = 1;
    CHECK(cogRowWhy(&s, COG_TAB_PICTURE, COG_PICTURE_ROW_SPLIT) == COG_DEAD_BY_HEAD);
    s.split = 1;
    CHECK(cogRowWhy(&s, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == COG_LIVE);
    s = VOID_;
    s.split = 1;
    for (int row = 0; row < COG_SCREEN_ROW_COUNT; row++) {
        CHECK(cogRowWhy(&s, COG_TAB_SCREEN, row) == (row == COG_SCREEN_ROW_PRESET ? COG_DEAD_BY_SPLIT : COG_LIVE));
    }
    // Native (lane perapp-160): Look per app is part of Remember per app, in a room too
    for (int room = 0; room < 2; room++) {
        s = VOID_;
        s.inRoom = room;
        s.perAppOff = 1;
        CHECK(cogRowWhy(&s, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP_LOOK) == COG_DEAD_GREYED);
        CHECK(cogRowWhy(&s, COG_TAB_SCREEN, COG_SCREEN_ROW_PER_APP) == COG_LIVE);
    }
    // A room: Size and Remember per app where the room can be sized, the
    // second alone where it cannot; the Room tab whole; head aim not
    for (int resizable = 0; resizable < 2; resizable++) {
        s = VOID_;
        s.inRoom = 1;
        s.roomResizable = resizable;
        s.headLocked = 1;
        s.curveOk = resizable;   // the room's word is the one given
        for (int row = 0; row < COG_SCREEN_ROW_COUNT; row++) {
            int live = row == COG_SCREEN_ROW_PER_APP || row == COG_SCREEN_ROW_PER_APP_LOOK || row == COG_SCREEN_ROW_VR_RATE || (row == COG_SLIDER_SIZE && resizable);
            CHECK(cogRowWhy(&s, COG_TAB_SCREEN, row) == (live ? COG_LIVE : COG_DEAD_BY_ROOM));
        }
        // native (lane seat-rows): the seat row only with more than one row of seats
        for (int rows = 0; rows < 3; rows++) {
            s.seatRows = rows;
            for (int row = 0; row < COG_ROOM_ROW_COUNT; row++) {
                CHECK(cogRowWhy(&s, COG_TAB_ROOM, row) == (row == COG_ROOM_ROW_SEAT && rows < 2 ? COG_DEAD_GREYED : COG_LIVE));
            }
        }
        for (int row = 10; row < COG_CONTROLS_ROW_COUNT; row++) {
            CHECK(cogRowWhy(&s, COG_TAB_CONTROLS, row) == (row <= 12 ? COG_DEAD_NOT_IN_ROOM : COG_LIVE));
        }
        CHECK(cogResetLive(&s, COG_TAB_SCREEN) == resizable);
        CHECK(cogResetLive(&s, COG_TAB_ROOM) && cogResetLive(&s, COG_TAB_PICTURE) && cogResetLive(&s, COG_TAB_3D));
    }
    // Native (lane steamkb-160): the Keyboard row's own reason, and nobody else's
    s = VOID_;
    s.steamKbWhy = COG_DEAD_NO_STEAMVR;
    CHECK(cogRowWhy(&s, COG_TAB_CONTROLS, COG_CONTROLS_ROW_KEYBOARD) == COG_DEAD_NO_STEAMVR);
    CHECK(cogRowWhy(&s, COG_TAB_CONTROLS, COG_CONTROLS_ROW_MOTION_AIM) == COG_LIVE);
    // Native (lane pass-160): the passthrough window's own, in a room and in the void
    for (int room = 0; room < 2; room++) {
        s = VOID_;
        s.inRoom = room;
        s.passWinWhy = COG_DEAD_ALL_PASSTHROUGH;
        CHECK(cogRowWhy(&s, COG_TAB_ROOM, COG_ROOM_ROW_PASSWIN) == COG_DEAD_ALL_PASSTHROUGH);
        CHECK(cogRowWhy(&s, COG_TAB_ROOM, COG_ROOM_ROW_BG_DIM) == COG_LIVE);
        CHECK(cogRowWhy(&s, COG_TAB_ROOM, COG_ROOM_ROW_LIGHTER) == (room ? COG_LIVE : COG_DEAD_ONLY_IN_ROOM));
    }
    // 3D off, and the PC's own pair
    s = VOID_;
    s.stereoOk = 0;
    for (int row = 0; row < COG_ROW3D_COUNT; row++) {
        CHECK(cogRowWhy(&s, COG_TAB_3D, row) == (row == COG_ROW3D_SOURCE ? COG_LIVE : COG_DEAD_NO_3D));
    }
    s.stereoOk = 1;
    s.stereoSource = STEREO_SOURCE_SBS;
    for (int row = 0; row < COG_ROW3D_COUNT; row++) {
        int live = row == COG_ROW3D_SOURCE || row == COG_ROW3D_SWITCH || row == COG_ROW3D_CONVERGENCE || row == COG_ROW3D_SWAP;
        CHECK(cogRowWhy(&s, COG_TAB_3D, row) == (live ? COG_LIVE : COG_DEAD_NO_DEPTH));
    }
    // Native (lane depth3d-160): Swap eyes is for such a pair alone
    s.stereoSource = STEREO_SOURCE_DEPTH;
    for (int row = 0; row < COG_ROW3D_COUNT; row++) {
        CHECK(cogRowWhy(&s, COG_TAB_3D, row) == (row == COG_ROW3D_SWAP ? COG_DEAD_NEEDS_PAIR : COG_LIVE));
    }
}

// The tab config.ini keeps: the six names an older release knows
static void testTheTabInTheFile(void) {
    // screen, display, 3d, picture, accessibility, about
    static const int OPENS[COG_FILE_TABS] = { COG_TAB_SCREEN, COG_TAB_PICTURE, COG_TAB_3D, COG_TAB_PICTURE, COG_TAB_ACCESS,
                                              COG_TAB_ABOUT };
    static const int WRITTEN[COG_TAB_COUNT] = { 0, 0, 3, 2, 1, 4, 5 };
    for (int f = 0; f < COG_FILE_TABS; f++) {
        CHECK(cogTabFromFile(f) == OPENS[f]);
    }
    for (int t = 0; t < COG_TAB_COUNT; t++) {
        CHECK(cogTabToFile(t) == WRITTEN[t]);
    }
    CHECK(cogTabFromFile(-1) == COG_TAB_SCREEN && cogTabFromFile(99) == COG_TAB_SCREEN);
    CHECK(cogTabToFile(-1) == 0 && cogTabToFile(99) == 0);
}

// The wheel speed's track: the flat page's six places, a speed between two
// shown between them, one past an end at it and left alone by a step outwards
static void testTheScrollTrack(void) {
    static const int AT[COG_SCROLL_STEPS + 1] = { 50, 75, 100, 150, 200, 300 };
    CHECK(cogTrackSteps(COG_TAB_CONTROLS, COG_CONTROLS_ROW_SCROLL) == COG_SCROLL_STEPS && COG_SCROLL_STEPS == 5);
    for (int i = 0; i <= COG_SCROLL_STEPS; i++) {
        float t = (float)i / COG_SCROLL_STEPS;
        CHECK_NEAR(scrollTrackPlace(AT[i]), t, 1e-6);
        CHECK(scrollTrackPercent(t) == AT[i]);
        CHECK(scrollTrackPercent(t + 0.09f) == AT[i] && scrollTrackPercent(t - 0.09f) == AT[i]);
        CHECK(scrollTrackStep(AT[i], 1) == AT[i < COG_SCROLL_STEPS ? i + 1 : i]);
        CHECK(scrollTrackStep(AT[i], -1) == AT[i > 0 ? i - 1 : 0]);
    }
    CHECK_NEAR(scrollTrackPlace(125), 0.5, 1e-6);
    CHECK(scrollTrackStep(125, 1) == 150 && scrollTrackStep(125, -1) == 100);
    CHECK(scrollTrackPlace(25) == 0.0f && scrollTrackPlace(400) == 1.0f);
    CHECK(scrollTrackStep(25, -1) == 25 && scrollTrackStep(25, 1) == 50);
    CHECK(scrollTrackStep(400, 1) == 400 && scrollTrackStep(400, -1) == 300);
}

// The step buttons at each end of a track, the run between them, and where a
// press of one lands
static void testTheTrackParts(void) {
    float mid = (COG_TRACK_L + COG_TRACK_R) * 0.5f;
    CHECK(cogTrackPart(mid) == TRACK_PART_RUN);
    CHECK(cogTrackPart(COG_TRACK_L + COG_CHEVRON_W * 0.5f) == TRACK_PART_DOWN);
    CHECK(cogTrackPart(COG_TRACK_R - COG_CHEVRON_W * 0.5f) == TRACK_PART_UP);
    // The buttons reach a little past the track's ends, and no further
    CHECK(cogTrackPart(COG_TRACK_L - COG_CHEVRON_REACH * 0.9f) == TRACK_PART_DOWN);
    CHECK(cogTrackPart(COG_TRACK_R + COG_CHEVRON_REACH * 0.9f) == TRACK_PART_UP);
    CHECK(cogTrackPart(COG_TRACK_L - COG_CHEVRON_REACH * 1.1f) == TRACK_PART_NONE);
    CHECK(cogTrackPart(COG_TRACK_R + COG_CHEVRON_REACH * 1.1f) == TRACK_PART_NONE);
    // The run's zone stops where a button starts, so a press on a button is
    // never a jump along the track
    CHECK(cogTrackPart(COG_TRACK_L + COG_CHEVRON_W * 1.01f) == TRACK_PART_RUN);
    CHECK(cogTrackPart(COG_TRACK_R - COG_CHEVRON_W * 1.01f) == TRACK_PART_RUN);
    CHECK(cogTrackPart(0.1f) == TRACK_PART_NONE);
    CHECK(cogTrackPart(0.99f) == TRACK_PART_NONE);

    // The run sits inside the buttons with room for a thumb at either end
    float thumbHalfU = 0.085f * 0.5f * (float)COG_TEX_H / (float)COG_TEX_W;
    CHECK(COG_RUN_L - thumbHalfU > COG_TRACK_L + COG_CHEVRON_W);
    CHECK(COG_RUN_R + thumbHalfU < COG_TRACK_R - COG_CHEVRON_W);
    CHECK_NEAR(cogRunPlace(COG_RUN_L), 0.0, 1e-6);
    CHECK_NEAR(cogRunPlace(COG_RUN_R), 1.0, 1e-6);
    CHECK_NEAR(cogRunPlace(COG_TRACK_L), 0.0, 1e-6);
    CHECK_NEAR(cogRunPlace(COG_TRACK_R), 1.0, 1e-6);
    CHECK_NEAR(cogRunPlace(cogRunU(0.37f)), 0.37, 1e-6);
}

static void testTheStepsLandOnTheGrid(void) {
    // On a step, one either way
    CHECK(cogStepIndex(5.0f / 20.0f, 20, 1) == 6);
    CHECK(cogStepIndex(5.0f / 20.0f, 20, -1) == 4);
    // Read back a hair off it, still that step
    CHECK(cogStepIndex(5.0f / 20.0f - 1e-6f, 20, 1) == 6);
    CHECK(cogStepIndex(5.0f / 20.0f + 1e-6f, 20, -1) == 4);
    // Between two, the nearer one that way
    CHECK(cogStepIndex(5.4f / 20.0f, 20, 1) == 6);
    CHECK(cogStepIndex(5.4f / 20.0f, 20, -1) == 5);
    CHECK(cogStepIndex(5.6f / 20.0f, 20, 1) == 6);
    CHECK(cogStepIndex(5.6f / 20.0f, 20, -1) == 5);
    // Held to the ends
    CHECK(cogStepIndex(0.0f, 20, -1) == 0);
    CHECK(cogStepIndex(1.0f, 20, 1) == 20);
    CHECK(cogStepIndex(0.5f, 0, 1) == 0);
}

static void testEveryTrackHasItsSteps(void) {
    for (int row = 0; row < COG_SCREEN_TRACK_ROWS; row++) {
        CHECK(cogTrackSteps(COG_TAB_SCREEN, row) > 0);
    }
    // The cell rows under them are not tracks
    for (int row = COG_SCREEN_TRACK_ROWS; row <= COG_SCREEN_ROW_COUNT; row++) {
        CHECK(cogTrackSteps(COG_TAB_SCREEN, row) == 0);
    }

    // Head aim's two step a whole unit a press, and each default, where its
    // tick is, is a step
    int aimLanes[2][4] = {
        { COG_CONTROLS_ROW_AIM_SENSITIVITY, HEAD_AIM_SENSITIVITY_MIN, HEAD_AIM_SENSITIVITY_MAX,
          HEAD_AIM_SENSITIVITY_DEFAULT },
        { COG_CONTROLS_ROW_AIM_DEADZONE, HEAD_AIM_DEADZONE_MIN, HEAD_AIM_DEADZONE_MAX,
          HEAD_AIM_DEADZONE_DEFAULT }
    };
    for (int l = 0; l < 2; l++) {
        int min = aimLanes[l][1];
        int max = aimLanes[l][2];
        int def = aimLanes[l][3];
        int steps = cogTrackSteps(COG_TAB_CONTROLS, aimLanes[l][0]);
        CHECK(steps == max - min);
        int up = cogStepIndex(lanePlace(def, min, max), steps, 1);
        CHECK(laneUnits((float)up / (float)steps, min, max) == def + 1);
        int down = cogStepIndex(lanePlace(def, min, max), steps, -1);
        CHECK(laneUnits((float)down / (float)steps, min, max) == def - 1);
        for (int units = min; units <= max; units++) {
            CHECK(laneUnits(lanePlace(units, min, max), min, max) == units);
        }
    }
    CHECK(cogTrackSteps(COG_TAB_CONTROLS, COG_CONTROLS_ROW_MOTION_SPEED) == 39);   // 10 to 400 in 10s
    CHECK(cogTrackSteps(COG_TAB_ROOM, COG_ROOM_ROW_GLOW_LEVEL) == 20);
    CHECK(cogTrackSteps(COG_TAB_PICTURE, COG_PICTURE_ROW_STATS) == 0);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_SEPARATION) == COG_SEP_STEPS);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_CONVERGENCE) == 100);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_PRESET) == 0);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_SWITCH) == 0 && cogTrackSteps(COG_TAB_3D, COG_ROW3D_SOURCE) == 0);
    // The depth model's five: Edge in 25s, Depth detail and Depth shape in
    // 10s, Motion reset in 5s, Eye balance in 10s, each landing on whole units
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_EDGE) == 4);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_DETAIL) == 20 && cogTrackSteps(COG_TAB_3D, COG_ROW3D_SHAPE) == 20);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_MOTION) == 10);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_BALANCE) == 20);
    CHECK(laneUnits(0.25f, EDGE_SHARPNESS_MIN, EDGE_SHARPNESS_MAX) == 25);
    CHECK(laneUnits(0.5f, DEPTH_SCALE_MIN, DEPTH_SCALE_MAX) == DEPTH_SCALE_DEFAULT);
    CHECK(laneUnits(0.5f, EYE_BALANCE_MIN, EYE_BALANCE_MAX) == EYE_BALANCE_DEFAULT);
    CHECK(cogTrackSteps(COG_TAB_3D, COG_ROW3D_COUNT) == 0);
    // Source SBS or Top-bottom: the five are depth-model rows and dim with the
    // preset and the depth track; the source, convergence and switch stay
    for (int source = 0; source < STEREO_SOURCE_COUNT; source++) {
        for (int row = 0; row < COG_ROW3D_COUNT; row++) {
            int host = source != STEREO_SOURCE_DEPTH;
            int live = row == COG_ROW3D_SOURCE
                    || (host == (row == COG_ROW3D_SWAP)) || row == COG_ROW3D_CONVERGENCE || row == COG_ROW3D_SWITCH;
            CHECK(cog3dRowLive(1, source, row) == live);
            CHECK(cog3dRowLive(0, source, row) == (row == COG_ROW3D_SOURCE));
        }
    }
    CHECK(cogTrackSteps(COG_TAB_ROOM, COG_ROOM_ROW_GLOW) == 0);
    // The About tab has no tracks
    for (int row = 0; row < COG_ROOM_ROW_COUNT; row++) {
        CHECK(cogTrackSteps(COG_TAB_ABOUT, row) == 0);
    }

    // A Room lane's steps land on whole units, so a press always moves the
    // stored value by the same number of them, from wherever a drag left it
    int lanes[2][3] = {
        { COG_ROOM_ROW_BRIGHTNESS, ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX },
        { COG_ROOM_ROW_LIGHT_LEVEL, ROOM_LIGHT_MIN, ROOM_LIGHT_MAX }
    };
    for (int l = 0; l < 2; l++) {
        int steps = cogTrackSteps(COG_TAB_ROOM, lanes[l][0]);
        int min = lanes[l][1];
        int max = lanes[l][2];
        CHECK((max - min) % steps == 0);
        int stride = (max - min) / steps;
        int units = min;
        int presses = 0;
        while (units < max && presses < 1000) {
            int step = cogStepIndex(lanePlace(units, min, max), steps, 1);
            int next = laneUnits((float)step / (float)steps, min, max);
            CHECK(next - units == stride);
            units = next;
            presses++;
        }
        CHECK(presses == steps);
        // From off the grid, down to the step below
        int off = min + stride * 3 + 1;
        int step = cogStepIndex(lanePlace(off, min, max), steps, -1);
        CHECK(laneUnits((float)step / (float)steps, min, max) == min + stride * 3);
    }

    // The Picture tab's picture rows step in whole units, one a press, and every row's
    // default, where its tick is, is a step
    int pictureLanes[PICTURE_VALUES][3] = {
        { PICTURE_BRIGHTNESS_MIN, PICTURE_BRIGHTNESS_MAX, PICTURE_BRIGHTNESS_DEFAULT },
        { PICTURE_CONTRAST_MIN, PICTURE_CONTRAST_MAX, PICTURE_CONTRAST_DEFAULT },
        { PICTURE_GAMMA_MIN, PICTURE_GAMMA_MAX, PICTURE_GAMMA_DEFAULT },
        { PICTURE_SATURATION_MIN, PICTURE_SATURATION_MAX, PICTURE_SATURATION_DEFAULT }
    };
    CHECK(cogTrackSteps(COG_TAB_PICTURE, PICTURE_VALUES) == 0);
    CHECK(cogTrackSteps(COG_TAB_PICTURE, -1) == 0);
    // Background and Glow spread in five percent steps
    CHECK(cogTrackSteps(COG_TAB_ROOM, COG_ROOM_ROW_BG_DIM) == 20);
    CHECK(cogTrackSteps(COG_TAB_ROOM, COG_ROOM_ROW_GLOW_SPREAD) == 18);
    for (int step = 0; step <= 20; step++) {
        CHECK(bgDimClamp(laneUnits((float)step / 20.0f, BG_DIM_MIN, BG_DIM_MAX)) == step * 5);
    }
    for (int row = 0; row < PICTURE_VALUES; row++) {
        int min = pictureLanes[row][0];
        int max = pictureLanes[row][1];
        int def = pictureLanes[row][2];
        int steps = cogTrackSteps(COG_TAB_PICTURE, row);
        CHECK(steps == max - min);
        int up = cogStepIndex(lanePlace(def, min, max), steps, 1);
        CHECK(laneUnits((float)up / (float)steps, min, max) == def + 1);
        int down = cogStepIndex(lanePlace(def, min, max), steps, -1);
        CHECK(laneUnits((float)down / (float)steps, min, max) == def - 1);
        CHECK(laneUnits(lanePlace(def, min, max), min, max) == def);
        CHECK(laneUnits(0.0f, min, max) == min && laneUnits(1.0f, min, max) == max);
    }

    // The tilt and roll steps clear the snap to level either side of it
    float tiltStep = 2.0f * 40.0f / (float)cogTrackSteps(COG_TAB_SCREEN, COG_SLIDER_TILT);
    float rollStep = 2.0f * 90.0f / (float)cogTrackSteps(COG_TAB_SCREEN, COG_SLIDER_ROTATE);
    CHECK(tiltStep * 3.14159265f / 180.0f > 0.0388f);
    CHECK(rollStep * 3.14159265f / 180.0f > 0.0873f);
    // And level is a step of each
    CHECK(cogTrackSteps(COG_TAB_SCREEN, COG_SLIDER_TILT) % 2 == 0);
    CHECK(cogTrackSteps(COG_TAB_SCREEN, COG_SLIDER_ROTATE) % 2 == 0);
}

// The About tab's buttons sit clear of the tab bar and the panel's edges, and
// the report sheet's fields and buttons are where a press on each lands
static void testTheReportParts(void) {
    CHECK(COG_REPORT_T > COG_TAB_BAR_B);
    CHECK(COG_REPORT_B < 1.0f && COG_REPORT_L > 0.0f && COG_REPORT_R < 1.0f);
    CHECK(cogReportButtonAt((COG_REPORT_L + COG_REPORT_R) * 0.5f,
                            (COG_REPORT_T + COG_REPORT_B) * 0.5f));
    CHECK(!cogReportButtonAt(COG_REPORT_L - 0.01f, COG_REPORT_T + 0.01f));
    CHECK(!cogReportButtonAt(0.5f, COG_REPORT_B + 0.01f));
    CHECK(!cogReportButtonAt(0.5f, 0.08f));

    // Ko-fi above the report buttons, with room between, and Report a Problem
    // and Suggest a Feature side by side, apart, spanning Ko-fi's width and more
    // (lane sentry-reports, 1.4.0); Send Saved Reports under them
    CHECK(COG_KOFI_T > COG_TAB_BAR_B && COG_KOFI_T < COG_KOFI_B);
    CHECK(COG_KOFI_B + 0.05f < COG_REPORT_T);
    CHECK(COG_REPORT_L <= COG_KOFI_L && COG_FEATURE_R >= COG_KOFI_R && COG_REPORT_R < COG_FEATURE_L);
    CHECK(COG_FEATURE_T == COG_REPORT_T && COG_FEATURE_B == COG_REPORT_B && COG_FEATURE_R < 1.0f);
    CHECK(COG_QUEUE_T > COG_REPORT_B && COG_QUEUE_B < 0.88f);
    float rowV = (COG_REPORT_T + COG_REPORT_B) * 0.5f;
    CHECK(cogFeatureButtonAt((COG_FEATURE_L + COG_FEATURE_R) * 0.5f, rowV) && !cogReportButtonAt((COG_FEATURE_L + COG_FEATURE_R) * 0.5f, rowV));
    CHECK(!cogFeatureButtonAt((COG_REPORT_L + COG_REPORT_R) * 0.5f, rowV) && !cogFeatureButtonAt(0.5f, rowV));
    CHECK(cogQueueButtonAt(0.5f, (COG_QUEUE_T + COG_QUEUE_B) * 0.5f) && !cogQueueButtonAt(0.5f, rowV));
    // the report sheet's chips sit between the field and the words, each where a press on it lands
    for (int kind = REPORT_KIND_PROBLEM; kind <= REPORT_KIND_CRASH; kind++) {
        for (int i = 0; i < reportChips(kind); i++) {
            float l, r;
            reportChipSpan(kind, i, &l, &r);
            CHECK(l >= reportChipStart(kind) && r <= REPORT_FIELD_R + 1e-4f && l < r);
            CHECK(reportZoneFor((l + r) * 0.5f, (REPORT_CHIP_T + REPORT_CHIP_B) * 0.5f, kind, REPORT_FACE_COMPOSE, 1) == REPORT_ZONE_CHIP + i);
            CHECK(reportZoneFor((l + r) * 0.5f, (REPORT_CHIP_T + REPORT_CHIP_B) * 0.5f, kind, REPORT_FACE_PREVIEW, 1) != REPORT_ZONE_CHIP + i);
        }
    }
    CHECK(reportChips(REPORT_KIND_FEATURE) == REPORT_AREA_CHIPS && reportChips(REPORT_KIND_PROBLEM) == REPORT_DURING_CHIPS &&
          reportChips(REPORT_KIND_CRASH) == 0);
    CHECK(REPORT_NOTE_B < REPORT_GUARD_Y && REPORT_GUARD_Y < REPORT_CHIP_T && REPORT_CHIP_B < REPORT_SEE_T && REPORT_SEE_B < REPORT_BTN_T);
    // the first Send's screen: Cancel and Send only
    int cz[REPORT_BUTTONS_MAX];
    CHECK(reportButtons(REPORT_KIND_PROBLEM, REPORT_FACE_CONSENT, 1, cz) == 2 && cz[0] == REPORT_ZONE_CANCEL && cz[1] == REPORT_ZONE_UPLOAD);
    // a build that cannot send: Cancel and one Save (the zip) for a problem
    CHECK(reportButtons(REPORT_KIND_PROBLEM, REPORT_FACE_COMPOSE, 0, cz) == 2 && cz[1] == REPORT_ZONE_ZIP);
    float kofiV = (COG_KOFI_T + COG_KOFI_B) * 0.5f;
    float reportV = (COG_REPORT_T + COG_REPORT_B) * 0.5f;
    CHECK(cogKofiButtonAt(0.5f, kofiV));
    CHECK(!cogReportButtonAt(0.5f, kofiV));
    CHECK(!cogKofiButtonAt(0.5f, reportV));
    CHECK(!cogKofiButtonAt(0.5f, (COG_KOFI_B + COG_REPORT_T) * 0.5f));
    CHECK(!cogReportButtonAt(0.5f, (COG_KOFI_B + COG_REPORT_T) * 0.5f));
    CHECK(!cogKofiButtonAt(COG_KOFI_R + 0.01f, kofiV));

    float mid = (REPORT_FIELD_L + REPORT_FIELD_R) * 0.5f;
    CHECK(reportZone(mid, (REPORT_NOTE_T + REPORT_NOTE_B) * 0.5f) == REPORT_ZONE_NOTE);
    float btn = (REPORT_BTN_T + REPORT_BTN_B) * 0.5f;
    CHECK(reportZone((REPORT_CANCEL_L + REPORT_CANCEL_R) * 0.5f, btn) == REPORT_ZONE_CANCEL);
    CHECK(reportZone((REPORT_SEND_L + REPORT_SEND_R) * 0.5f, btn) == REPORT_ZONE_SEND);
    CHECK(reportZone((REPORT_ZIP_L + REPORT_ZIP_R) * 0.5f, btn) == REPORT_ZONE_ZIP);
    CHECK(REPORT_CANCEL_R < REPORT_SEND_L && REPORT_SEND_R < REPORT_ZIP_L && REPORT_ZIP_R <= REPORT_FIELD_R);
    // The gap between the buttons, the gap above the buttons, the title
    // and the margins are nothing
    CHECK(reportZone((REPORT_CANCEL_R + REPORT_SEND_L) * 0.5f, btn) == REPORT_ZONE_NONE);
    CHECK(reportZone((REPORT_SEND_R + REPORT_ZIP_L) * 0.5f, btn) == REPORT_ZONE_NONE);
    CHECK(reportZone(mid, (REPORT_NOTE_B + REPORT_BTN_T) * 0.5f) == REPORT_ZONE_NONE);
    CHECK(reportZone(mid, 0.05f) == REPORT_ZONE_NONE);
    CHECK(reportZone(0.02f, (REPORT_NOTE_T + REPORT_NOTE_B) * 0.5f) == REPORT_ZONE_NONE);
    // Top to bottom without overlapping, inside the sheet
    CHECK(REPORT_NOTE_T < REPORT_NOTE_B && REPORT_NOTE_B < REPORT_BTN_T);
    CHECK(REPORT_BTN_T < REPORT_BTN_B && REPORT_BTN_B < 1.0f);
    CHECK(REPORT_CANCEL_R < REPORT_SEND_L);
    // The opening is an event of its own, apart from every zone
    CHECK(REPORT_OPENED > REPORT_ZONE_SEND);
}

// The hand lock hint's two buttons are where a press on each lands, side by
// side under its words and inside the sheet
static void testTheHintButtons(void) {
    float btn = (HINT_BTN_T + HINT_BTN_B) * 0.5f;
    CHECK(handHintZone((HINT_OK_L + HINT_OK_R) * 0.5f, btn) == HINT_ZONE_OK);
    CHECK(handHintZone((HINT_NEVER_L + HINT_NEVER_R) * 0.5f, btn) == HINT_ZONE_NEVER);
    // The gap between them, the margins and the words are nothing
    CHECK(handHintZone((HINT_OK_R + HINT_NEVER_L) * 0.5f, btn) == HINT_ZONE_NONE);
    CHECK(handHintZone(HINT_OK_L - 0.01f, btn) == HINT_ZONE_NONE);
    CHECK(handHintZone(HINT_NEVER_R + 0.01f, btn) == HINT_ZONE_NONE);
    CHECK(handHintZone(0.5f, 0.3f) == HINT_ZONE_NONE);
    CHECK(handHintZone((HINT_OK_L + HINT_OK_R) * 0.5f, HINT_BTN_T - 0.01f) == HINT_ZONE_NONE);
    CHECK(handHintZone((HINT_OK_L + HINT_OK_R) * 0.5f, HINT_BTN_B + 0.01f) == HINT_ZONE_NONE);
    CHECK(HINT_OK_L > 0.0f && HINT_OK_R < HINT_NEVER_L && HINT_NEVER_R < 1.0f);
    CHECK(HINT_BTN_T > 0.5f && HINT_BTN_T < HINT_BTN_B && HINT_BTN_B < 1.0f);
    // The longer label gets the wider button
    CHECK(HINT_NEVER_R - HINT_NEVER_L > HINT_OK_R - HINT_OK_L);
}

// The Ko-fi sheet's one button is where a press on it lands, and the rest of
// the sheet is nothing
static void testTheKofiButton(void) {
    float btn = (KOFI_BTN_T + KOFI_BTN_B) * 0.5f;
    CHECK(kofiSheetZone((KOFI_CLOSE_L + KOFI_CLOSE_R) * 0.5f, btn) == KOFI_ZONE_CLOSE);
    // "Open page" beside it, the two never overlapping
    CHECK(kofiSheetZone((KOFI_OPEN_L + KOFI_OPEN_R) * 0.5f, btn) == KOFI_ZONE_OPEN);
    CHECK(KOFI_OPEN_R < KOFI_CLOSE_L);
    // lane fix-polish: the pair sits in the middle of the sheet, under the title
    CHECK(fabsf((KOFI_OPEN_L + KOFI_CLOSE_R) * 0.5f - 0.5f) < 0.001f);
    CHECK(KOFI_TITLE_V < KOFI_BTN_T && KOFI_BTN_B < 1.0f);
    CHECK(kofiSheetZone(KOFI_OPEN_L - 0.01f, btn) == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone((KOFI_OPEN_R + KOFI_CLOSE_L) * 0.5f, btn) == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone((KOFI_OPEN_L + KOFI_OPEN_R) * 0.5f, KOFI_BTN_T - 0.01f) == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone((KOFI_OPEN_L + KOFI_OPEN_R) * 0.5f, KOFI_BTN_B + 0.01f) == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone(KOFI_CLOSE_L - 0.01f, btn) == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone(KOFI_CLOSE_R + 0.01f, btn) == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone((KOFI_CLOSE_L + KOFI_CLOSE_R) * 0.5f, KOFI_BTN_T - 0.01f)
          == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone((KOFI_CLOSE_L + KOFI_CLOSE_R) * 0.5f, KOFI_BTN_B + 0.01f)
          == KOFI_ZONE_NONE);
    // On the title is nothing
    CHECK(kofiSheetZone(0.5f, KOFI_TITLE_V) == KOFI_ZONE_NONE);
    CHECK(kofiSheetZone(0.5f, 0.1f) == KOFI_ZONE_NONE);
}

// The bar's buttons share one texture, a cell a face. Every face has a cell
// of its own inside the texture, all in one row so the image rect never
// offsets in y, and a face written in lands in its cell the right way up for
// a texture uploaded bottom row first, touching nothing else.
static void testTheButtonCells(void) {
    // Native (lane bar-glare): sixteen cells with Bring here's, the atlas's whole width
    CHECK(BTN_ATLAS_W == 2048 && BTN_ATLAS_H == BUTTON_TEX);
    // Every switch has its on face in the cell after its off face; the Host
    // sheet's button (native) has one face; the 3D button's on faces for the
    // PC's own pair (native, PLAN 4.3) are the last two cells
    CHECK(BTN_CELL_STEREO + 1 < BTN_CELL_RAY && BTN_CELL_RAY + 1 < BTN_CELL_AIM);
    CHECK(BTN_CELL_AIM + 1 < BTN_CELL_PAD && BTN_CELL_PAD + 1 < BTN_CELL_HOST);
    CHECK(BTN_CELL_HOST + 1 == BTN_CELL_STEREO_SBS && BTN_CELL_STEREO_TB + 1 == BTN_CELL_HERE);
    CHECK(BTN_CELL_HERE == BTN_CELLS - 1);
    CHECK(barStereoCell(STEREO_SOURCE_DEPTH, 0) == BTN_CELL_STEREO && barStereoCell(STEREO_SOURCE_SBS, 0) == BTN_CELL_STEREO);
    CHECK(barStereoCell(STEREO_SOURCE_DEPTH, 1) == BTN_CELL_STEREO + 1);
    CHECK(barStereoCell(STEREO_SOURCE_SBS, 1) == BTN_CELL_STEREO_SBS && barStereoCell(STEREO_SOURCE_TB, 1) == BTN_CELL_STEREO_TB);

    int seen[BTN_ATLAS_COLS * BTN_ATLAS_ROWS] = { 0 };
    for (int cell = 0; cell < BTN_CELLS; cell++) {
        int x = -1, y = -1;
        CHECK(buttonCellOrigin(cell, &x, &y));
        CHECK(x >= 0 && x + BUTTON_TEX <= BTN_ATLAS_W);
        CHECK(y >= 0 && y + BUTTON_TEX <= BTN_ATLAS_H);
        CHECK(x % BUTTON_TEX == 0 && y == 0);
        seen[(y / BUTTON_TEX) * BTN_ATLAS_COLS + x / BUTTON_TEX]++;
    }
    for (int i = 0; i < BTN_CELLS; i++) {
        CHECK(seen[i] == 1);
    }
    int x = -1, y = -1;
    CHECK(buttonCellOrigin(0, &x, &y) && x == 0 && y == 0);
    CHECK(buttonCellOrigin(BTN_CELL_STEREO + 1, &x, &y) && x == 640 && y == 0);
    CHECK(buttonCellOrigin(BTN_CELL_PAD + 1, &x, &y) && x == 1408 && y == 0);
    CHECK(!buttonCellOrigin(-1, &x, &y) && x == 0 && y == 0);
    CHECK(!buttonCellOrigin(BTN_CELLS, &x, &y));

    // A face whose every pixel says where it is, put into the cell of the
    // ray's on face
    const size_t faceBytes = (size_t)BUTTON_TEX * BUTTON_TEX * 4;
    const size_t atlasBytes = (size_t)BTN_ATLAS_W * BTN_ATLAS_H * 4;
    unsigned char* face = malloc(faceBytes);
    unsigned char* atlas = calloc(atlasBytes, 1);
    for (int fy = 0; fy < BUTTON_TEX; fy++) {
        for (int fx = 0; fx < BUTTON_TEX; fx++) {
            unsigned char* p = face + ((size_t)fy * BUTTON_TEX + fx) * 4;
            p[0] = (unsigned char)fx;
            p[1] = (unsigned char)fy;
            p[2] = 200;
            p[3] = 255;
        }
    }
    int cell = BTN_CELL_RAY + 1;
    CHECK(buttonCellPut(atlas, cell, face));
    buttonCellOrigin(cell, &x, &y);
    int right = 1;
    int written = 0;
    for (int ty = 0; ty < BTN_ATLAS_H; ty++) {
        for (int tx = 0; tx < BTN_ATLAS_W; tx++) {
            const unsigned char* p = atlas + ((size_t)ty * BTN_ATLAS_W + tx) * 4;
            int inside = tx >= x && tx < x + BUTTON_TEX && ty >= y && ty < y + BUTTON_TEX;
            if (!inside) {
                right &= p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 0;
                continue;
            }
            // The face's top row is the cell's last texel row, since the
            // texture is uploaded bottom row first
            int fx = tx - x;
            int fy = BUTTON_TEX - 1 - (ty - y);
            right &= p[0] == fx && p[1] == fy && p[2] == 200 && p[3] == 255;
            written++;
        }
    }
    CHECK(right);
    CHECK(written == BUTTON_TEX * BUTTON_TEX);

    // Nothing is written for a cell past the grid, or with nothing to write
    unsigned char* before = malloc(atlasBytes);
    memcpy(before, atlas, atlasBytes);
    CHECK(!buttonCellPut(atlas, BTN_CELLS, face));
    CHECK(!buttonCellPut(atlas, -1, face));
    CHECK(!buttonCellPut(atlas, 0, NULL));
    CHECK(!buttonCellPut(NULL, 0, face));
    CHECK(memcmp(before, atlas, atlasBytes) == 0);

    free(before);
    free(face);
    free(atlas);
}

static XrQuaternionf yawPitch(float yaw, float pitch) {
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    Vec3 right = { 1.0f, 0.0f, 0.0f };
    return quatNorm(quatMul(axisAngleQuat(up, yaw), axisAngleQuat(right, pitch)));
}

static float degrees(float rad) {
    return rad * 180.0f / (float)M_PI;
}

static float radians(float deg) {
    return deg * (float)M_PI / 180.0f;
}

// Desk, Couch and Cinema, and the ring that says which one is in force
static void testThePresets(void) {
    LayoutPreset desk = layoutPresetOf(LAYOUT_PRESET_DESK);
    LayoutPreset couch = layoutPresetOf(LAYOUT_PRESET_COUCH);
    LayoutPreset cinema = layoutPresetOf(LAYOUT_PRESET_CINEMA);
    CHECK(desk.distanceCm == 120 && desk.widthCm == 160);
    CHECK(couch.distanceCm == 250 && couch.widthCm == 260);
    CHECK(cinema.distanceCm == 400 && cinema.widthCm == 500);
    // Nearer, smaller to larger, further, and inside what the tracks reach
    CHECK(desk.distanceCm < couch.distanceCm && couch.distanceCm < cinema.distanceCm);
    CHECK(desk.widthCm < couch.widthCm && couch.widthCm < cinema.widthCm);
    for (int i = 0; i < LAYOUT_PRESETS; i++) {
        LayoutPreset p = layoutPresetOf(i);
        CHECK(p.distanceCm >= 20 && p.distanceCm <= 800 && p.widthCm >= 80 && p.widthCm <= 800);
        CHECK(layoutPresetAt(p.distanceCm, p.widthCm) == i);
        // A centimetre of float on the way to the file is still that preset
        CHECK(layoutPresetAt(p.distanceCm + 1, p.widthCm - 1) == i);
        // A hand's worth off is nothing
        CHECK(layoutPresetAt(p.distanceCm + 10, p.widthCm) == -1);
        CHECK(layoutPresetAt(p.distanceCm, p.widthCm + 10) == -1);
    }
    CHECK(layoutPresetAt(300, 300) == -1);
}

// The gaze, held to a pitch a glance up or down cannot pass
static void testTheGaze(void) {
    Vec3 g = layoutGazeDir(yawPitch(0.0f, 0.0f));
    CHECK_NEAR(g.x, 0.0, 1e-5);
    CHECK_NEAR(g.y, 0.0, 1e-5);
    CHECK_NEAR(g.z, -1.0, 1e-5);
    // Turned left by 30 degrees, a positive turn about +y
    g = layoutGazeDir(yawPitch(radians(30.0f), 0.0f));
    CHECK_NEAR(g.x, -sinf(radians(30.0f)), 1e-5);
    CHECK_NEAR(g.z, -cosf(radians(30.0f)), 1e-5);
    // Looking up 20 degrees is kept, 80 is held to the limit with the heading kept
    g = layoutGazeDir(yawPitch(0.0f, radians(20.0f)));
    CHECK_NEAR(degrees(asinf(g.y)), 20.0, 1e-3);
    g = layoutGazeDir(yawPitch(radians(30.0f), radians(80.0f)));
    CHECK_NEAR(degrees(asinf(g.y)), LAYOUT_GAZE_PITCH_MAX_DEG, 1e-3);
    CHECK_NEAR(sqrtf(vecDot(g, g)), 1.0, 1e-5);
    CHECK_NEAR(degrees(atan2f(-g.x, -g.z)), 30.0, 1e-2);
    g = layoutGazeDir(yawPitch(0.0f, radians(-85.0f)));
    CHECK_NEAR(degrees(asinf(g.y)), -LAYOUT_GAZE_PITCH_MAX_DEG, 1e-3);
    // Straight up has no heading and still answers
    g = layoutGazeDir(yawPitch(0.0f, radians(90.0f)));
    CHECK_NEAR(sqrtf(vecDot(g, g)), 1.0, 1e-5);
    CHECK_NEAR(degrees(asinf(g.y)), LAYOUT_GAZE_PITCH_MAX_DEG, 1e-3);
}

// The bar's Bring here, a switch between Desk and the placement it left (or
// Cinema): anything not at the Desk preset goes to Desk, Desk goes back, or to
// Cinema with nothing remembered. Only the Desk preset counts as Desk: a
// screen at Couch or Cinema, or between presets, goes to Desk.
static void testTheBringSwitch(void) {
    LayoutPreset desk = layoutPresetOf(LAYOUT_PRESET_DESK);
    LayoutPreset couch = layoutPresetOf(LAYOUT_PRESET_COUCH);
    LayoutPreset cinema = layoutPresetOf(LAYOUT_PRESET_CINEMA);
    for (int back = 0; back <= 1; back++) {
        CHECK(bringSwitchNext(-1, back) == BRING_TO_DESK);
        CHECK(bringSwitchNext(LAYOUT_PRESET_COUCH, back) == BRING_TO_DESK);
        CHECK(bringSwitchNext(LAYOUT_PRESET_CINEMA, back) == BRING_TO_DESK);
    }
    CHECK(bringSwitchNext(LAYOUT_PRESET_DESK, 1) == BRING_BACK);
    CHECK(bringSwitchNext(LAYOUT_PRESET_DESK, 0) == BRING_TO_CINEMA);
    // The presets themselves, as the cells and this switch read them
    CHECK(layoutPresetAt(desk.distanceCm, desk.widthCm) == LAYOUT_PRESET_DESK);
    CHECK(layoutPresetAt(desk.distanceCm + 2, desk.widthCm - 1) == LAYOUT_PRESET_DESK);
    CHECK(layoutPresetAt(desk.distanceCm + 5, desk.widthCm) == -1);
    CHECK(layoutPresetAt(couch.distanceCm, couch.widthCm) == LAYOUT_PRESET_COUCH);
    CHECK(layoutPresetAt(cinema.distanceCm, cinema.widthCm) == LAYOUT_PRESET_CINEMA);
    // Desk then Cinema, the order the owner asked for, from nothing remembered
    int next = bringSwitchNext(layoutPresetAt(300, 300), 0);
    CHECK(next == BRING_TO_DESK);
    next = bringSwitchNext(layoutPresetAt(desk.distanceCm, desk.widthCm), 1);
    CHECK(next == BRING_BACK);
}

// Bring here: where the head looks, as far off as it was, facing the head,
// tilt and roll as they were
static void testBringHere(void) {
    // A screen 3 m ahead at head height, tipped back 10 degrees and rolled 5
    Vec3 back = { 0.0f, 0.0f, 1.0f };
    XrPosef screen;
    memset(&screen, 0, sizeof(screen));
    screen.position.z = -3.0f;
    Vec3 right = { 1.0f, 0.0f, 0.0f };
    XrQuaternionf tilt = axisAngleQuat(right, radians(-10.0f));
    XrQuaternionf roll = axisAngleQuat(back, radians(5.0f));
    screen.orientation = quatNorm(quatMul(tilt, roll));
    Vec3 fwd0 = quatRotate(screen.orientation, back);

    // The head at the origin turned 90 degrees to the left and 15 up
    XrPosef head;
    memset(&head, 0, sizeof(head));
    head.orientation = yawPitch(radians(90.0f), radians(15.0f));
    XrPosef out = layoutBringHere(screen, head);
    Vec3 gaze = layoutGazeDir(head.orientation);
    CHECK_NEAR(out.position.x, gaze.x * 3.0, 1e-4);
    CHECK_NEAR(out.position.y, gaze.y * 3.0, 1e-4);
    CHECK_NEAR(out.position.z, gaze.z * 3.0, 1e-4);
    Vec3 p = { out.position.x, out.position.y, out.position.z };
    CHECK_NEAR(sqrtf(vecDot(p, p)), 3.0, 1e-4);
    // It faces the head: its forward axis points back along the heading
    Vec3 fwd = quatRotate(out.orientation, back);
    CHECK_NEAR(atan2f(fwd.x, fwd.z), atan2f(-p.x, -p.z), 1e-4);
    // And the tilt is the tilt it had
    CHECK_NEAR(asinf(fwd.y), asinf(fwd0.y), 1e-4);

    // The head not at the seat: the screen goes to the head, not the seat
    head.position.x = 1.0f;
    head.position.z = 0.5f;
    head.orientation = yawPitch(0.0f, 0.0f);
    out = layoutBringHere(screen, head);
    // Its distance from the head is the distance it had from the head
    Vec3 d0 = { screen.position.x - head.position.x, screen.position.y - head.position.y,
                screen.position.z - head.position.z };
    Vec3 d1 = { out.position.x - head.position.x, out.position.y - head.position.y,
                out.position.z - head.position.z };
    CHECK_NEAR(sqrtf(vecDot(d1, d1)), sqrtf(vecDot(d0, d0)), 1e-4);
    CHECK_NEAR(out.position.x, 1.0, 1e-4);
    CHECK_NEAR(out.position.z, 0.5 - sqrtf(vecDot(d0, d0)), 1e-4);

    // Right over the head there is nothing to face: the orientation stays
    Vec3 above = { 1.0f, 2.0f, 0.5f };
    Vec3 headAt = { 1.0f, 0.0f, 0.5f };
    XrQuaternionf same = layoutFaceHead(screen.orientation, above, headAt);
    CHECK_NEAR(same.w, screen.orientation.w, 1e-6);
    CHECK_NEAR(same.x, screen.orientation.x, 1e-6);
}

// The leash: past it in yaw or in pitch and not before
static void testTheLeash(void) {
    float leash = radians(25.0f);
    Vec3 ahead = layoutGazeDir(yawPitch(0.0f, 0.0f));
    CHECK(!followOutsideLeash(ahead, ahead, leash));
    CHECK(!followOutsideLeash(ahead, layoutGazeDir(yawPitch(radians(24.0f), 0.0f)), leash));
    CHECK(followOutsideLeash(ahead, layoutGazeDir(yawPitch(radians(26.0f), 0.0f)), leash));
    CHECK(followOutsideLeash(ahead, layoutGazeDir(yawPitch(radians(-26.0f), 0.0f)), leash));
    CHECK(!followOutsideLeash(ahead, layoutGazeDir(yawPitch(0.0f, radians(24.0f))), leash));
    CHECK(followOutsideLeash(ahead, layoutGazeDir(yawPitch(0.0f, radians(26.0f))), leash));
    CHECK(followOutsideLeash(ahead, layoutGazeDir(yawPitch(0.0f, radians(-26.0f))), leash));
    // Both at once, each inside it: still inside
    CHECK(!followOutsideLeash(ahead, layoutGazeDir(yawPitch(radians(20.0f), radians(20.0f))), leash));
    // The short way round: a screen at 170 left and a gaze at 170 right are 20 apart
    Vec3 left = layoutGazeDir(yawPitch(radians(170.0f), 0.0f));
    Vec3 rightish = layoutGazeDir(yawPitch(radians(-170.0f), 0.0f));
    CHECK(!followOutsideLeash(left, rightish, leash));
    // A tighter and a looser leash move the line
    CHECK(followOutsideLeash(ahead, layoutGazeDir(yawPitch(radians(12.0f), 0.0f)), radians(10.0f)));
    CHECK(!followOutsideLeash(ahead, layoutGazeDir(yawPitch(radians(50.0f), 0.0f)), radians(60.0f)));
}

// Inside the leash the screen does not move at all; past it, it eases to the
// gaze over FOLLOW_EASE_SEC, monotonically, and then stays
static void testTheEase(void) {
    float leash = radians(25.0f);
    FollowState st;
    followReset(&st);
    Vec3 ahead = layoutGazeDir(yawPitch(0.0f, 0.0f));
    // A head that wanders inside the leash for a long time moves nothing
    for (int i = 0; i < 200; i++) {
        float a = radians(20.0f) * sinf(0.1f * (float)i);
        Vec3 out = followStep(&st, ahead, layoutGazeDir(yawPitch(a, 0.0f)), 1.0f / 90.0f, leash);
        CHECK(out.x == ahead.x && out.y == ahead.y && out.z == ahead.z);
        CHECK(!st.easing);
    }
    // Out to 60 degrees and held there
    Vec3 gaze = layoutGazeDir(yawPitch(radians(60.0f), 0.0f));
    Vec3 dir = ahead;
    float dt = 1.0f / 90.0f;
    float lastGap = 1e9f;
    int frames = 0;
    int landed = 0;
    for (int i = 0; i < 200; i++) {
        dir = followStep(&st, dir, gaze, dt, leash);
        frames++;
        float gap = acosf(fminf(1.0f, vecDot(dir, gaze)));
        CHECK(gap <= lastGap + 1e-5f);
        lastGap = gap;
        CHECK_NEAR(sqrtf(vecDot(dir, dir)), 1.0, 1e-4);
        if (!st.easing) {
            landed = 1;
            break;
        }
    }
    CHECK(landed);
    // About 0.6 s of frames, give or take the one that crosses the line
    CHECK(frames >= (int)(FOLLOW_EASE_SEC / dt) - 1 && frames <= (int)(FOLLOW_EASE_SEC / dt) + 2);
    CHECK_NEAR(vecDot(dir, gaze), 1.0, 1e-5);
    // Landed means world locked again: no more movement while the gaze stays
    Vec3 held = followStep(&st, dir, gaze, dt, leash);
    CHECK(held.x == dir.x && held.y == dir.y && held.z == dir.z);
    // The way is a great circle at a steady yaw: halfway in time is halfway
    // round (smoothstep is 0.5 at the middle)
    followReset(&st);
    dir = ahead;
    float total = acosf(vecDot(ahead, gaze));
    int half = (int)(0.5f * FOLLOW_EASE_SEC / dt);
    for (int i = 0; i < half; i++) {
        dir = followStep(&st, dir, gaze, dt, leash);
    }
    float done = acosf(vecDot(ahead, dir)) / total;
    CHECK(done > 0.4f && done < 0.6f);
    // It starts slow: the first frame covers a fraction of an even pace
    followReset(&st);
    Vec3 first = followStep(&st, ahead, gaze, dt, leash);
    CHECK(acosf(vecDot(ahead, first)) < total * dt / FOLLOW_EASE_SEC);
    // A zero or negative step does not run the ease backwards or forwards
    followReset(&st);
    Vec3 none = followStep(&st, ahead, gaze, 0.0f, leash);
    CHECK_NEAR(vecDot(none, ahead), 1.0, 1e-6);
}

// A gaze that moves on during the ease is chased, from where the screen is
static void testTheEaseChasesTheGaze(void) {
    float leash = radians(25.0f);
    float dt = 1.0f / 90.0f;
    FollowState st;
    followReset(&st);
    Vec3 ahead = layoutGazeDir(yawPitch(0.0f, 0.0f));
    Vec3 gazeA = layoutGazeDir(yawPitch(radians(50.0f), 0.0f));
    Vec3 gazeB = layoutGazeDir(yawPitch(radians(-50.0f), 0.0f));
    Vec3 dir = ahead;
    for (int i = 0; i < 20; i++) {
        dir = followStep(&st, dir, gazeA, dt, leash);
    }
    CHECK(st.easing);
    Vec3 mid = dir;
    // The head swings the other way: the ease restarts from here, not from ahead
    dir = followStep(&st, dir, gazeB, dt, leash);
    CHECK(st.easing);
    CHECK(acosf(fminf(1.0f, vecDot(dir, mid))) < radians(2.0f));
    for (int i = 0; i < 100 && st.easing; i++) {
        dir = followStep(&st, dir, gazeB, dt, leash);
    }
    CHECK(!st.easing);
    CHECK_NEAR(vecDot(dir, gazeB), 1.0, 1e-5);
    // A gaze that stays near where the ease is headed (inside half a leash)
    // does not restart it
    followReset(&st);
    dir = ahead;
    for (int i = 0; i < 20; i++) {
        dir = followStep(&st, dir, gazeA, dt, leash);
    }
    float t = st.t;
    dir = followStep(&st, dir, layoutGazeDir(yawPitch(radians(55.0f), 0.0f)), dt, leash);
    CHECK(st.t > t);
}

// The screen along a direction from the head, facing it, as far as it was
static void testTheScreenAlong(void) {
    XrPosef screen;
    memset(&screen, 0, sizeof(screen));
    screen.orientation.w = 1.0f;
    screen.position.z = -2.0f;
    Vec3 head = { 0.0f, 0.0f, 0.0f };
    Vec3 dir = layoutGazeDir(yawPitch(radians(45.0f), 0.0f));
    XrPosef out = layoutScreenAlong(screen, head, dir);
    CHECK_NEAR(out.position.x, dir.x * 2.0, 1e-5);
    CHECK_NEAR(out.position.z, dir.z * 2.0, 1e-5);
    Vec3 back = { 0.0f, 0.0f, 1.0f };
    Vec3 fwd = quatRotate(out.orientation, back);
    // Facing back at the head: along minus the direction it sits in
    CHECK_NEAR(fwd.x, -dir.x, 1e-4);
    CHECK_NEAR(fwd.z, -dir.z, 1e-4);
}

// The width that keeps a screen the same size in the view
static void testAngularWidth(void) {
    // Pushed from 2 m to 4 m, twice as wide; pulled to 1 m, half as wide
    CHECK_NEAR(layoutAngularWidth(2.0f, 2.0f, 4.0f, 0.8f, 8.0f), 4.0, 1e-6);
    CHECK_NEAR(layoutAngularWidth(2.0f, 2.0f, 1.0f, 0.8f, 8.0f), 1.0, 1e-6);
    // The angle it covers is the same: width over distance
    CHECK_NEAR(layoutAngularWidth(3.0f, 3.0f, 5.0f, 0.8f, 8.0f) / 5.0f, 3.0f / 3.0f, 1e-6);
    // Held to the widths a screen may have
    CHECK_NEAR(layoutAngularWidth(2.0f, 1.0f, 8.0f, 0.8f, 8.0f), 8.0, 1e-6);
    CHECK_NEAR(layoutAngularWidth(1.0f, 4.0f, 1.0f, 0.8f, 8.0f), 0.8, 1e-6);
    // Nothing to go by: untouched
    CHECK_NEAR(layoutAngularWidth(2.0f, 0.0f, 4.0f, 0.8f, 8.0f), 2.0, 1e-6);
    CHECK_NEAR(layoutAngularWidth(2.0f, 2.0f, 0.0f, 0.8f, 8.0f), 2.0, 1e-6);
}

// Native (lane wave3-visual): the Picture tab's Background and Glow edge, the
// backdrop behind the views, and 3D Eye Balance
static void testTheSurroundings(void) {
    // Background dim: held to five percent steps and to its lane
    CHECK(bgDimClamp(0) == 0 && bgDimClamp(100) == 100);
    CHECK(bgDimClamp(2) == 0 && bgDimClamp(3) == 5 && bgDimClamp(47) == 45 && bgDimClamp(48) == 50);
    CHECK(bgDimClamp(-30) == 0 && bgDimClamp(130) == 100 && bgDimClamp(103) == 100);
    CHECK_NEAR(bgDimKeep(0), 1.0, 1e-6);
    CHECK_NEAR(bgDimKeep(25), 0.75, 1e-6);
    CHECK_NEAR(bgDimKeep(100), 0.0, 1e-6);
    CHECK_NEAR(bgDimKeep(-5), 1.0, 1e-6);
    CHECK_NEAR(bgDimKeep(500), 0.0, 1e-6);

    // The backdrop: black at the dim's alpha over the cameras, the void's
    // colour taken down by it, nothing in a room or for a black void
    float out[4];
    const float orange[3] = { 1.0f, 0.5f, 0.0f };
    const float black[3] = { 0.0f, 0.0f, 0.0f };
    CHECK(backdropFor(BACKDROP_PASSTHROUGH, 0, black, out) == 1);
    CHECK(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f && out[3] == 0.0f);
    CHECK(backdropFor(BACKDROP_PASSTHROUGH, 40, orange, out) == 1);
    CHECK(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f);
    CHECK_NEAR(out[3], 0.4, 1e-6);
    CHECK(backdropFor(BACKDROP_PASSTHROUGH, 100, black, out) == 1);
    CHECK_NEAR(out[3], 1.0, 1e-6);
    CHECK(backdropFor(BACKDROP_VOID, 0, orange, out) == 1);
    CHECK_NEAR(out[0], 1.0, 1e-6);
    CHECK_NEAR(out[1], 0.5, 1e-6);
    CHECK_NEAR(out[3], 1.0, 1e-6);
    CHECK(backdropFor(BACKDROP_VOID, 50, orange, out) == 1);
    CHECK_NEAR(out[0], 0.5, 1e-6);
    CHECK_NEAR(out[1], 0.25, 1e-6);
    CHECK(backdropFor(BACKDROP_VOID, 100, orange, out) == 0);   // dimmed to black
    CHECK(backdropFor(BACKDROP_VOID, 0, black, out) == 0);      // a black void has no layer
    CHECK(backdropFor(BACKDROP_VOID, 0, NULL, out) == 0);
    CHECK(backdropFor(BACKDROP_NONE, 30, orange, out) == 0);
    CHECK(out[3] == 0.0f);
    // sRGB to the linear value an _SRGB target is cleared with
    CHECK_NEAR(srgbToLinear(0.0f), 0.0, 1e-7);
    CHECK_NEAR(srgbToLinear(1.0f), 1.0, 1e-6);
    CHECK_NEAR(srgbToLinear(0.5f), 0.2140, 1e-3);
    CHECK_NEAR(srgbToLinear(0.02f), 0.02 / 12.92, 1e-6);

    // 3D Eye Balance: even by default, the total between the eyes never changes
    float l, r;
    eyeShares(0.0f, &l, &r);
    CHECK(l == 1.0f && r == 1.0f);
    CHECK(eyeShareReach(0.0f) == 1.0f);
    eyeShares(1.0f, &l, &r);
    CHECK(l == 2.0f && r == 0.0f);
    eyeShares(-1.0f, &l, &r);
    CHECK(l == 0.0f && r == 2.0f);
    for (int p = EYE_BALANCE_MIN; p <= EYE_BALANCE_MAX; p += 5) {
        float b = eyeBalanceOf(p);
        eyeShares(b, &l, &r);
        CHECK_NEAR(l + r, 2.0, 1e-5);
        CHECK(l >= 0.0f && r >= 0.0f);
        CHECK_NEAR(eyeShareReach(b), fmaxf(l, r), 1e-5);
        // positive balance favours the left eye, negative the right
        CHECK((p > 0) == (l > r) && (p < 0) == (r > l));
    }
    CHECK_NEAR(eyeBalanceOf(50), 0.5, 1e-6);
    CHECK_NEAR(eyeBalanceOf(500), 1.0, 1e-6);
    CHECK_NEAR(eyeBalanceOf(-500), -1.0, 1e-6);
    eyeShares(7.0f, &l, &r);
    CHECK(l == 2.0f && r == 0.0f);
    CHECK_NEAR(eyeShareReach(-7.0f), 2.0, 1e-6);
}

// PLAN 4.3, the host-rendered pair's arithmetic: which half each eye shows
// (and the swap), the picture a half size and a full size pair makes, where
// the pointer goes, each half's rectangle, and the letterbox detector standing
// down for a pair.
static void testTheSbsPair(void) {
    // Eye 0 the left (top) half, eye 1 the right (bottom); swapped, exchanged
    CHECK(sbsEyeHalf(0, 0) == 0 && sbsEyeHalf(1, 0) == 1);
    CHECK(sbsEyeHalf(0, 1) == 1 && sbsEyeHalf(1, 1) == 0);
    CHECK(sbsEyeHalf(2, 0) == 0 && sbsEyeHalf(-1, 1) == 1);
    // The two eyes never read the same half, swapped or not
    for (int swap = 0; swap < 2; swap++) {
        CHECK(sbsEyeHalf(0, swap) != sbsEyeHalf(1, swap));
    }
    // Swapping twice is the identity
    for (int eye = 0; eye < 2; eye++) {
        CHECK(sbsEyeHalf(sbsEyeHalf(eye, 1), 1) == eye);
    }

    int w, h;
    // Half size: the frame's own shape, whatever the layout
    sbsPictureSize(STEREO_SOURCE_SBS, 0, 1920, 1080, &w, &h);
    CHECK(w == 1920 && h == 1080);
    sbsPictureSize(STEREO_SOURCE_TB, 0, 1920, 1080, &w, &h);
    CHECK(w == 1920 && h == 1080);
    // Full size: one eye's half is the picture
    sbsPictureSize(STEREO_SOURCE_SBS, 1, 3840, 1080, &w, &h);
    CHECK(w == 1920 && h == 1080);
    sbsPictureSize(STEREO_SOURCE_TB, 1, 1920, 2160, &w, &h);
    CHECK(w == 1920 && h == 1080);
    sbsPictureSize(STEREO_SOURCE_SBS, 1, 1, 1, &w, &h);
    CHECK(w == 1 && h == 1);
    sbsPictureSize(STEREO_SOURCE_TB, 1, 1, 1, &w, &h);
    CHECK(w == 1 && h == 1);
    // Native (lane detect-160): [screen] shape. As sent it is sbsPictureSize's, and a pair shown whole its frame
    static const struct { int source, full; } PAIR[] = {
        { STEREO_SOURCE_DEPTH, 0 }, { STEREO_SOURCE_SBS, 0 }, { STEREO_SOURCE_SBS, 1 }, { STEREO_SOURCE_TB, 0 }, { STEREO_SOURCE_TB, 1 },
    };
    static const int FRAMES[][2] = { { 1920, 1080 }, { 1280, 1024 }, { 3840, 2160 }, { 3840, 1080 }, { 5120, 1440 }, { 1920, 2160 }, { 640, 480 } };
    static const double WANT[] = { 0.0, 4.0 / 3.0, 1.6, 16.0 / 9.0, 64.0 / 27.0, 32.0 / 9.0 };
    for (int p = 0; p < 5; p++) {
        for (int f = 0; f < 7; f++) {
            int fw = FRAMES[f][0], fh = FRAMES[f][1], ew = fw, eh = fh, ww, wh;
            if (PAIR[p].source != STEREO_SOURCE_DEPTH) sbsPictureSize(PAIR[p].source, PAIR[p].full, fw, fh, &ew, &eh);
            for (int k = -1; k <= PICTURE_SHAPE_COUNT; k++) {
                pictureShownSize(k, PAIR[p].source, PAIR[p].full, 0, fw, fh, &w, &h);
                pictureShownSize(k, PAIR[p].source, PAIR[p].full, 1, fw, fh, &ww, &wh);
                if (k <= PICTURE_SHAPE_SENT || k >= PICTURE_SHAPE_COUNT) {
                    CHECK(w == ew && h == eh && ww == fw && wh == fh);
                    continue;
                }
                CHECK(fabs((double)w / h / WANT[k] - 1.0) < 0.021);   // the shape asked for
                CHECK(fabs((double)ww / w - (double)fw / ew) < 0.01 && fabs((double)wh / h - (double)fh / eh) < 0.01);
                CHECK((double)ww * wh < 2.01 * fw * fh);
                CHECK(ww <= (fw > PICTURE_SHAPE_WIDEST ? fw : PICTURE_SHAPE_WIDEST) + 1);
                CHECK(w >= ew || h >= eh);
            }
        }
    }
    // The side that has to grow does, and a size of that shape already stays as it is
    pictureShownSize(PICTURE_SHAPE_4_3, STEREO_SOURCE_DEPTH, 0, 0, 1920, 1080, &w, &h);
    CHECK(w == 1920 && h == 1440);
    pictureShownSize(PICTURE_SHAPE_16_9, STEREO_SOURCE_DEPTH, 0, 0, 1600, 1200, &w, &h);
    CHECK(w == 2133 && h == 1200);
    pictureShownSize(PICTURE_SHAPE_32_9, STEREO_SOURCE_DEPTH, 0, 0, 2560, 1440, &w, &h);
    CHECK(w == 5120 && h == 1440);
    pictureShownSize(PICTURE_SHAPE_32_9, STEREO_SOURCE_DEPTH, 0, 0, 3840, 2160, &w, &h);
    CHECK(w == 5120 && h == 1440);
    pictureShownSize(PICTURE_SHAPE_21_9, STEREO_SOURCE_DEPTH, 0, 0, 3440, 1440, &w, &h);
    CHECK(w == 3440 && h == 1440);
    pictureShownSize(PICTURE_SHAPE_21_9, STEREO_SOURCE_DEPTH, 0, 0, 3840, 1600, &w, &h);
    CHECK(w == 3840 && h == 1600);
    pictureShownSize(PICTURE_SHAPE_16_9, STEREO_SOURCE_SBS, 1, 0, 3840, 1080, &w, &h);
    CHECK(w == 1920 && h == 1080);
    pictureShownSize(PICTURE_SHAPE_16_9, STEREO_SOURCE_DEPTH, 0, 0, 0, 0, &w, &h);
    CHECK(w == 0 && h == 0);

    // The pointer lands on the left (top) eye's half, the other axis whole
    float u = 0.5f, v = 0.4f;
    sbsPointerUv(STEREO_SOURCE_SBS, &u, &v);
    CHECK_NEAR(u, 0.25, 1e-6);
    CHECK_NEAR(v, 0.4, 1e-6);
    u = 1.0f;
    v = 1.0f;
    sbsPointerUv(STEREO_SOURCE_SBS, &u, &v);
    CHECK_NEAR(u, 0.5, 1e-6);
    CHECK_NEAR(v, 1.0, 1e-6);
    u = 0.5f;
    v = 0.4f;
    sbsPointerUv(STEREO_SOURCE_TB, &u, &v);
    CHECK_NEAR(u, 0.5, 1e-6);
    CHECK_NEAR(v, 0.2, 1e-6);
    // Native (lane picture-160): only a pair drawn for both eyes is made of halves; whole, the point is the desktop's
    CHECK(pairShownSource(DEPTH_MODE_SBS, STEREO_SOURCE_SBS, 2) == STEREO_SOURCE_SBS);
    CHECK(pairShownSource(DEPTH_MODE_SBS, STEREO_SOURCE_TB, 2) == STEREO_SOURCE_TB);
    CHECK(pairShownSource(DEPTH_MODE_SBS, STEREO_SOURCE_SBS, 1) == STEREO_SOURCE_DEPTH);
    CHECK(pairShownSource(DEPTH_MODE_SBS, STEREO_SOURCE_TB, 1) == STEREO_SOURCE_DEPTH);
    CHECK(pairShownSource(DEPTH_MODE_MODEL, STEREO_SOURCE_DEPTH, 2) == STEREO_SOURCE_DEPTH);
    u = 0.5f;
    v = 0.4f;
    sbsPointerUv(pairShownSource(DEPTH_MODE_SBS, STEREO_SOURCE_SBS, 1), &u, &v);
    CHECK(u == 0.5f && v == 0.4f);

    // Each half's rectangle: side by side, left then right; top-bottom, top
    // then bottom; together they tile the frame with no overlap and no gap
    int r[4];
    sbsHalfRect(STEREO_SOURCE_SBS, 0, 3840, 1080, r);
    CHECK(r[0] == 0 && r[1] == 0 && r[2] == 1920 && r[3] == 1080);
    sbsHalfRect(STEREO_SOURCE_SBS, 1, 3840, 1080, r);
    CHECK(r[0] == 1920 && r[1] == 0 && r[2] == 1920 && r[3] == 1080);
    sbsHalfRect(STEREO_SOURCE_TB, 0, 1920, 2160, r);
    CHECK(r[0] == 0 && r[1] == 0 && r[2] == 1920 && r[3] == 1080);
    sbsHalfRect(STEREO_SOURCE_TB, 1, 1920, 2160, r);
    CHECK(r[0] == 0 && r[1] == 1080 && r[2] == 1920 && r[3] == 1080);
    // A half size pair's halves are half the frame the same way
    sbsHalfRect(STEREO_SOURCE_SBS, 1, 1920, 1080, r);
    CHECK(r[0] == 960 && r[2] == 960 && r[3] == 1080);
    sbsHalfRect(STEREO_SOURCE_TB, 1, 1920, 1080, r);
    CHECK(r[1] == 540 && r[2] == 1920 && r[3] == 540);
    // The half's size is the full size picture's
    sbsPictureSize(STEREO_SOURCE_SBS, 1, 3840, 1080, &w, &h);
    sbsHalfRect(STEREO_SOURCE_SBS, 0, 3840, 1080, r);
    CHECK(r[2] == w && r[3] == h);

    // The letterbox detector: on for the model and the test patterns, never
    // for a host-rendered pair; off stays off
    CHECK(ambiBarDetectApplies(1, DEPTH_MODE_MODEL) && ambiBarDetectApplies(1, DEPTH_MODE_OFF));
    CHECK(ambiBarDetectApplies(1, DEPTH_MODE_FLAT) && ambiBarDetectApplies(1, DEPTH_MODE_SHIFTTEST));
    CHECK(!ambiBarDetectApplies(1, DEPTH_MODE_SBS));
    CHECK(!ambiBarDetectApplies(0, DEPTH_MODE_MODEL) && !ambiBarDetectApplies(0, DEPTH_MODE_SBS));
}

// ---- zoom and pan (PLAN 4b.6): the part of the picture shown, inside the eye's half ----------

static void rectNear(const float r[4], double x0, double y0, double w, double h) {
    CHECK_NEAR(r[0], x0, 1e-5);
    CHECK_NEAR(r[1], y0, 1e-5);
    CHECK_NEAR(r[2], w, 1e-5);
    CHECK_NEAR(r[3], h, 1e-5);
}

static void testTheZoom(void) {
    float r[4];
    // 100 shows it all, whatever the centre says
    zoomRect(100, 0, 100, r);
    rectNear(r, 0, 0, 1, 1);
    zoomRect(100, 50, 50, r);
    rectNear(r, 0, 0, 1, 1);
    // 200 about the middle is the middle quarter; 400 a sixteenth of the area
    zoomRect(200, 50, 50, r);
    rectNear(r, 0.25, 0.25, 0.5, 0.5);
    zoomRect(400, 50, 50, r);
    rectNear(r, 0.375, 0.375, 0.25, 0.25);
    // A centre near an edge is held where the part still fits (the zoom's w
    // and h stay, the part slides in)
    zoomRect(200, 0, 100, r);
    rectNear(r, 0, 0.5, 0.5, 0.5);
    zoomRect(200, 100, 0, r);
    rectNear(r, 0.5, 0, 0.5, 0.5);
    zoomRect(400, 10, 95, r);
    rectNear(r, 0, 0.75, 0.25, 0.25);
    zoomRect(200, 30, 70, r);
    rectNear(r, 0.05, 0.45, 0.5, 0.5);
    // Out of range values are held to the range
    zoomRect(50, 50, 50, r);
    rectNear(r, 0, 0, 1, 1);
    zoomRect(900, -20, 300, r);
    rectNear(r, 0, 0.75, 0.25, 0.25);
    // Whatever the settings, the part is the picture's shape and inside it
    for (int pct = 100; pct <= 400; pct += 7) {
        for (int c = 0; c <= 100; c += 5) {
            zoomRect(pct, c, 100 - c, r);
            CHECK(r[0] >= 0.0f && r[1] >= 0.0f && r[0] + r[2] <= 1.0f + 1e-6f && r[1] + r[3] <= 1.0f + 1e-6f);
            CHECK_NEAR(r[2], 100.0 / pct, 1e-5);
            CHECK(r[2] == r[3]);
        }
    }

    // The rungs: up, down, the ends, and a value between them
    CHECK(zoomStepPct(100, 1) == 125 && zoomStepPct(125, 1) == 150 && zoomStepPct(175, 1) == 200);
    CHECK(zoomStepPct(200, 1) == 250 && zoomStepPct(350, 1) == 400 && zoomStepPct(400, 1) == 400);
    CHECK(zoomStepPct(400, -1) == 350 && zoomStepPct(250, -1) == 200 && zoomStepPct(125, -1) == 100);
    CHECK(zoomStepPct(100, -1) == 100);
    CHECK(zoomStepPct(160, 1) == 175 && zoomStepPct(160, -1) == 150);
    CHECK(zoomStepPct(300, 0) == 100 && zoomStepPct(100, 0) == 100);
    // Every rung is inside the setting's range, and going up from the bottom reaches the top
    int pct = ZOOM_MIN_PCT, steps = 0;
    while (zoomStepPct(pct, 1) != pct) {
        pct = zoomStepPct(pct, 1);
        steps++;
    }
    CHECK(pct == ZOOM_MAX_PCT && steps == 8);

    // The pointer through the part shown, and back: the corners of the screen
    // are the corners of the part, and the middle its middle
    zoomRect(200, 100, 0, r);
    float u = 0.0f, v = 0.0f;
    zoomPointerUv(r, &u, &v);
    CHECK_NEAR(u, 0.5, 1e-6);
    CHECK_NEAR(v, 0.0, 1e-6);
    u = 1.0f;
    v = 1.0f;
    zoomPointerUv(r, &u, &v);
    CHECK_NEAR(u, 1.0, 1e-6);
    CHECK_NEAR(v, 0.5, 1e-6);
    for (int pct = 100; pct <= 400; pct += 25) {
        for (int c = 0; c <= 100; c += 25) {
            zoomRect(pct, c, 100 - c, r);
            for (int i = 0; i <= 4; i++) {
                for (int j = 0; j <= 4; j++) {
                    float a = i / 4.0f, b = j / 4.0f, x = a, y = b;
                    zoomPointerUv(r, &x, &y);
                    CHECK(x >= -1e-6f && x <= 1.0f + 1e-6f && y >= -1e-6f && y <= 1.0f + 1e-6f);
                    zoomScreenUv(r, &x, &y);
                    CHECK_NEAR(x, a, 1e-5);
                    CHECK_NEAR(y, b, 1e-5);
                }
            }
        }
    }
    // A picture point outside the part is off the screen
    zoomRect(200, 50, 50, r);
    u = 0.1f;
    v = 0.9f;
    zoomScreenUv(r, &u, &v);
    CHECK(u < 0.0f && v > 1.0f);

    // Zooming about the pointer: the picture point under it stays put
    int cx, cy;
    zoomAnchorCentre(100, 50, 50, 200, 0.8f, 0.2f, &cx, &cy);
    zoomRect(200, cx, cy, r);
    u = 0.8f;
    v = 0.2f;
    zoomPointerUv(r, &u, &v);
    CHECK_NEAR(u, 0.8, 0.01);
    CHECK_NEAR(v, 0.2, 0.01);
    // At the corner it is the corner part
    zoomAnchorCentre(100, 50, 50, 400, 1.0f, 0.0f, &cx, &cy);
    zoomRect(400, cx, cy, r);
    rectNear(r, 0.75, 0, 0.25, 0.25);
    CHECK(cx == ZOOM_PAN_MAX && cy == ZOOM_PAN_MIN);
    // In twice at the same spot and out once: still the point under the pointer
    float hu = 0.7f, hv = 0.35f;
    int z = 100, zx = 50, zy = 50;
    float want[2];
    {
        float q[4];
        zoomRect(z, zx, zy, q);
        want[0] = q[0] + hu * q[2];
        want[1] = q[1] + hv * q[3];
    }
    int path[3] = { 150, 250, 200 };
    for (int i = 0; i < 3; i++) {
        zoomAnchorCentre(z, zx, zy, path[i], hu, hv, &zx, &zy);
        z = path[i];
        zoomRect(z, zx, zy, r);
        CHECK_NEAR(r[0] + hu * r[2], want[0], 0.012);
        CHECK_NEAR(r[1] + hv * r[3], want[1], 0.012);
    }
    // Out to the whole picture is the middle again, wherever the pointer was
    zoomAnchorCentre(z, zx, zy, 100, 0.1f, 0.9f, &cx, &cy);
    CHECK(cx == 50 && cy == 50);
    // A pointer at the middle of the view leaves a centred zoom centred
    zoomAnchorCentre(100, 50, 50, 300, 0.5f, 0.5f, &cx, &cy);
    CHECK(cx == 50 && cy == 50);

    // Inside the eye's half. Not zoomed, the picture is the half (the whole
    // frame for a flat one); zoomed, the part sits inside it and never crosses the seam
    videoShownRect(STEREO_SOURCE_DEPTH, NULL, r);
    rectNear(r, 0, 0, 1, 1);
    videoShownRect(STEREO_SOURCE_SBS, NULL, r);
    rectNear(r, 0, 0, 0.5, 1);
    videoShownRect(STEREO_SOURCE_TB, NULL, r);
    rectNear(r, 0, 0, 1, 0.5);
    float z4[4];
    zoomRect(200, 50, 50, z4);
    videoShownRect(STEREO_SOURCE_DEPTH, z4, r);
    rectNear(r, 0.25, 0.25, 0.5, 0.5);
    videoShownRect(STEREO_SOURCE_SBS, z4, r);
    rectNear(r, 0.125, 0.25, 0.25, 0.5);
    videoShownRect(STEREO_SOURCE_TB, z4, r);
    rectNear(r, 0.25, 0.125, 0.5, 0.25);
    for (int src = STEREO_SOURCE_SBS; src <= STEREO_SOURCE_TB; src++) {
        for (int pct = 100; pct <= 400; pct += 50) {
            for (int c = 0; c <= 100; c += 25) {
                zoomRect(pct, c, 100 - c, z4);
                videoShownRect(src, z4, r);
                float halfW = src == STEREO_SOURCE_SBS ? 0.5f : 1.0f, halfH = src == STEREO_SOURCE_TB ? 0.5f : 1.0f;
                CHECK(r[0] >= -1e-6f && r[1] >= -1e-6f && r[0] + r[2] <= halfW + 1e-6f && r[1] + r[3] <= halfH + 1e-6f);
            }
        }
    }
    // The pointer: through the zoom, then onto the left (top) half, is the same
    // as the shown part's own mapping into the frame, for every point
    for (int src = STEREO_SOURCE_SBS; src <= STEREO_SOURCE_TB; src++) {
        zoomRect(300, 85, 20, z4);
        videoShownRect(src, z4, r);
        for (int i = 0; i <= 4; i++) {
            for (int j = 0; j <= 4; j++) {
                float a = i / 4.0f, b = j / 4.0f, x = a, y = b;
                zoomPointerUv(z4, &x, &y);
                sbsPointerUv(src, &x, &y);
                CHECK_NEAR(x, r[0] + a * r[2], 1e-5);
                CHECK_NEAR(y, r[1] + b * r[3], 1e-5);
            }
        }
    }
    // Corner of a desktop at 400: the pointer at the screen's corner is the
    // desktop's corner pixel
    zoomRect(400, 100, 100, z4);
    u = 1.0f;
    v = 1.0f;
    zoomPointerUv(z4, &u, &v);
    CHECK_NEAR(u, 1.0, 1e-6);
    CHECK_NEAR(v, 1.0, 1e-6);

    // The glow's part: what is shown, narrowed to the content inside the bars
    float shown[4] = { 0.25f, 0.25f, 0.5f, 0.5f }, crop[4] = { 0.0f, 0.125f, 1.0f, 0.75f };
    videoGlowRect(shown, crop, r);
    rectNear(r, 0.25, 0.25, 0.5, 0.5);
    float crop2[4] = { 0.0f, 0.4f, 1.0f, 0.2f };
    videoGlowRect(shown, crop2, r);
    rectNear(r, 0.25, 0.4, 0.5, 0.2);
    // Not zoomed: the crop itself, as the glow always sampled
    float whole[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    videoGlowRect(whole, crop, r);
    rectNear(r, 0.0, 0.125, 1.0, 0.75);
    // Zoomed to a place that is all bar: nothing to take, so the part itself
    float corner[4] = { 0.0f, 0.0f, 0.25f, 0.1f };
    videoGlowRect(corner, crop, r);
    rectNear(r, 0, 0, 0.25, 0.1);
    // A host-rendered pair at 200 about the middle: the glow is of the left eye's inner part
    zoomRect(200, 50, 50, z4);
    videoShownRect(STEREO_SOURCE_SBS, z4, shown);
    videoGlowRect(shown, whole, r);
    rectNear(r, 0.125, 0.25, 0.25, 0.5);
}

// Native (lane picture-160): the picture's crop, and the zoom inside it
static void testTheCrop(void) {
    static const int none[4] = { 0, 0, 0, 0 }, film[4] = { 0, 0, 12, 12 }, most[4] = { 25, 25, 25, 25 },
                     past[4] = { -5, 90, 0, 0 };
    int px[4];
    pictureCropPx(3440, 1440, none, px);
    CHECK(px[0] == 0 && px[1] == 0 && px[2] == 3440 && px[3] == 1440);
    pictureCropPx(1920, 1080, film, px);
    CHECK(px[0] == 0 && px[1] == 130 && px[2] == 1920 && px[3] == 820);
    pictureCropPx(1920, 1080, most, px);
    CHECK(px[0] == 480 && px[1] == 270 && px[2] == 960 && px[3] == 540);
    pictureCropPx(1920, 1080, past, px);
    CHECK(px[0] == 0 && px[2] == 1440);
    pictureCropPx(1, 1, most, px);
    CHECK(px[2] == 1 && px[3] == 1);
    // no crop leaves the zoom's own rect, to the bit
    float whole[4] = { 0.0f, 0.0f, 1.0f, 1.0f }, zoom[4], part[4], draw[4];
    zoomRect(175, 31, 77, zoom);
    pictureCropZoom(whole, zoom, part);
    pictureCropDraw(whole, zoom, draw);
    CHECK(memcmp(part, zoom, sizeof(part)) == 0 && memcmp(draw, zoom, sizeof(draw)) == 0);
    // drawn through draw, the crop's part of the image shows exactly part, and draw never leaves the picture
    static const float crops[][4] = { { 0.0f, 0.12f, 1.0f, 0.76f }, { 0.25f, 0.25f, 0.5f, 0.5f }, { 0.1f, 0.0f, 0.65f, 0.8f } };
    static const int pcts[] = { 100, 125, 300, 400 };
    for (int c = 0; c < 3; c++) {
        for (int z = 0; z < 4; z++) {
            for (int at = 0; at <= 100; at += 25) {
                zoomRect(pcts[z], at, 100 - at, zoom);
                pictureCropZoom(crops[c], zoom, part);
                pictureCropDraw(crops[c], zoom, draw);
                for (int i = 0; i < 2; i++) {
                    CHECK(draw[i] >= -1e-6f && draw[i] + draw[i + 2] <= 1.0f + 1e-6f);
                    CHECK(part[i] >= crops[c][i] - 1e-6f
                          && part[i] + part[i + 2] <= crops[c][i] + crops[c][i + 2] + 1e-6f);
                    for (int q = 0; q <= 2; q++) {
                        float image = crops[c][i] + 0.5f * q * crops[c][i + 2];
                        CHECK_NEAR(draw[i] + image * draw[i + 2], part[i] + 0.5f * q * part[i + 2], 1e-6);
                    }
                }
            }
        }
    }
}

// Native (lane aspect-ratio): how wide a picture of each shape is at the size of a 16:9 one of the same height
static void testTheAspectWidth(void) {
    CHECK(layoutAspectWidthScale(2560, 1440) == 1.0f);   // exactly: a 16:9 stream changes nothing
    CHECK(layoutAspectWidthScale(1920, 1080) == 1.0f);
    CHECK(layoutAspectWidthScale(3840, 2160) == 1.0f);
    CHECK_NEAR(layoutAspectWidthScale(3440, 1440), 3440.0 / 2560.0, 1e-6);
    CHECK_NEAR(layoutAspectWidthScale(2560, 1080), 2560.0 / 1920.0, 1e-6);
    CHECK_NEAR(layoutAspectWidthScale(5120, 1440), 2.0, 1e-6);
    CHECK_NEAR(layoutAspectWidthScale(1600, 1200), 0.75, 1e-6);
    CHECK_NEAR(layoutAspectWidthScale(1920, 1200), 0.9, 1e-6);
    CHECK(layoutAspectWidthScale(0, 1080) == 1.0f && layoutAspectWidthScale(1920, 0) == 1.0f);
    // the widths a screen may have at each shape: its size 0.8 to 8 m, and never wider than 8 m or narrower than
    // 0.8 m itself, what config.ini's width_cm can say
    CHECK(layoutAspectWidthHeld(10.75f, 3440.0f / 2560.0f, 0.8f, 8.0f) == 8.0f);   // Size 8 at 21:9
    CHECK(layoutAspectWidthHeld(16.0f, 2.0f, 0.8f, 8.0f) == 8.0f && layoutAspectWidthHeld(1.0f, 2.0f, 0.8f, 8.0f) == 1.6f);
    CHECK(layoutAspectWidthHeld(9.0f, 0.75f, 0.8f, 8.0f) == 6.0f && layoutAspectWidthHeld(0.6f, 0.75f, 0.8f, 8.0f) == 0.8f);
    CHECK(layoutAspectWidthHeld(4.0f, 2.0f, 0.8f, 8.0f) == 4.0f && layoutAspectWidthHeld(2.25f, 0.75f, 0.8f, 8.0f) == 2.25f);
    CHECK(layoutAspectWidthHeld(8.0f, 1.0f, 0.8f, 8.0f) == 8.0f && layoutAspectWidthHeld(0.8f, 1.0f, 0.8f, 8.0f) == 0.8f);
    // what the 32:9 notice is for: a full-size SBS source takes a 32:9 frame as two 16:9 eyes; nothing else does
    CHECK(sbsSplitsWidePicture(STEREO_SOURCE_SBS, 1, 3840, 1080));
    CHECK(sbsSplitsWidePicture(STEREO_SOURCE_SBS, 1, 5120, 1440));
    CHECK(sbsSplitsWidePicture(STEREO_SOURCE_SBS, 1, 7680, 2160));
    CHECK(!sbsSplitsWidePicture(STEREO_SOURCE_SBS, 1, 3440, 1440));   // 21:9
    CHECK(!sbsSplitsWidePicture(STEREO_SOURCE_SBS, 0, 3840, 1080));   // half size: the frame is the picture's shape
    CHECK(!sbsSplitsWidePicture(STEREO_SOURCE_TB, 1, 3840, 1080));
    CHECK(!sbsSplitsWidePicture(STEREO_SOURCE_DEPTH, 1, 3840, 1080));
    CHECK(!sbsSplitsWidePicture(STEREO_SOURCE_SBS, 1, 3840, 0));
    // the curve's limit: a 32:9 picture twice as wide on the same radius only shrinks past a full circle
    CHECK(cylinderFit(2.0f * 3.0f, 1.0f) == 1.0f);
    CHECK(cylinderFit(2.0f * 4.0f, 1.0f) < 1.0f);
}

// Native (lane looks-160): where the picture's rounded corners have cut it off
static void cutOff(void) {
    int corner = -1;
    CHECK(!cornerCutOff(0.0f, 0.0f, 3.2f, 1.8f, 0.0f, &corner) && corner == -1);
    for (int k = 0; k < 4; k++) {
        float r = 0.36f;
        for (int in = 0; in < 2; in++) {
            float d = (CORNER_ARC_IN + (in ? 0.02f : -0.02f)) * r, u = d / 3.2f, v = d / 1.8f;
            corner = -1;
            CHECK(cornerCutOff(k & 1 ? 1.0f - u : u, k & 2 ? 1.0f - v : v, 3.2f, 1.8f, 0.36f, &corner) == !in);
            CHECK(in || corner == k);
        }
        // off the corner's square nothing is cut
        CHECK(!cornerCutOff(k & 1 ? 1.0f - r / 3.2f : r / 3.2f, k & 2 ? 1.0f : 0.0f, 3.2f, 1.8f, 0.36f, &corner));
    }
    CHECK(!cornerCutOff(0.5f, 0.5f, 3.2f, 1.8f, 0.36f, &corner));
}

// The eyes a warp may draw: never past the right edge of the image they go into
static void testTheEyesFit(void) {
    CHECK(warpEyesFit(2, 0, 6880, 3440) == 2);   // double wide: a half an eye
    CHECK(warpEyesFit(2, 0, 3440, 3440) == 1);   // one picture wide (a split is wanted), the list over the 3D
    CHECK(warpEyesFit(2, 0, 3840, 1920) == 2);   // a full size SBS pair's: one eye's picture twice
    CHECK(warpEyesFit(2, 0, 1920, 1920) == 1);   // a full size Top-bottom pair's
    CHECK(warpEyesFit(2, 1, 3440, 3440) == 2);   // an image an eye of the app's own
    CHECK(warpEyesFit(1, 0, 3440, 3440) == 1 && warpEyesFit(1, 1, 3440, 3440) == 1);
}

int main(void) {
    testTheEyesFit();
    cutOff();
    testTheCrop();
    testTheAspectWidth();
    testTheSurroundings();
    testThePresets();
    testTheGaze();
    testBringHere();
    testTheLeash();
    testTheEase();
    testTheEaseChasesTheGaze();
    testTheScreenAlong();
    testAngularWidth();
    testTheButtonCells();
    testTheRowsFit();
    testWhichRowsAreLive();
    testTheTabInTheFile();
    testTheScrollTrack();
    testTheReportParts();
    testTheHintButtons();
    testTheKofiButton();
    testCornersFollowTheirArt();
    testNoCornersWhereThereAreNone();
    testTheRestOfThePicture();
    testTheStandIn();
    testTheBarUnderARoomsPicture();
    testTheBarUnderATurnedPicture();
    testTheBarOnACurvedPicture();
    testTheRowsOrder();
    testTheWholeRowIsTheBar();
    testTheBringSwitch();
    testRoomCornersLookTheSameEverywhere();
    testLanes();
    testTheSizeClamp();
    testTheCornerDrag();
    testTheDepthTrack();
    testThePresetAccent();
    testTheTrackParts();
    testTheStepsLandOnTheGrid();
    testEveryTrackHasItsSteps();
    testTheSbsPair();
    testTheZoom();
    return checksDone("xr_layout");
}
