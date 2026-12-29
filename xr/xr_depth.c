// Moonlight XR Native: realtime 2D to 3D (M6), see xr_depth.h. Upstream's
// xr_depth.c and the 3D half of xr_gl.c's renderVideoFrame (Gilleece, GPLv3),
// rewritten for Vulkan: GL's second and third contexts, pixel buffers and
// fences become a host visible buffer per capture keyed by the frame's
// timeline value, a stage thread that waits on it, and the depth engine's own
// thread (depth/depth_engine.c, lane D) in place of Java's. What stays
// upstream's: when a capture is taken and skipped, DEPTH_PAIRS captures in
// flight, three depth textures in a fixed rotation, the upsample on every
// video frame, the offset search only with occlusion and a separation, the
// warp's per eye disparity, convergence, edge fade, held source and cubic
// read, the flat draw while the 3D waits for a fresh map, and the test
// patterns. Every change is marked "native".
#define _GNU_SOURCE
#include "xr_depth.h"

#include <sched.h>

#include "settings.h"
#include "ui_strings.h"
#include "xr_native.h"
#include "xr_vk.h"
#include "xr_world.h"
#include "xr_heat.h"
#include "xr_stream3d.h"
#include "xr_pairlook.h"

// ---- the engine -----------------------------------------------------------------

// None until the host hands the real one in (xr_depth_engine.c, built only
// with the depth library), so the tests that link the renderer core do not
// pull ncnn in
static const XrDepthEngineOps* g_ops;

const XrDepthEngineOps* xrDepthEngineOps(void) {
    return g_ops;
}

void xrDepthSetEngineOps(const XrDepthEngineOps* ops) {
    g_ops = ops;
}

// ---- state -------------------------------------------------------------------------

#define PAIR_FREE 0
#define PAIR_RECORDED 1   // the frame loop recorded a copy into it, not yet submitted
#define PAIR_QUEUED 2     // submitted, for the stage thread
#define PAIR_STAGING 3    // the stage thread has it

#define DEPTH_IDLE -1     // engine not started (or stopped)
// The 3D off this long: the engine hands back ncnn's pooled GPU memory
#define DEPTH_TRIM_NS (30LL * 1000000000LL)
int64_t xrDepthTrimNs = DEPTH_TRIM_NS;
// No new picture for this long is a picture standing still
#define DEPTH_STILL_NS 100000000LL

typedef struct HostBuf {
    VkBuffer buf;
    VkDeviceMemory mem;
    uint8_t* map;
    VkDeviceSize size;
    int coherent;
} HostBuf;

// One capture's trip: the readback buffer and what it was taken from
typedef struct DepthPair {
    HostBuf hb;
    int state;
    uint64_t value;       // the timeline value the copy has landed at
    uint64_t frameId;
    int64_t captureNs;
} DepthPair;

// One depth texture of the rotation and the staging its maps go up through
typedef struct DepthTex {
    XrVkImage img;
    HostBuf staging;
    uint64_t lastUse;     // the serial of the last frame that wrote or sampled it
    uint64_t frameId, seq;
    int64_t captureNs, submitNs;
    int valid;
} DepthTex;

typedef struct XrDepth {
    const XrDepthEngineOps* ops;
    MlxrDepthEngine* engine;
    int state;                // DEPTH_IDLE or MlxrDepthState
    int64_t startNs;
    char modelName[64];
    int w, h;                 // the map's size
    int gpuReady;             // the images and buffers below are made
    int gpuFailed;
    XrVkImage downscale;
    DepthPair pairs[DEPTH_PAIRS];
    DepthTex tex[DEPTH_TEX_COUNT];
    int readIndex, writeIndex;
    int texValid;             // a map (or a test pattern) is in tex[readIndex]
    uint64_t haveSeq;
    XrVkImage upsample, offsets;
    // the stage thread
    pthread_t stage;
    int stageRunning;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int stop;
    VkDevice device;
    VkSemaphore timeline;
    // the switch, as last seen here
    int wasLive;
    int forceCapture;
    int64_t backNs;           // when the 3D last came back on
    int64_t offNs;            // since when the model has had nothing to do, 0 while it has
    int trimmed;              // the engine was asked to trim since then
    // The picture held: when it came, whether the model was given it, when
    // that was last asked for again, the map it was last warped with and the
    // one it was asked to be drawn again for
    int64_t newNs, stillNs;
    int heldCaptured;
    uint64_t drawnSeq, askedSeq;
    int rateSet;
    // the stage thread's knobs the engine was last given (paramsValid 0:
    // not yet)
    MlxrDepthParams paramsSet;
    int paramsValid;
    uint64_t cpuMask;
    // counters (frame loop)
    uint64_t captures, skipsNoPair, uploads, uploadBlocked, pairReuseBad, lastFrameId, frameIdBackwards;
    // counters (stage thread, under lock)
    uint64_t submitted, submitFailed, stageRuns;
    double stageWaitMs, submitMs;
    // the stats window
    double ageMsSum, ageFramesSum;
    long ageSamples;
    double ageWorstMs;
    uint64_t winReplaced, winSkips;
    float lastAgeMs;          // smoothed, for the overlay (upstream lastDepthAgeMs)
    MlxrDepthStats lastStats;
    int saidFirstMap;
} XrDepth;

static int64_t nowMono(void) {
    return nowNs();
}

// ---- small Vulkan helpers ------------------------------------------------------------

