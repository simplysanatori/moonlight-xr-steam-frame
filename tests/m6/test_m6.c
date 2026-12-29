// Moonlight XR Native, tests/m6: the 3D pipeline (xr/xr_depth.c) on the
// Frame's GPU, headless, with a fake depth engine in place of ncnn.
// Groups:
//   pipeline  capture -> stage thread -> submit -> acquire -> texture, with
//             frames kept in flight: every capture's pixels are the frame it
//             says it is (no readback buffer refilled while queued), frame ids
//             arrive in order, no texture's staging rewritten while a frame
//             could read it, the texture holds the newest map, the rate the
//             engine is given is held (captures per second)
//   governor  xr_rate's governor on the 3D: the depth rate halves before the
//             display steps, the display never goes under 72 Hz, and the
//             target reaches the engine
//   load      Lighter rooms under load (displayFrameEnded): judged with no
//             rate asked for (Match headset), with SteamVR having refused it or
//             left the display elsewhere, without the extension; not out of
//             focus, nor with a request still on its way. SteamVR's half rate
//             reduces the rooms and leaves the depth rate and the display alone
//   settings  the 3D tab's rows through config.ini and back: depth_source
//             (zipdepth, off, a missing model), the
//             remembered switch, presets, the depth and convergence tracks,
//             reset, the model's separation (0.6 %)
//   states    the 3D switch: the engine starts only when the 3D is first on,
//             LOADING -> READY, off stops the captures, back on resets and
//             waits for a fresh map; FAILED (and a thread that never starts)
//             stays flat with a toast and puts the switch away
//   still     a PC that sends no more frames: the last one goes to the model
//             though the rate skipped it, and is drawn again with its own map,
//             once each; and the 3D comes on over a picture standing still
//   eyebalance  3D Eye Balance: the per eye disparity at several balances
//   params    the 3D's tuning keys only config.ini and the launcher carry
//             (edge_sharpness, motion_reset, depth_scale, depth_global,
//             depth_threads), into the context, the engine and the passes
//   budget    the layers of the busiest frames with the 3D on (two picture
//             quads, one an eye, and the bar's 3D button), against SteamVR's 16
//   sbs       PLAN 4.3, a pair the PC drew: no engine, no capture and no
//             depth pass, each eye its own half, the convergence track's
//             shift, off is the left half flat; the 3D source row switches to
//             top-bottom, back to the model (which starts, captures and
//             upsamples again) and back, stored as it goes; full size halves
//             the picture, the pointer goes to the left half, the letterbox
//             detector stands down; a session with the model off still gets
//             SBS from the row
//   tag       a tag in the app's name ("Game [SBS]"): the pair's kind and
//             size and the 3D on for that stream, over the settings and the
//             layout kept for the app, never written into them; what the
//             headset changes meanwhile, through a reconnect and a new context
//             (the flat window), and what of it is kept; the next app
//   ipd       [3d] ipd_aware: off, the picture's numbers are the track's
//             whatever the IPD; on, the separation follows the IPD and the
//             far end is held at it, the PC's pair's shift too, the tracks
//             and the settings untouched, and a still picture is drawn again
//             when the screen's size moves them
// GPLv3.
#define _GNU_SOURCE
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "m6_gpu.h"
#include "scene.h"
#include "settings.h"
#include "ui_strings.h"
#include "xr_native.h"

// ---- the fake engine -------------------------------------------------------------------

#define FAKE_W 128
#define FAKE_H 72

struct MlxrDepthEngine {
    pthread_mutex_t lock;
    int loadPolls;      // state() calls before READY
    int fail;           // goes FAILED instead
    int failLate;       // the same, once the load is over
    int polls;
    int rate;
    DepthGate gate;
    uint64_t seq;
    MlxrDepthResult res[3];
    uint8_t rgba[3][FAKE_W * FAKE_H * 4];
    int newest, held;
    // what the tests read
    int resets, rateCalls, paramsCalls;
    MlxrDepthParams params;   // as started, then as last set
    int threads;
    long submits, contentBad, orderBad;
    uint64_t lastFrameId;
    int haveLast;
};

static MlxrDepthModelSpec fakeSpecs[MLXR_DEPTH_MODEL_COUNT] = {
    { MLXR_DEPTH_ZIPDEPTH_512x288, "zipdepth", "fake ZipDepth", "zipdepth_512x288.ncnn.param", "zipdepth_512x288.ncnn.bin",
      FAKE_W, FAKE_H, 6 },
    { MLXR_DEPTH_ZIPDEPTH_352x192, "zipdepth-light", "fake ZipDepth Light", "zipdepth_352x192.ncnn.param",
      "zipdepth_512x288.ncnn.bin", FAKE_W, FAKE_H, 6 },
    { MLXR_DEPTH_EDGEPAD_512x288, "edgepad", "fake EdgePad", "edgepad_512x288.ncnn.param", "edgepad_512x288.ncnn.bin",
      FAKE_W, FAKE_H, 6 },
};
static int fakeStarts, fakeStops, fakeFailNext, fakeFailLate, fakeNullNext, fakeLoadPolls = 3;
static MlxrDepthEngine* fakeLive;
// What the video frame with this id was painted with (red level)
static int (*expectRed)(uint64_t frameId);

static const MlxrDepthModelSpec* fSpec(MlxrDepthModelId id) {
    return id >= 0 && id < MLXR_DEPTH_MODEL_COUNT ? &fakeSpecs[id] : NULL;
}
static MlxrDepthEngine* fStart(const MlxrDepthConfig* cfg) {
    fakeStarts++;
    if (fakeNullNext) {
        fakeNullNext = 0;
        return NULL;
    }
    MlxrDepthEngine* e = calloc(1, sizeof(*e));
    pthread_mutex_init(&e->lock, NULL);
    e->loadPolls = fakeLoadPolls;
    e->fail = fakeFailNext;
    fakeFailNext = 0;
    e->failLate = fakeFailLate;
    fakeFailLate = 0;
    e->rate = cfg->perSecond;
    e->params = cfg->params;
    e->threads = cfg->threads;
    e->held = -1;
    e->newest = -1;
    fakeLive = e;
    return e;
}
static int fStop(MlxrDepthEngine* e) {
    fakeStops++;
    if (fakeLive == e) fakeLive = NULL;
    pthread_mutex_destroy(&e->lock);
    free(e);
    return 0;
}
static MlxrDepthState fState(MlxrDepthEngine* e) {
    if (e->fail) return MLXR_DEPTH_FAILED;
    if (e->polls++ < e->loadPolls) return MLXR_DEPTH_LOADING;
    return e->failLate ? MLXR_DEPTH_FAILED : MLXR_DEPTH_READY;
}
static MlxrDepthState fWait(MlxrDepthEngine* e, int ms, char* err, size_t len) {
    (void)ms;
    if (e->fail) snprintf(err, len, "fake model refused to load");
    return fState(e);
}
static void fSize(MlxrDepthEngine* e, int* w, int* h) {
    (void)e;
    *w = FAKE_W;
    *h = FAKE_H;
}
static void fRate(MlxrDepthEngine* e, int r) {
    pthread_mutex_lock(&e->lock);
    e->rate = r;
    e->rateCalls++;
    pthread_mutex_unlock(&e->lock);
}
static void fParams(MlxrDepthEngine* e, const MlxrDepthParams* p) {
    e->params = *p;
    e->paramsCalls++;
}
static void fReset(MlxrDepthEngine* e) {
    e->resets++;
}
static int fDue(MlxrDepthEngine* e, int64_t now) {
    pthread_mutex_lock(&e->lock);
    // 0 is as fast as it goes, as the real engine's
    int due = e->rate <= 0 ? 1 : depthGateDue(&e->gate, now, e->rate);
    pthread_mutex_unlock(&e->lock);
    return due;
}
// Synchronous: the map is made in the stage thread's call. Its depth (alpha)
// encodes the frame id, so the texture can be checked.
static int fSubmit(MlxrDepthEngine* e, const uint8_t* rgba, size_t stride, int w, int h, int flip, uint64_t frameId,
                   int64_t captureNs) {
    (void)flip;
    pthread_mutex_lock(&e->lock);
    e->submits++;
    if (w != FAKE_W || h != FAKE_H || stride != (size_t)w * 4) {
        e->contentBad++;
    }
    else if (expectRed != NULL) {
        int want = expectRed(frameId);
        // the middle texel of the capture is the frame's colour
        int got = rgba[(size_t)(h / 2) * stride + (size_t)(w / 2) * 4];
        if (abs(got - want) > 10) e->contentBad++;
    }
    if (e->haveLast && frameId < e->lastFrameId) e->orderBad++;
    e->lastFrameId = frameId;
    e->haveLast = 1;
    int slot = (e->newest + 1) % 3;
    if (slot == e->held) slot = (slot + 1) % 3;
    MlxrDepthResult* r = &e->res[slot];
    uint8_t a = (uint8_t)((frameId * 7) % 251 + 2);
    for (int i = 0; i < FAKE_W * FAKE_H; i++) {
        e->rgba[slot][i * 4 + 0] = e->rgba[slot][i * 4 + 1] = e->rgba[slot][i * 4 + 2] = 128;
        e->rgba[slot][i * 4 + 3] = a;
    }
    memset(r, 0, sizeof(*r));
    r->width = FAKE_W;
    r->height = FAKE_H;
    r->rgba = e->rgba[slot];
    r->frameId = frameId;
    r->captureNs = captureNs;
    r->submitNs = r->startNs = r->doneNs = nowNs();
    r->seq = ++e->seq;
    e->newest = slot;
    pthread_mutex_unlock(&e->lock);
    return 1;
}
static const MlxrDepthResult* fAcquire(MlxrDepthEngine* e, uint64_t have) {
    pthread_mutex_lock(&e->lock);
    const MlxrDepthResult* r = NULL;
    if (e->newest >= 0 && e->held < 0 && e->res[e->newest].seq > have) {
        e->held = e->newest;
        r = &e->res[e->newest];
    }
    pthread_mutex_unlock(&e->lock);
    return r;
}
static void fRelease(MlxrDepthEngine* e, const MlxrDepthResult* r) {
    (void)r;
    pthread_mutex_lock(&e->lock);
    e->held = -1;
    pthread_mutex_unlock(&e->lock);
}
static void fStats(MlxrDepthEngine* e, MlxrDepthStats* s) {
    memset(s, 0, sizeof(*s));
    s->state = MLXR_DEPTH_READY;
    s->width = FAKE_W;
    s->height = FAKE_H;
    s->maps = e->seq;
    s->perSecond = e->rate;
}
static int fakeTrims;
static void fTrim(MlxrDepthEngine* e) {
    (void)e;
    fakeTrims++;
}
static const XrDepthEngineOps FAKE = { fSpec, fStart, fStop, fState, fWait, fSize, fRate, fParams,
                                       fReset, fDue, fSubmit, fAcquire, fRelease, fStats, fTrim };

// ---- shared ---------------------------------------------------------------------------

static M5Gpu g;
static char assets[256];

// An assets directory with empty model files in it (the fake never reads them)
static void makeAssets(void) {
    snprintf(assets, sizeof(assets), "/tmp/mlxr-m6-assets-%d", (int)getpid());
    char p[400];
    mkdir(assets, 0755);
    snprintf(p, sizeof(p), "%s/depth", assets);
    mkdir(p, 0755);
    for (int i = 0; i < MLXR_DEPTH_MODEL_COUNT; i++) {
        snprintf(p, sizeof(p), "%s/depth/%s", assets, fakeSpecs[i].file);
        FILE* f = fopen(p, "w");
        if (f) fclose(f);
    }
}

static void dropAssets(void) {
    char p[400];
    for (int i = 0; i < MLXR_DEPTH_MODEL_COUNT; i++) {
        snprintf(p, sizeof(p), "%s/depth/%s", assets, fakeSpecs[i].file);
        unlink(p);
    }
    snprintf(p, sizeof(p), "%s/depth", assets);
    rmdir(p);
    rmdir(assets);
}

static XrCtx* newCtx(int source, int stereo) {
    Settings s;
    settings_defaults(&s);
    s.depth_source = source;
    s.stereo = stereo;
    return m6_ctx(&g, &FAKE, assets, &s);
}

// Solid video frames, red 40, 100, 160, 220 in turn by frame id
#define VIDEOS 4
static M5Video videos[VIDEOS];
static int videoRed(int i) {
    return 40 + 60 * i;
}
static int curVideo;
static void solid(float u, float v, float out[3]) {
    (void)u;
    (void)v;
    out[0] = videoRed(curVideo) / 255.0f;
    out[1] = 0.3f;
    out[2] = 0.5f;
}
static int expectRedFor(uint64_t frameId) {
    return videoRed((int)(frameId % VIDEOS));
}

// The picture target of a frame: 2W x H, like the double wide chain
static M5Image target;
#define VW 640
#define VH 360

typedef struct {
    uint64_t frameId;
    int newFrame;
    int eyes;
} Pic;

// The newest frame's draw: what the last picture's warp was asked for (the eyebalance and sbs groups read it)
static XrDepthDraw lastDraw;

