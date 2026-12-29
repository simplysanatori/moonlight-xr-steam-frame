// The display refresh rate the session asks the runtime for. Matched to the
// stream at the start, stepped down while the 3D warp runs if the frame loop's
// own frame time does not fit the period, and asked for once more if the
// runtime moves the display off it. Before any step down the depth model's
// rate is cut, since the model is most of a 3D frame's cost and a slower
// depth map is far less visible than judder. Which rate is xr_rate.c's
// business; this is the OpenXR side of it and the bookkeeping on the frame
// loop. And the CPU and GPU levels the session asks for, the other half of
// what the runtime is asked to do for the stream.
//
// Moonlight XR Native: ported from Moonlight XR's xr-renderer/xr_display.c
// (Gilleece, GPLv3), logic unchanged; the JNI getters are C functions or
// dropped (the depth gate returns with the depth model in M6). SteamVR on the
// Frame offers one rate and picks it, so the requests mostly confirm it.
#include "xr_renderer.h"
#include "xr_native.h"

// A rate as the log shows it: whole when it is whole, else to two places
static const char* hzText(float hz, char* buf, size_t size) {
    if (fabsf(hz - roundf(hz)) < 0.01f) {
        snprintf(buf, size, "%.0f", hz);
    }
    else {
        snprintf(buf, size, "%.2f", hz);
    }
    return buf;
}

// The display rate the runtime last reported, whole Hz, for the thread that
// asks the host to start the stream (it caps the fps it requests with it).
// 0 until the runtime has said.
static _Atomic int g_reportedHz;

int xrReportedDisplayHz(void) {
    return atomic_load(&g_reportedHz);
}

static void reportDisplayHz(float hz) {
    atomic_store(&g_reportedHz, hz > 0.0f ? (int)(hz + 0.5f) : 0);
}

// Native (lane rate-match): the rate the display is really on once a window of
// focused frames has measured it, whole Hz (0 while it is being measured), and
// whether g_reportedHz is that measured rate rather than the runtime's word
static _Atomic int g_steadyHz;
static _Atomic int g_reportedMeasured;
// The rate of xrWaitFrame's last predictedDisplayPeriod, whole Hz, 0 before the first frame
static _Atomic int g_pacedHz;

int xrPacedDisplayHz(void) {
    return atomic_load(&g_pacedHz);
}

int xrSteadyDisplayHz(void) {
    return atomic_load(&g_steadyHz);
}

int xrDisplayHzMeasured(void) {
    return atomic_load(&g_reportedMeasured);
}

// A new measuring window: the rate is not known to be steady until it is done
static void measureAgain(XrCtx* ctx) {
    rateMeasureStart(&ctx->rateMeasure);
    atomic_store(&g_steadyHz, 0);
}

static int sameRate(float a, float b) {
    return fabsf(a - b) <= RATE_TOLERANCE;
}

static int warpRunning(XrCtx* ctx) {
    return ctx->stereoMode != DEPTH_MODE_OFF && ctx->stereoLive;
}

void probeDisplayExtensions(XrCtx* ctx) {
    // Only declared under XR_EXTENSION_PROTOTYPES, so they come through the
    // loader like the hand tracking ones do
    if (ctx->refreshRateSupported) {
        xrGetInstanceProcAddr(ctx->instance, "xrEnumerateDisplayRefreshRatesFB",
                              (PFN_xrVoidFunction*)&ctx->pfnEnumerateDisplayRefreshRates);
        xrGetInstanceProcAddr(ctx->instance, "xrGetDisplayRefreshRateFB",
                              (PFN_xrVoidFunction*)&ctx->pfnGetDisplayRefreshRate);
        xrGetInstanceProcAddr(ctx->instance, "xrRequestDisplayRefreshRateFB",
                              (PFN_xrVoidFunction*)&ctx->pfnRequestDisplayRefreshRate);
        if (ctx->pfnEnumerateDisplayRefreshRates == NULL
                || ctx->pfnGetDisplayRefreshRate == NULL
                || ctx->pfnRequestDisplayRefreshRate == NULL) {
            LOGW("display refresh rate offered but its entry points are missing");
            ctx->refreshRateSupported = 0;
        }
    }
    LOGEV("display refresh rate control %s", ctx->refreshRateSupported
          ? "available (XR_FB_display_refresh_rate)"
          : "not offered by this runtime, the display stays on the runtime's rate");

    if (ctx->perfSettingsSupported) {
        xrGetInstanceProcAddr(ctx->instance, "xrPerfSettingsSetPerformanceLevelEXT",
                              (PFN_xrVoidFunction*)&ctx->pfnPerfSettingsSetPerformanceLevel);
        if (ctx->pfnPerfSettingsSetPerformanceLevel == NULL) {
            LOGW("performance settings offered but the entry point is missing");
            ctx->perfSettingsSupported = 0;
        }
    }
    LOGEV("performance levels %s", ctx->perfSettingsSupported
          ? "available (XR_EXT_performance_settings)"
          : "not offered by this runtime, the clocks are the runtime's to choose");
}