static int hostBufMake(XrCtx* ctx, HostBuf* b, VkDeviceSize size, VkBufferUsageFlags usage, int readback) {
    const XrVk* vk = ctx->vk;
    memset(b, 0, sizeof(*b));
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size;
    bi.usage = usage;
    if (vkCreateBuffer(vk->device, &bi, NULL, &b->buf) != VK_SUCCESS) {
        return 0;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk->device, b->buf, &req);
    // A readback is read by the CPU, so cached memory if there is any
    // (invalidated when it is not coherent); a staging buffer is only written
    const VkMemoryPropertyFlags HV = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    const VkMemoryPropertyFlags HC = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const VkMemoryPropertyFlags CA = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    VkMemoryPropertyFlags tries[3] = { HV | HC | CA, HV | CA, HV | HC };
    if (!readback) {
        tries[0] = HV | HC;
        tries[1] = HV | HC;
        tries[2] = HV | CA;
    }
    uint32_t type = UINT32_MAX;
    for (int i = 0; i < 3 && type == UINT32_MAX; i++) {
        type = xr_vk_memory_type(vk, req.memoryTypeBits, tries[i]);
    }
    if (type == UINT32_MAX) {
        vkDestroyBuffer(vk->device, b->buf, NULL);
        b->buf = VK_NULL_HANDLE;
        return 0;
    }
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (vkAllocateMemory(vk->device, &ai, NULL, &b->mem) != VK_SUCCESS) {
        vkDestroyBuffer(vk->device, b->buf, NULL);
        b->buf = VK_NULL_HANDLE;
        return 0;
    }
    vkBindBufferMemory(vk->device, b->buf, b->mem, 0);
    void* map = NULL;
    if (vkMapMemory(vk->device, b->mem, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) {
        return 0;
    }
    b->map = map;
    b->size = size;
    b->coherent = (vk->mem.memoryTypes[type].propertyFlags & HC) != 0;
    return 1;
}

static void hostBufFree(XrCtx* ctx, HostBuf* b) {
    if (b->mem) {
        if (b->map) vkUnmapMemory(ctx->vk->device, b->mem);
        vkFreeMemory(ctx->vk->device, b->mem, NULL);
    }
    if (b->buf) vkDestroyBuffer(ctx->vk->device, b->buf, NULL);
    memset(b, 0, sizeof(*b));
}

// ---- configuration -------------------------------------------------------------------

// The stage thread's knobs as the context has them: upstream's averages and
// cut detector, the convergence, and (native, lane wave5-depth) the motion
// reset and the depth scale, PLAN 5.4 and 5.6
static void depthParamsOf(const XrCtx* ctx, MlxrDepthParams* p) {
    memset(p, 0, sizeof(*p));
    p->tauMs = DEPTH_TAU_DEFAULT_MS;
    p->rangeTauMs = DEPTH_RANGE_TAU_DEFAULT_MS;
    p->cutLevel = 1;
    p->global = ctx->depthGlobal;
    p->local = ctx->depthLocal;
    p->convergence = ctx->convergence;
    p->motion = ctx->depthMotion;
    p->steady = ctx->depthSteady;
}

static int depthParamsSame(const MlxrDepthParams* a, const MlxrDepthParams* b) {
    return a->tauMs == b->tauMs && a->steady == b->steady && a->rangeTauMs == b->rangeTauMs && a->cutLevel == b->cutLevel
            && fabsf(a->global - b->global) <= 1e-4f && fabsf(a->local - b->local) <= 1e-4f
            && fabsf(a->convergence - b->convergence) <= 1e-4f && fabsf(a->motion - b->motion) <= 1e-4f;
}

// config.ini's depth_source to upstream's DEPTH_MODE_ and the model
// (settings.c DEPTH_NAMES: zipdepth, off, flat, ramp, blob, eyetest,
// shifttest, zipdepth-light, edgepad)
static int modeForSource(int source, int* model) {
    *model = -1;
    switch (source) {
    case DEPTH_SOURCE_FULL: *model = MLXR_DEPTH_ZIPDEPTH_512x288; return DEPTH_MODE_MODEL;
    case DEPTH_SOURCE_LIGHT: *model = MLXR_DEPTH_ZIPDEPTH_352x192; return DEPTH_MODE_MODEL;
    case DEPTH_SOURCE_EDGEPAD: *model = MLXR_DEPTH_EDGEPAD_512x288; return DEPTH_MODE_MODEL;
    case 2: return DEPTH_MODE_FLAT;
    case 3: return DEPTH_MODE_RAMP;
    case 4: return DEPTH_MODE_BLOB;
    case 5: return DEPTH_MODE_EYETEST;
    case 6: return DEPTH_MODE_SHIFTTEST;
    default: return DEPTH_MODE_OFF;
    }
}

const char* xrDepthModelPath(XrCtx* ctx) {
    static char path[640];
    path[0] = '\0';
    const XrDepthEngineOps* ops = g_ops;
    if (ops == NULL || ctx->depthModel < 0 || ctx->assetsDir[0] == '\0') {
        return path;
    }
    const MlxrDepthModelSpec* spec = ops->spec((MlxrDepthModelId)ctx->depthModel);
    if (spec == NULL) {
        return path;
    }
    snprintf(path, sizeof(path), "%s/depth/%s", ctx->assetsDir, spec->file);
    return path;
}

// ---- the 3D a tag in the app's name starts (native, lane sbs-ipd) --------------------

// The stream's, set by the thread that starts it. Here and not in the context: the flat window's turn ends the
// context, and the stream goes on.
static pthread_mutex_t g_stream3dLock = PTHREAD_MUTEX_INITIALIZER;
static Stream3d g_stream3d;
static unsigned g_stream3dGen;
static PairWatch g_pairWatch;   // native (lane detect-160)

static const char* pairName(int source, int full) {
    return source == STEREO_SOURCE_TB ? (full ? "top-bottom, full size" : "top-bottom, half size")
         : source == STEREO_SOURCE_SBS ? (full ? "side by side, full size" : "side by side, half size") : "depth";
}

void xrStream3dStart(const Settings* s, const char* app, int profileSets) {
    pthread_mutex_lock(&g_stream3dLock);
    int was = g_stream3d.tagged;
    int from = stream3dStart(&g_stream3d, app, profileSets);
    memset(&g_pairWatch, 0, sizeof(g_pairWatch));
    g_pairWatch.quiet = from != STREAM3D_FROM_SETTINGS;
    // Nothing for the context to take in when there was no tag and is none
    if (was || g_stream3d.tagged) g_stream3dGen++;
    pthread_mutex_unlock(&g_stream3dLock);
    int source = s->stereo_source, full = s->sbs_full;
    const char* tag = stream3dTag(app, &source, &full);
    if (from == STREAM3D_FROM_TAG) {
        LOGEV("3d source: %s, 3D on, from %s in the app's name (this stream only)", pairName(source, full), tag);
    }
    else {
        LOGEV("3d source: %s, 3D %s, from %s%s%s", pairName(s->stereo_source, s->sbs_full), s->stereo ? "on" : "off",
              from == STREAM3D_FROM_PROFILE ? "the settings profile" : "the settings",
              tag != NULL ? ", over the app name's " : "", tag != NULL ? tag : "");
    }
}

void xrStream3dEnd(void) {
    pthread_mutex_lock(&g_stream3dLock);
    if (g_stream3d.tagged) g_stream3dGen++;
    stream3dEnd(&g_stream3d);
    pthread_mutex_unlock(&g_stream3dLock);
}

void xrStream3dInForce(const Settings* s, int* source, int* stereo) {
    int full = s->sbs_full;
    *source = s->stereo_source;
    *stereo = s->stereo;
    pthread_mutex_lock(&g_stream3dLock);
    stream3dInForce(&g_stream3d, source, &full, stereo);
    pthread_mutex_unlock(&g_stream3dLock);
}

void xrStream3dPictureSize(const Settings* s, int frameW, int frameH, int* w, int* h) {
    int source = s->stereo_source, full = s->sbs_full, stereo = s->stereo;
    pthread_mutex_lock(&g_stream3dLock);
    stream3dInForce(&g_stream3d, &source, &full, &stereo);
    pthread_mutex_unlock(&g_stream3dLock);
    pictureShownSize(s->screen_shape, source, full, 0, frameW, frameH, w, h);
}

void xrStream3dWholeSize(const Settings* s, int frameW, int frameH, int* w, int* h) {
    int source = s->stereo_source, full = s->sbs_full, stereo = s->stereo;
    if (s->screen_shape) {
        pthread_mutex_lock(&g_stream3dLock);
        stream3dInForce(&g_stream3d, &source, &full, &stereo);
        pthread_mutex_unlock(&g_stream3dLock);
    }
    pictureShownSize(s->screen_shape, source, full, 1, frameW, frameH, w, h);
}

int xrStream3dStoreStereo(XrCtx* ctx, Settings* s) {
    int want = s->stereo;
    pthread_mutex_lock(&g_stream3dLock);
    // Not while a start or an end is still to be taken in: the context has the last stream's switch
    if (ctx->stream3dGen == g_stream3dGen) want = stream3dKeepStereo(&g_stream3d, ctx->stereoLive, s->stereo);
    pthread_mutex_unlock(&g_stream3dLock);
    if (want == s->stereo) {
        return 0;
    }
    s->stereo = want;
    return 1;
}

int xrDepthStoreSwitch(XrCtx* ctx, Settings* s, int heatStopped) {
    // A model that gave up leaves DEPTH_MODE_OFF behind it (depthGaveUp)
    return ctx->stereoMode != DEPTH_MODE_OFF && !heatStopped && xrStream3dStoreStereo(ctx, s);
}

int xrStream3dStoreSource(XrCtx* ctx, int source, int setting) {
    pthread_mutex_lock(&g_stream3dLock);
    int want = ctx != NULL && ctx->stream3dGen == g_stream3dGen ? stream3dKeepSource(&g_stream3d, source, setting) : source;
    pthread_mutex_unlock(&g_stream3dLock);
    return want;
}

void xrDepthConfigure(XrCtx* ctx, const Settings* s) {
    int model;
    int mode = modeForSource(s->depth_source, &model);
    ctx->depthDebug = s->depth_debug;
    ctx->depthModel = model;
    ctx->depthReason[0] = '\0';
    // The map's size: the model's input (upstream's session size), and
    // ZipDepth's for the test patterns
    ctx->depthTexW = 512;
    ctx->depthTexH = 288;
    if (mode == DEPTH_MODE_OFF) {
        snprintf(ctx->depthReason, sizeof(ctx->depthReason), "%s", ui_str(UIS_THREE_D_OFF_IN_SETTINGS));
    }
    if (mode == DEPTH_MODE_MODEL) {
        // Native: only with the depth library built in and the model's file
        // where the assets are; otherwise flat, saying why
        const XrDepthEngineOps* ops = g_ops;
        const MlxrDepthModelSpec* spec = ops != NULL ? ops->spec((MlxrDepthModelId)model) : NULL;
        const char* path = xrDepthModelPath(ctx);
        if (spec == NULL || path[0] == '\0' || access(path, R_OK) != 0) {
            LOGW("3d: depth model %s unavailable (%s), the picture stays flat",
                 spec != NULL ? spec->name : "?", ops == NULL ? "no depth library in this build"
                                                                : path[0] ? path : "no assets directory");
            snprintf(ctx->depthReason, sizeof(ctx->depthReason), "%s", ui_str(UIS_NATIVE_3D_NO_MODEL));
            mode = DEPTH_MODE_OFF;
        }
        else {
            ctx->depthTexW = spec->width;
            ctx->depthTexH = spec->height;
        }
    }
    // Native (PLAN 4.3): a pair the host draws needs no model; depth_source's
    // mode is kept for the 3D source row's Depth cell
    ctx->depthModeSet = mode;
    int source = s->stereo_source, full = s->sbs_full, stereo = s->stereo;
    ctx->sbsFullSet = full != 0;
    pthread_mutex_lock(&g_stream3dLock);
    stream3dInForce(&g_stream3d, &source, &full, &stereo);   // native (lane sbs-ipd): a tag in the app's name
    ctx->stream3dGen = g_stream3dGen;
    pthread_mutex_unlock(&g_stream3dLock);
    ctx->stereoSource = source > STEREO_SOURCE_DEPTH && source < STEREO_SOURCE_COUNT ? source : STEREO_SOURCE_DEPTH;
    ctx->sbsFull = full != 0;
    if (ctx->stereoSource != STEREO_SOURCE_DEPTH) {
        mode = DEPTH_MODE_SBS;
    }
    ctx->stereoMode = mode;
    // Native: the switch as it was last left (upstream: on in every session
    // with stereo, for that session only)
    ctx->stereoLive = mode != DEPTH_MODE_OFF && stereo;
    ctx->stereoWaiting = 0;
    ctx->drawnEyes = 1;
    ctx->depthFailed = 0;
    atomic_store_explicit(&ctx->depthGaveUp, 0, memory_order_relaxed);
    LOGEV("3d: %s, depth map %dx%d, 3D %s at start%s", mode == DEPTH_MODE_MODEL ? "depth model"
          : mode == DEPTH_MODE_OFF ? "off" : mode == DEPTH_MODE_SBS ? "host-rendered pair" : "test pattern",
          ctx->depthTexW, ctx->depthTexH, ctx->stereoLive ? "on" : "off",
          mode != DEPTH_MODE_SBS ? "" : ctx->stereoSource == STEREO_SOURCE_TB
                  ? (ctx->sbsFull ? ", top-bottom, full size" : ", top-bottom, half size")
                  : (ctx->sbsFull ? ", side by side, full size" : ", side by side, half size"));
}

// The source in force, the 3D switch left to the caller. The mode it makes.
static int sourceInto(XrCtx* ctx, int source) {
    ctx->stereoSource = source;
    // Depth goes back to what depth_source gave, unless the model gave up
    int mode = source != STEREO_SOURCE_DEPTH ? DEPTH_MODE_SBS : ctx->depthFailed ? DEPTH_MODE_OFF : ctx->depthModeSet;
    ctx->stereoMode = mode;
    ctx->stereoButtonReady = mode != DEPTH_MODE_OFF;
    ctx->warpRedraw = 1;
    ctx->barTestFramesLogged = 0;
    return mode;
}

// ---- the notice that a picture looks like a pair (native, lane detect-160) ----------------------------

_Static_assert(PAIR_LOOK_GRID == AMBI_SAMPLE_TEX, "the pair is looked for in the letterbox detector's copy");

int xrPairLookOn(const XrCtx* ctx) {
    return ctx->pairNotice && ctx->stereoMode != DEPTH_MODE_SBS && !ctx->stereoLive
            && noticeAllowed(ctx->notices.level, TOAST_TEXT);
}

int xrPairLookDue(const XrCtx* ctx, int64_t now) {
    if (!xrPairLookOn(ctx)) {
        return 0;
    }
    pthread_mutex_lock(&g_stream3dLock);
    int due = pairWatchDue(&g_pairWatch, now);
    pthread_mutex_unlock(&g_stream3dLock);
    return due;
}

void xrPairNoticeText(const XrCtx* ctx, int kind, char* text, size_t textCap, char* more, size_t moreCap) {
    const char* name = ui_str(kind == STEREO_SOURCE_TB ? UIS_SOURCE_TB : UIS_SOURCE_SBS);
    int full = pairLooksFull(kind, ctx->frameWidth, ctx->frameHeight);
    snprintf(text, textCap, ui_str(UIS_PAIR_NOTICE), name);
    // Picked in the headset it would show at the wrong size, which only the flat window can change. Full-size SBS is
    // greyed there while the source is the depth model, and a source picked there leaves the 3D off, so all three rows.
    // The bar has a 3D button only with a depth model; the 3D tab's row is always there.
    snprintf(more, moreCap, ui_str(full != ctx->sbsFullSet ? (full ? UIS_PAIR_NOTICE_FULL : UIS_PAIR_NOTICE_HALF)
                                   : ctx->stereoButtonReady ? UIS_PAIR_NOTICE_BAR : UIS_PAIR_NOTICE_TAB), name);
}

void xrPairLook(XrCtx* ctx, int64_t now, const unsigned char* rgba) {
    // Turned off, or 3D on, since it was asked for
    if (!xrPairLookDue(ctx, now)) {
        return;
    }
    pthread_mutex_lock(&g_stream3dLock);
    int kind = pairWatchLook(&g_pairWatch, now, rgba);
    int looks = g_pairWatch.looks;
    pthread_mutex_unlock(&g_stream3dLock);
    if (!kind) {
        return;
    }
    char text[96], more[192];
    xrPairNoticeText(ctx, kind, text, sizeof(text), more, sizeof(more));
    LOGEV("3d source: the picture (%dx%d) looks like %s, said after %d looks", ctx->frameWidth, ctx->frameHeight,
          pairName(kind, pairLooksFull(kind, ctx->frameWidth, ctx->frameHeight)), looks);
    xrPanelsNoticeLong(ctx, text, more, PAIR_NOTICE_NS);
}

// Whether the app's own look has a 3D source, which is the user's word on it
static int lookHasSource(const Settings* s) {
    const AppLook* l = settings_look_find(s, s->look_app);
    int value;
    return l != NULL && settings_look_value(l, "3d.stereo_source", &value);
}

void xrStream3dFrame(XrCtx* ctx, const Settings* s) {
    ctx->pairNotice = s->pair_notice && !lookHasSource(s);
    int source = s->stereo_source, full = s->sbs_full, stereo = s->stereo;
    pthread_mutex_lock(&g_stream3dLock);
    int same = ctx->stream3dGen == g_stream3dGen;
    ctx->stream3dGen = g_stream3dGen;
    stream3dInForce(&g_stream3d, &source, &full, &stereo);
    pthread_mutex_unlock(&g_stream3dLock);
    if (same || source < 0 || source >= STEREO_SOURCE_COUNT) {
        return;
    }
    ctx->sbsFull = full != 0;
    int moved = source != ctx->stereoSource;
    if (sourceInto(ctx, source) == DEPTH_MODE_OFF) {
        ctx->stereoLive = 0;
        ctx->stereoWaiting = 0;
    }
    else {
        // Another source's 3D comes on afresh, as a pick on the 3D tab has it
        if (moved) ctx->stereoLive = 0;
        setStereoLive(ctx, stereo, "the stream");
    }
}

int xrDepthSetSource(XrCtx* ctx, int source) {
    pthread_mutex_lock(&g_stream3dLock);
    g_pairWatch.quiet = 1;   // native (lane detect-160): the user has picked, whatever it was
    pthread_mutex_unlock(&g_stream3dLock);
    if (source < 0 || source >= STEREO_SOURCE_COUNT || source == ctx->stereoSource) {
        return 0;
    }
    pthread_mutex_lock(&g_stream3dLock);
    // Native (lane sbs-ipd): with a tag in the app's name the pair's size is the tag's for its own source only
    if (g_stream3d.tagged) ctx->sbsFull = stream3dFull(&g_stream3d, source, ctx->sbsFullSet);
    pthread_mutex_unlock(&g_stream3dLock);
    int mode = sourceInto(ctx, source);
    LOGEV("3d source %s from the panel", source == STEREO_SOURCE_SBS ? "side by side"
          : source == STEREO_SOURCE_TB ? "top-bottom" : mode == DEPTH_MODE_OFF ? "depth (off here)" : "depth");
    if (mode == DEPTH_MODE_OFF) {
        ctx->stereoLive = 0;
        ctx->stereoWaiting = 0;
        return 1;
    }
    // Picking where the 3D comes from is asking to see it: on, and with the
    // model, flat until a map of what is on screen now lands
    ctx->stereoLive = 0;
    setStereoLive(ctx, 1, "the 3D source row");
    return 1;
}

// The model's file, "" when there is none
static const char* modelPathFor(XrCtx* ctx, int model, char* path, size_t cap) {
    path[0] = '\0';
    const XrDepthEngineOps* ops = g_ops;
    const MlxrDepthModelSpec* spec = ops != NULL && model >= 0 ? ops->spec((MlxrDepthModelId)model) : NULL;
    if (spec != NULL && ctx->assetsDir[0] != '\0') {
        snprintf(path, cap, "%s/depth/%s", ctx->assetsDir, spec->file);
    }
    return path;
}

int xrDepthChangeModel(XrCtx* ctx, int source) {
    int model;
    if (modeForSource(source, &model) != DEPTH_MODE_MODEL || ctx->depthModeSet != DEPTH_MODE_MODEL
            || ctx->depthFailed) {
        LOGI("3d: depth model %d from the 3D tab left alone: no depth model in force", source);
        return 0;
    }
    int pending = ctx->depthModelNext > 0 ? ctx->depthModelNext - 1 : ctx->depthModel;
    if (model == pending) {
        return 0;
    }
    char path[640];
    const MlxrDepthModelSpec* spec = g_ops != NULL ? g_ops->spec((MlxrDepthModelId)model) : NULL;
    if (spec == NULL || modelPathFor(ctx, model, path, sizeof(path))[0] == '\0' || access(path, R_OK) != 0) {
        LOGW("3d: depth model %s from the 3D tab unavailable (%s), staying on the one running",
             spec != NULL ? spec->name : "?", path[0] ? path : "no file");
        return 0;
    }
    // Back to the one running before the restart came round: nothing to do
    ctx->depthModelNext = model == ctx->depthModel ? 0 : model + 1;
    LOGEV("3d: depth model %s chosen from the 3D tab%s", spec->name,
          ctx->depthModelNext ? ", restarting the model with it" : ", the one running");
    return 1;
}

void xrDepthLook(XrCtx* ctx, const Settings* s) {
    int model, was = ctx->depthModeSet, mode = modeForSource(s->depth_source, &model);
    if (mode == DEPTH_MODE_MODEL && was == DEPTH_MODE_MODEL) {
        if (!ctx->depthFailed) xrDepthChangeModel(ctx, s->depth_source);
    }
    else if (mode == DEPTH_MODE_OFF && was == DEPTH_MODE_MODEL) {
        ctx->depthModeSet = mode;
        snprintf(ctx->depthReason, sizeof(ctx->depthReason), "%s", ui_str(UIS_THREE_D_OFF_IN_SETTINGS));
        if (ctx->depth != NULL) ctx->depth->wasLive = 0;   // it idles, as while the PC draws the pair
    }
    else if (mode == DEPTH_MODE_MODEL && was == DEPTH_MODE_OFF && !ctx->depthFailed) {
        // The one it had, or one started by the next xrDepthFrame; with no file for it the 3D stays off
        // (depthModel can be the one whose file was missing at the start, so its file is looked for too)
        char path[640];
        if (modelPathFor(ctx, model, path, sizeof(path))[0] != '\0' && access(path, R_OK) == 0) {
            ctx->depthModeSet = mode;
            xrDepthChangeModel(ctx, s->depth_source);   // 0 when it is the one there or on its way already
            ctx->depthReason[0] = '\0';
        }
    }
    pthread_mutex_lock(&g_stream3dLock);
    // The test patterns stay as they are: they are config.ini's, for a session
    int source = s->stereo_source, full = s->sbs_full, stereo = s->stereo;
    stream3dInForce(&g_stream3d, &source, &full, &stereo);
    if (source != ctx->stereoSource || ctx->depthModeSet != was) ctx->stream3dGen = g_stream3dGen - 1;
    pthread_mutex_unlock(&g_stream3dLock);
}

int xrDepthModelSource(XrCtx* ctx) {
    if (ctx->depthModeSet != DEPTH_MODE_MODEL || ctx->depthFailed) {
        return -1;
    }
    int model = ctx->depthModelNext > 0 ? ctx->depthModelNext - 1 : ctx->depthModel;
    return model == MLXR_DEPTH_ZIPDEPTH_512x288 ? DEPTH_SOURCE_FULL
         : model == MLXR_DEPTH_ZIPDEPTH_352x192 ? DEPTH_SOURCE_LIGHT
         : model == MLXR_DEPTH_EDGEPAD_512x288 ? DEPTH_SOURCE_EDGEPAD : -1;
}

float xrDepthSbsShift(float convergence) {
    float c = convergence < 0.0f ? 0.0f : (convergence > 1.0f ? 1.0f : convergence);
    return (c - 0.5f) * 2.0f * SBS_SHIFT_MAX;
}

void xrDepthPointerUv(XrCtx* ctx, float* u, float* v) {
    // Native (PLAN 4b.6): the zoom narrows the picture first, and with a
    // host-rendered pair the picture is the eye's half, so then the half
    xrZoomPointer(ctx, u, v);
    // Native (lane picture-160): by the picture as drawn, so it and the pointer change over in the same frame
    sbsPointerUv(pairShownSource(ctx->stereoMode, ctx->stereoSource, ctx->drawnEyes), u, v);
}

// The source a frame is a pair of, STEREO_SOURCE_DEPTH for none
static int pairSource(const XrCtx* ctx) {
    return ctx->stereoMode == DEPTH_MODE_SBS ? ctx->stereoSource : STEREO_SOURCE_DEPTH;
}

void xrDepthPictureSize(XrCtx* ctx, int frameW, int frameH, int* w, int* h) {
    // Native (lane picture-160): with the 3D off a pair is the PC's whole picture, as sent
    // A full size pair: one eye's half is the picture (3840x1080 shows as a
    // 1920x1080 screen); a half size one is stretched back to the frame's shape
    int whole = pairShownSource(ctx->stereoMode, ctx->stereoSource, ctx->stereoLive ? 2 : 1) == STEREO_SOURCE_DEPTH;
    pictureShownSize(ctx->pictureShape, pairSource(ctx), ctx->sbsFull, whole, frameW, frameH, w, h);
}

void xrDepthPairShape(XrCtx* ctx, int frameW, int frameH, int* w, int* h) {
    pictureShownSize(ctx->pictureShape, pairSource(ctx), ctx->sbsFull, 0, frameW, frameH, w, h);
}

void xrDepthWholeSize(XrCtx* ctx, int frameW, int frameH, int* w, int* h) {
    pictureShownSize(ctx->pictureShape, pairSource(ctx), ctx->sbsFull, 1, frameW, frameH, w, h);
}

int xrDepthChainWidth(XrCtx* ctx, int pictureWidth) {
    return ctx->stereoMode != DEPTH_MODE_OFF ? pictureWidth * 2 : pictureWidth;
}

// ---- the stage thread (upstream runDepthStage's finish half) -------------------------

static void* stageMain(void* arg) {
    XrDepth* d = arg;
    const XrDepthEngineOps* ops = d->ops;
    if (d->cpuMask != 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        for (int c = 0; c < 64 && c < CPU_SETSIZE; c++) {
            if (d->cpuMask & (1ull << c)) CPU_SET(c, &set);
        }
        pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    }
    pthread_mutex_lock(&d->lock);
    for (;;) {
        // The oldest capture first, so maps go up in the order their frames came
        int pick = -1;
        for (int i = 0; i < DEPTH_PAIRS; i++) {
            if (d->pairs[i].state == PAIR_QUEUED && (pick < 0 || d->pairs[i].value < d->pairs[pick].value)) {
                pick = i;
            }
        }
        if (pick < 0) {
            if (d->stop) break;
            pthread_cond_wait(&d->cond, &d->lock);
            continue;
        }
        DepthPair* p = &d->pairs[pick];
        p->state = PAIR_STAGING;
        uint64_t value = p->value;
        pthread_mutex_unlock(&d->lock);

        // The frame loop only queued the copy; this is where it is waited on,
        // on a thread with no frame to miss
        int64_t t0 = nowMono();
        int landed = 0, warned = 0;
        for (;;) {
            VkSemaphoreWaitInfo wi = { VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO };
            wi.semaphoreCount = 1;
            wi.pSemaphores = &d->timeline;
            wi.pValues = &value;
            VkResult r = vkWaitSemaphores(d->device, &wi, 100000000ull);
            if (r == VK_SUCCESS) {
                landed = 1;
                break;
            }
            if (r != VK_TIMEOUT) {
                LOGW("depth capture: waiting for the readback failed (%d)", (int)r);
                break;
            }
            pthread_mutex_lock(&d->lock);
            int stop = d->stop;
            pthread_mutex_unlock(&d->lock);
            if (stop) break;
            if (!warned && nowMono() - t0 > (int64_t)CAPTURE_FENCE_TIMEOUT_NS) {
                LOGW("depth capture: readback not landed after %.0f ms, still waiting",
                     CAPTURE_FENCE_TIMEOUT_NS / 1e6);
                warned = 1;
            }
        }
        int64_t t1 = nowMono();
        int rc = -1;
        if (landed) {
            if (!p->hb.coherent) {
                VkMappedMemoryRange mr = { VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE };
                mr.memory = p->hb.mem;
                mr.size = VK_WHOLE_SIZE;
                vkInvalidateMappedMemoryRanges(d->device, 1, &mr);
            }
            // Converted to the model's input and through the scene cut
            // detector in there, as nativeFinishDepthCapture did; copied
            // before it returns, so the buffer is free again after it
            rc = ops->submit(d->engine, p->hb.map, (size_t)d->w * 4, d->w, d->h, 0, p->frameId, p->captureNs);
        }
        int64_t t2 = nowMono();
        pthread_mutex_lock(&d->lock);
        p->state = PAIR_FREE;
        if (landed) {
            d->stageRuns++;
            d->stageWaitMs += (t1 - t0) / 1e6;
            d->submitMs += (t2 - t1) / 1e6;
            if (rc >= 0) d->submitted++;
            else d->submitFailed++;
        }
        if (!landed && d->stop) break;
    }
    pthread_mutex_unlock(&d->lock);
    return NULL;
}

// ---- GPU resources ------------------------------------------------------------------

static void freeUpsample(XrCtx* ctx, XrDepth* d) {
    xrVkImageFree(ctx, &d->upsample);
    xrVkImageFree(ctx, &d->offsets);
    memset(&d->upsample, 0, sizeof(d->upsample));
    memset(&d->offsets, 0, sizeof(d->offsets));
}

static void freeGpu(XrCtx* ctx, XrDepth* d) {
    if (d->downscale.image) xrVkImageFree(ctx, &d->downscale);
    memset(&d->downscale, 0, sizeof(d->downscale));
    for (int i = 0; i < DEPTH_PAIRS; i++) {
        hostBufFree(ctx, &d->pairs[i].hb);
        d->pairs[i].state = PAIR_FREE;
    }
    for (int i = 0; i < DEPTH_TEX_COUNT; i++) {
        if (d->tex[i].img.image) xrVkImageFree(ctx, &d->tex[i].img);
        hostBufFree(ctx, &d->tex[i].staging);
        memset(&d->tex[i], 0, sizeof(d->tex[i]));
    }
    if (d->upsample.image || d->offsets.image) freeUpsample(ctx, d);
    d->gpuReady = 0;
    d->texValid = 0;
}

// The depth textures and their staging, at the map's size (both the model's
// maps and the test patterns go up through them)
static int makeTextures(XrCtx* ctx, XrDepth* d) {
    size_t bytes = (size_t)d->w * d->h * 4;
    for (int i = 0; i < DEPTH_TEX_COUNT; i++) {
        if (!xrVkImageMake(ctx, &d->tex[i].img, d->w, d->h, MLXR_PASS_FORMAT,
                           VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                                   | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT)
                || !hostBufMake(ctx, &d->tex[i].staging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0)) {
            return 0;
        }
    }
    // Slot 0 is the first read, so the first real upload lands somewhere else
    d->readIndex = 0;
    d->writeIndex = 1;
    return 1;
}

// What the model path needs once the engine is ready: the downscale target,
// the readbacks, the textures (upstream initDepthModel)
static int makeModelGpu(XrCtx* ctx, XrDepth* d) {
    size_t bytes = (size_t)d->w * d->h * 4;
    if (!xrVkImageMake(ctx, &d->downscale, d->w, d->h, MLXR_PASS_FORMAT,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                               | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT)) {
        return 0;
    }
    for (int i = 0; i < DEPTH_PAIRS; i++) {
        if (!hostBufMake(ctx, &d->pairs[i].hb, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1)) {
            return 0;
        }
        d->pairs[i].state = PAIR_FREE;
    }
    if (!makeTextures(ctx, d)) {
        return 0;
    }
    LOGI("depth model staging ready at %dx%d (%d readbacks %s, %d textures)", d->w, d->h, DEPTH_PAIRS,
         d->pairs[0].hb.coherent ? "coherent" : "invalidated", DEPTH_TEX_COUNT);
    return 1;
}

// Upstream's fillSyntheticDepth: the test patterns, into every texture.
// Depth convention: 0 far, 1 near, 0.5 on the screen plane. No guide colour,
// so it stays neutral.
static int fillSynthetic(XrCtx* ctx, XrDepth* d) {
    const int w = d->w, h = d->h;
    VkCommandBuffer cmd = ctx->frameCmd;
    for (int i = 0; i < DEPTH_TEX_COUNT; i++) {
        uint8_t* buf = d->tex[i].staging.map;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                float fx = x / (float)(w - 1);
                float fy = y / (float)(h - 1);
                float v;
                switch (ctx->stereoMode) {
                case DEPTH_MODE_RAMP:
                    v = fx;
                    break;
                case DEPTH_MODE_BLOB: {
                    float dx = fx - 0.5f;
                    float dy = fy - 0.5f;
                    float sigma = 0.15f;
                    v = 0.35f + 0.5f * expf(-(dx * dx + dy * dy) / (2.0f * sigma * sigma));
                    break;
                }
                case DEPTH_MODE_SHIFTTEST:
                    // Constant near depth so the whole bar shifts uniformly
                    v = 0.85f;
                    break;
                case DEPTH_MODE_FLAT:
                default:
                    v = 0.5f;
                    break;
                }
                if (v < 0.0f) v = 0.0f;
                if (v > 1.0f) v = 1.0f;
                uint8_t* px = buf + ((size_t)y * w + x) * 4;
                px[0] = px[1] = px[2] = 128;
                px[3] = (uint8_t)(v * 255.0f + 0.5f);
            }
        }
        XrVkImage* img = &d->tex[i].img;
        xrVkImageTo(ctx, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy region = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 },
                                     { (uint32_t)w, (uint32_t)h, 1 } };
        vkCmdCopyBufferToImage(cmd, d->tex[i].staging.buf, img->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                               &region);
        xrVkImageTo(ctx, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        d->tex[i].lastUse = ctx->gpuSerial;
        d->tex[i].valid = 1;
    }
    d->texValid = 1;
    d->readIndex = 0;
    return 1;
}

