// The display refresh rate choice and the frame budget behind it, against the
// rate lists the headsets actually offer
#include "check.h"
#include "xr_rate.h"
#include "../../backend/fps_cap.h"

static const float QUEST2[] = { 60.0f, 72.0f, 80.0f, 90.0f, 120.0f };
static const float QUEST3[] = { 72.0f, 80.0f, 90.0f, 120.0f };
static const float PICO[] = { 72.0f, 90.0f };
// A runtime that reports its rates the way a video standard would
static const float NTSC[] = { 71.93f, 89.91f, 119.88f };

#define N(list) ((int)(sizeof(list) / sizeof(list[0])))

// Native (lane refresh): the Steam Frame. SteamVR offers the one rate its per-app setting gives
// the app; the display itself has these four.
static const float FRAME_ALL[] = { 72.0f, 90.0f, 120.0f, 144.0f };
static const float FRAME_90[] = { 90.0f };
static const float FRAME_120[] = { 120.0f };
static const float FRAME_144[] = { 144.0f };

static void testSteamFrameRates(void) {
    for (int m = 0; m <= 1; m++) {
        CHECK_NEAR(rateForStream(144, FRAME_ALL, N(FRAME_ALL), m), 144, 0);
        CHECK_NEAR(rateForStream(120, FRAME_ALL, N(FRAME_ALL), m), 120, 0);
        CHECK_NEAR(rateForStream(144, FRAME_144, N(FRAME_144), m), 144, 0);
        CHECK_NEAR(rateForStream(120, FRAME_120, N(FRAME_120), m), 120, 0);
        // one rate offered: that rate, whatever the stream asks
        CHECK_NEAR(rateForStream(144, FRAME_90, N(FRAME_90), m), 90, 0);
        CHECK_NEAR(rateForStream(90, FRAME_144, N(FRAME_144), m), 144, 0);
    }
    // 60 shows each frame twice at 120, and 72 at 144
    CHECK_NEAR(rateForStream(60, FRAME_ALL, N(FRAME_ALL), 1), 120, 0);
    CHECK_NEAR(rateForStream(72, FRAME_ALL, N(FRAME_ALL), 1), 72, 0);
    // with the 3D on and over budget, 144 steps to 120, and never below the 72 floor
    CHECK_NEAR(rateChoose(144, FRAME_ALL, N(FRAME_ALL), 1, 0.0f, 7.5f), 120, 0);
    CHECK_NEAR(rateChoose(144, FRAME_ALL, N(FRAME_ALL), 1, 120.0f, 9.0f), 90, 0);
    CHECK_NEAR(rateChoose(144, FRAME_ALL, N(FRAME_ALL), 1, 72.0f, 20.0f), 72, 0);
    CHECK_NEAR(rateChoose(144, FRAME_ALL, N(FRAME_ALL), 1, 0.0f, 6.5f), 144, 0);
    // one rate offered: nothing to step down to
    CHECK_NEAR(rateChoose(144, FRAME_144, N(FRAME_144), 1, 0.0f, 9.0f), 144, 0);
}

static void testStreamGetsItsOwnRate(void) {
    // Whether or not a multiple may be taken, the stream's own rate comes first
    for (int m = 0; m <= 1; m++) {
        CHECK_NEAR(rateForStream(120, QUEST3, N(QUEST3), m), 120, 0);
        CHECK_NEAR(rateForStream(90, QUEST3, N(QUEST3), m), 90, 0);
        CHECK_NEAR(rateForStream(72, QUEST3, N(QUEST3), m), 72, 0);
        CHECK_NEAR(rateForStream(60, QUEST2, N(QUEST2), m), 60, 0);
        CHECK_NEAR(rateForStream(120, QUEST2, N(QUEST2), m), 120, 0);
        CHECK_NEAR(rateForStream(90, PICO, N(PICO), m), 90, 0);
        // Close enough counts, and the runtime's own value is what is asked for
        CHECK_NEAR(rateForStream(120, NTSC, N(NTSC), m), 119.88f, 1e-4);
        CHECK_NEAR(rateForStream(90, NTSC, N(NTSC), m), 89.91f, 1e-4);
    }
}

static void testNoMatchTakesTheNearestAbove(void) {
    // Without a multiple, a 60 fps stream on a headset without 60 goes to
    // the nearest rate that still shows every frame
    CHECK_NEAR(rateForStream(60, QUEST3, N(QUEST3), 0), 72, 0);
    CHECK_NEAR(rateForStream(60, PICO, N(PICO), 0), 72, 0);
    CHECK_NEAR(rateForStream(30, QUEST2, N(QUEST2), 0), 60, 0);
    CHECK_NEAR(rateForStream(30, QUEST3, N(QUEST3), 0), 72, 0);
    CHECK_NEAR(rateForStream(45, QUEST3, N(QUEST3), 0), 72, 0);
    CHECK_NEAR(rateForStream(100, QUEST3, N(QUEST3), 0), 120, 0);
    CHECK_NEAR(rateForStream(75, QUEST2, N(QUEST2), 0), 80, 0);
}

static void testAWholeMultipleBeforeTheNearestAbove(void) {
    // 60 on 120 shows every frame for two refreshes; on 72 one in five is
    // held twice
    CHECK_NEAR(rateForStream(60, QUEST3, N(QUEST3), 1), 120, 0);
    CHECK_NEAR(rateForStream(45, QUEST3, N(QUEST3), 1), 90, 0);
    CHECK_NEAR(rateForStream(40, QUEST3, N(QUEST3), 1), 80, 0);
    CHECK_NEAR(rateForStream(30, QUEST3, N(QUEST3), 1), 90, 0);
    // The lowest multiple, not the highest
    CHECK_NEAR(rateForStream(24, QUEST3, N(QUEST3), 1), 72, 0);
    CHECK_NEAR(rateForStream(30, QUEST2, N(QUEST2), 1), 60, 0);
    // The runtime's own near multiples count
    CHECK_NEAR(rateForStream(60, NTSC, N(NTSC), 1), 119.88f, 1e-4);
    CHECK_NEAR(rateForStream(24, NTSC, N(NTSC), 1), 71.93f, 1e-4);
    // With no multiple offered, the nearest above as before
    CHECK_NEAR(rateForStream(60, PICO, N(PICO), 1), 72, 0);
    CHECK_NEAR(rateForStream(50, QUEST3, N(QUEST3), 1), 72, 0);
    CHECK_NEAR(rateForStream(100, QUEST3, N(QUEST3), 1), 120, 0);
    CHECK_NEAR(rateForStream(75, QUEST2, N(QUEST2), 1), 80, 0);
}

static void testFasterThanAnythingTakesTheHighest(void) {
    for (int m = 0; m <= 1; m++) {
        CHECK_NEAR(rateForStream(120, PICO, N(PICO), m), 90, 0);
        CHECK_NEAR(rateForStream(144, QUEST3, N(QUEST3), m), 120, 0);
        CHECK_NEAR(rateForStream(240, NTSC, N(NTSC), m), 119.88f, 1e-4);
    }
}

static void testNothingToAskFor(void) {
    for (int m = 0; m <= 1; m++) {
        CHECK(rateForStream(90, QUEST3, 0, m) == 0.0f);
        CHECK(rateForStream(90, NULL, 4, m) == 0.0f);
        CHECK(rateForStream(0, QUEST3, N(QUEST3), m) == 0.0f);
        CHECK(rateForStream(-60, QUEST3, N(QUEST3), m) == 0.0f);
        float junk[] = { 0.0f, -1.0f };
        CHECK(rateForStream(90, junk, 2, m) == 0.0f);
    }
    CHECK(rateChoose(90, QUEST3, 0, 1, 0, 20) == 0.0f);
}

static void testOffered(void) {
    CHECK_NEAR(rateOffered(80, QUEST3, N(QUEST3)), 80, 0);
    CHECK_NEAR(rateOffered(120.3f, QUEST3, N(QUEST3)), 120, 0);
    CHECK(rateOffered(60, QUEST3, N(QUEST3)) == 0.0f);
    CHECK(rateOffered(0, QUEST3, N(QUEST3)) == 0.0f);
}

static void testStepDownStopsAtTheFloor(void) {
    CHECK_NEAR(rateStepDown(120, QUEST3, N(QUEST3), RATE_FLOOR_HZ), 90, 0);
    CHECK_NEAR(rateStepDown(90, QUEST3, N(QUEST3), RATE_FLOOR_HZ), 80, 0);
    CHECK_NEAR(rateStepDown(80, QUEST3, N(QUEST3), RATE_FLOOR_HZ), 72, 0);
    CHECK(rateStepDown(72, QUEST3, N(QUEST3), RATE_FLOOR_HZ) == 0.0f);
    // The Quest 2's 60 is under the floor, so 72 is as low as the budget goes
    CHECK(rateStepDown(72, QUEST2, N(QUEST2), RATE_FLOOR_HZ) == 0.0f);
    CHECK_NEAR(rateStepDown(90, PICO, N(PICO), RATE_FLOOR_HZ), 72, 0);
    // A floor a hair over the runtime's own value still lets it through
    CHECK_NEAR(rateStepDown(89.91f, NTSC, N(NTSC), RATE_FLOOR_HZ), 71.93f, 1e-4);
    CHECK(rateStepDown(90, NULL, 3, RATE_FLOOR_HZ) == 0.0f);
}

