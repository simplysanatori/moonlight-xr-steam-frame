// The quad settle (xr_settle.h) by itself: one place in the list, what is
// asked for in it and what goes in, frame by frame. The whole lists, against a
// model of SteamVR's overlays: tests/m4/test_settle.c
#include "check.h"
#include "xr_settle.h"

#include <string.h>

#define ATLAS ((XrSwapchain)(uintptr_t)0x11)
#define PICTURE ((XrSwapchain)(uintptr_t)0x22)
#define LOCAL ((XrSpace)(uintptr_t)0x33)
#define VIEW ((XrSpace)(uintptr_t)0x44)

static XrCompositionLayerQuad quad(XrSwapchain chain, int texW, int texH, float x, float y, float w, float h) {
    XrCompositionLayerQuad q;
    memset(&q, 0, sizeof(q));
    q.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
    q.subImage.swapchain = chain;
    q.subImage.imageRect.extent.width = texW;
    q.subImage.imageRect.extent.height = texH;
    q.space = LOCAL;
    q.pose.orientation.w = 1.0f;
    q.pose.position = (XrVector3f){ x, y, -2.5f };
    q.size.width = w;
    q.size.height = h;
    return q;
}
static XrCompositionLayerQuad icon(float x) { return quad(ATLAS, 128, 128, x, -0.8f, 0.12f, 0.12f); }
// a beam lying in the plane, its start at the origin, to keep the numbers plain
static XrCompositionLayerQuad beam(float length) { return quad(ATLAS, 64, 256, 0.0f, length * 0.5f, 0.01f, length); }

static int step(SettlePlace* p, XrCompositionLayerQuad ask, int kind, XrCompositionLayerQuad* put) {
    return settleStep(p, &ask, kind, 1, 1, put);
}

// The runtime's height, and the line itself: a button's width with the beam's aspect
static void mixes(void) {
    XrCompositionLayerQuad i = icon(0.0f), b = beam(2.3f);
    float w, h;
    settleMix(&b, &b, &b, &w, &h);
    CHECK_NEAR(w, 0.01, 1e-6);
    CHECK_NEAR(h, 2.3, 1e-4);
    settleMix(&i, &b, &b, &w, &h);   // the width late
    CHECK_NEAR(h, 27.6, 1e-2);
    settleMix(&i, &b, &i, &w, &h);   // the beam's texture still on the button: four times as tall
    CHECK_NEAR(w, 0.12, 1e-6);
    CHECK_NEAR(h, 0.48, 1e-4);
    settleMix(&i, &i, &b, &w, &h);   // the beam's aspect still on the button
    CHECK_NEAR(h, 6.9, 1e-2);
    CHECK_NEAR(settleStray(i.pose, LOCAL, 0.12f, 0.48f, &i), 0.18, 1e-4);
    CHECK(settleStray(i.pose, VIEW, 0.12f, 0.12f, &i) > 1e3f);
}

// A button gives its place to the beam: the button small, the beam small, the beam
static void swap(void) {
    SettlePlace p;
    memset(&p, 0, sizeof(p));
    XrCompositionLayerQuad put;
    for (int f = 0; f < 5; f++) step(&p, icon(0.0f), SETTLE_QUAD, &put);
    CHECK(step(&p, icon(0.0f), SETTLE_QUAD, &put) == SETTLE_AS_ASKED);
    for (int f = 0; f < SETTLE_LATE; f++) {
        CHECK(step(&p, beam(2.3f), SETTLE_BEAM, &put) == SETTLE_LAST_SMALL);
        CHECK(put.size.width <= SETTLE_SMALL_W && put.subImage.imageRect.extent.width == 128);
        CHECK_NEAR(put.size.height / put.size.width, 1.0, 1e-4);   // its own shape kept
    }
    for (int f = 0; f < SETTLE_LATE; f++) {
        CHECK(step(&p, beam(2.3f), SETTLE_BEAM, &put) == SETTLE_SMALL);
        CHECK(put.size.width <= SETTLE_SMALL_W && put.subImage.imageRect.extent.width == 64);
        CHECK_NEAR(put.size.height / put.size.width, 230.0, 0.1);
    }
    CHECK(step(&p, beam(2.3f), SETTLE_BEAM, &put) == SETTLE_AS_ASKED);
    CHECK(put.size.height == 2.3f);
}