// Quarter resolution is enough: at 1920x1080 the measured edge width was the
// same 5 px, so the extra four times the pixels bought nothing (upstream
// initUpsample)
static int ensureUpsample(XrCtx* ctx, XrDepth* d, int videoW, int videoH) {
    int uw = videoW / 4, uh = videoH / 4;
    // Never downsample below the depth model's native resolution (e.g. 512x288
    // on a 1080p stream where W/4 is 480x270), while staying within video size.
    int minW = d->w < videoW ? d->w : videoW;
    int minH = d->h < videoH ? d->h : videoH;
    if (minW > 0 && uw < minW) uw = minW;
    if (minH > 0 && uh < minH) uh = minH;
    if (uw < 1) uw = 1;
    if (uh < 1) uh = 1;
    if (d->upsample.image && d->upsample.width == uw && d->upsample.height == uh) {
        return 1;
    }
    if (d->upsample.image || d->offsets.image) {
        // The video's size changed: the frame before may still sample them
        vkDeviceWaitIdle(ctx->vk->device);
        freeUpsample(ctx, d);
    }
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!xrVkImageMake(ctx, &d->upsample, uw, uh, MLXR_PASS_FORMAT, usage, VK_IMAGE_ASPECT_COLOR_BIT)
            || !xrVkImageMake(ctx, &d->offsets, uw, uh, MLXR_PASS_FORMAT, usage, VK_IMAGE_ASPECT_COLOR_BIT)) {
        LOGE("depth upsample images %dx%d could not be made", uw, uh);
        freeUpsample(ctx, d);
        return 0;
    }
    ctx->upsampleWidth = uw;
    ctx->upsampleHeight = uh;
    LOGI("depth upsample and offset search ready at %dx%d", uw, uh);
    return 1;
}