static void drawPicture(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    Pic* p = user;
    const MlxrVideo* v = &videos[p->frameId % VIDEOS].video;
    XrDepthDraw dd;
    xrDepthPicture(ctx, v, p->newFrame, p->frameId, nowNs(), &dd);
    lastDraw = dd;
    xrVkImageTo(ctx, &target.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    MlxrTarget t;
    memset(&t, 0, sizeof(t));
    t.view = target.img.view;
    t.format = target.img.format;
    t.rect.extent = (VkExtent2D){ v->width, v->height };
    MlxrWarpParams w;
    memset(&w, 0, sizeof(w));
    w.video = *v;
    w.tint[0] = w.tint[1] = w.tint[2] = 1.0f;
    xrDepthRecordWarp(ctx, cmd, &t, &w, &dd);
    xrVkImageTo(ctx, &target.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ctx->drawnEyes = dd.eyes;
    p->eyes = dd.eyes;
    lastDraw = dd;
}

static void frames(XrCtx* ctx, int n, uint64_t* frameId, int inFlight) {
    for (int i = 0; i < n; i++) {
        Pic p = { (*frameId)++, 1, 0 };
        m6_frame(&g, ctx, inFlight, drawPicture, &p);
    }
}

static void waitReady(XrCtx* ctx, uint64_t* frameId) {
    for (int i = 0; i < 20; i++) {
        XrDepthInfo info;
        xrDepthGetInfo(ctx, &info);
        if (info.engineState == MLXR_DEPTH_READY) return;
        frames(ctx, 1, frameId, 0);
    }
}

// ---- pipeline ---------------------------------------------------------------------------

static void testPipeline(void) {
    expectRed = expectRedFor;
    XrCtx* ctx = newCtx(0, 1);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL);
    CHECK(ctx->stereoLive == 1);
    uint64_t fid = 0;
    waitReady(ctx, &fid);
    CHECK(fakeLive != NULL);
    if (fakeLive == NULL) {
        m6_ctx_free(ctx);
        return;
    }
    // Unlimited rate, frames kept two deep on the GPU: captures as often as
    // a buffer is free
    ctx->depthGov.target = 0;
    frames(ctx, 240, &fid, 2);
    // no more captures; the stage thread finishes what is queued, and the
    // newest map goes up
    ctx->depthGov.target = 1;
    frames(ctx, 1, &fid, 0);
    m6_idle(&g, ctx);
    for (int i = 0; i < 100; i++) {
        XrDepthInfo in;
        xrDepthGetInfo(ctx, &in);
        if (in.submitted + in.submitFailed >= in.captures) break;
        usleep(10000);
    }
    m6_frame(&g, ctx, 0, NULL, NULL);
    m6_idle(&g, ctx);
    XrDepthInfo info;
    xrDepthGetInfo(ctx, &info);
    printf("pipeline: %llu captures, %llu submitted, %llu uploads, %llu skipped (no buffer), %llu blocked, "
           "stage wait %.2f ms, submit %.2f ms\n",
           (unsigned long long)info.captures, (unsigned long long)info.submitted, (unsigned long long)info.uploads,
           (unsigned long long)info.skipsNoPair, (unsigned long long)info.uploadBlocked, info.stageWaitMsAvg,
           info.submitMsAvg);
    CHECK(info.captures > 60);
    CHECK(info.submitted == info.captures);
    CHECK(info.submitFailed == 0);
    CHECK(info.uploads > 30);
    CHECK(info.pairReuseBad == 0);
    CHECK(info.frameIdBackwards == 0);
    CHECK(fakeLive->contentBad == 0);
    CHECK(fakeLive->orderBad == 0);
    CHECK(fakeLive->submits == (long)info.submitted);
    CHECK(ctx->drawnEyes == 2);
    // The texture read now holds the newest map
    uint8_t* px = malloc((size_t)FAKE_W * FAKE_H * 4);
    m5_readback(&g, info.depthImage[info.readIndex], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, FAKE_W, FAKE_H, px);
    CHECK(px[3] == (uint8_t)((info.lastFrameId * 7) % 251 + 2));
    CHECK(px[(FAKE_W * FAKE_H - 1) * 4 + 3] == px[3]);
    free(px);
    // The rotation: the slot read is the last written, and the next one
    // differs from it
    CHECK(info.readIndex >= 0 && info.readIndex < DEPTH_TEX_COUNT);

    // Rate held: 10 maps/s asked over 2 s of frames at ~100 fps
    ctx->depthGov.target = 10;
    frames(ctx, 2, &fid, 0);
    CHECK(fakeLive->rate == 10);
    // the gate was counting a 1 s period: let it come round first
    for (int64_t t = nowNs(); nowNs() - t < 1100000000LL;) {
        frames(ctx, 1, &fid, 1);
        usleep(8000);
    }
    xrDepthGetInfo(ctx, &info);
    uint64_t before = info.captures;
    int64_t t0 = nowNs();
    while (nowNs() - t0 < 2000000000LL) {
        frames(ctx, 1, &fid, 1);
        usleep(8000);
    }
    m6_idle(&g, ctx);
    xrDepthGetInfo(ctx, &info);
    double perSec = (double)(info.captures - before) / ((nowNs() - t0) / 1e9);
    printf("pipeline: rate 10 held at %.1f captures/s\n", perSec);
    CHECK(perSec < 12.0);
    // Reaching the rate is a time budget: printed only with MLXR_SOFT_GPU=1
    // (lavapipe in CI draws the frames on the CPU)
    if (!m5_soft_gpu()) CHECK(perSec > 8.0);
    else if (perSec <= 8.0) printf("pipeline: under the rate (MLXR_SOFT_GPU=1, not failed)\n");
    CHECK(info.pairReuseBad == 0 && fakeLive->contentBad == 0 && fakeLive->orderBad == 0);

    char line[600];
    xrDepthStatsLine(ctx, line, sizeof(line));
    printf("stats line: %s\n", line);
    CHECK(strstr(line, "3d on") != NULL);
    xrDepthOverlay(ctx, line, sizeof(line));
    printf("overlay: %s\n", line);
    CHECK(strstr(line, "Depth") != NULL);
    m6_ctx_free(ctx);
    CHECK(fakeLive == NULL); // stopped at the end
    expectRed = NULL;
}

// ---- governor ----------------------------------------------------------------------------

static void testGovernor(void) {
    // xr_rate's decisions as the 3D uses them: the depth rate first
    DepthGovernor gov;
    depthGovernorStart(&gov, DEPTH_RATE_DEFAULT);
    int64_t t = 1000000000LL;
    CHECK(depthGovernorWindow(&gov, t, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(gov.target == 10);
    CHECK(depthGovernorWindow(&gov, t + 2000000000LL, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_HOLDING);
    CHECK(gov.target == 10);
    t += DEPTH_HOLD_NS + 1;
    CHECK(depthGovernorWindow(&gov, t, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    CHECK(gov.target == DEPTH_RATE_MIN);
    t += DEPTH_HOLD_NS + 1;
    // Only with the depth at its floor is it the display's turn
    CHECK(depthGovernorWindow(&gov, t, RATE_WINDOW_OVER, 1) == DEPTH_MOVE_DISPLAY);
    // With no model running, straight to the display
    DepthGovernor off;
    depthGovernorStart(&off, DEPTH_RATE_DEFAULT);
    CHECK(depthGovernorWindow(&off, t, RATE_WINDOW_OVER, 0) == DEPTH_MOVE_DISPLAY);
    CHECK(off.target == DEPTH_RATE_DEFAULT);
    // The display: never under 72 Hz with the warp on
    float rates[4] = { 60.0f, 72.0f, 90.0f, 120.0f };
    CHECK_NEAR(rateChoose(90.0f, rates, 4, 1, 90.0f, 12.5f), 72.0f, 0.01);
    CHECK_NEAR(rateChoose(90.0f, rates, 4, 1, 72.0f, 16.0f), 72.0f, 0.01);
    CHECK(rateStepDown(72.0f, rates, 4, RATE_FLOOR_HZ) == 0.0f);
    float frame[1] = { 90.0f };
    CHECK_NEAR(rateChoose(90.0f, frame, 1, 1, 90.0f, 20.0f), 90.0f, 0.01); // nothing lower offered
    // Held budget climbs back after the recovery wait, never past the
    // ceiling the failure set
    t += DEPTH_RECOVER_NS / 2;
    for (int i = 0; i < 40; i++) {
        t += RATE_WINDOW_NS;
        depthGovernorWindow(&gov, t, RATE_WINDOW_HELD, 1);
    }
    CHECK(gov.target >= DEPTH_RATE_MIN);
    CHECK(gov.target <= depthGovernorCeiling(&gov));

    // The target reaches the engine (xrDepthFrame)
    XrCtx* ctx = newCtx(0, 1);
    uint64_t fid = 0;
    waitReady(ctx, &fid);
    CHECK(fakeLive != NULL && fakeLive->rate == DEPTH_RATE_DEFAULT);
    CHECK(depthGovernorWindow(&ctx->depthGov, nowNs(), RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    frames(ctx, 1, &fid, 0);
    CHECK(fakeLive != NULL && fakeLive->rate == 10);
    XrDepthInfo info;
    xrDepthGetInfo(ctx, &info);
    CHECK(info.rateSet == 10);
    // A new preference starts the governor again at it
    setDepthRate(ctx, 30, "test");
    frames(ctx, 1, &fid, 0);
    CHECK(fakeLive != NULL && fakeLive->rate == 30);
    // The 3D switched off and on keeps the failed target and the cut (the same
    // model on the same display fails at the same rate); a display rate
    // change forgets them. Out of focus, so only the switch's own step runs.
    CHECK(depthGovernorWindow(&ctx->depthGov, nowNs(), RATE_WINDOW_OVER, 1) == DEPTH_MOVE_CUT);
    ctx->depthGov.failedTarget = 30;
    int cutTo = ctx->depthGov.target;
    XrSessionState stateWas = ctx->sessionState;
    ctx->sessionState = XR_SESSION_STATE_IDLE;
    ctx->refreshRateSupported = 1;
    ctx->rateAsked = 90.0f;
    ctx->rateWarpOn = 1;
    ctx->stereoLive = 0;
    displayFrameEnded(ctx);
    CHECK(ctx->rateWarpOn == 0);
    ctx->stereoLive = 1;
    displayFrameEnded(ctx);
    CHECK(ctx->rateWarpOn == 1);
    CHECK(ctx->depthGov.failedTarget == 30 && ctx->depthGov.target == cutTo);
    displayRateChanged(ctx, 90.0f, 120.0f);
    CHECK(ctx->depthGov.failedTarget == 0 && ctx->depthGov.target == ctx->depthGov.cap);
    ctx->refreshRateSupported = 0;
    ctx->sessionState = stateWas;
    m6_ctx_free(ctx);
}

// ---- load -----------------------------------------------------------------------------------

// The end of a frame that fills a window of frames at gpuMs
static void loadWindow(XrCtx* ctx, float gpuMs) {
    for (int i = 0; i < RATE_MIN_GPU_SAMPLES; i++) rateBudgetGpu(&ctx->rateBudget, (int64_t)(gpuMs * 1e6));
    ctx->rateBudget.startNs = nowNs() - RATE_WINDOW_NS;
    displayFrameEnded(ctx);
}

// From a room drawn whole or reduced, with nothing measured yet
static void loadFrom(XrCtx* ctx, int reduced) {
    ctx->roomReduced = reduced;
    ctx->roomPressure = 0;
    ctx->roomWait = (QualityWait){ 0 };
    rateBudgetStart(&ctx->rateBudget, nowNs(), 0);
}

// A window of whole frames, as xrWaitFrame paces them
static void pacedWindow(XrCtx* ctx, int64_t stepNs, int64_t periodNs, float gpuMs) {
    int count = (int)(RATE_WINDOW_NS / stepNs);
    if (ctx->lastDisplayTime == 0) ctx->lastDisplayTime = stepNs;
    for (int i = 0; i < count; i++) {
        XrFrameState state = { .type = XR_TYPE_FRAME_STATE, .predictedDisplayTime = ctx->lastDisplayTime + stepNs,
                               .predictedDisplayPeriod = periodNs };
        displayFrameBegun(ctx, &state);
        rateBudgetGpu(&ctx->rateBudget, (int64_t)(gpuMs * 1e6));
        if (i == count - 1) ctx->rateBudget.startNs = nowNs() - RATE_WINDOW_NS;
        displayFrameEnded(ctx);
    }
}

static float requestedHz;
static XRAPI_ATTR XrResult XRAPI_CALL fakeRequestRate(XrSession session, float hz) {
    (void)session;
    requestedHz = hz;
    return XR_SUCCESS;
}

// 144 Hz picked and accepted, with the 3D on
static XrCtx* on144(void) {
    static const float RATES[4] = { 72.0f, 90.0f, 120.0f, 144.0f };
    XrCtx* ctx = newCtx(0, 1);
    memcpy(ctx->displayRates, RATES, sizeof(RATES));
    ctx->displayRateCount = 4;
    ctx->pfnRequestDisplayRefreshRate = fakeRequestRate;
    requestedHz = 0.0f;
    ctx->roomAuto = 1;
    ctx->refreshRateSupported = 1;
    ctx->streamFps = 144;
    ctx->rateAsked = ctx->displayRate = 144.0f;
    ctx->rateConfirmed = 1;
    ctx->rateWarpOn = 1;
    loadFrom(ctx, 0);
    return ctx;
}

static void testHalfRate(void) {
    const int64_t P144 = 6944444;
    // Quick work at SteamVR's half rate, which can be one set there: fewer depth maps don't bring 144 back
    XrCtx* ctx = on144();
    for (int i = 0; i < 2 * RATE_OVER_WINDOWS; i++) pacedWindow(ctx, 2 * P144, 2 * P144, 5.0f);
    CHECK(ctx->roomReduced == 1);
    CHECK(ctx->depthGov.target == DEPTH_RATE_DEFAULT && ctx->depthGov.failedTarget == 0);
    // Refreshes missed at the display's own period are still a GPU kept busy
    for (int i = 0; i < RATE_OVER_WINDOWS; i++) pacedWindow(ctx, 2 * P144, P144, 5.0f);
    CHECK(ctx->depthGov.target == DEPTH_RATE_DEFAULT / 2);
    CHECK(requestedHz == 0.0f);
    m6_ctx_free(ctx);
    // With a PC pair there is no depth rate to spend first: nor does the display step down
    ctx = on144();
    ctx->stereoMode = DEPTH_MODE_SBS;
    for (int i = 0; i < 2 * RATE_OVER_WINDOWS; i++) pacedWindow(ctx, 2 * P144, 2 * P144, 5.0f);
    CHECK(ctx->roomReduced == 1 && requestedHz == 0.0f);
    for (int i = 0; i < RATE_OVER_WINDOWS; i++) pacedWindow(ctx, 2 * P144, P144, 5.0f);
    CHECK_NEAR(requestedHz, 120.0f, 0.01);
    m6_ctx_free(ctx);
}

// SteamVR refused the 144 picked and reports a stale 90, and the loop is at half rate from its first window on
static void testHalfRateUnderAStaleReport(void) {
    const int64_t P144 = 6944444;
    XrCtx* ctx = newCtx(0, 0);
    ctx->roomAuto = 1;
    ctx->refreshRateSupported = 1;
    ctx->displayRate = 90.0f;
    ctx->streamFps = 144;
    loadFrom(ctx, 0);
    // The frame timing is measured on the way: 72, no part of 90 and half of 144
    for (int i = 0; i < 8; i++) pacedWindow(ctx, 2 * P144, 2 * P144, 9.5f);
    CHECK(ctx->displayRateMeasured == 0.0f && xrGetDisplayRate(ctx) == 90.0f);
    CHECK_NEAR(ctx->rateMeasureSaid, 72.0f, 0.1);
    CHECK(ctx->roomReduced == 1);
    // Light enough now, but still at half rate: not back to full
    for (int i = 0; i < 6; i++) pacedWindow(ctx, 2 * P144, 2 * P144, 5.0f);
    CHECK(ctx->roomReduced == 1);
    // Match headset has no picked rate to go by
    ctx->streamFps = 0;
    loadFrom(ctx, 0);
    for (int i = 0; i < 4; i++) pacedWindow(ctx, 2 * P144, 2 * P144, 9.5f);
    CHECK(ctx->roomReduced == 0);
    m6_ctx_free(ctx);
    // A real 90 with the app at half rate stays 90
    ctx = newCtx(0, 0);
    ctx->refreshRateSupported = 1;
    ctx->displayRate = 90.0f;
    ctx->streamFps = 144;
    loadFrom(ctx, 0);
    for (int i = 0; i < 8; i++) pacedWindow(ctx, 22222222, 22222222, 9.5f);
    CHECK_NEAR(ctx->rateMeasureSaid, 45.0f, 0.1);
    CHECK(ctx->rateBudget.halfRate == 1);
    m6_ctx_free(ctx);
}

static void testLoad(void) {
    XrCtx* ctx = newCtx(0, 0);
    ctx->roomAuto = 1;
    // Match headset: no rate is asked for, and the display's own is what counts
    ctx->refreshRateSupported = 1;
    ctx->rateAsked = 0.0f;
    ctx->displayRate = 144.0f;
    loadFrom(ctx, 0);
    loadWindow(ctx, 8.0f);
    CHECK(ctx->roomReduced == 0);
    loadWindow(ctx, 8.0f);
    CHECK(ctx->roomReduced == 1);
    for (int i = 0; i < 4; i++) {
        CHECK(ctx->roomReduced == 1);
        loadWindow(ctx, 6.0f);
    }
    CHECK(ctx->roomReduced == 0);
    // Full didn't fit after all, so the next return waits longer, until the room is another one
    for (int i = 0; i < 2; i++) loadWindow(ctx, 8.0f);
    CHECK(ctx->roomReduced == 1 && ctx->roomWait.held == 2 * QUALITY_HELD_WINDOWS);
    resetDepthGovernor(ctx, "test");
    CHECK(ctx->roomReduced == 1 && ctx->roomWait.held == 0);
    // Out of focus nothing is judged
    ctx->sessionState = XR_SESSION_STATE_VISIBLE;
    loadFrom(ctx, 0);
    for (int i = 0; i < 4; i++) loadWindow(ctx, 8.0f);
    CHECK(ctx->roomReduced == 0);
    ctx->sessionState = XR_SESSION_STATE_FOCUSED;
    // The 3D switched: the budget starts again, and no rate is asked for (there is no entry point here)
    loadFrom(ctx, 0);
    ctx->rateWarpOn = 1;
    loadWindow(ctx, 8.0f);
    CHECK(ctx->rateWarpOn == 0 && ctx->rateAsked == 0.0f && ctx->rateBudget.settle == RATE_SETTLE_WINDOWS);
    // SteamVR refused the rate and reports a stale 90 on a display that measured 144
    ctx->displayRate = 90.0f;
    ctx->displayRateMeasured = 144.0f;
    loadFrom(ctx, 0);
    for (int i = 0; i < 2; i++) loadWindow(ctx, 9.0f);
    CHECK(ctx->roomReduced == 1);
    // and with 90 all there is, 9 ms fits
    ctx->displayRateMeasured = 0.0f;
    loadFrom(ctx, 0);
    for (int i = 0; i < 2; i++) loadWindow(ctx, 9.0f);
    CHECK(ctx->roomReduced == 0);
    // Asked for 144 and the asking over, with the display left on 90: judged there
    ctx->rateAsked = 144.0f;
    ctx->rateConfirmed = 1;
    ctx->rateMovedNs = 0;
    loadFrom(ctx, 1);
    for (int i = 0; i < 4; i++) loadWindow(ctx, 9.0f);
    CHECK(ctx->roomReduced == 0);
    // but not while the display may still go there
    ctx->rateMovedNs = nowNs();
    loadFrom(ctx, 1);
    for (int i = 0; i < 4; i++) loadWindow(ctx, 9.0f);
    CHECK(ctx->roomReduced == 1);
    ctx->rateMovedNs = 0;
    // No refresh rate extension: the frame loop's period
    ctx->refreshRateSupported = 0;
    ctx->rateAsked = 0.0f;
    ctx->displayRate = 0.0f;
    ctx->displayPeriodNs = 6944444;
    loadFrom(ctx, 0);
    for (int i = 0; i < 2; i++) loadWindow(ctx, 8.0f);
    CHECK(ctx->roomReduced == 1);
    m6_ctx_free(ctx);
}

// ---- settings -------------------------------------------------------------------------------

static void testSettings(void) {
    char path[300];
    snprintf(path, sizeof(path), "%s/config.ini", assets);
    Settings s;
    settings_defaults(&s);
    // upstream's defaults: ZipDepth (native: ZipDepth Full, on ncnn's GPU,
    // fp16 where the driver has it), its own 0.6 %, convergence 50, the 3D
    // on (native: remembered as it was last left)
    CHECK(s.depth_source == DEPTH_SOURCE_FULL && s.separation == -1 && s.convergence == -1 && s.stereo == 1);
    CHECK(settings_separation_units(&s) == 6);
    // ZipDepth's own pair whichever source is in force, Light's too
    s.depth_source = 1;
    CHECK(settings_separation_units(&s) == 6);
    s.depth_source = DEPTH_SOURCE_LIGHT;
    CHECK(settings_separation_units(&s) == 6);
    s.depth_source = 0;
    CHECK(settings_separation_units(&s) == 6);
    // round trip of every 3D row
    s.depth_source = 4;
    s.stereo = 1;
    s.separation = 4;
    s.convergence = 35;
    s.depth_rate = 15;
    CHECK(settings_save(&s, path) == 0);
    Settings back;
    settings_defaults(&back);
    CHECK(settings_load(&back, path, NULL) == 0);
    CHECK(back.depth_source == 4 && back.stereo == 1 && back.separation == 4 && back.convergence == 35
          && back.depth_rate == 15);
    CHECK(settings_equal(&s, &back));
    FILE* f = fopen(path, "r");
    static char text[65536]; // the whole config.ini, which grows with every setting
    text[0] = '\0';
    if (f) {
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        text[n] = '\0';
        fclose(f);
    }
    CHECK(strstr(text, "\ndepth_source = blob") != NULL);   // not the default: written live
    CHECK(strstr(text, "stereo = true") != NULL);
    unlink(path);

    // into the context
    back.depth_source = DEPTH_SOURCE_FULL;
    XrCtx* ctx = m6_ctx(&g, &FAKE, assets, &back);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_512x288);
    CHECK(ctx->stereoLive == 1);
    CHECK_NEAR(ctx->separationPref, 0.004, 1e-6);
    CHECK_NEAR(ctx->convergence, 0.35, 1e-6);
    CHECK(cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SEPARATION));
    // a preset: Strong writes its separation and brings the 3D on
    float out[IN_SLOTS];
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    ctx->stereoLive = 0;
    cogApplyCell(ctx, COG_TAB_3D, COG_ROW3D_PRESET, COG_PRESET_STRONG, out);
    CHECK(ctx->stereoLive == 1);
    CHECK((int)out[IN_SETTING] == SETTING_SEPARATION);
    CHECK((int)out[IN_SETTING_VALUE] == ctx->presetUnits[COG_PRESET_STRONG]);
    CHECK(xrStoreSetting(ctx, &back, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]) == 1);
    CHECK(back.separation == ctx->presetUnits[COG_PRESET_STRONG]);
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_PRESET) == COG_PRESET_STRONG);
    // the depth track, live: the panel's separation wins over the preference
    ctx->separationPref = 0.002f;
    cogApplySlider(ctx, COG_TAB_3D, COG_ROW3D_SEPARATION, 0.5f);
    xrDepthFrame(ctx);
    CHECK(ctx->panelSeparation >= 0.0f);
    CHECK_NEAR(ctx->separationCurrent, ctx->panelSeparation, 1e-6);
    ctx->cogDragSlider = COG_ROW3D_SEPARATION;
    ctx->cogDragFace = COG_TAB_3D;
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    cogDragEnded(ctx, out);
    CHECK((int)out[IN_SETTING] == SETTING_SEPARATION);
    CHECK(xrStoreSetting(ctx, &back, SETTING_SEPARATION, (int)out[IN_SETTING_VALUE]) >= 0);
    CHECK(back.separation == separationUnits(ctx->separationCurrent));
    // the convergence track
    cogApplySlider(ctx, COG_TAB_3D, COG_ROW3D_CONVERGENCE, 0.8f);
    ctx->cogDragSlider = COG_ROW3D_CONVERGENCE;
    ctx->cogDragFace = COG_TAB_3D;
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    cogDragEnded(ctx, out);
    CHECK((int)out[IN_SETTING] == SETTING_CONVERGENCE);
    xrStoreSetting(ctx, &back, SETTING_CONVERGENCE, (int)out[IN_SETTING_VALUE]);
    CHECK(back.convergence == (int)lroundf(ctx->convergence * 100.0f));
    // reset goes back to the model's own
    xrStoreSetting(ctx, &back, SETTING_RESET_3D, 0);
    CHECK(back.separation == -1 && back.convergence == -1);
    m6_ctx_free(ctx);

    // ZipDepth's own pair; off; a test pattern; a model missing; no engine
    Settings m;
    settings_defaults(&m);
    m.depth_source = 0;
    ctx = m6_ctx(&g, &FAKE, assets, &m);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_512x288);
    CHECK_NEAR(ctx->separationPref, 0.006, 1e-6);
    CHECK(ctx->stereoLive == 1);   // the 3D on by default
    m6_ctx_free(ctx);
    m.depth_source = 1;
    ctx = m6_ctx(&g, &FAKE, assets, &m);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF);
    CHECK(!cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SEPARATION));
    CHECK(strcmp(ctx->depthReason, ui_str(UIS_THREE_D_OFF_IN_SETTINGS)) == 0);
    m6_ctx_free(ctx);
    m.depth_source = 4;
    m.stereo = 1;
    ctx = m6_ctx(&g, &FAKE, assets, &m);
    CHECK(ctx->stereoMode == DEPTH_MODE_BLOB && ctx->stereoLive == 1);
    uint64_t fid = 0;
    frames(ctx, 2, &fid, 0);
    CHECK(ctx->drawnEyes == 2);
    m6_ctx_free(ctx);
    m.depth_source = 0;
    ctx = m6_ctx(&g, &FAKE, "/nonexistent", &m);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF);
    CHECK(strcmp(ctx->depthReason, ui_str(UIS_NATIVE_3D_NO_MODEL)) == 0);
    m6_ctx_free(ctx);
    ctx = m6_ctx(&g, NULL, assets, &m);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF);
    m6_ctx_free(ctx);
}