// What the display offers and what it is on. Session scoped, so it cannot be
// asked any earlier than this.
void startDisplay(XrCtx* ctx) {
    if (!ctx->refreshRateSupported) {
        return;
    }

    uint32_t count = 0;
    if (!checkXr(ctx->pfnEnumerateDisplayRefreshRates(ctx->session, 0, &count, NULL),
                 "count display refresh rates") || count == 0) {
        ctx->refreshRateSupported = 0;
        return;
    }
    float* rates = calloc(count, sizeof(float));
    if (rates == NULL) {
        ctx->refreshRateSupported = 0;
        return;
    }
    char line[160];
    int used = 0;
    line[0] = '\0';
    if (checkXr(ctx->pfnEnumerateDisplayRefreshRates(ctx->session, count, &count, rates),
                "enumerate display refresh rates")) {
        for (uint32_t i = 0; i < count && ctx->displayRateCount < RATE_MAX; i++) {
            if (rates[i] <= 0.0f) {
                continue;
            }
            ctx->displayRates[ctx->displayRateCount++] = rates[i];
            char hz[16];
            if (used < (int)sizeof(line) - 1) {
                used += snprintf(line + used, sizeof(line) - used, "%s%s",
                                 used > 0 ? " " : "", hzText(rates[i], hz, sizeof(hz)));
            }
        }
    }
    free(rates);
    if (ctx->displayRateCount == 0) {
        ctx->refreshRateSupported = 0;
        LOGEV("display refresh rate control offers no rates, left to the runtime");
        return;
    }

    float current = 0.0f;
    if (checkXr(ctx->pfnGetDisplayRefreshRate(ctx->session, &current), "get display refresh rate")) {
        ctx->displayRate = current;
        reportDisplayHz(current);
    }
    char now[16];
    LOGEV("display rates offered: %s Hz, display on %s Hz, stream %d fps", line,
          hzText(current, now, sizeof(now)), ctx->streamFps);
    // Native (lane refresh): SteamVR offers the one rate its per-app setting gives this app
    // (preferredRefreshRate: 72, 90, 120 or 144 on the Frame), so asking cannot move it
    if (ctx->displayRateCount == 1) {
        LOGEV("display rate: the runtime offers only %s Hz; the headset's rate is set in SteamVR's "
              "per-app settings (the flat Settings page sets it when a rate is picked there), and "
              "the stream rate follows it", line);
    }
}

// Sends one request. The runtime takes a second or two to move, and says so
// with an event, so this only notes when it went.
static int askRate(XrCtx* ctx, float hz) {
    XrResult res = ctx->pfnRequestDisplayRefreshRate(ctx->session, hz);
    if (XR_FAILED(res)) {
        char text[16];
        LOGW("display rate %s Hz refused: %d", hzText(hz, text, sizeof(text)), res);
        return 0;
    }
    ctx->rateAsked = hz;
    ctx->rateAskedNs = nowNs();
    ctx->rateConfirmed = sameRate(ctx->displayRate, hz);
    rateBudgetStart(&ctx->rateBudget, ctx->rateAskedNs, RATE_SETTLE_WINDOWS);
    return 1;
}

// Works out the rate for how things stand now, and asks for it unless the
// display is already there. why is what changed, for the log.
static void applyRate(XrCtx* ctx, const char* why) {
    ctx->rateWarpOn = warpRunning(ctx);
    if (!ctx->refreshRateSupported || ctx->session == XR_NULL_HANDLE) {
        return;
    }

    char hz[16], fromHz[16], extra[64];
    float want;
    extra[0] = '\0';
    if (ctx->refreshKnob > 0) {
        want = rateOffered((float)ctx->refreshKnob, ctx->displayRates, ctx->displayRateCount);
        if (want <= 0.0f) {
            // Not a rate this display has, so the nearest above it
            want = rateForStream((float)ctx->refreshKnob, ctx->displayRates,
                                 ctx->displayRateCount, 0);
            snprintf(extra, sizeof(extra), ", %d Hz is not offered", ctx->refreshKnob);
        }
    }
    else {
        want = rateChoose((float)ctx->streamFps, ctx->displayRates, ctx->displayRateCount,
                          ctx->rateWarpOn, ctx->warpRateHeld, 0.0f);
        float times = ctx->streamFps > 0 ? roundf(want / (float)ctx->streamFps) : 0.0f;
        if (ctx->rateWarpOn && ctx->warpRateHeld > 0.0f && sameRate(want, ctx->warpRateHeld)) {
            snprintf(extra, sizeof(extra), ", held there while the 3D is on");
        }
        else if (times >= 2.0f && sameRate(want, times * (float)ctx->streamFps)) {
            snprintf(extra, sizeof(extra), ", each frame shown %.0f times", times);
        }
    }
    if (want <= 0.0f) {
        if (ctx->rateAsked <= 0.0f) {
            // Native (lane refresh): "Match headset" gives no rate, the stream follows the display
            LOGEV("display rate left to the runtime, no stream frame rate (%d): the stream follows "
                  "the display", ctx->streamFps);
        }
        return;
    }
    // Already there, or on its way there
    if (sameRate(want, ctx->rateAsked)
            && (sameRate(want, ctx->displayRate) || !ctx->rateConfirmed)) {
        return;
    }
    if (askRate(ctx, want)) {
        if (ctx->refreshKnob > 0) {
            LOGEV("display rate: asking for %s Hz, forced by %s%s (%s), display on %s Hz",
                  hzText(want, hz, sizeof(hz)), PROP_REFRESH, extra, why,
                  hzText(ctx->displayRate, fromHz, sizeof(fromHz)));
        }
        else {
            LOGEV("display rate: asking for %s Hz for a %d fps stream%s (%s), display on %s Hz",
                  hzText(want, hz, sizeof(hz)), ctx->streamFps, extra, why,
                  hzText(ctx->displayRate, fromHz, sizeof(fromHz)));
        }
    }
}