static XrDepth* depthState(XrCtx* ctx) {
    if (ctx->depth == NULL) {
        XrDepth* d = calloc(1, sizeof(XrDepth));
        if (d == NULL) return NULL;
        d->state = DEPTH_IDLE;
        d->rateSet = -1;
        d->paramsValid = 0;
        pthread_mutex_init(&d->lock, NULL);
        pthread_cond_init(&d->cond, NULL);
        ctx->depth = d;
    }
    return ctx->depth;
}

// "3-6", "7", "3,5,7" or a hex mask ("0x78")
static uint64_t parseCpus(const char* s) {
    if (s == NULL || *s == '\0') return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return strtoull(s, NULL, 16);
    uint64_t mask = 0;
    const char* p = s;
    while (*p) {
        char* end;
        long a = strtol(p, &end, 10);
        if (end == p) break;
        long b = a;
        p = end;
        if (*p == '-') {
            b = strtol(p + 1, &end, 10);
            p = end;
        }
        for (long c = a; c <= b && c < 64; c++) {
            if (c >= 0) mask |= 1ull << c;
        }
        if (*p == ',') p++;
    }
    return mask;
}

// Native (1.3.3): the Frame's Cortex-A720s, CPUs 3-6, where the model runs unless told otherwise
#define DEPTH_CPUS_DEFAULT 0x78ull
#define DEPTH_CPUS_DEFAULT_MIN 7

// The CPU mask for the model from MLXR_DEPTH_CPUS (NULL or empty: the
// default), and what it is in words for the log. 0 is the scheduler's choice.
static uint64_t depthCpus(const char* env, char* text, size_t cap) {
    if (env != NULL && env[0] != '\0') {
        uint64_t mask = strcmp(env, "any") == 0 ? 0 : parseCpus(env);
        if (mask) snprintf(text, cap, "0x%llx (MLXR_DEPTH_CPUS=%s)", (unsigned long long)mask, env);
        else snprintf(text, cap, "any (MLXR_DEPTH_CPUS=%s)", env);
        return mask;
    }
    long cpus = sysconf(_SC_NPROCESSORS_CONF);
    if (cpus < DEPTH_CPUS_DEFAULT_MIN) {
        snprintf(text, cap, "any (%ld CPUs, too few for the default 3-6)", cpus);
        return 0;
    }
    snprintf(text, cap, "0x%llx (3-6, the Cortex-A720s, default)", DEPTH_CPUS_DEFAULT);
    return DEPTH_CPUS_DEFAULT;
}

// ---- lifecycle -----------------------------------------------------------------------

static void stopStage(XrDepth* d) {
    if (!d->stageRunning) return;
    pthread_mutex_lock(&d->lock);
    d->stop = 1;
    pthread_cond_broadcast(&d->cond);
    pthread_mutex_unlock(&d->lock);
    pthread_join(d->stage, NULL);
    d->stageRunning = 0;
    d->stop = 0;
}