static void testWarpOffIsTheStreamRate(void) {
    // However slow the frames, with the 3D off the stream decides alone
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 0, 0, 0), 120, 0);
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 0, 90, 30), 120, 0);
    CHECK_NEAR(rateChoose(60, QUEST2, N(QUEST2), 0, 0, 30), 60, 0);
}

static void testWarpOnStartsAtTheStreamRate(void) {
    // Nothing measured yet, so the stream's rate is tried first
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 0, 0), 120, 0);
    CHECK_NEAR(rateChoose(90, QUEST3, N(QUEST3), 1, 0, 0), 90, 0);
    // A frame that fits its period keeps the rate, edge included
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 0, 8.0f), 120, 0);
    CHECK_NEAR(rateChoose(90, QUEST3, N(QUEST3), 1, 0, 11.1f), 90, 0);
}

static void testWarpOverBudgetStepsDownOne(void) {
    // 9 ms does not fit 120 Hz's 8.3, so one step, not straight to the floor
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 0, 9.0f), 90, 0);
    // 12.35 ms, the model on every frame of a 4K stream on the Quest 3,
    // does not fit 90 Hz either, and the next step is 80
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 90, 12.35f), 80, 0);
    CHECK_NEAR(rateChoose(90, PICO, N(PICO), 1, 0, 12.0f), 72, 0);
    CHECK_NEAR(rateChoose(120, NTSC, N(NTSC), 1, 0, 9.0f), 89.91f, 1e-4);
}

static void testWarpNeverClimbsBackPastTheHeldRate(void) {
    // Stepped down to 90 once, the warp stays there however quick it looks
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 90, 0), 90, 0);
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 90, 4.0f), 90, 0);
    // A held rate above the stream's does not raise it
    CHECK_NEAR(rateChoose(72, QUEST3, N(QUEST3), 1, 90, 0), 72, 0);
    // A held rate the runtime does not offer is ignored rather than asked for
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 85, 0), 120, 0);
}

static void testTheMultipleUnlessASteppedDownRateIsHeld(void) {
    // A 60 fps stream lands on 120 with the 3D off, or on with nothing held
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 0, 0, 0), 120, 0);
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 1, 0, 0), 120, 0);
    CHECK_NEAR(rateChoose(45, QUEST3, N(QUEST3), 1, 0, 0), 90, 0);
    CHECK_NEAR(rateChoose(90, QUEST3, N(QUEST3), 1, 0, 0), 90, 0);
    CHECK_NEAR(rateChoose(24, QUEST3, N(QUEST3), 1, 0, 0), 72, 0);
    // A step down held below the multiple rules it out while the 3D is on
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 1, 90, 0), 72, 0);
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 1, 72, 0), 72, 0);
    CHECK_NEAR(rateChoose(45, QUEST3, N(QUEST3), 1, 80, 0), 72, 0);
    // and with it off the multiple is back
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 0, 90, 30), 120, 0);
    // A held rate at the multiple is not a step down
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 1, 120, 0), 120, 0);
    // The step down still applies from the multiple, one offered rate at a
    // time, the way the budget asks with the rate in force as the held one
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 1, 120, 9.0f), 90, 0);
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 1, 0, 9.0f), 90, 0);
    // and from there the nearest above, which already fits
    CHECK_NEAR(rateChoose(60, QUEST3, N(QUEST3), 1, 90, 12.0f), 72, 0);
}

static void testFloorHolds(void) {
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 72, 20.0f), 72, 0);
    CHECK_NEAR(rateChoose(72, QUEST2, N(QUEST2), 1, 0, 20.0f), 72, 0);
    // A stream under the floor keeps its own rate and is never pushed lower
    CHECK_NEAR(rateChoose(60, QUEST2, N(QUEST2), 1, 0, 20.0f), 60, 0);
}

// Feeds a whole window of frames at a CPU and a GPU time, per frame at hz
static int feedWindow(RateBudget* b, int64_t* now, float hz, float cpuMs, float gpuMs,
                      int warps) {
    int64_t period = (int64_t)(1e9 / hz);
    int64_t end = *now + RATE_WINDOW_NS;
    int verdict = RATE_WINDOW_FILLING;
    int frame = 0;
    int frames = (int)(RATE_WINDOW_NS / period);
    while (verdict == RATE_WINDOW_FILLING) {
        rateBudgetCpu(b, (int64_t)(cpuMs * 1e6));
        // Spread the warps over the window, the way a stream at a lower rate
        // than the display lands
        if (warps > 0 && (long)frame * warps / frames != (long)(frame + 1) * warps / frames) {
            rateBudgetGpu(b, (int64_t)(gpuMs * 1e6));
        }
        frame++;
        *now += period;
        verdict = rateBudgetTick(b, *now, hz);
        CHECK(*now <= end + period);
    }
    return verdict;
}

static void testBudgetSettlesThenHolds(void) {
    RateBudget b;
    int64_t now = 1000000000LL;
    rateBudgetStart(&b, now, RATE_SETTLE_WINDOWS);
    CHECK(rateBudgetTick(&b, now + 1, 90) == RATE_WINDOW_FILLING);
    // Thrown away however bad it was
    CHECK(feedWindow(&b, &now, 90, 1.0f, 30.0f, 60) == RATE_WINDOW_SETTLING);
    CHECK_NEAR(b.frameMs, 30.0f, 0.01);
    CHECK(feedWindow(&b, &now, 90, 1.0f, 5.8f, 60) == RATE_WINDOW_HELD);
    CHECK_NEAR(b.gpuMs, 5.8f, 0.01);
    CHECK_NEAR(b.cpuMs, 1.0f, 0.01);
    CHECK_NEAR(b.frameMs, 5.8f, 0.01);
    CHECK(b.lastGpuFrames >= 59 && b.lastGpuFrames <= 61);
}

static void testBudgetNeedsWindowsInARow(void) {
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    // Two over, then a good one resets the run
    CHECK(feedWindow(&b, &now, 120, 1.0f, 9.0f, 120) == RATE_WINDOW_SLIPPING);
    CHECK(feedWindow(&b, &now, 120, 1.0f, 9.0f, 120) == RATE_WINDOW_SLIPPING);
    CHECK(feedWindow(&b, &now, 120, 1.0f, 7.0f, 120) == RATE_WINDOW_HELD);
    // Then RATE_OVER_WINDOWS in a row is the call to step down
    for (int i = 1; i < RATE_OVER_WINDOWS; i++) {
        CHECK(feedWindow(&b, &now, 120, 1.0f, 9.0f, 120) == RATE_WINDOW_SLIPPING);
    }
    CHECK(feedWindow(&b, &now, 120, 1.0f, 9.0f, 120) == RATE_WINDOW_OVER);
    // And the count starts again after it
    CHECK(feedWindow(&b, &now, 120, 1.0f, 9.0f, 120) == RATE_WINDOW_SLIPPING);
}

static void testBudgetTakesTheSlowerSide(void) {
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    // A frame loop slow on the CPU is over even with a quick GPU
    CHECK(feedWindow(&b, &now, 90, 12.0f, 2.0f, 60) == RATE_WINDOW_SLIPPING);
    CHECK_NEAR(b.frameMs, 12.0f, 0.01);
}

static void testBudgetIgnoresAFewWarps(void) {
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    // A desktop standing still: a handful of slow warps prove nothing
    CHECK(feedWindow(&b, &now, 90, 1.0f, 20.0f, RATE_MIN_GPU_SAMPLES - 5) == RATE_WINDOW_HELD);
    CHECK(b.gpuMs == 0.0f);
    CHECK_NEAR(b.frameMs, 1.0f, 0.01);
}

static void testBudgetAddsTheRoom(void) {
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    for (int i = 0; i < 60; i++) {
        rateBudgetRoom(&b, 3000000L);
    }
    // 6 ms of warp and 3 of room is 9, over 120 Hz's period
    CHECK(feedWindow(&b, &now, 120, 1.0f, 6.0f, 60) == RATE_WINDOW_SLIPPING);
    CHECK_NEAR(b.gpuMs, 9.0f, 0.01);
}

static void testBudgetCountsMissedRefreshes(void) {
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    rateBudgetMissed(&b, 2);
    rateBudgetMissed(&b, 0);
    rateBudgetMissed(&b, -3);
    rateBudgetMissed(&b, 1);
    feedWindow(&b, &now, 90, 1.0f, 1.0f, 60);
    CHECK(b.lastMissed == 3);
    // A fresh window starts from none
    feedWindow(&b, &now, 90, 1.0f, 1.0f, 60);
    CHECK(b.lastMissed == 0);
}

// A window at hz where every frame takes a quick warp but one frame in
// lateEvery misses the refresh after it
static int feedLate(RateBudget* b, int64_t* now, float hz, int lateEvery) {
    int64_t period = (int64_t)(1e9 / hz);
    int verdict = RATE_WINDOW_FILLING;
    int frame = 0;
    while (verdict == RATE_WINDOW_FILLING) {
        rateBudgetCpu(b, 1000000L);
        rateBudgetGpu(b, 3000000L);
        int late = lateEvery > 0 && frame % lateEvery == 0;
        *now += late ? 2 * period : period;
        rateBudgetMissed(b, late ? 1 : 0);
        frame++;
        verdict = rateBudgetTick(b, *now, hz);
    }
    return verdict;
}

