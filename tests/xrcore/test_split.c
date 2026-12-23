// [screen] split's plain maths (xr_split.h): the cuts, the arrangement, the order, the hit test and the text
#include "check.h"
#include "xr_split.h"

#include <string.h>

static const float ASPECT = 3440.0f / 1440.0f;

static void places(const SplitLayout* l, int mode, int w, int h, SplitPlace out[SPLIT_MAX]) {
    for (int i = 0; i < splitCount(mode); i++) {
        int x, pw;
        splitRegion(mode, i, w, &x, &pw);
        out[i].pose = l->at[i].pose;
        out[i].height = l->at[i].height;
        out[i].width = l->at[i].height * (float)pw / (float)h;
        out[i].radius = 0.0f;
    }
}

static void cuts(void) {
    CHECK(splitCount(SPLIT_OFF) == 1 && splitCount(SPLIT_TWO) == 2 && splitCount(SPLIT_THREE) == 3 && splitCount(SPLIT_WIDE) == 3);
    static const int W[] = { 3440, 5120, 1921, 2559, 1367 };
    for (int k = 0; k < 5; k++) {
        for (int m = 0; m < SPLIT_MODES; m++) {
            int next = 0;
            for (int i = 0; i < splitCount(m); i++) {
                int x, w;
                splitRegion(m, i, W[k], &x, &w);
                CHECK(x == next && w > 0);
                next = x + w;
                // A point goes to the picture and back
                CHECK_NEAR(splitLocalU(m, i, W[k], splitU(m, i, W[k], 0.3f)), 0.3, 1e-3);
                CHECK_NEAR(splitU(m, i, W[k], -2.0f), (double)x / W[k], 1e-6);
                CHECK_NEAR(splitU(m, i, W[k], 2.0f), (double)next / W[k], 1e-6);
            }
            CHECK(next == W[k]);
        }
    }
    int x, w;
    splitRegion(SPLIT_WIDE, 1, 3440, &x, &w);
    CHECK(x == 860 && w == 1720);
    splitRegion(SPLIT_TWO, 1, 3440, &x, &w);
    CHECK(x == 1720 && w == 1720);
}

static Vec3 corner(const SplitPlace* p, float u, float v) {
    return screenPoint(u, v, p->pose, p->width, p->height, 0.0f, 0);
}

static void arrangement(void) {
    for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
        SplitLayout l;
        SplitPlace p[SPLIT_MAX];
        splitArrange(&l, m, 3600.0f / 1440.0f, 0.0f);
        places(&l, m, 3600, 1440, p);
        int n = splitCount(m);
        CHECK(l.selected == (n == 3 ? 1 : 0));
        for (int i = 0; i + 1 < n; i++) {
            // One's right edge is the next one's left, top and bottom
            for (int e = 0; e < 2; e++) {
                Vec3 a = corner(&p[i], 1.0f, (float)e), b = corner(&p[i + 1], 0.0f, (float)e);
                CHECK_NEAR(a.x, b.x, 1e-3);
                CHECK_NEAR(a.y, b.y, 1e-3);
                CHECK_NEAR(a.z, b.z, 1e-3);
            }
            CHECK(p[i].pose.position.x < p[i + 1].pose.position.x);
        }
        // Even about straight ahead, and each square to the seat
        CHECK_NEAR(p[0].pose.position.x, -p[n - 1].pose.position.x, 1e-4);
        CHECK_NEAR(splitHeading(&l, m), 0.0, 1e-4);
        for (int i = 0; i < n; i++) {
            Vec3 back = quatRotate(p[i].pose.orientation, (Vec3){ 0, 0, 1 });
            Vec3 in = vecNorm((Vec3){ -p[i].pose.position.x, -p[i].pose.position.y, -p[i].pose.position.z });
            CHECK_NEAR(vecDot(back, in), 1.0, 1e-4);
        }
        // A 16:9 picture is held to its height
        splitArrange(&l, m, 16.0f / 9.0f, 0.0f);
        CHECK(l.at[0].height <= 1.9001f);
    }
}