static void engineStop(XrCtx* ctx, XrDepth* d) {
    stopStage(d);
    if (d->engine != NULL) {
        if (d->ops->stop(d->engine) != 0) {
            // A run that never came back from the GPU: the thread is let go
            // and no model starts again in this process, so the next 3D
            // switch says it failed (mlxr_depth_start is NULL from now on)
            LOGE("3d: the depth thread did not stop in time (the GPU hung?), let go");
        } else {
            LOGEV("depth model stopped");
        }
        d->engine = NULL;
    }
    (void)ctx;
}

// The model will make no map this session: flat, with a toast saying so, and
// the 3D switch put away (native: upstream left the splash waiting on it and
// drew the flat synthetic map)
static void depthGaveUp(XrCtx* ctx, XrDepth* d, const char* why) {
    LOGE("3d: the depth model gave up (%s), the picture stays flat", why);
    engineStop(ctx, d);
    d->state = MLXR_DEPTH_FAILED;
    atomic_store_explicit(&ctx->depthGaveUp, 1, memory_order_relaxed);
    ctx->depthFailed = 1;
    ctx->stereoLive = 0;
    ctx->stereoWaiting = 0;
    ctx->stereoMode = DEPTH_MODE_OFF;
    ctx->stereoButtonReady = 0;
    ctx->warpRedraw = 1;
    snprintf(ctx->depthReason, sizeof(ctx->depthReason), "%s", ui_str(UIS_NATIVE_3D_FAILED));
    xrPanelsNotice(ctx, ui_str(UIS_NATIVE_3D_FAILED));
}

static void engineStart(XrCtx* ctx, XrDepth* d) {
    const XrDepthEngineOps* ops = g_ops;
    const char* path = xrDepthModelPath(ctx);
    const MlxrDepthModelSpec* spec = ops != NULL ? ops->spec((MlxrDepthModelId)ctx->depthModel) : NULL;
    if (ops == NULL || spec == NULL) {
        depthGaveUp(ctx, d, "no depth engine");
        return;
    }
    d->ops = ops;
    MlxrDepthConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.modelPath = path;
    // Native (lane depth-gpu): ncnn's Vulkan backend on the Frame's Adreno,
    // fp16 where the driver has it (MLXR_DEPTH_FP32 turns it off).
    // MLXR_DEPTH_CPU forces ncnn's CPU path, which runs fp32 (the flag is
    // cleared here, and the backend clears it for its own CPU fallback).
    // The threads count on the CPU path; the affinity holds the depth
    // thread on either path and ncnn's CPU workers on the CPU one.
    cfg.threads = ctx->depthThreads >= DEPTH_THREADS_MIN && ctx->depthThreads <= DEPTH_THREADS_MAX
            ? ctx->depthThreads : DEPTH_THREADS_DEFAULT;
    const char* threads = getenv("MLXR_DEPTH_THREADS");
    if (threads != NULL && atoi(threads) > 0) cfg.threads = atoi(threads);
    cfg.flags = MLXR_DEPTH_FP16 | MLXR_DEPTH_GPU;
    const char* fp32 = getenv("MLXR_DEPTH_FP32");
    if (fp32 != NULL && atoi(fp32) != 0) cfg.flags &= ~MLXR_DEPTH_FP16;
    const char* cpu = getenv("MLXR_DEPTH_CPU");
    if (cpu != NULL && atoi(cpu) != 0) cfg.flags &= ~(MLXR_DEPTH_GPU | MLXR_DEPTH_FP16);
    cfg.perSecond = heatDepthRate(ctx->depthGov.target, ctx->heatDepthCap);
    // Native: which CPUs the model's threads run on (MLXR_DEPTH_CPUS, e.g.
    // "3-6" or "0x78", "any" for the scheduler's choice; docs/dev/M6_REPORT.md).
    // Native (1.3.3, issue #6): unset, the Frame's four Cortex-A720s, CPUs 3-6
    // (docs/dev/reports/depth.md), which keeps the model off the X4 and the
    // little cores; a machine with fewer CPUs is left to the scheduler.
    char cpusText[64];
    d->cpuMask = depthCpus(getenv("MLXR_DEPTH_CPUS"), cpusText, sizeof(cpusText));
    cfg.cpuMask = d->cpuMask;
    cfg.warmupRuns = 0;
    depthParamsOf(ctx, &cfg.params);
    snprintf(d->modelName, sizeof(d->modelName), "%s", spec->name);
    d->startNs = nowMono();
    d->engine = ops->start(&cfg);
    if (d->engine == NULL) {
        depthGaveUp(ctx, d, "the depth thread did not start, or an earlier one hung on the GPU");
        return;
    }
    d->state = MLXR_DEPTH_LOADING;
    d->rateSet = cfg.perSecond;
    d->paramsSet = cfg.params;
    d->paramsValid = 1;
    if (cfg.flags & MLXR_DEPTH_GPU) {
        LOGEV("depth model %s starting: %s, GPU %s, %d maps/s", spec->name, path,
              cfg.flags & MLXR_DEPTH_FP16 ? "fp16" : "fp32", cfg.perSecond);
    } else {
        LOGEV("depth model %s starting: %s, %d threads, %s, %d maps/s, cpus %s", spec->name, path,
              cfg.threads, cfg.flags & MLXR_DEPTH_FP16 ? "fp16" : "fp32", cfg.perSecond, cpusText);
    }
}

// LOADING to READY or FAILED, polled each frame
static void enginePoll(XrCtx* ctx, XrDepth* d) {
    MlxrDepthState st = d->ops->state(d->engine);
    if (st == MLXR_DEPTH_LOADING) {
        return;
    }
    if (st == MLXR_DEPTH_FAILED) {
        char err[160] = "";
        d->ops->waitReady(d->engine, 0, err, sizeof(err));
        depthGaveUp(ctx, d, err[0] ? err : "the model did not load");
        return;
    }
    int w = 0, h = 0;
    d->ops->size(d->engine, &w, &h);
    if (w <= 0 || h <= 0 || !depthSizeOk(w, h)) {
        depthGaveUp(ctx, d, "the model's size is out of range");
        return;
    }
    if (d->gpuReady && (w != d->w || h != d->h)) {
        vkDeviceWaitIdle(ctx->vk->device);
        freeGpu(ctx, d);
    }
    d->w = w;
    d->h = h;
    ctx->depthTexW = w;
    ctx->depthTexH = h;
    if (!d->gpuReady) {
        if (!makeModelGpu(ctx, d)) {
            freeGpu(ctx, d);
            depthGaveUp(ctx, d, "the depth staging could not be made");
            return;
        }
        d->gpuReady = 1;
    }
    d->device = ctx->vk->device;
    d->timeline = ctx->gpuTimeline;
    if (d->timeline == VK_NULL_HANDLE) {
        depthGaveUp(ctx, d, "no frame timeline to wait on");
        return;
    }
    d->stop = 0;
    if (pthread_create(&d->stage, NULL, stageMain, d) != 0) {
        depthGaveUp(ctx, d, "the stage thread did not start");
        return;
    }
    d->stageRunning = 1;
    d->state = MLXR_DEPTH_READY;
    MlxrDepthStats s;
    d->ops->stats(d->engine, &s);
    LOGEV("depth model %s ready after %.0f ms: %dx%d, %s, load %.0f ms, warm up %.0f ms, %d GPU slices",
          d->modelName, (nowMono() - d->startNs) / 1e6, w, h, s.gpu ? "GPU" : "CPU", s.loadMs, s.warmupMs,
          s.gpu ? s.chunks + 1 : 0);
    if (s.chunks < s.chunksWanted) {
        // The slicing milestones are blob names of the shipped export
        // (depth/ncnn_backend.cpp): a re-export that renamed them runs in
        // fewer, longer submissions that hold the GPU from the VR frames
        LOGW("3d: only %d of the %d depth slicing milestones are in the model, its GPU runs go in longer pieces",
             s.chunks, s.chunksWanted);
    }
    // The 3D was on while it loaded: the frame in hand is the first capture,
    // drawn again for it when no other comes
    d->forceCapture = ctx->stereoLive;
    if (ctx->stereoLive) {
        ctx->warpRedraw = 1;
    }
}