void displaySessionBegun(XrCtx* ctx) {
    rateBudgetStart(&ctx->rateBudget, nowNs(), RATE_SETTLE_WINDOWS);
    measureAgain(ctx);
    ctx->displayRateMeasured = 0.0f;
    atomic_store(&g_reportedMeasured, 0);
    ctx->rateMeasureSaid = 0.0f;
    ctx->rateVerdictSaid = -1;
    applyRate(ctx, "session start");
    // Native (lane refresh): a stream rate the runtime does not offer. The launch caps the stream
    // at the display's rate (app/main.c), so a 120 or 144 fps choice only streams at that rate
    // once SteamVR runs the app at it.
    if (ctx->refreshRateSupported && ctx->streamFps > 0 && ctx->refreshKnob <= 0
            && ctx->displayRate > 0.0f
            && rateOffered((float)ctx->streamFps, ctx->displayRates, ctx->displayRateCount) <= 0.0f) {
        char hz[16];
        hzText(ctx->displayRate, hz, sizeof(hz));
        if ((float)ctx->streamFps > ctx->displayRate + RATE_TOLERANCE) {
            LOGEV("display rate: %d Hz is not offered, the display stays on %s Hz and the stream "
                  "is capped there; set %d Hz in SteamVR's per-app video settings for this app "
                  "(or pick it in the flat Settings page), then start the app again",
                  ctx->streamFps, hz, ctx->streamFps);
        }
        else {
            LOGEV("display rate: %d Hz is not offered, a %d fps stream is shown on the %s Hz "
                  "display", ctx->streamFps, ctx->streamFps, hz);
        }
    }
}

void displayFocused(XrCtx* ctx) {
    rateBudgetStart(&ctx->rateBudget, nowNs(), RATE_SETTLE_WINDOWS);
    // Native (lane rate-match): measured again from focus, which is when the
    // display is the app's. What the last window found stands meanwhile.
    rateMeasureStart(&ctx->rateMeasure);
    if (!ctx->refreshRateSupported || ctx->rateAsked <= 0.0f) {
        return;
    }
    // A rate asked for while the session was not focused can be dropped on
    // the way back in. One still on its way is left to land.
    float current = 0.0f;
    if (XR_SUCCEEDED(ctx->pfnGetDisplayRefreshRate(ctx->session, &current)) && current > 0.0f) {
        ctx->displayRate = current;
        reportDisplayHz(current);
    }
    if (!sameRate(ctx->displayRate, ctx->rateAsked) && ctx->rateConfirmed) {
        char hz[16], now[16];
        LOGEV("display on %s Hz on focus, asking for %s Hz again",
              hzText(ctx->displayRate, now, sizeof(now)), hzText(ctx->rateAsked, hz, sizeof(hz)));
        ctx->rateMovedNs = 0;
        askRate(ctx, ctx->rateAsked);
    }
}

void displayRateChanged(XrCtx* ctx, float from, float to) {
    char fromHz[16], toHz[16], asked[16];
    LOGEV("display rate changed %s to %s Hz", hzText(from, fromHz, sizeof(fromHz)),
          hzText(to, toHz, sizeof(toHz)));
    ctx->displayRate = to;
    reportDisplayHz(to);
    if (!sameRate(from, to)) {
        resetDepthGovernor(ctx, "display rate changed");
    } else {
        rateBudgetStart(&ctx->rateBudget, nowNs(), RATE_SETTLE_WINDOWS);
    }
    // Native (lane rate-match): the runtime's new word is taken until the frame
    // timing has been measured against it again
    if (ctx->displayRateMeasured > 0.0f) {
        LOGEV("display rate: the %s Hz measured from the frame timing is dropped for the runtime's "
              "%s Hz until it is measured again", hzText(ctx->displayRateMeasured, asked, sizeof(asked)),
              toHz);
    }
    ctx->displayRateMeasured = 0.0f;
    atomic_store(&g_reportedMeasured, 0);
    measureAgain(ctx);
    // Said on the toast as well, whoever moved it, once the session's own
    // first rate has landed: the session start is no news
    if (ctx->rateSettled) {
        noticePush(&ctx->notices, TOAST_RATE, (int)roundf(to));
    }
    else {
        LOGI("display rate change not toasted, the session's first rate is still landing");
    }
    if (ctx->rateAsked <= 0.0f) {
        return;
    }
    if (sameRate(to, ctx->rateAsked)) {
        ctx->rateConfirmed = 1;
        ctx->rateMovedNs = 0;
        return;
    }
    // Out of focus the system has the display, and the rate is asked for
    // again when focus comes back
    if (ctx->sessionState != XR_SESSION_STATE_FOCUSED) {
        return;
    }
    // Not where it was asked to be: a throttle, the system, or another app.
    // Asked for once more after a pause rather than fought frame by frame.
    if (ctx->rateMovedNs == 0) {
        ctx->rateMovedNs = nowNs();
        ctx->rateConfirmed = 1;
        LOGEV("display rate: the runtime moved the display to %s Hz off the %s asked for, "
              "%s in %d s", toHz, hzText(ctx->rateAsked, asked, sizeof(asked)),
              ctx->rateReasks < RATE_REASK_MAX ? "asking again" : "looking again",
              RATE_REASK_MS / 1000);
    }
}