// Native (lane looks-160): with a curve the edges still meet, on the same circle, and a point on a screen is hit where
// it is drawn
static void bent(void) {
    static const float CURVES[] = { 0.02f, 0.3f, 0.7f, 1.0f };
    CHECK(splitRadius((XrPosef){ { 0, 0, 0, 1 }, { 0, 0, -2 } }, 0.0f) == 0.0f);
    CHECK_NEAR(splitRadius((XrPosef){ { 0, 0, 0, 1 }, { 0, 0, -2 } }, 1.0f), 2.0, 1e-6);
    CHECK_NEAR(splitRadius((XrPosef){ { 0, 0, 0, 1 }, { 0, 0, -2 } }, 0.5f), 5.0, 1e-6);
    CHECK(splitRadius((XrPosef){ { 0, 0, 0, 1 }, { 0, 0, 0 } }, 1.0f) > 0.0f);
    for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
        for (int c = 0; c < 4; c++) {
            SplitLayout l;
            SplitPlace p[SPLIT_MAX];
            splitArrange(&l, m, 3600.0f / 1440.0f, CURVES[c]);
            places(&l, m, 3600, 1440, p);
            int n = splitCount(m), order[SPLIT_MAX];
            splitOrder(&l, m, order);
            for (int i = 0; i < n; i++) p[i].radius = splitRadius(p[i].pose, CURVES[c]);
            CHECK_NEAR(splitHeading(&l, m), 0.0, 1e-4);
            for (int i = 0; i < n; i++) {
                Vec3 a = screenPoint(1.0f, 0.0f, p[i].pose, p[i].width, p[i].height, p[i].radius, 1);
                CHECK_NEAR(hypotf(a.x, a.z), 2.4, 2e-3);
                if (i + 1 < n) {
                    Vec3 b = screenPoint(0.0f, 0.0f, p[i + 1].pose, p[i + 1].width, p[i + 1].height, p[i + 1].radius, 1);
                    CHECK_NEAR(a.x, b.x, 2e-3);
                    CHECK_NEAR(a.y, b.y, 2e-3);
                    CHECK_NEAR(a.z, b.z, 2e-3);
                }
                for (int k = 0; k < 9; k++) {
                    float u0 = 0.02f + 0.48f * (float)(k % 3), v0 = 0.02f + 0.48f * (float)(k / 3), u, v;
                    Vec3 at = screenPoint(u0, v0, p[i].pose, p[i].width, p[i].height, p[i].radius, 1);
                    Vec3 f = vecNorm(at);
                    XrPosef aim = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
                    aim.orientation = quatNorm((XrQuaternionf){ f.y, -f.x, 0.0f, 1.0f - f.z });
                    CHECK(splitHit(p, order, n, aim, &u, &v) == i);
                    CHECK_NEAR(u, u0, 1e-3);
                    CHECK_NEAR(v, v0, 1e-3);
                }
            }
        }
        // The most curve is the circle itself
        SplitLayout l;
        splitArrange(&l, m, 3600.0f / 1440.0f, 1.0f);
        XrVector3f at = l.at[0].pose.position;
        CHECK_NEAR(hypotf(at.x, at.z), 2.4, 2e-3);
    }
}

static void recentre(void) {
    SplitLayout l, was;
    splitArrange(&l, SPLIT_THREE, ASPECT, 0.0f);
    l.at[2].pose.position.y = 0.4f;
    was = l;
    splitRecentre(&l, SPLIT_THREE, 0.7f);
    CHECK_NEAR(splitHeading(&l, SPLIT_THREE), 0.7, 1e-3);
    // As one: the distances between them hold, and the heights
    for (int i = 0; i < 3; i++) {
        int k = (i + 1) % 3;
        XrVector3f a = l.at[i].pose.position, b = l.at[k].pose.position, c = was.at[i].pose.position, d = was.at[k].pose.position;
        CHECK_NEAR(hypotf(a.x - b.x, a.z - b.z), hypotf(c.x - d.x, c.z - d.z), 1e-3);
        CHECK_NEAR(a.y, c.y, 1e-4);
    }
    splitRecentre(&l, SPLIT_THREE, 0.0f);
    for (int i = 0; i < 3; i++) {
        CHECK_NEAR(l.at[i].pose.position.x, was.at[i].pose.position.x, 1e-3);
        CHECK_NEAR(l.at[i].pose.position.z, was.at[i].pose.position.z, 1e-3);
    }
}

static XrPosef towards(float x, float y, float z) {
    Vec3 f = vecNorm((Vec3){ x, y, z });
    XrPosef p = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
    p.orientation = quatNorm((XrQuaternionf){ f.y, -f.x, 0.0f, 1.0f - f.z });
    return p;
}

