// 3D that follows the viewer's eye distance (xr_ipd.h): the steadied read, the strength and the cap
#include "check.h"
#include "xr_ipd.h"
#include "xr_shared.h"

#include <string.h>

#define FRAME 11111111LL   // 90 Hz

static int64_t now;

// n frames of one read; how many of them were ones to log
static int feed(IpdTrack* t, float mm, int n) {
    int said = 0;
    for (int i = 0; i < n; i++) {
        now += FRAME;
        said += ipdStep(t, 1, mm / 1000.0f, now);
    }
    return said;
}

static float mm(const IpdTrack* t) { return ipdInUse(t, now) * 1000.0f; }

static void settles(void) {
    IpdTrack t;
    memset(&t, 0, sizeof(t));
    now = 5000000000LL;
    CHECK(ipdInUse(&t, now) == 0.0f);
    CHECK(feed(&t, 65.8f, 9) == 0 && mm(&t) == 0.0f);
    CHECK(feed(&t, 65.8f, 1) == 1);
    CHECK_NEAR(mm(&t), 65.8, 1e-3);
    CHECK(feed(&t, 65.8f, 500) == 0);
    // Not tracked, or no eye distance at all: not read
    for (int i = 0; i < 40; i++) {
        now += FRAME;
        CHECK(!ipdStep(&t, 0, 0.0699f, now) && !ipdStep(&t, 1, 0.044f, now) && !ipdStep(&t, 1, 0.086f, now));
        CHECK(!ipdStep(&t, 1, 0.0f, now) && !ipdStep(&t, 1, NAN, now));
    }
    CHECK_NEAR(mm(&t), 65.8, 1e-3);
    // Two bad frames in the ten are trimmed
    feed(&t, 80.0f, 2);
    feed(&t, 65.8f, 60);
    CHECK_NEAR(mm(&t), 65.8, 1e-3);
    // Jitter and a drift inside 0.3 mm move nothing
    for (int i = 0; i < 300; i++) feed(&t, i % 2 ? 65.6f : 66.0f, 1);
    CHECK(feed(&t, 66.05f, 300) == 0);
    CHECK_NEAR(mm(&t), 65.8, 1e-3);
}

static void moves(void) {
    IpdTrack t;
    memset(&t, 0, sizeof(t));
    now = 5000000000LL;
    feed(&t, 65.8f, 100);
    // Held for 0.15 s from when the average has left, then eased over 0.05 s
    int64_t start = now, left = 0, done = 0;
    float last = mm(&t);
    int back = 0;
    for (int i = 0; i < 60; i++) {
        feed(&t, 67.6f, 1);
        float v = mm(&t);
        back |= v < last - 1e-4f;
        if (left == 0 && v > 65.81f) left = now;
        if (done == 0 && v > 67.59f) done = now;
        last = v;
    }
    CHECK(!back && left > 0 && done > 0);
    CHECK(left - start >= IPD_HOLD_NS && left - start <= IPD_HOLD_NS + 6 * FRAME);
    CHECK(done - left >= 2 * FRAME && done - left <= IPD_EASE_NS + 2 * FRAME);
    CHECK_NEAR(mm(&t), 67.6, 1e-3);
    // A knock shorter than that is nothing
    feed(&t, 70.0f, 10);
    feed(&t, 67.6f, 100);
    CHECK_NEAR(mm(&t), 67.6, 1e-3);
    // The dial turned as the headset showed it, 65.8 to 69.9 mm in 1.3 s: followed on the way, said once
    memset(&t, 0, sizeof(t));
    CHECK(feed(&t, 65.8f, 100) == 1);
    int said = 0;
    for (int i = 0; i <= 117; i++) said += feed(&t, 65.8f + 4.1f * (float)i / 117.0f, 1);
    CHECK(said == 0 && mm(&t) > 67.5f);
    said = feed(&t, 69.9f, 300);
    CHECK(said == 1);
    CHECK_NEAR(mm(&t), 69.9, 0.31);
    // The headset off and on with another head: the old frames are not averaged with the new
    now += 60000000000LL;
    CHECK(feed(&t, 60.0f, 9) == 0 && mm(&t) > 69.0f);
    CHECK(feed(&t, 60.0f, 200) == 1);
    CHECK_NEAR(mm(&t), 60.0, 1e-3);
}

static void strength(void) {
    // Room for it all: the same share of the IPD for every viewer
    float s = ipdSeparation(0.006f, 0.5f, 3.0f, 0.063f);
    CHECK_NEAR(s, 0.006, 1e-7);
    CHECK_NEAR(ipdSeparation(0.006f, 0.5f, 3.0f, 0.070f), 0.006 * 70.0 / 63.0, 1e-7);
    CHECK_NEAR(ipdSeparation(0.006f, 0.5f, 3.0f, 0.056f), 0.006 * 56.0 / 63.0, 1e-7);
    // No read yet: the nominal one
    CHECK(ipdSeparation(0.006f, 0.5f, 3.0f, 0.0f) == s);
    CHECK(ipdSeparation(0.0f, 1.0f, 22.0f, 0.063f) == 0.0f);
    // No far side to the picture: nothing to hold
    CHECK_NEAR(ipdSeparation(0.015f, 0.0f, 22.0f, 0.063f), 0.015, 1e-7);
}

static void cap(void) {
    // The track's end in the largest room: 660 mm asked, the IPD given
    CHECK_NEAR(ipdFarDisparity(COG_SEP_MAX, 1.0f, 22.0f), 0.66, 1e-5);
    static const float WIDTHS[] = { 0.8f, 3.0f, 8.0f, 14.0f, 22.0f, 88.0f };
    for (int w = 0; w < 6; w++) {
        for (float ipd = 0.045f; ipd < 0.0855f; ipd += 0.005f) {
            for (int c = 0; c <= 10; c++) {
                for (int u = 0; u <= COG_SEP_STEPS; u++) {
                    float conv = (float)c / 10.0f, sep = (float)u * 0.001f;
                    float got = ipdSeparation(sep, conv, WIDTHS[w], ipd);
                    float far = ipdFarDisparity(got, conv, WIDTHS[w]);
                    float asked = ipdFarDisparity(sep * ipd / IPD_NOMINAL_M, conv, WIDTHS[w]);
                    CHECK(far <= ipd * 1.00001f && got >= 0.0f);
                    CHECK(asked > ipd || fabsf(far - asked) < 1e-6f);   // held only where it has to be
                }
            }
            for (int c = 0; c <= 10; c++) {
                float shift = ((float)c / 10.0f - 0.5f) * 2.0f * SBS_SHIFT_MAX;
                float got = ipdPairShift(shift, WIDTHS[w], ipd);
                CHECK(2.0f * got * WIDTHS[w] <= ipd * 1.00001f);
                CHECK(2.0f * shift * WIDTHS[w] > ipd || got == shift);
            }
        }
    }
}

int main(void) {
    settles();
    moves();
    strength();
    cap();
    return checksDone("ipd");
}