// Native (lane rate-match): a window of focused frames measured the display at
// measured Hz. Where it is higher than the runtime reports, the measured one is the
// display's: the frame pacing, the stats and the rate the worker streams at
// (or caps a fixed rate at) all take it. The rate asked of the runtime is left
// alone, and with the debug knob forcing one it is only said. Said once a
// change.
static void rateMeasured(XrCtx* ctx, float measured) {
    const RateMeasure* m = &ctx->rateMeasure;
    float reported = ctx->refreshRateSupported ? ctx->displayRate : 0.0f;
    float was = ctx->displayRateMeasured;
    int verdict = RATE_VERDICT_AGREES;
    float taken = rateTaken(reported, was, measured, ctx->refreshKnob > 0, &verdict);
    ctx->displayRateMeasured = taken;
    if (taken > 0.0f && !sameRate(taken, was)) {
        reportDisplayHz(taken);
        atomic_store(&g_reportedMeasured, 1);
        // The windows are judged against it from here on
        rateBudgetStart(&ctx->rateBudget, nowNs(), RATE_SETTLE_WINDOWS);
        ctx->roomWait = (QualityWait){ 0 };
    }
    // Late frames under a rate that isn't what SteamVR reports: neither is the display's, and the stream
    // must not be settled on it (headset check 2026-12-24: 72 under a stale 90 with the display on 144)
    int stale = taken <= 0.0f && rateReportStale(reported, measured);
    float real = rateSteady(reported, taken, measured);
    atomic_store(&g_steadyHz, real > 0.0f ? (int)(real + 0.5f) : 0);

    if (verdict == ctx->rateVerdictSaid && sameRate(measured, ctx->rateMeasureSaid)) {
        return;
    }
    int first = ctx->rateVerdictSaid < 0;
    ctx->rateVerdictSaid = verdict;
    ctx->rateMeasureSaid = measured;
    char hz[16], rep[16], held[16], timing[96];
    hzText(measured, hz, sizeof(hz));
    hzText(reported, rep, sizeof(rep));
    hzText(was > 0.0f ? was : reported, held, sizeof(held));
    snprintf(timing, sizeof(timing), "period %.2f ms, frames %.2f ms apart, median of %d",
             m->medianPeriodNs / 1e6, m->medianStepNs / 1e6, m->count);
    if (verdict == RATE_VERDICT_ADOPT) {
        LOGEV("display rate: SteamVR reports %s Hz but xrWaitFrame paces the frame loop at %s Hz "
              "(%s): the display is taken as %s Hz for the frame pacing, the stats and the stream "
              "(%s)", rep, hz, timing, hz,
              ctx->streamFps > 0 ? "its rate capped there" : "Match headset");
    }
    else if (stale) {
        LOGEV("display rate: xrWaitFrame paces the frame loop at %s Hz (%s), no part of the %s Hz SteamVR "
              "reports: the reported rate is stale, the display's is not known until it is measured again",
              hz, timing, rep);
    }
    else if (verdict == RATE_VERDICT_SLOWER) {
        LOGEV("display rate: xrWaitFrame paces the frame loop at %s Hz (%s), under the display's %s Hz "
              "(SteamVR reports %s): the app's frames are late and SteamVR runs it at a fraction of the "
              "display; the display rate, the stats' display rate and the stream stay on %s Hz", hz,
              timing, held, rep, held);
    }
    else if (verdict == RATE_VERDICT_LOG_ONLY) {
        LOGEV("display rate: SteamVR reports %s Hz but xrWaitFrame paces the frame loop at %s Hz "
              "(%s); the display rate is forced to %d Hz, so nothing changes", rep, hz, timing,
              ctx->refreshKnob);
    }
    else if (was > 0.0f) {
        LOGEV("display rate: the frame timing shows %s Hz again (%s), SteamVR still reports %s Hz", hz,
              timing, rep);
    }
    else if (first) {
        LOGEV("display rate measured at %s Hz (%s), %s", hz, timing,
              reported > 0.0f ? "as SteamVR reports" : "the runtime reports none");
    }
    else {
        LOGEV("display rate measured at %s Hz (%s)", hz, timing);
    }
}

// Native: the rate the frames are judged against off the asked one. Late from
// its first window on under a stale report, the display has no rate measured to
// go by, and is on the one the launcher set (as app/main.c takes it for the
// stream).
static float judgedRate(XrCtx* ctx) {
    if (ctx->refreshRateSupported && ctx->displayRateMeasured <= 0.0f) {
        int set = rateSetHolds(ctx->displayRate, ctx->rateMeasureSaid, ctx->streamFps);
        if (set > 0) {
            return (float)set;
        }
    }
    return xrGetDisplayRate(ctx);
}

void displayFrameBegun(XrCtx* ctx, const XrFrameState* state) {
    ctx->frameBeganNs = nowNs();
    if (state->predictedDisplayPeriod <= 0) {
        return;
    }
    ctx->displayPeriodNs = (int64_t)state->predictedDisplayPeriod;
    atomic_store(&g_pacedHz, (int)(1e9 / (double)ctx->displayPeriodNs + 0.5));
    // Native (lane refresh): without the refresh rate extension the frame loop's period is the
    // only word on the rate, and the launch waits for one to cap the stream with
    if (!ctx->refreshRateSupported) {
        reportDisplayHz(1e9f / (float)ctx->displayPeriodNs);
    }
    // Native (lane rate-match): the rate the loop is really paced at, over a window of focused
    // frames; a window broken by a loss of focus starts again on the way back in
    if (ctx->sessionState == XR_SESSION_STATE_FOCUSED
            && rateMeasureDrifted(&ctx->rateMeasure, state->predictedDisplayPeriod)) {
        LOGEV("display rate: xrWaitFrame's period moved from %.2f to %.2f ms without a rate change "
              "event, measuring the display again", ctx->rateMeasure.medianPeriodNs / 1e6,
              state->predictedDisplayPeriod / 1e6);
        measureAgain(ctx);
    }
    if (ctx->sessionState == XR_SESSION_STATE_FOCUSED) {
        float measured = rateMeasureFrame(&ctx->rateMeasure, ctx->frameBeganNs,
                                          state->predictedDisplayTime, state->predictedDisplayPeriod);
        if (measured > 0.0f) {
            rateMeasured(ctx, measured);
        }
    }
    else if (ctx->rateMeasure.startNs != 0 && !ctx->rateMeasure.done) {
        rateMeasureStart(&ctx->rateMeasure);
    }
    // A frame the loop was late for shows as the predicted time jumping by
    // more than one refresh
    if (ctx->lastDisplayTime != 0 && ctx->sessionState == XR_SESSION_STATE_FOCUSED) {
        XrTime step = state->predictedDisplayTime - ctx->lastDisplayTime;
        long missed = rateMissed(step, state->predictedDisplayPeriod, 0.0f);
        rateBudgetMissed(&ctx->rateBudget, missed);
        rateBudgetHalved(&ctx->rateBudget, rateMissed(step, state->predictedDisplayPeriod,
                                                      judgedRate(ctx)) - missed);
    }
    ctx->lastDisplayTime = state->predictedDisplayTime;
}