static void hits(void) {
    SplitLayout l;
    SplitPlace p[SPLIT_MAX];
    int order[SPLIT_MAX];
    float u = -1, v = -1;
    splitArrange(&l, SPLIT_WIDE, ASPECT, 0.0f);
    places(&l, SPLIT_WIDE, 3440, 1440, p);
    splitOrder(&l, SPLIT_WIDE, order);
    // The side ones are further round the circle's chord, so further out
    CHECK(order[2] == 1);
    for (int i = 0; i < 3; i++) {
        XrVector3f at = l.at[i].pose.position;
        CHECK(splitHit(p, order, 3, towards(at.x, at.y, at.z), &u, &v) == i);
        CHECK_NEAR(u, 0.5, 1e-3);
        CHECK_NEAR(v, 0.5, 1e-3);
    }
    CHECK(splitHit(p, order, 3, towards(0, 1, 0), &u, &v) == -1);
    CHECK(splitHit(p, order, 3, towards(0.05f, 0, 1), &u, &v) == -1);
    // The left one pulled in front of the middle one
    l.at[0].pose = l.at[1].pose;
    l.at[0].pose.position.z += 0.5f;
    places(&l, SPLIT_WIDE, 3440, 1440, p);
    splitOrder(&l, SPLIT_WIDE, order);
    CHECK(order[2] == 0);
    CHECK(splitHit(p, order, 3, towards(0, 0, -1), &u, &v) == 0);
    // Level screens stay left to right
    splitArrange(&l, SPLIT_THREE, ASPECT, 0.0f);
    l.at[1].pose.position.z += 0.002f;
    splitOrder(&l, SPLIT_THREE, order);
    CHECK(order[0] == 0 && order[1] == 1 && order[2] == 2);
}

static void text(void) {
    char t[SPLIT_TEXT_MAX], again[SPLIT_TEXT_MAX];
    for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
        SplitLayout l, r;
        splitArrange(&l, m, ASPECT, 0.0f);
        l.at[1].pose.position = (XrVector3f){ 0.321f, -0.456f, -3.21f };
        l.at[1].pose.orientation = quatMul(quatMul(axisAngleQuat((Vec3){ 0, 1, 0 }, -2.0f), axisAngleQuat((Vec3){ 1, 0, 0 }, 0.6f)),
                                           axisAngleQuat((Vec3){ 0, 0, 1 }, -1.1f));
        CHECK(splitFormat(&l, m, t, sizeof(t)));
        CHECK(splitParse(t, m, &r));
        for (int i = 0; i < splitCount(m); i++) {
            CHECK_NEAR(r.at[i].pose.position.x, l.at[i].pose.position.x, 6e-4);
            CHECK_NEAR(r.at[i].pose.position.z, l.at[i].pose.position.z, 6e-4);
            CHECK_NEAR(r.at[i].height, l.at[i].height, 6e-4);
            XrQuaternionf a = r.at[i].pose.orientation, b = l.at[i].pose.orientation;
            CHECK_NEAR(fabsf(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w), 1.0, 1e-5);
        }
        CHECK(splitFormat(&r, m, again, sizeof(again)) && strcmp(t, again) == 0);
        // Another mode's, half of one, or nonsense: none of it
        SplitLayout kept = r;
        CHECK(!splitParse(t, m == SPLIT_TWO ? SPLIT_THREE : SPLIT_TWO, &r));
        t[strlen(t) / 2] = 0;
        CHECK(!splitParse(t, m, &r) && !splitParse("", m, &r) && !splitParse(NULL, m, &r) && !splitParse("a b c", m, &r));
        CHECK(memcmp(&kept, &r, sizeof(r)) == 0);
    }
    SplitLayout r;
    CHECK(splitParse("0 0 -2000 0 0 0 1000;0 0 -2000 0 0 0 1000", SPLIT_TWO, &r));
    CHECK(!splitParse("0 0 -2000 0 0 0 1000;0 0 -2000 0 0 0 1000 x", SPLIT_TWO, &r));
    CHECK(!splitParse("0 0 -20001 0 0 0 1000;0 0 -2000 0 0 0 1000", SPLIT_TWO, &r));
    CHECK(!splitParse("0 0 -2000 0 0 0 99;0 0 -2000 0 0 0 1000", SPLIT_TWO, &r));
    // The longest there is fits
    SplitLayout far;
    memset(&far, 0, sizeof(far));
    for (int i = 0; i < 3; i++) {
        far.at[i].pose.position = (XrVector3f){ -SPLIT_REACH_M, -SPLIT_REACH_M, -SPLIT_REACH_M };
        far.at[i].pose.orientation = quatMul(quatMul(axisAngleQuat((Vec3){ 0, 1, 0 }, -3.0f), axisAngleQuat((Vec3){ 1, 0, 0 }, -1.4f)),
                                             axisAngleQuat((Vec3){ 0, 0, 1 }, -3.0f));
        far.at[i].height = SPLIT_HEIGHT_MAX_M;
    }
    CHECK(splitFormat(&far, SPLIT_THREE, t, sizeof(t)) && splitParse(t, SPLIT_THREE, &r));
}

int main(void) {
    cuts();
    arrangement();
    bent();
    recentre();
    hits();
    text();
    return checksDone("split");
}
