// Moonlight XR Native: the OpenXR session host. GPLv3.
//
// Upstream's xr_session.c and XrRenderer.java's frame loop, natively: one
// instance, session and Vulkan device for the life of the app; each frame
// polls events (the session states, a recentre, a refresh rate change), runs
// the ported input pass (xr_input.c, xrUpdateInput), hands what it decided to
// the app (the host mouse, the keyboard, the launcher's presses) and to
// config.ini, redraws the panels that changed into the UI atlas, draws a new
// video frame (the M2 hardware path: V4L2 Iris -> cached dma-buf import ->
// mlxr_pass_warp, now with the picture grade and the sharpening; or the
// software path through the same pass), and submits the layers xr_layers.c
// assembles.
//
// Device facts this follows (docs/probe/SUMMARY.md): SteamVR takes a Vulkan
// 1.2 instance; it offers one refresh rate and picks it; 16 swapchains a
// session; no cylinder, FB passthrough, layer settings or colour scale layers;
// ALPHA_BLEND is passthrough with a transparent projection layer under it.
#include "xr_session.h"

#include <libavutil/frame.h>
#include <signal.h>
#include <linux/videodev2.h>


#include "../shaders/passes.h"
#include "../shaders/hdr_peak.h"
#include "../audio/click.h"
#include "../stream/frame_slot.h"
#include "../stream/hw_video.h"
#include "../stream/lower_rate.h"
#include "../stream/pacer.h"
#include "../video/vk_import.h"
#include "mlxr_log.h"
#include "xr_native.h"
#include "xr_host.h"
#include "xr_keyboard.h"
#include "xr_vk.h"
#include "xr_world.h"
#include "xr_depth.h"
#include "xr_battery.h"
#include "xr_perflog.h"
#include "xr_heat.h"
#include "xr_syssample.h"
#include "xr_report.h"
#include "crash.h"
#include "flat_window.h"
#include "../input/gamepads.h"

static atomic_int g_quit;
void xr_app_request_quit(void) { atomic_store(&g_quit, 1); }

// Native (lane flatvr-140): a switch between VR and the flat window asked for (XR_APP_SWITCH_FLAT or
// XR_APP_SWITCH_VR, 0 none); the presenter running ends and returns it. Any thread.
static atomic_int g_switchTo;
// 1 when this run may switch (the launcher passed --start, or MLXR_VK_WINDOW_EXTS=1): the device gets the window
// extensions and lives across presenters. 0 is a 1.3.4 run: one VR session, everything torn down at its end.
static int g_flatCapable;
static int g_runs;              // presenter runs so far in this process (VR and flat)
static int g_vrRuns;            // VR presenter runs so far (tests: MLXR_TEST_VR_SESSION_FAIL)
void xr_app_request_switch(int to) {
    if (to == XR_APP_SWITCH_FLAT || to == XR_APP_SWITCH_VR) atomic_store(&g_switchTo, to);
}
int xr_app_switch_pending(void) { return atomic_load(&g_switchTo); }
void xr_app_switch_clear(void) { atomic_store(&g_switchTo, 0); }
void xr_app_set_flat_capable(int on) { g_flatCapable = on; }
int xr_app_flat_capable(void) { return g_flatCapable; }
static int g_cpuAllAlready;   // native (1.4.0)
void xr_app_set_cpu_all_already(int on) { g_cpuAllAlready = on != 0; }

#define VK_OK(call, what) ((call) == VK_SUCCESS ? 1 : (LOGE("%s failed", what), 0))

// ---- cross thread requests ----------------------------------------------------

static pthread_mutex_t g_reqLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_reqDone = PTHREAD_COND_INITIALIZER;
static int g_running;          // a frame loop is up to take requests
static int g_releaseAsked;     // xr_app_release_video waiting
static unsigned g_releaseSerial, g_releaseDone;
static atomic_int g_streaming;
// Native (lane wristglance-160): when this stream started, 0 with none. A reconnect leaves it: the stream is on.
static _Atomic int64_t g_playStartNs;
static int64_t g_padStartOver; // native (lane ft-aim): padStartKept of the VR run before
static atomic_int g_lowerOffer; // native (lane streaming-160): xr_app_offer_lower_bitrate
static char g_notices[4][160];
static int g_noticeCount;

void xr_app_notice(const char* text) {
    pthread_mutex_lock(&g_reqLock);
    if (g_noticeCount < 4) {
        snprintf(g_notices[g_noticeCount++], sizeof(g_notices[0]), "%s", text);
    }
    pthread_mutex_unlock(&g_reqLock);
}

// ---- native (lane diag-160): the stream's line in the history. One stream may be in more than one VR run, with the
// flat window between, so what is known of it is kept here and written once: by the VR run up when it ends, by
// that run's own end if the stream went first, or, with none up, by the stream's end.
static pthread_mutex_t g_diagLock = PTHREAD_MUTEX_INITIALIZER;
static DiagSession g_diagSession;
static char g_diagPath[1100];   // "" none
static int g_diagVrUp;

// The lock held. Returns whether the file has a new line.
static int diagSessionWrite(void) {
    DiagStream one;
    int keep = diagSessionStream(&g_diagSession, &one) && g_diagPath[0] != '\0';
    memset(&g_diagSession, 0, sizeof(g_diagSession));
    if (!keep) {
        return 0;
    }
    int r = diagHistoryAdd(g_diagPath, &one);
    if (r != 0) {
        LOGW("session history: not written (%s)", strerror(-r));
    }
    return r == 0;
}

void xr_app_set_streaming(int on) {
    pthread_mutex_lock(&g_diagLock);
    if (!on) {
        atomic_store(&g_playStartNs, 0);
    }
    else if (atomic_load(&g_playStartNs) == 0) {
        atomic_store(&g_playStartNs, nowNs());
    }
    atomic_store(&g_streaming, on);
    if (!on && !g_diagVrUp) {
        diagSessionWrite();
    }
    pthread_mutex_unlock(&g_diagLock);
}
void xr_app_offer_lower_bitrate(int kbps) { atomic_store(&g_lowerOffer, kbps > 0 ? kbps : 0); }

// Native (lane wave2-bind-wire): the host app's name for the bindings, taken
// up by the frame loop when the serial moves
static char g_hostApp[XR_BIND_APP_MAX];
static unsigned g_hostAppSerial;

void xr_app_set_host_app(const char* name) {
    pthread_mutex_lock(&g_reqLock);
    snprintf(g_hostApp, sizeof(g_hostApp), "%s", name != NULL ? name : "");
    g_hostAppSerial++;
    pthread_mutex_unlock(&g_reqLock);
}

// Native (lane wave4-apollo): what the host offers, taken up by the frame loop when the serial moves
static XrHostInfo g_hostInfo;
static unsigned g_hostInfoSerial;

void xr_app_set_host_info(const XrHostInfo* info) {
    pthread_mutex_lock(&g_reqLock);
    if (info != NULL) {
        g_hostInfo = *info;
    }
    else {
        memset(&g_hostInfo, 0, sizeof(g_hostInfo));
    }
    g_hostInfoSerial++;
    pthread_mutex_unlock(&g_reqLock);
}

static void takeHostInfo(XrCtx* ctx, unsigned* seen) {
    pthread_mutex_lock(&g_reqLock);
    int fresh = g_hostInfoSerial != *seen;
    *seen = g_hostInfoSerial;
    if (fresh) {
        ctx->hostInfo = g_hostInfo;
    }
    pthread_mutex_unlock(&g_reqLock);
}

static atomic_int g_kbToggle;

void xr_app_toggle_keyboard(void) { atomic_store(&g_kbToggle, 1); }

// The frame loop's side: the bindings follow a new host app, and a stream
// starting reads bindings.ini again, so a change made in the launcher's editor
// counts from the next stream
static void takeHostApp(XrCtx* ctx, unsigned* seen) {
    char name[XR_BIND_APP_MAX];
    pthread_mutex_lock(&g_reqLock);
    int fresh = g_hostAppSerial != *seen;
    *seen = g_hostAppSerial;
    snprintf(name, sizeof(name), "%s", g_hostApp);
    pthread_mutex_unlock(&g_reqLock);
    if (fresh) {
        if (name[0] != '\0') {
            xrBindLoad(ctx, NULL);
        }
        xrBindSetApp(ctx, name);
    }
}

void xr_app_release_video(void) {
    pthread_mutex_lock(&g_reqLock);
    if (!g_running) {
        pthread_mutex_unlock(&g_reqLock);
        return;
    }
    unsigned mine = ++g_releaseSerial;
    g_releaseAsked = 1;
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 5;
    int waited = 0;
    while (g_running && g_releaseDone < mine) {
        if (pthread_cond_timedwait(&g_reqDone, &g_reqLock, &deadline) != 0) {
            // Native (lane decoder-recovery): keep waiting. Returning here let the caller close the decoder while
            // the frame loop still held imports of its buffers (a use after free in the driver or the importer).
            waited += 5;
            MLOG_W("video release: the frame loop has not answered in %d s; still waiting", waited);
            deadline.tv_sec += 5;
        }
    }
    pthread_mutex_unlock(&g_reqLock);
}

// ---- the picture (M1/M2 video path) -------------------------------------------

typedef struct Plane {
    VkImage image;
    VkDeviceMemory mem;
    VkImageView view;
} Plane;

#define VIDEO_IMAGES 8
#define HW_VIEWS 32

typedef struct Video {
    int width, height;          // the swapchain's size: the picture's, double wide with a stereo mode (M6)
    int picW, picH;             // the picture's, as drawn
    int pics;                   // native (lane picture-160): how many the curved or 3D picture draws, one per eye or 1
    int frameW, frameH;         // the decoded frame it is of
    XrSwapchain swapchain;
    uint32_t count;
    XrSwapchainImageVulkan2KHR images[VIDEO_IMAGES];
    VkImageView views[VIDEO_IMAGES];
    int64_t format;
    int wideSaid;               // UIS_SBS_WIDE said for this chain
    // software frames: three planes and their staging
    Plane planes[3];
    int planeW, planeH;
    VkBuffer staging;
    VkDeviceMemory stagingMem;
    void* stagingPtr;
    VkDeviceSize stagingSize;
    int swValid;                // the planes hold a frame (a redraw can use them)
    uint64_t swSerial;          // native (lane frames-in-flight): the submission that copied staging last
    // hardware frames
    HwVideo* src;
    mlxr_vkimp* imp;
    struct { uint32_t gen, index; VkImageView view; } hwViews[HW_VIEWS];
    mlxr_vframe held;           // the newest frame, kept for a redraw
    int heldValid;
    uint64_t heldValue;         // the timeline value of the last submission that sampled it
    VkSemaphore timeline;
    uint64_t value;
    // what the last draw used, so a change redraws a still picture
    int drawnGradeOn, drawnSharpen, drawnCurved, drawnChroma;
    PictureGrade drawnGrade;
    // M6: the 3D as last drawn (eyes, separation, convergence, depth view)
    int drawnEyes, drawnShowDepth;
    float drawnSep, drawnConv;
    int drawnZoom[3];           // native (PLAN 4b.6): zoom percent and pan centre as last drawn
    float drawnFade;            // native (lane picture-160): the edge fade
    float drawnCorner;          // native (lane looks-160): the corners' radius, and the split they were cut for
    int drawnCornerSplit;
    uint64_t draws;
    // Native (lane hdr10): the HDR scene peak's measurement (made with the first HDR picture)
    MlxrHdrPeak* peak;
    int peakFailed, peakOn;
    uint64_t peakFrames;
    // Mono pre-pass image for 3D (decodes P010/HDR/guidedChroma once for downscale, upsample, and both eyes):
    // RGBA8 for an 8-bit picture, MLXR_PREPASS_DEEP_FORMAT for a 10-bit one. Freed once the pre-pass has not
    // run for PREPASS_IDLE_NS and the GPU is past its last use.
    XrVkImage prepass;
    uint64_t prepassUse;        // the serial of the last frame that drew or read it
    int64_t prepassIdleNs;      // since when it has not run, 0 while it runs
} Video;

// Native (lane flatvr-140): what outlives one presenter in a run that can switch (g_flatCapable): the Vulkan
// device (made through the first XrInstance, or a throwaway one for a flat start), the shader passes, and the
// picture's source side of Video (the decoder's imports and their views, the held frame, the timeline, the
// software planes). A switch never drops the imports (video/vk_import.h: import churn can freeze the headset);
// only the XR swapchains or the window's go. vd's XR swapchain fields are zero here between runs.
typedef struct XrCore {
    int made;
    XrVk vk;
    MlxrPasses* passes;
    Video vd;
    uint64_t importsMade, importsDropped; // importer resets, for the log (a switch must not add one)
} XrCore;
static XrCore g_core;

static int makePlane(const XrVk* vk, Plane* p, int w, int h) {
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8_UNORM;
    ci.extent = (VkExtent3D){ (uint32_t)w, (uint32_t)h, 1 };
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (vkCreateImage(vk->device, &ci, NULL, &p->image) != VK_SUCCESS) return -1;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk->device, p->image, &req);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = xr_vk_memory_type(vk, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(vk->device, &ai, NULL, &p->mem) != VK_SUCCESS) return -1;
    vkBindImageMemory(vk->device, p->image, p->mem, 0);
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = p->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8_UNORM;
    vi.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    return vkCreateImageView(vk->device, &vi, NULL, &p->view) == VK_SUCCESS ? 0 : -1;
}

static void freePlane(const XrVk* vk, Plane* p) {
    if (p->view) vkDestroyImageView(vk->device, p->view, NULL);
    if (p->image) vkDestroyImage(vk->device, p->image, NULL);
    if (p->mem) vkFreeMemory(vk->device, p->mem, NULL);
    memset(p, 0, sizeof(*p));
}

static void freePrepass(const XrVk* vk, Video* vd) {
    if (vd->prepass.view) vkDestroyImageView(vk->device, vd->prepass.view, NULL);
    if (vd->prepass.image) vkDestroyImage(vk->device, vd->prepass.image, NULL);
    if (vd->prepass.memory) vkFreeMemory(vk->device, vd->prepass.memory, NULL);
    memset(&vd->prepass, 0, sizeof(vd->prepass));
}

static int ensurePrepass(XrCtx* ctx, Video* vd, int w, int h, VkFormat format) {
    if (vd->prepass.image && vd->prepass.width == w && vd->prepass.height == h && vd->prepass.format == format) {
        return 1;
    }
    if (vd->prepass.image) {
        vkDeviceWaitIdle(ctx->vk->device);
        freePrepass(ctx->vk, vd);
    }
    if (!xrVkImageMake(ctx, &vd->prepass, w, h, format,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT)) {
        return 0;
    }
    LOGEV("3d pre-pass image ready at %dx%d, %s", w, h, format == MLXR_PASS_FORMAT ? "8-bit" : "10-bit");
    return 1;
}

// The pre-pass image or the offscreen room targets unused this long are freed (when the GPU is past them)
#define PREPASS_IDLE_NS (10LL * 1000000000LL)

static void freeSwPlanes(const XrVk* vk, Video* vd) {
    freePrepass(vk, vd);
    for (int i = 0; i < 3; i++) freePlane(vk, &vd->planes[i]);
    if (vd->staging) {
        vkUnmapMemory(vk->device, vd->stagingMem);
        vkDestroyBuffer(vk->device, vd->staging, NULL);
        vkFreeMemory(vk->device, vd->stagingMem, NULL);
    }
    vd->staging = VK_NULL_HANDLE;
    vd->stagingMem = VK_NULL_HANDLE;
    vd->stagingSize = 0;
    vd->planeW = vd->planeH = 0;
    vd->swValid = 0;
}

static void freeVideoSwapchain(XrCtx* ctx, Video* vd) {
    for (uint32_t i = 0; i < vd->count; i++) vkDestroyImageView(ctx->vk->device, vd->views[i], NULL);
    vd->count = 0;
    if (vd->swapchain) {
        xrDestroySwapchain(vd->swapchain);
        ctx->swapchainsAlive--;
    }
    vd->swapchain = XR_NULL_HANDLE;
    ctx->swapchain = XR_NULL_HANDLE;
    ctx->videoShown = 0;
}

// What the next picture is drawn as, pw x ph of a fw x fh frame, and the screen's shape with it
static void videoShape(XrCtx* ctx, Video* vd, int fw, int fh, int pw, int ph, int* reshaped) {
    vd->picW = pw;
    vd->picH = ph;
    // One image an eye with a stereo mode, but for a full size pair shown whole, which is another size (videoTarget)
    vd->pics = ctx->stereoMode == DEPTH_MODE_OFF
            || (ctx->stereoMode == DEPTH_MODE_SBS && ctx->sbsFull && !ctx->stereoLive) ? 1 : 2;
    // The picture's shape follows the stream's (native, lane aspect-ratio: the screen keeping its height)
    int changed = xrPictureShape(ctx, fw, fh);
    *reshaped = changed;
    ctx->pointerBeta = ctx->pointerBetaPerPx * (float)ctx->videoWidth;
    // Native (lane aspect-ratio): a 32:9 stream with the 3D source on full-size SBS shows as one eye of a pair;
    // said once for each new picture, in case it is a Super Ultrawide 2D picture (native, lane picture-160: once
    // it is split, so not with the 3D off)
    if (!vd->wideSaid && ctx->stereoMode == DEPTH_MODE_SBS && ctx->stereoLive
            && sbsSplitsWidePicture(ctx->stereoSource, ctx->sbsFull, fw, fh)) {
        vd->wideSaid = 1;
        xrPanelsNoticeMore(ctx, ui_str(UIS_SBS_WIDE), ui_str(UIS_SBS_WIDE_MORE));
    }
}

// The picture's swapchain at the picture's size, double wide with a stereo
// mode (upstream's chainWidth: each eye's half, or the left one flat).
// Native (lane eye-swapchains): the 3D goes up through the curved picture's
// projection layer, an image per eye (xrPictureProjected), so with that layer
// to draw in this one stays one picture wide (xrChainWhole): with the 3D off
// SteamVR is shown it, and one past 3458 it downsamples every frame. The same
// width either way, so the 3D's switch makes no new one.
// Native (PLAN 4.3): the picture is what one eye sees of the decoded frame,
// fw x fh, which is half of a full size host-rendered pair.
// Native (lane picture-160): a pair's chain holds it either way, a half per eye or whole with the 3D off, so the
// 3D's switch makes no new one. The picture's shape in force (xrPictureShape) is taken here, for the frame about
// to be drawn; *reshaped says it changed.
static int videoSwapchain(XrCtx* ctx, Video* vd, int fw, int fh, int* reshaped) {
    int pw, ph, ew, eh;
    xrDepthPictureSize(ctx, fw, fh, &pw, &ph);
    xrDepthPairShape(ctx, fw, fh, &ew, &eh);
    int w = xrChainWhole(ctx) ? ew : xrDepthChainWidth(ctx, ew), h = eh;
    if (ctx->stereoMode == DEPTH_MODE_SBS) {
        int ww, wh;
        xrDepthWholeSize(ctx, fw, fh, &ww, &wh);
        w = w > ww ? w : ww;
        h = h > wh ? h : wh;
    }
    vd->frameW = fw;
    vd->frameH = fh;
    if (vd->swapchain && vd->width == w && vd->height == h) {
        videoShape(ctx, vd, fw, fh, pw, ph, reshaped);
        return 0;
    }
    vkDeviceWaitIdle(ctx->vk->device);
    freeVideoSwapchain(ctx, vd);
    XrSwapchainCreateInfo ci = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format = vd->format;
    ci.sampleCount = 1;
    ci.width = (uint32_t)w;
    ci.height = (uint32_t)h;
    ci.faceCount = ci.arraySize = ci.mipCount = 1;
    if (!checkXr(xrCreateSwapchain(ctx->session, &ci, &vd->swapchain), "create video swapchain")) return -1;
    ctx->swapchainsAlive++;
    xrEnumerateSwapchainImages(vd->swapchain, 0, &vd->count, NULL);
    if (vd->count > VIDEO_IMAGES) vd->count = VIDEO_IMAGES;
    for (uint32_t i = 0; i < vd->count; i++) vd->images[i] = (XrSwapchainImageVulkan2KHR){ XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR };
    xrEnumerateSwapchainImages(vd->swapchain, vd->count, &vd->count, (XrSwapchainImageBaseHeader*)vd->images);
    for (uint32_t i = 0; i < vd->count; i++) {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = vd->images[i].image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = (VkFormat)vd->format;
        vi.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(ctx->vk->device, &vi, NULL, &vd->views[i]) != VK_SUCCESS) return -1;
    }
    vd->width = w;
    vd->height = h;
    vd->wideSaid = 0;
    LOGEV("video swapchain %dx%d (%s), %u images; swapchains alive %d of 16", w, h,
          w != ew ? "double wide, stereo" : "flat", vd->count, ctx->swapchainsAlive);
    videoShape(ctx, vd, fw, fh, pw, ph, reshaped);
    return 0;
}

static int swPlanes(const XrVk* vk, Video* vd, const AVFrame* f) {
    if (vd->staging && vd->planeW == f->width && vd->planeH == f->height) {
        return 0;
    }
    vkDeviceWaitIdle(vk->device);
    freeSwPlanes(vk, vd);
    int cw = (f->width + 1) / 2, ch = (f->height + 1) / 2;
    if (makePlane(vk, &vd->planes[0], f->width, f->height) || makePlane(vk, &vd->planes[1], cw, ch)
            || makePlane(vk, &vd->planes[2], cw, ch)) {
        return -1;
    }
    vd->stagingSize = (VkDeviceSize)f->linesize[0] * f->height + (VkDeviceSize)f->linesize[1] * ch
            + (VkDeviceSize)f->linesize[2] * ch + 1024;
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = vd->stagingSize;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (vkCreateBuffer(vk->device, &bi, NULL, &vd->staging) != VK_SUCCESS) return -1;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk->device, vd->staging, &req);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = xr_vk_memory_type(vk, req.memoryTypeBits,
                                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (vkAllocateMemory(vk->device, &ai, NULL, &vd->stagingMem) != VK_SUCCESS) return -1;
    vkBindBufferMemory(vk->device, vd->staging, vd->stagingMem, 0);
    vkMapMemory(vk->device, vd->stagingMem, 0, VK_WHOLE_SIZE, 0, &vd->stagingPtr);
    vd->planeW = f->width;
    vd->planeH = f->height;
    MLOG_I("software video planes %dx%d", f->width, f->height);
    return 0;
}

static void swUploadRaw(Video* vd, VkCommandBuffer cmd, const AVFrame* f);

// Copies a software frame into the planes (recorded into cmd)
static void swUpload(XrCtx* ctx, Video* vd, VkCommandBuffer cmd, const AVFrame* f) {
    // Native (lane frames-in-flight): the frame before may still be copying out of the staging
    xrGpuWaitFor(ctx, vd->swSerial);
    vd->swSerial = ctx->gpuSerial;
    swUploadRaw(vd, cmd, f);
}