// ---- params --------------------------------------------------------------------------------

// Native (lane wave5-depth, PLAN 5.x): the 3D's tuning keys that only config.ini
// and the flat launcher carry, through the file into the context and on to
// the engine and the passes; at their defaults everything is as it was
static void testParams(void) {
    char path[300];
    snprintf(path, sizeof(path), "%s/config.ini", assets);
    Settings s;
    settings_defaults(&s);
    // 5.1 Edge: 0 is upstream's upsample (sigma 0.25, no snap)
    CHECK(s.edge_sharpness == EDGE_SHARPNESS_DEFAULT && EDGE_SHARPNESS_DEFAULT == 0);
    XrCtx* ctx = m6_ctx(&g, &FAKE, assets, &s);
    CHECK(ctx->upsampleSigmaR == 0.25f && ctx->depthSharp == 0.0f);
    // 5.2: the hole fill is on (MLXR_HOLE_FILL=0 is the way back)
    CHECK(ctx->holeFill == 1 || getenv("MLXR_HOLE_FILL") != NULL);
    m6_ctx_free(ctx);
    s.edge_sharpness = 60;
    CHECK(settings_save(&s, path) == 0);
    Settings back;
    settings_defaults(&back);
    CHECK(settings_load(&back, path, NULL) == 0);
    CHECK(back.edge_sharpness == 60);
    unlink(path);
    ctx = m6_ctx(&g, &FAKE, assets, &back);
    CHECK_NEAR(ctx->upsampleSigmaR, 0.16, 1e-6);
    CHECK_NEAR(ctx->depthSharp, 0.6, 1e-6);
    m6_ctx_free(ctx);
    Settings bad;
    settings_defaults(&bad);
    settings_from_text(&bad, "[3d]\nedge_sharpness = 400\nmotion_reset = 99\n", NULL);
    CHECK(bad.edge_sharpness == EDGE_SHARPNESS_MAX);
    CHECK(bad.motion_reset == MOTION_RESET_MAX);

    // 5.4 Motion reset: off by default, so the engine averages as upstream's
    settings_defaults(&s);
    CHECK(s.motion_reset == MOTION_RESET_DEFAULT && MOTION_RESET_DEFAULT == 0);
    ctx = m6_ctx(&g, &FAKE, assets, &s);
    uint64_t fid = 0;
    waitReady(ctx, &fid);
    CHECK(fakeLive != NULL && fakeLive->params.motion == 0.0f && fakeLive->params.tauMs == DEPTH_TAU_DEFAULT_MS);
    m6_ctx_free(ctx);
    // set: the engine starts with it, and a change reaches it at the next frame
    s.motion_reset = 12;
    ctx = m6_ctx(&g, &FAKE, assets, &s);
    CHECK_NEAR(ctx->depthMotion, 0.12, 1e-6);
    fid = 0;
    waitReady(ctx, &fid);
    CHECK(fakeLive != NULL);
    if (fakeLive != NULL) {
        CHECK_NEAR(fakeLive->params.motion, 0.12, 1e-6);
        int calls = fakeLive->paramsCalls;
        frames(ctx, 1, &fid, 0);
        CHECK(fakeLive->paramsCalls == calls);   // nothing changed, nothing sent
        ctx->depthMotion = 0.2f;
        frames(ctx, 1, &fid, 0);
        CHECK(fakeLive->paramsCalls == calls + 1);
        CHECK_NEAR(fakeLive->params.motion, 0.2, 1e-6);
        CHECK_NEAR(fakeLive->params.convergence, ctx->convergence, 1e-6);
    }
    m6_ctx_free(ctx);

    // Steady depth: off by default, on from config.ini, and a change reaches the engine
    settings_defaults(&s);
    CHECK(s.steady_depth == 0);
    settings_from_text(&s, "[3d]\nsteady_depth = true\n", NULL);
    CHECK(s.steady_depth == 1);
    ctx = m6_ctx(&g, &FAKE, assets, &s);
    fid = 0;
    waitReady(ctx, &fid);
    CHECK(fakeLive != NULL && fakeLive->params.steady == 1);
    if (fakeLive != NULL) {
        // from the 3D tab's row, on the engine running (lane depth3d-160)
        MlxrDepthEngine* running = fakeLive;
        CHECK(cogApplyOption(ctx, COG_OPTION_STEADY_DEPTH, 0) == SETTING_STEADY_DEPTH);
        frames(ctx, 1, &fid, 0);
        CHECK(fakeLive == running && fakeLive->params.steady == 0);
        cogApplyOption(ctx, COG_OPTION_STEADY_DEPTH, 1);
        frames(ctx, 1, &fid, 0);
        CHECK(fakeLive == running && fakeLive->params.steady == 1);
    }
    m6_ctx_free(ctx);

    // 5.6 Depth scale: 100 and 100, the map as made
    settings_defaults(&s);
    CHECK(s.depth_scale == DEPTH_SCALE_DEFAULT && s.depth_global == DEPTH_SCALE_DEFAULT && DEPTH_SCALE_DEFAULT == 100);
    ctx = m6_ctx(&g, &FAKE, assets, &s);
    fid = 0;
    waitReady(ctx, &fid);
    CHECK(fakeLive != NULL && fakeLive->params.global == 1.0f && fakeLive->params.local == 1.0f);
    m6_ctx_free(ctx);
    s.depth_scale = 150;
    s.depth_global = 80;
    CHECK(settings_save(&s, path) == 0);
    settings_defaults(&back);
    CHECK(settings_load(&back, path, NULL) == 0);
    unlink(path);
    CHECK(back.depth_scale == 150 && back.depth_global == 80);
    ctx = m6_ctx(&g, &FAKE, assets, &back);
    CHECK_NEAR(ctx->depthLocal, 1.5, 1e-6);
    CHECK_NEAR(ctx->depthGlobal, 0.8, 1e-6);
    fid = 0;
    waitReady(ctx, &fid);
    CHECK(fakeLive != NULL);
    if (fakeLive != NULL) {
        CHECK_NEAR(fakeLive->params.local, 1.5, 1e-6);
        CHECK_NEAR(fakeLive->params.global, 0.8, 1e-6);
        ctx->depthLocal = 0.5f;
        frames(ctx, 1, &fid, 0);
        CHECK_NEAR(fakeLive->params.local, 0.5, 1e-6);
    }
    m6_ctx_free(ctx);
    settings_defaults(&bad);
    settings_from_text(&bad, "[3d]\ndepth_scale = 900\ndepth_global = -4\n", NULL);
    CHECK(bad.depth_scale == DEPTH_SCALE_MAX && bad.depth_global == DEPTH_SCALE_MIN);

    // 5.5 the model's threads: 2 as upstream's CPU route, else as set (the
    // variable, when the environment has it, wins over both)
    if (getenv("MLXR_DEPTH_THREADS") == NULL) {
        settings_defaults(&s);
        CHECK(s.depth_threads == DEPTH_THREADS_DEFAULT && DEPTH_THREADS_DEFAULT == 2);
        ctx = m6_ctx(&g, &FAKE, assets, &s);
        fid = 0;
        waitReady(ctx, &fid);
        CHECK(fakeLive != NULL && fakeLive->threads == 2);
        m6_ctx_free(ctx);
        s.depth_threads = 3;
        ctx = m6_ctx(&g, &FAKE, assets, &s);
        fid = 0;
        waitReady(ctx, &fid);
        CHECK(fakeLive != NULL && fakeLive->threads == 3);
        m6_ctx_free(ctx);
    }
    settings_defaults(&bad);
    settings_from_text(&bad, "[debug]\ndepth_threads = 16\n", NULL);
    CHECK(bad.depth_threads == DEPTH_THREADS_MAX);
}

