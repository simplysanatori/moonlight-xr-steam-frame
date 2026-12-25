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
        out[i].radius = l->at[i].curve > SPLIT_FLAT ? l->at[i].radius : 0.0f;
        out[i].width = l->at[i].height * (float)pw / (float)h;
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
        splitArrange(&l, m, 3600.0f / 1440.0f);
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
        splitArrange(&l, m, 16.0f / 9.0f);
        CHECK(l.at[0].height <= 1.9001f);
    }
}

static void recentre(void) {
    SplitLayout l, was;
    splitArrange(&l, SPLIT_THREE, ASPECT);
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
    splitArrange(&l, SPLIT_WIDE, ASPECT);
    places(&l, SPLIT_WIDE, 3440, 1440, p);
    splitOrder(p, 3, order);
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
    splitOrder(p, 3, order);
    CHECK(order[2] == 0);
    CHECK(splitHit(p, order, 3, towards(0, 0, -1), &u, &v) == 0);
    // Level screens stay left to right
    splitArrange(&l, SPLIT_THREE, ASPECT);
    l.at[1].pose.position.z += 0.002f;
    places(&l, SPLIT_THREE, 3440, 1440, p);
    splitOrder(p, 3, order);
    CHECK(order[0] == 0 && order[1] == 1 && order[2] == 2);
}

// Native (lane splitcurve-160): bent screens are hit where they are, and stand as near as the bend brings them
static void bends(void) {
    SplitLayout l;
    SplitPlace p[SPLIT_MAX];
    int order[SPLIT_MAX];
    float u = -1, v = -1;
    // The radius the Curve row gives the single screen: four times the distance to the distance
    XrPosef at = { { 0, 0, 0, 1 }, { 0, 0, -2.0f } };
    CHECK_NEAR(splitRadius(at, 0.0f), 8.0, 1e-5);
    CHECK_NEAR(splitRadius(at, 1.0f), 2.0, 1e-5);
    at.position.z = 0.0f;
    CHECK(splitRadius(at, 1.0f) >= SPLIT_RADIUS_MIN_M);
    static const float US[] = { 0.03f, 0.4f, 0.97f };
    for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
        splitArrange(&l, m, ASPECT);
        CHECK(l.at[0].curve == 0.0f && l.at[1].curve == 0.0f);
        int n = splitCount(m);
        for (int i = 0; i < n; i++) {
            // apart, so none covers another
            XrVector3f* q = &l.at[i].pose.position;
            float far = 1.0f + 0.1f * (float)i;
            *q = (XrVector3f){ q->x * far, q->y, q->z * far };
            l.at[i].curve = 0.3f * (float)(i + 1);
            l.at[i].radius = splitRadius(l.at[i].pose, l.at[i].curve);
        }
        places(&l, m, 3440, 1440, p);
        for (int i = 0; i < n; i++) {
            order[0] = i;   // each alone
            for (int k = 0; k < 9; k++) {
                float wu = US[k % 3], wv = US[k / 3];
                Vec3 to = screenPoint(wu, wv, p[i].pose, p[i].width, p[i].height, p[i].radius, 1);
                CHECK(splitHit(p, order, 1, towards(to.x, to.y, to.z), &u, &v) == i);
                CHECK_NEAR(u, wu, 1e-3);
                CHECK_NEAR(v, wv, 1e-3);
            }
            // where it would be flat, its edge is somewhere else
            Vec3 flat = screenPoint(0.97f, 0.5f, p[i].pose, p[i].width, p[i].height, 0.0f, 0);
            CHECK(splitHit(p, order, 1, towards(flat.x, flat.y, flat.z), &u, &v) != i || fabsf(u - 0.97f) > 2e-3f);
        }
    }
    // A bend about the seat brings nothing nearer: an even arrangement of bent and flat ones keeps its order
    splitArrange(&l, SPLIT_THREE, ASPECT);
    for (int bent = 0; bent < 8; bent++) {
        for (int i = 0; i < 3; i++) {
            l.at[i].curve = bent & (1 << i) ? 1.0f : 0.0f;
            l.at[i].radius = splitRadius(l.at[i].pose, l.at[i].curve);
        }
        places(&l, SPLIT_THREE, 3440, 1440, p);
        splitOrder(p, 3, order);
        CHECK(order[0] == 0 && order[1] == 1 && order[2] == 2);
    }
    // Pushed out past its own radius its sides come forward, past a flat one whose middle is nearer
    XrPosef ahead = { { 0, 0, 0, 1 }, { 0, 0, -4.0f } };
    p[0] = (SplitPlace){ ahead, 3.0f, 1.5f, 0.0f };
    p[1] = p[0];
    p[1].pose.position.z = -3.9f;
    splitOrder(p, 2, order);
    CHECK(order[1] == 1);
    p[0].radius = 1.2f;
    splitOrder(p, 2, order);
    CHECK(order[1] == 0);
}