// Every RATE_LOG_WINDOWS judged windows, a line on how the rate is holding.
// rate is what they were judged against, 0 for not known.
static void logBudget(XrCtx* ctx, float rate) {
    const RateBudget* b = &ctx->rateBudget;
    ctx->rateLogWindows++;
    ctx->rateLogFrameMs += b->frameMs;
    if (b->frameMs > ctx->rateLogWorstMs) {
        ctx->rateLogWorstMs = b->frameMs;
    }
    ctx->rateLogMissed += b->lastMissed;
    if (ctx->rateLogWindows < RATE_LOG_WINDOWS) {
        return;
    }
    char hz[16];
    LOGI("display %s Hz over %ld s: frame %.2f ms avg, %.2f worst window, period %.2f ms, "
         "%ld missed refreshes, last window GPU %.2f ms (%ld warps) CPU %.2f ms pace %.2f ms, "
         "3D %s", hzText(rate, hz, sizeof(hz)),
         (long)RATE_LOG_WINDOWS * (RATE_WINDOW_NS / 1000000000L),
         ctx->rateLogFrameMs / ctx->rateLogWindows, ctx->rateLogWorstMs,
         rate > 0.0f ? 1000.0f / rate : 0.0f, ctx->rateLogMissed, b->gpuMs, b->lastGpuFrames, b->cpuMs,
         b->paceMs, ctx->rateWarpOn ? "on" : "off");
    ctx->rateLogWindows = 0;
    ctx->rateLogFrameMs = 0.0f;
    ctx->rateLogWorstMs = 0.0f;
    ctx->rateLogMissed = 0;
}

// The depth model is making maps for the warp, so its rate is there to spend
static int depthLive(XrCtx* ctx) {
    return ctx->stereoMode == DEPTH_MODE_MODEL && ctx->stereoLive
            && !atomic_load_explicit(&ctx->depthGaveUp, memory_order_relaxed);
}

// Where the depth rate stands, for the display's own step down line
static void depthWords(XrCtx* ctx, char* buf, size_t size) {
    if (depthLive(ctx)) {
        snprintf(buf, size, "depth already down to %d maps/s", ctx->depthGov.target);
    }
    else {
        snprintf(buf, size, "no depth model running");
    }
}

// Each move of the depth target in the log, with what the budget measured
// and what the governor decided about climbing back
static void sayDepthMove(XrCtx* ctx, int move, int was, int64_t recoverWas, int64_t now) {
    const RateBudget* b = &ctx->rateBudget;
    const DepthGovernor* g = &ctx->depthGov;
    char hz[16];
    hzText(ctx->displayRate, hz, sizeof(hz));
    long overS = (long)RATE_OVER_WINDOWS * (RATE_WINDOW_NS / 1000000000L);
    if (move == DEPTH_MOVE_CUT) {
        LOGEV("depth rate: %s Hz frame time %.2f ms (GPU %.2f, CPU %.2f, pace %.2f with %ld "
              "of %ld refreshes missed) over its %.2f ms period for %ld s, depth target %d to "
              "%d maps/s, the display stays on %s Hz for at least %lld s",
              hz, b->frameMs, b->gpuMs, b->cpuMs, b->paceMs, b->lastMissed,
              b->lastFrames + b->lastMissed, 1000.0f / ctx->displayRate, overS, was, g->target,
              hz, DEPTH_HOLD_NS / 1000000000LL);
        LOGEV("depth rate: %d failed, so it climbs back no higher than %d maps/s this session "
              "unless the setting changes", g->failedTarget, depthGovernorCeiling(g));
        if (g->recoverNs != recoverWas) {
            LOGEV("depth rate: the step up before this failed, the next one waits for %lld s "
                  "of held budget (was %lld s)", g->recoverNs / 1000000000LL,
                  recoverWas / 1000000000LL);
        }
    }
    else if (move == DEPTH_MOVE_CAPPED) {
        LOGEV("depth rate: %s Hz held for %lld s at %d maps/s, staying there: %d failed this "
              "session, so %d is as high as it climbs back until the setting (%d) changes",
              hz, g->recoverNs / 1000000000LL, g->target, g->failedTarget,
              depthGovernorCeiling(g), g->cap);
    }
    else if (move == DEPTH_MOVE_RAISE_HELD) {
        LOGEV("depth rate: the step up to %d maps/s held for %lld s, the wait before the next "
              "goes back to %lld s (was %lld s)", g->target, DEPTH_RAISE_HELD_NS / 1000000000LL,
              g->recoverNs / 1000000000LL, recoverWas / 1000000000LL);
    }
    else if (move == DEPTH_MOVE_HOLDING) {
        LOGEV("depth rate: %s Hz frame time %.2f ms still over its %.2f ms period %.1f s after "
              "the cut to %d maps/s, held until %lld s have passed",
              hz, b->frameMs, 1000.0f / ctx->displayRate, (now - g->cutNs) / 1e9, g->target,
              DEPTH_HOLD_NS / 1000000000LL);
    }
    else if (move == DEPTH_MOVE_RAISED) {
        LOGEV("depth rate: %s Hz held for %lld s, frame time %.2f ms, depth target %d to %d "
              "maps/s (preference %d, ceiling %d), judged over the next %lld s",
              hz, recoverWas / 1000000000LL, b->frameMs, was, g->target, g->cap,
              depthGovernorCeiling(g), DEPTH_RAISE_HELD_NS / 1000000000LL);
    }
}