// ---- states --------------------------------------------------------------------------------

// 3D Eye Balance (native, lane wave3-visual): how the warp's per eye
// disparity is shared. Even, the left eye is shifted by one separation and the
// right by minus one. At a balance b the left is 1 + b separations and the
// right is -(1 - b), so the two always differ by two separations, and the
// window the searches reach over is sized for the larger.
static void testEyeBalance(void) {
    expectRed = expectRedFor;
    XrCtx* ctx = newCtx(0, 1);
    uint64_t fid = 0;
    waitReady(ctx, &fid);
    for (int i = 0; i < 60 && ctx->drawnEyes != 2; i++) {
        frames(ctx, 1, &fid, 0);
        usleep(5000);
    }
    CHECK(ctx->drawnEyes == 2);
    CHECK(ctx->eyeBalance == 0.0f);
    frames(ctx, 1, &fid, 0);
    CHECK(lastDraw.eyes == 2);
    float sep = ctx->separationCurrent;
    CHECK(sep > 0.0f);
    CHECK_NEAR(lastDraw.eye[0].disparity, sep, 1e-7);
    CHECK_NEAR(lastDraw.eye[1].disparity, -sep, 1e-7);
    float even = lastDraw.eye[0].dispTexels;
    CHECK(even > 0.0f && lastDraw.eye[1].dispTexels == even);
    static const float BALANCES[] = { 0.5f, -0.5f, 1.0f, -1.0f, 0.25f };
    for (size_t i = 0; i < sizeof(BALANCES) / sizeof(BALANCES[0]); i++) {
        float b = BALANCES[i];
        ctx->eyeBalance = b;
        frames(ctx, 1, &fid, 0);
        CHECK(lastDraw.eyes == 2);
        CHECK_NEAR(lastDraw.eye[0].disparity, sep * (1.0f + b), 1e-6);
        CHECK_NEAR(lastDraw.eye[1].disparity, -sep * (1.0f - b), 1e-6);
        // the total between the eyes is the same at every balance
        CHECK_NEAR(lastDraw.eye[0].disparity - lastDraw.eye[1].disparity, 2.0 * sep, 1e-6);
        // the larger share sizes the search window, the same for both eyes
        CHECK_NEAR(lastDraw.eye[0].dispTexels, even * (1.0f + fabsf(b)), even * 1e-5);
        CHECK(lastDraw.eye[1].dispTexels == lastDraw.eye[0].dispTexels);
    }
    // all the way: the other eye is the picture as streamed
    ctx->eyeBalance = 1.0f;
    frames(ctx, 1, &fid, 0);
    CHECK_NEAR(lastDraw.eye[0].disparity, 2.0 * sep, 1e-6);
    CHECK(lastDraw.eye[1].disparity == 0.0f || lastDraw.eye[1].disparity == -0.0f);
    ctx->eyeBalance = -1.0f;
    frames(ctx, 1, &fid, 0);
    CHECK(lastDraw.eye[0].disparity == 0.0f);
    CHECK_NEAR(lastDraw.eye[1].disparity, -2.0 * sep, 1e-6);
    // and back to even
    ctx->eyeBalance = 0.0f;
    frames(ctx, 1, &fid, 0);
    CHECK_NEAR(lastDraw.eye[0].disparity, sep, 1e-7);
    CHECK_NEAR(lastDraw.eye[1].disparity, -sep, 1e-7);
    CHECK(lastDraw.eye[0].dispTexels == even);
    m6_ctx_free(ctx);
}

static void testStates(void) {
    int starts = fakeStarts;
    XrCtx* ctx = newCtx(0, 0);
    uint64_t fid = 0;
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->stereoLive == 0);
    frames(ctx, 5, &fid, 0);
    // Never on, never started
    CHECK(fakeStarts == starts);
    CHECK(ctx->drawnEyes == 1);
    XrDepthInfo info;
    xrDepthGetInfo(ctx, &info);
    CHECK(info.engineState == -1);
    // First on: started, loading (flat meanwhile), then ready
    setStereoLive(ctx, 1, "test");
    CHECK(ctx->stereoWaiting == 1);
    frames(ctx, 1, &fid, 0);
    CHECK(fakeStarts == starts + 1);
    xrDepthGetInfo(ctx, &info);
    CHECK(info.engineState == MLXR_DEPTH_LOADING);
    CHECK(ctx->drawnEyes == 1);
    waitReady(ctx, &fid);
    for (int i = 0; i < 30 && ctx->drawnEyes != 2; i++) {
        frames(ctx, 1, &fid, 0);
        usleep(5000);
    }
    CHECK(ctx->drawnEyes == 2);
    CHECK(ctx->stereoWaiting == 0);
    // Off: flat, captures stop, the model idle
    setStereoLive(ctx, 0, "test");
    frames(ctx, 2, &fid, 0);
    xrDepthGetInfo(ctx, &info);
    uint64_t caps = info.captures;
    frames(ctx, 10, &fid, 0);
    xrDepthGetInfo(ctx, &info);
    CHECK(info.captures == caps);
    CHECK(ctx->drawnEyes == 1);
    char line[600];
    xrDepthOverlay(ctx, line, sizeof(line));
    CHECK(strstr(line, "off") != NULL);
    // Back on: reset, a capture at once, flat until a fresh map
    int resets = fakeLive != NULL ? fakeLive->resets : -1;
    setStereoLive(ctx, 1, "test");
    CHECK(ctx->stereoWaiting == 1);
    frames(ctx, 1, &fid, 0);
    CHECK(fakeLive != NULL && fakeLive->resets == resets + 1);
    xrDepthGetInfo(ctx, &info);
    CHECK(info.captures == caps + 1);
    CHECK(ctx->drawnEyes == 1);
    for (int i = 0; i < 30 && ctx->stereoWaiting; i++) {
        usleep(5000);
        frames(ctx, 1, &fid, 0);
    }
    CHECK(ctx->stereoWaiting == 0);
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->drawnEyes == 2);
    CHECK(fakeStarts == starts + 1); // the same engine all along

    // Nothing for the model to do, its memory handed back once each time: the 3D off, a pair from the PC, and
    // an app's look without depth
    xrDepthTrimNs = 20000000LL;
    int trims = fakeTrims;
    frames(ctx, 1, &fid, 0);
    usleep(30000);
    frames(ctx, 2, &fid, 0);
    CHECK(fakeTrims == trims);
    for (int way = 0; way < 3; way++) {
        if (way == 0) setStereoLive(ctx, 0, "test");
        else if (way == 1) CHECK(xrDepthSetSource(ctx, STEREO_SOURCE_SBS) == 1 && ctx->stereoLive == 1);
        else ctx->stereoMode = DEPTH_MODE_OFF;
        frames(ctx, 1, &fid, 0);
        CHECK(fakeTrims == trims + way);
        usleep(30000);
        frames(ctx, 3, &fid, 0);
        CHECK(fakeTrims == trims + way + 1);
        if (way == 1) CHECK(xrDepthSetSource(ctx, STEREO_SOURCE_DEPTH) == 1);
        ctx->stereoMode = DEPTH_MODE_MODEL;
        setStereoLive(ctx, 1, "test");
        frames(ctx, 1, &fid, 0);
        CHECK(fakeTrims == trims + way + 1 && fakeStarts == starts + 1);
    }
    xrDepthTrimNs = 30000000000LL;
    m6_ctx_free(ctx);

    // FAILED: flat, a toast, the switch put away, never again this session
    fakeFailNext = 1;
    ctx = newCtx(0, 1);
    ctx->stereoButtonReady = 1;
    int notices = ctx->notices.count;
    frames(ctx, 3, &fid, 0);
    CHECK(ctx->depthFailed == 1);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF && ctx->stereoLive == 0);
    CHECK(ctx->stereoButtonReady == 0);
    CHECK(atomic_load(&ctx->depthGaveUp) == 1);
    CHECK(ctx->notices.count == notices + 1);
    CHECK(strcmp(ctx->depthReason, ui_str(UIS_NATIVE_3D_FAILED)) == 0);
    CHECK(ctx->drawnEyes == 1);
    setStereoLive(ctx, 1, "test");
    frames(ctx, 2, &fid, 0);
    CHECK(ctx->stereoLive == 0 && ctx->drawnEyes == 1);
    xrDepthStatsLine(ctx, line, sizeof(line));
    CHECK(strstr(line, "failed") != NULL);
    // The setting stays as the user left it, and a pair from the PC picked after it has a switch of its own
    Settings file;
    settings_defaults(&file);
    file.stereo = 1;
    CHECK(xrDepthStoreSwitch(ctx, &file, 0) == 0 && file.stereo == 1);
    CHECK(xrDepthSetSource(ctx, STEREO_SOURCE_SBS) == 1 && ctx->stereoLive == 1);
    CHECK(xrDepthStoreSwitch(ctx, &file, 0) == 0 && file.stereo == 1);
    setStereoLive(ctx, 0, "test");
    CHECK(xrDepthStoreSwitch(ctx, &file, 1) == 0 && file.stereo == 1);   // the heat guard's doing
    CHECK(xrDepthStoreSwitch(ctx, &file, 0) == 1 && file.stereo == 0);
    m6_ctx_free(ctx);
    // The depth thread never starts: the same
    fakeNullNext = 1;
    ctx = newCtx(0, 1);
    frames(ctx, 2, &fid, 0);
    CHECK(ctx->depthFailed == 1 && ctx->stereoMode == DEPTH_MODE_OFF);
    m6_ctx_free(ctx);
}