// Native (lane flatvr-140): the copy itself (the flat window waits for its one frame in flight first)
static void swUploadRaw(Video* vd, VkCommandBuffer cmd, const AVFrame* f) {
    int ch = (f->height + 1) / 2, cw = (f->width + 1) / 2;
    int hs[3] = { f->height, ch, ch }, ws[3] = { f->width, cw, cw };
    VkDeviceSize off = 0;
    for (int p = 0; p < 3; p++) {
        size_t bytes = (size_t)f->linesize[p] * hs[p];
        memcpy((uint8_t*)vd->stagingPtr + off, f->data[p], bytes);
        VkBufferImageCopy region = { off, (uint32_t)f->linesize[p], 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                     { 0, 0, 0 }, { (uint32_t)ws[p], (uint32_t)hs[p], 1 } };
        VkImageLayout from = vd->swValid ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
        mlxr_barrier(cmd, vd->planes[p].image, VK_IMAGE_ASPECT_COLOR_BIT, from, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyBufferToImage(cmd, vd->staging, vd->planes[p].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        mlxr_barrier(cmd, vd->planes[p].image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        off += (bytes + 255) & ~(VkDeviceSize)255;
    }
    vd->swValid = 1;
}

static void hwDropViews(const XrVk* vk, Video* vd) {
    for (int i = 0; i < HW_VIEWS; i++)
        if (vd->hwViews[i].view) vkDestroyImageView(vk->device, vd->hwViews[i].view, NULL);
    memset(vd->hwViews, 0, sizeof(vd->hwViews));
}

// Gives the held frame back once the GPU is done with its last sampling
static void hwLetGoHeld(Video* vd) {
    if (vd->heldValid && vd->imp) {
        mlxr_vkimp_frame_done_timeline(vd->imp, &vd->held, vd->timeline, vd->heldValue);
    }
    vd->heldValid = 0;
}

// Drops every import (GPU idle first). The frames go back to the decoder.
static void hwDropImports(const XrVk* vk, Video* vd) {
    if (!vd->imp) return;
    g_core.importsDropped++;
    vkDeviceWaitIdle(vk->device);
    hwLetGoHeld(vd);
    mlxr_vkimp_drain(vd->imp, 1000000000ull);
    hwDropViews(vk, vd);
    mlxr_vkimp_reset(vd->imp);
}

static void hwDestroy(const XrVk* vk, Video* vd) {
    if (vd->imp) {
        hwDropImports(vk, vd);
        mlxr_vkimp_destroy(vd->imp);
        vd->imp = NULL;
    }
    vd->src = NULL;
    // Native (lane hdr10): the next stream measures its own peak (the GPU is idle here: hwDropImports waited)
    if (vd->peak) {
        vkDeviceWaitIdle(vk->device);
        mlxr_hdr_peak_destroy(vd->peak);
        vd->peak = NULL;
    }
    vd->peakFailed = vd->peakOn = 0;
    vd->peakFrames = 0;
}

static void hwReleaseCb(void* user, const mlxr_vframe* f) { hw_video_release((HwVideo*)user, f); }

static VkImageView hwView(const XrVk* vk, Video* vd, MlxrPasses* passes, const mlxr_vkimp_image* img) {
    int slot = -1;
    for (int i = 0; i < HW_VIEWS; i++) {
        if (vd->hwViews[i].view && vd->hwViews[i].gen == img->generation && vd->hwViews[i].index == img->index)
            return vd->hwViews[i].view;
        if (!vd->hwViews[i].view && slot < 0) slot = i;
    }
    if (slot < 0) {
        // Native (lane fif-sync): the frame before (two in flight) may still sample one of them
        vkDeviceWaitIdle(vk->device);
        hwDropViews(vk, vd);
        slot = 0;
    }
    VkImageView v = VK_NULL_HANDLE;
    if (mlxr_passes_nv12_view(passes, img->image, &v) != VK_SUCCESS) return VK_NULL_HANDLE;
    vd->hwViews[slot].gen = img->generation;
    vd->hwViews[slot].index = img->index;
    vd->hwViews[slot].view = v;
    return v;
}

// Native (lane hdr10): the colour of a 10-bit frame: the stream's as the session knows it (the PC's HDR state, the
// asked-for range), with what the bitstream says through the decoder (BT.2020, PQ, full range) added;
// MLXR_VIDEO_COLOUR=<bits> overrides it (tests: 4|2 PQ BT.2020, 8|2 HLG BT.2020)
static uint32_t hwColour(const mlxr_vframe* f, float* peak) {
    uint32_t c = mlxr_vkimp_stream_colour(peak);
    if (f->v4l2_quantization == V4L2_QUANTIZATION_FULL_RANGE) c |= MLXR_COLOUR_FULL_RANGE;
    if (f->v4l2_colorspace == V4L2_COLORSPACE_BT2020 || f->v4l2_ycbcr_enc == V4L2_YCBCR_ENC_BT2020) c |= MLXR_COLOUR_BT2020;
    if (f->v4l2_xfer_func == V4L2_XFER_FUNC_SMPTE2084) c |= MLXR_COLOUR_PQ;
    static const char* o;
    static int looked;   // the environment is looked up once, not for every picture
    if (!looked) {
        o = getenv("MLXR_VIDEO_COLOUR");
        looked = 1;
    }
    if (o && *o) c = (uint32_t)strtoul(o, NULL, 0);
    return c;
}

// The picture of a hardware frame for the passes: NV12 through the passes' conversion, or (lane hdr10) a 10-bit
// frame's two P010 planes with its colour. 0 when it cannot be shown.
static int hwVideoOf(const XrVk* vk, Video* vd, MlxrPasses* passes, const mlxr_vkimp_image* img, const mlxr_vframe* f,
                     MlxrVideo* mv) {
    memset(mv, 0, sizeof(*mv));
    if (!img) {
        // A 10-bit picture that could not be imported: the stream starts again, in 8-bit (10-bit is off for the run)
        if ((f->drm_format == MLXR_FOURCC_Q10C || f->drm_format == MLXR_FOURCC_P010) && mlxr_vkimp_ten_bit_has_failed())
            hw_video_fail(hw_video_current(), "a 10-bit picture could not be shown");
        return 0;
    }
    mv->width = f->width;
    mv->height = f->height;
    if (img->ten_bit) {
        static int said;
        mv->kind = MLXR_VIDEO_P010;
        mv->planes[0] = img->view;
        mv->planes[1] = img->view_uv;
        mv->texWidth = img->coded_width;
        mv->texHeight = img->coded_height;
        mv->colour = hwColour(f, &mv->hdrPeak);
        // HDR's controls, at once. HDR brightness: paper white P shows as the tone mapping's white 200 x 200 / P; on Auto
        // the PC's SDR white measured from the picture is the white (shown where 200 nits is), 200 until one is found
        float paper = mlxr_vkimp_hdr_white();
        mv->hdrWhite = paper > 0.0f ? settings_hdr_white_ref((int)paper) : vd->peak ? mlxr_hdr_peak_sdr_white(vd->peak) : 0.0f;
        int black, saturation;
        mlxr_vkimp_hdr_look(&black, &saturation);
        mv->hdrBlack = (float)black;
        mv->hdrSaturationLess1 = saturation / 100.0f - 1.0f;
        // the scene's peak as measured, once it is (else the PC's metadata, else the shader's 1000 nits)
        float measured = vd->peak ? mlxr_hdr_peak_nits(vd->peak) : 0.0f;
        if (measured > 0.0f && (mv->colour & (MLXR_COLOUR_PQ | MLXR_COLOUR_HLG))) mv->hdrPeak = measured;
        if (said != (int)mv->colour + 1) {
            said = (int)mv->colour + 1;
            LOGI("hardware video: 10-bit picture %ux%u, %s%s%s%s", f->width, f->height,
                 mv->colour & MLXR_COLOUR_BT2020 ? "BT.2020" : "BT.709",
                 mv->colour & MLXR_COLOUR_PQ ? " PQ" : mv->colour & MLXR_COLOUR_HLG ? " HLG" : " SDR",
                 mv->colour & MLXR_COLOUR_FULL_RANGE ? " full range" : " limited range",
                 mv->colour & (MLXR_COLOUR_PQ | MLXR_COLOUR_HLG) ? ", tone mapped to SDR" : "");
        }
        return 1;
    }
    VkImageView nv12 = hwView(vk, vd, passes, img);
    if (!nv12) return 0;
    // The passes read the 8-bit picture in the range the PC was asked for (MlxrPassesInfo.nv12FullRange)
    static int rangeSaid;
    int full = (mlxr_vkimp_stream_colour(NULL) & MLXR_COLOUR_FULL_RANGE) != 0;
    if (!rangeSaid && f->v4l2_quantization == (full ? V4L2_QUANTIZATION_LIM_RANGE : V4L2_QUANTIZATION_FULL_RANGE)) {
        rangeSaid = 1;
        LOGW("hardware video: asked for %s range, the stream says %s", full ? "full" : "limited", full ? "limited" : "full");
    }
    mv->kind = MLXR_VIDEO_NV12;
    mv->planes[0] = nv12;
    mv->texWidth = f->coded_width;
    mv->texHeight = f->coded_height;
    return 1;
}

// Native (lane hdr10): an HDR picture's histogram for the scene peak (FramePlayerX's way, shaders/hdr_peak.h), recorded
// after its acquire and before anything samples it; MLXR_HDR_PEAK=0 keeps the PC's metadata (or 1000 nits)
static void hdrPeakMeasure(const XrVk* vk, Video* vd, VkCommandBuffer cmd, const MlxrVideo* mv) {
    int hdr = mv->kind == MLXR_VIDEO_P010 && (mv->colour & (MLXR_COLOUR_PQ | MLXR_COLOUR_HLG));
    if (!hdr) {
        if (vd->peakOn) mlxr_hdr_peak_reset(vd->peak);
        vd->peakOn = 0;
        return;
    }
    static int off = -1;   // the environment is looked up once, not every frame
    if (off < 0) {
        const char* e = getenv("MLXR_HDR_PEAK");
        off = e && e[0] == '0';
    }
    if (off) return;
    if (!vd->peak && !vd->peakFailed && mlxr_hdr_peak_create(vk->phys, vk->device, &vd->peak)) {
        vd->peakFailed = 1;
        LOGW("hdr: no scene peak measurement (its compute pass failed); the PC's metadata or 1000 nits");
    }
    if (!vd->peak) return;
    vd->peakOn = 1;
    mlxr_hdr_peak_record(vd->peak, cmd, mv);
    if (vd->peakFrames++ % 600 == 0) {
        float meta = 0.0f;
        mlxr_vkimp_stream_colour(&meta);
        LOGI("hdr: scene peak %.0f nits measured, %.0f from the PC's metadata, %.0f used; SDR white %.0f measured, "
             "%.0f set (0 Auto), %.0f used", mlxr_hdr_peak_nits(vd->peak), meta,
             mv->hdrPeak > 0.0f ? mv->hdrPeak : MLXR_HDR_DEFAULT_PEAK, mlxr_hdr_peak_sdr_white(vd->peak),
             mlxr_vkimp_hdr_white(), mv->hdrWhite > 0.0f ? mv->hdrWhite : 200.0f);
    }
}

// ---- the curved picture -------------------------------------------------------------
// SteamVR has no cylinder layers, so a curved picture is drawn by the app:
// the warp goes into an image of the app's own (a swapchain image cannot be
// sampled once released), and every display frame mlxr_pass_panel draws that
// on upstream's cylinder into a projection layer for both eyes.
//
// Native (lane eye-swapchains): the projection layer has a swapchain per eye,
// each the runtime's recommended eye size times MLXR_EYE_SCALE. Both eyes side
// by side (2 x 2160 = 4320 wide at the Frame's 2160) went past the 3458 px
// SteamVR's client library takes as it is, so it downsampled the layer every
// frame and the picture came out at about 1729 px per eye whatever the
// resolution setting. In 3D the warp's own image is one per eye as well.

#define CURVE_IMAGES 8
#define CURVE_PICTURE_FORMAT VK_FORMAT_R8G8B8A8_UNORM
#define CURVE_PICTURES 2

// One of the warp's own images, with its mip chain
typedef struct CurvePicture {
    VkImage image;
    VkDeviceMemory mem;
    VkImageView view;          // every mip level: what the panel pass samples
    VkImageView rtView;        // level 0: what the warp draws into
    VkImageLayout layout;
} CurvePicture;

typedef struct XrCurve {
    // Native (lane eye-swapchains): an image per eye with a stereo chain (each
    // the picture's size), else pic[0] alone
    CurvePicture pic[CURVE_PICTURES];
    int pics;
    uint32_t mips;
    int w, h;                  // each image's
    // Native (lane picture-160): the images a full size pair had before its 3D was switched, for when it is
    // switched back: a frame in flight may still read them, and nothing waits for the GPU
    CurvePicture spare[CURVE_PICTURES];
    int sparePics, spareW, spareH;
    uint32_t spareMips;
    int valid;                 // a frame has been warped into it
    // Native (lane eye-swapchains): the projection layer's swapchain per eye
    XrSwapchain swapchain[ROOM_EYES];
    uint32_t count[ROOM_EYES];
    XrSwapchainImageVulkan2KHR images[ROOM_EYES][CURVE_IMAGES];
    VkImageView views[ROOM_EYES][CURVE_IMAGES];
    int eyeW, eyeH;
    int failed;
    int missed; // frames in a row no image could be had
    int layerSaid;
    int filterSaid;            // native (lane text-clarity): the filter last logged
    // What a warp into this image counts as for videoStale: 1 the curve, 2 + 4
    // x width the supersampled picture (M5)
    int mode;
    XrCompositionLayerProjection layer;
    XrCompositionLayerProjectionView eyes[2];
    // Native (lane gpu-144): what the layer's image was last drawn from, for MLXR_CURVE_REUSE
    int drawnSaid;
    XrView drawnViews[2];
    uint64_t drawnKey;
    int kept;                  // display frames in a row it went up again unchanged
    // Half-res offscreen room colour + depth targets when roomInPicture is active
    // (avoids 3408x3408 room shading & 46 MB full-res room depth buffer while keeping 1 OpenXR layer)
    XrVkImage roomOff[ROOM_EYES];
    XrVkImage roomOffDepth;
    int roomOffW, roomOffH;
    VkFormat roomOffFmt;
    uint64_t roomOffUse;       // the serial of the last frame that drew or read them
    int64_t roomOffIdleNs;     // since when they have not been drawn, 0 while they are (PREPASS_IDLE_NS)
} XrCurve;

static void curveFreePictures(const XrVk* vk, CurvePicture* of) {
    for (int i = 0; i < CURVE_PICTURES; i++) {
        CurvePicture* p = &of[i];
        if (p->view) vkDestroyImageView(vk->device, p->view, NULL);
        if (p->rtView) vkDestroyImageView(vk->device, p->rtView, NULL);
        if (p->image) vkDestroyImage(vk->device, p->image, NULL);
        if (p->mem) vkFreeMemory(vk->device, p->mem, NULL);
        memset(p, 0, sizeof(*p));
    }
}

static void curveFreeSpare(const XrVk* vk, XrCurve* cv) {
    curveFreePictures(vk, cv->spare);
    cv->sparePics = cv->spareW = cv->spareH = 0;
}

static void curveFreePicture(const XrVk* vk, XrCurve* cv) {
    curveFreePictures(vk, cv->pic);
    cv->pics = 0;
    cv->w = cv->h = 0;
    cv->valid = 0;
}

// The images in use and the spare ones the other way round
static void curveSwapSpare(XrCurve* cv) {
    CurvePicture was[CURVE_PICTURES];
    int pics = cv->pics, w = cv->w, h = cv->h;
    uint32_t mips = cv->mips;
    memcpy(was, cv->pic, sizeof(was));
    memcpy(cv->pic, cv->spare, sizeof(was));
    memcpy(cv->spare, was, sizeof(was));
    cv->pics = cv->sparePics;
    cv->w = cv->spareW;
    cv->h = cv->spareH;
    cv->mips = cv->spareMips;
    cv->sparePics = pics;
    cv->spareW = w;
    cv->spareH = h;
    cv->spareMips = mips;
    cv->valid = 0;
}

static void curveFreeRoomOff(XrCtx* ctx, XrCurve* cv) {
    for (int e = 0; e < ROOM_EYES; e++) xrVkImageFree(ctx, &cv->roomOff[e]);
    xrVkImageFree(ctx, &cv->roomOffDepth);
    cv->roomOffW = cv->roomOffH = 0;
    cv->roomOffFmt = VK_FORMAT_UNDEFINED;
}

static int curveEnsureRoomOff(XrCtx* ctx, XrCurve* cv, int w, int h, VkFormat fmt) {
    if (cv->roomOff[0].image && cv->roomOffW == w && cv->roomOffH == h && cv->roomOffFmt == fmt) return 1;
    if (cv->roomOff[0].image || cv->roomOffDepth.image) {
        vkDeviceWaitIdle(ctx->vk->device);
        curveFreeRoomOff(ctx, cv);
    }
    for (int e = 0; e < ROOM_EYES; e++) {
        if (!xrVkImageMake(ctx, &cv->roomOff[e], w, h, fmt,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT)) {
            curveFreeRoomOff(ctx, cv);
            return 0;
        }
    }
    if (!xrVkImageMake(ctx, &cv->roomOffDepth, w, h, VK_FORMAT_D32_SFLOAT,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT)) {
        curveFreeRoomOff(ctx, cv);
        return 0;
    }
    cv->roomOffW = w;
    cv->roomOffH = h;
    cv->roomOffFmt = fmt;
    LOGEV("offscreen room target ready at %dx%d per eye (%.1f MB depth, replaces %dx%d room pass)",
          w, h, w * (double)h * 4.0 / (1024.0 * 1024.0), cv->eyeW, cv->eyeH);
    return 1;
}

// Every frame drawn, after the curved picture's part: with no room in the picture (it is drawn in the eyes' own pass, or
// the picture is a quad: no curve, the 3D off) the targets go after a while
static void curveIdleRoomOff(XrCtx* ctx, XrCurve* cv) {
    if (!cv->roomOff[0].image || cv->roomOffUse == ctx->gpuSerial) return;
    int64_t t = nowNs();
    if (cv->roomOffIdleNs == 0) {
        cv->roomOffIdleNs = t;
    }
    else if (t - cv->roomOffIdleNs >= PREPASS_IDLE_NS && ctx->gpuDone >= cv->roomOffUse) {
        LOGI("offscreen room targets freed, unused for %lld s", (long long)(PREPASS_IDLE_NS / 1000000000LL));
        curveFreeRoomOff(ctx, cv);
        cv->roomOffIdleNs = 0;
    }
}

static int curveRoomOffSize(const XrCtx* ctx, const XrCurve* cv, int* outW, int* outH) {
    if (ctx->envResTier == ENV_RES_ULTRA || cv->eyeW <= 0 || cv->eyeH <= 0) return 0;
    int num = 1, den = 2; // standard: half resolution (1712x1712 on 3408x3408)
    if (ctx->envResTier == ENV_RES_LOW) { num = 1; den = 3; }
    else if (ctx->envResTier == ENV_RES_HIGH) { num = 2; den = 3; }
    int w = ((cv->eyeW * num) / den + 15) & ~15;
    int h = ((cv->eyeH * num) / den + 15) & ~15;
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (w >= cv->eyeW || h >= cv->eyeH) return 0;
    *outW = w;
    *outH = h;
    return 1;
}

static void curveDestroy(XrCtx* ctx, XrCurve* cv) {
    curveFreeRoomOff(ctx, cv);
    curveFreePicture(ctx->vk, cv);
    curveFreeSpare(ctx->vk, cv);
    for (int e = 0; e < ROOM_EYES; e++) {
        for (uint32_t i = 0; i < cv->count[e]; i++) vkDestroyImageView(ctx->vk->device, cv->views[e][i], NULL);
        cv->count[e] = 0;
        if (cv->swapchain[e]) {
            xrDestroySwapchain(cv->swapchain[e]);
            ctx->swapchainsAlive--;
        }
        cv->swapchain[e] = XR_NULL_HANDLE;
    }
}

static int curvePictureMake(const XrVk* vk, CurvePicture* p, int w, int h, uint32_t mips) {
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = CURVE_PICTURE_FORMAT;
    ci.extent = (VkExtent3D){ (uint32_t)w, (uint32_t)h, 1 };
    ci.mipLevels = mips;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
             | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(vk->device, &ci, NULL, &p->image) != VK_SUCCESS) return -1;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk->device, p->image, &req);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = xr_vk_memory_type(vk, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(vk->device, &ai, NULL, &p->mem) != VK_SUCCESS) return -1;
    vkBindImageMemory(vk->device, p->image, p->mem, 0);
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = p->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = CURVE_PICTURE_FORMAT;
    vi.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1 };
    if (vkCreateImageView(vk->device, &vi, NULL, &p->view) != VK_SUCCESS) return -1;
    vi.subresourceRange.levelCount = 1;
    if (vkCreateImageView(vk->device, &vi, NULL, &p->rtView) != VK_SUCCESS) return -1;
    p->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 0;
}

// The app's own copy of the picture. Native M5 fix: _UNORM holding the gamma
// encoded bytes the warp computes (OUT_LINEAR off), since the panel pass that
// samples it treats what it reads as gamma encoded and decodes it itself for
// the _SRGB target; through an _SRGB view the sampler had decoded it once
// already, and the curved picture came out darker than the flat one.
// Native (lane eye-swapchains): pics images of w x h, one per eye in 3D.
// Native (lane picture-160): keep, a full size pair, whose 3D switch changes the size: the ones it had are kept too.
static int curvePicture(XrCtx* ctx, XrCurve* cv, int w, int h, int pics, int keep) {
    const XrVk* vk = ctx->vk;
    if (!keep && cv->sparePics > 0) {
        vkDeviceWaitIdle(vk->device);
        curveFreeSpare(vk, cv);
    }
    if (cv->pics == pics && cv->w == w && cv->h == h) {
        return 0;
    }
    if (keep) {
        curveSwapSpare(cv);
        if (cv->pics == pics && cv->w == w && cv->h == h) {
            return 0;
        }
    }
    if (cv->pics > 0) {
        vkDeviceWaitIdle(vk->device);
        curveFreePicture(vk, cv);
    }
    // Native: mip chain made after every warp (curveMips), so the panel pass
    // shrinking a 2560 wide picture into an eye filters it rather than skipping
    // texels (text crawled and broke up as the head moved, owner 2026-10-10).
    // Capped at 4 levels (1x..1/8x, e.g. 2560->320 px): panel.frag never reads
    // past mip 3 at normal viewing sizes, cutting blit barriers on tiled GPUs.
    uint32_t mips = 1;
    for (int m = w > h ? w : h; m > 1 && mips < 4; m >>= 1) mips++;
    for (int i = 0; i < pics; i++) {
        if (curvePictureMake(vk, &cv->pic[i], w, h, mips) != 0) {
            curveFreePicture(vk, cv);
            return -1;
        }
    }
    cv->pics = pics;
    cv->mips = mips;
    cv->w = w;
    cv->h = h;
    LOGEV("curved picture: own image %dx%d%s", w, h, pics > 1 ? ", one per eye" : "");
    return 0;
}

// The projection layer's swapchains, one per eye (native, lane eye-swapchains)
static int curveSwapchain(XrCtx* ctx, XrCurve* cv, int64_t format) {
    if (cv->swapchain[0] && cv->swapchain[1]) return 0;
    if (cv->failed) return -1;
    float scale = eyeScaleParse(getenv("MLXR_EYE_SCALE"));
    int within = pictureEyeSize(ctx->recommendedEyeWidth, ctx->recommendedEyeHeight, ctx->maxEyeWidth,
                                ctx->maxEyeHeight, scale, &cv->eyeW, &cv->eyeH);
    for (int e = 0; e < ROOM_EYES; e++) {
        XrSwapchainCreateInfo ci = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
        ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        ci.format = format;
        ci.sampleCount = 1;
        ci.width = (uint32_t)cv->eyeW;
        ci.height = (uint32_t)cv->eyeH;
        ci.faceCount = ci.arraySize = ci.mipCount = 1;
        if (!checkXr(xrCreateSwapchain(ctx->session, &ci, &cv->swapchain[e]), "create curved picture swapchain")) {
            cv->failed = 1;
            return -1;
        }
        ctx->swapchainsAlive++;
        xrEnumerateSwapchainImages(cv->swapchain[e], 0, &cv->count[e], NULL);
        if (cv->count[e] > CURVE_IMAGES) cv->count[e] = CURVE_IMAGES;
        for (uint32_t i = 0; i < cv->count[e]; i++) {
            cv->images[e][i] = (XrSwapchainImageVulkan2KHR){ XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR };
        }
        xrEnumerateSwapchainImages(cv->swapchain[e], cv->count[e], &cv->count[e],
                                   (XrSwapchainImageBaseHeader*)cv->images[e]);
        for (uint32_t i = 0; i < cv->count[e]; i++) {
            VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            vi.image = cv->images[e][i].image;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = (VkFormat)format;
            vi.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            if (vkCreateImageView(ctx->vk->device, &vi, NULL, &cv->views[e][i]) != VK_SUCCESS) {
                cv->failed = 1;
                return -1;
            }
        }
    }
    LOGEV("curved picture: projection layer %dx%d per eye, a swapchain each (recommended %dx%d, MLXR_EYE_SCALE "
          "%.2f), %u images each; %s SteamVR's %d; swapchains alive %d of 16", cv->eyeW, cv->eyeH,
          ctx->recommendedEyeWidth, ctx->recommendedEyeHeight, (double)scale, cv->count[0],
          within ? "within" : "past, so downsampled each frame by", STEAMVR_TEXTURE_MAX, ctx->swapchainsAlive);
    return 0;
}

// The sharpen the Picture tab's row asks for: off, normal, quality. The quad
// picture's is the warp's (CAS on the video's own texels, before the
// supersample pass); the curved or 3D picture's is the panel pass's, at the
// eye's pixels (native, lane text-clarity: CAS never touches black text on
// white, as its weight falls to nothing where a neighbourhood reaches black
// or white; tests/shaders text)
static float sharpenFor(int mode) {
    return mode == 2 ? 0.8f : (mode == 1 ? 0.4f : 0.0f);
}

static float panelSharpenFor(int mode) {
    return mode == 2 ? 1.0f : (mode == 1 ? 0.5f : 0.0f);
}

// Native (lane polish-3): quality's pixels reach only half way to the
// footprint's brightest or darkest read over high contrast, where it
// shimmered on white text on black (tests/shaders text: the crawl of light
// text on dark 0.61 to about Normal's 0.47, MTF50 still about a fifth past
// Normal's)
static float panelSharpenReachFor(int mode) {
    return mode == 2 ? 0.5f : 0.0f;
}

// Native (lane text-clarity): a config.ini switch with its variable over it
// (for a headset A/B from the shortcut's launch options; never saved)
// The frame loop asks every frame, so the variable is looked up once: *env starts KNOB_UNREAD.
#define KNOB_UNREAD (-2)
static int knobOr(const char* name, int* env, int setting) {
    if (*env == KNOB_UNREAD) {
        const char* v = getenv(name);
        *env = v != NULL && *v ? atoi(v) != 0 : -1;   // -1: not set, the setting counts
    }
    return *env >= 0 ? *env : setting != 0;
}

static int pictureFilterOn(XrCtx* ctx) {
    static int env = KNOB_UNREAD;
    return knobOr("MLXR_PICTURE_FILTER", &env, ctx->pictureFilter);
}

static int chromaFromLumaOn(XrCtx* ctx) {
    static int env = KNOB_UNREAD;
    return knobOr("MLXR_CHROMA_FROM_LUMA", &env, ctx->chromaFromLuma);
}

// ---- native (lane gpu-144): switches and counts ------------------------------------------------
// Each switch an environment variable read once (app-dev/dev.env), logged at the start
// (gpuSwitchesAtStart, the first read); def when unset. The frame loop asks every frame, so the
// value is kept from the first read rather than looked up in the environment each time.
static struct {
    const char* name;
    double value;
} g_gpuKnobs[16];
static int g_gpuKnobCount;

static double gpuKnobRead(const char* name, double def) {
    for (int i = 0; i < g_gpuKnobCount; i++) {
        if (strcmp(g_gpuKnobs[i].name, name) == 0) return g_gpuKnobs[i].value;
    }
    const char* v = getenv(name);
    double value = v != NULL && *v ? atof(v) : def;
    if (g_gpuKnobCount < (int)(sizeof(g_gpuKnobs) / sizeof(g_gpuKnobs[0]))) {
        g_gpuKnobs[g_gpuKnobCount].name = name;
        g_gpuKnobs[g_gpuKnobCount].value = value;
        g_gpuKnobCount++;
    }
    return value;
}

static int gpuKnob(const char* name, int def) {
    return (int)gpuKnobRead(name, def);
}

static float gpuKnobF(const char* name, float def) {
    return (float)gpuKnobRead(name, def);
}

// The 5 s window's counts for the "xr: gpu144:" line
static struct {
    uint64_t drawn, kept, chained;     // curved picture layer drawn, sent again unchanged, drawn chained
    int64_t fenceNsSum, fenceNsMax;    // waiting on the last frame's GPU work after xrWaitFrame
    uint64_t fenceWaits, fenceWaited;  // waits, and those that blocked over 0.1 ms
} g_gpu144;

// What the curved picture's layer image shows, besides the picture's frames and the eyes: a
// change in any of it draws it again
static uint64_t curveStateKey(XrCtx* ctx, const XrCurve* cv, XrPosef picturePose, XrSpace space, int eyeSwap, int window) {
    uint64_t h = 1469598103934665603ULL;
#define MIX(v) do { uint64_t _x = 0; memcpy(&_x, &(v), sizeof(v) < 8 ? sizeof(v) : 8); \
        h = (h ^ _x) * 1099511628211ULL; } while (0)
    MIX(picturePose.position.x); MIX(picturePose.position.y); MIX(picturePose.position.z);
    MIX(picturePose.orientation.x); MIX(picturePose.orientation.y); MIX(picturePose.orientation.z);
    MIX(picturePose.orientation.w);
    uint64_t sp = (uint64_t)(uintptr_t)space;
    MIX(sp);
    MIX(ctx->screenWidth); MIX(ctx->screenRadius); MIX(ctx->videoWidth); MIX(ctx->videoHeight);
    MIX(ctx->cropX); MIX(ctx->cropY); MIX(ctx->pictureFade); MIX(ctx->pictureCorner);
    MIX(ctx->drawnEyes); MIX(eyeSwap); MIX(ctx->sharpenMode); MIX(cv->w); MIX(cv->pics);
    MIX(ctx->roomInPicture); MIX(ctx->modelsInPicture); MIX(ctx->passthroughInPicture); MIX(ctx->passthrough);
    MIX(ctx->roomReady); MIX(ctx->roomBuiltStyle); MIX(ctx->bgDim); MIX(ctx->roomLightOn);
    MIX(ctx->glowDrawnLevel); MIX(ctx->glowDrawnShape.scaleX); MIX(ctx->glowDrawnShape.scaleY);
    MIX(ctx->glowEasedNs); // native (issue #7): the glow, drawn again
    MIX(ctx->zoomPct); MIX(ctx->zoomX); MIX(ctx->zoomY); MIX(ctx->launcher);
    // Native (lane pass-160): the passthrough window in it
    MIX(window); MIX(ctx->passWin.width);
    MIX(ctx->passWin.pose.position.x); MIX(ctx->passWin.pose.position.y); MIX(ctx->passWin.pose.position.z);
    MIX(ctx->passWin.pose.orientation.x); MIX(ctx->passWin.pose.orientation.y);
    MIX(ctx->passWin.pose.orientation.z); MIX(ctx->passWin.pose.orientation.w);
    int glow = xrWorldGlowShown(ctx), roomOn = roomEffective(ctx), reduced = xrRoomReduced(ctx);
    MIX(glow); MIX(roomOn); MIX(reduced);
    // Native (lane splitcurve-160): each of a split's screens, in their order
    MIX(ctx->split.live);
    for (int k = 0; ctx->split.live && k < splitCount(ctx->split.live); k++) {
        SplitPlace at;
        xrSplitPlace(ctx, ctx->split.order[k], &at);
        MIX(ctx->split.order[k]); MIX(at.width); MIX(at.height); MIX(at.radius);
        MIX(at.pose.position.x); MIX(at.pose.position.y); MIX(at.pose.position.z);
        MIX(at.pose.orientation.x); MIX(at.pose.orientation.y); MIX(at.pose.orientation.z); MIX(at.pose.orientation.w);
    }
#undef MIX
    return h;
}

// Whether the layer's last image can go up again: MLXR_CURVE_REUSE on, the same state, no models
// moving in it, at most MLXR_CURVE_REUSE_MAX times in a row, and each eye within
// MLXR_CURVE_REUSE_DEG degrees and MLXR_CURVE_REUSE_MM millimetres of where it was drawn from
static int curveReusable(XrCtx* ctx, const XrCurve* cv, uint64_t key, const XrView* views) {
    static int on = -1, maxRun;
    static float maxDeg, maxMm;
    if (on < 0) {
        on = gpuKnob("MLXR_CURVE_REUSE", 0);
        maxRun = gpuKnob("MLXR_CURVE_REUSE_MAX", 3);
        maxDeg = gpuKnobF("MLXR_CURVE_REUSE_DEG", 0.3f);
        maxMm = gpuKnobF("MLXR_CURVE_REUSE_MM", 2.0f);
    }
    if (!on || !cv->drawnSaid || cv->kept >= maxRun || key != cv->drawnKey
            || (ctx->modelsInPicture && ctx->modelsShowing)) {
        return 0;
    }
    float cosMax = cosf(maxDeg * (float)M_PI / 180.0f * 0.5f);
    for (int e = 0; e < 2; e++) {
        const XrPosef* a = &views[e].pose;
        const XrPosef* b = &cv->drawnViews[e].pose;
        float dx = a->position.x - b->position.x, dy = a->position.y - b->position.y, dz = a->position.z - b->position.z;
        if (sqrtf(dx * dx + dy * dy + dz * dz) * 1000.0f > maxMm) return 0;
        // |dot| of the two unit quaternions is cos of half the turn between them
        float d = a->orientation.x * b->orientation.x + a->orientation.y * b->orientation.y
                + a->orientation.z * b->orientation.z + a->orientation.w * b->orientation.w;
        if (fabsf(d) < cosMax) return 0;
        if (memcmp(&views[e].fov, &cv->drawnViews[e].fov, sizeof(XrFovf)) != 0) return 0;
    }
    return 1;
}

// Where the curved picture and the two eyes are at the frame's time: in the picture's own space, or world, in the
// local one. 0 where that is not known, with space and picturePose as they were.
static int curveEyes(XrCtx* ctx, int world, XrSpace* space, XrPosef* picturePose, XrView views[2]) {
    XrPosef pose = *picturePose;
    if (world && *space != ctx->localSpace) {
        XrSpaceLocation head = { XR_TYPE_SPACE_LOCATION };
        XrSpaceLocationFlags both = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if (XR_FAILED(xrLocateSpace(*space, ctx->localSpace, ctx->predictedDisplayTime, &head))
                || (head.locationFlags & both) != both) {
            return 0;
        }
        pose = poseFromFrame(head.pose, pose);
    }
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO };
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = ctx->predictedDisplayTime;
    li.space = world ? ctx->localSpace : *space;
    XrViewState vs = { XR_TYPE_VIEW_STATE };
    uint32_t n = 0;
    if (XR_FAILED(xrLocateViews(ctx->session, &li, &vs, 2, &n, views)) || n < 2
            || !(vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT)
            || (world && !(vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT))) {
        return 0;
    }
    *space = li.space;
    *picturePose = pose;
    return 1;
}