// Upstream 0.5: the rooms go smaller before the display rate comes down
static void roomWindow(XrCtx* ctx, int verdict) {
    if (!ctx->roomAuto) {
        ctx->roomWait = (QualityWait){ 0 };
        return;
    }
    int reduced = qualityWindow(ctx->roomReduced, verdict, &ctx->roomPressure, &ctx->roomWait);
    if (reduced != ctx->roomReduced) {
        ctx->roomReduced = reduced;
        LOGEV("room detail: %s", reduced ? "reduced" : "full");
    }
}

void displayFrameEnded(XrCtx* ctx) {
    int64_t now = nowNs();
    if (ctx->frameBeganNs > 0) {
        rateBudgetCpu(&ctx->rateBudget, now - ctx->frameBeganNs);
        ctx->frameBeganNs = 0;
    }
    if (!ctx->rateSettled
            && rateSettled(0, ctx->sessionState == XR_SESSION_STATE_FOCUSED,
                           ctx->refreshRateSupported ? ctx->rateAsked : 0.0f,
                           ctx->rateConfirmed)) {
        char settledHz[16];
        float hz = ctx->displayRate > 0.0f ? ctx->displayRate
                : ctx->displayPeriodNs > 0 ? 1e9f / (float)ctx->displayPeriodNs : 0.0f;
        ctx->rateSettled = 1;
        LOGI("display rate settled on %s Hz, a change from here on goes on the toast",
             hzText(hz, settledHz, sizeof(settledHz)));
    }
    // Native: Match headset asks for no rate, and SteamVR can refuse the one
    // picked. The frames are measured all the same, for the rooms.
    int chosen = ctx->refreshRateSupported && ctx->rateAsked > 0.0f;
    char hz[16], asked[16];

    // The 3D switched, which moves the warp's ceiling
    if (warpRunning(ctx) != ctx->rateWarpOn) {
        int nowOn = warpRunning(ctx);
        if (chosen) {
            applyRate(ctx, nowOn ? "3D on" : "3D off");
        }
        ctx->rateWarpOn = nowOn;
        // The governor keeps its failed target and backoff across the switch:
        // the same model on the same display fails at the same rate. Only an
        // environment or display rate change forgets them (resetDepthGovernor).
        rateBudgetStart(&ctx->rateBudget, now, RATE_SETTLE_WINDOWS);
    }

    // Out of focus the system has the display, and the budget would measure a
    // rate nobody chose. Focus coming back picks it all up again.
    if (ctx->sessionState != XR_SESSION_STATE_FOCUSED) {
        rateBudgetStart(&ctx->rateBudget, now, RATE_SETTLE_WINDOWS);
        return;
    }

    // A request the runtime never acted on, which is what a pinned rate looks
    // like, gets the same one more try as a move
    if (chosen && !ctx->rateConfirmed && (now - ctx->rateAskedNs) / 1000000L > RATE_CONFIRM_MS) {
        ctx->rateConfirmed = 1;
        float current = 0.0f;
        if (XR_SUCCEEDED(ctx->pfnGetDisplayRefreshRate(ctx->session, &current))
                && current > 0.0f) {
            ctx->displayRate = current;
            reportDisplayHz(current);
        }
        if (!sameRate(ctx->displayRate, ctx->rateAsked) && ctx->rateMovedNs == 0) {
            ctx->rateMovedNs = now;
            LOGEV("display still on %s Hz %d s after asking for %s Hz",
                  hzText(ctx->displayRate, hz, sizeof(hz)), RATE_CONFIRM_MS / 1000,
                  hzText(ctx->rateAsked, asked, sizeof(asked)));
        }
    }

    if (ctx->rateMovedNs != 0 && (now - ctx->rateMovedNs) / 1000000L > RATE_REASK_MS) {
        ctx->rateMovedNs = 0;
        if (!sameRate(ctx->displayRate, ctx->rateAsked)) {
            if (ctx->rateReasks < RATE_REASK_MAX) {
                ctx->rateReasks++;
                LOGEV("display rate: asking for %s Hz again, display on %s Hz (%d of %d)",
                      hzText(ctx->rateAsked, asked, sizeof(asked)),
                      hzText(ctx->displayRate, hz, sizeof(hz)), ctx->rateReasks, RATE_REASK_MAX);
                askRate(ctx, ctx->rateAsked);
            }
            else {
                LOGEV("display rate: leaving the display on %s Hz after asking for %s Hz %d times",
                      hzText(ctx->displayRate, hz, sizeof(hz)),
                      hzText(ctx->rateAsked, asked, sizeof(asked)), RATE_REASK_MAX + 1);
            }
        }
    }

    // And only judged with the display on the rate asked for, or left where it
    // is once the asking is over
    int onAsked = chosen && sameRate(ctx->displayRate, ctx->rateAsked);
    if (chosen && !onAsked && (!ctx->rateConfirmed || ctx->rateMovedNs != 0)) {
        rateBudgetStart(&ctx->rateBudget, now, RATE_SETTLE_WINDOWS);
        return;
    }
    // Off the asked rate the runtime's word may be a stale one, so what the
    // frame timing measured counts
    float rate = onAsked ? ctx->displayRate : judgedRate(ctx);
    int verdict = rateBudgetTick(&ctx->rateBudget, now, rate);
    if (verdict == RATE_WINDOW_FILLING) {
        return;
    }
    roomWindow(ctx, rateRoomVerdict(&ctx->rateBudget, verdict));
    // The depth model's rate and the display's are only spent on holding a
    // rate that was asked for
    if (!onAsked) {
        if (verdict != RATE_WINDOW_SETTLING) {
            logBudget(ctx, rate);
        }
        return;
    }
    int depthWas = ctx->depthGov.target;
    int64_t recoverWas = ctx->depthGov.recoverNs;
    int move = depthGovernorWindow(&ctx->depthGov, now, verdict, depthLive(ctx));
    if (verdict == RATE_WINDOW_SETTLING) {
        return;
    }
    logBudget(ctx, rate);
    sayDepthMove(ctx, move, depthWas, recoverWas, now);
    if (move != DEPTH_MOVE_DISPLAY || !ctx->rateWarpOn || ctx->refreshKnob > 0) {
        return;
    }

    const RateBudget* b = &ctx->rateBudget;
    float next = rateChoose((float)ctx->streamFps, ctx->displayRates, ctx->displayRateCount, 1,
                            ctx->rateAsked, b->frameMs);
    long overS = (long)RATE_OVER_WINDOWS * (RATE_WINDOW_NS / 1000000000L);
    if (next > 0.0f && next < ctx->rateAsked - RATE_TOLERANCE) {
        char to[16], depth[48];
        depthWords(ctx, depth, sizeof(depth));
        LOGEV("display rate: %s Hz frame time %.2f ms (GPU %.2f, CPU %.2f, pace %.2f with %ld "
              "of %ld refreshes missed) over its %.2f ms period for %ld s with the 3D on, %s, "
              "stepping down to %s Hz",
              hzText(ctx->rateAsked, asked, sizeof(asked)), b->frameMs, b->gpuMs, b->cpuMs,
              b->paceMs, b->lastMissed, b->lastFrames + b->lastMissed,
              1000.0f / ctx->rateAsked, overS, depth, hzText(next, to, sizeof(to)));
        ctx->warpRateHeld = next;
        askRate(ctx, next);
    }
    else if (!sameRate(ctx->rateFloorSaid, ctx->rateAsked)) {
        // Said once a rate: the floor, or a stream already under it
        ctx->rateFloorSaid = ctx->rateAsked;
        LOGEV("display rate: %s Hz frame time %.2f ms over its %.2f ms period for %ld s with "
              "the 3D on, as low as the budget goes",
              hzText(ctx->rateAsked, asked, sizeof(asked)), b->frameMs,
              1000.0f / ctx->rateAsked, overS);
    }
}