// ---- still ----------------------------------------------------------------------------------

// The session's loop over a picture that stands still: it is drawn when warpRedraw asks (videoStale)
static int stillDraws;
static uint64_t stillMap;   // the frame the map it was last drawn with is of
static void drawStill(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    if (!ctx->warpRedraw) return;
    drawPicture(ctx, cmd, user);
    ctx->warpRedraw = 0;
    stillDraws++;
    XrDepthInfo info;
    xrDepthGetInfo(ctx, &info);
    stillMap = info.lastFrameId;
}

static void stillFor(XrCtx* ctx, uint64_t held, int ms) {
    for (int64_t t = nowNs(); nowNs() - t < ms * 1000000LL;) {
        Pic p = { held, 0, 0 };
        m6_frame(&g, ctx, 0, drawStill, &p);
        usleep(4000);
    }
}

// A redraw that comes to nothing: asked for, and the picture not warped by it
static void dropStill(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    (void)cmd;
    (void)user;
    stillDraws += ctx->warpRedraw;
    ctx->warpRedraw = 0;
}

static void testStill(void) {
    // One frame, and the model comes up after it
    XrCtx* ctx = newCtx(0, 1);
    uint64_t fid = 0;
    frames(ctx, 1, &fid, 0);
    ctx->warpRedraw = 0;
    CHECK(ctx->drawnEyes == 1);
    stillFor(ctx, 0, 500);
    CHECK(ctx->drawnEyes == 2 && stillMap == 0);
    // A stream, and its last frame comes right after a capture: too soon for the rate
    ctx->depthGov.target = 1;
    XrDepthInfo info;
    xrDepthGetInfo(ctx, &info);
    uint64_t caps = info.captures;
    fid = 1;
    for (int64_t t = nowNs(); nowNs() - t < 5000000000LL && info.captures == caps;) {
        frames(ctx, 1, &fid, 0);
        xrDepthGetInfo(ctx, &info);
        usleep(2000);
    }
    CHECK(info.captures == caps + 1);
    frames(ctx, 1, &fid, 0);
    int64_t last = nowNs();
    ctx->warpRedraw = 0;
    uint64_t held = fid - 1;
    xrDepthGetInfo(ctx, &info);
    CHECK(info.captures == caps + 1);
    // Still for a moment is nothing yet; then one capture, one draw for it and one with its map, and no more
    stillDraws = 0;
    stillFor(ctx, held, 30);
    if (nowNs() - last < 90000000LL) CHECK(stillDraws == 0);
    stillFor(ctx, held, 600);
    xrDepthGetInfo(ctx, &info);
    CHECK(info.captures == caps + 2 && info.lastFrameId == held);
    CHECK(stillDraws == 2 && stillMap == held && ctx->warpRedraw == 0);
    // Its map is asked to be drawn once, also when nothing comes of it
    ctx->depthGov.target = 1000;
    xrDepthGetInfo(ctx, &info);
    caps = info.captures;
    for (int64_t t = nowNs(); nowNs() - t < 5000000000LL && info.captures == caps;) {
        frames(ctx, 1, &fid, 0);
        xrDepthGetInfo(ctx, &info);
        usleep(2000);
    }
    CHECK(info.captures == caps + 1);
    ctx->warpRedraw = 0;
    stillDraws = 0;
    for (int64_t t = nowNs(); nowNs() - t < 400000000LL;) {
        m6_frame(&g, ctx, 0, dropStill, NULL);
        usleep(4000);
    }
    xrDepthGetInfo(ctx, &info);
    CHECK(info.captures == caps + 1 && info.lastFrameId == fid - 1);
    CHECK(stillDraws == 1);
    // With the 3D off it is left alone
    setStereoLive(ctx, 0, "test");
    stillFor(ctx, held, 20);
    stillDraws = 0;
    stillFor(ctx, held, 250);
    CHECK(stillDraws == 0);
    m6_ctx_free(ctx);
}

// ---- sbs (PLAN 4.3) ------------------------------------------------------------------------

static void sourceCell(XrCtx* ctx, int source, float* out) {
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    cogApplyCell(ctx, COG_TAB_3D, COG_ROW3D_SOURCE, source, out);
}

static void testSbs(void) {
    int starts = fakeStarts;
    Settings s;
    settings_defaults(&s);
    s.stereo_source = STEREO_SOURCE_SBS;
    s.stereo = 1;
    XrCtx* ctx = m6_ctx(&g, &FAKE, assets, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_SBS && ctx->stereoLive == 1);
    CHECK(ctx->depthModeSet == DEPTH_MODE_MODEL && ctx->stereoSource == STEREO_SOURCE_SBS && ctx->sbsFull == 0);
    uint64_t fid = 0;
    frames(ctx, 5, &fid, 0);
    // No model, no capture, no depth pass: both eyes, each its own half
    CHECK(fakeStarts == starts);
    XrDepthInfo info;
    xrDepthGetInfo(ctx, &info);
    CHECK(info.engineState == -1 && info.captures == 0);
    CHECK(info.upsampleImage == VK_NULL_HANDLE && info.offsetImage == VK_NULL_HANDLE);
    CHECK(info.downscaleImage == VK_NULL_HANDLE);
    CHECK(ctx->drawnEyes == 2);
    CHECK(lastDraw.eyes == 2 && !lastDraw.upsampled && !lastDraw.occluded);
    for (int e = 0; e < 2; e++) {
        CHECK(lastDraw.eye[e].split == MLXR_SPLIT_SBS && lastDraw.eye[e].half == e && lastDraw.eye[e].eye == e);
        CHECK(lastDraw.eye[e].depth == VK_NULL_HANDLE && lastDraw.eye[e].offsets == VK_NULL_HANDLE);
        CHECK(lastDraw.eye[e].disparity == 0.0f && !lastDraw.eye[e].occlusion && !lastDraw.eye[e].showDepth);
    }
    // Convergence 0.5 is the pair as drawn; above it the halves move apart
    CHECK_NEAR(lastDraw.eye[0].shift, 0.0, 1e-6);
    CHECK_NEAR(xrDepthSbsShift(0.5f), 0.0, 1e-6);
    CHECK_NEAR(xrDepthSbsShift(1.0f), SBS_SHIFT_MAX, 1e-6);
    CHECK_NEAR(xrDepthSbsShift(0.0f), -SBS_SHIFT_MAX, 1e-6);
    float out[IN_SLOTS];
    cogApplySlider(ctx, COG_TAB_3D, COG_ROW3D_CONVERGENCE, cogRunU(0.75f));
    frames(ctx, 1, &fid, 0);
    CHECK(lastDraw.eye[0].shift > 0.0f && lastDraw.eye[1].shift < 0.0f);
    CHECK_NEAR(lastDraw.eye[0].shift, xrDepthSbsShift(ctx->convergence), 1e-6);
    CHECK_NEAR(lastDraw.eye[1].shift, -lastDraw.eye[0].shift, 1e-6);
    // Native (lane depth3d-160): Swap eyes, a pair with the right eye first: each eye the other half, moved the same way
    CHECK(cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SWAP) && !cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_STEADY));
    float wasShift = lastDraw.eye[0].shift;
    CHECK(ctx->warpRedraw == 0 && cogApplyOption(ctx, COG_OPTION_SWAP_EYES, 1) == SETTING_SWAP_EYES);
    CHECK(ctx->warpRedraw == 1);   // a picture standing still is drawn again
    frames(ctx, 1, &fid, 0);
    CHECK(lastDraw.eye[0].half == 1 && lastDraw.eye[1].half == 0 && lastDraw.eye[0].eye == 0 && lastDraw.eye[1].eye == 1);
    CHECK_NEAR(lastDraw.eye[0].shift, wasShift, 1e-6);
    CHECK(cogOptionValue(ctx, COG_OPTION_SWAP_EYES, 0) == 1);
    cogApplyOption(ctx, COG_OPTION_SWAP_EYES, 0);
    frames(ctx, 1, &fid, 0);
    CHECK(lastDraw.eye[0].half == 0 && lastDraw.eye[1].half == 1);
    // The rows: nothing for the preset and depth rows to set
    CHECK(!cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_PRESET) && !cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SEPARATION));
    CHECK(cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_CONVERGENCE) && cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SWITCH));
    CHECK(cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SOURCE));
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_SOURCE) == STEREO_SOURCE_SBS);
    CHECK(cogRowCells(COG_TAB_3D, COG_ROW3D_SOURCE) == COG_SOURCE_CELLS && !cogRowIsTrack(COG_TAB_3D, COG_ROW3D_SOURCE));
    CHECK(barStereoCell(ctx->stereoSource, 1) == BTN_CELL_STEREO_SBS && barStereoCell(ctx->stereoSource, 0) == BTN_CELL_STEREO);
    // Off: the PC's whole picture, flat (native, lane picture-160: it was the left eye's half alone)
    setStereoLive(ctx, 0, "test");
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->drawnEyes == 1 && lastDraw.eyes == 1);
    CHECK(lastDraw.eye[0].split == MLXR_SPLIT_NONE && lastDraw.eye[0].half == 0 && lastDraw.eye[0].shift == 0.0f);
    for (int full = 0; full < 2; full++) {
        // a half size pair and a full size one: the frame as sent, and the pointer where it points on the desktop
        int fw = full ? 3840 : 1920, ow = 0, oh = 0;
        ctx->sbsFull = full;
        xrDepthPictureSize(ctx, fw, 1080, &ow, &oh);
        CHECK(ow == fw && oh == 1080);
        xrDepthPairShape(ctx, fw, 1080, &ow, &oh);
        CHECK(ow == 1920 && oh == 1080);   // the screen's Size is kept for the eye's picture either way
        float ou = 0.75f, ov = 0.4f;
        xrDepthPointerUv(ctx, &ou, &ov);
        CHECK_NEAR(ou, 0.75, 1e-6);
        CHECK_NEAR(ov, 0.4, 1e-6);
    }
    ctx->sbsFull = 0;
    setStereoLive(ctx, 1, "test");
    // the pointer stays with the picture on the screen until the new one is drawn
    {
        float ou = 0.75f, ov = 0.4f;
        xrDepthPointerUv(ctx, &ou, &ov);
        CHECK_NEAR(ou, 0.75, 1e-6);
    }
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->drawnEyes == 2);
    // The picture: a half size pair keeps the frame's shape, a full size one
    // is one eye's half; the pointer goes to the left eye's half
    int pw = 0, ph = 0;
    xrDepthPictureSize(ctx, 1920, 1080, &pw, &ph);
    CHECK(pw == 1920 && ph == 1080);
    ctx->sbsFull = 1;
    xrDepthPictureSize(ctx, 3840, 1080, &pw, &ph);
    CHECK(pw == 1920 && ph == 1080);
    float pu = 0.5f, pv = 0.4f;
    xrDepthPointerUv(ctx, &pu, &pv);
    CHECK_NEAR(pu, 0.25, 1e-6);
    CHECK_NEAR(pv, 0.4, 1e-6);
    // No letterbox detection on a pair
    ctx->ambiBarDetect = 1;
    CHECK(!ambiBarDetectOn(ctx));
    char line[600];
    xrDepthStatsLine(ctx, line, sizeof(line));
    printf("stats line: %s\n", line);
    CHECK(strstr(line, "host-rendered") != NULL && strstr(line, "side by side, full size") != NULL);
    xrDepthOverlay(ctx, line, sizeof(line));
    CHECK(strstr(line, "from the PC") != NULL);

    // Top-bottom from the row: at once, and stored
    sourceCell(ctx, STEREO_SOURCE_TB, out);
    CHECK((int)out[IN_SETTING] == SETTING_STEREO_SOURCE && (int)out[IN_SETTING_VALUE] == STEREO_SOURCE_TB);
    Settings back = s;
    CHECK(xrStoreSetting(ctx, &back, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]) == 1);
    CHECK(back.stereo_source == STEREO_SOURCE_TB);
    CHECK(ctx->stereoMode == DEPTH_MODE_SBS && ctx->stereoLive == 1);
    frames(ctx, 1, &fid, 0);
    CHECK(lastDraw.eyes == 2 && lastDraw.eye[0].split == MLXR_SPLIT_TB && lastDraw.eye[1].half == 1);
    xrDepthPictureSize(ctx, 1920, 2160, &pw, &ph);
    CHECK(pw == 1920 && ph == 1080);
    pu = 0.5f;
    pv = 0.4f;
    xrDepthPointerUv(ctx, &pu, &pv);
    CHECK_NEAR(pu, 0.5, 1e-6);
    CHECK_NEAR(pv, 0.2, 1e-6);
    // PLAN 4b.6: the zoom is inside the half. 200% about the middle: the screen's
    // corners are a quarter and three quarters into the eye's half, which is the top half
    ctx->zoomPct = 200;
    ctx->zoomX = ctx->zoomY = 50;
    pu = 0.0f;
    pv = 0.0f;
    xrDepthPointerUv(ctx, &pu, &pv);
    CHECK_NEAR(pu, 0.25, 1e-6);
    CHECK_NEAR(pv, 0.125, 1e-6);
    pu = 1.0f;
    pv = 1.0f;
    xrDepthPointerUv(ctx, &pu, &pv);
    CHECK_NEAR(pu, 0.75, 1e-6);
    CHECK_NEAR(pv, 0.375, 1e-6);
    ctx->zoomPct = 100;
    CHECK(barStereoCell(ctx->stereoSource, 1) == BTN_CELL_STEREO_TB);

    // Back to Depth: the model starts, captures and the depth passes come back
    sourceCell(ctx, STEREO_SOURCE_DEPTH, out);
    CHECK((int)out[IN_SETTING_VALUE] == STEREO_SOURCE_DEPTH);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->stereoLive == 1 && ctx->stereoWaiting == 1);
    CHECK(ambiBarDetectOn(ctx));
    pu = 0.5f;
    xrDepthPointerUv(ctx, &pu, &pv);
    CHECK_NEAR(pu, 0.5, 1e-6);
    xrDepthPictureSize(ctx, 3840, 1080, &pw, &ph);
    CHECK(pw == 3840 && ph == 1080);
    waitReady(ctx, &fid);
    CHECK(fakeStarts == starts + 1);
    for (int i = 0; i < 40 && ctx->drawnEyes != 2; i++) {
        frames(ctx, 1, &fid, 0);
        usleep(5000);
    }
    frames(ctx, 1, &fid, 0);
    xrDepthGetInfo(ctx, &info);
    CHECK(ctx->drawnEyes == 2 && info.captures > 0);
    CHECK(lastDraw.upsampled == 1 && lastDraw.eye[0].split == MLXR_SPLIT_NONE && lastDraw.eye[1].split == MLXR_SPLIT_NONE);
    CHECK(info.upsampleImage != VK_NULL_HANDLE);
    CHECK(cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_PRESET) && cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SEPARATION));
    // Native (lane depth3d-160): Swap eyes left on from a film: greyed, and the depth model's 3D is drawn the same
    CHECK(!cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SWAP) && cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_STEADY));
    XrDepthDraw unswapped = lastDraw;
    ctx->swapEyes = 1;
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->drawnEyes == 2 && lastDraw.eyes == 2);
    for (int e = 0; e < 2; e++) {
        CHECK(lastDraw.eye[e].eye == e && lastDraw.eye[e].half == unswapped.eye[e].half);
        CHECK(lastDraw.eye[e].disparity == unswapped.eye[e].disparity && lastDraw.eye[e].split == MLXR_SPLIT_NONE);
    }
    ctx->swapEyes = 0;

    // SBS again: the captures stop and no depth pass is recorded; the model idles
    sourceCell(ctx, STEREO_SOURCE_SBS, out);
    frames(ctx, 2, &fid, 0);
    xrDepthGetInfo(ctx, &info);
    uint64_t caps = info.captures;
    frames(ctx, 10, &fid, 0);
    xrDepthGetInfo(ctx, &info);
    CHECK(info.captures == caps);
    CHECK(ctx->drawnEyes == 2 && !lastDraw.upsampled && lastDraw.eye[0].split == MLXR_SPLIT_SBS);
    CHECK(fakeStarts == starts + 1 && fakeLive != NULL);
    // and Depth again: as if switched back on, a reset and a capture at once
    int resets = fakeLive != NULL ? fakeLive->resets : -1;
    sourceCell(ctx, STEREO_SOURCE_DEPTH, out);
    frames(ctx, 1, &fid, 0);
    xrDepthGetInfo(ctx, &info);
    CHECK(fakeLive != NULL && fakeLive->resets == resets + 1);
    CHECK(info.captures == caps + 1);
    // The same cell again changes nothing
    CHECK(xrDepthSetSource(ctx, STEREO_SOURCE_DEPTH) == 0);
    m6_ctx_free(ctx);

    // The model off in settings: the 3D tab is dead but for the source row,
    // which still brings the PC's pair, and the bar's button with it
    s.depth_source = 1;
    s.stereo_source = STEREO_SOURCE_DEPTH;
    ctx = m6_ctx(&g, &FAKE, assets, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF && ctx->stereoLive == 0);
    CHECK(cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SOURCE) && !cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_SWITCH));
    CHECK(!cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_CONVERGENCE));
    ctx->stereoButtonReady = 0;
    sourceCell(ctx, STEREO_SOURCE_SBS, out);
    CHECK(ctx->stereoMode == DEPTH_MODE_SBS && ctx->stereoLive == 1 && ctx->stereoButtonReady == 1);
    CHECK(xrDepthChainWidth(ctx, 1920) == 3840);
    frames(ctx, 2, &fid, 0);
    CHECK(ctx->drawnEyes == 2);
    sourceCell(ctx, STEREO_SOURCE_DEPTH, out);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF && ctx->stereoLive == 0 && ctx->stereoButtonReady == 0);
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->drawnEyes == 1);
    CHECK(fakeStarts == starts + 1);
    m6_ctx_free(ctx);
}

