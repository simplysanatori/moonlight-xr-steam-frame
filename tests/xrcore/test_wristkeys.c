// The PC Keys sheet on the left wrist (xr_wristkeys.h): its side, that it is clear of the stats and faces away
// in play, whose the right trigger is, and which presses count. GPLv3.
#include <string.h>

#include "check.h"
#include "xr_hostkeys.h"
#include "xr_wristkeys.h"

// A frame of the two together, as the input pass has them: the press's down has the trigger's own hysteresis
typedef struct {
    WristKeysPress p;
    int over, down, sheets;
} Rig;

static int frame(Rig* r, int zone, float trigger) {
    r->sheets = wristKeysHold(&r->p, r->over, trigger);
    r->down = trigger >= (r->down ? 0.35f : 0.65f);
    if (r->p.elsewhere) zone = -1;
    r->over = zone >= 0;
    return wristKeysPress(&r->p, zone, r->down);
}

static void presses(void) {
    Rig r;
    memset(&r, 0, sizeof(r));
    // Down and up on a cell: once, as it comes up
    CHECK(frame(&r, 4, 0.0f) == -1 && frame(&r, 4, 0.5f) == -1 && r.sheets);
    CHECK(frame(&r, 4, 0.9f) == -1 && frame(&r, 4, 1.0f) == -1 && r.sheets);
    CHECK(frame(&r, 4, 0.2f) == 4 && r.sheets);
    CHECK(frame(&r, 4, 0.0f) == -1);
    // Slid to another cell, or off and back: nothing, and nothing more until it is let go and pulled again
    frame(&r, 4, 1.0f);
    CHECK(frame(&r, 5, 1.0f) == -1 && frame(&r, 5, 0.0f) == -1);
    frame(&r, 4, 1.0f);
    CHECK(frame(&r, -1, 1.0f) == -1 && frame(&r, 4, 1.0f) == -1 && frame(&r, 4, 0.0f) == -1);
    frame(&r, 4, 0.0f);
    frame(&r, 4, 1.0f);
    CHECK(frame(&r, 4, 0.0f) == 4);
    // The sheet raised into a ray whose trigger is down: the trigger stays the game's, no key, however long
    memset(&r, 0, sizeof(r));
    CHECK(frame(&r, -1, 0.9f) == -1 && !r.sheets);
    for (int i = 0; i < 20; i++) CHECK(frame(&r, 7, 0.9f) == -1 && !r.sheets);
    CHECK(frame(&r, 7, 0.3f) == -1 && !r.sheets);       // half let go is not let go
    CHECK(frame(&r, 7, 0.9f) == -1 && !r.sheets);
    CHECK(frame(&r, 7, 0.0f) == -1);
    CHECK(frame(&r, 7, 0.9f) == -1 && r.sheets && frame(&r, 7, 0.0f) == 7);
    // Pulled as it comes up under the ray, the very frame: not a press on it
    memset(&r, 0, sizeof(r));
    CHECK(frame(&r, 7, 1.0f) == -1 && !r.sheets && frame(&r, 7, 0.0f) == -1);
    // Pulled on the sheet and slid off, or the sheet gone: kept from the game until it is let go
    memset(&r, 0, sizeof(r));
    frame(&r, 3, 0.0f);
    frame(&r, 3, 1.0f);
    frame(&r, -1, 1.0f);
    for (int i = 0; i < 20; i++) CHECK(frame(&r, -1, 1.0f) == -1 && r.sheets);
    CHECK(frame(&r, -1, 0.0f) == -1 && !r.sheets && frame(&r, -1, 1.0f) == -1 && !r.sheets);
    // At rest off the sheet it is nobody's but the game's
    memset(&r, 0, sizeof(r));
    CHECK(frame(&r, -1, 0.0f) == -1 && !r.sheets);
}

static Vec3 corner(XrPosef p, float x, float y, float w, float h) {
    Vec3 v = quatRotate(p.orientation, (Vec3){ x * w * 0.5f, y * h * 0.5f, 0.0f });
    return (Vec3){ v.x + p.position.x, v.y + p.position.y, v.z + p.position.z };
}