static void testMissedAtHalfRate(void) {
    const int64_t P144 = 6944444, P90 = 11111111;
    // On time, one late, and two
    CHECK(rateMissed(P144, P144, 144.0f) == 0);
    CHECK(rateMissed(2 * P144, P144, 144.0f) == 1);
    CHECK(rateMissed(3 * P144, P144, 144.0f) == 2);
    CHECK(rateMissed(2 * P144 + 300000, P144, 143.9f) == 1);
    // SteamVR's half and third rate, whose period grows with the step
    CHECK(rateMissed(2 * P144, 2 * P144, 144.0f) == 1);
    CHECK(rateMissed(3 * P144, 3 * P144, 144.0f) == 2);
    CHECK(rateMissed(4 * P144, 2 * P144, 144.0f) == 3);
    // A stale 144 with the display on 90, a stale 90 on 144, and no rate known: the frame's own period
    CHECK(rateMissed(P90, P90, 144.0f) == 0);
    CHECK(rateMissed(2 * P90, P90, 144.0f) == 1);
    CHECK(rateMissed(2 * P144, 2 * P144, 90.0f) == 0);
    CHECK(rateMissed(2 * P144, 2 * P144, 0.0f) == 0);
    CHECK(rateMissed(P144, 0, 144.0f) == 0);
    CHECK(rateMissed(0, P144, 144.0f) == 0);
}

// A window of frames a step apart with quick work, as displayFrameBegun counts them on a 144 Hz display
static int feedPaced(RateBudget* b, int64_t* now, int64_t stepNs, int64_t periodNs, float gpuMs) {
    int verdict = RATE_WINDOW_FILLING;
    while (verdict == RATE_WINDOW_FILLING) {
        rateBudgetCpu(b, 900000L);
        rateBudgetGpu(b, (int64_t)(gpuMs * 1e6));
        long missed = rateMissed(stepNs, periodNs, 0.0f);
        rateBudgetMissed(b, missed);
        rateBudgetHalved(b, rateMissed(stepNs, periodNs, 144.0f) - missed);
        *now += stepNs;
        verdict = rateBudgetTick(b, *now, 144.0f);
    }
    return verdict;
}

static void testHalfRateIsTheRoomsAlone(void) {
    const int64_t P144 = 6944444;
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    // SteamVR's half rate with quick work: not held for the rooms, held for the depth and the display, however long
    for (int i = 0; i < 2 * RATE_OVER_WINDOWS; i++) {
        int verdict = feedPaced(&b, &now, 2 * P144, 2 * P144, 5.5f);
        CHECK(verdict == RATE_WINDOW_HELD && rateRoomVerdict(&b, verdict) == RATE_WINDOW_SLIPPING);
        CHECK(b.lastMissed == b.lastFrames);
    }
    CHECK_NEAR(b.frameMs, 5.5, 0.01);
    CHECK_NEAR(b.paceMs, 13.89, 0.01);
    // Work over the display's period is slow for all of them at half rate too
    CHECK(feedPaced(&b, &now, 2 * P144, 2 * P144, 8.0f) == RATE_WINDOW_SLIPPING);
    // and so are refreshes missed at the display's own period, a GPU kept busy
    int verdict = feedPaced(&b, &now, 2 * P144, P144, 5.5f);
    CHECK(verdict == RATE_WINDOW_SLIPPING && rateRoomVerdict(&b, verdict) == RATE_WINDOW_SLIPPING);
    // Full rate again
    verdict = feedPaced(&b, &now, P144, P144, 5.5f);
    CHECK(verdict == RATE_WINDOW_HELD && rateRoomVerdict(&b, verdict) == RATE_WINDOW_HELD);
    CHECK(b.lastMissed == 0);
    CHECK(rateRoomVerdict(&b, RATE_WINDOW_SETTLING) == RATE_WINDOW_SETTLING);
}

static void testBudgetCountsABusyGpuByItsPace(void) {
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    // Every warp fits 80 Hz's 12.5 ms, but a third of the refreshes go by
    // without a frame: the loop's pace is the frame time then
    CHECK(feedLate(&b, &now, 80, 2) == RATE_WINDOW_SLIPPING);
    CHECK_NEAR(b.gpuMs, 3.0f, 0.01);
    CHECK_NEAR(b.paceMs, 18.75f, 0.2);
    CHECK_NEAR(b.frameMs, b.paceMs, 1e-6);
    CHECK(b.lastMissed * 3 >= b.lastFrames + b.lastMissed - 2);
    // A miss in twenty is a hiccup and the warp's time stands
    rateBudgetStart(&b, now, 0);
    CHECK(feedLate(&b, &now, 80, 20) == RATE_WINDOW_HELD);
    CHECK_NEAR(b.frameMs, 3.0f, 0.01);
    CHECK(b.paceMs > 12.5f);
    // Exactly the share is not past it, one in eight is
    rateBudgetStart(&b, now, 0);
    CHECK(feedLate(&b, &now, 80, 9) == RATE_WINDOW_HELD);
    rateBudgetStart(&b, now, 0);
    CHECK(feedLate(&b, &now, 80, 8) == RATE_WINDOW_SLIPPING);
    CHECK(b.frameMs > 12.5f);
    // And the stepped down rate it leads to, through the same choice
    CHECK_NEAR(rateChoose(120, QUEST3, N(QUEST3), 1, 80, b.frameMs), 72, 0);
}

static void testBudgetWithNothingMeasured(void) {
    RateBudget b;
    int64_t now = 0;
    rateBudgetStart(&b, now, 0);
    now += RATE_WINDOW_NS;
    CHECK(rateBudgetTick(&b, now, 90) == RATE_WINDOW_HELD);
    CHECK(b.frameMs == 0.0f);
    // And with no rate to judge against, however slow the frames, nothing is
    // over
    rateBudgetStart(&b, now, 0);
    for (int i = 0; i < 100; i++) {
        rateBudgetCpu(&b, 30000000L);
    }
    now += RATE_WINDOW_NS;
    CHECK(rateBudgetTick(&b, now, 0) == RATE_WINDOW_HELD);
    CHECK_NEAR(b.frameMs, 30.0f, 0.01);
}

// The rate a session starts on is never news: a change only goes on the toast
// once the session has drawn a focused frame and its first request has landed
static void testTheFirstRateIsNoNews(void) {
    // Asked for 90, not focused yet, landed or not: not settled
    CHECK(!rateSettled(0, 0, 90.0f, 0));
    CHECK(!rateSettled(0, 0, 90.0f, 1));
    // Focused but the request still on its way: not yet, so its landing is
    // not toasted
    CHECK(!rateSettled(0, 1, 90.0f, 0));
    // Focused with it landed, found in force or given up on
    CHECK(rateSettled(0, 1, 90.0f, 1));
    // Nothing asked for, as without the extension: the focused frame will do
    CHECK(rateSettled(0, 1, 0.0f, 0));
    CHECK(!rateSettled(0, 0, 0.0f, 0));
    CHECK(rateSettled(0, 1, NAN, 0));
    // And once settled a later request on its way, a step down or a forced
    // rate, does not unsettle it, so its landing is toasted
    CHECK(rateSettled(1, 1, 72.0f, 0));
    CHECK(rateSettled(1, 0, 72.0f, 0));

    // A session start frame by frame, the way the frame loop latches it
    int settled = 0;
    int toasts = 0;
    // Asked at session begin, before focus; lands while visible
    float asked = 90.0f;
    int confirmed = 0;
    settled = rateSettled(settled, 0, asked, confirmed);
    confirmed = 1;
    toasts += settled;
    settled = rateSettled(settled, 0, asked, confirmed);
    CHECK(!settled);
    // The first focused frame settles it
    settled = rateSettled(settled, 1, asked, confirmed);
    CHECK(settled);
    // A forced 120 mid session: asked again, its landing toasted
    asked = 120.0f;
    confirmed = 0;
    settled = rateSettled(settled, 1, asked, confirmed);
    toasts += settled;
    CHECK(toasts == 1);
}

// A small deterministic jitter, up to amp ns either way
static int64_t jitter(int i, int64_t amp) {
    unsigned h = (unsigned)i * 2654435761u;
    return (int64_t)(h % (unsigned)(2 * amp + 1)) - amp;
}

// Frames at fps for seconds through the gate at perSecond, counting the
// captures and the shortest and longest gap between two
static int gateRun(float fps, int perSecond, float seconds, int64_t amp, int64_t* minGap,
                   int64_t* maxGap) {
    DepthGate g = { 0, 0 };
    int frames = (int)(fps * seconds);
    int taken = 0;
    int64_t last = -1;
    *minGap = INT64_MAX;
    *maxGap = 0;
    for (int i = 0; i < frames; i++) {
        int64_t t = 1000000000LL + (int64_t)(i * (1e9 / fps)) + (i > 0 ? jitter(i, amp) : 0);
        if (depthGateDue(&g, t, perSecond)) {
            if (last >= 0) {
                int64_t gap = t - last;
                *minGap = gap < *minGap ? gap : *minGap;
                *maxGap = gap > *maxGap ? gap : *maxGap;
            }
            last = t;
            taken++;
        }
    }
    return taken;
}