// ---- native (lane splitcurve-160): where we put them, whatever the curves ----

static float g_gapMost, g_gapLeast = 1e9f;
static long g_columns;

// Columns of the picture that another screen hides, from an eye that far right of the seat's middle; from the seat
// the gaps between neighbours too, in columns
static int hidden(const SplitLayout* l, int mode, int w, int h, float eye) {
    SplitPlace p[SPLIT_MAX];
    int order[SPLIT_MAX], bad = 0, n = splitCount(mode), bent = 0;
    places(l, mode, w, h, p);
    splitOrder(p, n, order);
    for (int i = 0; i < n; i++) {
        int x, pw;
        splitRegion(mode, i, w, &x, &pw);
        bent |= p[i].radius > 0.0f;
        for (int k = 0; k < pw; k++) {
            Vec3 at = screenPoint(((float)k + 0.5f) / (float)pw, k % 2 ? 0.05f : 0.6f, p[i].pose, p[i].width, p[i].height,
                                  p[i].radius, p[i].radius > 0.0f);
            XrPosef aim = towards(at.x - eye, at.y, at.z);
            float u = -1.0f, v;
            aim.position.x = eye;
            bad += splitHit(p, order, n, aim, &u, &v) != i || fabsf(u * (float)pw - (float)k - 0.5f) > 0.5f;
            g_columns++;
        }
    }
    for (int i = 0; bent && eye == 0.0f && i + 1 < n; i++) {
        Vec3 a = screenPoint(1.0f, 0.5f, p[i].pose, p[i].width, p[i].height, p[i].radius, p[i].radius > 0.0f);
        Vec3 b = screenPoint(0.0f, 0.5f, p[i + 1].pose, p[i + 1].width, p[i + 1].height, p[i + 1].radius, p[i + 1].radius > 0.0f);
        float gap = sinf(atan2f(b.x, -b.z) - atan2f(a.x, -a.z)) * hypotf(a.x, a.z) / (p[i].height / (float)h);
        g_gapMost = fmaxf(g_gapMost, gap);
        g_gapLeast = fminf(g_gapLeast, gap);
        CHECK_NEAR(hypotf(a.x, a.z), hypotf(b.x, b.z), 2e-3);   // as deep, so the two eyes agree
    }
    return bad;
}