// The right wrist's place is the left's in a mirror, with writing that still reads from left to right
static void mirroredAt(XrPosef l, float w, float h) {
    XrPosef r = wristKeysMirror(l);
    for (int c = 0; c < 4; c++) {
        float x = c & 1 ? 1.0f : -1.0f, y = c & 2 ? 1.0f : -1.0f;
        Vec3 a = corner(l, x, y, w, h), b = corner(r, -x, y, w, h);
        CHECK(fabsf(a.x + b.x) < 1e-5f && fabsf(a.y - b.y) < 1e-5f && fabsf(a.z - b.z) < 1e-5f);
    }
    Vec3 n = quatRotate(l.orientation, (Vec3){ 0, 0, 1 }), m = quatRotate(r.orientation, (Vec3){ 0, 0, 1 });
    CHECK(fabsf(n.x + m.x) < 1e-5f && fabsf(n.y - m.y) < 1e-5f && fabsf(n.z - m.z) < 1e-5f);
    // Held to play it faces away as well
    XrPosef aim = { { 0, 0, 0, 1 }, { 0.25f, -0.4f, -0.35f } };
    CHECK(!statsWristFaces(statsWristFacingDeg(wristWindowPose(aim, r), (XrVector3f){ 0, 0, 0 }), 0));
}
static void mirrored(void) {
    for (int side = STATS_WRIST_BACK; side <= STATS_WRIST_INSIDE; side++) {
        mirroredAt(wristWindowLocal(side, WRIST_KEYS_W, WRIST_KEYS_UP), WRIST_KEYS_W,
                   WRIST_KEYS_W * (float)XR_HOST_TEX_H / (float)XR_HOST_TEX_W);
        mirroredAt(statsWristLocal(side), STATS_WRIST_W, STATS_WRIST_W);
    }
}

static void place(void) {
    CHECK(wristKeysSide(0, STATS_WRIST_BACK) == STATS_WRIST_BACK);
    CHECK(wristKeysSide(0, STATS_WRIST_INSIDE) == STATS_WRIST_BACK);
    const float h = WRIST_KEYS_W * (float)XR_HOST_TEX_H / (float)XR_HOST_TEX_W;
    for (int stats = STATS_WRIST_BACK; stats <= STATS_WRIST_INSIDE; stats++) {
        int side = wristKeysSide(1, stats);
        CHECK(side != stats);
        XrPosef keys = wristWindowLocal(side, WRIST_KEYS_W, WRIST_KEYS_UP), its = statsWristLocal(stats);
        // Two sides of the arm: every corner of one at least 5 cm from every corner's side of the other
        float keysNear = 1.0f, statsFar = -1.0f, out = side == STATS_WRIST_BACK ? -1.0f : 1.0f;
        for (int c = 0; c < 4; c++) {
            float x = c & 1 ? 1.0f : -1.0f, y = c & 2 ? 1.0f : -1.0f;
            keysNear = fminf(keysNear, out * corner(keys, x, y, WRIST_KEYS_W, h).x);
            // (the stats' tallest, as wide as high)
            statsFar = fmaxf(statsFar, out * corner(its, x, y, STATS_WRIST_W, STATS_WRIST_W).x);
        }
        CHECK(keysNear > statsFar + 0.03f);
        // Held to play, pointing ahead under the eyes, it faces away
        XrPosef aim = { { 0, 0, 0, 1 }, { -0.25f, -0.4f, -0.35f } };
        CHECK(!statsWristFaces(statsWristFacingDeg(wristWindowPose(aim, keys), (XrVector3f){ 0, 0, 0 }), 0));
        // Its end by the hand starts past the handle's, further up the arm than the stats'
        CHECK(corner(keys, 1, 0, WRIST_KEYS_W, h).z > corner(its, 1, 0, STATS_WRIST_W, 0).z + 0.01f);
    }
}

static void zones(void) {
    float r[4];
    xrHostWristPageRect(r);
    float u = (r[0] + r[2]) * 0.5f, v = (r[1] + r[3]) * 0.5f;
    CHECK(xrHostWristZoneAt(u, v, XR_HOST_PAGE_MAIN, 0, 0, 0) == XR_HOST_ZONE_PAGE);
    CHECK(xrHostWristZoneAt(u, v, XR_HOST_PAGE_MAIN, 0, 0, 1) == XR_HOST_ZONE_NONE);
    // No Close, and no page button where the sheet's was: every other point is the sheet's own
    int differ = 0;
    for (int page = XR_HOST_PAGE_MAIN; page <= XR_HOST_PAGE_PC; page++) {
        for (int confirm = 0; confirm < 2; confirm++) {
            for (int i = 0; i < 128 * 56; i++) {
                float x = ((float)(i % 128) + 0.5f) / 128.0f, y = ((float)(i / 128) + 0.5f) / 56.0f;
                int own = xrHostZoneAtPage(x, y, page, 3, 2, confirm), here = xrHostWristZoneAt(x, y, page, 3, 2, confirm);
                CHECK(here != XR_HOST_ZONE_CLOSE);
                if (own != here) {
                    differ++;
                    CHECK(own == XR_HOST_ZONE_CLOSE || own == XR_HOST_ZONE_PAGE || here == XR_HOST_ZONE_PAGE);
                }
            }
        }
    }
    CHECK(differ > 0);
}

int main(void) {
    presses();
    place();
    mirrored();
    zones();
    return checksDone("wristkeys");
}