static void testGateHoldsTheRateWhateverTheFrameRate(void) {
    int64_t lo, hi;
    // 20 a second at 60 fps is every third frame, evenly, frame timing
    // jitter and all
    CHECK(gateRun(60, 20, 10, 1000000, &lo, &hi) == 200);
    CHECK(lo >= 48000000 && hi <= 52000000);
    // and at 120 fps it is still 20, where a cadence of 3 would have taken 40
    CHECK(gateRun(120, 20, 10, 1000000, &lo, &hi) == 200);
    CHECK(lo >= 48000000 && hi <= 52000000);
    // 90 fps does not divide by 20, so four and five frames alternate and
    // the average still holds
    int taken = gateRun(90, 20, 10, 500000, &lo, &hi);
    CHECK(taken >= 199 && taken <= 201);
    CHECK(lo >= 44000000 && hi <= 56000000);
    // The Gen 1 start, 12 a second at 72
    taken = gateRun(72, 12, 10, 1000000, &lo, &hi);
    CHECK(taken >= 119 && taken <= 121);
    // A stream slower than the rate gives every frame and no more
    CHECK(gateRun(24, 45, 10, 1000000, &lo, &hi) == 240);
    CHECK(gateRun(24, 20, 10, 0, &lo, &hi) >= 199);
    // The floor and the ceiling
    CHECK(gateRun(60, 5, 10, 1000000, &lo, &hi) == 50);
    taken = gateRun(60, 45, 10, 1000000, &lo, &hi);
    CHECK(taken >= 449 && taken <= 451);
}

// 60 fps content on a 72 Hz frame loop, which only sees a new frame at its
// own refreshes, so the gaps are a refresh or two
static void testGateThroughARefreshGrid(void) {
    DepthGate g = { 0, 0 };
    int taken = 0;
    int64_t refresh = 1000000000LL / 72;
    int64_t lastFrame = -1;
    for (int r = 0; r < 72 * 10; r++) {
        int64_t t = 1000000000LL + r * refresh;
        int64_t frame = (r * refresh) / (1000000000LL / 60);
        if (frame == lastFrame) {
            continue;
        }
        lastFrame = frame;
        taken += depthGateDue(&g, t, 20);
    }
    CHECK(taken >= 199 && taken <= 201);
}

static void testGateAfterAStallDoesNotBurst(void) {
    DepthGate g = { 0, 0 };
    int64_t t = 1000000000LL;
    int64_t frame = 1000000000LL / 60;
    CHECK(depthGateDue(&g, t, 20));
    // Nothing from the decoder for a second
    t += 1000000000LL;
    CHECK(depthGateDue(&g, t, 20));
    // and the next frames go back to every third, not one each to catch up
    int taken = 0;
    for (int i = 1; i <= 6; i++) {
        taken += depthGateDue(&g, t + i * frame, 20);
    }
    CHECK(taken == 2);
}

static void testGateFollowsATargetChange(void) {
    DepthGate g = { 0, 0 };
    int64_t frame = 1000000000LL / 120;
    int taken = 0;
    for (int i = 0; i < 120; i++) {
        taken += depthGateDue(&g, 1000000000LL + i * frame, 20);
    }
    CHECK(taken == 20);
    // Halved, the next second takes half as many
    taken = 0;
    for (int i = 120; i < 240; i++) {
        taken += depthGateDue(&g, 1000000000LL + i * frame, 10);
    }
    CHECK(taken >= 10 && taken <= 11);
    // Nothing to run at, nothing taken
    CHECK(!depthGateDue(&g, 9000000000LL, 0));
}

static void testGateCountsFromAForcedCapture(void) {
    DepthGate g = { 0, 0 };
    int64_t frame = 1000000000LL / 60;
    int64_t t = 5000000000LL;
    // The 3D back on takes the frame in hand, and the gate counts from it
    depthGateTaken(&g, t, 20);
    CHECK(!depthGateDue(&g, t + frame, 20));
    CHECK(!depthGateDue(&g, t + 2 * frame, 20));
    CHECK(depthGateDue(&g, t + 3 * frame, 20));
}

static void testDepthRateClamp(void) {
    CHECK(depthRateClamp(0) == DEPTH_RATE_MIN);
    CHECK(depthRateClamp(-3) == DEPTH_RATE_MIN);
    CHECK(depthRateClamp(5) == 5);
    CHECK(depthRateClamp(20) == 20);
    CHECK(depthRateClamp(45) == 45);
    CHECK(depthRateClamp(60) == DEPTH_RATE_MAX);
}

#define SEC 1000000000LL

static void testGovernorCutsBeforeTheDisplay(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 20);
    CHECK(g.target == 20 && g.cap == 20);
    // The first budget miss halves the depth rate and leaves the display
    CHECK(depthGovernorWindow(&g, 10 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.target == 10);
    // A miss inside the 10 s after it is held, to give the cut time to show
    CHECK(depthGovernorWindow(&g, 16 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_HOLDING);
    CHECK(depthGovernorWindow(&g, 20 * SEC - 1, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_HOLDING);
    CHECK(g.target == 10);
    // Still missed once it is up: halved again, down to the floor
    CHECK(depthGovernorWindow(&g, 20 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.target == 5);
    CHECK(depthGovernorWindow(&g, 26 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_HOLDING);
    // and only from the floor, still missed, is it the display's turn
    CHECK(depthGovernorWindow(&g, 32 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_DISPLAY);
    CHECK(g.target == 5);
    CHECK(depthGovernorWindow(&g, 40 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_DISPLAY);
}

// The way the frame loop drives it: a verdict every 2 s window, a miss
// called after RATE_OVER_WINDOWS over in a row. Returns the moves in order.
static int ladder(DepthGovernor* g, int64_t* now, int windows, int over, int live, int* moves,
                  int64_t* when, int max) {
    int n = 0, overRun = 0;
    for (int w = 0; w < windows; w++) {
        *now += RATE_WINDOW_NS;
        int verdict = RATE_WINDOW_HELD;
        if (over) {
            verdict = ++overRun < RATE_OVER_WINDOWS ? RATE_WINDOW_SLIPPING : RATE_WINDOW_OVER;
            if (verdict == RATE_WINDOW_OVER) {
                overRun = 0;
            }
        }
        int move = depthGovernorWindow(g, *now, verdict, live);
        if (move != DEPTH_MOVE_NONE && n < max) {
            moves[n] = move;
            when[n] = *now;
            n++;
        }
    }
    return n;
}

static void testGovernorLadderTiming(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 20);
    int64_t now = 0;
    int moves[16];
    int64_t when[16];
    // 60 s over budget from the start
    int n = ladder(&g, &now, 30, 1, 1, moves, when, 16);
    // 6 s: cut to 10. 12 s: held. 18 s: cut to 5. 24 s: held. 30 s on:
    // the display, every 6 s
    CHECK(n >= 5);
    CHECK(moves[0] == DEPTH_MOVE_CUT && when[0] == 6 * SEC);
    CHECK(moves[1] == DEPTH_MOVE_HOLDING && when[1] == 12 * SEC);
    CHECK(moves[2] == DEPTH_MOVE_CUT && when[2] == 18 * SEC);
    CHECK(moves[3] == DEPTH_MOVE_HOLDING && when[3] == 24 * SEC);
    CHECK(moves[4] == DEPTH_MOVE_DISPLAY && when[4] == 30 * SEC);
    CHECK(g.target == 5);

    // Then the budget holds. 10 failed last, so 5 is as high as it goes back:
    // said once, 30 s into the held run, and nothing climbs
    n = ladder(&g, &now, 40, 0, 1, moves, when, 16);
    int64_t heldFrom = 60 * SEC;
    CHECK(n == 1);
    CHECK(moves[0] == DEPTH_MOVE_CAPPED && when[0] == heldFrom + 30 * SEC);
    CHECK(g.target == 5 && g.failedTarget == 10);
    n = ladder(&g, &now, 40, 0, 1, moves, when, 16);
    CHECK(n == 0);
    CHECK(g.target == 5);
}

// A cut the runtime asked for, with the throttle let go at once, which leaves
// nothing failed to cap the climb back
static void throttleCut(DepthGovernor* g, int64_t now) {
    CHECK(depthGovernorThrottle(g, now, 1, 1, 1) == DEPTH_MOVE_CUT);
    CHECK(depthGovernorThrottle(g, now, 0, 0, 1) == DEPTH_MOVE_NONE);
}

// Held windows from now until the governor moves, at most limit of them
static int heldUntilMove(DepthGovernor* g, int64_t* now, int limit) {
    for (int i = 0; i < limit; i++) {
        *now += RATE_WINDOW_NS;
        int move = depthGovernorWindow(g, *now, RATE_WINDOW_HELD, 1);
        if (move != DEPTH_MOVE_NONE) {
            return move;
        }
    }
    return DEPTH_MOVE_NONE;
}

static void testGovernorRecoveryNeedsAnUnbrokenRun(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 45);
    int64_t now = 100 * SEC;
    throttleCut(&g, now);
    CHECK(g.target == 22 && g.failedTarget == 0);
    // 28 s held, then one window over: the count starts again
    for (int i = 0; i < 14; i++) {
        now += RATE_WINDOW_NS;
        CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1) == DEPTH_MOVE_NONE);
    }
    now += RATE_WINDOW_NS;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_SLIPPING, 1) == DEPTH_MOVE_NONE);
    for (int i = 0; i < 14; i++) {
        now += RATE_WINDOW_NS;
        CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1) == DEPTH_MOVE_NONE);
    }
    now += RATE_WINDOW_NS;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1) == DEPTH_MOVE_RAISED);
    // Doubled, but capped at the preference
    CHECK(g.target == 44);
    for (int i = 0; i < 15; i++) {
        now += RATE_WINDOW_NS;
        depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1);
    }
    CHECK(g.target == 45);
    // A budget restarted after a rate change or a focus loss breaks the run too
    depthGovernorStart(&g, 20);
    throttleCut(&g, now);
    for (int i = 0; i < 10; i++) {
        now += RATE_WINDOW_NS;
        depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1);
    }
    now += RATE_WINDOW_NS;
    depthGovernorWindow(&g, now, RATE_WINDOW_SETTLING, 1);
    for (int i = 0; i < 14; i++) {
        now += RATE_WINDOW_NS;
        CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1) == DEPTH_MOVE_NONE);
    }
    CHECK(g.target == 10);
}