// One display frame of the curved picture: both eyes drawn from where they
// are now. Fills the layer and returns the acquired images' release duty.
// Native (lane gpu-144): 2 when the last image goes up again (nothing acquired); fresh, a new
// picture or glow was drawn this frame
static int curveRecord(XrCtx* ctx, XrCurve* cv, MlxrPasses* passes, VkCommandBuffer cmd, int64_t format,
                       XrSpace space, int eyeSwap, int fresh) {
    if (!cv->valid || curveSwapchain(ctx, cv, format) != 0) return 0;
    // Native: the room or the models drawn in here too (one projection layer a
    // frame, xrWorldPlanLayers) are world locked, so the layer is drawn in the
    // local space; a head locked picture is placed there from where the head
    // is at the frame's time
    int window = ctx->passWinHost == PASSWIN_HOST_PICTURE; // native (lane pass-160)
    int world = ctx->roomInPicture || ctx->modelsInPicture;
    XrPosef picturePose = ctx->screenPose;
    XrView views[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
    int placed = curveEyes(ctx, world || window, &space, &picturePose, views);
    if (!placed && window && !world) {
        // Where the head is was asked for the window alone: without it until that is known again
        window = 0;
        placed = curveEyes(ctx, 0, &space, &picturePose, views);
    }
    if (!placed) return 0;
    // Native (lane gpu-144): nothing new to draw and the eyes all but where the layer's image was
    // drawn from: the layer goes up again with that image and its poses, and the compositor
    // turns it the little way to the eyes (MLXR_CURVE_REUSE)
    uint64_t key = curveStateKey(ctx, cv, picturePose, space, eyeSwap, window);
    if (!fresh && curveReusable(ctx, cv, key, views)) {
        cv->kept++;
        g_gpu144.kept++;
        return 2;
    }
    // Native (lane eye-swapchains): an image of each eye's swapchain
    uint32_t idx[ROOM_EYES] = { 0, 0 };
    for (int e = 0; e < ROOM_EYES; e++) {
        XrSwapchainImageAcquireInfo aq = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
        XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
        wi.timeout = XR_INFINITE_DURATION;
        XrSwapchainImageReleaseInfo rl = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
        int ok = checkXr(xrAcquireSwapchainImage(cv->swapchain[e], &aq, &idx[e]), "acquire curved picture image");
        if (ok && !checkXr(xrWaitSwapchainImage(cv->swapchain[e], &wi), "wait curved picture image")) {
            xrReleaseSwapchainImage(cv->swapchain[e], &rl);
            ok = 0;
        }
        if (!ok) {
            if (e > 0) xrReleaseSwapchainImage(cv->swapchain[0], &rl);
            // Three frames in a row without an image: flat from here on
            if (++cv->missed >= 3) cv->failed = 1;
            return 0;
        }
    }
    cv->missed = 0;
    VkImage images[ROOM_EYES];
    VkImageView targets[ROOM_EYES];
    for (int e = 0; e < ROOM_EYES; e++) {
        images[e] = cv->images[e][idx[e]].image;
        targets[e] = cv->views[e][idx[e]];
    }
    xrGpuTimeBegin(ctx, GPU_CURVE);
    for (int e = 0; e < ROOM_EYES; e++) {
        mlxr_barrier(cmd, images[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    XrEyeTargets tg = xrEyesPerImage(images, targets, (VkFormat)format, cv->eyeW, cv->eyeH);
    tg.clear = 1; // transparent round the picture: the void or the room shows
    // Native (lane wave3-visual): or, standing in for the backdrop's own layer,
    // the dimmed cameras' black or the void's colour. The colour is the one as
    // typed, so an _SRGB image is cleared to its linear value.
    float backdrop[4];
    if (ctx->passthroughInPicture && xrBackdropColor(ctx, ctx->passthrough, backdrop)) {
        int srgb = format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_B8G8R8A8_SRGB;
        for (int i = 0; i < 3; i++) {
            tg.clearColor[i] = srgb ? srgbToLinear(backdrop[i]) : backdrop[i];
        }
        tg.clearColor[3] = backdrop[3];
    }
    if (window) tg.clearColor[3] = 1.0f; // the void is opaque but for the passthrough window
    // The glow and the picture read the picture's pose off the context; a head
    // locked one put in the local space above stands in for it while they draw
    XrPosef heldPose = ctx->screenPose;
    MlxrPanelParams pp;
    memset(&pp, 0, sizeof(pp));
    pp.src = cv->pic[0].view;
    xrCurveShape(ctx, &pp.width, &pp.height, &pp.radius);
    pp.segments = 96;
    pp.color[0] = pp.color[1] = pp.color[2] = pp.color[3] = 1.0f;
    // Native (lane text-clarity): shrunk into the eye through the footprint
    // filter, and sharpened there (panel.frag)
    pp.pictureFilter = pictureFilterOn(ctx);
    pp.sharpen = panelSharpenFor(ctx->sharpenMode);
    pp.sharpenReach = panelSharpenReachFor(ctx->sharpenMode);
    pp.feather = ctx->pictureFade;   // native (lane picture-160)
    pp.corner = ctx->pictureCorner;  // native (lane looks-160)
    int said = 1 + pp.pictureFilter * 2 + ctx->sharpenMode * 4 + chromaFromLumaOn(ctx) * 16;
    if (cv->filterSaid != said) {
        cv->filterSaid = said;
        LOGEV("curved picture: %s, sharpen %s at the eye's pixels, chroma %s",
              pp.pictureFilter ? "footprint filter" : "one trilinear read (picture_filter off)",
              ctx->sharpenMode == 2 ? "quality" : ctx->sharpenMode == 1 ? "normal" : "off",
              chromaFromLumaOn(ctx) ? "from luma" : "bilinear (chroma_from_luma off)");
    }
    memset(&cv->layer, 0, sizeof(cv->layer));
    VkImageView src[ROOM_EYES];
    for (int e = 0; e < 2; e++) {
        xrCurveMvp(views[e].fov, views[e].pose, picturePose, pp.mvp[e]);
        // M6: in 3D each eye samples its own picture (upstream's cylinder
        // layers' subImage per eye); flat, both eyes the one. Native (lane
        // eye-swapchains): an image per eye in 3D, so no seam to keep clear of
        // (the double wide image needed SEAM_INSET_TEXELS at each side).
        int half = ctx->drawnEyes == 2 && cv->pics > 1 ? sbsEyeHalf(e, eyeSwap) : 0;
        src[e] = cv->pic[half].view;
        xrPictureCrop(ctx, pp.uvRect[e]);   // native (lane picture-160): all of it with no crop
        // Native (lane eye-swapchains): each view its own swapchain's image
        xrProjectionEye(&cv->eyes[e], &views[e], cv->swapchain[e], cv->eyeW, cv->eyeH);
    }
    // Native (lane splitcurve-160): or, of a split, each screen's own surface: one draw each in place of the picture's
    MlxrPanelParams screens[SPLIT_MAX];
    int surfaces = xrPictureSurfaces(ctx, views, &pp, screens);
    // Native (lane gpu-144): the picture's opaque middle (inside its filter's reach), which the room is not shaded behind (MLXR_ROOM_OCCLUDE)
    XrOccluder occ;
    memset(&occ, 0, sizeof(occ));
    if (gpuKnob("MLXR_ROOM_OCCLUDE", 1) && !ctx->split.live) {
        float keep = 1.0f - 2.0f * GLOW_HOLE_FILTER_FRAC;
        occ.pose = picturePose;
        // Native (lane picture-160): inside its edge fade, which the room shows through
        xrPictureOpaque(ctx, pp.width, pp.height, &occ.width, &occ.height);
        occ.width *= keep;
        occ.height *= keep;
        occ.radius = pp.radius;
        occ.segments = pp.segments;
        if (occ.width > 0.0f && occ.height > 0.0f) tg.occluder = &occ;
    }
    // Half-res offscreen room pass: renders the room + depth into a smaller
    // per-eye texture (~1712x1712 standard), then composites it into the sharp
    // 3408x3408 eye layer without a 3408x3408 room depth buffer.
    int offW = 0, offH = 0, drawW = 0, drawH = 0, roomOffDrawn = 0;
    if (ctx->roomInPicture && gpuKnob("MLXR_ROOM_OFFSCREEN", 1)
            && curveRoomOffSize(ctx, cv, &offW, &offH)
            && curveEnsureRoomOff(ctx, cv, offW, offH, (VkFormat)format)) {
        VkImage offImgs[ROOM_EYES] = { cv->roomOff[0].image, cv->roomOff[1].image };
        VkImageView offViews[ROOM_EYES] = { cv->roomOff[0].view, cv->roomOff[1].view };
        for (int e = 0; e < ROOM_EYES; e++) {
            xrVkImageTo(ctx, &cv->roomOff[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        xrVkImageTo(ctx, &cv->roomOffDepth, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        // Reduced, a part of the same targets (depth and all)
        xrRoomDrawSize(ctx, offW, offH, &drawW, &drawH);
        XrEyeTargets rtg = xrEyesPerImage(offImgs, offViews, (VkFormat)format, drawW, drawH);
        rtg.depthView = cv->roomOffDepth.view;
        rtg.depthImage = cv->roomOffDepth.image;
        rtg.occluder = tg.occluder;
        if (xrRoomRecordInto(ctx, cmd, &rtg, views)) {
            for (int e = 0; e < ROOM_EYES; e++) {
                xrVkImageTo(ctx, &cv->roomOff[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            roomOffDrawn = 1;
            cv->roomOffUse = ctx->gpuSerial;
            cv->roomOffIdleNs = 0;
        }
    }
    // Native (lane gpu-144): one rendering per eye's image for the room, the glow, the picture and
    // the models (MLXR_CURVE_ONEPASS): no store of the image and load of it back between them,
    // the depth the room and the models use attached by whichever opens it. Else a pass each, as
    // before. Each eye's chain is ended here, and the shared depth ordered between them.
    int onepass = gpuKnob("MLXR_CURVE_ONEPASS", 1);
    int modelsOver = ctx->modelsInPicture && ctx->modelsShowing && ctx->model != NULL;
    if (onepass) {
        tg.chain = 1;
        if ((ctx->roomInPicture && !roomOffDrawn) || modelsOver) xrEyesWorldDepth(ctx, &tg);
        g_gpu144.chained++;
    }
    MlxrPasses* usePasses = passes ? passes : ctx->passes;
    int chains = onepass && !xrEyesShared(&tg) ? ROOM_EYES : 1;
    for (int c = 0; c < chains; c++) {
        XrEyeTargets et = tg;
        et.clear = 1;
        if (chains > 1) {
            et.eyeMask = 1 << c;
            if (c > 0 && et.depthImage != VK_NULL_HANDLE) {
                // The shared depth again, after the first eye's chain
                mlxr_barrier(cmd, et.depthImage, VK_IMAGE_ASPECT_DEPTH_BIT,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            }
        }
        // Native: the room first, as this layer's opaque background, and then the
        // glow and the picture over it in the order their layers had
        if (roomOffDrawn) {
            if (chains > 1) {
                MlxrTarget bt = xrEyeTarget(&et, c);
                mlxr_pass_blit(usePasses, cmd, &bt, cv->roomOff[c].view, drawW, drawH, offW, offH);
            } else {
                for (int e = 0; e < ROOM_EYES; e++) {
                    MlxrTarget bt = xrEyeTarget(&et, e);
                    mlxr_pass_blit(usePasses, cmd, &bt, cv->roomOff[e].view, drawW, drawH, offW, offH);
                }
                if (!onepass) xrEyesBarrier(cmd, &et);
            }
            et.clear = 0;
        } else if (ctx->roomInPicture && xrRoomRecordInto(ctx, cmd, &et, views)) {
            if (!onepass) xrEyesBarrier(cmd, &et);
            et.clear = 0;
        }
        ctx->screenPose = picturePose;
        // M5: the glow round a curved picture, upstream's glow cylinder drawn
        // into this layer under the picture (no cylinder layers on SteamVR)
        if (xrWorldGlowShown(ctx)) {
            // Native: flat in 3D, the glow quad's image drawn here as well
            if (xrPictureCurved(ctx)) xrWorldCurvedGlow(ctx, &et, views);
            else xrWorldFlatGlowInto(ctx, &et, views);
            if (!onepass) xrEyesBarrier(cmd, &et);
            et.clear = 0;
        }
        // Native (lane pass-160): the opening, in the room or the void and the glow, under the picture
        if (window) {
            xrPassWinCut(ctx, cmd, &et, views);
            if (!onepass) xrEyesBarrier(cmd, &et);
            et.clear = 0;
        }
        for (int k = 0; k < surfaces; k++) {
            if (k > 0) {
                if (!onepass) xrEyesBarrier(cmd, &et);
                et.clear = 0;
            }
            xrEyesPanel(ctx, cmd, &et, &screens[k], src);
        }
        ctx->screenPose = heldPose;
        if (!onepass) xrGpuTimeEnd(ctx, GPU_CURVE);
        // Native: the models last, over the picture, as their own layer was
        if (ctx->modelsInPicture) {
            xrModelRecordOver(ctx, cmd, &et, views);
        }
        if (onepass) mlxr_pass_chain_end(usePasses, cmd);
    }
    // Native (lane gpu-144): chained, the room's and the models' time is in the curve's
    if (onepass) xrGpuTimeEnd(ctx, GPU_CURVE);
    cv->drawnSaid = 1;
    for (int e = 0; e < ROOM_EYES; e++) cv->drawnViews[e] = views[e];
    cv->drawnKey = key;
    cv->kept = 0;
    g_gpu144.drawn++;
    cv->layer.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    // Opaque with the room behind the picture, as the room's own layer was
    cv->layer.layerFlags = ctx->roomInPicture && !window ? 0 : XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    ctx->passWinDrawn &= ~(1 << PASSWIN_HOST_PICTURE);
    ctx->passWinDrawn |= window << PASSWIN_HOST_PICTURE;
    cv->layer.space = space;
    cv->layer.viewCount = 2;
    cv->layer.views = cv->eyes;
    if (!cv->layerSaid) {
        cv->layerSaid = 1;
        LOGEV("curved picture: the layer's two views on %s, %dx%d each", xrProjectionEyesOwn(&cv->layer)
              ? "two swapchains within SteamVR's 3458" : "a shared or oversized swapchain (downsampled)", cv->eyeW,
              cv->eyeH);
    }
    return 1;
}

// Native: the curved (or 3D) picture's mip chain from the level the warp just
// drew (mlxr_record_mips), all of it left for the panel pass to sample.
// Native (lane eye-swapchains): one image of them, i.
static void curveMips(VkCommandBuffer cmd, XrCurve* cv, int i) {
    mlxr_record_mips(cmd, cv->pic[i].image, (uint32_t)cv->w, (uint32_t)cv->h, cv->mips);
}

// Records the warp of one picture into swapchain image idx (or the app's own
// image): the picture grade and the sharpening as the panel has them now, and
// M6's 3D (xr_depth.c: the capture for the model, the upsample, the offset
// search, then a warp per eye: native (lane eye-swapchains), into an image of
// its own for the curved or 3D picture, the halves of the double wide chain
// for the quad)
static void recordWarp(XrCtx* ctx, Video* vd, MlxrPasses* passes, VkCommandBuffer cmd, uint32_t idx,
                       const MlxrVideo* video, XrCurve* curve, int newFrame, uint64_t frameIndex) {
    // Mono pre-pass for 3D: decode P010/HDR + guidedChroma ONCE into an
    // RGBA image so downscale, upsample, and both 3D warp eyes sample one
    // cheap texture instead of repeating P010/HDR/5-tap chroma reconstruction.
    // A 10-bit picture goes into a 10-bit image (no dither there), which the
    // eyes' warps dither down to their 8-bit targets as they would the P010
    // (MlxrVideo.deep), so the grade after it does not band dark gradients;
    // an 8-bit picture into RGBA8.
    MlxrVideo activeVideo = *video;
    int prepassed = 0;
    int guidedOn = chromaFromLumaOn(ctx);
    int deep = video->kind == MLXR_VIDEO_P010;
    VkFormat prepassFormat = deep ? MLXR_PREPASS_DEEP_FORMAT : MLXR_PASS_FORMAT;
    if (gpuKnob("MLXR_3D_PREPASS", 1) && ctx->stereoMode != DEPTH_MODE_OFF && ctx->stereoMode != DEPTH_MODE_SBS
            && ctx->stereoLive && !ctx->depthDebug && (deep || guidedOn)
            && ensurePrepass(ctx, vd, (int)video->width, (int)video->height, prepassFormat)) {
        xrGpuTimeBegin(ctx, GPU_PREPASS);
        xrVkImageTo(ctx, &vd->prepass, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        MlxrTarget pt;
        memset(&pt, 0, sizeof(pt));
        pt.view = vd->prepass.view;
        pt.format = prepassFormat;
        pt.rect.extent = (VkExtent2D){ video->width, video->height };
        MlxrWarpParams pw;
        memset(&pw, 0, sizeof(pw));
        pw.video = *video;
        pw.tint[0] = pw.tint[1] = pw.tint[2] = 1.0f;
        pw.srcInset = ctx->srcInsetOn ? 0.5f / (float)video->width : -1.0f;
        pw.chromaGuided = guidedOn;
        mlxr_pass_warp(passes ? passes : ctx->passes, cmd, &pt, &pw);
        xrVkImageTo(ctx, &vd->prepass, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        xrGpuTimeEnd(ctx, GPU_PREPASS);
        memset(&activeVideo, 0, sizeof(activeVideo));
        activeVideo.kind = MLXR_VIDEO_RGBA;
        activeVideo.planes[0] = vd->prepass.view;
        activeVideo.width = activeVideo.texWidth = video->width;
        activeVideo.height = activeVideo.texHeight = video->height;
        activeVideo.deep = deep;
        prepassed = 1;
        vd->prepassUse = ctx->gpuSerial;
        vd->prepassIdleNs = 0;
    }
    else if (vd->prepass.image) {
        // Not needed now (3D off, an 8-bit picture without chroma from luma, ...): gone after a while
        int64_t t = nowNs();
        if (vd->prepassIdleNs == 0) {
            vd->prepassIdleNs = t;
        }
        else if (t - vd->prepassIdleNs >= PREPASS_IDLE_NS && ctx->gpuDone >= vd->prepassUse) {
            LOGI("3d pre-pass image freed, unused for %lld s", (long long)(PREPASS_IDLE_NS / 1000000000LL));
            freePrepass(ctx->vk, vd);
            vd->prepassIdleNs = 0;
        }
    }
    XrDepthDraw dd;
    xrDepthPicture(ctx, &activeVideo, newFrame, frameIndex, nowNs(), &dd);
    if (curve != NULL && dd.eyes > curve->pics) {
        // Never: only a stereo chain warps two eyes, and its own image is two
        dd.eyes = curve->pics;
    }
    // The headset's PC or app list comes up over the 3D: the one picture wide chain holds one eye
    dd.eyes = warpEyesFit(dd.eyes, curve != NULL, vd->width, vd->picW);
    xrGpuTimeBegin(ctx, GPU_WARP);
    // Eye 0's rect: the picture's size (native, PLAN 4.3: one eye's half of
    // a full size host-rendered pair, else the frame's)
    MlxrTarget tg[ROOM_EYES];
    memset(tg, 0, sizeof(tg));
    for (int e = 0; e < ROOM_EYES; e++) {
        tg[e].rect.extent = (VkExtent2D){ (uint32_t)vd->picW, (uint32_t)vd->picH };
    }
    if (curve != NULL) {
        // The curved picture's own images, sampled afterwards by the panel pass
        for (int e = 0; e < dd.eyes; e++) {
            mlxr_barrier(cmd, curve->pic[e].image, VK_IMAGE_ASPECT_COLOR_BIT, curve->pic[e].layout,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            tg[e].view = curve->pic[e].rtView;
            tg[e].format = CURVE_PICTURE_FORMAT;
        }
    }
    else {
        xr_vk_image_barrier(cmd, vd->images[idx].image, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        // Eye 1 lands right of eye 0 in the double wide chain
        for (int e = 0; e < ROOM_EYES; e++) {
            tg[e].view = vd->views[idx];
            tg[e].format = (VkFormat)vd->format;
            tg[e].rect.offset.x = e * (int32_t)vd->picW;
        }
    }
    MlxrWarpParams w;
    memset(&w, 0, sizeof(w));
    w.video = activeVideo;
    w.gradeOn = ctx->gradeOn;
    w.grade[0] = ctx->grade.offset;
    w.grade[1] = ctx->grade.contrast;
    w.grade[2] = ctx->grade.exponent;
    w.grade[3] = ctx->grade.saturation;
    w.tint[0] = w.tint[1] = w.tint[2] = 1.0f;
    // The curved or 3D picture is sharpened by the panel pass (curveRecord)
    w.sharpen = curve != NULL && curve->mode == 1 ? 0.0f : sharpenFor(ctx->sharpenMode);
    w.chromaGuided = prepassed ? 0 : guidedOn;
    // Native (lane picture-160): the flat 2D picture's edges faded as it is drawn; a supersampled one's in its own
    // second pass (superRecord), a curved or 3D one's in the panel pass
    if (curve == NULL && dd.eyes == 1) {
        w.feather = ctx->pictureFade;
        w.corner = ctx->pictureCorner;   // native (lane looks-160)
        w.cornerSplit = ctx->split.live;
        xrPictureCrop(ctx, w.fadeRect);
    }
    ctx->pictureFaded = w.feather > 0.0f || w.corner > 0.0f
            || (curve != NULL && curve->mode != 1 && (ctx->pictureFade > 0.0f || ctx->pictureCorner > 0.0f));
    vd->drawnFade = ctx->pictureFade;
    vd->drawnCorner = ctx->pictureCorner;
    vd->drawnCornerSplit = ctx->split.live;
    xrDepthRecordWarpEyes(ctx, cmd, tg, &w, &dd);
    if (curve != NULL) {
        if (dd.eyes == 2) {
            mlxr_record_mips_pair(cmd, curve->pic[0].image, curve->pic[1].image, (uint32_t)curve->w,
                                  (uint32_t)curve->h, curve->mips);
            curve->pic[0].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            curve->pic[1].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        } else {
            for (int e = 0; e < dd.eyes; e++) {
                curveMips(cmd, curve, e);
                curve->pic[e].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }
        }
        curve->valid = 1;
    }
    // What the layers show from here on (upstream renderVideoFrame)
    ctx->drawnEyes = dd.eyes;
    ctx->warpRedraw = 0;
    vd->drawnCurved = curve != NULL ? curve->mode : 0;
    vd->drawnGradeOn = ctx->gradeOn;
    vd->drawnGrade = ctx->grade;
    vd->drawnSharpen = ctx->sharpenMode;
    vd->drawnChroma = guidedOn;
    vd->drawnEyes = dd.eyes;
    vd->drawnSep = ctx->separationCurrent;
    vd->drawnConv = ctx->convergence;
    vd->drawnZoom[0] = ctx->zoomPct;
    vd->drawnZoom[1] = ctx->zoomX;
    vd->drawnZoom[2] = ctx->zoomY;
    vd->drawnShowDepth = dd.eye[0].showDepth;
    vd->draws++;
}

// Whether the grade, the sharpening or where the picture goes (flat, curved,
// supersampled at a size: drawnCurved's key) moved since it was drawn
static int videoStale(XrCtx* ctx, const Video* vd, int curved) {
    // M6: or the 3D switched (warpRedraw, upstream), or the 3D tab's depth
    // or convergence moved on a picture standing still
    int stereo3d = vd->drawnEyes == 2
            && (fabsf(vd->drawnSep - ctx->separationCurrent) > 1e-6f
                || fabsf(vd->drawnConv - ctx->convergence) > 1e-6f);
    // Native (PLAN 4b.6): or the part of the picture shown moved
    int zoomed = vd->drawnZoom[0] != ctx->zoomPct || vd->drawnZoom[1] != ctx->zoomX || vd->drawnZoom[2] != ctx->zoomY;
    return vd->draws > 0 && (vd->drawnGradeOn != ctx->gradeOn || vd->drawnSharpen != ctx->sharpenMode
                             || vd->drawnChroma != chromaFromLumaOn(ctx)
                             || vd->drawnCurved != curved || ctx->warpRedraw || stereo3d || zoomed
                             || (curved != 1 && vd->drawnFade != ctx->pictureFade)
                             // Native (lane looks-160): rounded, or one screen's corners and now a split's
                             || (curved != 1 && (vd->drawnCorner != ctx->pictureCorner
                                                 || (ctx->pictureCorner > 0.0f && vd->drawnCornerSplit != ctx->split.live)))
                             || xrPictureShapeStale(ctx, vd->frameW, vd->frameH)
                             || memcmp(&vd->drawnGrade, &ctx->grade, sizeof(PictureGrade)) != 0);
}

// Where a warp goes: the picture's swapchain image (acquired), or the curved
// picture's own image. 1 when there is somewhere to draw.
static int videoTarget(XrCtx* ctx, Video* vd, XrCurve* curve, int curved, uint32_t* idx, int* swapAcquired) {
    *swapAcquired = 0;
    if (curved) {
        // The curve's own image is the picture's size, one per eye with a
        // stereo chain (native, lane eye-swapchains; it was as wide as the
        // chain), the supersampled picture's one (never in 3D)
        return curvePicture(ctx, curve, vd->picW, vd->picH, curve->mode == 1 ? vd->pics : 1,
                            ctx->stereoMode == DEPTH_MODE_SBS && ctx->sbsFull) == 0;
    }
    XrSwapchainImageAcquireInfo ai = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
    XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
    wi.timeout = XR_INFINITE_DURATION;
    if (!checkXr(xrAcquireSwapchainImage(vd->swapchain, &ai, idx), "acquire video image")) {
        return 0;
    }
    if (!checkXr(xrWaitSwapchainImage(vd->swapchain, &wi), "wait video image")) {
        XrSwapchainImageReleaseInfo rl = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
        xrReleaseSwapchainImage(vd->swapchain, &rl);
        return 0;
    }
    *swapAcquired = 1;
    return 1;
}

// ---- the supersampled picture (M5) ------------------------------------------------
// Upstream asked the compositor to supersample the picture's layer (FB layer
// settings, NORMAL or QUALITY); SteamVR has none. Natively, with the Display
// tab's Supersample row on, the warp goes into an image of the app's own and
// mlxr_pass_supersample draws it, filtered over each display pixel's
// footprint, into a swapchain the size the picture covers on the display; the
// quad layer shows that one. Only while the picture is minified by 1.3 or
// more (tests/m5 supersample: at the default placement, 2.79, the error
// against the ideal halves when the compositor samples bilinear from a one
// level image). Sizes snap to 16 px and change by 15% or more, never in a drag.

#define SUPER_MIN_RATIO 1.3f
#define SUPER_IMAGES 8

typedef struct XrSuper {
    XrCurve pic;                // the warp's own image (the curve's kind)
    XrSwapchain swapchain;
    uint32_t count;
    XrSwapchainImageVulkan2KHR images[SUPER_IMAGES];
    VkImageView views[SUPER_IMAGES];
    int w, h;                   // the swapchain's
    int wantW, wantH;           // this frame's
    float ratio;
    int failed;
    int acquired;
    int filled;
    int saidW;
} XrSuper;

static void superDestroySwapchain(XrCtx* ctx, XrSuper* ss) {
    for (uint32_t i = 0; i < ss->count; i++) vkDestroyImageView(ctx->vk->device, ss->views[i], NULL);
    ss->count = 0;
    if (ss->swapchain) {
        xrDestroySwapchain(ss->swapchain);
        ctx->swapchainsAlive--;
    }
    ss->swapchain = XR_NULL_HANDLE;
    ss->w = ss->h = 0;
    ss->filled = 0;
}

static void superDestroy(XrCtx* ctx, XrSuper* ss) {
    superDestroySwapchain(ctx, ss);
    curveFreePicture(ctx->vk, &ss->pic);
    curveFreeSpare(ctx->vk, &ss->pic);   // a full size pair's (videoTarget's keep)
}

// Whether the picture is supersampled this frame, and at what size
static int superWanted(XrCtx* ctx, const Video* vd, XrSuper* ss, int curvedNow) {
    // M6: not while the 3D is on (each eye has its own picture)
    if (ctx->supersampleMode <= 0 || curvedNow || ss->failed || ctx->launcher != LAUNCHER_NONE || !vd->swapchain
            || (ctx->stereoMode != DEPTH_MODE_OFF && ctx->stereoLive) || ctx->recommendedEyeWidth <= 0) {
        return 0;
    }
    XrPosef pose;
    float pw, ph;
    XrSpace space;
    xrPictureView(ctx, &pose, &pw, &ph, &space);
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO };
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = ctx->predictedDisplayTime;
    li.space = space;
    XrViewState vs = { XR_TYPE_VIEW_STATE };
    XrView views[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
    uint32_t n = 0;
    if (XR_FAILED(xrLocateViews(ctx->session, &li, &vs, 2, &n, views)) || n < 2) {
        return ss->filled && ss->w > 0;
    }
    // How many of the eye's pixels the picture covers across, from the
    // eye's middle: its angle over the eye's pixels a radian
    float ex = pose.position.x - views[0].pose.position.x, ey = pose.position.y - views[0].pose.position.y,
          ez = pose.position.z - views[0].pose.position.z;
    float d = sqrtf(ex * ex + ey * ey + ez * ez);
    float fov = views[0].fov.angleRight - views[0].fov.angleLeft;
    if (d < 0.05f || fov <= 0.0f) {
        return 0;
    }
    float covered = 2.0f * atanf(0.5f * pw / d) * (float)ctx->recommendedEyeWidth / fov;
    float ratio = (float)xrScreenPictureWidth(ctx) / covered;
    // Native (lane screens-160): one image for all of a split's screens, sharp enough for the largest one
    for (int i = 0; ctx->split.live && i < splitCount(ctx->split.live); i++) {
        SplitPlace at;
        int x, w;
        xrSplitPlace(ctx, i, &at);
        splitRegion(ctx->split.live, i, ctx->videoWidth, &x, &w);
        ex = at.pose.position.x - views[0].pose.position.x;
        ey = at.pose.position.y - views[0].pose.position.y;
        ez = at.pose.position.z - views[0].pose.position.z;
        d = sqrtf(ex * ex + ey * ey + ez * ez);
        if (d >= 0.05f) {
            covered = 2.0f * atanf(0.5f * at.width / d) * (float)ctx->recommendedEyeWidth / fov;
            ratio = fminf(ratio, (float)w / covered);
        }
    }
    ss->ratio = ratio;
    if (ratio < SUPER_MIN_RATIO) {
        return 0;
    }
    int tw = ((int)ceilf((float)ctx->videoWidth / ratio) + 15) & ~15;
    if (tw < 64) tw = 64;
    int th = (int)lroundf((float)tw * (float)ctx->videoHeight / (float)ctx->videoWidth);
    int dragging = ctx->grabMode != GRAB_NONE || ctx->cogDragSlider >= 0;
    if (ss->swapchain && (dragging || abs(tw - ss->w) * 100 < 15 * ss->w)) {
        tw = ss->w;
        // Native (lane picture-160): in the picture's shape as it is now
        th = (int)lroundf((float)tw * (float)ctx->videoHeight / (float)ctx->videoWidth);
    }
    ss->wantW = tw;
    ss->wantH = th;
    return 1;
}

// Where this frame's warp goes: the curved or 3D picture's own image, the supersampled one's, or NULL for the
// swapchain; *key is what it counts as for videoStale
static XrCurve* pictureWay(XrCtx* ctx, const Video* vd, XrCurve* curve, XrSuper* ss, int curvedNow, int shouldRender,
                           int* ssNow, int* key) {
    *ssNow = shouldRender && superWanted(ctx, vd, ss, curvedNow);
    *key = curvedNow ? 1 : *ssNow ? 2 + ((ss->wantW << 4) | ctx->supersampleMode) : 0;
    ss->pic.mode = *key;
    return curvedNow ? curve : *ssNow ? &ss->pic : NULL;
}

static int superSwapchain(XrCtx* ctx, XrSuper* ss, int64_t format) {
    if (ss->swapchain && ss->w == ss->wantW && ss->h == ss->wantH) {
        return 0;
    }
    if (ss->swapchain) {
        // Native (lane fif-sync): a frame still on the GPU (two in flight) may be drawing into the old
        // images; with one in flight the frame's fence had already idled it
        vkDeviceWaitIdle(ctx->vk->device);
    }
    superDestroySwapchain(ctx, ss);
    XrSwapchainCreateInfo ci = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    ci.format = format;
    ci.sampleCount = 1;
    ci.width = (uint32_t)ss->wantW;
    ci.height = (uint32_t)ss->wantH;
    ci.faceCount = ci.arraySize = ci.mipCount = 1;
    if (!checkXr(xrCreateSwapchain(ctx->session, &ci, &ss->swapchain), "create supersampled picture swapchain")) {
        ss->failed = 1;
        return -1;
    }
    ctx->swapchainsAlive++;
    xrEnumerateSwapchainImages(ss->swapchain, 0, &ss->count, NULL);
    if (ss->count > SUPER_IMAGES) ss->count = SUPER_IMAGES;
    for (uint32_t i = 0; i < ss->count; i++) ss->images[i] = (XrSwapchainImageVulkan2KHR){ XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR };
    xrEnumerateSwapchainImages(ss->swapchain, ss->count, &ss->count, (XrSwapchainImageBaseHeader*)ss->images);
    for (uint32_t i = 0; i < ss->count; i++) {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = ss->images[i].image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = (VkFormat)format;
        vi.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(ctx->vk->device, &vi, NULL, &ss->views[i]) != VK_SUCCESS) return -1;
    }
    ss->w = ss->wantW;
    ss->h = ss->wantH;
    LOGEV("supersampled picture: %dx%d on the display for a %dx%d picture (minification %.2f); swapchains alive %d "
          "of 16", ss->w, ss->h, ctx->videoWidth, ctx->videoHeight, ss->ratio, ctx->swapchainsAlive);
    return 0;
}

// The picture just warped into ss->pic, filtered down into the swapchain
static void superRecord(XrCtx* ctx, XrSuper* ss, MlxrPasses* passes, VkCommandBuffer cmd, int64_t format) {
    if (superSwapchain(ctx, ss, format) != 0) {
        return;
    }
    uint32_t idx = 0;
    if (!xrArtAcquire(ss->swapchain, "acquire supersampled picture image", &idx)) {
        return;
    }
    mlxr_barrier(cmd, ss->images[idx].image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    MlxrTarget t;
    memset(&t, 0, sizeof(t));
    t.view = ss->views[idx];
    t.format = (VkFormat)format;
    t.rect.extent = (VkExtent2D){ (uint32_t)ss->w, (uint32_t)ss->h };
    MlxrSupersampleParams sp;
    memset(&sp, 0, sizeof(sp));
    sp.src = ss->pic.pic[0].view;
    xrPictureCrop(ctx, sp.srcRect);   // native (lane picture-160): all of it with no crop
    // Normal and Quality, upstream's two levels
    sp.taps = ctx->supersampleMode >= 2 ? 4 : 2;
    sp.feather = ctx->pictureFade;   // native (lane picture-160)
    sp.corner = ctx->pictureCorner;  // native (lane looks-160)
    sp.cornerSplit = ctx->split.live;
    mlxr_pass_supersample(passes, cmd, &t, &sp);
    ss->acquired = 1;
    if (ss->saidW != ss->w) {
        ss->saidW = ss->w;
        LOGI("picture supersampled to %dx%d, %d taps", ss->w, ss->h, sp.taps);
    }
}

// ---- small swapchains made by the host ------------------------------------------

typedef struct Frame {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    int recording;
    uint64_t fenced;            // native (lane fif-sync): the timeline value of the submission the fence covers
} Frame;

// Native (lane sentry-reports, 1.4.0): a lost device is noted for the crash report (report/crash.h), so a run
// that ends badly after it says "Graphics Driver Stopped Responding"
static VkResult vkLostCheck(VkResult r, const char* what) {
    if (r == VK_ERROR_DEVICE_LOST) {
        LOGE("%s: VK_ERROR_DEVICE_LOST", what);
        mlxr_crash_note_cause("device-lost", what);
    }
    return r;
}

static VkCommandBuffer frameBegin(XrCtx* ctx, Frame* fr) {
    if (fr->recording) {
        return fr->cmd;
    }
    // The buffer may still be on the GPU from the frame's earlier submission
    vkLostCheck(vkWaitForFences(ctx->vk->device, 1, &fr->fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    vkResetCommandBuffer(fr->cmd, 0);
    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(fr->cmd, &cbi);
    fr->recording = 1;
    return fr->cmd;
}

// Native (lane fif-sync): the passthrough backdrop's clears (ensurePassthroughSwapchain) go up in
// submissions of their own, a command buffer per swapchain image, after the frame's. They used to be
// recorded into the frame's command buffer once it had gone to the GPU, which meant waiting for the
// frame just submitted first, and the image was released before its clear was submitted.
#define BACKDROP_IMAGES 8
static VkCommandPool g_backdropPool;              // the first frame slot's
static VkCommandBuffer g_backdropCmd[BACKDROP_IMAGES];
static uint64_t g_backdropSerial[BACKDROP_IMAGES]; // the submission that last used each
static uint64_t* g_timelineValue;                 // the frame timeline's last value handed out (Video.value)

// Native (lane frames-in-flight): every frame slot's last submission finished (before a stream's
// video resources go, which a frame still in flight may read)
static void framesWaitAll(const XrVk* vk, Frame* frames, int count) {
    for (int i = 0; i < count; i++) {
        if (frames[i].fence) vkLostCheck(vkWaitForFences(vk->device, 1, &frames[i].fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    }
}

// Native (lane frames-in-flight): MLXR_FRAMES_IN_FLIGHT, 1 (each frame waits for the one before
// to finish on the GPU, as before) or 2 (it waits for the one before that). 1 by default: a run
// with 2 once hard-reset the headset, so 2 is opt-in until that is understood
#define MLXR_FRAMES_IN_FLIGHT_DEFAULT 1
static int framesInFlightWanted(void) {
    const char* v = getenv("MLXR_FRAMES_IN_FLIGHT");
    int n = v != NULL && *v ? atoi(v) : MLXR_FRAMES_IN_FLIGHT_DEFAULT;
    return n >= 2 ? XR_FRAMES_MAX : 1;
}

// One image of the backdrop swapchain cleared to a colour (linear red, green,
// blue, alpha) and left ready to be released
static void clearBackdropImage(VkCommandBuffer cmd, VkImage image, const float linear[4]) {
    mlxr_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue value = { { linear[0], linear[1], linear[2], linear[3] } };
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &range);
    mlxr_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}

// Native (lane fif-sync): the backdrop image idx (acquired and waited) cleared in a submission of
// its own that signals the frame timeline, then released. Nothing waits for the frame just
// submitted: the image's command buffer was last used when the image was last cleared, frames ago.
// Returns 0 when the clear did not go up (the image is released all the same).
static int backdropClear(XrCtx* ctx, XrSwapchain sc, uint32_t idx, VkImage image, const float linear[4]) {
    VkDevice dev = ctx->vk->device;
    int ok = 0;
    if (idx < BACKDROP_IMAGES && g_backdropPool != VK_NULL_HANDLE && g_timelineValue != NULL) {
        VkCommandBuffer* cmd = &g_backdropCmd[idx];
        if (*cmd == VK_NULL_HANDLE) {
            VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            cai.commandPool = g_backdropPool;
            cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            cai.commandBufferCount = 1;
            if (vkAllocateCommandBuffers(dev, &cai, cmd) != VK_SUCCESS) *cmd = VK_NULL_HANDLE;
        }
        else {
            xrGpuWaitFor(ctx, g_backdropSerial[idx]);
        }
        if (*cmd != VK_NULL_HANDLE && g_backdropSerial[idx] <= ctx->gpuDone) {
            vkResetCommandBuffer(*cmd, 0);
            VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
            cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkBeginCommandBuffer(*cmd, &cbi);
            clearBackdropImage(*cmd, image, linear);
            vkEndCommandBuffer(*cmd);
            uint64_t signal = *g_timelineValue + 1;
            VkTimelineSemaphoreSubmitInfo tsi = { VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
            tsi.signalSemaphoreValueCount = 1;
            tsi.pSignalSemaphoreValues = &signal;
            VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
            si.pNext = &tsi;
            si.commandBufferCount = 1;
            si.pCommandBuffers = cmd;
            si.signalSemaphoreCount = 1;
            si.pSignalSemaphores = &ctx->gpuTimeline;
            if (vkLostCheck(vkQueueSubmit(ctx->vk->queue, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit") == VK_SUCCESS) {
                *g_timelineValue = signal;
                ctx->gpuSubmitted = signal;
                g_backdropSerial[idx] = signal;
                ok = 1;
            }
            else {
                LOGE("passthrough backdrop: vkQueueSubmit failed");
            }
        }
    }
    XrSwapchainImageReleaseInfo rl = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
    xrReleaseSwapchainImage(sc, &rl);
    return ok;
}

// The fork's projection layer behind everything: transparent when passthrough
// is on, and since lane wave3-visual also dimmed (black at the Background
// dim's alpha) or, in the void, the void's colour. Made once; a change of
// colour clears the next image the layer will show.
static int ensurePassthroughSwapchain(XrCtx* ctx, int size) {
    // The colour as the _SRGB image holds it: the red, green and blue as typed
    // are cleared as their linear values
    float want[4] = { srgbToLinear(ctx->backdropWant[0]), srgbToLinear(ctx->backdropWant[1]),
                      srgbToLinear(ctx->backdropWant[2]), ctx->backdropWant[3] };
    if (ctx->passthroughSwapchain != XR_NULL_HANDLE) {
        if (ctx->backdropDrawnValid
                && memcmp(ctx->backdropDrawn, ctx->backdropWant, sizeof(ctx->backdropDrawn)) == 0) {
            return 1;
        }
        uint32_t idx = 0;
        XrSwapchainImageAcquireInfo aq = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
        if (!checkXr(xrAcquireSwapchainImage(ctx->passthroughSwapchain, &aq, &idx), "acquire passthrough image")) {
            return 0;
        }
        XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
        wi.timeout = XR_INFINITE_DURATION;
        xrWaitSwapchainImage(ctx->passthroughSwapchain, &wi);
        // Native (lane fif-sync): a clear that did not go up is tried again next frame
        if (idx >= ctx->passthroughImageCount) {
            XrSwapchainImageReleaseInfo rl = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
            xrReleaseSwapchainImage(ctx->passthroughSwapchain, &rl);
        }
        else if (!backdropClear(ctx, ctx->passthroughSwapchain, idx, ctx->passthroughImages[idx], want)) {
            return 1;
        }
        memcpy(ctx->backdropDrawn, ctx->backdropWant, sizeof(ctx->backdropDrawn));
        ctx->backdropDrawnValid = 1;
        return 1;
    }
    XrSwapchainCreateInfo ci = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    ci.usageFlags = XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    ci.format = VK_FORMAT_R8G8B8A8_SRGB;
    ci.sampleCount = 1;
    ci.width = ci.height = (uint32_t)size;
    ci.faceCount = ci.arraySize = ci.mipCount = 1;
    XrSwapchain sc = XR_NULL_HANDLE;
    if (!checkXr(xrCreateSwapchain(ctx->session, &ci, &sc), "create passthrough swapchain")) {
        return 0;
    }
    ctx->swapchainsAlive++;
    uint32_t count = 0;
    XrSwapchainImageVulkan2KHR imgs[8];
    xrEnumerateSwapchainImages(sc, 0, &count, NULL);
    if (count > 8) count = 8;
    for (uint32_t i = 0; i < count; i++) imgs[i] = (XrSwapchainImageVulkan2KHR){ XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR };
    xrEnumerateSwapchainImages(sc, count, &count, (XrSwapchainImageBaseHeader*)imgs);
    // Every image cleared to the colour, one acquire each. Native (lane fif-sync): each in a
    // submission of its own, submitted before the image is released
    ctx->passthroughImageCount = count;
    int cleared = 1;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t idx = 0;
        XrSwapchainImageAcquireInfo aq = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
        if (!checkXr(xrAcquireSwapchainImage(sc, &aq, &idx), "acquire passthrough image")) {
            cleared = 0;
            break;
        }
        XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
        wi.timeout = XR_INFINITE_DURATION;
        xrWaitSwapchainImage(sc, &wi);
        if (idx < 8) ctx->passthroughImages[idx] = imgs[idx].image;
        if (!backdropClear(ctx, sc, idx, imgs[idx].image, want)) cleared = 0;
    }
    memcpy(ctx->backdropDrawn, ctx->backdropWant, sizeof(ctx->backdropDrawn));
    ctx->backdropDrawnValid = cleared;
    ctx->passthroughSwapchain = sc;
    LOGEV("passthrough projection layer ready (%dx%d transparent, %u images); swapchains alive %d of 16", size,
          size, count, ctx->swapchainsAlive);
    return 1;
}

// ---- events (upstream pollEvents, handleSessionStateChange) ------------------

static void runtimeEnded(XrCtx* ctx, const char* what) {
    ctx->exitRequested = 1;
    if (strstr(what, "loss pending") != NULL) {
        mlxr_crash_note_cause("xr-lost", what);   // native (lane sentry-reports, 1.4.0): SteamVR went
    }
    if (ctx->exitReason[0] == '\0') {
        snprintf(ctx->exitReason, sizeof(ctx->exitReason), "%s", what);
        LOGEV("frame loop ending: %s", ctx->exitReason);
    }
}

static void handleSessionStateChange(XrCtx* ctx, XrSessionState newState, const XrAppHooks* hk) {
    LOGEV("session state %d -> %d", ctx->sessionState, newState);
    xrSteamKbSession(ctx, ctx->sessionState, newState);   // native (lane steamkb-160)
    ctx->sessionState = newState;
    ctx->focusSaid = xrSteamKbFocus(ctx);
    if (hk->focus) hk->focus(hk->user, ctx->focusSaid);
    switch (newState) {
        case XR_SESSION_STATE_READY: {
            XrSessionBeginInfo beginInfo = { XR_TYPE_SESSION_BEGIN_INFO };
            beginInfo.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            if (checkXr(xrBeginSession(ctx->session, &beginInfo), "xrBeginSession")) {
                ctx->sessionRunning = 1;
                ctx->headsetOff = 0;   // native: a runtime that knows better says so after this
                ctx->sessionBegins++;
                LOGEV("session begun (%d begun, %d ended)", ctx->sessionBegins, ctx->sessionEnds);
                displaySessionBegun(ctx);
            }
            break;
        }
        case XR_SESSION_STATE_FOCUSED:
            if (!ctx->everFocused) {
                LOGEV("session focused for the first time");
            }
            ctx->everFocused = 1;
            displayFocused(ctx);
            break;
        case XR_SESSION_STATE_STOPPING:
            checkXr(xrEndSession(ctx->session), "xrEndSession");
            ctx->sessionRunning = 0;
            ctx->sessionEnds++;
            LOGEV("session ended for the runtime (%d begun, %d ended)", ctx->sessionBegins, ctx->sessionEnds);
            break;
        case XR_SESSION_STATE_EXITING:
        case XR_SESSION_STATE_LOSS_PENDING:
            ctx->sessionRunning = 0;
            runtimeEnded(ctx, newState == XR_SESSION_STATE_EXITING ? "session exiting" : "session loss pending");
            break;
        default:
            break;
    }
}

static void pollEvents(XrCtx* ctx, const XrAppHooks* hk) {
    XrEventDataBuffer event;
    for (;;) {
        event.type = XR_TYPE_EVENT_DATA_BUFFER;
        event.next = NULL;
        if (xrPollEvent(ctx->instance, &event) != XR_SUCCESS) {
            break;
        }
        switch (event.type) {
            case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED:
                handleSessionStateChange(ctx, ((XrEventDataSessionStateChanged*)&event)->state, hk);
                break;
            case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
                XrEventDataReferenceSpaceChangePending* change = (XrEventDataReferenceSpaceChangePending*)&event;
                if (change->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) {
                    recentreScreen(ctx);
                    // The head jumps in the space when the change lands, which
                    // head aim must not read as a turn
                    XrTime hold = ctx->predictedDisplayTime + HEAD_AIM_RECENTRE_HOLD_NS;
                    ctx->headAimRecentring = 1;
                    ctx->headAimRecentreAt = change->changeTime > hold ? change->changeTime : hold;
                    xrSteamRecentre(ctx, ctx->headAimRecentreAt);   // native (lane steam-controller)
                }
                break;
            }
            case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
                refreshInputSource(ctx);
                break;
            case XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB: {
                XrEventDataDisplayRefreshRateChangedFB* rate = (XrEventDataDisplayRefreshRateChangedFB*)&event;
                displayRateChanged(ctx, rate->fromDisplayRefreshRate, rate->toDisplayRefreshRate);
                break;
            }
            case XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT: {
                // Native (lane wave3-session): the headset off or on
                const XrEventDataUserPresenceChangedEXT* up = (const XrEventDataUserPresenceChangedEXT*)&event;
                LOGEV("user presence: headset %s", up->isUserPresent ? "on" : "off");
                ctx->headsetOff = !up->isUserPresent;
                if (hk->presence) hk->presence(hk->user, up->isUserPresent ? 1 : 0);
                break;
            }
            case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
                runtimeEnded(ctx, "instance loss pending");
                break;
            default:
                break;
        }
    }
}

// ---- the instance (upstream initXrInstance, Vulkan in place of GL ES) ----------

// Native (lane av-latency): XR_KHR_convert_timespec_time puts the runtime's
// predicted display times on CLOCK_MONOTONIC, for the log's latency line
// (how far ahead poses are predicted, decoder submit to photons)
typedef XrResult(XRAPI_PTR* ConvertTimeFn)(XrInstance instance, XrTime time, struct timespec* out);
static int g_convertTimeOffered;
static ConvertTimeFn g_xrTimeToTimespec;
// Native (lane wave3-session): XR_EXT_user_presence is offered and enabled (the headset's on and off
// come as events), and the system says it has the sensor
static int g_presenceOffered, g_presenceSupported;

// 0 when the runtime cannot say
static int64_t xrTimeToMonoNs(XrInstance instance, XrTime t) {
    struct timespec ts;
    if (!g_xrTimeToTimespec || XR_FAILED(g_xrTimeToTimespec(instance, t, &ts))) return 0;
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int offered(const XrExtensionProperties* exts, uint32_t n, const char* name) {
    for (uint32_t i = 0; i < n; i++) {
        if (!strcmp(exts[i].extensionName, name)) return 1;
    }
    return 0;
}

// Native (lane gpu-144): the GPU switches, and what the runtime offers for foveation. Valve's
// implicit API layer XR_APILAYER_VALVE_fdm_injection registers the height of every swapchain over
// about 1000 px and puts a gaze-driven fragment density map on each of our own renderings of the
// same height: the curved layer's per-eye passes (good: fewer fragments away from the gaze), but
// also any of ours that only shares a height with one (the picture's own image is the stream's
// height, which the video swapchain registers). MLXR_FDM_LAYER=0 turns the layer off for an A/B
// (its own DISABLE_VULKAN_FDM_INJECTION_LAYER, set before the instance); FDM_DEBUG=1 makes the
// layer log what it foveates. Native (1.3.4): the Foveated rendering setting ([display] foveated)
// turns it off the same way; MLXR_FDM_LAYER, when set, wins (settings_fdm_layer_off).
// Native (1.3.4): what this process set the layer up as (-1 before the instance), and whether the environment
// it was started with turned it off already (then no setting turns it on). MLXR_FDM_OFF_BY_SETTING marks the
// DISABLE_ variable as ours, so a fresh process started for a changed setting (xr_app_fdm_layer_off) does
// not take it for the environment's.
static atomic_int g_fdmOffApplied = -1;
static atomic_int g_fdmOffByEnv;

int xr_app_fdm_layer_off(int* byEnvironment) {
    if (byEnvironment) *byEnvironment = atomic_load(&g_fdmOffByEnv);
    return atomic_load(&g_fdmOffApplied);
}

static void gpuSwitchesAtStart(const XrExtensionProperties* exts, uint32_t n, const Settings* s) {
    const char* fdm = getenv("MLXR_FDM_LAYER");
    const char* fdmWhy = "unset";
    const char* ours = getenv("MLXR_FDM_OFF_BY_SETTING");
    if (ours != NULL && ours[0] != 0) {
        unsetenv("DISABLE_VULKAN_FDM_INJECTION_LAYER");
        unsetenv("MLXR_FDM_OFF_BY_SETTING");
    }
    const char* given = getenv("DISABLE_VULKAN_FDM_INJECTION_LAYER");
    int byEnv = given != NULL && given[0] != 0;
    if (s != NULL && !byEnv && settings_fdm_layer_off(s, fdm, &fdmWhy)) {
        setenv("DISABLE_VULKAN_FDM_INJECTION_LAYER", "1", 1);
        setenv("MLXR_FDM_OFF_BY_SETTING", "1", 1);
    }
    else if (s == NULL && !byEnv && fdm != NULL && fdm[0] == '0') {
        fdmWhy = "MLXR_FDM_LAYER";
        setenv("DISABLE_VULKAN_FDM_INJECTION_LAYER", "1", 1);
        setenv("MLXR_FDM_OFF_BY_SETTING", "1", 1);
    }
    else if (byEnv) {
        fdmWhy = "DISABLE_VULKAN_FDM_INJECTION_LAYER in the environment";
    }
    int layerThere = 0;
    uint32_t nl = 0;
    if (XR_SUCCEEDED(xrEnumerateApiLayerProperties(0, &nl, NULL)) && nl > 0 && nl < 64) {
        XrApiLayerProperties lp[64];
        for (uint32_t i = 0; i < nl; i++) lp[i] = (XrApiLayerProperties){ XR_TYPE_API_LAYER_PROPERTIES };
        if (XR_SUCCEEDED(xrEnumerateApiLayerProperties(nl, &nl, lp))) {
            for (uint32_t i = 0; i < nl; i++) {
                if (strstr(lp[i].layerName, "fdm_injection")) layerThere = 1;
            }
        }
    }
    const char* off = getenv("DISABLE_VULKAN_FDM_INJECTION_LAYER");
    atomic_store(&g_fdmOffByEnv, byEnv);
    atomic_store(&g_fdmOffApplied, off != NULL && off[0] != 0);
    LOGEV("gpu144: Valve fdm_injection layer %s%s (by %s; MLXR_FDM_LAYER=%s); XR_FB_foveation %s, "
          "XR_FB_foveation_vulkan %s (not used: the layer already foveates our eye-height passes)",
          layerThere ? "installed" : "not found", layerThere ? (off && *off ? ", turned off" : ", on") : "",
          fdmWhy, fdm ? fdm : "unset", offered(exts, n, "XR_FB_foveation") ? "offered" : "absent",
          offered(exts, n, "XR_FB_foveation_vulkan") ? "offered" : "absent");
    LOGEV("gpu144: switches MLXR_CURVE_ONEPASS=%d (room, glow, picture and models in one rendering per eye), "
          "MLXR_GLOW_HOLE=%d (no glow under the picture's opaque middle), MLXR_ROOM_OCCLUDE=%d (no room "
          "shaded behind it), MLXR_CURVE_REUSE=%d (send the curved layer again when nothing changed and the "
          "head is within %.2f deg / %.1f mm, at most %d frames in a row)",
          gpuKnob("MLXR_CURVE_ONEPASS", 1), xrGlowHoleOn(), gpuKnob("MLXR_ROOM_OCCLUDE", 1),
          gpuKnob("MLXR_CURVE_REUSE", 0), (double)gpuKnobF("MLXR_CURVE_REUSE_DEG", 0.3f),
          (double)gpuKnobF("MLXR_CURVE_REUSE_MM", 2.0f), gpuKnob("MLXR_CURVE_REUSE_MAX", 3));
    int fsr = xrRoomFsrSwitch();
    char fsrText[16];
    snprintf(fsrText, sizeof(fsrText), "%dx%d", fsr, fsr);
    LOGEV("gpu144: switches MLXR_3D_PREPASS=%d (3D: the picture decoded once into a pre-pass image for the depth "
          "capture and both eyes; 10-bit for a 10-bit picture), MLXR_ROOM_OFFSCREEN=%d (a room in the picture drawn "
          "at a smaller size and scaled into the eyes), MLXR_ROOM_FSR=%s (the room's shading rate in the eyes' own "
          "pass)", gpuKnob("MLXR_3D_PREPASS", 1), gpuKnob("MLXR_ROOM_OFFSCREEN", 1),
          fsr > 0 ? fsrText : "by the environment's resolution");
}

static int initInstance(XrCtx* ctx, const Settings* s) {
    uint32_t n = 0;
    if (XR_FAILED(xrEnumerateInstanceExtensionProperties(NULL, 0, &n, NULL))) {
        LOGE("no OpenXR runtime reachable: is SteamVR running?");
        return 0;
    }
    XrExtensionProperties* exts = calloc(n, sizeof(*exts));
    for (uint32_t i = 0; i < n; i++) exts[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    xrEnumerateInstanceExtensionProperties(NULL, n, &n, exts);
    if (!offered(exts, n, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)) {
        LOGE("runtime lacks XR_KHR_vulkan_enable2");
        free(exts);
        return 0;
    }
    ctx->cylinderSupported = 0; // none on SteamVR; the curve is the host's (see curve below)
    ctx->frameInteraction = offered(exts, n, "XR_VALVE_frame_controller_interaction");
    ctx->refreshRateSupported = offered(exts, n, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    ctx->perfSettingsSupported = offered(exts, n, XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME);
    ctx->metricsSupported = offered(exts, n, XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
    ctx->handInteraction = offered(exts, n, XR_EXT_HAND_INTERACTION_EXTENSION_NAME);
    ctx->msftHandInteraction = offered(exts, n, XR_MSFT_HAND_INTERACTION_EXTENSION_NAME);
    ctx->handTracking = offered(exts, n, XR_EXT_HAND_TRACKING_EXTENSION_NAME);
    ctx->handAimOffered = offered(exts, n, XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME);
    ctx->eyeGaze = offered(exts, n, XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
    g_convertTimeOffered = offered(exts, n, "XR_KHR_convert_timespec_time");
    g_presenceOffered = offered(exts, n, XR_EXT_USER_PRESENCE_EXTENSION_NAME);
    g_presenceSupported = 0;
    ctx->handsEnabled = s->hand_tracking;
    if (!ctx->handsEnabled) {
        ctx->handInteraction = 0;
        ctx->msftHandInteraction = 0;
        ctx->handTracking = 0;
        ctx->handAimOffered = 0;
        LOGI("hand tracking off by preference");
    }
    // Native (lane a11y-2): the gaze extension whenever the runtime offers it,
    // and the gaze action with it (xr_input.c), so the Accessibility tab can say
    // whether eye gaze arrives and its Eyes cell works without config.ini.
    // Reading the gaze points nothing: the eyes point only with gaze = true or
    // pointer_source = gaze (gazeEnabled, headPointing). gazeAsked says, for
    // the log, whether the settings wanted it for themselves.
    ctx->gazeOffered = ctx->eyeGaze;
    ctx->gazeAsked = s->gaze || s->pointer_source == POINTER_SOURCE_GAZE;
    gpuSwitchesAtStart(exts, n, s); // native (lane gpu-144; 1.3.4: the Foveated rendering setting)
    free(exts);

    const char* enabled[16];
    uint32_t ne = 0;
    enabled[ne++] = XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    if (ctx->frameInteraction) enabled[ne++] = "XR_VALVE_frame_controller_interaction";
    if (ctx->refreshRateSupported) enabled[ne++] = XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME;
    if (ctx->perfSettingsSupported) enabled[ne++] = XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME;
    if (ctx->metricsSupported) enabled[ne++] = XR_META_PERFORMANCE_METRICS_EXTENSION_NAME;
    if (ctx->handInteraction) enabled[ne++] = XR_EXT_HAND_INTERACTION_EXTENSION_NAME;
    if (ctx->handTracking) enabled[ne++] = XR_EXT_HAND_TRACKING_EXTENSION_NAME;
    ctx->handAimOffered = ctx->handAimOffered && ctx->handTracking;
    if (ctx->handAimOffered) enabled[ne++] = XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME;
    if (ctx->eyeGaze) enabled[ne++] = XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME;
    if (ctx->msftHandInteraction) enabled[ne++] = XR_MSFT_HAND_INTERACTION_EXTENSION_NAME;
    if (g_convertTimeOffered) enabled[ne++] = "XR_KHR_convert_timespec_time";
    if (g_presenceOffered) enabled[ne++] = XR_EXT_USER_PRESENCE_EXTENSION_NAME;

    XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
    strcpy(ici.applicationInfo.applicationName, "Moonlight XR for Frame");
    strcpy(ici.applicationInfo.engineName, "mlxr");
    ici.applicationInfo.applicationVersion = 4;
    ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ici.enabledExtensionCount = ne;
    ici.enabledExtensionNames = enabled;
    if (!checkXr(xrCreateInstance(&ici, &ctx->instance), "xrCreateInstance")) {
        return 0;
    }
    probeDisplayExtensions(ctx);
    xrMetricsProbe(ctx);
    g_xrTimeToTimespec = NULL;
    if (g_convertTimeOffered
        && XR_FAILED(xrGetInstanceProcAddr(ctx->instance, "xrConvertTimeToTimespecTimeKHR",
                                           (PFN_xrVoidFunction*)&g_xrTimeToTimespec))) {
        g_xrTimeToTimespec = NULL;
    }
    XrInstanceProperties ip = { XR_TYPE_INSTANCE_PROPERTIES };
    if (XR_SUCCEEDED(xrGetInstanceProperties(ctx->instance, &ip))) {
        snprintf(ctx->runtimeLabel, sizeof(ctx->runtimeLabel), "%s %u.%u.%u", ip.runtimeName,
                 (unsigned)XR_VERSION_MAJOR(ip.runtimeVersion), (unsigned)XR_VERSION_MINOR(ip.runtimeVersion),
                 (unsigned)XR_VERSION_PATCH(ip.runtimeVersion));
        LOGEV("runtime %s; frame controller %d, refresh rate %d, hands %d, gaze %d", ctx->runtimeLabel,
              ctx->frameInteraction, ctx->refreshRateSupported, ctx->handTracking, ctx->eyeGaze);
    }
    XrSystemGetInfo sgi = { XR_TYPE_SYSTEM_GET_INFO };
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!checkXr(xrGetSystem(ctx->instance, &sgi, &ctx->systemId), "xrGetSystem (no headset?)")) {
        return 0;
    }
    uint32_t nm = 0;
    XrEnvironmentBlendMode modes[8];
    xrEnumerateEnvironmentBlendModes(ctx->instance, ctx->systemId, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 8,
                                     &nm, modes);
    for (uint32_t i = 0; i < nm; i++) {
        if (modes[i] == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND) ctx->alphaBlendSupported = 1;
    }
    LOGEV("passthrough %s", ctx->alphaBlendSupported ? "available (alpha blend)" : "not offered by this runtime");
    ctx->maxLayerCount = XR_MIN_COMPOSITION_LAYERS_SUPPORTED;
    XrSystemEyeGazeInteractionPropertiesEXT gazeProps = { XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT };
    XrSystemHandTrackingPropertiesEXT handProps = { XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT };
    XrSystemUserPresencePropertiesEXT presenceProps = { XR_TYPE_SYSTEM_USER_PRESENCE_PROPERTIES_EXT };
    XrSystemProperties props = { XR_TYPE_SYSTEM_PROPERTIES };
    if (g_presenceOffered) {
        presenceProps.next = props.next;
        props.next = &presenceProps;
    }
    if (ctx->eyeGaze) {
        gazeProps.next = props.next;
        props.next = &gazeProps;
    }
    if (ctx->handTracking) {
        handProps.next = props.next;
        props.next = &handProps;
    }
    if (XR_SUCCEEDED(xrGetSystemProperties(ctx->instance, ctx->systemId, &props))) {
        if (props.graphicsProperties.maxLayerCount > 0
                && (int)props.graphicsProperties.maxLayerCount < ctx->maxLayerCount) {
            ctx->maxLayerCount = (int)props.graphicsProperties.maxLayerCount;
        }
        LOGEV("system %s, %d composition layers used", props.systemName, ctx->maxLayerCount);
        // Native (lane a11y-tab): the flag is read and logged, but the gaze
        // action is kept without it: SteamVR's flag has read 0 on systems that
        // gave gaze, and a gaze pose arriving is the real signal (xrGazeWatch)
        if (ctx->eyeGaze) ctx->gazeSupportFlag = gazeProps.supportsEyeGazeInteraction ? 1 : 0;
        if (ctx->handTracking && !handProps.supportsHandTracking) ctx->handTracking = 0;
        g_presenceSupported = g_presenceOffered && presenceProps.supportsUserPresence;
    }
    // Native (lane a11y-tab): once a session, why eye gaze can or cannot reach the app
    if (!ctx->gazeOffered) {
        LOGEV("eye gaze: the runtime does not offer XR_EXT_eye_gaze_interaction to apps%s",
              ctx->gazeAsked ? " (asked for by the settings)" : "");
    }
    else {
        LOGEV("eye gaze: XR_EXT_eye_gaze_interaction enabled (%s), supportsEyeGazeInteraction %d%s",
              s->gaze ? "gaze = true points with the eyes" : s->pointer_source == POINTER_SOURCE_GAZE
              ? "pointer_source = gaze" : "watched for the Accessibility tab, pointing with it is off",
              ctx->gazeSupportFlag,
              ctx->gazeSupportFlag == 0 ? ": the system says no eye gaze, the gaze action is kept to see" : "");
    }
    if (g_presenceOffered) {
        LOGEV("user presence: XR_EXT_user_presence enabled, the system %s the sensor",
              g_presenceSupported ? "has" : "does not report");
    }
    else {
        LOGI("user presence: XR_EXT_user_presence not offered by this runtime: headset-off handling is off");
    }
    XrViewConfigurationView cv[2] = { { XR_TYPE_VIEW_CONFIGURATION_VIEW }, { XR_TYPE_VIEW_CONFIGURATION_VIEW } };
    uint32_t ncv = 0;
    if (XR_SUCCEEDED(xrEnumerateViewConfigurationViews(ctx->instance, ctx->systemId,
                                                       XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &ncv, cv))
            && ncv > 0) {
        ctx->recommendedEyeWidth = (int)cv[0].recommendedImageRectWidth;
        ctx->recommendedEyeHeight = (int)cv[0].recommendedImageRectHeight;
        ctx->maxEyeWidth = (int)cv[0].maxImageRectWidth;
        ctx->maxEyeHeight = (int)cv[0].maxImageRectHeight;
    }
    return 1;
}

// ---- the host's per frame glue (XrRenderer.dispatchInput and friends) -----------

typedef struct Host {
    XrCtx* ctx;
    const XrAppConfig* cfg;
    Settings live;             // config.ini as the panels should show it now
    float out[IN_SLOTS];
    int heldButtons;
    int heldKbMods;
    int lastX, lastY;
    int pointerSent;           // Native (av-latency): this frame sent the host a mouse move
    float distance, quadWidth, curvature; // the preference's placement
    char statsText[1536]; // Native: was 512, which cut the last lines off once the app, perf and depth lines grew
    int64_t statsNs;
    uint64_t statsFrames, statsVideo;   // the run's frames and pictures then
    char clockText[32];
    time_t clockAt;       // the second clockText was written in (0: not yet)
    // Native (lane wave3-hud): the headset battery (read every 30 s), the stream's figures a second at a time
    // (the HUD, the slow connection badge), the compositor's timing, and the perf CSV
    int64_t batteryNs, netNs;
    char batteryDir[600];
    unsigned batterySaid;   // the low battery notices already shown (mlxr_battery_low)
    MlxrHudCum hudPrev;
    MlxrHudFigures fig;
    uint64_t hudVideo;
    MlxrSlowConn slow;
    MlxrCompositorMetrics comp;
    int metricsStarted;
    FILE* perfFile;
    int64_t perfNs, perfStartNs;
    MlxrHudCum perfPrev;
    uint64_t perfVideo;
    // Native (lane heat-guard, issue #6): the thermal zones read on the 5 s stats line, the
    // guard that acts on them (g_heatGuard, which outlives the run), the last reading (for the
    // perf CSV), and the 3D turned off by the guard rather than by the user, which config.ini
    // does not keep
    HeatSensor heat;
    HeatGuard* heatGuard;
    HeatReading heatNow;
    int heatStopped;
    // Native: the performance stats. The sampler's thread; the frames counted into ctx->frameRing, and how
    // many of them the last CSV row and the last log line had; the last displayed frame's time (0: none to
    // count from); and the stream's summary, with what it was at when it last showed a picture
    SysSampler* sampler;
    uint64_t ringAdded, perfFrames, lineFrames;
    XrTime shownTime;
    SysSummary summary;
    int summaryOn;
    int64_t summaryNs;
    // Native (lane diag-160): the stream's figures of the last whole second for ctx->diag (the load is filled in
    // there), and how many of the frames the last sample had
    DiagSample net;
    uint64_t diagFrames;
    int summaryW, summaryH, summaryRate, summary3d;
    // Native (lane detect-160): the resolution looked at once a second at most, the screen it was for then, and
    // whether that one has been logged
    int64_t fitNs;
    float fitKey[10];
    int fitLogged;
} Host;

static void saveSettings(Host* h, const char* why) {
    Settings* s = h->cfg->settings;
    // native (lane aspect-ratio): the real widths written are at the picture shown now
    // (lane picture-160: with its 3D on, so the switch leaves every width in the file as it was)
    int pw, ph;
    xrPictureBase(h->ctx, &pw, &ph);
    if (pw > 0 && ph > 0) settings_screen_picture_now(s, pw, ph);
    settings_look_keep(s);   // native (lane perapp-160): what changed is the app's own, with its look in force
    int r = settings_save(s, h->cfg->settingsPath);
    if (r != 0) {
        LOGW("config.ini not saved (%s): error %d", why, r);
    }
    else {
        LOGI("config.ini saved (%s)", why);
    }
}

// Native (1.6.0): the session can end between two frames, with no input pass after it to let go of a macro held
// on the PC Keys sheet
static void letHeldKeysGo(Host* h) {
    XrCtx* ctx = h->ctx;
    const XrAppHooks* hk = &h->cfg->hooks;
    if (!xrHostHolding(ctx)) {
        return;
    }
    for (int i = 0; i <= XR_HOST_HOLD_KEYS; i++) {
        h->out[IN_KEY] = -1.0f;
        xrHostFrame(ctx, h->out, nowNs(), 0);
        if (h->out[IN_KEY] >= 0.0f && hk->key) {
            hk->key(hk->user, (int)h->out[IN_KEY], (int)h->out[IN_KEY_MODS]);
        }
    }
    if (h->heldKbMods != 0 && hk->modifiers) {
        hk->modifiers(hk->user, 0);
    }
    h->heldKbMods = 0;
}

// The IN_ slots the input pass filled, to the app, the panels and config.ini
static void dispatchInput(Host* h, XrUiEvents* ev) {
    XrCtx* ctx = h->ctx;
    const XrAppHooks* hk = &h->cfg->hooks;
    float* in = h->out;
    int streaming = atomic_load(&g_streaming);
    // Native (PLAN 4b.6): the zoom actions aim at where the pointer is on the screen
    ctx->zoomHitValid = in[IN_HIT] != 0.0f;
    if (ctx->zoomHitValid) {
        ctx->zoomHitU = in[IN_U];
        ctx->zoomHitV = in[IN_V];
    }
    if (streaming) {
        if (in[IN_HIT] != 0.0f && hk->pointer) {
            int w, hgt;
            xrPictureFull(ctx, &w, &hgt);   // native (lane picture-160): the PC's picture, before the crop
            // Native (PLAN 4.3): on a host-rendered pair, onto the left eye's half
            float pu = in[IN_U], pv = in[IN_V];
            xrDepthPointerUv(ctx, &pu, &pv);
            int x = (int)(pu * (float)w), y = (int)(pv * (float)hgt);
            x = x < 0 ? 0 : (x > w - 1 ? w - 1 : x);
            y = y < 0 ? 0 : (y > hgt - 1 ? hgt - 1 : y);
            if (x != h->lastX || y != h->lastY) {
                hk->pointer(hk->user, x, y, w, hgt);
                h->lastX = x;
                h->lastY = y;
                h->pointerSent = 1;
            }
        }
        int dx = (int)in[IN_MOUSE_DX], dy = (int)in[IN_MOUSE_DY];
        if ((dx != 0 || dy != 0) && hk->mouseMove) {
            h->lastX = h->lastY = -1;
            hk->mouseMove(hk->user, dx, dy);
            h->pointerSent = 1;
        }
    }
    // A release always goes, so nothing sticks on the host
    int buttons = (int)in[IN_BUTTONS];
    int changed = buttons ^ h->heldButtons;
    // Native (lane wave2-bind-wire): VR_BUTTON_LEFT, RIGHT, MIDDLE and the
    // bindings' X1 and X2 (bits 1 << 0..4) -> BUTTON_* 1, 3, 2, 4, 5
    for (int i = 0; i < XR_BIND_MOUSE_BUTTONS; i++) {
        int mask = 1 << i;
        if ((changed & mask) && hk->button && (streaming || !(buttons & mask))) {
            hk->button(hk->user, xrBindHostButton(i), (buttons & mask) != 0);
        }
    }
    h->heldButtons = buttons;
    xrMouseFlush(ctx); // Native (lane laser-mouse): the free pointer's buttons, after its position
    // Native (lane wave2-bind-wire): the wheel comes in 120ths of a notch
    int wheel = (int)in[IN_SCROLL];
    if (wheel != 0 && streaming && hk->scroll) {
        hk->scroll(hk->user, wheel);
    }
    int sideways = (int)in[IN_HSCROLL];
    if (sideways != 0 && streaming && hk->hscroll) {
        hk->hscroll(hk->user, sideways);
    }
    // The bindings' keys: a press only while streaming, a release always
    for (int i = 0; i < ctx->bindKeyCount; i++) {
        const XrBindKey* k = &ctx->bindKeys[i];
        if (hk->bindKey && (streaming || !k->down)) {
            hk->bindKey(hk->user, k->vk, k->mods, k->down);
        }
    }
    ctx->bindKeyCount = 0;
    // Native (1.6.0): what the Japanese layout committed, before a key pressed after it
    if (ctx->kana.outLen > 0) {
        if (!xrKeyboardKanaField(ctx) && streaming && hk->hostAction) {
            hk->hostAction(hk->user, XR_HOSTACT_TYPE, 0, ctx->kana.out);
        }
        kanaTook(&ctx->kana);
    }
    int key = (int)in[IN_KEY];
    if (key >= 0) {
        if (xrHostKeyHeld((int)in[IN_KEY_MODS])) {
            // A text field open or not: the PC has the key down, or it is a macro's
            if (hk->key) hk->key(hk->user, key, (int)in[IN_KEY_MODS]);
        }
        else if (in[IN_REPORT_ZONE] >= 0.0f) {
            xrPanelsReportKey(ctx, key);
        }
        else if (xrHostComposeFeed(ctx, key)) {
            // Native (lane wave4-apollo): "Send text to PC" has the keys
        }
        else if (hk->key) {
            hk->key(hk->user, key, (int)in[IN_KEY_MODS]);
        }
    }
    int mods = ctx->hostCompose.active ? 0 : (int)in[IN_KB_MODS];   // nothing is held on the host while composing
    if (mods != h->heldKbMods) {
        h->heldKbMods = mods;
        if (hk->modifiers) hk->modifiers(hk->user, mods);
    }
    // Native (lane wave4-apollo): a Host sheet press the app acts on (the PC clipboard, a host command)
    if (ctx->hostActKind != XR_HOSTACT_NONE) {
        if (streaming && hk->hostAction) {
            hk->hostAction(hk->user, ctx->hostActKind, ctx->hostActArg, ctx->hostActText);
        }
        else {
            xrPanelsNotice(ctx, "Not streaming");
        }
        ctx->hostActKind = XR_HOSTACT_NONE;
        ctx->hostActText[0] = '\0';
    }
    int lower = xrLowerOfferStep(ctx, h->cfg->settings, atomic_load(&g_lowerOffer), in);
    if (lower >= 0) {
        if (lower > 0) ev->lowerChoice = lower;
        // Native (lane streaming-160): the sheet's buttons were the offer's, not the exit prompt's
    }
    else if ((int)in[IN_EXIT] == EXIT_SLOT_DISCONNECT) {
        ev->disconnectConfirmed = 1;
    }
    else if ((int)in[IN_EXIT] == EXIT_SLOT_FLAT) {
        xr_app_request_switch(XR_APP_SWITCH_FLAT); // native (lane flatvr-140)
    }
    else if (in[IN_EXIT] != 0.0f) {
        ev->exitConfirmed = 1;
    }
    int report = (int)in[IN_REPORT];
    if (report >= 0) {
        xrPanelsReportEvent(ctx, report, h->cfg->reportDir);
    }
    int toast = (int)in[IN_TOAST];
    if (toast >= 0) {
        xrPanelsToast(ctx, toast, (int)in[IN_TOAST_ARG]);
    }
    Settings* s = h->cfg->settings;
    if (in[IN_POSE_DIRTY] != 0.0f) {
        xrPoseToSettings(&in[IN_POSE], xrCurveSetting(ctx), s);
        xrBringBackToSettings(ctx, s); // the bar's Bring here: the placement it goes back to
        saveSettings(h, "screen placement");
    }
    if (xrSplitSave(ctx, s)) {
        saveSettings(h, "split screen placement");   // native (lane screens-160)
    }
    if (xrPassWinSave(ctx, s)) {
        saveSettings(h, "passthrough window placement");   // native (lane pass-160)
    }
    int pick = (int)in[IN_PICKER_PICK];
    if (pick >= 0 && pick < ctx->pickerCells) {
        xrGoToEnvironment(ctx, pick);
        // environment: 1 passthrough, 2 void, 3..5 the rooms (settings.c ENV_NAMES)
        s->environment = xrEnvironmentSetting(pick);
        s->passthrough = pick == ENV_CELL_PASSTHROUGH;
        saveSettings(h, "environment");
    }
    if (in[IN_HINT] != 0.0f) {
        s->hand_hint_seen = 1;
        saveSettings(h, "hand lock hint");
    }
    int setting = (int)in[IN_SETTING];
    if (setting == SETTING_FLATVR_START || setting == SETTING_FLAT_WINDOW) {
        // Native (lane flatvr-140): flatvr.ini, not config.ini
        xrStoreSetting(ctx, s, setting, (int)in[IN_SETTING_VALUE]);
        if (h->cfg->hooks.flatVrPrefs) h->cfg->hooks.flatVrPrefs(h->cfg->hooks.user, s->flatvr_start, s->flatvr_window);
    }
    else if (setting >= 0) {
        if (xrStoreSetting(ctx, s, setting, (int)in[IN_SETTING_VALUE])) {
            saveSettings(h, "panel");
        }
        // Native (1.4.0): Use all CPU cores applies at once
        if (setting == SETTING_CPU_CORES && h->cfg->hooks.cpuCores) h->cfg->hooks.cpuCores(h->cfg->hooks.user, s->cpu_all_cores);
    }
    // The launcher's list took a press
    if (ctx->launcherPressHit >= 0) {
        const UiHits* hits = xrPanelsLauncherHits(ctx);
        if (hits != NULL && ctx->launcherPressHit < hits->count) {
            const UiHit* hit = &hits->hit[ctx->launcherPressHit];
            ev->listKind = hit->kind;
            ev->listA = hit->a;
            ev->listB = hit->b;
        }
        ctx->launcherPressHit = -1;
    }
    ev->focused = ctx->sessionState == XR_SESSION_STATE_FOCUSED;
    // Native (lane layout): Follow, the angular-size lock and the layout kept
    // per PC and app, after everything the input pass changed and before the
    // layers are built
    if (xrLayoutFrame(ctx, s, nowNs())) {
        saveSettings(h, "app layout");
    }
    // Native (lane sbs-ipd): the 3D a tag in the app's name starts, after the layout kept for the app
    xrStream3dFrame(ctx, s);
    // Native (lane wave3-cards): the first-run card and the pad card; the card shows once, so the
    // frame it comes up is written down
    if (xrCardsFrame(ctx, nowNs())) {
        s->first_run_shown = 1;
        saveSettings(h, "first-run card");
    }
    // M6 (native): the 3D switch is remembered, unless the model failing
    // turned it off. Native (lane heat-guard): or the heat guard did; it is the
    // user's switch again once the 3D is back on.
    if (h->heatStopped && ctx->stereoLive) {
        h->heatStopped = 0;
    }
    if (xrDepthStoreSwitch(ctx, s, h->heatStopped)) {
        saveSettings(h, "3d switch");
    }
}

// Native (lane wave3-hud): the metrics counters are switched on once the session runs
static void metricsEnsure(Host* h) {
    if (!h->metricsStarted && h->ctx->sessionRunning && h->ctx->metricsSupported) {
        h->metricsStarted = 1;
        xrMetricsStart(h->ctx);
    }
}

// Native (lane wave3-hud): the headset battery for the clock strip, every 30 s. A machine without
// one (the desktop) shows nothing.
static void updateBattery(Host* h, int64_t now) {
    XrCtx* ctx = h->ctx;
    if (h->batteryNs != 0 && now - h->batteryNs < 30000000000LL) {
        return;
    }
    h->batteryNs = now;
    MlxrBattery b;
    memset(&b, 0, sizeof(b));
    if (h->batteryDir[0] == '\0') {
        mlxr_battery_find(NULL, h->batteryDir, sizeof(h->batteryDir));
    }
    if (h->batteryDir[0] != '\0' && !mlxr_battery_read(h->batteryDir, &b)) {
        h->batteryDir[0] = '\0';   // gone: look again next time
    }
    if (b.present && !ctx->batteryPresent) {
        LOGI("battery: %d%% (%s)", b.percent, b.charging ? "charging" : "not charging");
    }
    ctx->batteryPresent = b.present;
    ctx->batteryPercent = b.percent;
    ctx->batteryCharging = b.charging;
    if (atomic_load(&g_streaming) && mlxr_battery_low(&b, &h->batterySaid)) {
        char text[48];
        snprintf(text, sizeof(text), "Headset battery: %d%%", b.percent);
        xrPanelsNotice(ctx, text);
    }
}

// perf-<stamp>.csv next to vrtiming.log: a row every 5 s while the stats are on and a stream is up
// ---- native: the performance stats (xr_sysload.h) --------------------------------

// A frame this far after the last one is the headset set down or the session stopped, not a late frame
#define SHOWN_GAP_MAX_NS 10000000000LL

static const char* const SOURCE_3D_WORDS[] = { "off", "depth", "sbs", "top-bottom" };

// MLXR_PERF_3D_*: off, or where the 3D on the screen comes from
static int source3d(Host* h) {
    XrCtx* ctx = h->ctx;
    if (ctx->stereoMode == DEPTH_MODE_OFF || !ctx->stereoLive) {
        return MLXR_PERF_3D_OFF;
    }
    if (ctx->stereoMode != DEPTH_MODE_SBS) {
        return MLXR_PERF_3D_DEPTH;
    }
    return ctx->stereoSource == STEREO_SOURCE_TB ? MLXR_PERF_3D_TB : MLXR_PERF_3D_SBS;
}

// Every frame shown: the time since the one before, by the predicted display times, so that a refresh
// with no new frame of ours counts as one
static void statsFrame(Host* h, const XrFrameState* fs) {
    XrCtx* ctx = h->ctx;
    if (!fs->shouldRender) {
        h->shownTime = 0;
        return;
    }
    int64_t gap = h->shownTime != 0 ? fs->predictedDisplayTime - h->shownTime : 0;
    h->shownTime = fs->predictedDisplayTime;
    if (gap <= 0 || gap > SHOWN_GAP_MAX_NS) {
        return;
    }
    float rate = xrGetDisplayRate(ctx);
    float ms = (float)((double)gap / 1e6);
    ctx->frameRing.targetMs = rate > 0.0f ? 1000.0f / rate : (float)((double)fs->predictedDisplayPeriod / 1e6);
    frameRingAdd(&ctx->frameRing, ms);
    h->ringAdded++;
    if (h->summaryOn && ctx->videoShown) {
        sysSummaryFrame(&h->summary, ms, ctx->frameRing.targetMs);
    }
}

// The figures of the frames since *mark (the newest FRAME_RING of them at most)
static void framesSince(Host* h, uint64_t* mark, FrameFigures* out) {
    uint64_t n = h->ringAdded - *mark;
    *mark = h->ringAdded;
    memset(out, 0, sizeof(*out));
    if (n > 0) {
        frameRingFigures(&h->ctx->frameRing, n < FRAME_RING ? (int)n : FRAME_RING, out);
    }
}

// The stream's one summary line
static void summaryEnd(Host* h, int64_t now) {
    if (!h->summaryOn) {
        return;
    }
    h->summaryOn = 0;
    char line[512];
    double secs = h->summaryNs != 0 ? (double)(now - h->summaryNs) / 1e9 : 0.0;
    sysSummaryLine(&h->summary, secs, h->summaryW, h->summaryH, h->summaryRate, SOURCE_3D_WORDS[h->summary3d], line,
                   sizeof(line));
    LOGEV("%s", line);
    // Native (lane diag-160)
    pthread_mutex_lock(&g_diagLock);
    diagSessionAdd(&g_diagSession, &h->summary, secs);
    if (h->summaryW > 0 && h->summaryH > 0) {
        g_diagSession.width = h->summaryW;
        g_diagSession.height = h->summaryH;
    }
    if (!atomic_load(&g_streaming) && diagSessionWrite()) {
        h->ctx->diagHistorySerial++;
    }
    pthread_mutex_unlock(&g_diagLock);
}

// Native (lane diag-160): this VR run is the one that writes the stream's line, or it no longer is
static void diagStart(Host* h) {
    char def[1024];
    const char* config = h->cfg->settingsPath != NULL ? h->cfg->settingsPath : settings_default_path(def, sizeof(def));
    XrCtx* ctx = h->ctx;
    if (!diagHistoryPath(config, ctx->diagHistoryPath, sizeof(ctx->diagHistoryPath))) {
        ctx->diagHistoryPath[0] = '\0';
    }
    diagSampleNone(&h->net);
    ctx->diagKey = xrStreamIdentityKey();
    pthread_mutex_lock(&g_diagLock);
    snprintf(g_diagPath, sizeof(g_diagPath), "%s", ctx->diagHistoryPath);
    g_diagVrUp = 1;
    pthread_mutex_unlock(&g_diagLock);
}

static void diagEnd(void) {
    pthread_mutex_lock(&g_diagLock);
    g_diagVrUp = 0;
    if (!atomic_load(&g_streaming)) {
        diagSessionWrite();
    }
    pthread_mutex_unlock(&g_diagLock);
}

// The stream's second for the last minutes, and its totals for its line in the history
static void diagNet(Host* h, const MlxrHudCum* prev, const MlxrHudCum* cum, double secs) {
    DiagSample* n = &h->net;
    diagSampleNone(n);
    if (!cum->valid) {
        return;
    }
    pthread_mutex_lock(&g_diagLock);
    DiagSession* s = &g_diagSession;
    if (s->key != 0) {
        diagSessionCount(s, cum->frames, cum->lost);
        s->rate = cum->setFps;
        s->codec = cum->codec;
        s->tenBit = cum->tenBit;
        s->hdr = s->hdr || cum->hdr;
    }
    pthread_mutex_unlock(&g_diagLock);
    n->askedFps = cum->setFps > 0 ? (float)cum->setFps : SYS_NONE;
    if (cum->rttMs > 0) {
        n->rttMs = (float)cum->rttMs;
        n->jitterMs = (float)cum->rttVarMs;
    }
    // Only between two readings of one connection: its first is of part of a second
    if (prev->valid && cum->frames >= prev->frames && cum->lost >= prev->lost && secs > 0.0) {
        uint64_t frames = cum->frames - prev->frames, lost = cum->lost - prev->lost;
        if (prev->frames > 0) n->recvFps = (float)((double)frames / secs);   // the first picture's second is a part of one
        if (frames + lost > 0) n->load.lossPct = (float)(100.0 * (double)lost / (double)(frames + lost));
        if (!h->fig.decodeUnknown) n->decodeMs = (float)h->fig.decodeMs;
    }
}

// Every pass of the frame loop: the stream's start and end, and the sampler's newest sample copied
static void statsTick(Host* h, int64_t now) {
    XrCtx* ctx = h->ctx;
    int streaming = atomic_load(&g_streaming);
    if (streaming && !h->summaryOn) {
        sysSummaryReset(&h->summary);
        h->summaryOn = 1;
        h->summaryNs = 0;
        xrPictureSent(ctx, &h->summaryW, &h->summaryH);
        h->summaryRate = h->cfg->fps;
        h->summary3d = MLXR_PERF_3D_OFF;
        // Native (lane diag-160): the PC and app, also with the history off, when there is nothing to write
        ctx->diagKey = xrStreamIdentityKey();
        pthread_mutex_lock(&g_diagLock);
        if (g_diagSession.startS == 0) {
            g_diagSession.startS = (int64_t)time(NULL);
            g_diagSession.key = h->cfg->settings->session_history ? ctx->diagKey : 0;
        }
        pthread_mutex_unlock(&g_diagLock);
    }
    else if (!streaming) {
        summaryEnd(h, now);
    }
    // the stream's own time starts with its first picture
    if (h->summaryOn && ctx->videoShown) {
        if (h->summaryNs == 0) {
            h->summaryNs = now;
        }
        xrPictureSent(ctx, &h->summaryW, &h->summaryH);
        h->summary3d = source3d(h);
    }
    SysSample s;
    if (!sysSamplerTake(h->sampler, &s)) {
        return;
    }
    s.displayHz = xrGetDisplayRate(ctx);
    if (streaming && h->hudPrev.valid) {
        s.fps = (float)h->fig.fps;
        if (h->fig.valid) {
            s.latencyMs = (float)h->fig.latencyMs;
            s.mbps = (float)h->fig.mbps;
            s.lossPct = (float)h->fig.lossPct;
        }
    }
    ctx->sysNow = s;
    sysHistoryAdd(&ctx->sysHistory, &s);
    // Native (lane diag-160): the same second for looking back
    DiagSample d = h->net;
    float loss = d.load.lossPct;
    d.load = s;
    d.load.lossPct = loss;
    FrameFigures ff;
    framesSince(h, &h->diagFrames, &ff);
    if (ff.frames > 0) {
        d.frames = ff.frames;
        d.missed = ff.missed;
        d.frameMs = ff.avgMs;
        d.worstMs = ff.maxMs;
        d.low1Fps = ff.low1Fps;
        d.targetMs = ctx->frameRing.targetMs;
    }
    const HeatReading* heat = &h->heatNow;
    if (heat->valid && (heat->haveCpuSlow || heat->haveGpuSlow)) {
        d.slowed = (heat->haveCpuSlow && heat->cpuSlow > 0 ? DIAG_SLOWED_CPU : 0)
                | (heat->haveGpuSlow && heat->gpuSlow > 0 ? DIAG_SLOWED_GPU : 0);
    }
    diagRingAdd(&ctx->diag, &d);
    if (h->summaryOn && ctx->videoShown) {
        sysSummaryAdd(&h->summary, &s);
    }
}

static void perfClose(Host* h) {
    if (h->perfFile != NULL) {
        fclose(h->perfFile);
        h->perfFile = NULL;
    }
}

static void perfRow(Host* h, int64_t now, uint64_t videoFrames) {
    XrCtx* ctx = h->ctx;
    MlxrHudCum cum;
    memset(&cum, 0, sizeof(cum));
    // Native: with [debug] perf_log, all through a stream, stats on or not
    if ((!ctx->overlayVisible && !h->cfg->settings->perf_log) || !atomic_load(&g_streaming)
            || h->cfg->hooks.hud == NULL) {
        perfClose(h);
        h->perfNs = 0;
        return;
    }
    if (h->perfNs != 0 && now - h->perfNs < 5000000000LL) {
        return;
    }
    // A local file (--file) has no network figures: with perf_log its rows hold the rest
    int have = h->cfg->hooks.hud(h->cfg->hooks.user, &cum);
    if (!have && !h->cfg->settings->perf_log) {
        perfClose(h);
        h->perfNs = 0;
        return;
    }
    if (h->perfNs == 0) {
        h->perfNs = now;
        h->perfPrev = cum;
        h->perfVideo = videoFrames;
        h->perfStartNs = now;
        h->perfFrames = h->ringAdded;
        return;
    }
    double secs = (double)(now - h->perfNs) / 1e9;
    MlxrHudFigures fig;
    if (!mlxr_hud_window(&h->perfPrev, &cum, secs, (double)(videoFrames - h->perfVideo) / secs, &fig)) {
        memset(&fig, 0, sizeof(fig));
        fig.fps = (double)(videoFrames - h->perfVideo) / secs;
    }
    h->perfPrev = cum;
    h->perfNs = now;
    h->perfVideo = videoFrames;
    if (h->perfFile == NULL) {
        const char* dir = getenv("MLXR_LOG_DIR");
        const char* home = getenv("HOME");
        char base[400], path[480];
        if (dir != NULL && dir[0] != '\0') {
            snprintf(base, sizeof(base), "%s", dir);
        }
        else {
            snprintf(base, sizeof(base), "%s/Games/MoonlightXRNative", home != NULL ? home : ".");
        }
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        if (!mlxr_perf_path(base, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
                            path, sizeof(path))) {
            return;
        }
        h->perfFile = fopen(path, "w");
        if (h->perfFile == NULL) {
            LOGW("perf csv: %s cannot be written", path);
            return;
        }
        char head[MLXR_PERF_LINE];
        size_t hn = mlxr_perf_header(head, sizeof(head));
        if (hn > 0) fwrite(head, 1, hn, h->perfFile);
        h->perfStartNs = now - (int64_t)(secs * 1e9);
        LOGEV("perf csv: a row every 5 s into %s", path);
    }
    const Settings* s = h->cfg->settings;
    MlxrPerfRow r;
    memset(&r, 0, sizeof(r));
    r.tSec = (double)(now - h->perfStartNs) / 1e9;
    xrPictureSent(ctx, &r.width, &r.height);
    r.streamFps = h->cfg->fps;
    // Native (lane wave4b-abr): the bitrate the stream started with (a path's own setting may have replaced the launcher's)
    r.bitrateKbps = fig.setKbps > 0 ? fig.setKbps
                    : settings_bitrate_kbps(s) > 0 ? settings_bitrate_kbps(s)
                                                   : settings_default_bitrate_kbps(r.width, r.height, r.streamFps);
    r.codec = s->codec;
    if (have) { // native (lane streaming-160): what was negotiated
        r.streamCodec = cum.codec;
        r.tenBit = cum.tenBit;
        r.hdr = cum.hdr;
    }
    r.displayHz = xrGetDisplayRate(ctx);
    r.stereo = ctx->stereoMode != DEPTH_MODE_OFF && ctx->stereoLive;
    r.environment = s->environment;
    r.sharpen = ctx->sharpenMode;
    r.supersample = ctx->supersampleMode;
    r.slow = ctx->slowConn;
    r.fig = fig;
    r.haveCpuC = h->heatNow.valid && h->heatNow.haveCpu;
    r.haveGpuC = h->heatNow.valid && h->heatNow.haveGpu;
    r.cpuC = h->heatNow.cpuC;
    r.gpuC = h->heatNow.gpuC;
    r.haveCpuSlow = h->heatNow.haveCpuSlow;
    r.haveGpuSlow = h->heatNow.haveGpuSlow;
    r.haveGpuMhz = h->heatNow.haveGpuMhz;
    r.cpuSlow = h->heatNow.cpuSlow;
    r.gpuSlow = h->heatNow.gpuSlow;
    r.gpuMhz = h->heatNow.gpuMhz;
    r.haveLoad = ctx->sysNow.atNs != 0;
    r.load = ctx->sysNow;
    framesSince(h, &h->perfFrames, &r.frames);
    r.haveView = 1;
    r.curve = ctx->split.live ? (int)lroundf(xrSplitMostCurved(ctx) * 100.0f) : xrPictureCurved(ctx) ? s->screen_curve : 0;
    int glowOn = 0;
    float glowLevel = 0.0f;
    ambiEffective(ctx, &glowOn, &glowLevel);
    r.glow = glowOn != 0;
    r.source3d = source3d(h);
    metricsEnsure(h);
    xrMetricsSample(ctx, &r.comp);
    char row[MLXR_PERF_LINE];
    size_t n = mlxr_perf_row(&r, row, sizeof(row));
    if (n > 0) {
        fwrite(row, 1, n, h->perfFile);
        fflush(h->perfFile);
    }
}

// The heat guard of the process: a switch to the flat window and back is the same headset, as hot
// as it was, so its depth cap, its warning state and its count of stops carry over to the next VR
// run instead of starting again at full rate (heatStart sets it up once).
static HeatGuard g_heatGuard;
static int g_heatGuardSet;

// Native (lane heat-guard, issue #6): the CPU and GPU zones found at each VR run's start. A machine
// without them (the desktop) reads nothing and the guard never acts. heatSensorClose at the end.
static void heatStart(Host* h) {
    HeatLimits lim;
    heatLimitsFromEnv(&lim);
    if (!g_heatGuardSet) {
        heatGuardStart(&g_heatGuard, &lim);
        g_heatGuardSet = 1;
    }
    else if (g_heatGuard.depthCap > 0 || g_heatGuard.warned || g_heatGuard.stops > 0) {
        LOGEV("heat: guard kept from the last VR run: depth cap %d maps/s, warned %d, %d 3D stop%s",
              g_heatGuard.depthCap, g_heatGuard.warned, g_heatGuard.stops, g_heatGuard.stops == 1 ? "" : "s");
    }
    h->heatGuard = &g_heatGuard;
    h->ctx->heatDepthCap = g_heatGuard.depthCap;
    memset(&h->heatNow, 0, sizeof(h->heatNow));
    int zones = heatSensorOpen(&h->heat, NULL);
    // Native (1.3.4): read with the zones, shown and logged only
    LOGEV("heat: %d CPU and %d GPU cooling devices, GPU clock %s", h->heat.cpuCools, h->heat.gpuCools,
          h->heat.freqCount > 0 ? "found" : "not found");
    if (zones == 0) {
        LOGEV("heat: no CPU or GPU thermal zones under %s, the heat guard is idle", h->heat.root);
        return;
    }
    LOGEV("heat: %d CPU and %d GPU thermal zones under %s; warn at %d C, ease the depth model at %d C (back "
          "under %d C), 3D off at %d C%s",
          h->heat.cpuZones, h->heat.gpuZones, h->heat.root, lim.warnC, lim.easeC, lim.easeC - lim.restoreGapC,
          lim.stopC, lim.act ? "" : " (MLXR_HEAT_GUARD=0: read and logged only)");
}

// Native (lane heat-guard): one reading on the 5 s stats line, and what the guard makes of it.
// The text goes on the stats line. Frame loop, after xrEndFrame: a small read a zone.
static void heatTick(Host* h, int64_t now, char* text, size_t cap) {
    XrCtx* ctx = h->ctx;
    HeatReading r;
    heatSensorRead(&h->heat, &r);
    h->heatNow = r;
    heatText(&r, text, cap);
    // The PC's own pair has no model to stop, and with the 3D off it is both halves side by side: only warned about
    int stereoOn = ctx->stereoMode == DEPTH_MODE_MODEL && ctx->stereoLive;
    int modelLive = ctx->stereoMode == DEPTH_MODE_MODEL && ctx->stereoLive
            && !atomic_load_explicit(&ctx->depthGaveUp, memory_order_relaxed);
    HeatGuard* g = h->heatGuard;
    int capWas = g->depthCap;
    int rateWas = heatDepthRate(ctx->depthGov.target, capWas);
    int acts = heatGuardStep(g, now, &r, stereoOn, modelLive, rateWas);
    ctx->heatDepthCap = g->depthCap;
    if (acts == 0) {
        return;
    }
    float hot = heatHottest(&r);
    if (acts & HEAT_ACT_WARN) {
        LOGEV("heat: %s, at the warn level (%d C) with the depth model's 3D %s, toast said", text, g->lim.warnC,
              stereoOn ? "on" : "off");
        xrPanelsNoticeLong(ctx, HEAT_TEXT_WARN, stereoOn ? HEAT_TEXT_WARN_3D_MORE : HEAT_TEXT_WARN_FLAT_MORE, HEAT_NOTICE_NS);
    }
    if (acts & HEAT_ACT_EASE) {
        LOGEV("heat: %s, at the ease level (%d C), depth model %d to %d maps/s (setting %d kept), %lld s before "
              "another step", text, g->lim.easeC, rateWas, heatDepthRate(ctx->depthGov.target, g->depthCap),
              ctx->depthGov.cap, (long long)(g->lim.holdNs / 1000000000LL));
    }
    if (acts & HEAT_ACT_RESTORE) {
        if (g->depthCap > 0) {
            LOGEV("heat: %s, under %d C, depth model cap %d to %d maps/s", text, g->lim.easeC - g->lim.restoreGapC,
                  capWas, g->depthCap);
        }
        else {
            LOGEV("heat: %s, under %d C, depth model cap %d lifted, back to %d maps/s", text,
                  g->lim.easeC - g->lim.restoreGapC, capWas, ctx->depthGov.target);
        }
    }
    if (acts & HEAT_ACT_STOP) {
        LOGEV("heat: %s (%.1f C), at the stop level (%d C), turning the 3D off (not saved as the switch's "
              "setting), %d time%s since the app started", text, (double)hot, g->lim.stopC, g->stops, g->stops == 1 ? "" : "s");
        h->heatStopped = 1;
        setStereoLive(ctx, 0, "the heat guard");
        xrPanelsNoticeLong(ctx, HEAT_TEXT_STOP, NULL, HEAT_NOTICE_NS);
    }
}

// Native (lane detect-160): how the stream's resolution goes with the screen (xr_fitres.h): each second while the Full
// stats or the Graphs are up, and once for the log when the screen has kept its size for a second
static void fitFrame(Host* h, int64_t now) {
    XrCtx* ctx = h->ctx;
    if (now - h->fitNs < 1000000000LL) {
        return;
    }
    h->fitNs = now;
    if (!atomic_load(&g_streaming) || !ctx->videoShown || ctx->launcher != LAUNCHER_NONE || ctx->recommendedEyeWidth <= 0) {
        memset(&ctx->fit, 0, sizeof(ctx->fit));
        memset(h->fitKey, 0, sizeof(h->fitKey));
        return;
    }
    const float key[10] = { ctx->screenWidth, (float)ctx->videoWidth, (float)ctx->videoHeight, (float)ctx->frameWidth,
                            (float)ctx->frameHeight, (float)ctx->zoomPct, (float)ctx->split.live, (float)ctx->drawnEyes,
                            xrPictureCurved(ctx) ? ctx->screenRadius : 0.0f, (float)roomEffective(ctx) };
    int settled = memcmp(key, h->fitKey, sizeof(key)) == 0 && ctx->grabMode == GRAB_NONE && ctx->cogDragSlider < 0;
    memcpy(h->fitKey, key, sizeof(key));
    if (!settled) {
        h->fitLogged = 0;
    }
    int seen = ctx->overlayVisible && (ctx->statsStyle == STATS_STYLE_FULL || ctx->statsStyle == STATS_STYLE_GRAPHS);
    int log = settled && !h->fitLogged;
    if (!seen && !log) {
        return;
    }
    XrPosef pose;
    float w, high;
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO };
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = ctx->predictedDisplayTime;
    xrPictureView(ctx, &pose, &w, &high, &li.space);
    XrViewState vs = { XR_TYPE_VIEW_STATE };
    XrView views[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
    uint32_t n = 0;
    const XrViewStateFlags both = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    if (XR_FAILED(xrLocateViews(ctx->session, &li, &vs, 2, &n, views)) || n < 2 || (vs.viewStateFlags & both) != both) {
        return;
    }
    xrFitLook(ctx, h->cfg->settings, &views[0]);
    if (log && ctx->fit.ratio > 0.0f) {
        h->fitLogged = 1;
        char line[160];
        xrFitText(ctx, 0, line, sizeof(line));
        LOGEV("resolution: a %dx%d stream has %.2f pixels a side for each the headset shows on a screen %.2f m wide%s%s",
              ctx->frameWidth, ctx->frameHeight, (double)ctx->fit.ratio, (double)w, line[0] ? ". " : "", line);
    }
}

static void updateTexts(Host* h, int64_t now, uint64_t frames, uint64_t videoFrames) {
    XrCtx* ctx = h->ctx;
    time_t t = time(NULL);
    if (t != h->clockAt) {   // once a second, not every frame
        struct tm tm;
        localtime_r(&t, &tm);
        snprintf(h->clockText, sizeof(h->clockText), "%02d:%02d", tm.tm_hour, tm.tm_min);
        h->clockAt = t;
    }
    updateBattery(h, now);
    // The stream's figures a second at a time: the HUD, and the slow connection badge, which is up
    // whether or not the stats are
    if (h->netNs == 0 || now - h->netNs >= 1000000000LL) {
        double netSecs = h->netNs > 0 ? (double)(now - h->netNs) / 1e9 : 1.0;
        MlxrHudCum cum;
        memset(&cum, 0, sizeof(cum));
        int have = atomic_load(&g_streaming) && h->cfg->hooks.hud && h->cfg->hooks.hud(h->cfg->hooks.user, &cum);
        if (have) {
            mlxr_hud_window(&h->hudPrev, &cum, netSecs, (double)(videoFrames - h->hudVideo) / netSecs, &h->fig);
            diagNet(h, &h->hudPrev, &cum, netSecs);   // native (lane diag-160)
            h->hudPrev = cum;
            // Native (lane sentry-reports, 1.4.0): the last minute of these, for Report a Problem's summary
            static const char* const CODEC[] = { "Automatic", "AV1", "HEVC", "H.264" };
            int c = h->cfg->settings->codec;
            xrReportPerfWindow(h->fig.fps, xrGetDisplayRate(ctx), h->fig.lossPct, h->fig.decodeMs, h->fig.latencyMs, h->fig.mbps,
                               CODEC[c >= 0 && c < 4 ? c : 0]);
        }
        else {
            memset(&h->fig, 0, sizeof(h->fig));
            h->hudPrev.valid = 0;
            diagSampleNone(&h->net);   // native (lane diag-160)
        }
        h->hudVideo = videoFrames;
        h->netNs = now;
        int was = ctx->slowConn;
        ctx->slowConn = mlxr_slow_update(&h->slow, now / 1000000LL, have ? &h->fig : NULL);
        if (ctx->slowConn != was) {
            LOGEV("slow connection badge %s (loss %.1f%%, rtt %.0f ms, status %s)", ctx->slowConn ? "up" : "down",
                  h->fig.lossPct, h->fig.rttMs, h->fig.poor ? "poor" : "okay");
        }
    }
    perfRow(h, now, videoFrames);
    fitFrame(h, now);
    if (!ctx->overlayVisible || now - h->statsNs < 1000000000LL) {
        return;
    }
    double secs = h->statsNs > 0 ? (now - h->statsNs) / 1e9 : 1.0;
    h->statsNs = now;
    metricsEnsure(h);
    xrMetricsSample(ctx, &h->comp);
    // Native (lane wave3-hud): the HUD and Lite styles, while a stream gives figures
    // (lane stats-view: the graphs are drawn from the sampler's figures, not from lines)
    ctx->statsVideo = h->hudPrev; // native (lane streaming-160): the Graphs style's Video figure
    if (ctx->statsStyle == STATS_STYLE_GRAPHS || (ctx->statsStyle != STATS_STYLE_FULL && h->fig.valid)) {
        if (ctx->statsStyle == STATS_STYLE_GRAPHS) {
            h->statsText[0] = '\0';
        }
        else if (ctx->statsStyle == STATS_STYLE_LITE) {
            mlxr_hud_lite(&h->fig, ctx->slowConn, h->statsText, sizeof(h->statsText));
        }
        else {
            mlxr_hud_panel(&h->fig, ctx->slowConn, &h->comp, xrGetDisplayRate(ctx), h->statsText,
                           sizeof(h->statsText));
            // Native (1.3.3 final): the headset's temperatures last
            char heat[HEAT_TEXT_CAP];
            heatStatsLine(&h->heatNow, heat, sizeof(heat));
            size_t used = strlen(h->statsText);
            if (heat[0] && used + 2 < sizeof(h->statsText)) {
                snprintf(h->statsText + used, sizeof(h->statsText) - used, "\n%s", heat);
            }
        }
        h->statsFrames = frames;
        h->statsVideo = videoFrames;
        return;
    }
    char app[768] = "";
    if (h->cfg->hooks.stats) h->cfg->hooks.stats(h->cfg->hooks.user, app, sizeof(app));
    // Native (1.3.3 final): the headset's temperatures under the display's line
    char heat[HEAT_TEXT_CAP];
    heatStatsLine(&h->heatNow, heat, sizeof(heat));
    // Native (lane streaming-160): the codec, 10-bit and HDR, while a stream says
    char video[32] = "";
    if (h->hudPrev.valid) mlxr_stats_video_words(&h->hudPrev, ", ", video, sizeof(video));
    int picW, picH;
    xrPictureSent(ctx, &picW, &picH);   // the PC's picture, before the crop
    int n = snprintf(h->statsText, sizeof(h->statsText), "Display %.0f Hz, %.0f fps\n%s%sVideo %dx%d, %.0f fps%s%s\n",
                     xrGetDisplayRate(ctx), (frames - h->statsFrames) / secs, heat, heat[0] ? "\n" : "",
                     picW, picH, (videoFrames - h->statsVideo) / secs, video[0] ? ", " : "", video);
    h->statsFrames = frames;
    h->statsVideo = videoFrames;
    // Native (lane detect-160): under the video's line, only when another resolution would do better
    char fit[160];
    xrFitText(ctx, 0, fit, sizeof(fit));
    if (fit[0]) n += snprintf(h->statsText + n, sizeof(h->statsText) - (size_t)n, "%s\n", fit);
    // The app's line, one clause a line
    for (const char* p = app; *p && n < (int)sizeof(h->statsText) - 2; p++) {
        if (p[0] == ';' && p[1] == ' ') {
            h->statsText[n++] = '\n';
            p++;
        }
        else {
            h->statsText[n++] = *p;
        }
    }
    h->statsText[n] = '\0';
    // M6: the depth model's lines (upstream's overlay: rate and target,
    // inference, age, skips)
    char depth[320];
    xrDepthOverlay(ctx, depth, sizeof(depth));
    if (depth[0] && n < (int)sizeof(h->statsText) - 2) {
        n += snprintf(h->statsText + n, sizeof(h->statsText) - (size_t)n, "\n%s", depth);
    }
    // Native (lane wave3-hud): what the compositor reports (XR_META_performance_metrics)
    char comp[96];
    mlxr_compositor_line(&h->comp, comp, sizeof(comp));
    if (comp[0] && n < (int)sizeof(h->statsText) - 2) {
        snprintf(h->statsText + n, sizeof(h->statsText) - (size_t)n, "\n%s", comp);
    }
}

// After the last frame: the buttons and the bindings' keys the PC has down go up. A session that ends while the stream
// goes on (Switch to Flat) can go in one poll of the events, with no frame unfocused that lets them go.
static void inputLetGo(Host* h) {
    XrCtx* ctx = h->ctx;
    const XrAppHooks* hk = &h->cfg->hooks;
    for (int i = 0; i < XR_BIND_MOUSE_BUTTONS; i++) {
        if ((h->heldButtons & (1 << i)) && hk->button) hk->button(hk->user, xrBindHostButton(i), 0);
    }
    h->heldButtons = 0;
    xrBindLetGoAll(ctx);
    for (int i = 0; i < ctx->bindKeyCount; i++) {
        const XrBindKey* k = &ctx->bindKeys[i];
        if (!k->down && hk->bindKey) hk->bindKey(hk->user, k->vk, k->mods, 0);
    }
    ctx->bindKeyCount = 0;
}

// ---- the click (upstream XrClickSound) -------------------------------------------
// Started off the frame loop the first time the setting is on (it talks to
// PulseAudio as it opens); audio/click.c plays it without blocking.

static atomic_int g_clickState; // 0 not started, 1 starting, 2 ready, 3 failed
static pthread_t g_clickThread;

static void* clickOpen(void* arg) {
    (void)arg;
    char err[160] = "";
    if (mlxr_click_init(NULL, err, sizeof(err)) == 0) {
        atomic_store(&g_clickState, 2);
        MLOG_I("click sound ready");
    }
    else {
        atomic_store(&g_clickState, 3);
        MLOG_W("click sound unavailable: %s", err);
    }
    return NULL;
}

static void clickPlay(void) {
    if (atomic_load(&g_clickState) == 2) {
        mlxr_click_play(MLXR_CLICK_PRESS);
    }
}

// Native (owner's request): the helper's counters for the keyboard's click line
static int clickCounters(long* out) {
    if (atomic_load(&g_clickState) != 2) {
        return 0;
    }
    MlxrClickStats s;
    mlxr_click_stats(&s);
    out[0] = s.asked;
    out[1] = s.capped;
    out[2] = s.played;
    out[3] = s.silenced;
    out[4] = s.cutFrames;
    return 1;
}

static void clickStart(void) {
    int expected = 0;
    if (!atomic_compare_exchange_strong(&g_clickState, &expected, 1)) {
        return;
    }
    xrClickPlayer = clickPlay;
    xrClickCounters = clickCounters;
    if (pthread_create(&g_clickThread, NULL, clickOpen, NULL) != 0) {
        atomic_store(&g_clickState, 3);
    }
}

static void clickStop(void) {
    int state = atomic_load(&g_clickState);
    if (state == 0) {
        return;
    }
    pthread_join(g_clickThread, NULL);
    if (atomic_load(&g_clickState) == 2) {
        mlxr_click_shutdown();
    }
    atomic_store(&g_clickState, 0);
    xrClickPlayer = NULL;
    xrClickCounters = NULL;
}

// ---- run -------------------------------------------------------------------------

static void onSignal(int sig) {
    (void)sig;
    atomic_store(&g_quit, 1);
}

// ---- native (lane flatvr-140): the device of the run between presenters ------------------------------

// A stop of the stream asked while no presenter runs (between two, or before the first): its frames and imports
// let go here, so the decoder can close. Main thread, no presenter running.
static void coreServiceRelease(void) {
    pthread_mutex_lock(&g_reqLock);
    int release = g_releaseAsked;
    g_releaseAsked = 0;
    unsigned serial = g_releaseSerial;
    pthread_mutex_unlock(&g_reqLock);
    if (!release) return;
    if (g_core.made) {
        vkDeviceWaitIdle(g_core.vk.device);
        hwDestroy(&g_core.vk, &g_core.vd);
        g_core.vd.swValid = 0;
    }
    LOGEV("video released (stream stopped) between presenters");
    pthread_mutex_lock(&g_reqLock);
    g_releaseDone = serial;
    pthread_cond_broadcast(&g_reqDone);
    pthread_mutex_unlock(&g_reqLock);
}

void xr_core_service(void) {
    coreServiceRelease();
    flatwin_pump_idle(); // native (lane flatvr-140): the gamepads' events between the presenters too
}

void xr_core_shutdown(void) {
    if (g_core.made) {
        vkDeviceWaitIdle(g_core.vk.device);
        hwDestroy(&g_core.vk, &g_core.vd);
    }
    flatwin_destroy(g_core.made ? &g_core.vk : NULL); // native (lane flatvr-140): faded out first, then gone
    pthread_mutex_lock(&g_reqLock);
    g_running = 0;
    g_releaseAsked = 0;
    g_releaseDone = g_releaseSerial;
    pthread_cond_broadcast(&g_reqDone);
    pthread_mutex_unlock(&g_reqLock);
    if (!g_core.made) return;
    freeSwPlanes(&g_core.vk, &g_core.vd);
    if (g_core.passes) mlxr_passes_destroy(g_core.passes);
    if (g_core.vd.timeline) vkDestroySemaphore(g_core.vk.device, g_core.vd.timeline, NULL);
    LOGEV("flatvr: device of the run destroyed (importers made %llu, reset %llu)",
          (unsigned long long)g_core.importsMade, (unsigned long long)g_core.importsDropped);
    xr_vk_destroy(&g_core.vk);
    memset(&g_core, 0, sizeof(g_core));
}

// Native (1.4.0, lane fullkb): the flat window's keys and text while VR runs (flatwin_pump_idle on the frame loop's
// thread): to the PC through the flat hooks, as in Flat (their gates apply); not while our own text field (the report
// note, Send to PC) has the keyboard, whose keys are the headset keyboard's
static XrCtx* g_vrInputCtx;
static const XrAppConfig* g_vrInputCfg;
static void vrWindowInput(void* user, const FlatWinInput* in) {
    (void)user;
    XrCtx* ctx = g_vrInputCtx;
    const XrAppConfig* cfg = g_vrInputCfg;
    if (!ctx || !cfg) return;
    if (in->vk && !in->down) {   // a release always goes: nothing stays held on the PC
        if (cfg->hooks.flatKey) cfg->hooks.flatKey(cfg->hooks.user, in->vk, 0, in->mods);
        return;
    }
    if (ctx->hostCompose.active || ctx->reportOpen) {
        LOGEV("flat keys: a %s in VR not sent (a text field of the headset's has the keyboard)", in->vk ? "key" : "text");
        return;
    }
    if (in->vk && cfg->hooks.flatKey) cfg->hooks.flatKey(cfg->hooks.user, in->vk, 1, in->mods);
    else if (!in->vk && cfg->hooks.flatText) cfg->hooks.flatText(cfg->hooks.user, in->text);
}

int xr_app_run(const XrAppConfig* cfg) {
    int rc = 1;
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    // Native (lane flatvr-140): a later run (after the flat window) keeps a quit asked meanwhile and the stream's state
    if (g_runs++ == 0) {
        atomic_store(&g_quit, 0);
        atomic_store(&g_streaming, cfg->startStreaming);
    }
    if (atomic_load(&g_switchTo) == XR_APP_SWITCH_VR) atomic_store(&g_switchTo, 0); // this is that switch
    g_vrRuns++;

    XrCtx* ctx = calloc(1, sizeof(XrCtx));
    Host host;
    memset(&host, 0, sizeof(host));
    host.ctx = ctx;
    host.cfg = cfg;
    host.lastX = host.lastY = -1;
    mlxr_slow_init(&host.slow);
    xrDefaultPlacement(&host.distance, &host.quadWidth, &host.curvature);
    xrCtxDefaults(ctx, cfg->videoWidth, cfg->videoHeight, cfg->fps);
    ctx->padStart.over = g_padStartOver;
    sysSampleNone(&ctx->sysNow);
    heatStart(&host);

    XrVk vk;
    memset(&vk, 0, sizeof(vk));
    Video vd;
    memset(&vd, 0, sizeof(vd));
    // Native (lane flatvr-140): the device and the picture's source from the run before, when there was one
    int coreReused = g_core.made;
    if (coreReused) {
        vk = g_core.vk;
        vd = g_core.vd;
        ctx->vk = &vk;
    }
    // Native (lane frames-in-flight): a command buffer and fence for each frame that may be on the
    // GPU at once; fr is this frame's
    Frame slots[XR_FRAMES_MAX];
    memset(slots, 0, sizeof(slots));
    int fif = framesInFlightWanted();
    int slot = 0;
    Frame* fr = &slots[0];
    ctx->framesInFlight = fif;
    ctx->frameSlot = 0;
    XrCurve curve;
    memset(&curve, 0, sizeof(curve));
    curve.mode = 1;
    XrSuper ss;
    memset(&ss, 0, sizeof(ss));
    // Native (lane fif-sync): the backdrop's own command buffers come from the first slot's pool
    memset(g_backdropCmd, 0, sizeof(g_backdropCmd));
    memset(g_backdropSerial, 0, sizeof(g_backdropSerial));
    g_backdropPool = VK_NULL_HANDLE;
    g_timelineValue = &vd.value;
    // Native (lane flatvr-140): the run's passes from the start, so a failure before they are taken below (a
    // session that does not start) hands them back to the core instead of NULL
    MlxrPasses* passes = coreReused ? g_core.passes : NULL;

    if (!initInstance(ctx, cfg->settings)) {
        if (ctx->instance) xrDestroyInstance(ctx->instance);
        heatSensorClose(&host.heat);
        free(ctx);
        return 1;
    }
    uint32_t nImpExt = 0;
    const char* const* impExt = mlxr_vkimp_device_extensions(&nImpExt);
    if (coreReused) {
        // Native (lane flatvr-140): a new XrInstance per VR session (SteamVR routes the controllers only in an
        // instance's first session), the device of the run
        if (xr_vk_attach(ctx->instance, ctx->systemId, &vk)) goto fail;
    }
    else if (g_flatCapable) {
        xr_vk_want_window(1);
        if (xr_vk_create(ctx->instance, ctx->systemId, impExt, nImpExt, &vk)) {
            // Never worse than 1.3.4: the device as before, and no flat window this run
            LOGW("vulkan: no device with the window extensions; again without them (no switch to the flat window)");
            xr_vk_want_window(0);
            g_flatCapable = 0;
            if (xr_vk_create(ctx->instance, ctx->systemId, impExt, nImpExt, &vk)) goto fail;
        }
        else if (!vk.deviceSwapchain) {
            LOGW("vulkan: the device has no swapchain extension; no switch to the flat window this run");
            g_flatCapable = 0;
        }
        if (g_flatCapable) {
            g_core.made = 1; // kept from here on, whatever this run's end
            g_core.vk = vk;
        }
    }
    else if (xr_vk_create(ctx->instance, ctx->systemId, impExt, nImpExt, &vk)) goto fail;
    ctx->vk = &vk;

    XrGraphicsBindingVulkan2KHR gb = { XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR };
    gb.instance = vk.instance;
    gb.physicalDevice = vk.phys;
    gb.device = vk.device;
    gb.queueFamilyIndex = vk.queueFamily;
    XrSessionCreateInfo sci = { XR_TYPE_SESSION_CREATE_INFO };
    sci.next = &gb;
    sci.systemId = ctx->systemId;
    {
        // Tests (MLXR_TEST_VR_SESSION_FAIL=N): the Nth VR presenter of the process fails here, as a runtime that
        // refuses the session would
        const char* tf = getenv("MLXR_TEST_VR_SESSION_FAIL");
        if (tf && atoi(tf) == g_vrRuns) {
            LOGE("test: xrCreateSession failure injected (VR presenter %d, device of the run %s)", g_vrRuns,
                 coreReused ? "kept" : "new");
            goto fail;
        }
    }
    if (!checkXr(xrCreateSession(ctx->instance, &sci, &ctx->session), "xrCreateSession")) goto fail;
    XrReferenceSpaceCreateInfo rsci = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
    rsci.poseInReferenceSpace.orientation.w = 1;
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    if (!checkXr(xrCreateReferenceSpace(ctx->session, &rsci, &ctx->localSpace), "create local space")) goto fail;
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    if (!checkXr(xrCreateReferenceSpace(ctx->session, &rsci, &ctx->viewSpace), "create view space")) goto fail;
    startDisplay(ctx);
    startPerfLevels(ctx);

    ctx->ensurePassthrough = ensurePassthroughSwapchain;
    // Native: the curve is the host's (mlxr_pass_panel into a projection
    // layer), so the Screen tab's Curve row is live
    ctx->cylinderSupported = 1;
    ctx->flatAvailable = g_flatCapable; // native (lane flatvr-140): Switch to Flat on the exit prompt
    ctx->cpuAllAlready = g_cpuAllAlready; // native (1.4.0): hides the Picture tab's Use all CPU cores
    // M6: the depth model's engine (when the depth library is built in) and
    // where its model files are, both before the settings pick the 3D mode
#ifdef MLXR_HAVE_DEPTH
    xrDepthSetEngineOps(xrDepthRealOps());
#endif
    xrWorldFindAssets(ctx);
    xrLookStart(cfg->settings);   // native (lane perapp-160)
    // The settings, as nativeInit's arguments and the setters handed them down
    xrApplySettings(ctx, cfg->settings);
    // Native (lane wave2-bind-wire): bindings.ini, written the first time
    xrBindLoad(ctx, NULL);

    if (!initXrInput(ctx)) {
        LOGW("controller input unavailable, pointer off");
        destroyXrInput(ctx);
    }

    // The picture's format: sRGB, as upstream's GL_SRGB8_ALPHA8
    {
        int64_t formats[32];
        uint32_t nf = 0;
        xrEnumerateSwapchainFormats(ctx->session, 32, &nf, formats);
        for (uint32_t i = 0; i < nf && !vd.format; i++)
            if (formats[i] == VK_FORMAT_R8G8B8A8_SRGB || formats[i] == VK_FORMAT_B8G8R8A8_SRGB) vd.format = formats[i];
        if (!vd.format) {
            LOGE("no sRGB swapchain format");
            goto fail;
        }
        ctx->swapchainFormat = vd.format;
    }

    VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = vk.queueFamily;
    for (int i = 0; i < fif; i++) {
        if (!VK_OK(vkCreateCommandPool(vk.device, &pci, NULL, &slots[i].pool), "command pool")) goto fail;
        VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = slots[i].pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        if (!VK_OK(vkAllocateCommandBuffers(vk.device, &cai, &slots[i].cmd), "command buffer")) goto fail;
        VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (!VK_OK(vkCreateFence(vk.device, &fci, NULL, &slots[i].fence), "fence")) goto fail;
    }
    g_backdropPool = slots[0].pool;
    LOGEV("gpu144: frames in flight %d (MLXR_FRAMES_IN_FLIGHT=%s)", fif,
          getenv("MLXR_FRAMES_IN_FLIGHT") ? getenv("MLXR_FRAMES_IN_FLIGHT") : "unset");
    if (!vd.timeline) {
        VkSemaphoreTypeCreateInfo st = { VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
        st.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo sci2 = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        sci2.pNext = &st;
        if (!VK_OK(vkCreateSemaphore(vk.device, &sci2, NULL, &vd.timeline), "timeline semaphore")) goto fail;
    }
    // M6: the depth stage thread waits on it for its readbacks
    ctx->gpuTimeline = vd.timeline;

    // The shader passes (both video kinds through the warp, as M2)
    MlxrPassesInfo pi;
    memset(&pi, 0, sizeof(pi));
    pi.phys = vk.phys;
    pi.device = vk.device;
    pi.nv12 = 1;
    pi.nv12Chroma = MLXR_CHROMA_LEFT;
    // The room's atlas at a glancing angle (upstream's roomAnisotropy cap;
    // xr_vk enables samplerAnisotropy)
    pi.atlasAnisotropy = ROOM_ANISOTROPY_MAX;
    pi.fsrPipeline = vk.fsrPipeline;
    pi.nv12FullRange = cfg->videoFullRange;
    int passesReused = coreReused && g_core.passes != NULL;
    if (passesReused) {
        passes = g_core.passes;
    }
    else if (mlxr_passes_create(&pi, &passes) != 0) {
        LOGE("shader passes unavailable");
        passes = NULL;
        goto fail;
    }
    ctx->passes = passes;
    xrWorldFindAssets(ctx);
    if (coreReused) {
        LOGEV("flatvr: VR on the device of the run (passes %s, imports kept: %s, held frame %s, importer resets so far "
              "%llu)", passesReused ? "kept" : "new", vd.imp ? "yes" : "none", vd.heldValid ? "yes" : "no",
              (unsigned long long)g_core.importsDropped);
    }
    if (!passesReused) {
        VkCommandBuffer cmd = frameBegin(ctx, fr);
        mlxr_passes_prepare(passes, cmd);
        vkEndCommandBuffer(cmd);
        fr->recording = 0;
        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        vkResetFences(vk.device, 1, &fr->fence);
        vkLostCheck(vkQueueSubmit(vk.queue, 1, &si, fr->fence), "vkQueueSubmit");
    }

    // The UI: one atlas swapchain and the panels drawn into it
    if (!xrAtlasCreate(ctx) || !xrPanelsCreate(ctx)) {
        LOGE("UI atlas unavailable");
        goto fail;
    }
    // Native: the panels are drawn on a worker thread (a cog redraw is 4-7 ms,
    // the keyboard ~10 ms: too much of a 90 Hz frame). MLXR_PANELS_INLINE=1
    // draws them on the frame loop as before.
    {
        const char* inl = getenv("MLXR_PANELS_INLINE");
        if (inl == NULL || inl[0] != '1') xrPanelsSetAsync(ctx);
    }
    LOGEV("swapchains alive %d of 16 at start (the picture's comes with its first frame, passthrough's "
          "when it goes on)", ctx->swapchainsAlive);

    pthread_mutex_lock(&g_reqLock);
    g_running = 1;
    pthread_mutex_unlock(&g_reqLock);

    diagStart(&host);   // native (lane diag-160)
    host.sampler = sysSamplerStart(&host.heat);
    if (host.sampler == NULL) {
        LOGW("stats: the sampler's thread did not start");
    }
    double start = nowNs() / 1e9, lastStats = start;
    uint64_t frames = 0, framesWindow = 0, videoWindow = 0, videoFrames = 0;
    int64_t endNsSum = 0, endNsMax = 0;
    // Native (lane wave2-bind-wire): the host app last handed to the bindings
    unsigned hostAppSeen = 0;
    unsigned hostInfoSeen = 0;
    // Native (lane av-latency): the parts of the host cursor's delay that are
    // ours, per 5 s window: when the mouse move leaves after xrWaitFrame
    // returns, how far ahead of display the poses are, and how long a decoded
    // picture takes from the decoder to photons
    int latMoves = 0, latLeadN = 0, latVidN = 0;
    // Native (lane perf): 0 newest, 1 smooth (moonlight-qt's Pacer), 2 or
    // unset low latency (pacer.h)
    const char* pacingEnv = getenv("MLXR_VIDEO_PACING");
    MlxrPaceMode paceMode = mlxr_pace_mode_parse(pacingEnv);
    HwVideoStats pacePrev;
    memset(&pacePrev, 0, sizeof(pacePrev));
    LOGEV("video frame pacing %s (MLXR_VIDEO_PACING=%s: 0 newest, 1 smooth, 2 low latency)",
          mlxr_pace_mode_name(paceMode), pacingEnv ? pacingEnv : "unset");
    xrLayerSwitchesSay(); // native (issue #5)
    // Native (issue #5): display frames the loop let go by (a predicted display time more than one
    // period after the last one), and the period the runtime paces it at, per 5 s window
    XrTime lastDisplayTime = 0;
    uint64_t skippedWindow = 0;
    int64_t periodNs = 0;
    int64_t latSendNsSum = 0, latSendNsMax = 0, latLeadNsSum = 0, latVidNsSum = 0, latVidNsMax = 0;
    // Native (lane perf): the last stage of a picture: taken from the queue
    // to its predicted display time, and how far into the frame the take is
    // (after xrWaitFrame returned)
    int64_t latShowNsSum = 0, latShowNsMax = 0, latTakeNsSum = 0, latTakeNsMax = 0;
    int exitAsked = 0;
    // Native (lane flatvr-140): the picture held across a switch, drawn before a new frame comes (a still desktop
    // may send none for a while); and the first frame said to the caller (Last Used, MLXR_MODE vr)
    int carried = coreReused && (vd.heldValid || vd.swValid);
    int shownSaid = 0;
    uint64_t counterFailed = 0; // native (lane fif-sync): frame timeline reads failed in a row
    int decodeToJudge = 0;      // native (lane fif-sync): a new decoder whose first window is not judged yet
    // Native (1.4.0, lane fullkb): the flat window's keys and text in VR (Full Keyboard through gamescope) go to the PC
    g_vrInputCtx = ctx;
    g_vrInputCfg = cfg;
    flatwin_set_idle_input(vrWindowInput, NULL);
    xrSteamKbStart(ctx, cfg->hooks.steamKey, cfg->hooks.steamText, cfg->hooks.user);   // native (lane steamkb-160)
    while (!ctx->exitRequested) {
        mlxr_crash_heartbeat();   // native (lane sentry-reports, 1.4.0): a loop that stops here is a freeze
        // Native (lane flatvr-140): once the flat window exists this thread pumps SDL's events (X11 wants the thread
        // that started video), also in VR: else the pad thread, which only takes the controllers' events off the
        // queue then, would see the physical gamepads freeze
        flatwin_pump_idle();
        int switchAsked = atomic_load(&g_switchTo) == XR_APP_SWITCH_FLAT; // native (lane flatvr-140)
        if ((atomic_load(&g_quit) || switchAsked || (cfg->seconds > 0 && nowNs() / 1e9 - start > cfg->seconds))
                && !exitAsked) {
            exitAsked = 1;
            if (switchAsked) LOGEV("flatvr: leaving VR for the flat window");
            if (ctx->sessionRunning) {
                LOGEV("requesting session exit");
                xrRequestExitSession(ctx->session);
            }
            else {
                break;
            }
        }
        pollEvents(ctx, &cfg->hooks);
        if (ctx->exitRequested) break;

        // A stream stopped: let go of every frame and import of its decoder
        pthread_mutex_lock(&g_reqLock);
        int release = g_releaseAsked;
        g_releaseAsked = 0;
        unsigned serial = g_releaseSerial;
        int nNotices = g_noticeCount;
        char notices[4][160];
        memcpy(notices, g_notices, sizeof(notices));
        g_noticeCount = 0;
        pthread_mutex_unlock(&g_reqLock);
        for (int i = 0; i < nNotices; i++) xrPanelsNotice(ctx, notices[i]);
        if (release) {
            framesWaitAll(&vk, slots, fif);
            hwDestroy(&vk, &vd);
            vd.swValid = 0;
            vd.draws = 0;
            ctx->videoShown = 0;
            curve.valid = 0;   // nor its curved or 3D copy: no layer shows that until the next picture
            AVFrame* stale = cfg->video ? frame_slot_take(cfg->video) : NULL;
            av_frame_free(&stale);
            xrWorldVideoGone(ctx);
            LOGEV("video released (stream stopped)");
            pthread_mutex_lock(&g_reqLock);
            g_releaseDone = serial;
            pthread_cond_broadcast(&g_reqDone);
            pthread_mutex_unlock(&g_reqLock);
        }

        statsTick(&host, nowNs());

        if (!ctx->sessionRunning) {
            host.shownTime = 0;
            letHeldKeysGo(&host);
            struct timespec ts = { 0, 10000000 };
            nanosleep(&ts, NULL);
            continue;
        }

        XrFrameState fs = { XR_TYPE_FRAME_STATE };
        if (!checkXr(xrWaitFrame(ctx->session, NULL, &fs), "xrWaitFrame")) break;
        int64_t waitedNs = nowNs();
        if (!checkXr(xrBeginFrame(ctx->session, NULL), "xrBeginFrame")) break;
        ctx->predictedDisplayTime = fs.predictedDisplayTime;
        ctx->shouldRender = fs.shouldRender;
        if (lastDisplayTime != 0 && fs.predictedDisplayPeriod > 0
                && fs.predictedDisplayTime - lastDisplayTime > fs.predictedDisplayPeriod * 3 / 2) {
            int64_t gap = fs.predictedDisplayTime - lastDisplayTime;
            skippedWindow += (uint64_t)((gap + fs.predictedDisplayPeriod / 2) / fs.predictedDisplayPeriod) - 1;
        }
        lastDisplayTime = fs.predictedDisplayTime;
        periodNs = fs.predictedDisplayPeriod;
        statsFrame(&host, &fs);
        displayFrameBegun(ctx, &fs);
        frames++;
        framesWindow++;
        if (!shownSaid && frames >= 2 && fs.shouldRender) {
            shownSaid = 1;
            if (cfg->hooks.presenterShown) cfg->hooks.presenterShown(cfg->hooks.user, 0);
        }
        int64_t now = nowNs();

        // The last frame's GPU work is done: the atlas copy and the staging
        // buffers are free to write. Native (lane gpu-144): how long that holds the loop, which is
        // the GPU running over the frame (a wait here eats the time the CPU has to record).
        // Native (lane frames-in-flight): this slot's last frame, which with two in flight is the
        // one before the last; the last may still be running (gpuDone says how far the GPU is)
        int64_t fenceAt = nowNs();
        vkLostCheck(vkWaitForFences(vk.device, 1, &fr->fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        {
            int64_t took = nowNs() - fenceAt;
            g_gpu144.fenceNsSum += took;
            if (took > g_gpu144.fenceNsMax) g_gpu144.fenceNsMax = took;
            g_gpu144.fenceWaits++;
            if (took > 100000) g_gpu144.fenceWaited++;
        }
        if (fif > 1) {
            uint64_t done = 0;
            VkResult cr = vkGetSemaphoreCounterValue(vk.device, vd.timeline, &done);
            if (cr == VK_SUCCESS) {
                ctx->gpuDone = done;
                if (counterFailed) {
                    LOGW("gpu: frame timeline readable again after %llu failed reads", (unsigned long long)counterFailed);
                    counterFailed = 0;
                }
            }
            else {
                // Native (lane fif-sync): the fence above says at least this slot's frame is done
                // (was: 0, so nothing retired and every xrGpuWaitFor waited)
                if (fr->fenced > ctx->gpuDone) ctx->gpuDone = fr->fenced;
                if (counterFailed++ == 0) {
                    LOGE("gpu: reading the frame timeline failed (%d); going by the frame's fence until it reads "
                         "again", (int)cr);
                }
            }
        }
        else {
            // Native (lane fif-sync): what the fence covers. The same as the timeline's last value
            // except after a passthrough backdrop clear, which goes up after the frame
            ctx->gpuDone = fr->fenced;
        }

        // ---- input (nativeUpdateInput) and what it decided (dispatchInput)
        host.live = *cfg->settings;
        takeHostApp(ctx, &hostAppSeen);
        takeHostInfo(ctx, &hostInfoSeen);
        if (atomic_exchange(&g_kbToggle, 0)) {
            xrKeyboardToggle(ctx, "a gamepad's Y");
        }
        // Native (lane steamkb-160): and the focus it kept is over with it
        xrSteamKbFrame(ctx, nowNs());
        if (ctx->focusSaid != xrSteamKbFocus(ctx)) {
            ctx->focusSaid = !ctx->focusSaid;
            if (cfg->hooks.focus) cfg->hooks.focus(cfg->hooks.user, ctx->focusSaid);
        }
        // native (lane a11y-2): the headset button, taken from SteamVR only while it may be
        xrAuxButtonFrame(ctx, nowNs(), ctx->sessionState == XR_SESSION_STATE_FOCUSED,
                         atomic_load(&g_streaming));
        xrUpdateInput(ctx, host.distance, host.quadWidth, host.curvature, host.live.head_locked,
                      host.live.pointer, host.live.gaze && ctx->eyeGaze, host.live.pointer_sleep, host.out);
        if (cfg->hooks.headYaw) cfg->hooks.headYaw(cfg->hooks.user, host.out[IN_HEAD_YAW]);
        XrUiEvents ev;
        memset(&ev, 0, sizeof(ev));
        int64_t sampledNs = nowNs();
        host.pointerSent = 0;
        dispatchInput(&host, &ev);
        int64_t displayMonoNs = xrTimeToMonoNs(ctx->instance, fs.predictedDisplayTime);
        if (host.pointerSent) {
            int64_t took = nowNs() - waitedNs;
            latMoves++;
            latSendNsSum += took;
            if (took > latSendNsMax) latSendNsMax = took;
        }
        if (displayMonoNs > sampledNs) {
            latLeadNsSum += displayMonoNs - sampledNs;
            latLeadN++;
        }
        ev.pictureShown = ctx->videoShown;
        // M5: the click on a panel press (upstream XrRenderer.updateClickSound)
        if (ctx->clickSoundOn) {
            clickStart();
        }
        xrClickFrame(ctx, host.out);
        XrUiLauncher show;
        memset(&show, 0, sizeof(show));
        if (cfg->hooks.ui) cfg->hooks.ui(cfg->hooks.user, &ev, &show);
        else if (ev.exitConfirmed || ev.disconnectConfirmed) atomic_store(&g_quit, 1);
        XrLauncherView lv;
        memset(&lv, 0, sizeof(lv));
        lv.mode = show.mode;
        lv.pcs = show.pcs;
        lv.pcCount = show.pcCount;
        lv.pcName = show.pcName;
        lv.apps = show.apps;
        lv.appCount = show.appCount;
        lv.page = show.page;
        lv.loading = show.loading;
        lv.failed = show.failed;
        ctx->streaming = atomic_load(&g_streaming);

        // ---- the panels' art, from what config.ini and the context say now
        xrSettingsFromCtx(ctx, &host.live);
        host.live.head_locked = cfg->settings->head_locked;
        xrStatsWristFrame(ctx, now);   // native (lane stats-view)
        ctx->playStartNs = atomic_load(&g_playStartNs);
        xrWristGlanceFrame(ctx, now);   // native (lane wristglance-160)
        updateTexts(&host, now, frames, videoFrames);
        xrPanelsUpdate(ctx, &host.live, &lv, host.statsText, host.clockText, now);
        // Native (1.6.0): a panel that opens lets go of what a gamepad's trackpad holds (pad_trackpad = mouse)
        static int panelWasUp;
        int panelIsUp = panelUp(ctx) || xrSteamKbUp(ctx);
        if (panelIsUp && !panelWasUp) gamepadsTrackpadLetGo();
        panelWasUp = panelIsUp;
        if (ctx->launcher != LAUNCHER_NONE || ctx->videoShown) ctx->everRendered = 1;

        // ---- the GPU work of this frame, one submission
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        int atlasAcquired = 0;
        if (fs.shouldRender) {
            cmd = frameBegin(ctx, fr);
            // Native (lane frames-in-flight): the serial set first, for the atlas copy's
            ctx->gpuSerial = vd.value + 1;
            if (xrAtlasRecord(ctx, cmd, &atlasAcquired) < 0) {
                LOGW("UI atlas upload skipped this frame");
            }
            // M5: the room, the glow and the models record into the same
            // buffer; everything up to ctx->gpuDone has finished (the fence above)
            ctx->frameCmd = cmd;
            xrWorldFrameBegin(ctx);
        }
        // M6: the separation the preference holds, then the depth model's
        // lifecycle, its rate and the newest map into a depth texture
        ctx->separationPref = separationOf(settings_separation_units(cfg->settings));
        xrDepthFrame(ctx);

        // The hardware decoder of the stream, if one is up
        HwVideo* hv = hw_video_current();
        if (hv != vd.src) {
            framesWaitAll(&vk, slots, fif);
            hwDestroy(&vk, &vd);
            if (hv) {
                mlxr_vkimp_config ic;
                memset(&ic, 0, sizeof(ic));
                ic.phys = vk.phys;
                ic.device = vk.device;
                ic.queue_family = vk.queueFamily;
                ic.release = hwReleaseCb;
                ic.release_user = hv;
                ic.linear_filter = true;
                ic.ten_bit = vk.tenBit != 0; // native (lane hdr10)
                decodeToJudge = 1;
                if (mlxr_vkimp_create(&ic, &vd.imp) == 0) {
                    vd.src = hv;
                    g_core.importsMade++;
                    LOGEV("hardware video: importer ready");
                }
                else {
                    LOGE("hardware video: importer failed");
                    vd.imp = NULL;
                    vd.src = hv;
                }
            }
        }
        uint32_t videoIdx = 0;
        int videoAcquired = 0, swapAcquired = 0, heldSampled = 0;
        int glowRedrawn = 0; // native (lane gpu-144): for the curved layer's reuse
        // Native: a curved picture goes through the app's own image and the
        // panel pass (no cylinder layers on SteamVR)
        // and, natively, the flat picture in 3D: SteamVR shows no quad layer
        // seen by one eye only, so both eyes' halves go up in this projection
        // layer instead of upstream's two quads
        // Native (lane screens-160): the split comes up or goes here alone, once everything it hangs on is known
        // No projection layer to curve in: the flat quad, and the pointer's hits flat with it
        if (curve.failed && ctx->cylinderSupported) {
            LOGW("curved picture: no projection layer to draw in, the picture is flat for this session");
            ctx->cylinderSupported = 0;
        }
        ctx->split.flatOnly = curve.failed;   // native (lane splitcurve-160): drawn and hit as flat screens then
        xrSplitStep(ctx);
        int curvedNow = xrPictureProjected(ctx) && !curve.failed;
        // M5: or supersampled, through an image of its own and the
        // supersample pass into a swapchain the size it shows at
        int ssNow = 0, ownKey = 0;
        XrCurve* own = pictureWay(ctx, &vd, &curve, &ss, curvedNow, fs.shouldRender, &ssNow, &ownKey);
        // Native (lane picture-160): the picture took another shape in this frame, and the way there is asked again
        int reshaped = 0;
        uint64_t signal = 0;
        int hwNew = 0;
        uint64_t shownSubmitNs = 0; // Native (av-latency): when the picture drawn now went to the decoder
        int64_t takenNs = 0;        // Native (lane perf): when it left the queue
        mlxr_vframe hf;
        if (vd.imp) {
            mlxr_vkimp_poll(vd.imp);
            if (hw_video_format_change_pending(hv)) {
                LOGEV("hardware video: resolution change, dropping imports");
                framesWaitAll(&vk, slots, fif);
                hwDropImports(&vk, &vd);
                hw_video_format_change_done(hv);
            }
            // Native (lane av-latency): paced (oldest queued frame each refresh,
            // moonlight-qt's Pacer) unless MLXR_VIDEO_PACING=0 (newest frame)
            int64_t takeNs = nowNs();
            if (hw_video_take_refresh(hv, paceMode, (int)(xrGetDisplayRate(ctx) + 0.5f), (uint64_t)takeNs, &hf)) {
                const mlxr_vkimp_image* img = fs.shouldRender && cmd ? mlxr_vkimp_get(vd.imp, &hf) : NULL;
                MlxrVideo mv;
                int shown = hwVideoOf(&vk, &vd, passes, img, &hf, &mv); // native (lane hdr10): NV12 or 10-bit
                if (!shown || videoSwapchain(ctx, &vd, (int)hf.width, (int)hf.height, &reshaped) != 0) {
                    hw_video_release(hv, &hf);
                }
                else {
                    if (reshaped) own = pictureWay(ctx, &vd, &curve, &ss, curvedNow, 1, &ssNow, &ownKey);
                    if (videoTarget(ctx, &vd, own, own != NULL, &videoIdx, &swapAcquired)) {
                        videoAcquired = 1;
                        mlxr_vkimp_cmd_acquire(vd.imp, cmd, img, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                        hdrPeakMeasure(&vk, &vd, cmd, &mv); // native (lane hdr10)
                        recordWarp(ctx, &vd, passes, cmd, videoIdx, &mv, own, 1, videoFrames);
                        if (ssNow) superRecord(ctx, &ss, passes, cmd, vd.format);
                        xrGpuTimeEnd(ctx, GPU_WARP);
                        // M5: the colour sample, the glow, the letterbox
                        // detection, from the same frame
                        xrWorldVideoFrame(ctx, &mv);
                        mlxr_vkimp_cmd_release(vd.imp, cmd, img, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                        hwNew = 1;
                        shownSubmitNs = hf.t_submit_ns;
                        takenNs = takeNs;
                    }
                    else {
                        hw_video_release(hv, &hf);
                    }
                }
            }
        }

        // A software frame (the --sw-decode stream, or --file with it)
        AVFrame* f = cfg->video ? frame_slot_take(cfg->video) : NULL;
        if (f && !videoAcquired && fs.shouldRender && cmd) {
            if (swPlanes(&vk, &vd, f) == 0 && videoSwapchain(ctx, &vd, f->width, f->height, &reshaped) == 0) {
                if (reshaped) own = pictureWay(ctx, &vd, &curve, &ss, curvedNow, 1, &ssNow, &ownKey);
                if (videoTarget(ctx, &vd, own, own != NULL, &videoIdx, &swapAcquired)) {
                    videoAcquired = 1;
                    swUpload(ctx, &vd, cmd, f);
                    MlxrVideo mv;
                    memset(&mv, 0, sizeof(mv));
                    mv.kind = MLXR_VIDEO_YUV420P;
                    mv.planes[0] = vd.planes[0].view;
                    mv.planes[1] = vd.planes[1].view;
                    mv.planes[2] = vd.planes[2].view;
                    mv.width = (uint32_t)f->width;
                    mv.height = (uint32_t)f->height;
                    mv.chroma = MLXR_CHROMA_LEFT;
                    recordWarp(ctx, &vd, passes, cmd, videoIdx, &mv, own, 1, videoFrames);
                        if (ssNow) superRecord(ctx, &ss, passes, cmd, vd.format);
                    xrGpuTimeEnd(ctx, GPU_WARP);
                    xrWorldVideoFrame(ctx, &mv);
                }
            }
        }
        av_frame_free(&f);

        // The grade or the sharpening moved on a picture standing still: the
        // frame in hand is drawn again (upstream's warpRedraw); the glow's
        // switch or level moved: the glow is (upstream's redrawGlow)
        int carriedNow = 0;
        if (carried && !videoAcquired && fs.shouldRender && cmd) {
            int cw = vd.heldValid ? (int)vd.held.width : vd.planeW, ch = vd.heldValid ? (int)vd.held.height : vd.planeH;
            carriedNow = videoSwapchain(ctx, &vd, cw, ch, &reshaped) == 0;
            if (carriedNow && reshaped) own = pictureWay(ctx, &vd, &curve, &ss, curvedNow, 1, &ssNow, &ownKey);
            carried = 0;
            LOGEV("flatvr: the picture held across the switch %s", carriedNow ? "drawn" : "could not be drawn");
        }
        int redrawPicture = !videoAcquired && vd.swapchain && (videoStale(ctx, &vd, ownKey) || carriedNow);
        int redrawGlowNow = !videoAcquired && ctx->ambiReady && glowStale(ctx) && ctx->videoShown;
        if ((redrawPicture || redrawGlowNow) && fs.shouldRender && cmd && (vd.heldValid || vd.swValid)) {
            MlxrVideo mv;
            memset(&mv, 0, sizeof(mv));
            const mlxr_vkimp_image* img = NULL;
            int have = 0;
            if (vd.heldValid) {
                img = mlxr_vkimp_get(vd.imp, &vd.held);
                if (hwVideoOf(&vk, &vd, passes, img, &vd.held, &mv)) { // native (lane hdr10): NV12 or 10-bit
                    mlxr_vkimp_cmd_acquire(vd.imp, cmd, img, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                    have = 1;
                    heldSampled = 1;
                }
            }
            else {
                mv.kind = MLXR_VIDEO_YUV420P;
                mv.planes[0] = vd.planes[0].view;
                mv.planes[1] = vd.planes[1].view;
                mv.planes[2] = vd.planes[2].view;
                mv.width = (uint32_t)vd.planeW;
                mv.height = (uint32_t)vd.planeH;
                mv.chroma = MLXR_CHROMA_LEFT;
                have = 1;
            }
            // Native (lane picture-160): in the shape it has now (the 3D switched on a pair standing still)
            int ready = have && redrawPicture && videoSwapchain(ctx, &vd, (int)mv.width, (int)mv.height, &reshaped) == 0;
            if (ready && reshaped) own = pictureWay(ctx, &vd, &curve, &ss, curvedNow, 1, &ssNow, &ownKey);
            if (ready && videoTarget(ctx, &vd, own, own != NULL, &videoIdx, &swapAcquired)) {
                videoAcquired = 1;
                recordWarp(ctx, &vd, passes, cmd, videoIdx, &mv, own, 0, videoFrames);
                        if (ssNow) superRecord(ctx, &ss, passes, cmd, vd.format);
                xrGpuTimeEnd(ctx, GPU_WARP);
                // Its glow with it, if what is shown is another part of the frame or another shape
                redrawGlowNow = redrawGlowNow || (ctx->ambiReady && ctx->videoShown && glowStale(ctx));
                LOGI("picture drawn again on a still frame (grade %s, sharpen %d, %d eyes)", ctx->gradeOn ? "on" : "off",
                     ctx->sharpenMode, ctx->drawnEyes);
            }
            if (have && redrawGlowNow) {
                xrWorldStillFrame(ctx, &mv);
                glowRedrawn = 1;
            }
            if (img != NULL && have) {
                mlxr_vkimp_cmd_release(vd.imp, cmd, img, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            }
        }

        // M5: where the controllers are this frame, before anything draws
        // them; then the room (every display frame while one is up: SteamVR
        // only turns a projection layer with the head between frames, so a
        // room drawn only with new pictures would lag a moving head) and the
        // models (every display frame, as upstream)
        updateControllerModels(ctx);
        // Native: one projection layer a frame; with the picture's up, the room
        // and the models are drawn into it by curveRecord, and without it the
        // models go into the room's (xrWorldPlanLayers)
        xrWorldPlanLayers(ctx, curvedNow && fs.shouldRender && cmd && ctx->launcher == LAUNCHER_NONE
                                       && ctx->videoShown);
        if (fs.shouldRender && cmd) {
            if (roomEffective(ctx) > 0 && !ctx->passthrough && !ctx->roomInPicture) {
                renderRoom(ctx);
            }
            if ((ctx->everRendered && !ctx->modelsInPicture && !ctx->modelsInRoom)
                    || ctx->passWinHost == PASSWIN_HOST_BACKDROP) {
                renderControllerModels(ctx);
            }
        }

        // The curved picture, every display frame (the eyes move)
        int curveAcquired = 0, curveKept = 0;
        if (curvedNow && fs.shouldRender && cmd && ctx->launcher == LAUNCHER_NONE) {
            XrPosef pp;
            float pw, ph;
            XrSpace space;
            xrPictureView(ctx, &pp, &pw, &ph, &space);
            // Native (lane gpu-144): 2, the last image goes up again (MLXR_CURVE_REUSE)
            int drew = curveRecord(ctx, &curve, passes, cmd, vd.format, space, cfg->settings->eye_swap,
                                   videoAcquired || glowRedrawn);
            curveAcquired = drew == 1;
            curveKept = drew == 2;
        }
        if (fs.shouldRender && cmd) curveIdleRoomOff(ctx, &curve);
        // The flat glow's quad: its swapchain gets the newest glow
        if (fs.shouldRender && cmd) {
            xrWorldFlatGlow(ctx, curvedNow && ctx->launcher == LAUNCHER_NONE);
        }
        if (fr->recording) {
            vkEndCommandBuffer(fr->cmd);
            fr->recording = 0;
            signal = ++vd.value;
            // Uploads the room's loader recorded go first, in the same submission
            VkCommandBuffer cmds[4];
            int ncmd = xrWorldTakeUploads(ctx, cmds, 3);
            cmds[ncmd++] = fr->cmd;
            VkTimelineSemaphoreSubmitInfo tsi = { VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
            tsi.signalSemaphoreValueCount = 1;
            tsi.pSignalSemaphoreValues = &signal;
            VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
            si.pNext = &tsi;
            si.commandBufferCount = (uint32_t)ncmd;
            si.pCommandBuffers = cmds;
            si.signalSemaphoreCount = 1;
            si.pSignalSemaphores = &vd.timeline;
            vkResetFences(vk.device, 1, &fr->fence);
            if (vkLostCheck(vkQueueSubmit(vk.queue, 1, &si, fr->fence), "vkQueueSubmit") != VK_SUCCESS) {
                LOGE("vkQueueSubmit failed");
                break;
            }
            fr->fenced = signal;
            ctx->gpuSubmitted = signal;
            xrWorldSubmitted(ctx, signal);
            xrDepthSubmitted(ctx, signal);
        }
        ctx->frameCmd = VK_NULL_HANDLE;
        xrWorldReleaseImages(ctx);
        if (ss.acquired) {
            XrSwapchainImageReleaseInfo rli = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
            checkXr(xrReleaseSwapchainImage(ss.swapchain, &rli), "release supersampled picture image");
            ss.acquired = 0;
            ss.filled = 1;
        }
        if (hwNew) {
            // The new frame is held for a redraw; the one it replaces goes back
            // once the last submission that sampled it is done
            hwLetGoHeld(&vd);
            vd.held = hf;
            vd.heldValid = 1;
            vd.heldValue = signal;
        }
        else if ((videoAcquired || heldSampled) && vd.heldValid) {
            vd.heldValue = signal;
        }
        if (atlasAcquired) xrAtlasRelease(ctx);
        if (curveAcquired) {
            // Native (lane eye-swapchains): an image of each eye's swapchain
            for (int e = 0; e < ROOM_EYES; e++) {
                XrSwapchainImageReleaseInfo rli = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
                checkXr(xrReleaseSwapchainImage(curve.swapchain[e], &rli), "release curved picture image");
            }
        }
        if (videoAcquired) {
            if (swapAcquired) {
                XrSwapchainImageReleaseInfo rli = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
                checkXr(xrReleaseSwapchainImage(vd.swapchain, &rli), "release video image");
                ctx->swapchain = vd.swapchain;   // from here it can be shown: one with no picture yet is no layer
            }
            ctx->videoShown = 1;
            ctx->everRendered = 1;
            videoWindow++;
            videoFrames++;
            if (shownSubmitNs > 0 && displayMonoNs > (int64_t)shownSubmitNs) {
                int64_t v = displayMonoNs - (int64_t)shownSubmitNs;
                if (v < 2000000000LL) {
                    latVidNsSum += v;
                    if (v > latVidNsMax) latVidNsMax = v;
                    latVidN++;
                    int64_t show = takenNs > 0 && displayMonoNs > takenNs ? displayMonoNs - takenNs : 0;
                    int64_t into = takenNs > waitedNs ? takenNs - waitedNs : 0;
                    latShowNsSum += show;
                    if (show > latShowNsMax) latShowNsMax = show;
                    latTakeNsSum += into;
                    if (into > latTakeNsMax) latTakeNsMax = into;
                }
            }
        }

        // ---- the layers (nativeEndFrame) and the end of the frame
        XrFrameIn fin;
        memset(&fin, 0, sizeof(fin));
        fin.distance = host.distance;
        fin.quadWidth = host.quadWidth;
        fin.curvature = host.curvature;
        fin.headLocked = cfg->settings->head_locked;
        fin.eyeSwap = cfg->settings->eye_swap;
        fin.passthrough = ctx->passthrough;
        fin.curved = curveAcquired || curveKept ? &curve.layer : NULL;
        if (ssNow && ss.filled && ss.w > 0) {
            fin.picture = ss.swapchain;
            fin.pictureW = ss.w;
            fin.pictureH = ss.h;
        }
        XrFrameOut fout;
        memset(&fout, 0, sizeof(fout));
        if (fs.shouldRender) {
            ctx->atlasAcquiredNow = atlasAcquired; // native (lane beam-order)
            xrBuildLayers(ctx, &fin, &fout);
        }
        // (not over the lower bitrate offer: lane streaming-160)
        if (!ctx->lowerKbps) xrSplashLayers(ctx, &fout, nowNs()); // Native (lane wave6-splash): the logo until the first frame, while it reconnects
        xrSettleLayers(ctx, &fout); // native (lane hover-line)
        // Native (lane fif-sync): the passthrough backdrop's clears, when xrBuildLayers made or
        // recoloured it, went up in submissions of their own (backdropClear)
        // Native (lane frames-in-flight): the next frame records into the next slot, whose last
        // submission (two frames back with two in flight) it waits for
        slot = (slot + 1) % fif;
        fr = &slots[slot];
        ctx->frameSlot = slot;
        XrFrameEndInfo fei = { XR_TYPE_FRAME_END_INFO };
        fei.displayTime = fs.predictedDisplayTime;
        fei.environmentBlendMode = fs.shouldRender ? fout.blend : XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        fei.layerCount = fout.count;
        fei.layers = fout.order;
        int64_t endBegan = nowNs();
        if (!checkXr(xrEndFrame(ctx->session, &fei), "xrEndFrame")) break;
        // Native: how long the runtime held the frame in xrEndFrame (its own
        // work on the layers, such as downsampling a scene texture too large
        // for the compositor), for the room-judder diagnosis
        int64_t endTook = nowNs() - endBegan;
        endNsSum += endTook;
        if (endTook > endNsMax) endNsMax = endTook;
        displayFrameEnded(ctx);

        double t = nowNs() / 1e9;
        if (t - lastStats >= 5.0) {
            char extra[512] = "";
            if (cfg->hooks.stats) cfg->hooks.stats(cfg->hooks.user, extra, sizeof(extra));
            int panelDraws = 0;
            double panelMs = 0.0;
            xrPanelsStats(ctx, &panelDraws, &panelMs);
            double panelWait = xrPanelsWorstWaitMs(ctx);
            char gpu[320];
            xrGpuTimesLine(ctx, gpu, sizeof(gpu));
            // Native (lane heat-guard): read before the depth line, so a cut shows in it
            char heat[HEAT_TEXT_CAP];
            heatTick(&host, nowNs(), heat, sizeof(heat));
            char depth[400];
            xrDepthStatsLine(ctx, depth, sizeof(depth));
            LOGEV("xr: %.1f fps (display %.0f Hz), video %.1f fps drawn, %u layers, swapchains %d of 16, %d panel "
                  "drawings %.1f ms avg (worst wait %.0f ms); room %d%s%s, glow %s, models %s, %s%s%s%s%s; %s",
                  framesWindow / (t - lastStats), xrGetDisplayRate(ctx), videoWindow / (t - lastStats), fout.count,
                  ctx->swapchainsAlive, panelDraws, panelMs, panelWait, roomEffective(ctx),
                  roomEffective(ctx) > 0 && xrRoomResident(ctx) != roomEffective(ctx) ? " (loading)" : "",
                  xrRoomDetailText(ctx),
                  xrWorldGlowShown(ctx) ? "up" : "off", ctx->modelsShowing ? "up" : "off", heat, depth[0] ? "; " : "",
                  depth, gpu[0] ? "; " : "", gpu, extra);
            int roomDrawn = 0, roomStale = 0;
            xrRoomTakeCounts(&roomDrawn, &roomStale);
            char byDevice[256];
            sysSamplerDevices(host.sampler, byDevice, sizeof(byDevice));
            LOGEV("xr: timing: xrEndFrame %.2f ms avg (max %.2f) over %llu frames; room drawn on %d, kept an older "
                  "image on %d; GPU by device in this process: %s",
                  framesWindow ? endNsSum / 1e6 / (double)framesWindow : 0.0, endNsMax / 1e6,
                  (unsigned long long)framesWindow, roomDrawn, roomStale, byDevice);
            // Native (issue #5): the layers handed over in the window, and the display frames let go by
            {
                char layerLine[384];
                xrLayerStatsLine(layerLine, sizeof(layerLine));
                LOGEV("xr: frames: %s; display period %.2f ms, %llu display frames skipped by the loop", layerLine,
                      periodNs / 1e6, (unsigned long long)skippedWindow);
                skippedWindow = 0;
            }
            // Native: the headset's load and this window's frame times (xr_sysload.h)
            {
                FrameFigures ff;
                framesSince(&host, &host.lineFrames, &ff);
                char load[400];
                sysLoadLine(&ctx->sysNow, &ff, load, sizeof(load));
                LOGEV("xr: load: %s", load);
            }
            // Native (lane gpu-144): the GPU's hold on the loop and what the curved layer did
            // Native (lane frames-in-flight): with two in flight the wait is for the frame before the
            // last; "other waits" are the CPU writes that had to wait for a frame still in flight
            // (a panel's pixels into the atlas staging, a software decoded picture)
            static uint64_t gpuWaitsSeen;
            LOGEV("xr: gpu144: waited for the %s GPU %.2f ms avg (max %.2f), blocked on %llu of %llu "
                  "frames; curved layer drawn %llu (chained %llu), sent again unchanged %llu; frames in flight %d, "
                  "other waits %llu",
                  fif > 1 ? "frame before last's" : "last frame's",
                  g_gpu144.fenceWaits ? g_gpu144.fenceNsSum / 1e6 / (double)g_gpu144.fenceWaits : 0.0,
                  g_gpu144.fenceNsMax / 1e6, (unsigned long long)g_gpu144.fenceWaited,
                  (unsigned long long)g_gpu144.fenceWaits, (unsigned long long)g_gpu144.drawn,
                  (unsigned long long)g_gpu144.chained, (unsigned long long)g_gpu144.kept, fif,
                  (unsigned long long)(ctx->gpuWaits - gpuWaitsSeen));
            gpuWaitsSeen = ctx->gpuWaits;
            memset(&g_gpu144, 0, sizeof(g_gpu144));
            // Native (lane wave3-hud): the compositor's own frame times and drops, beside ours
            {
                MlxrCompositorMetrics cm;
                char compLine[96];
                metricsEnsure(&host);
                if (xrMetricsSample(ctx, &cm)) {
                    mlxr_compositor_line(&cm, compLine, sizeof(compLine));
                    if (cm.haveApp) {
                        LOGEV("xr: %s; app cpu %.2f ms, gpu %.2f ms (runtime's count)", compLine[0] ? compLine : "compositor: no figures",
                              (double)cm.appCpuMs, (double)cm.appGpuMs);
                    }
                    else if (compLine[0]) {
                        LOGEV("xr: %s", compLine);
                    }
                }
            }
            // Native (lane av-latency): what of the host cursor's delay and of the
            // audio's underruns is ours, for the next owner run
            char appLat[1600] = "";
            if (cfg->hooks.latency) cfg->hooks.latency(cfg->hooks.user, appLat, sizeof(appLat));
            // Native (lane av-latency): how evenly the stream's frames reached
            // the display refreshes in this window
            char pacing[700] = "";
            HwVideo* hvNow = hw_video_current();
            if (hvNow) {
                HwVideoStats hs;
                hw_video_stats(hvNow, &hs);
                if (hs.refreshes < pacePrev.refreshes || hs.frames < pacePrev.frames) memset(&pacePrev, 0, sizeof(pacePrev));
                uint64_t refr = hs.refreshes - pacePrev.refreshes;
                // Native (lane perf): the decoder-side stages of the frames
                // taken, and the AUs in the decoder at each submit
                uint64_t timed = hs.takenTimed - pacePrev.takenTimed;
                uint64_t inN = hs.inFlightSamples - pacePrev.inFlightSamples;
                char stages[320];
                snprintf(stages, sizeof(stages),
                         "decode %.1f ms (max %.1f), waited in the queue %.1f ms (max %.1f), AUs in the decoder %.2f avg "
                         "(max %llu), %llu stale after a stall skipped, latched for the decoder %llu times (%llu got the "
                         "picture, %.1f ms avg); ",
                         timed ? (hs.decodeNsSum - pacePrev.decodeNsSum) / 1e6 / (double)timed : 0.0,
                         hs.decodeNsMax / 1e6, timed ? (hs.waitNsSum - pacePrev.waitNsSum) / 1e6 / (double)timed : 0.0,
                         hs.waitNsMax / 1e6, inN ? (double)(hs.inFlightSum - pacePrev.inFlightSum) / (double)inN : 0.0,
                         (unsigned long long)hs.inFlightMax, (unsigned long long)(hs.staleDrops - pacePrev.staleDrops),
                         (unsigned long long)(hs.latchWaits - pacePrev.latchWaits),
                         (unsigned long long)(hs.latchHits - pacePrev.latchHits),
                         hs.latchWaits > pacePrev.latchWaits
                             ? (hs.latchNsSum - pacePrev.latchNsSum) / 1e6 / (double)(hs.latchWaits - pacePrev.latchWaits)
                             : 0.0);
                hw_video_reset_max(hvNow);
                // Native (lane fif-sync): some sessions decode at three times the usual time from the
                // first window on, with the same settings (7.6 ms against 2.3 ms). Said once a stream,
                // on its first window with 30 or more frames; nothing else changes
                if (decodeToJudge && timed >= 30) {
                    decodeToJudge = 0;
                    double decodeAvg = (hs.decodeNsSum - pacePrev.decodeNsSum) / 1e6 / (double)timed;
                    if (decodeAvg >= 5.0) {
                        LOGEV("decode: hardware decoder is slow this session (%.1f ms avg over the stream's first "
                              "%llu frames; usually about 2.3 ms)", decodeAvg, (unsigned long long)timed);
                    }
                }
                snprintf(pacing, sizeof(pacing),
                         "frames %s: %llu decoded, %llu new of %llu refreshes, %llu one-refresh repeats, %llu catch-up "
                         "drops, %llu replaced/overflow, %llu flagged damaged, %.2f waiting avg; %s",
                         paceMode == MLXR_PACE_NEWEST ? "newest" : paceMode == MLXR_PACE_SMOOTH ? "paced" : "paced low latency",
                         (unsigned long long)(hs.frames - pacePrev.frames),
                         (unsigned long long)(hs.shown - pacePrev.shown), (unsigned long long)refr,
                         (unsigned long long)(hs.holes - pacePrev.holes),
                         (unsigned long long)(hs.catchUpDrops - pacePrev.catchUpDrops),
                         (unsigned long long)(hs.skipped - pacePrev.skipped),
                         (unsigned long long)(hs.corrupt - pacePrev.corrupt),
                         refr ? (double)(hs.queuedSum - pacePrev.queuedSum) / (double)refr : 0.0, stages);
                pacePrev = hs;
            }
            if (atomic_load(&g_streaming)) {
                LOGEV("xr: latency: %spointer %d moves (%.0f/s), sent %.1f ms after xrWaitFrame returned (max %.1f), "
                      "poses %.0f ms before display, smoothing lag %.0f ms (%.1f px) while moving (%d frames); "
                      "decoder submit to photons %.0f ms avg (max %.0f) over %d frames, of which taken to photons %.1f ms "
                      "(max %.1f), taken %.1f ms after xrWaitFrame returned (max %.1f)",
                      pacing, latMoves, latMoves / (t - lastStats), latMoves ? latSendNsSum / 1e6 / latMoves : 0.0,
                      latSendNsMax / 1e6, latLeadN ? latLeadNsSum / 1e6 / latLeadN : 0.0,
                      ctx->ptrLagSamples ? ctx->ptrLagMsSum / ctx->ptrLagSamples : 0.0,
                      ctx->ptrLagSamples ? ctx->ptrLagPxSum / ctx->ptrLagSamples : 0.0, ctx->ptrLagSamples,
                      latVidN ? latVidNsSum / 1e6 / latVidN : 0.0, latVidNsMax / 1e6, latVidN,
                      latVidN ? latShowNsSum / 1e6 / latVidN : 0.0, latShowNsMax / 1e6,
                      latVidN ? latTakeNsSum / 1e6 / latVidN : 0.0, latTakeNsMax / 1e6);
                if (appLat[0]) LOGEV("xr: latency (stream): %s", appLat);
            }
            latMoves = latLeadN = latVidN = 0;
            latSendNsSum = latSendNsMax = latLeadNsSum = latVidNsSum = latVidNsMax = 0;
            latShowNsSum = latShowNsMax = latTakeNsSum = latTakeNsMax = 0;
            ctx->ptrLagMsSum = ctx->ptrLagPxSum = 0.0;
            ctx->ptrLagSamples = 0;
            endNsSum = endNsMax = 0;
            framesWindow = videoWindow = 0;
            lastStats = t;
        }
    }
    flatwin_set_idle_input(NULL, NULL);   // native (lane fullkb): what it held is let go
    inputLetGo(&host);
    g_vrInputCtx = NULL;
    rc = 0;
    // Native (lane flatvr-140): the session ended for a switch to the flat window (a quit asked meanwhile wins)
    if (atomic_load(&g_switchTo) == XR_APP_SWITCH_FLAT && !atomic_load(&g_quit)) rc = XR_APP_SWITCH_FLAT;
    LOGEV("session ended after %llu frames", (unsigned long long)frames);

fail:;
    // Native (lane flatvr-140): in a run that can switch, the device, the passes and the picture's source stay for
    // the next presenter (xr_core_shutdown at the end of the process). Only this session's own things go.
    int keepCore = g_core.made && vk.device == g_core.vk.device;
    if (vk.device) {
        vkDeviceWaitIdle(vk.device);
        // M6: the stage thread joined and the model stopped before anything
        // they read goes
        xrDepthDestroy(ctx);
        xrWorldDestroy(ctx);
        if (!keepCore) hwDestroy(&vk, &vd);
        // Native (lane flatvr-140): the imports kept, the frames the GPU is done with go back to the decoder now,
        // not only when the next presenter polls (the switch in between may take seconds)
        else if (vd.imp) mlxr_vkimp_poll(vd.imp);
    }
    // Native (lane decoder-recovery): a stop waiting in xr_app_release_video is answered only once the imports
    // are gone (hwDestroy above), so the decoder cannot be closed under them. Native (lane flatvr-140): with the
    // imports kept, the loop stays "running" for such a stop: the next presenter, the switch in between
    // (xr_core_service) or xr_core_shutdown answers it.
    if (!keepCore) {
        pthread_mutex_lock(&g_reqLock);
        g_running = 0;
        g_releaseDone = g_releaseSerial;
        pthread_cond_broadcast(&g_reqDone);
        pthread_mutex_unlock(&g_reqLock);
    }
    if (vk.device) {
        if (!keepCore) freeSwPlanes(&vk, &vd);
        freeVideoSwapchain(ctx, &vd);
        curveDestroy(ctx, &curve);
        superDestroy(ctx, &ss);
        xrPanelsDestroy(ctx);
        xrKeyboardStop(ctx);   // native (1.6.0)
        xrAtlasDestroy(ctx);
        if (ctx->passthroughSwapchain) xrDestroySwapchain(ctx->passthroughSwapchain);
        if (!keepCore && passes) mlxr_passes_destroy(passes);
        if (!keepCore && vd.timeline) vkDestroySemaphore(vk.device, vd.timeline, NULL);
        for (int i = 0; i < XR_FRAMES_MAX; i++) {
            if (slots[i].fence) vkDestroyFence(vk.device, slots[i].fence, NULL);
            if (slots[i].pool) vkDestroyCommandPool(vk.device, slots[i].pool, NULL);
        }
        // Native (lane fif-sync): the backdrop's command buffers went with the first slot's pool
        memset(g_backdropCmd, 0, sizeof(g_backdropCmd));
        g_backdropPool = VK_NULL_HANDLE;
    }
    g_timelineValue = NULL;
    clickStop();
    destroyXrInput(ctx);
    if (ctx->viewSpace) xrDestroySpace(ctx->viewSpace);
    if (ctx->localSpace) xrDestroySpace(ctx->localSpace);
    perfClose(&host);
    summaryEnd(&host, nowNs());
    diagEnd();   // native (lane diag-160)
    sysSamplerStop(host.sampler);   // before the heat sensor it reads
    heatSensorClose(&host.heat);
    xrMetricsStop(ctx);
    xrAuxButtonRelease(ctx, "the session ended");   // native (lane a11y-2)
    if (ctx->session) xrDestroySession(ctx->session);
    if (ctx->instance) xrDestroyInstance(ctx->instance);
    if (keepCore) {
        // The picture's source side of Video, its XR swapchain fields cleared (freeVideoSwapchain above)
        vd.swapchain = XR_NULL_HANDLE;
        vd.count = 0;
        memset(vd.images, 0, sizeof(vd.images));
        memset(vd.views, 0, sizeof(vd.views));
        vd.width = vd.height = vd.picW = vd.picH = 0;
        vd.draws = 0;
        g_core.vd = vd;
        if (passes) g_core.passes = passes;
        LOGEV("flatvr: VR presenter down, device kept (imports %s, held frame %s)", vd.imp ? "kept" : "none",
              vd.heldValid ? "kept" : "none");
    }
    else {
        xr_vk_destroy(&vk);
    }
    g_padStartOver = padStartKept(&ctx->padStart, ctx->padMode);
    free(ctx);
    return rc;
}

// ---- native (lane flatvr-140): the flat presenter -------------------------------------------
#include "xr_flat_run.inc"