// What needs nothing: the same quad moving, one button for the next, and the picture whatever was there
static void untouched(void) {
    SettlePlace p;
    memset(&p, 0, sizeof(p));
    XrCompositionLayerQuad put;
    for (int f = 0; f < 3; f++) step(&p, icon(0.0f), SETTLE_QUAD, &put);
    for (int f = 0; f < 20; f++) {
        CHECK(step(&p, icon(0.02f * (float)f), SETTLE_QUAD, &put) == SETTLE_AS_ASKED);
    }
    for (int f = 0; f < 6; f++) {   // another cell of the strip, and the size it has under the ray
        XrCompositionLayerQuad other = icon(0.38f);
        other.subImage.imageRect.offset.x = 128 * f;
        other.size.width = other.size.height = f & 1 ? 0.12f * 1.18f : 0.12f;
        CHECK(step(&p, other, SETTLE_QUAD, &put) == SETTLE_AS_ASKED);
    }
    XrCompositionLayerQuad picture = quad(PICTURE, 2560, 1440, 0.0f, 0.0f, 2.4f, 1.35f);
    CHECK(step(&p, picture, SETTLE_BASE, &put) == SETTLE_AS_ASKED && put.size.width == 2.4f);
    // a beam growing and shrinking with a sweep, 3 cm a frame
    memset(&p, 0, sizeof(p));
    for (int f = 0; f < 3; f++) step(&p, beam(2.3f), SETTLE_BEAM, &put);
    for (int f = 0; f < 40; f++) {
        float length = 2.3f + 0.03f * (float)(f < 20 ? f : 40 - f);
        CHECK(step(&p, beam(length), SETTLE_BEAM, &put) == SETTLE_AS_ASKED);
    }
}

// The beam's own length jumping: never small unless too little of it is left, always on its ray and
// within its end, and the whole of it again within four frames
static void jumps(void) {
    static const float TO[][2] = { { 1.0f, 2.5f }, { 2.3f, 4.0f }, { 4.0f, 2.3f }, { 2.5f, 1.4f }, { 4.0f, 1.0f } };
    static const int FRAMES[] = { 2, 2, 4, 4, 4 };
    for (int k = 0; k < 5; k++) {
        SettlePlace p;
        memset(&p, 0, sizeof(p));
        XrCompositionLayerQuad put;
        for (int f = 0; f < 6; f++) step(&p, beam(TO[k][0]), SETTLE_BEAM, &put);
        int held = 0, did;
        while ((did = step(&p, beam(TO[k][1]), SETTLE_BEAM, &put)) != SETTLE_AS_ASKED && held < 20) {
            CHECK(did == (k == 4 ? (held < 2 ? SETTLE_LAST_SMALL : SETTLE_SMALL) : SETTLE_EASED));
            if (did == SETTLE_EASED) {
                CHECK(put.size.width == 0.01f && put.size.height > SETTLE_STRAY_M);
                CHECK(put.pose.position.y - put.size.height * 0.5f > -1e-4f);
                CHECK(put.pose.position.y + put.size.height * 0.5f < TO[k][1] + 1e-4f);
            }
            held++;
        }
        printf("  the beam %.1f -> %.1f m: %d frames\n", TO[k][0], TO[k][1], held);
        CHECK(held == FRAMES[k]);
        // left alone when asked
        memset(&p, 0, sizeof(p));
        XrCompositionLayerQuad from = beam(TO[k][0]), to = beam(TO[k][1]);
        for (int f = 0; f < 6; f++) settleStep(&p, &from, SETTLE_BEAM, 1, 0, &put);
        CHECK(settleStep(&p, &to, SETTLE_BEAM, 1, 0, &put) == SETTLE_AS_ASKED);
    }
}

// A place left out holds nothing of a size, so the next quad in it waits only for itself; and a
// swapchain that may be gone is never named again
static void leaving(void) {
    SettlePlace p;
    memset(&p, 0, sizeof(p));
    XrCompositionLayerQuad put;
    CHECK(!settleHolds(&p));
    for (int f = 0; f < 6; f++) step(&p, beam(2.3f), SETTLE_BEAM, &put);
    CHECK(settleHolds(&p));
    settleRest(&p, 0, &put);
    CHECK(put.size.width <= SETTLE_SMALL_W && put.subImage.imageRect.extent.height == 256);
    CHECK(!settleHolds(&p));
    for (int f = 0; f < 5; f++) settleRest(&p, 1, &put);
    int held = 0;
    while (step(&p, icon(0.0f), SETTLE_QUAD, &put) != SETTLE_AS_ASKED && held < 20) {
        CHECK(put.subImage.imageRect.extent.height == 128);
        held++;
    }
    CHECK(held == SETTLE_LATE);

    memset(&p, 0, sizeof(p));
    XrCompositionLayerQuad picture = quad(PICTURE, 2560, 1440, 0.0f, 0.0f, 2.4f, 1.35f), b = beam(2.3f);
    for (int f = 0; f < 6; f++) step(&p, picture, SETTLE_BASE, &put);
    for (int f = 0; f < 6; f++) {
        settleStep(&p, &b, SETTLE_BEAM, 0, 1, &put);
        CHECK(put.subImage.swapchain == ATLAS);
    }
    CHECK(put.size.height == 2.3f);
}

int main(void) {
    mixes();
    swap();
    untouched();
    jumps();
    leaving();
    return checksDone("settle");
}