// The loop the Quest 3 showed: 45 a second fails at 120 Hz, 22 holds, and
// climbing back to 44 failed again every 36 s. The failure is remembered, so
// the climb stops at half of it.
static void testGovernorRemembersTheFailedTarget(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 45);
    int64_t now = 10 * SEC;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.target == 22 && g.failedTarget == 45);
    CHECK(depthGovernorCeiling(&g) == 22);
    // Five minutes of held budget: said once at 30 s, never climbs, so never
    // fails again
    int capped = 0, other = 0;
    int64_t cappedAt = 0;
    for (int i = 0; i < 150; i++) {
        now += RATE_WINDOW_NS;
        int move = depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1);
        if (move == DEPTH_MOVE_CAPPED) {
            capped++;
            cappedAt = now;
        }
        else if (move != DEPTH_MOVE_NONE) {
            other++;
        }
    }
    CHECK(capped == 1 && other == 0);
    CHECK(cappedAt == 10 * SEC + DEPTH_RECOVER_NS);
    CHECK(g.target == 22);

    // A step up that fails is remembered the same way: from a throttle's
    // cut to 22 it climbs to 44, fails there, and stops at 22
    depthGovernorStart(&g, 45);
    now = 10 * SEC;
    throttleCut(&g, now);
    CHECK(heldUntilMove(&g, &now, 20) == DEPTH_MOVE_RAISED);
    CHECK(g.target == 44);
    now += RATE_WINDOW_NS;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.target == 22 && g.failedTarget == 44 && depthGovernorCeiling(&g) == 22);
    CHECK(heldUntilMove(&g, &now, 150) == DEPTH_MOVE_CAPPED);
    CHECK(heldUntilMove(&g, &now, 150) == DEPTH_MOVE_NONE);
    CHECK(g.target == 22);
    // The last failure is the one that counts: a lower one lowers the ceiling
    now += 20 * SEC;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.failedTarget == 22 && depthGovernorCeiling(&g) == 11);
    // A throttle is not a failure
    depthGovernorStart(&g, 20);
    throttleCut(&g, now);
    CHECK(g.failedTarget == 0 && depthGovernorCeiling(&g) == 20);
}

static void testGovernorCeiling(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 20);
    CHECK(depthGovernorCeiling(&g) == 20);
    g.failedTarget = 30;
    CHECK(depthGovernorCeiling(&g) == 15);
    // Never over the preference
    g.failedTarget = 50;
    CHECK(depthGovernorCeiling(&g) == 20);
    // and never under the floor
    g.failedTarget = 6;
    CHECK(depthGovernorCeiling(&g) == 5);
    g.failedTarget = 5;
    CHECK(depthGovernorCeiling(&g) == 5);
}

static void testGovernorSettingChangeForgets(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 45);
    int64_t now = 10 * SEC;
    throttleCut(&g, now);
    heldUntilMove(&g, &now, 20);
    now += RATE_WINDOW_NS;
    depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1);
    CHECK(g.failedTarget == 44 && g.recoverNs == 2 * DEPTH_RECOVER_NS);
    // The same setting again changes nothing
    CHECK(depthGovernorSetCap(&g, 45) == 0);
    CHECK(depthGovernorSetCap(&g, 60) == 0);
    CHECK(g.target == 22 && g.failedTarget == 44);
    // A new one starts there, everything learnt forgotten
    CHECK(depthGovernorSetCap(&g, 20) == 1);
    CHECK(g.cap == 20 && g.target == 20 && g.failedTarget == 0);
    CHECK(g.recoverNs == DEPTH_RECOVER_NS && g.raisedNs == 0 && g.cutNs == 0);
    CHECK(heldUntilMove(&g, &now, 150) == DEPTH_MOVE_NONE);
    CHECK(g.target == 20);
    // but a throttle still in force stays in force
    depthGovernorThrottle(&g, now, 0, 1, 1);
    CHECK(depthGovernorSetCap(&g, 30) == 1);
    CHECK(g.throttled == 1 && g.target == 30);
}

static void testRecoverBackoff(void) {
    CHECK(depthRecoverBackoff(30 * SEC) == 60 * SEC);
    CHECK(depthRecoverBackoff(60 * SEC) == 120 * SEC);
    CHECK(depthRecoverBackoff(120 * SEC) == 240 * SEC);
    CHECK(depthRecoverBackoff(240 * SEC) == 300 * SEC);
    CHECK(depthRecoverBackoff(300 * SEC) == 300 * SEC);
}

// Each step up that fails doubles the wait before the next: 30 s, 60 s, 120 s
static void testGovernorBacksOffAfterFailedSteps(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 45);
    int64_t now = 10 * SEC;
    int64_t expect[] = { 30 * SEC, 60 * SEC, 120 * SEC };
    int targets[] = { 44, 22, 10 };
    for (int i = 0; i < 3; i++) {
        // Room to climb comes from a throttle's cut, held clear of the last
        now += DEPTH_HOLD_NS;
        throttleCut(&g, now);
        CHECK(g.recoverNs == expect[i]);
        int64_t from = now;
        CHECK(heldUntilMove(&g, &now, 200) == DEPTH_MOVE_RAISED);
        CHECK(now - from == expect[i]);
        CHECK(g.target == targets[i]);
        // and the budget fails it
        now += RATE_WINDOW_NS;
        CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    }
    CHECK(g.recoverNs == 240 * SEC);
    CHECK(g.target == 5 && depthGovernorCeiling(&g) == 5);
}

// A step up that holds two minutes puts the wait back to 30 s
static void testGovernorBackoffResetsWhenAStepHolds(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 45);
    int64_t now = 10 * SEC;
    throttleCut(&g, now);
    heldUntilMove(&g, &now, 20);
    now += RATE_WINDOW_NS;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.recoverNs == 60 * SEC && g.target == 22);
    // Down again by a throttle, up after the longer wait, to the ceiling
    now += DEPTH_HOLD_NS;
    throttleCut(&g, now);
    CHECK(heldUntilMove(&g, &now, 100) == DEPTH_MOVE_RAISED);
    int64_t raised = now;
    CHECK(g.target == 22);
    // Held at the ceiling: said when the wait is up, then the step counts as
    // held at two minutes
    CHECK(heldUntilMove(&g, &now, 100) == DEPTH_MOVE_CAPPED);
    CHECK(now - raised == 60 * SEC);
    CHECK(heldUntilMove(&g, &now, 100) == DEPTH_MOVE_RAISE_HELD);
    CHECK(now - raised == DEPTH_RAISE_HELD_NS);
    CHECK(g.recoverNs == DEPTH_RECOVER_NS && g.raisedNs == 0);
    // A cut after that is a fresh failure, not the step's
    now += RATE_WINDOW_NS;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.recoverNs == DEPTH_RECOVER_NS);
    // Nor does a throttle's cut count against a step up
    depthGovernorStart(&g, 45);
    now += DEPTH_HOLD_NS;
    throttleCut(&g, now);
    heldUntilMove(&g, &now, 20);
    now += DEPTH_HOLD_NS;
    throttleCut(&g, now);
    CHECK(g.recoverNs == DEPTH_RECOVER_NS && g.raisedNs == 0);
}

static void testGovernorWithNoModelRunning(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 20);
    // 3D off, or the warp on a test pattern: nothing to cut, the display's turn
    CHECK(depthGovernorWindow(&g, 10 * SEC, RATE_WINDOW_OVER, 0) == DEPTH_MOVE_DISPLAY);
    CHECK(g.target == 20);
    // and nothing climbs while it is not running
    depthGovernorStart(&g, 20);
    depthGovernorWindow(&g, 10 * SEC, RATE_WINDOW_OVER, 1);
    int64_t now = 10 * SEC;
    for (int i = 0; i < 30; i++) {
        now += RATE_WINDOW_NS;
        CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 0) == DEPTH_MOVE_NONE);
    }
    CHECK(g.target == 10);
    // Filling windows are not judged at all
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_FILLING, 1) == DEPTH_MOVE_NONE);
}