static void inStep(void) {
    static const int SIZES[][2] = { { 5120, 1440 }, { 2560, 1080 }, { 3440, 1440 }, { 1367, 768 } };
    static const float CURVES[] = { 0.0f, 0.02f, 0.25f, 0.5f, 0.75f, 1.0f };
    int worst = 0, worstEye = 0;
    for (int z = 0; z < 4; z++) {
        int w = SIZES[z][0], h = SIZES[z][1];
        float aspect = (float)w / (float)h;
        for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
            int n = splitCount(m);
            SplitLayout l, flat;
            splitArrange(&flat, m, aspect);
            l = flat;
            for (int mix = 0; mix < (n == 3 ? 216 : 36); mix++) {
                int c[3] = { mix % 6, mix / 6 % 6, mix / 36 };
                for (int i = 0; i < n; i++) l.at[i].curve = CURVES[c[i]];
                splitRearrange(&l, m, aspect, 0.0f);
                int from = hidden(&l, m, w, h, 0.0f);
                worst = from > worst ? from : worst;
                if (from) fprintf(stderr, "  %dx%d mode %d curves %d %d %d: %d hidden\n", w, h, m, c[0], c[1], c[2], from);
                for (int e = -1; e <= 1 && z == 2; e += 2) {
                    from = hidden(&l, m, w, h, 0.032f * (float)e);
                    worstEye = from > worstEye ? from : worstEye;
                }
                // The middle, a screen or a seam, stays ahead; and it is ours, turned or not, until one is moved
                if (n == 3) CHECK_NEAR(l.at[1].pose.position.x, 0.0, 1e-5);
                CHECK(splitIsArranged(&l, m, aspect, 0.0f) && !splitIsArranged(&l, m, aspect, 0.02f));
                if (mix == 0) CHECK(memcmp(&l, &flat, sizeof(l)) == 0);
            }
            // back at nothing it is today's, to the bit
            for (int i = 0; i < n; i++) l.at[i].curve = 0.0f;
            splitRearrange(&l, m, aspect, 0.0f);
            CHECK(memcmp(&l, &flat, sizeof(l)) == 0);
            // the ways of being moved
            for (int how = 0; how < 4; how++) {
                l = flat;
                if (how == 0) l.at[1].pose.position.y += 0.01f;
                if (how == 1) l.at[1].pose.orientation = quatMul(l.at[1].pose.orientation, axisAngleQuat((Vec3){ 0, 0, 1 }, 0.01f));
                if (how == 2) l.at[0].height *= 1.02f;
                if (how == 3) l.at[0].pose.position.z -= 0.01f;
                CHECK(!splitIsArranged(&l, m, aspect, 0.0f));
            }
            // turned: each to the same place about the seat, and the old text of it is known for ours
            SplitLayout turned = flat, read;
            char t[SPLIT_TEXT_MAX];
            splitRearrange(&turned, m, aspect, 0.7f);
            CHECK_NEAR(splitHeading(&turned, m), 0.7, 1e-4);
            CHECK(splitFormat(&turned, m, t, sizeof(t)) && splitParse(t, m, &read));
            CHECK(splitIsArranged(&read, m, aspect, splitHeading(&read, m)));
        }
    }
    printf("arranged by curve: %ld columns looked at, at most %d hidden from the seat, %d from an eye; gaps %.2f to %.2f columns\n",
           g_columns, worst, worstEye, g_gapLeast, g_gapMost);
    CHECK(worst == 0 && worstEye == 0 && g_gapLeast >= 0.0f && g_gapMost < 2.0f);
}

static void autoText(void) {
    SplitLayout l, r;
    char t[SPLIT_TEXT_MAX];
    float turn = 9.0f;
    splitArrange(&l, SPLIT_THREE, ASPECT);
    CHECK(splitFormatAuto(&l, SPLIT_THREE, 0.0f, t, sizeof(t)) && t[0] == 0);
    l.at[0].curve = 0.004f;   // drawn flat
    CHECK(splitFormatAuto(&l, SPLIT_THREE, 0.0f, t, sizeof(t)) && t[0] == 0);
    l.at[2].curve = 0.65f;
    CHECK(splitFormatAuto(&l, SPLIT_THREE, -0.5f, t, sizeof(t)) && strcmp(t, "auto -286 0 0 65") == 0);
    CHECK(splitParseAuto(t, SPLIT_THREE, &r, &turn) && r.selected == 1 && r.at[0].curve == 0.0f);
    CHECK_NEAR(r.at[2].curve, 0.65, 1e-6);
    CHECK_NEAR(turn, -0.5, 1e-3);
    CHECK(!splitParse(t, SPLIT_THREE, &r));   // which is what an older build makes of it
    static const char* const BAD[] = { "", "auto", "auto 0", "auto 0 50", "auto 0 50 101", "auto 0 -1 50", "auto 1801 5 5", "auto 0 5 5 5",
                                       "auto0 5 5", "auto 0 5 x", "auto 0 5 5;", "0 0 -2000 0 0 0 1000;0 0 -2000 0 0 0 1000" };
    for (int i = 0; i < 12; i++) CHECK(!splitParseAuto(BAD[i], SPLIT_TWO, &r, &turn));
    CHECK(!splitFormatAuto(&l, SPLIT_THREE, 0.0f, t, 8) && t[0] == 0);
}