// ---- tag (lane sbs-ipd) -----------------------------------------------------------------------

// A frame of the session's own (dispatchInput): the stream's 3D into the context, the switch into the settings
static void tagFrame(XrCtx* ctx, Settings* s) {
    static int64_t now;
    xrLayoutFrame(ctx, s, now += 1000000000LL);   // past the layout's debounce every time
    xrStream3dFrame(ctx, s);
    if (ctx->stereoMode != DEPTH_MODE_OFF && !ctx->depthFailed) xrStream3dStoreStereo(ctx, s);
}

static void tagStart(const Settings* s, const char* app, int profile) {
    xrSetStreamIdentity("Desk PC", app);
    xrStream3dStart(s, app, profile);
}

static void testTag(void) {
    Settings s, was;
    settings_defaults(&s);
    s.stereo = 0;
    s.per_app = 1;
    XrCtx* ctx = m6_ctx(&g, &FAKE, assets, &s);
    tagStart(&s, "Desktop", 0);
    tagFrame(ctx, &s);
    was = s;
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && !ctx->stereoLive);
    int fw = 0, fh = 0;
    xrStream3dPictureSize(&s, 3840, 1080, &fw, &fh);
    CHECK(fw == 3840 && fh == 1080);   // no pair, a 32:9 picture

    // Each tag, and nothing of it in the settings
    static const struct { const char* app; int source, full; } TAGGED[] = {
        { "Game [SBS]", STEREO_SOURCE_SBS, 1 }, { "Game [hsbs] Demo", STEREO_SOURCE_SBS, 0 },
        { "[TAB] Film", STEREO_SOURCE_TB, 1 }, { "Film [HTAB]", STEREO_SOURCE_TB, 0 },
    };
    for (int i = 0; i < 4; i++) {
        tagStart(&s, TAGGED[i].app, 0);
        for (int f = 0; f < 3; f++) tagFrame(ctx, &s);
        CHECK(ctx->stereoMode == DEPTH_MODE_SBS && ctx->stereoLive == 1 && ctx->stereoButtonReady);
        CHECK(ctx->stereoSource == TAGGED[i].source && ctx->sbsFull == TAGGED[i].full);
        CHECK(settings_equal(&s, &was));
        // the flat window's picture is VR's, the setting still on depth
        int vw = 0, vh = 0;
        xrDepthPairShape(ctx, 3840, 2160, &vw, &vh);
        xrStream3dPictureSize(&s, 3840, 2160, &fw, &fh);
        CHECK(fw == vw && fh == vh && (fw == 3840 && fh == 2160) == !TAGGED[i].full);
    }
    // A stream with no tag straight after, and the end of a tagged one: the settings' 3D
    tagStart(&s, "Desktop", 0);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->stereoSource == STEREO_SOURCE_DEPTH && !ctx->stereoLive);
    CHECK(ctx->sbsFull == 0 && settings_equal(&s, &was));
    tagStart(&s, "Game [SBS]", 0);
    tagFrame(ctx, &s);
    int pw = 0, ph = 0;
    xrDepthPictureSize(ctx, 3840, 1080, &pw, &ph);
    CHECK(pw == 1920 && ph == 1080 && ctx->stereoLive);
    xrStream3dEnd();
    // the frame between the end and its being taken in stores nothing
    CHECK(!xrStream3dStoreStereo(ctx, &s));
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && !ctx->stereoLive && settings_equal(&s, &was));
    // The settings' own pair with no tag: one eye's, the 3D off as well
    Settings pair = s;
    pair.stereo_source = STEREO_SOURCE_SBS;
    pair.sbs_full = 1;
    pair.stereo = 0;
    xrStream3dPictureSize(&pair, 3840, 1080, &fw, &fh);
    CHECK(fw == 1920 && fh == 1080);
    // The app's settings profile has a 3D source: the tag is not read
    tagStart(&s, "Game [SBS]", 1);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && !ctx->stereoLive);

    // A layout kept for the app holds a 3D switch of its own, off: put back at its next stream, under the tag
    tagStart(&s, "Game [SBS]", 0);
    tagFrame(ctx, &s);
    s.convergence = 60;
    for (int f = 0; f < 3; f++) tagFrame(ctx, &s);
    const AppLayout* kept = settings_layout_find(&s, settings_app_hash("Desk PC", "Game [SBS]"));
    CHECK(kept != NULL && kept->convergence == 60 && kept->stereo == 0);
    xrStream3dEnd();
    tagStart(&s, "Desktop", 0);
    tagFrame(ctx, &s);
    tagStart(&s, "Game [SBS]", 0);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoLive && ctx->stereoMode == DEPTH_MODE_SBS && ctx->convergence == 0.6f && !s.stereo);
    was = s;

    // The headset turns the 3D off (the setting was off: nothing to keep), and the session goes on: the layout
    // comes round again with a reconnect, then the flat window and a new context
    tagStart(&s, "Game [SBS]", 0);
    tagFrame(ctx, &s);
    setStereoLive(ctx, 0, "test");
    tagFrame(ctx, &s);
    CHECK(settings_equal(&s, &was));
    xrSetStreamIdentity("Desk PC", "Game [SBS]");
    tagFrame(ctx, &s);
    CHECK(!ctx->stereoLive && ctx->stereoSource == STEREO_SOURCE_SBS && ctx->sbsFull);
    m6_ctx_free(ctx);
    ctx = m6_ctx(&g, &FAKE, assets, &s);
    CHECK(!ctx->stereoLive && ctx->stereoMode == DEPTH_MODE_SBS && ctx->sbsFull);
    tagFrame(ctx, &s);
    CHECK(!ctx->stereoLive && ctx->stereoMode == DEPTH_MODE_SBS && ctx->sbsFull);
    setStereoLive(ctx, 1, "test");
    tagFrame(ctx, &s);
    CHECK(ctx->stereoLive && settings_equal(&s, &was));

    // Another source from the 3D tab is the session's and is kept; the tag's own again puts the setting back
    float out[IN_SLOTS];
    sourceCell(ctx, STEREO_SOURCE_TB, out);
    CHECK(xrStoreSetting(ctx, &s, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]) == 1);
    tagFrame(ctx, &s);
    CHECK(s.stereo_source == STEREO_SOURCE_TB && ctx->stereoSource == STEREO_SOURCE_TB && !ctx->sbsFull && !s.sbs_full);
    sourceCell(ctx, STEREO_SOURCE_SBS, out);
    xrStoreSetting(ctx, &s, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]);
    tagFrame(ctx, &s);
    CHECK(s.stereo_source == STEREO_SOURCE_DEPTH && ctx->sbsFull == 1);
    // Depth in a tagged stream, then the next stream of it: the tag again, the setting Depth
    sourceCell(ctx, STEREO_SOURCE_DEPTH, out);
    xrStoreSetting(ctx, &s, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && s.stereo_source == STEREO_SOURCE_DEPTH);
    xrStream3dEnd();
    tagStart(&s, "Game [SBS]", 0);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_SBS && ctx->stereoLive && ctx->sbsFull && s.stereo_source == STEREO_SOURCE_DEPTH);
    CHECK(!s.stereo);

    // With the setting on, off in the headset is kept, as a settings profile's end has it
    xrStream3dEnd();
    s.stereo = 1;
    tagStart(&s, "Film [HTAB]", 0);
    tagFrame(ctx, &s);
    setStereoLive(ctx, 0, "test");
    tagFrame(ctx, &s);
    CHECK(!s.stereo);
    xrStream3dEnd();
    xrSetStreamIdentity("", "");
    m6_ctx_free(ctx);
}

// ---- look (lane perapp-160) -------------------------------------------------------------------