static void testGovernorFloorAndCap(void) {
    DepthGovernor g;
    // A preference already at the floor goes straight to the display
    depthGovernorStart(&g, 5);
    CHECK(depthGovernorWindow(&g, 10 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_DISPLAY);
    // 6 halves to 3, held at 5
    depthGovernorStart(&g, 6);
    CHECK(depthGovernorWindow(&g, 10 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.target == 5);
    // 12, the Gen 1 start: 6, then 5
    depthGovernorStart(&g, 12);
    depthGovernorWindow(&g, 10 * SEC, RATE_WINDOW_OVER, 1);
    CHECK(g.target == 6);
    depthGovernorWindow(&g, 20 * SEC, RATE_WINDOW_OVER, 1);
    CHECK(g.target == 5);
    // Out of range preferences come in range
    depthGovernorStart(&g, 99);
    CHECK(g.cap == 45 && g.target == 45);
    depthGovernorStart(&g, 1);
    CHECK(g.cap == 5 && g.target == 5);
}

static void testGovernorOnAThrottle(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 20);
    // The runtime warning of a throttle cuts at once, without a budget miss
    CHECK(depthGovernorThrottle(&g, 10 * SEC, 1, 1, 1) == DEPTH_MOVE_CUT);
    CHECK(g.target == 10);
    // A second domain a moment later is held like any other move in the hold
    CHECK(depthGovernorThrottle(&g, 11 * SEC, 1, 1, 1) == DEPTH_MOVE_HOLDING);
    CHECK(g.target == 10);
    // and so is the budget missing inside it
    CHECK(depthGovernorWindow(&g, 16 * SEC, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_HOLDING);
    // While throttled nothing climbs, however long the budget holds
    int64_t now = 20 * SEC;
    for (int i = 0; i < 30; i++) {
        now += RATE_WINDOW_NS;
        CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1) == DEPTH_MOVE_NONE);
    }
    // Back to normal, the run starts then
    CHECK(depthGovernorThrottle(&g, now, 0, 0, 1) == DEPTH_MOVE_NONE);
    int raised = 0;
    for (int i = 0; i < 15; i++) {
        now += RATE_WINDOW_NS;
        raised += depthGovernorWindow(&g, now, RATE_WINDOW_HELD, 1) == DEPTH_MOVE_RAISED;
    }
    CHECK(raised == 1);
    CHECK(g.target == 20);
    // At the floor a throttle has nothing left to cut and never moves the
    // display; nor does one with no model running
    depthGovernorStart(&g, 5);
    CHECK(depthGovernorThrottle(&g, now, 1, 1, 1) == DEPTH_MOVE_NONE);
    depthGovernorStart(&g, 20);
    CHECK(depthGovernorThrottle(&g, now, 1, 1, 0) == DEPTH_MOVE_NONE);
    CHECK(g.target == 20 && g.throttled);
}

// Native (lane rate-match): the display rate measured from xrWaitFrame's timing
// against the rate SteamVR reports

#define PERIOD_NS(hz) ((int64_t)(1e9 / (hz)))

// Frames at hz, each display time a period on (every skipEvery-th frame a
// refresh missed, 0 for none), fed until the window says something or
// maxFrames pass. Returns the measured rate and the frames it took.
static float feedFrames(RateMeasure* m, int64_t* now, int64_t* displayTime, double hz, int64_t periodNs,
                        int skipEvery, int maxFrames, int* frames) {
    int64_t step = PERIOD_NS(hz);
    for (int i = 1; i <= maxFrames; i++) {
        int refreshes = skipEvery > 0 && i % skipEvery == 0 ? 2 : 1;
        *now += step * refreshes;
        *displayTime += step * refreshes;
        float hzOut = rateMeasureFrame(m, *now, *displayTime, periodNs);
        if (hzOut > 0.0f) {
            *frames = i;
            return hzOut;
        }
    }
    *frames = maxFrames;
    return 0.0f;
}

static void testTimingAgreesWithItself(void) {
    // Period and step agree: that rate, for each of the Frame's
    static const double FRAME[] = { 72.0, 90.0, 120.0, 144.0 };
    for (int i = 0; i < 4; i++) {
        CHECK_NEAR(rateFromTiming(PERIOD_NS(FRAME[i]), PERIOD_NS(FRAME[i])), FRAME[i], 0.05);
        // A loop that misses every other refresh is still on the display's
        // rate: the period's
        CHECK_NEAR(rateFromTiming(PERIOD_NS(FRAME[i]), 2 * PERIOD_NS(FRAME[i])), FRAME[i], 0.05);
        CHECK_NEAR(rateFromTiming(PERIOD_NS(FRAME[i]), 3 * PERIOD_NS(FRAME[i])), FRAME[i], 0.05);
        // Only one of the two known
        CHECK_NEAR(rateFromTiming(PERIOD_NS(FRAME[i]), 0), FRAME[i], 0.05);
        CHECK_NEAR(rateFromTiming(0, PERIOD_NS(FRAME[i])), FRAME[i], 0.05);
    }
    CHECK_NEAR(rateFromTiming(0, 0), 0, 0);
    // The period and the cadence disagree by something that is no whole
    // number of periods: the frames come at the cadence
    CHECK_NEAR(rateFromTiming(PERIOD_NS(90), PERIOD_NS(144)), 144, 0.05);
    CHECK_NEAR(rateFromTiming(PERIOD_NS(144), PERIOD_NS(90)), 90, 0.05);
    CHECK_NEAR(rateFromTiming(PERIOD_NS(120), PERIOD_NS(144)), 144, 0.05);
    CHECK_NEAR(rateFromTiming(PERIOD_NS(144), PERIOD_NS(120)), 120, 0.05);
    CHECK_NEAR(rateFromTiming(PERIOD_NS(72), PERIOD_NS(144)), 144, 0.05);
    CHECK_NEAR(rateFromTiming(PERIOD_NS(90), PERIOD_NS(72)), 72, 0.05);
    // 72 against 144 is a whole multiple: a 144 Hz display the loop keeps
    // missing every other refresh of
    CHECK_NEAR(rateFromTiming(PERIOD_NS(144), PERIOD_NS(72)), 144, 0.05);
}

static void testMeasureTheStaleStart(void) {
    // 2026-11-14 02:33: SteamVR reported and offered 90 Hz, xrWaitFrame gave a
    // 6.94 ms period and the loop ran at 144
    RateMeasure m;
    rateMeasureStart(&m);
    int64_t now = 5000000000LL, display = 7000000000LL;
    int frames = 0;
    float hz = feedFrames(&m, &now, &display, 144.0, PERIOD_NS(144), 0, 1000, &frames);
    CHECK_NEAR(hz, 144, 0.1);
    // 1.5 s of frames, the first one only starting the window
    CHECK(frames >= 216 && frames <= 218);
    CHECK(m.count == frames - 1);
    CHECK(m.medianPeriodNs == PERIOD_NS(144) && m.medianStepNs == PERIOD_NS(144));
    CHECK(rateVerdict(90.0f, hz, 0) == RATE_VERDICT_ADOPT);
    CHECK_NEAR(rateTrue(90.0f, hz), 144, 0.1);
    // Judged once: the window takes nothing more until it is started again
    CHECK_NEAR(feedFrames(&m, &now, &display, 144.0, PERIOD_NS(144), 0, 1000, &frames), 0, 0);
    // The same with the runtime's period stale too: the cadence
    rateMeasureStart(&m);
    CHECK_NEAR(feedFrames(&m, &now, &display, 144.0, PERIOD_NS(90), 0, 1000, &frames), 144, 0.1);
}

static void testMeasureThroughMissedRefreshes(void) {
    RateMeasure m;
    // A loop missing one refresh in four is still on a 144 Hz display
    rateMeasureStart(&m);
    int64_t now = 1, display = 1000;
    int frames = 0;
    CHECK_NEAR(feedFrames(&m, &now, &display, 144.0, PERIOD_NS(144), 4, 1000, &frames), 144, 0.1);
    // And one missing every other refresh: the period says the display's rate
    rateMeasureStart(&m);
    CHECK_NEAR(feedFrames(&m, &now, &display, 144.0, PERIOD_NS(144), 1, 1000, &frames), 144, 0.1);
    // A display time that does not move tells nothing and is not counted
    rateMeasureStart(&m);
    CHECK_NEAR(rateMeasureFrame(&m, now, display, PERIOD_NS(90)), 0, 0);
    for (int i = 0; i < 100; i++) {
        now += PERIOD_NS(90);
        CHECK_NEAR(rateMeasureFrame(&m, now, display, PERIOD_NS(90)), 0, 0);
    }
    CHECK(m.count == 0);
    // Nothing to go on: no period or no display time
    CHECK_NEAR(rateMeasureFrame(&m, now, display, 0), 0, 0);
    CHECK_NEAR(rateMeasureFrame(&m, now, 0, PERIOD_NS(90)), 0, 0);
}

static void testMeasureNeedsEnoughFrames(void) {
    // A slow loop, 30 frames a second, waits for RATE_MEASURE_MIN_FRAMES past
    // the 1.5 s, and the period still says 90
    RateMeasure m;
    rateMeasureStart(&m);
    int64_t now = 1, display = 1;
    int frames = 0;
    float hz = feedFrames(&m, &now, &display, 30.0, PERIOD_NS(90), 0, 1000, &frames);
    CHECK(frames == RATE_MEASURE_MIN_FRAMES + 1);
    CHECK_NEAR(hz, 90, 0.1);
    // A window that fills up is judged at once
    rateMeasureStart(&m);
    int64_t t = 1;
    float out = 0.0f;
    int n = 0;
    while (out <= 0.0f && n < 2000) {
        display += PERIOD_NS(144);
        out = rateMeasureFrame(&m, t, display, PERIOD_NS(144)); // the clock stands still
        n++;
    }
    CHECK(n == RATE_MEASURE_MAX + 1);
    CHECK_NEAR(out, 144, 0.1);
}