static void text(void) {
    char t[SPLIT_TEXT_MAX], again[SPLIT_TEXT_MAX];
    for (int m = SPLIT_TWO; m < SPLIT_MODES; m++) {
        SplitLayout l, r;
        splitArrange(&l, m, ASPECT);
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
    // Native (lane splitcurve-160): a flat arrangement's text has nothing new in it, and one from before is flat
    static const char BEFORE[] = "-1000 20 -2000 300 0 0 1200;1000 -20 -2000 -300 50 -10 1300";
    CHECK(splitParse(BEFORE, SPLIT_TWO, &r) && r.at[0].curve == 0.0f && r.at[1].curve == 0.0f);
    CHECK(splitFormat(&r, SPLIT_TWO, t, sizeof(t)) && strcmp(t, BEFORE) == 0);
    r.at[1].curve = 0.65f;
    r.at[1].radius = 3.217f;
    CHECK(splitFormat(&r, SPLIT_TWO, t, sizeof(t)));
    CHECK(strcmp(t, "-1000 20 -2000 300 0 0 1200;1000 -20 -2000 -300 50 -10 1300 65 3217") == 0);
    SplitLayout bent;
    CHECK(splitParse(t, SPLIT_TWO, &bent) && bent.at[0].curve == 0.0f);
    CHECK_NEAR(bent.at[1].curve, 0.65, 1e-6);
    CHECK_NEAR(bent.at[1].radius, 3.217, 1e-5);
    // The bent one first as well
    CHECK(splitParse("0 0 -2000 0 0 0 1000 100 2000;0 0 -2000 0 0 0 1000", SPLIT_TWO, &bent) && bent.at[0].curve == 1.0f && bent.at[1].curve == 0.0f);
    static const char* const BAD[] = { "0 0 -2000 0 0 0 1000 50;0 0 -2000 0 0 0 1000", "0 0 -2000 0 0 0 1000 101 2000;0 0 -2000 0 0 0 1000",
                                       "0 0 -2000 0 0 0 1000 -1 2000;0 0 -2000 0 0 0 1000", "0 0 -2000 0 0 0 1000 50 49;0 0 -2000 0 0 0 1000",
                                       "0 0 -2000 0 0 0 1000 50 2000 7;0 0 -2000 0 0 0 1000", "0 0 -2000 0 0 0 1000;0 0 -2000 0 0 0 1000 50" };
    for (int i = 0; i < 6; i++) CHECK(!splitParse(BAD[i], SPLIT_TWO, &bent));
    // The longest there is fits
    SplitLayout far;
    memset(&far, 0, sizeof(far));
    for (int i = 0; i < 3; i++) {
        far.at[i].pose.position = (XrVector3f){ -SPLIT_REACH_M, -SPLIT_REACH_M, -SPLIT_REACH_M };
        far.at[i].pose.orientation = quatMul(quatMul(axisAngleQuat((Vec3){ 0, 1, 0 }, -3.0f), axisAngleQuat((Vec3){ 1, 0, 0 }, -1.4f)),
                                             axisAngleQuat((Vec3){ 0, 0, 1 }, -3.0f));
        far.at[i].height = SPLIT_HEIGHT_MAX_M;
        far.at[i].curve = 1.0f;
        far.at[i].radius = 500.0f;
    }
    CHECK(splitFormat(&far, SPLIT_THREE, t, sizeof(t)) && splitParse(t, SPLIT_THREE, &r));
    CHECK_NEAR(r.at[2].radius, SPLIT_RADIUS_MAX_M, 1e-3);
}

int main(void) {
    cuts();
    arrangement();
    recentre();
    hits();
    bends();
    inStep();
    autoText();
    text();
    return checksDone("split");
}