// Where the 3D comes from with an app's own look: a tag in its name, a stream profile on SBS or top-bottom (it is in
// config.ini, so in the settings) and the look's own source, each there or not. A profile's pair keeps the tag from
// being read and the look goes over it; else the tag, at the stream's start; else the look, else the settings.
static void testLook(void) {
    static const int WANT[8] = {   // tag 4, profile 2, look 1
        STEREO_SOURCE_DEPTH, STEREO_SOURCE_TB, STEREO_SOURCE_SBS, STEREO_SOURCE_TB,
        STEREO_SOURCE_SBS, STEREO_SOURCE_SBS, STEREO_SOURCE_SBS, STEREO_SOURCE_TB,
    };
    for (int live = 0; live < 2; live++) {
        for (int i = 0; i < 8; i++) {
            const char* app = i & 4 ? "Game [HSBS]" : "Game";
            Settings s;
            settings_defaults(&s);
            s.per_app_look = 1;
            s.stereo = 1;
            settings_look_begin(&s, settings_app_hash("Desk PC", app));
            if (i & 1) s.stereo_source = STEREO_SOURCE_TB;
            settings_look_keep(&s);
            settings_look_begin(&s, 0);
            if (i & 2) s.stereo_source = STEREO_SOURCE_SBS;
            Settings was = s;
            // the names before the session, or the session first and the stream started in it
            XrCtx* ctx = live ? m6_ctx(&g, &FAKE, assets, &s) : NULL;
            tagStart(&s, app, (i & 2) != 0);
            if (!live) {
                xrLookStart(&s);
                ctx = m6_ctx(&g, &FAKE, assets, &s);
                CHECK(ctx->stereoSource == WANT[i]);   // from the first frame
            }
            for (int f = 0; f < 3; f++) tagFrame(ctx, &s);
            CHECK(ctx->stereoSource == WANT[i] && ctx->stereoLive);
            CHECK(ctx->stereoMode == (WANT[i] == STEREO_SOURCE_DEPTH ? DEPTH_MODE_MODEL : DEPTH_MODE_SBS));
            CHECK(settings_look_keep(&s) == 0);
            // over: as it was, for every other app
            xrStream3dEnd();
            xrStreamIdentityEnd();
            tagFrame(ctx, &s);
            CHECK(ctx->stereoSource == was.stereo_source && s.stereo_source == was.stereo_source);
            CHECK(memcmp(s.looks, was.looks, sizeof(s.looks)) == 0);
            m6_ctx_free(ctx);
        }
    }

    // A source picked in a tagged stream that is not the tag's is the app's own, not everyone's; the tag starts the next
    Settings s;
    settings_defaults(&s);
    s.per_app_look = 1;
    XrCtx* ctx = m6_ctx(&g, &FAKE, assets, &s);
    tagStart(&s, "Game [SBS]", 0);
    tagFrame(ctx, &s);
    float out[IN_SLOTS];
    sourceCell(ctx, STEREO_SOURCE_TB, out);
    CHECK(xrStoreSetting(ctx, &s, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]) == 1);
    CHECK(settings_look_keep(&s) == 1);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoSource == STEREO_SOURCE_TB && s.stereo_source == STEREO_SOURCE_TB);
    xrStream3dEnd();
    tagStart(&s, "Desktop", 0);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoSource == STEREO_SOURCE_DEPTH && s.stereo_source == STEREO_SOURCE_DEPTH);
    tagStart(&s, "Game [SBS]", 0);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoSource == STEREO_SOURCE_SBS && ctx->sbsFull);
    xrStream3dEnd();

    // The depth model: another app's is asked for once, and the first comes back
    tagStart(&s, "Light", 0);
    tagFrame(ctx, &s);
    int full = ctx->depthModel;
    CHECK(xrDepthModelSource(ctx) == DEPTH_SOURCE_FULL && ctx->depthModelNext == 0);
    CHECK(xrDepthChangeModel(ctx, DEPTH_SOURCE_LIGHT) && xrStoreSetting(ctx, &s, SETTING_DEPTH_SOURCE, DEPTH_SOURCE_LIGHT));
    CHECK(settings_look_keep(&s) == 1);
    uint64_t fid = 0;
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->depthModel != full);
    waitReady(ctx, &fid);   // a change waits for the load in hand
    tagStart(&s, "Desktop", 0);
    tagFrame(ctx, &s);
    CHECK(xrDepthModelSource(ctx) == DEPTH_SOURCE_FULL && ctx->depthModelNext > 0);
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->depthModel == full && ctx->depthModelNext == 0);
    tagFrame(ctx, &s);
    CHECK(ctx->depthModelNext == 0);
    // general Off, the app's own a model, and back
    xrStreamIdentityEnd();
    tagFrame(ctx, &s);
    s.depth_source = 1;
    xrDepthLook(ctx, &s);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF && !ctx->stereoLive && ctx->depthReason[0]);
    tagStart(&s, "Light", 0);
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && xrDepthModelSource(ctx) == DEPTH_SOURCE_LIGHT && !ctx->depthReason[0]);
    frames(ctx, 2, &fid, 0);
    xrStream3dEnd();
    xrStreamIdentityEnd();
    tagFrame(ctx, &s);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF && s.depth_source == 1);
    frames(ctx, 2, &fid, 0);
    xrSetStreamIdentity("", "");
    m6_ctx_free(ctx);

    // The model's file is not there: a look asking for the same model leaves the 3D off, with its reason
    settings_defaults(&s);
    s.depth_source = DEPTH_SOURCE_EDGEPAD;
    ctx = m6_ctx(&g, &FAKE, "/nonexistent", &s);
    CHECK(ctx->depthModeSet == DEPTH_MODE_OFF && ctx->depthReason[0]);
    xrDepthLook(ctx, &s);
    CHECK(ctx->depthModeSet == DEPTH_MODE_OFF && ctx->depthReason[0]);
    m6_ctx_free(ctx);
}

// ---- ipd (lane sbs-ipd) -----------------------------------------------------------------------

static void readyToWarp(XrCtx* ctx, uint64_t* fid) {
    waitReady(ctx, fid);
    for (int i = 0; i < 40 && ctx->drawnEyes != 2; i++) {
        frames(ctx, 1, fid, 0);
        usleep(5000);
    }
    CHECK(ctx->drawnEyes == 2);
}

static void testIpd(void) {
    Settings s;
    settings_defaults(&s);
    CHECK(s.ipd_aware == 0);
    s.separation = COG_SEP_STEPS;
    s.convergence = 100;
    uint64_t fid = 0;
    XrCtx* ctx = m6_ctx(&g, &FAKE, assets, &s);
    readyToWarp(ctx, &fid);
    // Off: exactly the track's, in the largest room and with any IPD there
    ctx->screenWidth = 22.0f;
    ctx->ipd.from = ctx->ipd.to = 0.056f;
    ctx->warpRedraw = 0;
    frames(ctx, 1, &fid, 0);
    float sep = ctx->separationCurrent, disp = lastDraw.eye[0].dispTexels;
    CHECK(sep == separationOf(COG_SEP_STEPS));
    CHECK(lastDraw.eye[0].disparity == sep && lastDraw.eye[1].disparity == -sep);
    CHECK(ctx->warpRedraw == 0 && ctx->ipdSeparation == 0.0f && ctx->ipdShift == 0.0f);

    // On: held at the IPD there, scaled by it on a small screen
    settings_from_text(&s, "[3d]\nipd_aware = true\n", NULL);
    CHECK(s.ipd_aware == 1);
    ctx->ipdAware = 1;
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->warpRedraw == 1);
    CHECK_NEAR(2.0 * lastDraw.eye[0].disparity * ctx->screenWidth, 0.056, 1e-5);
    CHECK_NEAR(lastDraw.eye[0].dispTexels / disp, lastDraw.eye[0].disparity / sep, 1e-4);
    ctx->warpRedraw = 0;
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->warpRedraw == 0);
    ctx->screenWidth = 0.8f;
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->warpRedraw == 1);
    CHECK_NEAR(lastDraw.eye[0].disparity, sep * 56.0 / 63.0, 1e-6);
    // Zoomed in the picture is that much wider
    ctx->zoomPct = 400;
    ctx->zoomX = ctx->zoomY = 50;
    frames(ctx, 1, &fid, 0);
    CHECK_NEAR(2.0 * lastDraw.eye[0].disparity * 0.8 * 4.0, 0.056, 1e-5);
    ctx->zoomPct = 100;
    // The track and the settings keep what was set
    CHECK(ctx->separationCurrent == sep && s.separation == COG_SEP_STEPS && s.convergence == 100);

    // The PC's pair: the track's shift, held the same way
    xrDepthSetSource(ctx, STEREO_SOURCE_SBS);
    ctx->screenWidth = 22.0f;
    frames(ctx, 1, &fid, 0);
    CHECK_NEAR(2.0 * lastDraw.eye[0].shift * 22.0, 0.056, 1e-5);
    CHECK(lastDraw.eye[1].shift == -lastDraw.eye[0].shift);
    ctx->ipdAware = 0;
    frames(ctx, 1, &fid, 0);
    CHECK(lastDraw.eye[0].shift == xrDepthSbsShift(1.0f));
    m6_ctx_free(ctx);
}

// ---- budget --------------------------------------------------------------------------------

#define FAKE_ROOM ((XrSwapchain)(uintptr_t)0x7001)
#define FAKE_GLOW ((XrSwapchain)(uintptr_t)0x7002)
#define FAKE_MODEL ((XrSwapchain)(uintptr_t)0x7003)
#define FAKE_MODEL_RIGHT ((XrSwapchain)(uintptr_t)0x7013)

static int pictureQuads(const XrFrameOut* out) {
    int n = 0;
    for (uint32_t i = 0; i < out->count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)out->order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->subImage.swapchain == SCENE_VIDEO_SWAPCHAIN) n++;
    }
    return n;
}

// Native: SteamVR shows no quad seen by one eye only, so in 3D the picture is
// the app's own projection layer (an image per eye), as the curved one
static XrCompositionLayerProjection fakePicture = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };

static int onePictureLayer(const XrFrameOut* out) {
    int n = 0;
    for (uint32_t i = 0; i < out->count; i++) {
        const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)out->order[i];
        if (q->type == XR_TYPE_COMPOSITION_LAYER_QUAD && q->eyeVisibility != XR_EYE_VISIBILITY_BOTH) return 0;
        if (out->order[i] == (const XrCompositionLayerBaseHeader*)&fakePicture) n++;
    }
    return n == 1;
}

static void budgetFrame(Scene* s, const char* what, int* worst) {
    XrCtx* c = s->ctx;
    noticePush(&c->notices, TOAST_3D_ON, 0);
    Notice up;
    if (noticeAdvance(&c->notices, nowNs(), 0, &up)) xrPanelsToast(c, up.kind, up.arg);
    c->hoverKind = HOVER_BAR;
    scene_frame(s, "stats");
    int n = (int)s->out.count;
    printf("  %-66s %2d layers, %d picture quads\n", what, n, pictureQuads(&s->out));
    CHECK(n <= 16);
    // whatever is dropped, the picture stays: one projection layer, no quad
    // for one eye only
    CHECK(pictureQuads(&s->out) == 0 && onePictureLayer(&s->out));
    if (n > *worst) *worst = n;
}

static void testBudget(void) {
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    s->curved = &fakePicture;
    c->cylinderSupported = 1;
    c->alphaBlendSupported = 1;
    c->focusedFrames = 5;
    c->overlayVisible = 1;
    c->padButtonReady = 1;
    c->ambilightOn = 1;
    c->glowSwapchain = FAKE_GLOW;
    c->glowSwapchainFilled = 1;
    c->glowRendered = 1;
    // Native (lane eye-swapchains): a swapchain per eye
    c->modelSwapchain[0] = FAKE_MODEL;
    c->modelSwapchain[1] = FAKE_MODEL_RIGHT;
    c->modelsShowing = 1;
    c->modelRendered = 1;
    c->modelEyeWidth = c->modelEyeHeight = 1728;
    for (int e = 0; e < 2; e++) c->modelViews[e].pose.orientation.w = 1.0f;
    // 3D on and drawn: both halves, the bar's 3D button
    c->stereoMode = DEPTH_MODE_MODEL;
    c->stereoLive = 1;
    c->drawnEyes = 2;
    c->stereoButtonReady = 1;
    Vec3 hand = { 0.2f, -0.3f, -0.3f }, at = { 0, -1.0f, -3.0f };
    scene_ray_to(s, hand, at);
    printf("busiest frames with the 3D on (SteamVR takes 16):\n");
    int worst = 0;
    s->settings.head_locked = 1;
    c->headLockedPref = 1;
    budgetFrame(s, "void, head locked, bar + 3D, glow, models, stats, ray, dot, toast", &worst);
    s->settings.head_locked = 0;
    c->headLockedPref = 0;
    budgetFrame(s, "void, bar + 3D, glow, models, stats, ray, dot, toast", &worst);
    c->passthrough = 1;
    s->settings.passthrough = 1;
    budgetFrame(s, "passthrough, bar + 3D, glow, stats, ray, dot, toast", &worst);
    c->passthrough = 0;
    s->settings.passthrough = 0;
    printf("  worst %d of 16 (drop order: toast, then the models); a layer dropped: %s\n", worst,
           c->layerDropWarned ? "yes" : "no");
    scene_free(s);
}

// ---- the 3D tab's Depth model row (native, 1.3.3, issue #6) -----------------------------------
// ZipDepth Light (zipdepth-light), ZipDepth Full (zipdepth, the default) or EdgePad (edgepad), all at
// once: on the GPU none asks first. The choice goes to the file, and the engine stops and starts again with the
// model chosen, the 3D flat until its first map.
static void clearOut(float* out) {
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
}