static void testVerdictMatchOrSetRate(void) {
    // Higher than reported past the tolerance: the measured rate is taken (Match
    // headset or a set rate alike), a rate forced by the debug knob is only said
    CHECK(rateVerdict(90.0f, 144.0f, 0) == RATE_VERDICT_ADOPT);
    CHECK(rateVerdict(90.0f, 144.0f, 1) == RATE_VERDICT_LOG_ONLY);
    // Lower: SteamVR's half rate for late frames, never taken, forced or not
    // (headset check 2026-11-14 14:16:56: 72 measured at 144 in Home Theater)
    CHECK(rateVerdict(144.0f, 90.0f, 0) == RATE_VERDICT_SLOWER);
    CHECK(rateVerdict(144.0f, 72.0f, 0) == RATE_VERDICT_SLOWER);
    CHECK(rateVerdict(144.0f, 120.0f, 1) == RATE_VERDICT_SLOWER);
    CHECK_NEAR(rateTrue(144.0f, 72.0f), 144, 0);
    // Within it: the reported rate stands, forced or not
    CHECK(rateVerdict(144.0f, 144.09f, 0) == RATE_VERDICT_AGREES);
    CHECK(rateVerdict(144.0f, 143.6f, 0) == RATE_VERDICT_AGREES);
    CHECK(rateVerdict(119.88f, 120.0f, 0) == RATE_VERDICT_AGREES);
    CHECK(rateVerdict(90.0f, 90.0f + RATE_MEASURE_TOLERANCE_HZ - 0.1f, 0) == RATE_VERDICT_AGREES);
    CHECK(rateVerdict(90.0f, 90.0f + RATE_MEASURE_TOLERANCE_HZ + 0.1f, 0) == RATE_VERDICT_ADOPT);
    CHECK(rateVerdict(90.0f, 90.0f - RATE_MEASURE_TOLERANCE_HZ - 0.1f, 1) == RATE_VERDICT_SLOWER);
    // Nothing reported (no extension) or nothing measured: nothing to overrule
    CHECK(rateVerdict(0.0f, 144.0f, 0) == RATE_VERDICT_AGREES);
    CHECK(rateVerdict(90.0f, 0.0f, 0) == RATE_VERDICT_AGREES);
    CHECK(rateVerdict(NAN, 144.0f, 0) == RATE_VERDICT_AGREES);
    // Every pair of the Frame's rates is far apart enough to tell
    static const float FRAME[] = { 72.0f, 90.0f, 120.0f, 144.0f };
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            CHECK(rateVerdict(FRAME[i], FRAME[j], 0) == (i == j ? RATE_VERDICT_AGREES
                                                         : j > i  ? RATE_VERDICT_ADOPT : RATE_VERDICT_SLOWER));
            CHECK(rateVerdict(FRAME[i], FRAME[j], 1) == (i == j ? RATE_VERDICT_AGREES
                                                         : j > i  ? RATE_VERDICT_LOG_ONLY : RATE_VERDICT_SLOWER));
            CHECK_NEAR(rateTrue(FRAME[i], FRAME[j]), j > i ? FRAME[j] : FRAME[i], 0);
        }
    }
    // The reported rate's own value where they agree, the measured one only
    // without it
    CHECK_NEAR(rateTrue(119.88f, 120.1f), 119.88f, 1e-4);
    CHECK_NEAR(rateTrue(0.0f, 144.1f), 144.1f, 1e-4);
    CHECK_NEAR(rateTrue(90.0f, 0.0f), 90, 0);
    CHECK_NEAR(rateTrue(0.0f, 0.0f), 0, 0);
}

static void testTakenRateHolds(void) {
    // Retest 2026-11-15 03:18-03:19: SteamVR reported a stale 90 with the display on 144; 144
    // was measured and taken, then 3D's late frames paced the loop at 72. The 144 holds.
    int v = -1;
    float taken = rateTaken(90.0f, 0.0f, 144.0f, 0, &v);
    CHECK(v == RATE_VERDICT_ADOPT);
    CHECK_NEAR(taken, 144, 0);
    taken = rateTaken(90.0f, taken, 72.0f, 0, &v);
    CHECK(v == RATE_VERDICT_SLOWER);
    CHECK_NEAR(taken, 144, 0);
    // back to full rate: agrees with what was taken, which stays
    taken = rateTaken(90.0f, taken, 144.0f, 0, &v);
    CHECK(v == RATE_VERDICT_AGREES);
    CHECK_NEAR(taken, 144, 0);
    // the stale 90 measured again (frames late at 90 of 144's pace): still slower, still 144
    CHECK_NEAR(rateTaken(90.0f, 144.0f, 90.0f, 0, &v), 144, 0);
    CHECK(v == RATE_VERDICT_SLOWER);
    // nothing taken: SteamVR's word stands against a slower window, a higher one is taken
    CHECK_NEAR(rateTaken(144.0f, 0.0f, 72.0f, 0, &v), 0, 0);
    CHECK(v == RATE_VERDICT_SLOWER);
    CHECK_NEAR(rateTaken(144.0f, 0.0f, 144.0f, 0, &v), 0, 0);
    CHECK(v == RATE_VERDICT_AGREES);
    // forced by the debug knob: only said, nothing taken
    CHECK_NEAR(rateTaken(90.0f, 0.0f, 144.0f, 1, &v), 0, 0);
    CHECK(v == RATE_VERDICT_LOG_ONLY);
    // a NULL verdict is fine
    CHECK_NEAR(rateTaken(90.0f, 0.0f, 120.0f, 0, NULL), 120, 0);
}

static void testStaleReport(void) {
    // Headset check 2026-12-24 09:39: from Flat to VR the display went to the 144 set for the app, SteamVR still
    // reported 90 and paced the late frames at 72. 72 is no part of 90.
    CHECK(rateReportStale(90.0f, 72.0f));
    CHECK(rateReportStale(90.0f, 60.0f));
    CHECK(rateReportStale(120.0f, 72.0f));
    // halves and thirds of the reported rate are its own late frames
    CHECK(!rateReportStale(90.0f, 45.0f));
    CHECK(!rateReportStale(90.0f, 30.0f));
    CHECK(!rateReportStale(144.0f, 72.0f));
    CHECK(!rateReportStale(144.0f, 48.0f));
    CHECK(!rateReportStale(120.0f, 59.9f));
    // as reported, faster (taken by itself), or nothing to go on
    CHECK(!rateReportStale(90.0f, 90.0f));
    CHECK(!rateReportStale(90.0f, 144.0f));
    CHECK(!rateReportStale(0.0f, 72.0f));
    CHECK(!rateReportStale(90.0f, 0.0f));
    // the launch: the rate set for the app where the pace is a part of it
    CHECK(rateSetHolds(90.0f, 72.0f, 144) == 144);
    CHECK(rateSetHolds(90.0f, 60.0f, 120) == 120);
    CHECK(rateSetHolds(90.0f, 72.0f, 120) == 0);
    CHECK(rateSetHolds(90.0f, 72.0f, 72) == 0);
    CHECK(rateSetHolds(90.0f, 45.0f, 144) == 0);
    CHECK(rateSetHolds(144.0f, 72.0f, 144) == 0);
    CHECK(rateSetHolds(90.0f, 72.0f, 0) == 0);
}

static void testSwitchUnderAStaleReport(void) {
    // The same check, window by window: 72, then 144, then 3D's 72 again. The stream, 90 from the window, is left
    // alone, started again at 144 once, and left alone.
    static const float MEASURED[] = { 72.0f, 144.0f, 72.0f };
    static const int WANT[] = { 0, 144, 0 };
    MlxrVrRate sw = { 0 };
    int stream = 90, why = 0;
    float taken = 0.0f;
    mlxr_vrrate_arm(&sw);
    for (int i = 0; i < 3; i++) {
        taken = rateTaken(90.0f, taken, MEASURED[i], 0, NULL);
        int hz = (int)(rateSteady(90.0f, taken, MEASURED[i]) + 0.5f);
        CHECK(hz == (i == 0 ? 0 : 144));
        int want = mlxr_vrrate_step(&sw, 1, 0, -1, 0, 144, stream, hz, &why);
        CHECK(want == WANT[i]);
        CHECK(i != 0 || why == MLXR_VRRATE_MEASURING);
        if (want > 0) stream = want;
        CHECK(i == 0 || mlxr_fps_rematch(0, 144, stream, hz) == 0);   // no notice either
    }
    // A report that holds, its frames late: still settled at once
    CHECK_NEAR(rateSteady(144.0f, 0.0f, 72.0f), 144, 0);
    CHECK_NEAR(rateSteady(90.0f, 0.0f, 90.0f), 90, 0);
}

static void testMeasureAMidSessionChange(void) {
    // The display measured at 90 as reported; SteamVR then moves it to 144
    // and says so, and the next window finds 144: they agree again, and the
    // true rate is 144 for the stream to follow
    RateMeasure m;
    rateMeasureStart(&m);
    int64_t now = 1, display = 1;
    int frames = 0;
    float hz = feedFrames(&m, &now, &display, 90.0, PERIOD_NS(90), 0, 1000, &frames);
    CHECK_NEAR(hz, 90, 0.1);
    CHECK(rateVerdict(90.0f, hz, 0) == RATE_VERDICT_AGREES);
    // The change event starts a new window
    rateMeasureStart(&m);
    hz = feedFrames(&m, &now, &display, 144.0, PERIOD_NS(144), 0, 1000, &frames);
    CHECK_NEAR(hz, 144, 0.1);
    CHECK(rateVerdict(144.0f, hz, 0) == RATE_VERDICT_AGREES);
    CHECK_NEAR(rateTrue(144.0f, hz), 144, 0);
    // Reported 144 but paced slower: SteamVR pacing late frames at a fraction
    // of the display, which stays on 144 (1.3.3 final: a slower pace is never
    // taken as the display's rate)
    rateMeasureStart(&m);
    hz = feedFrames(&m, &now, &display, 90.0, PERIOD_NS(90), 0, 1000, &frames);
    CHECK(rateVerdict(144.0f, hz, 0) == RATE_VERDICT_SLOWER);
    CHECK_NEAR(rateTrue(144.0f, hz), 144, 0);
    // A window broken off by a loss of focus starts over: the frames before
    // it are not counted
    rateMeasureStart(&m);
    feedFrames(&m, &now, &display, 144.0, PERIOD_NS(144), 0, 100, &frames);
    CHECK(m.count == 99 && !m.done);
    rateMeasureStart(&m);
    CHECK(m.count == 0 && m.startNs == 0 && !m.done);
}