void setRefreshKnob(XrCtx* ctx, int hz) {
    ctx->refreshKnob = hz;
    LOGEV("refresh knob %d Hz%s", hz, hz == 0 ? ", automatic" : "");
    if (ctx->sessionRunning) {
        applyRate(ctx, "knob changed");
    }
}

static const char* perfLevelName(XrPerfSettingsLevelEXT level) {
    switch (level) {
        case XR_PERF_SETTINGS_LEVEL_POWER_SAVINGS_EXT: return "power savings";
        case XR_PERF_SETTINGS_LEVEL_SUSTAINED_LOW_EXT: return "sustained low";
        case XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT: return "sustained high";
        case XR_PERF_SETTINGS_LEVEL_BOOST_EXT: return "boost";
        default: return "unknown";
    }
}

static const char* perfResultName(XrResult res) {
    return XR_SUCCEEDED(res) ? "ok" : "refused";
}

void setPerfLevel(XrCtx* ctx, int level) {
    int was = ctx->perfLevel;
    ctx->perfLevel = level;
    if (!ctx->perfSettingsSupported || ctx->session == XR_NULL_HANDLE) {
        return;
    }
    if (level == PERF_LEVEL_NONE) {
        if (was != PERF_LEVEL_NONE) {
            LOGEV("performance levels: nothing more asked for, the last ask stands until "
                  "the session ends");
        }
        else {
            LOGEV("performance levels: none asked for, the runtime chooses");
        }
        return;
    }
    XrPerfSettingsLevelEXT want = level >= PERF_LEVEL_BOOST
            ? XR_PERF_SETTINGS_LEVEL_BOOST_EXT : XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT;
    XrResult cpu = ctx->pfnPerfSettingsSetPerformanceLevel(ctx->session,
                                                           XR_PERF_SETTINGS_DOMAIN_CPU_EXT, want);
    XrResult gpu = ctx->pfnPerfSettingsSetPerformanceLevel(ctx->session,
                                                           XR_PERF_SETTINGS_DOMAIN_GPU_EXT, want);
    LOGEV("performance levels asked for: cpu %s (%s), gpu %s (%s)", perfLevelName(want),
          perfResultName(cpu), perfLevelName(want), perfResultName(gpu));
    if (XR_FAILED(cpu) || XR_FAILED(gpu)) {
        LOGW("performance level results: cpu %d, gpu %d", cpu, gpu);
    }
}

// Once the session exists, which the levels belong to
void startPerfLevels(XrCtx* ctx) {
    setPerfLevel(ctx, ctx->perfLevel);
}

static const char* perfDomainName(XrPerfSettingsDomainEXT domain) {
    return domain == XR_PERF_SETTINGS_DOMAIN_CPU_EXT ? "cpu"
            : domain == XR_PERF_SETTINGS_DOMAIN_GPU_EXT ? "gpu" : "unknown domain";
}