static void testModelRow(void) {
    XrCtx* ctx = newCtx(DEPTH_SOURCE_DEFAULT, 1);
    uint64_t fid = 0;
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_512x288);
    waitReady(ctx, &fid);
    int starts = fakeStarts, stops = fakeStops;
    // the row: three cells, live with the depth model, Full in force
    CHECK(cogTabRowCount(COG_TAB_3D) == COG_ROW3D_COUNT && COG_ROW3D_MODEL == COG_ROW3D_SOURCE + 1);
    CHECK(!cogRowIsTrack(COG_TAB_3D, COG_ROW3D_MODEL) && cogRowCells(COG_TAB_3D, COG_ROW3D_MODEL) == COG_MODEL_CELLS);
    CHECK(cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_MODEL));
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_MODEL) == COG_MODEL_FULL);
    CHECK(xrDepthModelSource(ctx) == DEPTH_SOURCE_FULL);
    // the pointer: the row's band below the source row's, Light, Full, EdgePad from the left
    CHECK(cogRowV(COG_TAB_3D, COG_ROW3D_MODEL) - cogRowHalf(COG_TAB_3D)
          >= cogRowV(COG_TAB_3D, COG_ROW3D_SOURCE) + cogRowHalf(COG_TAB_3D) - 1e-5f);
    CHECK(cogCellAt(COG_TRACK_L + (COG_TRACK_R - COG_TRACK_L) * 0.16f, COG_MODEL_CELLS) == COG_MODEL_LIGHT);
    CHECK(cogCellAt(COG_TRACK_L + (COG_TRACK_R - COG_TRACK_L) * 0.5f, COG_MODEL_CELLS) == COG_MODEL_FULL);
    CHECK(cogCellAt(COG_TRACK_L + (COG_TRACK_R - COG_TRACK_L) * 0.84f, COG_MODEL_CELLS) == COG_MODEL_EDGEPAD);
    float out[IN_SLOTS];
    // Full again: nothing to do, nothing stored
    clearOut(out);
    cogApplyCell(ctx, COG_TAB_3D, COG_ROW3D_MODEL, COG_MODEL_FULL, out);
    CHECK((int)out[IN_SETTING] == -1 && ctx->depthModelNext == 0 && !ctx->hintOpen);
    frames(ctx, 3, &fid, 0);
    CHECK(fakeStops == stops && fakeStarts == starts && ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_512x288);
    // Light: at once, no question, handed to the file, and the model starts again with it
    ctx->cogOpen = 1;
    clearOut(out);
    cogApplyCell(ctx, COG_TAB_3D, COG_ROW3D_MODEL, COG_MODEL_LIGHT, out);
    CHECK(ctx->cogOpen && !ctx->hintOpen);
    CHECK((int)out[IN_SETTING] == SETTING_DEPTH_SOURCE && (int)out[IN_SETTING_VALUE] == DEPTH_SOURCE_LIGHT);
    Settings file;
    settings_defaults(&file);
    CHECK(xrStoreSetting(ctx, &file, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]) == 1);
    CHECK(file.depth_source == DEPTH_SOURCE_LIGHT);
    char* text = settings_to_text(&file);
    CHECK(text != NULL && strstr(text, "\ndepth_source = zipdepth-light\n") != NULL);
    free(text);
    // the row says Light at once, before the restart has come round
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_MODEL) == COG_MODEL_LIGHT);
    CHECK(xrDepthModelSource(ctx) == DEPTH_SOURCE_LIGHT);
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->depthModelNext == 0 && ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_352x192);
    CHECK(fakeStops == stops + 1 && fakeStarts == starts + 1);
    waitReady(ctx, &fid);
    XrDepthInfo info;
    xrDepthGetInfo(ctx, &info);
    CHECK(info.engineState == MLXR_DEPTH_READY);
    for (int i = 0; i < 30 && ctx->stereoWaiting; i++) {
        frames(ctx, 1, &fid, 0);
        usleep(5000);
    }
    CHECK(ctx->stereoWaiting == 0 && ctx->stereoLive == 1);
    // Full back: at once too
    clearOut(out);
    cogApplyCell(ctx, COG_TAB_3D, COG_ROW3D_MODEL, COG_MODEL_FULL, out);
    CHECK(!ctx->hintOpen);
    CHECK((int)out[IN_SETTING] == SETTING_DEPTH_SOURCE && (int)out[IN_SETTING_VALUE] == DEPTH_SOURCE_FULL);
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_512x288 && fakeStops == stops + 2 && fakeStarts == starts + 2);
    waitReady(ctx, &fid);
    // EdgePad: the same, and stored under its own name
    clearOut(out);
    cogApplyCell(ctx, COG_TAB_3D, COG_ROW3D_MODEL, COG_MODEL_EDGEPAD, out);
    CHECK((int)out[IN_SETTING] == SETTING_DEPTH_SOURCE && (int)out[IN_SETTING_VALUE] == DEPTH_SOURCE_EDGEPAD);
    CHECK(xrStoreSetting(ctx, &file, (int)out[IN_SETTING], (int)out[IN_SETTING_VALUE]) == 1);
    text = settings_to_text(&file);
    CHECK(text != NULL && strstr(text, "\ndepth_source = edgepad\n") != NULL);
    free(text);
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_MODEL) == COG_MODEL_EDGEPAD);
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->depthModel == MLXR_DEPTH_EDGEPAD_512x288 && fakeStops == stops + 3 && fakeStarts == starts + 3);
    CHECK(xrDepthModelSource(ctx) == DEPTH_SOURCE_EDGEPAD);
    // Another one picked while that loads: it waits for the load, which a stop would hold the frame loop for
    // (polled once a frame, the first time as it started)
    CHECK(xrDepthChangeModel(ctx, DEPTH_SOURCE_LIGHT) == 1);
    for (int i = 1; i < fakeLoadPolls; i++) {
        frames(ctx, 1, &fid, 0);
        CHECK(fakeStops == stops + 3 && ctx->depthModelNext > 0 && xrDepthModelSource(ctx) == DEPTH_SOURCE_LIGHT);
    }
    fakeFailLate = 1;
    frames(ctx, 1, &fid, 0);
    CHECK(ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_352x192 && fakeStops == stops + 4 && fakeStarts == starts + 4);
    // and when that load fails, the one picked still starts
    CHECK(xrDepthChangeModel(ctx, DEPTH_SOURCE_EDGEPAD) == 1);
    frames(ctx, fakeLoadPolls, &fid, 0);
    CHECK(ctx->depthModel == MLXR_DEPTH_EDGEPAD_512x288 && fakeStops == stops + 5 && fakeStarts == starts + 5);
    CHECK(ctx->depthFailed == 0 && ctx->stereoMode == DEPTH_MODE_MODEL);
    waitReady(ctx, &fid);
    xrDepthGetInfo(ctx, &info);
    CHECK(info.engineState == MLXR_DEPTH_READY);
    // only the row's models are stored from it
    CHECK(xrStoreSetting(ctx, &file, SETTING_DEPTH_SOURCE, DEPTH_SOURCE_FULL) == 1 && file.depth_source == DEPTH_SOURCE_FULL);
    CHECK(xrStoreSetting(ctx, &file, SETTING_DEPTH_SOURCE, 1) == 0 && file.depth_source == DEPTH_SOURCE_FULL);
    // the PC's pair: the row is dead
    ctx->stereoSource = STEREO_SOURCE_SBS;
    CHECK(!cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_MODEL));
    ctx->stereoSource = STEREO_SOURCE_DEPTH;
    m6_ctx_free(ctx);
    // Light in the file: the session starts with it, its cell in force
    ctx = newCtx(DEPTH_SOURCE_LIGHT, 1);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->depthModel == MLXR_DEPTH_ZIPDEPTH_352x192);
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_MODEL) == COG_MODEL_LIGHT);
    m6_ctx_free(ctx);
    // EdgePad in the file: the same
    ctx = newCtx(DEPTH_SOURCE_EDGEPAD, 1);
    CHECK(ctx->stereoMode == DEPTH_MODE_MODEL && ctx->depthModel == MLXR_DEPTH_EDGEPAD_512x288);
    CHECK(strstr(xrDepthModelPath(ctx), "/depth/edgepad_512x288.ncnn.param") != NULL);
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_MODEL) == COG_MODEL_EDGEPAD);
    m6_ctx_free(ctx);
    // the 3D off in the file: no model to change, the row dead
    ctx = newCtx(1, 1);
    CHECK(ctx->stereoMode == DEPTH_MODE_OFF);
    CHECK(!cogRowLive(ctx, COG_TAB_3D, COG_ROW3D_MODEL));
    CHECK(xrDepthChangeModel(ctx, DEPTH_SOURCE_LIGHT) == 0 && ctx->depthModelNext == 0);
    CHECK(cogCellInForce(ctx, COG_TAB_3D, COG_ROW3D_MODEL) == -1);
    m6_ctx_free(ctx);
}

// ---- the crop (native, lane picture-160) --------------------------------------------------

static void ramp(float u, float v, float out[3]) {
    out[0] = 0.1f + 0.8f * u;
    out[1] = 0.1f + 0.8f * v;
    out[2] = 0.5f;
}

// The picture's image is drawn whole whatever the crop, and the crop's part of it (what the quad's imageRect, the
// panel's uvRect and the supersample's srcRect show) is the PC's picture inside the crop and the zoom, in the pair's
// halves too; the pointer goes to the same place of the frame
static void testCrop(void) {
    XrCtx* ctx = newCtx(0, 0);
    M5Video was = videos[0], v;
    m5_video(&g, ctx, &v, VW, VH, ramp);
    videos[0] = v;
    uint8_t* px = malloc((size_t)VW * 2 * VH * 4);
    static const int CROP[4] = { 10, 20, 25, 5 };
    for (int pair = 0; pair < 2; pair++) {
        if (pair) {
            ctx->stereoMode = DEPTH_MODE_SBS;
            ctx->stereoSource = STEREO_SOURCE_SBS;
            ctx->stereoLive = 1;
        }
        for (int zoom = 100; zoom <= 200; zoom += 50) {
            memcpy(ctx->cropPct, CROP, sizeof(CROP));
            ctx->zoomPct = zoom;
            ctx->zoomX = 80;
            ctx->zoomY = 30;
            uint64_t fid = 0;
            frames(ctx, 1, &fid, 0);
            m6_idle(&g, ctx);
            CHECK(ctx->drawnEyes == 1 + pair);
            xrPictureShape(ctx, VW, VH);
            CHECK(ctx->videoWidth == 448 && ctx->videoHeight == 252 && ctx->cropX == 64 && ctx->cropY == 90);
            m5_readback(&g, target.img.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VW * 2, VH, px);
            float worst = 0.0f;
            for (int i = 0; i < 9; i++) {
                float u = 0.1f + 0.4f * (i % 3), t = 0.1f + 0.4f * (i / 3);
                const uint8_t* p = px + ((size_t)(ctx->cropY + (int)(t * ctx->videoHeight)) * VW * 2
                                         + ctx->cropX + (int)(u * ctx->videoWidth)) * 4;
                xrDepthPointerUv(ctx, &u, &t);
                worst = fmaxf(worst, fabsf(p[0] / 255.0f - (0.1f + 0.8f * u)));
                worst = fmaxf(worst, fabsf(p[1] / 255.0f - (0.1f + 0.8f * t)));
            }
            printf("crop: pair %d, zoom %d: worst %.4f\n", pair, zoom, worst);
            CHECK(worst < 0.02f);
        }
    }
    free(px);
    m5_video_free(ctx, &videos[0]);
    videos[0] = was;
    m6_ctx_free(ctx);
}

int main(int argc, char** argv) {
    const char* group = argc > 1 ? argv[1] : "all";
    if (m6_gpu_init(&g, 0) != 0) {
        fprintf(stderr, "no Vulkan device\n");
        return 77;
    }
    makeAssets();
    XrCtx tmp;
    memset(&tmp, 0, sizeof(tmp));
    m5_ctx_gpu(&g, &tmp);
    for (int i = 0; i < VIDEOS; i++) {
        curVideo = i;
        m5_video(&g, &tmp, &videos[i], VW, VH, solid);
    }
    m5_image(&g, &tmp, &target, VW * 2, VH, VK_FORMAT_R8G8B8A8_UNORM,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
             VK_IMAGE_ASPECT_COLOR_BIT);
    int all = strcmp(group, "all") == 0;
    if (all || !strcmp(group, "pipeline")) testPipeline();
    if (all || !strcmp(group, "governor")) testGovernor();
    if (all || !strcmp(group, "load")) {
        testLoad();
        testHalfRate();
        testHalfRateUnderAStaleReport();
    }
    if (all || !strcmp(group, "settings")) testSettings();
    if (all || !strcmp(group, "states")) testStates();
    if (all || !strcmp(group, "still")) testStill();
    if (all || !strcmp(group, "eyebalance")) testEyeBalance();
    if (all || !strcmp(group, "budget")) testBudget();
    if (all || !strcmp(group, "sbs")) testSbs();
    if (all || !strcmp(group, "tag")) testTag();
    if (all || !strcmp(group, "look")) testLook();
    if (all || !strcmp(group, "ipd")) testIpd();
    if (all || !strcmp(group, "params")) testParams();
    if (all || !strcmp(group, "model")) testModelRow();
    if (all || !strcmp(group, "crop")) testCrop();
    vkDeviceWaitIdle(g.vk.device);
    for (int i = 0; i < VIDEOS; i++) m5_video_free(&tmp, &videos[i]);
    m5_image_free(&tmp, &target);
    xrWorldDestroy(&tmp);
    dropAssets();
    m5_gpu_free(&g);
    char name[64];
    snprintf(name, sizeof(name), "m6_%s", group);
    return checksDone(name);
}