// The newest map into the next texture of the rotation (upstream's stage
// thread upload, natively a copy in the frame's command buffer)
static void uploadMap(XrCtx* ctx, XrDepth* d) {
    const MlxrDepthResult* r = d->ops->acquire(d->engine, d->haveSeq);
    if (r == NULL) {
        return;
    }
    int slot = d->writeIndex;
    DepthTex* t = &d->tex[slot];
    if (t->lastUse > ctx->gpuDone) {
        // A frame still in flight may read the staging or the texture: left
        // for a later frame (with one frame in flight this never happens)
        d->uploadBlocked++;
        d->ops->release(d->engine, r);
        return;
    }
    if (r->width != d->w || r->height != d->h) {
        d->ops->release(d->engine, r);
        return;
    }
    memcpy(t->staging.map, r->rgba, (size_t)d->w * d->h * 4);
    t->frameId = r->frameId;
    t->seq = r->seq;
    t->captureNs = r->captureNs;
    t->submitNs = r->submitNs;
    d->haveSeq = r->seq;
    d->ops->release(d->engine, r);
    VkCommandBuffer cmd = ctx->frameCmd;
    xrVkImageTo(ctx, &t->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy region = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 },
                                 { (uint32_t)d->w, (uint32_t)d->h, 1 } };
    vkCmdCopyBufferToImage(cmd, t->staging.buf, t->img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    xrVkImageTo(ctx, &t->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    t->lastUse = ctx->gpuSerial;
    t->valid = 1;
    if (d->uploads > 0 && t->frameId < d->lastFrameId) {
        d->frameIdBackwards++;
    }
    d->lastFrameId = t->frameId;
    d->uploads++;
    // Always the next slot in the rotation, never a function of where the
    // frame loop reads, which keeps it off a slot a draw could be on
    d->readIndex = slot;
    d->writeIndex = (slot + 1) % DEPTH_TEX_COUNT;
    atomic_fetch_add_explicit(&ctx->depthStagedIndex, 1, memory_order_release);
    if (!d->texValid) {
        // The first map: a picture standing still takes its depth now
        ctx->warpRedraw = 1;
    }
    d->texValid = 1;
    if (!d->saidFirstMap) {
        d->saidFirstMap = 1;
        LOGEV("depth: first map up %.0f ms after the model started (frame %llu)", (nowMono() - d->startNs) / 1e6,
              (unsigned long long)t->frameId);
    }
}

// Native (1.3.3): the model chosen on the 3D tab (xrDepthChangeModel), first
// thing in the frame, before anything of this frame's has touched the depth
// images: the engine stopped, the GPU idle, everything the old model's size
// made freed, and the state made again from nothing for the new one, which
// starts the way the first one did, the 3D flat until its first map lands.
static void changeModel(XrCtx* ctx) {
    int model = ctx->depthModelNext - 1;
    ctx->depthModelNext = 0;
    const MlxrDepthModelSpec* spec = g_ops != NULL ? g_ops->spec((MlxrDepthModelId)model) : NULL;
    if (spec == NULL) {
        return;
    }
    if (ctx->depth != NULL) {
        if (ctx->vk != NULL && ctx->vk->device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(ctx->vk->device);
        }
        xrDepthDestroy(ctx);
    }
    ctx->depthModel = model;
    ctx->depthTexW = spec->width;
    ctx->depthTexH = spec->height;
    if (ctx->stereoLive && ctx->stereoMode == DEPTH_MODE_MODEL) {
        ctx->stereoWaiting = 1;
        ctx->stereoWaitIndex = atomic_load_explicit(&ctx->depthStagedIndex, memory_order_acquire);
        ctx->stereoWaitNs = nowNs();
    }
    ctx->warpRedraw = 1;
    LOGEV("3d: depth model now %s (%dx%d), starting", spec->name, spec->width, spec->height);
    // Another model is another workload: a rate Full failed at says nothing
    // about Light, and the other way round. The heat guard's cap
    // (heatDepthCap) stays, and engineStart starts the new model under it.
    resetDepthGovernor(ctx, "depth model changed");
}

// Native (lane sbs-ipd): [3d] ipd_aware. The eye distance as the headset has it now, and with it the separation
// and the pair's shift this frame's picture is drawn with.
static void ipdFrame(XrCtx* ctx) {
    int64_t now = nowMono();
    if (ctx->sessionRunning && ctx->session != XR_NULL_HANDLE && ctx->localSpace != XR_NULL_HANDLE) {
        const XrViewStateFlags WANT = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_POSITION_TRACKED_BIT
                | XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
        XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO };
        li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        li.displayTime = ctx->predictedDisplayTime;
        li.space = ctx->localSpace;
        XrViewState vs = { XR_TYPE_VIEW_STATE };
        XrView views[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
        uint32_t n = 0;
        if (XR_SUCCEEDED(xrLocateViews(ctx->session, &li, &vs, 2, &n, views)) && n >= 2) {
            const XrVector3f* l = &views[0].pose.position;
            const XrVector3f* r = &views[1].pose.position;
            float dx = r->x - l->x, dy = r->y - l->y, dz = r->z - l->z;
            if (ipdStep(&ctx->ipd, (vs.viewStateFlags & WANT) == WANT, sqrtf(dx * dx + dy * dy + dz * dz), now)) {
                LOGEV("3d: IPD %.1f mm from the headset", ipdInUse(&ctx->ipd, now) * 1000.0f);
            }
        }
    }
    float zoom[4];
    xrPicturePart(ctx, zoom);
    float ipd = ipdInUse(&ctx->ipd, now), shown = ctx->screenWidth / zoom[2];
    float separation = ipdSeparation(ctx->separationCurrent, ctx->convergence, shown, ipd);
    float shift = ipdPairShift(xrDepthSbsShift(ctx->convergence), shown, ipd);
    if (ctx->stereoLive && (separation != ctx->ipdSeparation || shift != ctx->ipdShift)) {
        ctx->warpRedraw = 1;   // on a picture standing still too
    }
    ctx->ipdSeparation = separation;
    ctx->ipdShift = shift;
}

// With the 3D off, or a picture that needs no model (a PC's pair, a look
// without depth), for a while: the model stays loaded (the 3D comes back at
// once), but ncnn's pooled GPU memory for its runs goes back (DEPTH_TRIM_NS).
// The engine only notes the asking, so it may still be loading.
static void trimIdle(XrDepth* d, int live, int64_t now) {
    if (d == NULL || d->engine == NULL) {
        return;
    }
    if (live) {
        d->offNs = 0;
        d->trimmed = 0;
    }
    else if (d->offNs == 0) {
        d->offNs = now;
    }
    else if (!d->trimmed && now - d->offNs >= xrDepthTrimNs && d->ops->trim != NULL) {
        d->ops->trim(d->engine);
        d->trimmed = 1;
        LOGI("3d: depth model idle for %lld s, its GPU memory for its runs handed back",
             (long long)(xrDepthTrimNs / 1000000000LL));
    }
}

// A PC with nothing new to show may send no frames, and the last one was
// warped with the map of the picture before it: once, it goes to the model if
// it hadn't, and is drawn again with the map that comes back.
static void stillPicture(XrCtx* ctx, XrDepth* d, int64_t now) {
    // (only a running model: without one it would be drawn flat, and asked for again)
    if (d->state != MLXR_DEPTH_READY || !ctx->stereoLive || ctx->stereoWaiting || !d->texValid || d->newNs == 0
            || now - d->newNs < DEPTH_STILL_NS) {
        return;
    }
    if (d->heldCaptured) {
        uint64_t seq = d->tex[d->readIndex].seq;
        if (seq != d->drawnSeq && seq != d->askedSeq) {
            d->askedSeq = seq;
            ctx->warpRedraw = 1;
        }
    }
    else if (now - d->stillNs >= DEPTH_STILL_NS) {
        // (again only after as long: a capture can find no buffer free)
        d->stillNs = now;
        d->forceCapture = 1;
        ctx->warpRedraw = 1;
    }
}

// By the engine's own word: d->state only follows it in enginePoll
static int modelLoading(XrDepth* d) {
    return d != NULL && d->engine != NULL && d->ops->state(d->engine) == MLXR_DEPTH_LOADING;
}

void xrDepthFrame(XrCtx* ctx) {
    // What is in force this frame (upstream nativeEndFrame): the panel's
    // separation over the preference, and the debug knob over both
    float separation = ctx->panelSeparation >= 0.0f ? ctx->panelSeparation : ctx->separationPref;
    if (ctx->separationOverride >= 0.0f) {
        separation = ctx->separationOverride;
    }
    ctx->separationCurrent = separation;
    if (ctx->ipdAware) {
        ipdFrame(ctx);
    }
    // Not while a model loads: stopping it there holds the frame loop until the load is done
    if (ctx->depthModelNext > 0 && !modelLoading(ctx->depth)) {
        changeModel(ctx);
    }
    if (ctx->stereoMode == DEPTH_MODE_OFF || ctx->vk == NULL) {
        trimIdle(ctx->depth, 0, nowMono());
        return;
    }
    if (ctx->stereoMode == DEPTH_MODE_SBS) {
        // Native (PLAN 4.3): the host drew the pair, so there is nothing to
        // make, upload or wait for. A model that ran before idles here, and
        // the Depth cell brings it back as if the 3D had been off.
        if (ctx->depth != NULL) {
            ctx->depth->wasLive = 0;
            trimIdle(ctx->depth, 0, nowMono());
        }
        ctx->stereoWaiting = 0;
        return;
    }
    XrDepth* d = depthState(ctx);
    if (d == NULL) return;
    int64_t now = nowMono();

    if (ctx->stereoMode != DEPTH_MODE_MODEL) {
        // A test pattern: its textures, filled once
        if (!d->gpuReady && !d->gpuFailed && ctx->frameCmd != VK_NULL_HANDLE) {
            d->w = ctx->depthTexW;
            d->h = ctx->depthTexH;
            if (!makeTextures(ctx, d)) {
                LOGE("3d: test pattern textures could not be made");
                d->gpuFailed = 1;
                freeGpu(ctx, d);
                return;
            }
            d->gpuReady = 1;
            fillSynthetic(ctx, d);
            ctx->warpRedraw = 1;
            LOGEV("3d: test pattern %d up at %dx%d", ctx->stereoMode, d->w, d->h);
        }
        if (ctx->stereoWaiting) {
            ctx->stereoWaiting = 0;
        }
        return;
    }

    // The model starts the first time the 3D is on (native: not before, so a
    // session that never turns it on never pays for it)
    if (d->state == DEPTH_IDLE && ctx->stereoLive && !ctx->depthFailed) {
        engineStart(ctx, d);
    }
    // (one on its way out for another isn't taken in, nor its failure said)
    if (d->state == MLXR_DEPTH_LOADING && ctx->depthModelNext == 0) {
        enginePoll(ctx, d);
    }
    if (d->state == MLXR_DEPTH_READY && d->engine != NULL && d->ops->state(d->engine) == MLXR_DEPTH_FAILED) {
        depthGaveUp(ctx, d, "runtime failure");
        return;
    }
    if (d->state != MLXR_DEPTH_READY) {
        return;
    }

    // Back on: the averages and the cut detector start again, and the frame
    // in hand is captured at once whatever the rate says
    if (ctx->stereoLive && !d->wasLive) {
        d->ops->reset(d->engine);
        d->forceCapture = 1;
        d->backNs = now;
    }
    trimIdle(d, ctx->stereoLive, now);
    d->wasLive = ctx->stereoLive;

    // The governor's target (xr_display.c depthGovernorWindow) is the rate the
    // model holds to. Native (lane heat-guard): under the heat guard's cap.
    int rateNow = heatDepthRate(ctx->depthGov.target, ctx->heatDepthCap);
    if (rateNow != d->rateSet) {
        LOGI("depth rate: %d maps/s to the model (was %d)%s", rateNow, d->rateSet,
             rateNow < ctx->depthGov.target ? ", capped for heat" : "");
        d->ops->setRate(d->engine, rateNow);
        d->rateSet = rateNow;
    }
    MlxrDepthParams want;
    depthParamsOf(ctx, &want);
    if (!d->paramsValid || !depthParamsSame(&want, &d->paramsSet)) {
        d->ops->setParams(d->engine, &want);
        d->paramsSet = want;
        d->paramsValid = 1;
    }

    if (ctx->frameCmd != VK_NULL_HANDLE && ctx->stereoLive) {
        uploadMap(ctx, d);
    }

    // Back on and waiting flat: a map made since the switch has landed, or
    // the wait is over (native: "made since" is the map's submit time, so a
    // capture queued before the 3D went off does not count)
    if (ctx->stereoWaiting) {
        const DepthTex* t = &d->tex[d->readIndex];
        int fresh = d->texValid && t->submitNs >= ctx->stereoWaitNs;
        if (fresh || now - ctx->stereoWaitNs > STEREO_WAIT_NS) {
            ctx->stereoWaiting = 0;
            ctx->warpRedraw = 1;
            LOGI("3d warping again after %.0f ms%s", (now - ctx->stereoWaitNs) / 1e6,
                 fresh ? "" : " (no fresh map yet)");
        }
    }
    stillPicture(ctx, d, now);
}

// ---- per picture ---------------------------------------------------------------------

// 1 when it was taken
static int recordCapture(XrCtx* ctx, XrDepth* d, const MlxrVideo* video, uint64_t frameIndex, int64_t frameNs) {
    DepthPair* p = NULL;
    pthread_mutex_lock(&d->lock);
    for (int i = 0; i < DEPTH_PAIRS; i++) {
        if (d->pairs[i].state == PAIR_FREE) {
            p = &d->pairs[i];
            break;
        }
    }
    pthread_mutex_unlock(&d->lock);
    if (p == NULL) {
        // Upstream: with no pair free the frame loop skips, never waits
        d->skipsNoPair++;
        return 0;
    }
    VkCommandBuffer cmd = ctx->frameCmd;
    xrGpuTimeBegin(ctx, GPU_DOWNSCALE);
    xrVkImageTo(ctx, &d->downscale, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    MlxrTarget t;
    memset(&t, 0, sizeof(t));
    t.view = d->downscale.view;
    t.format = MLXR_PASS_FORMAT;
    t.rect.extent = (VkExtent2D){ (uint32_t)d->w, (uint32_t)d->h };
    mlxr_pass_downscale(ctx->passes, cmd, &t, video);
    xrVkImageTo(ctx, &d->downscale, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy region = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 },
                                 { (uint32_t)d->w, (uint32_t)d->h, 1 } };
    vkCmdCopyImageToBuffer(cmd, d->downscale.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, p->hb.buf, 1, &region);
    VkBufferMemoryBarrier bb = { VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
    bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    bb.srcQueueFamilyIndex = bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer = p->hb.buf;
    bb.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &bb, 0,
                         NULL);
    xrGpuTimeEnd(ctx, GPU_DOWNSCALE);
    pthread_mutex_lock(&d->lock);
    if (p->state != PAIR_FREE) {
        d->pairReuseBad++;
    }
    p->state = PAIR_RECORDED;
    p->value = ctx->gpuSerial;
    p->frameId = frameIndex;
    p->captureNs = frameNs;
    pthread_mutex_unlock(&d->lock);
    d->captures++;
    return 1;
}

// Native (PLAN 4.3): a pair the host drew. No capture for the model, no
// upsample, no offset search: each eye reads its own half, moved sideways by
// the convergence track (the halves apart for more than 0.5, together for
// less), eye 0 the left (or top) half, or the other with [3d] swap_eyes (native,
// lane depth3d-160): the pair's own, so the convergence track keeps its way and
// the depth model's 3D is never turned round. [debug] eye_swap is the layers'
// (which image each eye's view shows), for both; the two on undo each other here.
// Switched off, the frame is drawn whole, flat (native, lane picture-160: it was
// the left eye's half alone).
static void sbsPicture(XrCtx* ctx, const MlxrVideo* video, XrDepthDraw* out) {
    int eyes = ctx->stereoLive ? 2 : 1;
    int split = eyes != 2 ? MLXR_SPLIT_NONE : ctx->stereoSource == STEREO_SOURCE_TB ? MLXR_SPLIT_TB : MLXR_SPLIT_SBS;
    float shift = eyes != 2 ? 0.0f : ctx->ipdAware ? ctx->ipdShift : xrDepthSbsShift(ctx->convergence);
    out->eyes = eyes;
    for (int eye = 0; eye < eyes; eye++) {
        MlxrWarpParams* w = &out->eye[eye];
        w->eye = eye;
        w->convergence = ctx->convergence;
        w->srcInset = ctx->srcInsetOn ? 0.5f / (float)video->width : -1.0f;
        w->split = split;
        w->half = sbsEyeHalf(eye, ctx->swapEyes);
        // More than 0.5 sends the picture behind the screen: the left eye's
        // half moves left (reads further right), the right eye's right
        w->shift = eye == 0 ? shift : -shift;
        w->tint[0] = w->tint[1] = w->tint[2] = 1.0f;
    }
}

void xrDepthPicture(XrCtx* ctx, const MlxrVideo* video, int newFrame, uint64_t frameIndex, int64_t frameNs,
                    XrDepthDraw* out) {
    memset(out, 0, sizeof(*out));
    out->eyes = 1;
    if (ctx->stereoMode == DEPTH_MODE_SBS) {
        sbsPicture(ctx, video, out);
        return;
    }
    const float W = (float)video->width;
    float separation = ctx->ipdAware ? ctx->ipdSeparation : ctx->separationCurrent;
    XrDepth* d = ctx->depth;
    VkCommandBuffer cmd = ctx->frameCmd;
    int model = ctx->stereoMode == DEPTH_MODE_MODEL;
    int ready = d != NULL && cmd != VK_NULL_HANDLE
            && (model ? d->state == MLXR_DEPTH_READY : d->gpuReady);
    if (d != NULL && newFrame) {
        d->newNs = nowMono();
        d->heldCaptured = 0;
    }

    // The capture for the model, by time since the last rather than by frame
    // count (upstream nativeDepthDue), only with the 3D on
    if (ready && model && ctx->stereoLive) {
        int due = 0;
        if (d->forceCapture) {
            due = 1;
            d->forceCapture = 0;
        }
        else if (newFrame) {
            due = d->ops->due(d->engine, nowMono());
        }
        if (due) {
            d->heldCaptured |= recordCapture(ctx, d, video, frameIndex, frameNs);
        }
    }

    // Both eyes warped, unless the 3D is off or has only just come back on
    // and is waiting for a fresh map (native: or no map has come yet). Then
    // the frame is drawn once, flat, and none of the depth passes run.
    int haveMap = ready && d->texValid;
    int warping = ctx->stereoMode != DEPTH_MODE_OFF && ctx->stereoLive && !ctx->stereoWaiting && haveMap;
    int upsampling = warping && model && ctx->upsampleEnabled;
    if (upsampling && !ensureUpsample(ctx, d, (int)video->width, (int)video->height)) {
        upsampling = 0;
    }
    int occluding = upsampling && ctx->occlusionEnabled && separation > 0.0f;
    // 3D Eye Balance: the left eye is shifted by shareL separations and the
    // right by shareR, 1 each when even. The searches reach as far as the
    // larger of the two takes a pixel.
    float shareL, shareR;
    eyeShares(ctx->eyeBalance, &shareL, &shareR);
    float reach = eyeShareReach(ctx->eyeBalance);
    VkImageView mapView = haveMap ? d->tex[d->readIndex].img.view : VK_NULL_HANDLE;
    if (haveMap && warping) {
        d->tex[d->readIndex].lastUse = ctx->gpuSerial;
        d->drawnSeq = d->tex[d->readIndex].seq;
    }
    int lowResW = ctx->upsampleWidth > 0 ? ctx->upsampleWidth : (int)video->width / 4;

    // Runs every video frame rather than only when new depth lands, which
    // also re-snaps a map a few frames old onto the colour edges of the frame
    // it is actually warping
    if (upsampling) {
        xrGpuTimeBegin(ctx, GPU_UPSAMPLE);
        xrVkImageTo(ctx, &d->upsample, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        MlxrTarget t;
        memset(&t, 0, sizeof(t));
        t.view = d->upsample.view;
        t.format = MLXR_PASS_FORMAT;
        t.rect.extent = (VkExtent2D){ (uint32_t)d->upsample.width, (uint32_t)d->upsample.height };
        MlxrUpsampleParams up;
        memset(&up, 0, sizeof(up));
        up.video = *video;
        up.depth = mapView;
        up.depthWidth = (uint32_t)d->w;
        up.depthHeight = (uint32_t)d->h;
        up.sigmaR = ctx->upsampleSigmaR;
        up.sharp = ctx->depthSharp;
        mlxr_pass_upsample(ctx->passes, cmd, &t, &up);
        xrVkImageTo(ctx, &d->upsample, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        xrGpuTimeEnd(ctx, GPU_UPSAMPLE);
        lowResW = d->upsample.width;
    }
    // Both eyes in one pass, since they search the same depth reads
    if (occluding) {
        xrGpuTimeBegin(ctx, GPU_OFFSET);
        xrVkImageTo(ctx, &d->offsets, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        MlxrTarget t;
        memset(&t, 0, sizeof(t));
        t.view = d->offsets.view;
        t.format = MLXR_PASS_FORMAT;
        t.rect.extent = (VkExtent2D){ (uint32_t)d->offsets.width, (uint32_t)d->offsets.height };
        MlxrOffsetParams op;
        memset(&op, 0, sizeof(op));
        op.depth = d->upsample.view;
        op.dispTexels = separation * (float)d->upsample.width * reach;
        op.convergence = ctx->convergence;
        op.balance = ctx->eyeBalance;
        op.holeStretch = ctx->holeFill ? MLXR_HOLE_STRETCH : 0.0f;
        mlxr_pass_offset(ctx->passes, cmd, &t, &op);
        xrVkImageTo(ctx, &d->offsets, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        xrGpuTimeEnd(ctx, GPU_OFFSET);
    }

    // Mono is a single full width draw with zero disparity, which with the 3D
    // switched off lands in the left half of the double wide chain. Stereo
    // draws the left eye into the left half and the right eye into the right
    // half, with opposite disparity signs. Native (lane eye-swapchains): or
    // each eye into an image of its own (xrDepthRecordWarpEyes), the curved and
    // 3D picture's.
    int eyes = warping ? 2 : 1;
    out->eyes = eyes;
    out->upsampled = upsampling;
    out->occluded = occluding;
    for (int eye = 0; eye < eyes; eye++) {
        MlxrWarpParams* w = &out->eye[eye];
        // Either the raw map or the edge aware upsample of it; both carry
        // depth in alpha, so the warp does not care which it got
        w->depth = upsampling ? d->upsample.view : mapView;
        w->offsets = occluding ? d->offsets.view : VK_NULL_HANDLE;
        w->occlusion = occluding;
        w->convergence = ctx->convergence;
        w->dispTexels = separation * (float)lowResW * reach;
        w->lowResWidth = (float)lowResW;
        // Half a texel of the frame, which the shifted sample is held inside,
        // or with the clamp off a whole frame outside either edge
        w->srcInset = ctx->srcInsetOn ? 0.5f / W : -1.0f;
        w->edgeFade = (float)ctx->edgeFadePx / W;
        // Mono never uses the depth it reads, so it keeps the single fetch
        w->depthCubic = ctx->depthCubic && eyes == 2;
        w->showDepth = ctx->depthDebug && mapView != VK_NULL_HANDLE;
        w->eye = eye;
        w->disparity = 0.0f;
        if (eyes == 2 && ctx->stereoMode != DEPTH_MODE_EYETEST) {
            w->disparity = eye == 0 ? separation * shareL : -separation * shareR;
        }
        w->barTest = ctx->stereoMode == DEPTH_MODE_SHIFTTEST;
        w->tint[0] = w->tint[1] = w->tint[2] = 1.0f;
        if (ctx->stereoMode == DEPTH_MODE_EYETEST) {
            // Half 0 red, half 1 blue
            w->tint[0] = eye == 0 ? 1.0f : 0.2f;
            w->tint[1] = 0.2f;
            w->tint[2] = eye == 0 ? 0.2f : 1.0f;
        }
    }

    // How far behind the picture the depth it is warped with is (upstream's
    // Depth age: from the frame the live map was captured from to now)
    if (warping && model && newFrame) {
        const DepthTex* t = &d->tex[d->readIndex];
        if (t->captureNs > 0 && t->captureNs >= d->backNs) {
            double ageMs = (nowMono() - t->captureNs) / 1e6;
            d->ageMsSum += ageMs;
            d->ageFramesSum += frameIndex >= t->frameId ? (double)(frameIndex - t->frameId) : 0.0;
            d->ageSamples++;
            if (ageMs > d->ageWorstMs) d->ageWorstMs = ageMs;
            d->lastAgeMs = d->lastAgeMs == 0.0f ? (float)ageMs : d->lastAgeMs * 0.95f + (float)ageMs * 0.05f;
        }
    }
}

void xrDepthRecordWarpEyes(XrCtx* ctx, VkCommandBuffer cmd, const MlxrTarget eyes[2], const MlxrWarpParams* common,
                           const XrDepthDraw* draw) {
    for (int eye = 0; eye < draw->eyes; eye++) {
        const MlxrTarget* t = &eyes[eye];
        const MlxrWarpParams* e = &draw->eye[eye];
        MlxrWarpParams w = *common;
        w.depth = e->depth;
        w.offsets = e->offsets;
        w.disparity = e->disparity;
        w.eye = e->eye;
        w.convergence = e->convergence;
        w.dispTexels = e->dispTexels;
        w.lowResWidth = e->lowResWidth;
        w.srcInset = e->srcInset;
        w.edgeFade = e->edgeFade;
        w.occlusion = e->occlusion;
        w.depthCubic = e->depthCubic;
        w.showDepth = e->showDepth;
        w.barTest = e->barTest;
        w.split = e->split;
        w.half = e->half;
        w.shift = e->shift;
        // Native (PLAN 4b.6): the part of the picture shown, the same for both eyes and
        // inside the eye's half when there is one
        float zoom[4];
        xrPictureDraw(ctx, zoom);
        w.zoomX = zoom[0];
        w.zoomY = zoom[1];
        w.zoomSize = zoom[2];
        for (int c = 0; c < 3; c++) w.tint[c] = common->tint[c] * e->tint[c];
        mlxr_pass_warp(ctx->passes, cmd, t, &w);
    }
}

void xrDepthRecordWarp(XrCtx* ctx, VkCommandBuffer cmd, const MlxrTarget* target, const MlxrWarpParams* common,
                       const XrDepthDraw* draw) {
    // The halves of one double wide target
    MlxrTarget eyes[2] = { *target, *target };
    eyes[1].rect.offset.x += (int32_t)target->rect.extent.width;
    xrDepthRecordWarpEyes(ctx, cmd, eyes, common, draw);
}

void xrDepthSubmitted(XrCtx* ctx, uint64_t serial) {
    XrDepth* d = ctx->depth;
    if (d == NULL || !d->gpuReady) return;
    int any = 0;
    pthread_mutex_lock(&d->lock);
    for (int i = 0; i < DEPTH_PAIRS; i++) {
        if (d->pairs[i].state == PAIR_RECORDED && d->pairs[i].value <= serial) {
            d->pairs[i].state = PAIR_QUEUED;
            any = 1;
        }
    }
    if (any) pthread_cond_broadcast(&d->cond);
    pthread_mutex_unlock(&d->lock);
}

// ---- numbers -------------------------------------------------------------------------

void xrDepthGetInfo(XrCtx* ctx, XrDepthInfo* info) {
    memset(info, 0, sizeof(*info));
    info->engineState = -1;
    XrDepth* d = ctx->depth;
    if (d == NULL) return;
    info->engineState = d->state;
    info->mapW = d->w;
    info->mapH = d->h;
    info->captures = d->captures;
    info->skipsNoPair = d->skipsNoPair;
    info->uploads = d->uploads;
    info->uploadBlocked = d->uploadBlocked;
    info->lastFrameId = d->lastFrameId;
    info->frameIdBackwards = d->frameIdBackwards;
    info->readIndex = d->readIndex;
    info->rateSet = d->rateSet;
    info->ageMsAvg = d->ageSamples ? d->ageMsSum / d->ageSamples : 0.0;
    info->ageFramesAvg = d->ageSamples ? d->ageFramesSum / d->ageSamples : 0.0;
    pthread_mutex_lock(&d->lock);
    info->submitted = d->submitted;
    info->submitFailed = d->submitFailed;
    info->pairReuseBad = d->pairReuseBad;
    info->stageWaitMsAvg = d->stageRuns ? (float)(d->stageWaitMs / d->stageRuns) : 0.0f;
    info->submitMsAvg = d->stageRuns ? (float)(d->submitMs / d->stageRuns) : 0.0f;
    pthread_mutex_unlock(&d->lock);
    for (int i = 0; i < DEPTH_TEX_COUNT; i++) {
        info->depthView[i] = d->tex[i].img.view;
        info->depthImage[i] = d->tex[i].img.image;
    }
    if (d->state == MLXR_DEPTH_READY && d->engine != NULL) {
        MlxrDepthStats st;
        d->ops->stats(d->engine, &st);
        info->maps = st.maps;
        info->replaced = st.replaced;
        info->mapsPerSecond = st.mapsPerSecond;
        info->modelMsAvg = st.modelMsAvg;
        info->modelMsP95 = st.modelMsP95;
        info->latencyMsAvg = st.latencyMsAvg;
        info->loadMs = st.loadMs;
        info->warmupMs = st.warmupMs;
        info->threads = st.threads;
    }
    info->upsampleImage = d->upsample.image;
    info->offsetImage = d->offsets.image;
    info->downscaleImage = d->downscale.image;
}

// Native (PLAN 4.3): the host-rendered pair's layout, for the stats
static const char* sbsName(XrCtx* ctx) {
    if (ctx->stereoSource == STEREO_SOURCE_TB) {
        return ctx->sbsFull ? "top-bottom, full size" : "top-bottom, half size";
    }
    return ctx->sbsFull ? "side by side, full size" : "side by side, half size";
}

static const char* patternName(int mode) {
    switch (mode) {
    case DEPTH_MODE_FLAT: return "flat";
    case DEPTH_MODE_RAMP: return "ramp";
    case DEPTH_MODE_BLOB: return "blob";
    case DEPTH_MODE_EYETEST: return "eye test";
    case DEPTH_MODE_SHIFTTEST: return "shift test";
    default: return "?";
    }
}

void xrDepthStatsLine(XrCtx* ctx, char* buf, int len) {
    buf[0] = '\0';
    XrDepth* d = ctx->depth;
    if (ctx->stereoMode == DEPTH_MODE_OFF) {
        if (ctx->depthFailed) snprintf(buf, (size_t)len, "3d off (depth model failed)");
        return;
    }
    if (ctx->stereoMode == DEPTH_MODE_SBS) {
        snprintf(buf, (size_t)len, "3d %s, host-rendered pair (%s), no depth passes, %d eyes drawn",
                 ctx->stereoLive ? "on" : "off", sbsName(ctx), ctx->drawnEyes);
        return;
    }
    if (ctx->stereoMode != DEPTH_MODE_MODEL) {
        snprintf(buf, (size_t)len, "3d %s, test pattern %s, %d eyes drawn", ctx->stereoLive ? "on" : "off",
                 patternName(ctx->stereoMode), ctx->drawnEyes);
        return;
    }
    if (d == NULL || d->state == DEPTH_IDLE) {
        snprintf(buf, (size_t)len, "3d %s, depth model not started", ctx->stereoLive ? "on" : "off");
        return;
    }
    if (d->state == MLXR_DEPTH_LOADING) {
        snprintf(buf, (size_t)len, "3d %s, depth model %s loading", ctx->stereoLive ? "on" : "off", d->modelName);
        return;
    }
    MlxrDepthStats s;
    d->ops->stats(d->engine, &s);
    d->lastStats = s;
    uint64_t replaced = s.replaced - d->winReplaced;
    uint64_t skips = d->skipsNoPair - d->winSkips;
    d->winReplaced = s.replaced;
    d->winSkips = d->skipsNoPair;
    if (!ctx->stereoLive) {
        snprintf(buf, (size_t)len, "3d off, depth model idle (%llu maps so far)", (unsigned long long)s.maps);
        return;
    }
    double age = d->ageSamples ? d->ageMsSum / d->ageSamples : 0.0;
    double ageFrames = d->ageSamples ? d->ageFramesSum / d->ageSamples : 0.0;
    pthread_mutex_lock(&d->lock);
    float stage = d->stageRuns ? (float)((d->stageWaitMs + d->submitMs) / d->stageRuns) : 0.0f;
    pthread_mutex_unlock(&d->lock);
    snprintf(buf, (size_t)len,
             "3d on%s, %s %.1f maps/s (target %d%s), model %.1f ms (p95 %.1f), stage %.1f ms, capture to display "
             "%.0f ms avg (%.1f frames, worst %.0f), skipped %llu (no buffer %llu, replaced %llu), %d eyes drawn",
             ctx->stereoWaiting ? " (waiting)" : "", d->modelName, s.mapsPerSecond,
             heatDepthRate(ctx->depthGov.target, ctx->heatDepthCap),
             heatDepthRate(ctx->depthGov.target, ctx->heatDepthCap) < ctx->depthGov.target ? ", heat cap" : "",
             s.modelMsAvg, s.modelMsP95, stage, age, ageFrames, d->ageWorstMs,
             (unsigned long long)(skips + replaced), (unsigned long long)skips, (unsigned long long)replaced,
             ctx->drawnEyes);
    d->ageMsSum = d->ageFramesSum = d->ageWorstMs = 0.0;
    d->ageSamples = 0;
}

void xrDepthOverlay(XrCtx* ctx, char* buf, int len) {
    buf[0] = '\0';
    XrDepth* d = ctx->depth;
    if (ctx->stereoMode == DEPTH_MODE_OFF) {
        return;
    }
    if (ctx->stereoMode == DEPTH_MODE_SBS) {
        snprintf(buf, (size_t)len, "3D: %s, from the PC (%s)", ctx->stereoLive ? "on" : "off", sbsName(ctx));
        return;
    }
    if (ctx->stereoMode != DEPTH_MODE_MODEL) {
        snprintf(buf, (size_t)len, "3D: %s, test pattern %s", ctx->stereoLive ? "on" : "off",
                 patternName(ctx->stereoMode));
        return;
    }
    // Switched off from the bar or the 3D tab, the model's numbers are the
    // last ones it had and mean nothing, so they make way for saying so
    if (!ctx->stereoLive) {
        snprintf(buf, (size_t)len, "%s", d != NULL && d->state == MLXR_DEPTH_READY ? "3D: off, depth model idle"
                                                                                   : "3D: off");
        return;
    }
    if (d == NULL || d->state != MLXR_DEPTH_READY) {
        snprintf(buf, (size_t)len, "%s", ui_str(UIS_NATIVE_3D_LOADING));
        return;
    }
    MlxrDepthStats s;
    d->ops->stats(d->engine, &s);
    snprintf(buf, (size_t)len, "Depth %.1f/s (target %d), %s\nDepth inference %.1f ms, age %.0f ms, skipped %llu",
             s.mapsPerSecond, heatDepthRate(ctx->depthGov.target, ctx->heatDepthCap), d->modelName, s.modelMsAvg,
             d->lastAgeMs,
             (unsigned long long)(d->skipsNoPair + s.replaced));
}

void xrDepthDestroy(XrCtx* ctx) {
    XrDepth* d = ctx->depth;
    if (d == NULL) return;
    engineStop(ctx, d);
    if (ctx->vk != NULL && ctx->vk->device != VK_NULL_HANDLE) {
        freeGpu(ctx, d);
    }
    pthread_mutex_destroy(&d->lock);
    pthread_cond_destroy(&d->cond);
    free(d);
    ctx->depth = NULL;
}