static const char* perfSubDomainName(XrPerfSettingsSubDomainEXT sub) {
    switch (sub) {
        case XR_PERF_SETTINGS_SUB_DOMAIN_COMPOSITING_EXT: return "compositing";
        case XR_PERF_SETTINGS_SUB_DOMAIN_RENDERING_EXT: return "rendering";
        case XR_PERF_SETTINGS_SUB_DOMAIN_THERMAL_EXT: return "thermal";
        default: return "unknown";
    }
}

static const char* perfNoticeName(XrPerfSettingsNotificationLevelEXT level) {
    switch (level) {
        case XR_PERF_SETTINGS_NOTIF_LEVEL_NORMAL_EXT: return "normal";
        case XR_PERF_SETTINGS_NOTIF_LEVEL_WARNING_EXT: return "warning";
        case XR_PERF_SETTINGS_NOTIF_LEVEL_IMPAIRED_EXT: return "impaired";
        default: return "unknown";
    }
}

// The runtime throttling or letting go again, which is the only warning a
// thermal drop ever gives. A move to a warning or worse cuts the depth rate
// the way a missed budget does, and while any domain stays off normal the
// rate does not climb back.
void perfNotice(XrCtx* ctx, const XrEventDataPerfSettingsEXT* notice) {
    LOGEV("performance notice: %s %s, %s to %s", perfDomainName(notice->domain),
          perfSubDomainName(notice->subDomain), perfNoticeName(notice->fromLevel),
          perfNoticeName(notice->toLevel));
    int domain = notice->domain == XR_PERF_SETTINGS_DOMAIN_GPU_EXT ? 1 : 0;
    int sub = notice->subDomain == XR_PERF_SETTINGS_SUB_DOMAIN_RENDERING_EXT ? 1
            : notice->subDomain == XR_PERF_SETTINGS_SUB_DOMAIN_THERMAL_EXT ? 2 : 0;
    ctx->perfNoticeLevels[domain][sub] = (int)notice->toLevel;
    int throttled = 0;
    for (int d = 0; d < 2; d++) {
        for (int s = 0; s < 3; s++) {
            throttled |= ctx->perfNoticeLevels[d][s] > XR_PERF_SETTINGS_NOTIF_LEVEL_NORMAL_EXT;
        }
    }
    int worse = notice->toLevel > notice->fromLevel
            && notice->toLevel >= XR_PERF_SETTINGS_NOTIF_LEVEL_WARNING_EXT;
    int64_t now = nowNs();
    int was = ctx->depthGov.target;
    int wasThrottled = ctx->depthGov.throttled;
    int move = depthGovernorThrottle(&ctx->depthGov, now, worse, throttled, depthLive(ctx));
    if (move == DEPTH_MOVE_CUT) {
        LOGEV("depth rate: throttle notice, depth target %d to %d maps/s", was,
              ctx->depthGov.target);
    }
    else if (move == DEPTH_MOVE_HOLDING) {
        LOGEV("depth rate: throttle notice %.1f s after the cut to %d maps/s, held",
              (now - ctx->depthGov.cutNs) / 1e9, ctx->depthGov.target);
    }
    else if (worse) {
        LOGEV("depth rate: throttle notice, depth target left at %d maps/s (%s)",
              ctx->depthGov.target, depthLive(ctx) ? "its floor" : "no depth model running");
    }
    else if (wasThrottled && !throttled) {
        LOGEV("depth rate: every domain back to normal, the depth target may climb again");
    }
}

// A new setting of the depth rate mid session, which starts the governor
// again there, forgetting the failed target and the recovery wait. Frame loop.
void setDepthRate(XrCtx* ctx, int perSecond, const char* why) {
    int was = ctx->depthGov.cap;
    if (depthGovernorSetCap(&ctx->depthGov, perSecond)) {
        LOGEV("depth rate: setting %d to %d maps/s (%s), the failed target and the recovery "
              "wait forgotten, running at %d", was, ctx->depthGov.cap, why,
              ctx->depthGov.target);
    }
    else {
        LOGEV("depth rate: setting %d maps/s (%s) unchanged, running at %d", ctx->depthGov.cap,
              why, ctx->depthGov.target);
    }
}

void resetDepthGovernor(XrCtx* ctx, const char* why) {
    int was = ctx->depthGov.target;
    int failed = ctx->depthGov.failedTarget;
    if (depthGovernorReset(&ctx->depthGov)) {
        LOGEV("depth rate: %s, failed target %d and backoff forgotten, running at %d maps/s "
              "(was %d)", why, failed, ctx->depthGov.target, was);
    }
    ctx->roomWait = (QualityWait){ 0 };
    rateBudgetStart(&ctx->rateBudget, nowNs(), RATE_SETTLE_WINDOWS);
}

// The preference, in maps a second, which the governor starts at and never
// goes over. Once, before the frame loop starts.
void xrSetDepthRate(XrCtx* ctx, int perSecond) {
    if (ctx == NULL) {
        return;
    }
    ctx->depthRateSetting = perSecond;
    depthGovernorStart(&ctx->depthGov, perSecond);
    LOGEV("depth rate: %d maps a second at most (asked for %d), cut before the display rate",
          ctx->depthGov.cap, perSecond);
}

// The rate the display is on for the stats: the runtime's word where it has
// the extension, else the period it paces the frame loop at
float xrGetDisplayRate(XrCtx* ctx) {
    if (ctx == NULL) {
        return 0.0f;
    }
    // Native (lane rate-match): the measured rate where it overrides the runtime's
    if (ctx->displayRateMeasured > 0.0f) {
        return ctx->displayRateMeasured;
    }
    if (ctx->refreshRateSupported && ctx->displayRate > 0.0f) {
        return ctx->displayRate;
    }
    return ctx->displayPeriodNs > 0 ? (float)(1e9 / (double)ctx->displayPeriodNs) : 0.0f;
}