static void testMeasureNoticesASilentMove(void) {
    // Measured at 90; the display then moves to 144 with no event: the
    // period is off the measured one for RATE_MEASURE_DRIFT_FRAMES frames and
    // the window is started again
    RateMeasure m;
    rateMeasureStart(&m);
    CHECK(!rateMeasureDrifted(&m, PERIOD_NS(144))); // nothing measured yet
    int64_t now = 1, display = 1;
    int frames = 0;
    CHECK_NEAR(feedFrames(&m, &now, &display, 90.0, PERIOD_NS(90), 0, 1000, &frames), 90, 0.1);
    for (int i = 0; i < 1000; i++) {
        CHECK(!rateMeasureDrifted(&m, PERIOD_NS(90)));
    }
    // A blip of a few frames is not a move
    for (int i = 0; i < RATE_MEASURE_DRIFT_FRAMES - 1; i++) {
        CHECK(!rateMeasureDrifted(&m, PERIOD_NS(144)));
    }
    CHECK(!rateMeasureDrifted(&m, PERIOD_NS(90)));
    int moved = 0, at = 0;
    for (int i = 1; i <= 100 && !moved; i++) {
        moved = rateMeasureDrifted(&m, PERIOD_NS(144));
        at = i;
    }
    CHECK(moved && at == RATE_MEASURE_DRIFT_FRAMES);
    rateMeasureStart(&m);
    CHECK_NEAR(feedFrames(&m, &now, &display, 144.0, PERIOD_NS(144), 0, 1000, &frames), 144, 0.1);
    CHECK(rateVerdict(90.0f, 144.0f, 0) == RATE_VERDICT_ADOPT);
    // Jitter well inside the slack is the same rate
    for (int i = 0; i < 100; i++) {
        CHECK(!rateMeasureDrifted(&m, PERIOD_NS(144) + (i % 2 ? 50000 : -50000)));
    }
}

static void testGovernorResetForgetsFailure(void) {
    DepthGovernor g;
    depthGovernorStart(&g, 20);
    int64_t now = 10 * SEC;
    CHECK(depthGovernorReset(&g) == 0);
    // Heavy room cuts 20 -> 10 -> 5, locking ceiling at 5
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    now += DEPTH_HOLD_NS;
    CHECK(depthGovernorWindow(&g, now, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(g.target == 5 && g.failedTarget == 10 && depthGovernorCeiling(&g) == 5);
    // Switching to a lighter room or refresh rate restores full cap and clears failure
    CHECK(depthGovernorReset(&g) == 1);
    CHECK(g.target == 20 && g.failedTarget == 0 && depthGovernorCeiling(&g) == 20);
    CHECK(g.recoverNs == DEPTH_RECOVER_NS && g.cutNs == 0);
    CHECK(depthGovernorReset(&g) == 0);
    // While runtime-throttled, reset clears failedTarget/backoff without raising target
    depthGovernorThrottle(&g, now, 1, 1, 1);
    CHECK(g.target == 10 && g.throttled == 1);
    g.failedTarget = 20;
    g.recoverNs = 2 * DEPTH_RECOVER_NS;
    CHECK(depthGovernorReset(&g) == 1);
    CHECK(g.throttled == 1 && g.target == 10 && g.failedTarget == 0 && g.recoverNs == DEPTH_RECOVER_NS);
}

static void testRoomQuality(void) {
    int pressure = 0;
    QualityWait wait = { 0 };
    CHECK(!qualityWindow(0, RATE_WINDOW_SLIPPING, &pressure, &wait));
    CHECK(!qualityWindow(0, RATE_WINDOW_HELD, &pressure, &wait));
    CHECK(!qualityWindow(0, RATE_WINDOW_OVER, &pressure, &wait));
    CHECK(qualityWindow(0, RATE_WINDOW_SLIPPING, &pressure, &wait));
    for (int i = 0; i < 3; i++) CHECK(qualityWindow(1, RATE_WINDOW_HELD, &pressure, &wait));
    CHECK(!qualityWindow(1, RATE_WINDOW_HELD, &pressure, &wait));
}

// Windows a reduced room takes to go back to full
static int windowsToFull(int* pressure, QualityWait* wait) {
    int n = 1;
    while (n < 1000 && qualityWindow(1, RATE_WINDOW_HELD, pressure, wait)) n++;
    return n;
}

// Full misses the frame time and three quarters makes it: each return to full that fails makes the next wait longer
static void testRoomQualityBacksOff(void) {
    int pressure = 0;
    QualityWait wait = { 0 };
    static const int GAPS[8] = { 4, 8, 16, 32, 64, 128, 150, 150 };
    for (int i = 0; i < 8; i++) {
        CHECK(!qualityWindow(0, RATE_WINDOW_SLIPPING, &pressure, &wait));
        CHECK(qualityWindow(0, RATE_WINDOW_SLIPPING, &pressure, &wait));
        CHECK(windowsToFull(&pressure, &wait) == GAPS[i]);
    }
    // Slipping after half a minute at full is another load: the wait neither grows nor goes
    for (int i = 0; i < QUALITY_FAILED_WINDOWS; i++) CHECK(!qualityWindow(0, RATE_WINDOW_HELD, &pressure, &wait));
    qualityWindow(0, RATE_WINDOW_OVER, &pressure, &wait);
    CHECK(qualityWindow(0, RATE_WINDOW_OVER, &pressure, &wait));
    CHECK(wait.held == QUALITY_HELD_MAX);
    CHECK(windowsToFull(&pressure, &wait) == QUALITY_HELD_MAX);
    // Full for two minutes: back to four
    for (int i = 0; i < QUALITY_STOOD_WINDOWS; i++) CHECK(!qualityWindow(0, RATE_WINDOW_HELD, &pressure, &wait));
    qualityWindow(0, RATE_WINDOW_SLIPPING, &pressure, &wait);
    CHECK(qualityWindow(0, RATE_WINDOW_SLIPPING, &pressure, &wait));
    CHECK(windowsToFull(&pressure, &wait) == QUALITY_HELD_WINDOWS);
    // Ten minutes of that load: full for its two windows at a time, a handful of times
    int reduced = 0, switches = 0;
    pressure = 0;
    wait = (QualityWait){ 0 };
    for (int i = 0; i < 300; i++) {
        int next = qualityWindow(reduced, reduced ? RATE_WINDOW_HELD : RATE_WINDOW_SLIPPING, &pressure, &wait);
        switches += next != reduced;
        reduced = next;
    }
    CHECK(reduced == 1 && switches == 13);
}

int main(void) {
    testRoomQuality();
    testRoomQualityBacksOff();
    testSteamFrameRates();
    testStreamGetsItsOwnRate();
    testNoMatchTakesTheNearestAbove();
    testAWholeMultipleBeforeTheNearestAbove();
    testFasterThanAnythingTakesTheHighest();
    testNothingToAskFor();
    testOffered();
    testStepDownStopsAtTheFloor();
    testWarpOffIsTheStreamRate();
    testWarpOnStartsAtTheStreamRate();
    testWarpOverBudgetStepsDownOne();
    testWarpNeverClimbsBackPastTheHeldRate();
    testTheMultipleUnlessASteppedDownRateIsHeld();
    testFloorHolds();
    testBudgetSettlesThenHolds();
    testBudgetNeedsWindowsInARow();
    testBudgetTakesTheSlowerSide();
    testBudgetIgnoresAFewWarps();
    testBudgetAddsTheRoom();
    testBudgetCountsMissedRefreshes();
    testMissedAtHalfRate();
    testHalfRateIsTheRoomsAlone();
    testBudgetCountsABusyGpuByItsPace();
    testBudgetWithNothingMeasured();
    testTheFirstRateIsNoNews();
    testGateHoldsTheRateWhateverTheFrameRate();
    testGateThroughARefreshGrid();
    testGateAfterAStallDoesNotBurst();
    testGateFollowsATargetChange();
    testGateCountsFromAForcedCapture();
    testDepthRateClamp();
    testGovernorCutsBeforeTheDisplay();
    testGovernorLadderTiming();
    testGovernorRecoveryNeedsAnUnbrokenRun();
    testGovernorRemembersTheFailedTarget();
    testGovernorCeiling();
    testGovernorSettingChangeForgets();
    testGovernorResetForgetsFailure();
    testRecoverBackoff();
    testGovernorBacksOffAfterFailedSteps();
    testGovernorBackoffResetsWhenAStepHolds();
    testGovernorWithNoModelRunning();
    testGovernorFloorAndCap();
    testGovernorOnAThrottle();
    testTimingAgreesWithItself();
    testMeasureTheStaleStart();
    testMeasureThroughMissedRefreshes();
    testMeasureNeedsEnoughFrames();
    testVerdictMatchOrSetRate();
    testTakenRateHolds();
    testStaleReport();
    testSwitchUnderAStaleReport();
    testMeasureAMidSessionChange();
    testMeasureNoticesASilentMove();
    return checksDone("xr_rate");
}
