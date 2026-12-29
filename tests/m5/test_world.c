// Moonlight XR Native, tests/m5: the room, the glow and the models on the
// Frame's GPU through the ported code, headless. Groups:
//   leaks   rooms switched round and round through prepareRoom and the
//           loader thread (and a switch abandoned mid load): every Vulkan
//           image, view, buffer, allocation and command pool counted (the
//           create/destroy calls are wrapped here), steady from one round to
//           the next and back to the start once the world is destroyed
//   timing  GPU time of each pass at the Frame's recommended eye size
//           (1728 x 1728 a eye), from timestamps, median of 25
//   glow    the colour sample, the letterbox detection and the glow from a
//           letterboxed two colour picture; the redraw on a still picture
//   frame_models  the controller model loader: the Steam Frame's per-hand pair (native: textured
//                 .model preferred over painted .room)
//           (written here as tiny meshes) when both parse, each hand its own
//           range and not mirrored, else no model (lane fix-polish: no
//           generic controller); a corrupt pair is a failed load, not a crash
//   curve   the curved picture's image (UNORM since M5) gives the same bytes
//           through the panel pass as the flat picture; the M4 _SRGB image
//           did not
// GPLv3.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

#include "check.h"
#include "m5_gpu.h"
#include "xr_depth.h"
#include "xr_native.h"
#include "xr_pairlook.h"

// ---- Vulkan object counts (the libraries' calls bind to these) --------------------------

enum { OBJ_IMAGE, OBJ_VIEW, OBJ_BUFFER, OBJ_MEMORY, OBJ_POOL, OBJ_KINDS };
static long live[OBJ_KINDS];
static const char* const OBJ_NAMES[OBJ_KINDS] = { "images", "views", "buffers", "allocations", "command pools" };

#define NEXT(name) static PFN_##name next; if (!next) next = (PFN_##name)dlsym(RTLD_NEXT, #name)

VKAPI_ATTR VkResult VKAPI_CALL vkCreateImage(VkDevice d, const VkImageCreateInfo* i, const VkAllocationCallbacks* a,
                                             VkImage* o) {
    NEXT(vkCreateImage);
    VkResult r = next(d, i, a, o);
    if (r == VK_SUCCESS) live[OBJ_IMAGE]++;
    return r;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyImage(VkDevice d, VkImage o, const VkAllocationCallbacks* a) {
    NEXT(vkDestroyImage);
    if (o) live[OBJ_IMAGE]--;
    next(d, o, a);
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateImageView(VkDevice d, const VkImageViewCreateInfo* i,
                                                 const VkAllocationCallbacks* a, VkImageView* o) {
    NEXT(vkCreateImageView);
    VkResult r = next(d, i, a, o);
    if (r == VK_SUCCESS) live[OBJ_VIEW]++;
    return r;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyImageView(VkDevice d, VkImageView o, const VkAllocationCallbacks* a) {
    NEXT(vkDestroyImageView);
    if (o) live[OBJ_VIEW]--;
    next(d, o, a);
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateBuffer(VkDevice d, const VkBufferCreateInfo* i, const VkAllocationCallbacks* a,
                                              VkBuffer* o) {
    NEXT(vkCreateBuffer);
    VkResult r = next(d, i, a, o);
    if (r == VK_SUCCESS) live[OBJ_BUFFER]++;
    return r;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyBuffer(VkDevice d, VkBuffer o, const VkAllocationCallbacks* a) {
    NEXT(vkDestroyBuffer);
    if (o) live[OBJ_BUFFER]--;
    next(d, o, a);
}
VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo* i,
                                                const VkAllocationCallbacks* a, VkDeviceMemory* o) {
    NEXT(vkAllocateMemory);
    VkResult r = next(d, i, a, o);
    if (r == VK_SUCCESS) live[OBJ_MEMORY]++;
    return r;
}
VKAPI_ATTR void VKAPI_CALL vkFreeMemory(VkDevice d, VkDeviceMemory o, const VkAllocationCallbacks* a) {
    NEXT(vkFreeMemory);
    if (o) live[OBJ_MEMORY]--;
    next(d, o, a);
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateCommandPool(VkDevice d, const VkCommandPoolCreateInfo* i,
                                                   const VkAllocationCallbacks* a, VkCommandPool* o) {
    NEXT(vkCreateCommandPool);
    VkResult r = next(d, i, a, o);
    if (r == VK_SUCCESS) live[OBJ_POOL]++;
    return r;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyCommandPool(VkDevice d, VkCommandPool o, const VkAllocationCallbacks* a) {
    NEXT(vkDestroyCommandPool);
    if (o) live[OBJ_POOL]--;
    next(d, o, a);
}

static void counts(long* out) {
    memcpy(out, live, sizeof(live));
}

static int sameCounts(const long* a, const long* b, const char* what) {
    int same = 1;
    for (int k = 0; k < OBJ_KINDS; k++) {
        if (a[k] != b[k]) {
            fprintf(stderr, "  %s: %s %ld -> %ld\n", what, OBJ_NAMES[k], a[k], b[k]);
            same = 0;
        }
    }
    return same;
}

static void printCounts(const char* what, const long* c) {
    printf("  %-40s images %ld, views %ld, buffers %ld, allocations %ld, command pools %ld\n", what, c[0], c[1], c[2],
           c[3], c[4]);
}

// ---- shared ---------------------------------------------------------------------------

static M5Gpu g;

// A time budget: failed on the Frame's GPU, printed only with MLXR_SOFT_GPU=1
// (lavapipe in CI draws on the CPU, so its times say nothing of the Frame's)
#define CHECK_BUDGET(cond) do { \
        if (m5_soft_gpu()) { \
            if (!(cond)) printf("  over budget (MLXR_SOFT_GPU=1, not failed): %s\n", #cond); \
        } \
        else CHECK(cond); \
    } while (0)

static XrCtx* newCtx(void) {
    XrCtx* c = calloc(1, sizeof(XrCtx));
    xrCtxDefaults(c, 1920, 1080, 60);
    Settings st;
    settings_defaults(&st);
    xrApplySettings(c, &st);
    m5_ctx_gpu(&g, c);
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    c->shouldRender = 1;
    return c;
}

typedef struct {
    M5Image colour, depth;
    int eyeW, eyeH;
    XrView views[2];
    double meanLuma;
    // Native (lane eye-swapchains): an image per eye (as the session's
    // swapchains) instead of colour side by side; depth eyeW x eyeH then
    int perEye;
    M5Image eye[2];
} RoomShot;

// Where a shot is drawn, its images moved to COLOR_ATTACHMENT (and the depth)
static XrEyeTargets shotTargets(RoomShot* r, VkCommandBuffer cmd) {
    XrEyeTargets t;
    if (r->perEye) {
        VkImage im[2] = { r->eye[0].img.image, r->eye[1].img.image };
        VkImageView v[2] = { r->eye[0].img.view, r->eye[1].img.view };
        t = xrEyesPerImage(im, v, VK_FORMAT_R8G8B8A8_SRGB, r->eyeW, r->eyeH);
    }
    else {
        t = xrEyesSideBySide(r->colour.img.image, r->colour.img.view, VK_FORMAT_R8G8B8A8_SRGB, r->eyeW, r->eyeH);
    }
    for (int e = 0; e < (r->perEye ? 2 : 1); e++) {
        mlxr_barrier(cmd, t.image[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    if (r->depth.img.image != VK_NULL_HANDLE) {
        mlxr_barrier(cmd, r->depth.img.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        t.depthImage = r->depth.img.image;
        t.depthView = r->depth.img.view;
    }
    return t;
}

static void drawRoomBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    RoomShot* r = user;
    XrEyeTargets t = shotTargets(r, cmd);
    xrRoomRecord(ctx, cmd, &t, r->views);
}

// ---- leaks ------------------------------------------------------------------------------

static void untilBuilt(XrCtx* c, int style, RoomShot* shot) {
    for (int f = 0; f < 30; f++) {
        m5_frame(&g, c, NULL, NULL);
        if (style == 0 || (c->roomBuiltStyle == style && xrRoomResident(c) == style)) {
            break;
        }
        xrRoomWaitLoader(c);
    }
    CHECK(roomEffective(c) == 0 || c->roomBuiltStyle == style);
    if (style > 0 && shot != NULL) {
        m5_frame(&g, c, drawRoomBody, shot);
        uint8_t* px = malloc((size_t)shot->eyeW * 2 * shot->eyeH * 4);
        m5_readback(&g, shot->colour.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, shot->eyeW * 2, shot->eyeH,
                    px);
        double sum = 0;
        for (int i = 0; i < shot->eyeW * 2 * shot->eyeH; i++) sum += px[i * 4] + px[i * 4 + 1] + px[i * 4 + 2];
        shot->meanLuma = sum / (3.0 * shot->eyeW * 2 * shot->eyeH);
        free(px);
        CHECK(shot->meanLuma > 2.0); // something drawn, not the clear alone
    }
}

static void leaksGroup(void) {
    long pre[OBJ_KINDS], base[OBJ_KINDS], round[3][OBJ_KINDS], after[OBJ_KINDS];
    counts(pre);
    XrCtx* c = newCtx();
    RoomShot shot;
    memset(&shot, 0, sizeof(shot));
    shot.eyeW = shot.eyeH = 256;
    m5_image(&g, c, &shot.colour, 512, 256, VK_FORMAT_R8G8B8A8_SRGB,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &shot.depth, 512, 256, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_DEPTH_BIT);
    shot.views[0] = m5_view(90.0f, 256, 256, -0.032f);
    shot.views[1] = m5_view(90.0f, 256, 256, 0.032f);
    long withShot[OBJ_KINDS];
    counts(withShot);
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->ambiReady);
    counts(base);
    printCounts("before any room", base);
    const int cells[] = { ENV_CELL_HOME_THEATER, ENV_CELL_GRAND_CINEMA, ENV_CELL_SYNTHWAVE, ENV_CELL_VOID,
                          ENV_CELL_PASSTHROUGH };
    double luma[4] = { 0 };
    for (int r = 0; r < 3; r++) {
        for (unsigned i = 0; i < sizeof(cells) / sizeof(cells[0]); i++) {
            xrSetEnvironment(c, cells[i]);
            c->passthrough = cells[i] == ENV_CELL_PASSTHROUGH;
            int style = roomStyleForCell(cells[i]);
            untilBuilt(c, style, &shot);
            if (style > 0) luma[style] = shot.meanLuma;
        }
        counts(round[r]);
        char what[48];
        snprintf(what, sizeof(what), "after round %d (synthwave resident)", r + 1);
        printCounts(what, round[r]);
    }
    printf("  mean brightness of each room drawn (0..255): theater %.1f, cinema %.1f, synthwave %.1f\n", luma[1],
           luma[2], luma[3]);
    CHECK(sameCounts(round[0], round[1], "round 1 -> 2"));
    CHECK(sameCounts(round[1], round[2], "round 2 -> 3"));
    int retired = xrRoomsRetired(c);
    printf("  rooms freed %d, waiting %d\n", retired / 100, retired % 100);
    CHECK(retired / 100 >= 8 && retired % 100 == 0);

    // A room asked for and abandoned for the resident one mid load: the one
    // read is dropped without ever reaching the GPU
    xrSetEnvironment(c, ENV_CELL_SYNTHWAVE);
    untilBuilt(c, ROOM_STYLE_SYNTHWAVE, NULL);
    long before[OBJ_KINDS];
    counts(before);
    xrSetEnvironment(c, ENV_CELL_HOME_THEATER);
    m5_frame(&g, c, NULL, NULL); // asks for the theater
    xrSetEnvironment(c, ENV_CELL_SYNTHWAVE);
    xrRoomWaitLoader(c);         // the theater arrives, unwanted
    m5_frame(&g, c, NULL, NULL);
    CHECK(xrRoomResident(c) == ROOM_STYLE_SYNTHWAVE && c->roomBuiltStyle == ROOM_STYLE_SYNTHWAVE);
    counts(after);
    CHECK(sameCounts(before, after, "abandoned load"));

    // A rescale (upstream's scale property) rebuilds the vertex buffer and
    // frees its staging once the GPU is done
    c->roomScaleOverride = 1.5f;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->room != NULL && fabsf(c->room->scale - 1.5f) < 1e-4f);
    m5_frame(&g, c, NULL, NULL);
    counts(after);
    CHECK(sameCounts(before, after, "rescale"));
    c->roomScaleOverride = -1.0f;
    m5_frame(&g, c, NULL, NULL);

    // The controller model, loaded once the switch is on
    c->modelOn = 1;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->modelReady && c->model != NULL);
    m5_frame(&g, c, NULL, NULL);

    m5_image_free(c, &shot.colour);
    m5_image_free(c, &shot.depth);
    xrWorldDestroy(c);
    counts(after);
    printCounts("after the world is destroyed", after);
    CHECK(sameCounts(pre, after, "destroyed"));
    free(c);
    (void)withShot;
}

// ---- timing -----------------------------------------------------------------------------

typedef struct {
    VkQueryPool q;
    double tickNs;
} Timer;

static int cmpd(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : x > y;
}

typedef void (*PassFn)(XrCtx* ctx, VkCommandBuffer cmd, void* user);

static double timePass(XrCtx* c, Timer* t, PassFn fn, void* user) {
    double ms[25];
    for (int i = 0; i < 27; i++) {
        VkCommandBuffer cmd = m5_begin(&g);
        c->frameCmd = cmd;
        vkCmdResetQueryPool(cmd, t->q, 0, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, t->q, 0);
        fn(c, cmd, user);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, t->q, 1);
        c->frameCmd = VK_NULL_HANDLE;
        m5_submit(&g, cmd, NULL, 0);
        uint64_t ticks[2];
        vkGetQueryPoolResults(g.vk.device, t->q, 0, 2, sizeof(ticks), ticks, 8,
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        if (i >= 2) ms[i - 2] = (ticks[1] - ticks[0]) * t->tickNs / 1e6; // two warm ups
    }
    qsort(ms, 25, sizeof(double), cmpd);
    return ms[12];
}

static void modelsBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    RoomShot* r = user;
    XrEyeTargets t = shotTargets(r, cmd);
    xrModelRecord(ctx, cmd, &t, r->views);
}

static M5Video video;

static void glowBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    (void)cmd;
    (void)user;
    xrWorldVideoFrame(ctx, &video.video);
}

typedef struct {
    M5Image target;
    M5Image src;
    int w, h;
} WarpShot;

static void warpBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    WarpShot* ws = user;
    mlxr_barrier(cmd, ws->target.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    MlxrTarget t;
    memset(&t, 0, sizeof(t));
    t.view = ws->target.img.view;
    t.format = ws->target.img.format;
    t.rect.extent = (VkExtent2D){ (uint32_t)ws->w, (uint32_t)ws->h };
    MlxrWarpParams w;
    memset(&w, 0, sizeof(w));
    w.video = video.video;
    w.convergence = 0.5f;
    w.srcInset = 0.5f / 1920.0f;
    w.edgeFade = 16.0f / 1920.0f;
    w.tint[0] = w.tint[1] = w.tint[2] = 1.0f;
    w.sharpen = 0.8f; // the Picture tab's default, Quality
    mlxr_pass_warp(ctx->passes, cmd, &t, &w);
}

typedef struct {
    RoomShot* shot;
    VkImageView src;
} CurveShot;

static void curveBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    CurveShot* cs = user;
    RoomShot* r = cs->shot;
    XrEyeTargets tg = shotTargets(r, cmd);
    tg.clear = 1;
    // The glow then the picture, as curveRecord draws them
    ctx->screenPose.orientation.w = 1.0f;
    ctx->screenPose.position.z = -2.5f;
    ctx->screenWidth = 3.0f;
    ctx->screenRadius = 4.0f;
    xrWorldCurvedGlow(ctx, &tg, r->views);
    tg.clear = 0;
    xrEyesBarrier(cmd, &tg);
    MlxrPanelParams pp;
    memset(&pp, 0, sizeof(pp));
    pp.src = cs->src;
    pp.width = 3.0f;
    pp.height = 3.0f * 9.0f / 16.0f;
    pp.radius = 4.0f;
    pp.segments = 96;
    pp.color[0] = pp.color[1] = pp.color[2] = pp.color[3] = 1.0f;
    for (int e = 0; e < 2; e++) {
        xrCurveMvp(r->views[e].fov, r->views[e].pose, ctx->screenPose, pp.mvp[e]);
        pp.uvRect[e][2] = pp.uvRect[e][3] = 1.0f;
    }
    xrEyesPanel(ctx, cmd, &tg, &pp, NULL);
}

static void twoColour(float u, float v, float out[3]);

static void timingGroup(void) {
    XrCtx* c = newCtx();
    Timer t;
    VkQueryPoolCreateInfo qi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = 2;
    vkCreateQueryPool(g.vk.device, &qi, NULL, &t.q);
    t.tickNs = g.props.limits.timestampPeriod;
    m5_frame(&g, c, NULL, NULL);
    m5_video(&g, c, &video, 1920, 1080, twoColour);

    int eyeW, eyeH;
    worldEyeSize(c, &eyeW, &eyeH);
    CHECK(eyeW == 1728 && eyeH == 1728);
    RoomShot shot;
    memset(&shot, 0, sizeof(shot));
    shot.eyeW = eyeW;
    shot.eyeH = eyeH;
    m5_image(&g, c, &shot.colour, eyeW * 2, eyeH, VK_FORMAT_R8G8B8A8_SRGB,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &shot.depth, eyeW * 2, eyeH, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_DEPTH_BIT);
    // The Frame's own field of view is about 100 degrees across a eye
    shot.views[0] = m5_view(100.0f, eyeW, eyeH, -0.032f);
    shot.views[1] = m5_view(100.0f, eyeW, eyeH, 0.032f);
    printf("GPU time a pass, median of 25 (Turnip Adreno 750, no compositor running):\n");

    // The glow chain at 1080p (the colour sample, the edge, the glow; the
    // letterbox detector's draw and copy every 30th frame)
    c->ambilightOn = 1;
    double glowMs = timePass(c, &t, glowBody, NULL);
    printf("  colour sample + glow edge + glow (1920x1080 in)        %.3f ms\n", glowMs);
    // The picture's warp, for scale: 1080p with Quality sharpening
    WarpShot ws;
    memset(&ws, 0, sizeof(ws));
    ws.w = 1920;
    ws.h = 1080;
    m5_image(&g, c, &ws.target, 1920, 1080, VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_COLOR_BIT);
    double warpMs = timePass(c, &t, warpBody, &ws);
    printf("  warp 1920x1080, Quality sharpen (for comparison)        %.3f ms\n", warpMs);
    c->ambiSeeded = 1;
    c->roomLightOn = 1;
    const char* names[4] = { "", "home theater", "grand cinema", "synthwave" };
    for (int st = ROOM_STYLE_FIRST; st <= ROOM_STYLE_LAST; st++) {
        xrSetEnvironment(c, roomCellForStyle(st));
        untilBuilt(c, st, NULL);
        double ms = timePass(c, &t, drawRoomBody, &shot);
        printf("  room %-13s 2 x %dx%d, lit, ASTC atlas         %.3f ms\n", names[st], eyeW, eyeH, ms);
        CHECK_BUDGET(ms < 8.0);
    }
    // Native: one projection layer a frame draws the room into the 3D
    // picture's image, at the picture's eye size (2640 at the Frame's 90 Hz
    // recommendation), so the room's own cost at that size
    {
        RoomShot big;
        memset(&big, 0, sizeof(big));
        big.eyeW = big.eyeH = 2640;
        m5_image(&g, c, &big.colour, big.eyeW * 2, big.eyeH, VK_FORMAT_R8G8B8A8_SRGB,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        m5_image(&g, c, &big.depth, big.eyeW * 2, big.eyeH, VK_FORMAT_D32_SFLOAT,
                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        big.views[0] = m5_view(100.0f, big.eyeW, big.eyeH, -0.032f);
        big.views[1] = m5_view(100.0f, big.eyeW, big.eyeH, 0.032f);
        for (int st = ROOM_STYLE_FIRST; st <= ROOM_STYLE_LAST; st++) {
            xrSetEnvironment(c, roomCellForStyle(st));
            untilBuilt(c, st, NULL);
            double ms = timePass(c, &t, drawRoomBody, &big);
            printf("  room %-13s 2 x 2640x2640 (in the picture's layer) %.3f ms\n", names[st], ms);
            CHECK_BUDGET(ms < 8.0);
        }
        m5_image_free(c, &big.colour);
        m5_image_free(c, &big.depth);
    }
    c->modelOn = 1;
    m5_frame(&g, c, NULL, NULL);
    c->modelShown[0] = c->modelShown[1] = 1;
    Vec3 ax = { 1, 0, 0 };
    c->modelGrip[0] = (XrPosef){ axisAngleQuat(ax, -0.5f), { -0.18f, -0.22f, -0.45f } };
    c->modelGrip[1] = (XrPosef){ axisAngleQuat(ax, -0.5f), { 0.20f, -0.20f, -0.50f } };
    double modelMs = timePass(c, &t, modelsBody, &shot);
    printf("  controller models, both hands, 2 x %dx%d              %.3f ms\n", eyeW, eyeH, modelMs);
    CHECK_BUDGET(modelMs < 4.0);
    // The curved picture's layer with the glow drawn into it
    WarpShot pic;
    memset(&pic, 0, sizeof(pic));
    m5_image(&g, c, &pic.target, 1920, 1080, VK_FORMAT_R8G8B8A8_UNORM,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    CurveShot cs = { &shot, pic.target.img.view };
    {
        VkCommandBuffer cmd = m5_begin(&g);
        c->frameCmd = cmd;
        pic.w = 1920;
        pic.h = 1080;
        warpBody(c, cmd, &pic);
        mlxr_barrier(cmd, pic.target.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        c->frameCmd = VK_NULL_HANDLE;
        m5_submit(&g, cmd, NULL, 0);
    }
    double curveMs = timePass(c, &t, curveBody, &cs);
    printf("  curved picture + curved glow, 2 x %dx%d               %.3f ms\n", eyeW, eyeH, curveMs);
    m5_image_free(c, &pic.target);
    m5_image_free(c, &ws.target);
    m5_image_free(c, &shot.colour);
    m5_image_free(c, &shot.depth);
    m5_video_free(c, &video);
    vkDestroyQueryPool(g.vk.device, t.q, NULL);
    xrWorldDestroy(c);
    free(c);
}

// ---- glow ---------------------------------------------------------------------------------

// Red left, blue right, black bars over the top and bottom 15%
static void twoColour(float u, float v, float out[3]) {
    int bar = v < 0.15f || v > 0.85f;
    out[0] = bar ? 0.0f : (u < 0.5f ? 0.85f : 0.10f);
    out[1] = bar ? 0.0f : 0.10f;
    out[2] = bar ? 0.0f : (u < 0.5f ? 0.10f : 0.85f);
}

static void dark(float u, float v, float out[3]) {
    (void)u;
    (void)v;
    out[0] = out[1] = out[2] = 0.01f;
}

static int64_t backClock;

static int64_t fixedClock(void) {
    return backClock;
}

static float halfFloat(uint16_t h) {
    int e = (h >> 10) & 31;
    float m = (float)(h & 1023) / 1024.0f;
    return e ? ldexpf(1.0f + m, e - 15) : ldexpf(m, -14);
}

// ---- the notice that a picture is a pair (lane detect-160) ----------------------------------------------------

// A side by side pair of discs over stripes, moved by pairPhase: each disc a little to one side in the other eye
static float pairPhase;
static int pairFlat;

static void sidePair(float u, float v, float out[3]) {
    int right = u >= 0.5f;
    float x = pairFlat ? u : right ? u * 2.0f - 1.0f : u * 2.0f, y = v;
    float eye = pairFlat ? 0.0f : right ? 0.008f : -0.008f;
    float c = 0.35f + 0.25f * sinf(x * 23.0f + y * 9.0f + pairPhase) * cosf(y * 13.0f - x * 7.0f);
    for (int i = 0; i < 4; i++) {
        float dx = x - eye * (float)(i + 1) - 0.2f - 0.2f * (float)i - 0.05f * sinf(pairPhase + (float)i);
        float dy = (y - 0.3f - 0.4f * (float)(i % 2)) * 0.6f;
        if (dx * dx + dy * dy < 0.006f) c = 0.2f + 0.25f * (float)((i * 3) % 4);
    }
    out[0] = out[1] = out[2] = c;
}

static M5Video pairPictures[8];

// Seconds of the stream at 10 frames a second, another picture every one of them. How often the copy was asked for.
static int pairSeconds(XrCtx* c, int seconds) {
    int asked = 0;
    for (int f = 0; f < seconds * 10; f++) {
        backClock += 100000000LL;
        video = pairPictures[(f / 10) % 8];
        uint64_t before = c->ambiDetectSerial;
        m5_frame(&g, c, glowBody, NULL);
        asked += c->ambiDetectSerial != before;
    }
    return asked;
}

static void pairStart(XrCtx* c, Settings* s, const char* app, int profile) {
    xrStream3dStart(s, app, profile);
    xrStream3dFrame(c, s);
    noticeInit(&c->notices);
}

// The notice's second line names what to do for the size of the pair, with every row it takes: Full-size SBS is greyed
// on the Settings page until 3D source is the pair's
static void pairNoticeWords(XrCtx* c) {
    static const struct { int kind, w, h, fullSet, button; const char* text; const char* more; } CASES[] = {
        { STEREO_SOURCE_SBS, 1920, 1080, 0, 1, "This picture looks like SBS 3D",
          "To see it in 3D, hold the bar's 3D button and pick SBS." },
        { STEREO_SOURCE_TB, 1920, 1080, 0, 0, "This picture looks like Top-bottom 3D",
          "To see it in 3D, set 3D source to Top-bottom on the 3D tab." },
        { STEREO_SOURCE_SBS, 3840, 1080, 0, 1, "This picture looks like SBS 3D",
          "On the Settings page, turn on 3D, set 3D source to SBS and turn on Full-size SBS." },
        { STEREO_SOURCE_TB, 1920, 2160, 0, 1, "This picture looks like Top-bottom 3D",
          "On the Settings page, turn on 3D, set 3D source to Top-bottom and turn on Full-size SBS." },
        { STEREO_SOURCE_SBS, 3840, 1080, 1, 1, "This picture looks like SBS 3D",
          "To see it in 3D, hold the bar's 3D button and pick SBS." },
        { STEREO_SOURCE_SBS, 1920, 1080, 1, 1, "This picture looks like SBS 3D",
          "On the Settings page, turn on 3D, set 3D source to SBS and turn off Full-size SBS." },
    };
    int fw = c->frameWidth, fh = c->frameHeight, set = c->sbsFullSet, button = c->stereoButtonReady;
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        char text[96], more[192];
        c->frameWidth = CASES[i].w;
        c->frameHeight = CASES[i].h;
        c->sbsFullSet = CASES[i].fullSet;
        c->stereoButtonReady = CASES[i].button;
        xrPairNoticeText(c, CASES[i].kind, text, sizeof(text), more, sizeof(more));
        CHECK(!strcmp(text, CASES[i].text));
        CHECK(!strcmp(more, CASES[i].more));
    }
    c->frameWidth = fw;
    c->frameHeight = fh;
    c->sbsFullSet = set;
    c->stereoButtonReady = button;
}

static void pairNoticeGroup(void) {
    int64_t (*keptClock)(void) = xrBacklightClock;
    M5Video kept = video;
    XrCtx* c = newCtx();
    m5_frame(&g, c, NULL, NULL);
    for (int i = 0; i < 8; i++) {
        pairPhase = 0.9f * (float)i;
        m5_video(&g, c, &pairPictures[i], 640, 360, sidePair);
    }
    backClock = 1000000000LL;
    xrBacklightClock = fixedClock;
    Settings s;
    settings_defaults(&s);
    s.stereo = 0;
    xrDepthConfigure(c, &s);
    c->ambilightOn = 0;
    c->frameWidth = 640;
    c->frameHeight = 360;
    pairNoticeWords(c);
    // Off, as it comes: nothing is drawn or read back
    pairStart(c, &s, "Desktop", 0);
    CHECK(pairSeconds(c, 20) == 0 && c->notices.count == 0);
    // On: a copy every two seconds, said at the fourth, then nothing more
    s.pair_notice = 1;
    pairStart(c, &s, "Desktop", 0);
    int asked = pairSeconds(c, 20);
    printf("  a pair for 20 s: %d copies, %d notices\n", asked, c->notices.count);
    CHECK(asked == PAIR_LOOK_AGREE && c->notices.count == 1);
    CHECK(pairSeconds(c, 120) == 0);
    // The same stream through a new context (the flat window's turn): not again
    noticeInit(&c->notices);
    xrStream3dFrame(c, &s);
    CHECK(pairSeconds(c, 20) == 0 && c->notices.count == 0);
    // Not with a tag, a profile, a source picked in the headset, the 3D on, the notices off, or a source in the app's look
    pairStart(c, &s, "Film [HSBS]", 0);
    CHECK(pairSeconds(c, 5) == 0);
    pairStart(c, &s, "Desktop", 1);
    CHECK(pairSeconds(c, 5) == 0);
    pairStart(c, &s, "Desktop", 0);
    CHECK(xrDepthSetSource(c, c->stereoSource) == 0);   // the one it has: a pick all the same
    CHECK(pairSeconds(c, 5) == 0);
    pairStart(c, &s, "Desktop", 0);
    c->stereoLive = 1;
    CHECK(pairSeconds(c, 5) == 0);
    c->stereoLive = 0;
    c->notices.level = NOTICES_OFF;
    CHECK(pairSeconds(c, 5) == 0);
    c->notices.level = NOTICES_ALL;
    s.looks[0].hash = s.look_app = 0x123;
    s.look_count = 1;
    xrStream3dFrame(c, &s);
    CHECK(c->pairNotice == 1);   // a look with no 3D source in it
    s.looks[0].has = ~0u;
    xrStream3dFrame(c, &s);
    CHECK(c->pairNotice == 0 && pairSeconds(c, 5) == 0);
    s.look_app = 0;
    s.look_count = 0;
    xrStream3dFrame(c, &s);
    // With the glow on it goes by the letterbox detector's copy, one in 30 frames (3 s here), and asks for none
    c->ambilightOn = 1;
    c->ambiBarCounter = 0;
    asked = pairSeconds(c, 13);
    CHECK(asked == 120 / AMBI_BAR_PERIOD && c->notices.count == 1);
    c->ambilightOn = 0;
    CHECK(c->ambiBarApplied[AMBI_EDGE_TOP] == 0 && c->ambiBarApplied[AMBI_EDGE_LEFT] == 0);
    // A 2D picture: ten looks, then two a minute, and nothing said
    pairFlat = 1;
    for (int i = 0; i < 8; i++) {
        m5_video_free(c, &pairPictures[i]);
        pairPhase = 0.9f * (float)i;
        m5_video(&g, c, &pairPictures[i], 640, 360, sidePair);
    }
    pairFlat = 0;
    pairStart(c, &s, "Desktop", 0);
    asked = pairSeconds(c, 140);
    printf("  a 2D picture for 140 s: %d copies, %d notices\n", asked, c->notices.count);
    CHECK(asked >= PAIR_LOOK_FIRST && asked <= PAIR_LOOK_FIRST + 5 && c->notices.count == 0);
    xrStream3dEnd();
    for (int i = 0; i < 8; i++) m5_video_free(c, &pairPictures[i]);
    xrBacklightClock = keptClock;
    video = kept;
    xrWorldDestroy(c);
    free(c);
}

static void glowGroup(void) {
    int64_t (*keptClock)(void) = xrBacklightClock;
    XrCtx* c = newCtx();
    m5_frame(&g, c, NULL, NULL);
    m5_video(&g, c, &video, 1920, 1080, twoColour);
    c->ambilightOn = 1;
    c->ambiIntensity = 0.5f;
    c->glowSpread = GLOW_SPREAD_DEFAULT;
    // (a frame is 20 ms by the test's clock, so the zones are eased all the way to the cropped picture's)
    backClock = nowNs();
    xrBacklightClock = fixedClock;
    for (int f = 0; f < AMBI_BAR_PERIOD * (AMBI_BAR_APPLY + 6); f++) {
        backClock += 20000000LL;
        m5_frame(&g, c, glowBody, NULL);
    }
    printf("  bars applied: rows from the top %d, from the bottom %d, left %d, right %d; crop %.3f %.3f %.3f %.3f\n",
           c->ambiBarApplied[AMBI_EDGE_BOTTOM], c->ambiBarApplied[AMBI_EDGE_TOP], c->ambiBarApplied[AMBI_EDGE_LEFT],
           c->ambiBarApplied[AMBI_EDGE_RIGHT], c->ambiCrop[0], c->ambiCrop[1], c->ambiCrop[2], c->ambiCrop[3]);
    // 15% of 32 rows is 4.8: four whole rows of bar each end, no columns
    CHECK(c->ambiBarApplied[AMBI_EDGE_BOTTOM] >= 4 && c->ambiBarApplied[AMBI_EDGE_BOTTOM] <= 5);
    CHECK(c->ambiBarApplied[AMBI_EDGE_TOP] >= 4 && c->ambiBarApplied[AMBI_EDGE_TOP] <= 5);
    CHECK(c->ambiBarApplied[AMBI_EDGE_LEFT] == 0 && c->ambiBarApplied[AMBI_EDGE_RIGHT] == 0);
    CHECK(c->ambiCrop[3] < 0.8f && c->ambiCrop[3] > 0.6f);
    // (no room: no sample for its light)
    CHECK(c->glowRendered && c->glowDrawnOn && c->glowZonesSeeded && !c->ambiSeeded);

    uint8_t* glow = malloc(GLOW_TEX * GLOW_TEX * 8);
    m5_readback(&g, c->glowTexture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, GLOW_TEX, GLOW_TEX, glow);
    // Halfway down, a little in from each side: red on the left, blue on the
    // right, from the picture rather than its bars
    const uint8_t* l = glow + ((size_t)(GLOW_TEX / 2) * GLOW_TEX + GLOW_TEX / 10) * 4;
    const uint8_t* r = glow + ((size_t)(GLOW_TEX / 2) * GLOW_TEX + GLOW_TEX * 9 / 10) * 4;
    const uint8_t* top = glow + ((size_t)(GLOW_TEX / 10) * GLOW_TEX + GLOW_TEX / 4) * 4;
    printf("  glow at the left %d %d %d a %d, right %d %d %d a %d, top left quarter %d %d %d a %d\n", l[0], l[1], l[2],
           l[3], r[0], r[1], r[2], r[3], top[0], top[1], top[2], top[3]);
    CHECK(l[0] > 2 * l[2] && r[2] > 2 * r[0] && l[3] > 0 && r[3] > 0);
    // The top edge of the glow is lit from the picture's top row inside the
    // bars (red there), not black
    CHECK(top[0] > top[2]);

    // A still picture: the level moves, the glow is drawn again at it
    c->ambiIntensity = 0.9f;
    CHECK(glowStale(c));
    VkCommandBuffer cmd = m5_begin(&g);
    c->frameCmd = cmd;
    xrWorldStillFrame(c, &video.video);
    c->frameCmd = VK_NULL_HANDLE;
    m5_submit(&g, cmd, NULL, 0);
    CHECK(!glowStale(c) && c->glowDrawnLevel == 0.9f);
    uint8_t* brighter = malloc(GLOW_TEX * GLOW_TEX * 4);
    m5_readback(&g, c->glowTexture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, GLOW_TEX, GLOW_TEX, brighter);
    const uint8_t* l2 = brighter + ((size_t)(GLOW_TEX / 2) * GLOW_TEX + GLOW_TEX / 10) * 4;
    CHECK(l2[3] > l[3]);

    // Native (issue #7): the Backlight on the same letterboxed picture, from its own colours and shape
    c->ambiIntensity = 0.5f;
    c->glowSpread = GLOW_SPREAD_DEFAULT;
    CHECK(glowStale(c));
    backClock += 20000000LL;
    m5_frame(&g, c, glowBody, NULL);
    CHECK(c->glowZonesSeeded && !c->ambiSeeded && !glowStale(c));
    float sx = c->glowDrawnShape.scaleX, sy = c->glowDrawnShape.scaleY;
    CHECK(sx > 1.5f && sx < 1.6f && sy > sx);
    m5_readback(&g, c->glowTexture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, GLOW_TEX, GLOW_TEX, glow);
    // Just outside the screen: 3 % of its width left and right, 3 % of its height above the red and the blue half
    int bx = (int)((0.5f - 0.53f / sx) * GLOW_TEX), by = (int)((0.5f - 0.53f / sy) * GLOW_TEX);
    const uint8_t* bl = glow + ((size_t)(GLOW_TEX / 2) * GLOW_TEX + bx) * 4;
    const uint8_t* br = glow + ((size_t)(GLOW_TEX / 2) * GLOW_TEX + GLOW_TEX - 1 - bx) * 4;
    const uint8_t* bt = glow + ((size_t)by * GLOW_TEX + GLOW_TEX * 2 / 5) * 4;
    const uint8_t* bo = glow + ((size_t)by * GLOW_TEX + GLOW_TEX * 3 / 5) * 4;
    printf("  backlight left %d %d %d, right %d %d %d, above %d %d %d and %d %d %d\n", bl[0], bl[1], bl[2], br[0], br[1],
           br[2], bt[0], bt[1], bt[2], bo[0], bo[1], bo[2]);
    CHECK(bl[0] > 100 && bl[0] > 2 * bl[2] && br[2] > 100 && br[2] > 2 * br[0]);
    CHECK(bt[0] > 100 && bt[0] > 2 * bt[2] && bo[2] > 100 && bo[2] > 2 * bo[0]);
    // Another picture eases in: a frame 20 ms on takes 1 - exp(-20/150) of it. Frames closer than 13 ms take
    // none, and a picture that then stands still for 50 ms is taken the rest of the way from the held frame, at
    // most every 13 ms, and left alone once under a step of eight bits. The clock is the test's, so a slow
    // machine changes nothing
    M5Video other;
    memset(&other, 0, sizeof(other));
    m5_video(&g, c, &other, 1920, 1080, dark);
    M5Video kept = video;
    video = other;
    backClock += 1000000000LL;
    c->glowEasedNs = backClock - 20000000LL;
    m5_frame(&g, c, glowBody, NULL);
    CHECK_NEAR(c->glowUnsettled, exp(-20.0 / 150.0), 1e-4);
    m5_readback(&g, c->glowTexture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, GLOW_TEX, GLOW_TEX, glow);
    int part = bl[0], redraws = 0;
    int64_t eased = c->glowEasedNs;
    backClock += 6944444LL;
    m5_frame(&g, c, glowBody, NULL);
    // The next frame of a 144 Hz stream, which is also a whole new picture as far as the Backlight knows
    CHECK(c->glowEasedNs == eased && c->glowUnsettled == 1.0f && !glowStale(c));
    int64_t still = backClock;
    for (int f = 0; f < 288; f++) {
        backClock += 6944444LL;
        int stale = glowStale(c);
        CHECK(!stale || (backClock - still > 50000000LL && backClock - c->glowEasedNs >= BACKLIGHT_EVERY_NS));
        if (!stale) continue;
        redraws++;
        cmd = m5_begin(&g);
        c->frameCmd = cmd;
        xrWorldStillFrame(c, &video.video);
        c->frameCmd = VK_NULL_HANDLE;
        m5_submit(&g, cmd, NULL, 0);
    }
    m5_readback(&g, c->glowTexture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, GLOW_TEX, GLOW_TEX, glow);
    printf("  backlight into a dark picture: %d after one frame, %d settled, in %d redraws of the still picture\n", part,
           bl[0], redraws);
    // The first takes the 62.5 ms since the last ease, the others two display frames (13.9 ms) each, until a
    // twentieth of a percent is left: one, and 150 ms / 13.9 ms times log(exp(-62.5 / 150) / 0.0005)
    CHECK(redraws == 79);
    CHECK(part > 120 && bl[0] <= 6 && !glowStale(c));
    video = kept;
    m5_video_free(c, &other);
    // Native (issue #7): the room, the curve, the zoom and the spread switched while it runs, on a new frame and on
    // a picture that stands still. Each time the glow image is what was asked for,
    // lit at its edge and dark at its rim, and nothing is left stale
    backClock += 10000000000LL;
    static const int ROOMS[4] = { 0, ROOM_STYLE_FIRST, ROOM_STYLE_FIRST + 1, ROOM_STYLE_LAST };
    c->cylinderSupported = 1;
    int panels = 0;
    for (int n = 0; n < 96; n++) {
        int still = n % 3 == 2;
        c->roomOverride = ROOMS[(n / 2) % 4];
        c->roomGlow[c->roomOverride > 0 ? c->roomOverride : ROOM_STYLE_FIRST] = 1;
        c->panelCurve = (n / 5) % 2 ? 0.6f : 0.0f;
        c->zoomPct = (n / 7) % 2 ? 200 : 100;
        c->glowSpread = 10 + (n * 35) % 95;
        backClock += 20000000LL;
        if (still) {
            cmd = m5_begin(&g);
            c->frameCmd = cmd;
            if (glowStale(c)) xrWorldStillFrame(c, &video.video);
            c->frameCmd = VK_NULL_HANDLE;
            m5_submit(&g, cmd, NULL, 0);
        }
        else {
            m5_frame(&g, c, glowBody, NULL);
        }
        CHECK(!glowStale(c) && c->glowDrawnOn && c->glowDrawnShape.scaleX > 1.0f && c->glowDrawnShape.scaleY > 1.0f);
        // The room's light has its own sample, taken with the glow on or off, and only in a room
        CHECK(still || c->ambiSeeded == (roomEffective(c) > 0));
        // The image it goes up from: its own half floats on a curved picture, on a quad the swapchain's bytes
        int panel = xrPictureProjected(c) != 0;
        panels += panel;
        CHECK((xrGlowPanelSource(c) != VK_NULL_HANDLE) == panel && xrGlowForQuad(c) == !panel);
        m5_readback_bpp(&g, panel ? c->glowLightTexture.image : c->glowTexture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        GLOW_TEX, GLOW_TEX, panel ? 8 : 4, glow);
        int rim = 0, lit = 0;
        for (int y = 0; y < GLOW_TEX; y++) {
            for (int x = 0; x < GLOW_TEX; x++) {
                const uint8_t* px = glow + ((size_t)y * GLOW_TEX + x) * 4;
                const uint16_t* hf = (const uint16_t*)(const void*)glow + ((size_t)y * GLOW_TEX + x) * 4;
                int r = panel ? (int)(255.0f * halfFloat(hf[0])) : px[0], b = panel ? (int)(255.0f * halfFloat(hf[2])) : px[2];
                int gr = panel ? (int)(255.0f * halfFloat(hf[1])) : px[1];
                int m = r > b ? r : b;
                lit += m > (panel ? 10 : 60);   // (the half floats are the light's share of it, not its encoding)
                m = gr > m ? gr : m;
                if ((x == 0 || y == 0 || x == GLOW_TEX - 1 || y == GLOW_TEX - 1) && m > rim) rim = m;
            }
        }
        CHECK(rim <= 3);
        CHECK(lit > 500);
    }
    CHECK(panels > 1);
    // The stream's size changes under it: 32:9, so the glow takes its shape and its zones whole
    c->roomOverride = 0;
    c->panelCurve = 0.0f;
    c->zoomPct = 100;
    c->glowSpread = GLOW_SPREAD_DEFAULT;
    m5_frame(&g, c, glowBody, NULL);
    sx = c->glowDrawnShape.scaleX;
    sy = c->glowDrawnShape.scaleY;
    CHECK(c->glowDrawnShape.zonesAcross == 20);
    M5Video wide;
    memset(&wide, 0, sizeof(wide));
    m5_video(&g, c, &wide, 3840, 1080, twoColour);
    M5Video held = video;
    video = wide;
    int w0 = c->videoWidth, h0 = c->videoHeight;
    c->videoWidth = 3840;
    c->videoHeight = 1080;
    CHECK(glowStale(c));
    backClock += 1000000LL;   // sooner than the ease's turn: a new shape doesn't wait for it
    m5_frame(&g, c, glowBody, NULL);
    float wx = c->glowDrawnShape.scaleX, wy = c->glowDrawnShape.scaleY;
    CHECK(c->glowDrawnShape.zonesAcross == 25 && c->glowUnsettled == 0.0f && !glowStale(c));
    CHECK(wx == sx && wy > sy * 1.4f);
    const float pad = 1.0f - BACKLIGHT_PAD;
    CHECK(fabsf((wy * pad - 1.0f) * 1080.0f / 3840.0f - (wx * pad - 1.0f)) < 1e-4f);   // the same reach up as along
    c->videoWidth = w0;
    c->videoHeight = h0;
    video = held;
    m5_video_free(c, &wide);
    // The host is gone, and comes back: the first frame lands whole, from its own picture
    m5_frame(&g, c, glowBody, NULL);
    xrWorldVideoGone(c);
    CHECK(!c->glowZonesSeeded && !c->glowRendered && !c->glowDrawnOn && !xrBacklightSettling(c));
    backClock += 3000000000LL;
    m5_frame(&g, c, glowBody, NULL);
    CHECK(c->glowZonesSeeded && c->glowUnsettled == 0.0f && c->glowRendered && !glowStale(c));
    // The glow's own switch, off and on again
    c->ambilightOn = 0;
    m5_frame(&g, c, glowBody, NULL);
    CHECK(!c->glowZonesSeeded && !c->glowDrawnOn && !glowStale(c));
    c->ambilightOn = 1;
    CHECK(glowStale(c));
    m5_frame(&g, c, glowBody, NULL);
    CHECK(c->glowZonesSeeded && c->glowDrawnOn && c->glowUnsettled == 0.0f);
    // The room's light: no sample for one that is off, with the glow off too; back on over a picture standing
    // still, one from it, and no more
    c->ambilightOn = 0;
    c->roomOverride = ROOM_STYLE_FIRST;
    c->roomGlow[ROOM_STYLE_FIRST] = 0;
    m5_frame(&g, c, glowBody, NULL);
    CHECK(c->ambiSeeded && !glowStale(c));
    for (int way = 0; way < 2; way++) {
        int level = c->roomLightLevel[ROOM_STYLE_FIRST];
        if (way == 0) c->roomLightOn = 0;
        else c->roomLightLevel[ROOM_STYLE_FIRST] = 0;
        m5_frame(&g, c, glowBody, NULL);
        CHECK(!c->ambiSeeded && !glowStale(c) && !c->glowDrawnOn);
        c->roomLightOn = 1;
        c->roomLightLevel[ROOM_STYLE_FIRST] = level;
        CHECK(glowStale(c));
        cmd = m5_begin(&g);
        c->frameCmd = cmd;
        xrWorldStillFrame(c, &video.video);
        c->frameCmd = VK_NULL_HANDLE;
        m5_submit(&g, cmd, NULL, 0);
        CHECK(c->ambiSeeded && !glowStale(c) && !c->glowDrawnOn);
    }
    c->ambilightOn = 1;
    xrBacklightClock = keptClock;
    c->roomOverride = -1;
    // The stream goes: nothing sampled from it is kept
    xrWorldVideoGone(c);
    CHECK(!c->ambiSeeded && !c->glowRendered && !xrWorldGlowShown(c));
    free(glow);
    free(brighter);
    m5_video_free(c, &video);
    xrWorldDestroy(c);
    free(c);
}

// ---- curve --------------------------------------------------------------------------------

static void curveGroup(void) {
    XrCtx* c = newCtx();
    m5_frame(&g, c, NULL, NULL);
    m5_video(&g, c, &video, 1920, 1080, twoColour);
    const int W = 480, H = 270;
    // (a) the flat picture: the warp straight into an _SRGB image, as the
    // video swapchain; (b) M5: into a _UNORM image, then the panel pass flat
    // over the whole of an _SRGB target; (c) M4: an _SRGB intermediate
    WarpShot a, b, cimg;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    memset(&cimg, 0, sizeof(cimg));
    a.w = b.w = cimg.w = W;
    a.h = b.h = cimg.h = H;
    VkImageUsageFlags u = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    m5_image(&g, c, &a.target, W, H, VK_FORMAT_R8G8B8A8_SRGB, u, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &b.target, W, H, VK_FORMAT_R8G8B8A8_UNORM, u, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &cimg.target, W, H, VK_FORMAT_R8G8B8A8_SRGB, u, VK_IMAGE_ASPECT_COLOR_BIT);
    M5Image outB, outC;
    m5_image(&g, c, &outB, W, H, VK_FORMAT_R8G8B8A8_SRGB, u, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &outC, W, H, VK_FORMAT_R8G8B8A8_SRGB, u, VK_IMAGE_ASPECT_COLOR_BIT);
    VkCommandBuffer cmd = m5_begin(&g);
    c->frameCmd = cmd;
    warpBody(c, cmd, &a);
    warpBody(c, cmd, &b);
    warpBody(c, cmd, &cimg);
    M5Image* outs[2] = { &outB, &outC };
    WarpShot* srcs[2] = { &b, &cimg };
    for (int k = 0; k < 2; k++) {
        mlxr_barrier(cmd, srcs[k]->target.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        mlxr_barrier(cmd, outs[k]->img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        MlxrTarget t;
        memset(&t, 0, sizeof(t));
        t.view = outs[k]->img.view;
        t.format = VK_FORMAT_R8G8B8A8_SRGB;
        t.rect.extent = (VkExtent2D){ (uint32_t)W, (uint32_t)H };
        t.clear = 1;
        MlxrPanelParams pp;
        memset(&pp, 0, sizeof(pp));
        pp.src = srcs[k]->target.img.view;
        pp.eyes = 1;
        float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        memcpy(pp.mvp[0], id, sizeof(id));
        pp.eyeRect[0].extent = t.rect.extent;
        pp.uvRect[0][2] = pp.uvRect[0][3] = 1.0f;
        pp.width = 2.0f;
        pp.height = 2.0f;
        pp.segments = 1;
        pp.color[0] = pp.color[1] = pp.color[2] = pp.color[3] = 1.0f;
        mlxr_pass_panel(c->passes, cmd, &t, &pp);
    }
    c->frameCmd = VK_NULL_HANDLE;
    m5_submit(&g, cmd, NULL, 0);
    uint8_t* pa = malloc((size_t)W * H * 4);
    uint8_t* pb = malloc((size_t)W * H * 4);
    uint8_t* pc = malloc((size_t)W * H * 4);
    m5_readback(&g, a.target.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, W, H, pa);
    m5_readback(&g, outB.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, W, H, pb);
    m5_readback(&g, outC.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, W, H, pc);
    // Away from the panel's edge texels
    int maxB = 0, maxC = 0;
    long overB = 0;
    for (int y = 2; y < H - 2; y++) {
        for (int x = 2; x < W - 2; x++) {
            for (int k = 0; k < 3; k++) {
                size_t i = ((size_t)y * W + x) * 4 + k;
                int db = abs(pa[i] - pb[i]), dc = abs(pa[i] - pc[i]);
                if (db > maxB) maxB = db;
                if (dc > maxC) maxC = dc;
                if (db > 3) overB++;
            }
        }
    }
    size_t mid = ((size_t)(H / 2) * W + W / 4) * 4;
    printf("  flat picture %d %d %d; curved through UNORM %d %d %d (max diff %d); through SRGB (M4) %d %d %d "
           "(max diff %d)\n", pa[mid], pa[mid + 1], pa[mid + 2], pb[mid], pb[mid + 1], pb[mid + 2], maxB, pc[mid],
           pc[mid + 1], pc[mid + 2], maxC);
    // lavapipe interpolates the curved mesh's UVs a hair apart from the flat
    // quad's, so the picture's hard colour edges land a texel over (max diff
    // 18 seen, Mesa 25.2): with MLXR_SOFT_GPU=1 only a few such samples pass
    printf("  curved through UNORM: %ld samples off by more than 3\n", overB);
    if (m5_soft_gpu()) CHECK(overB * 100 < (long)W * H * 3);
    else CHECK(maxB <= 3);
    CHECK(maxC > 40);
    free(pa);
    free(pb);
    free(pc);
    m5_image_free(c, &a.target);
    m5_image_free(c, &b.target);
    m5_image_free(c, &cimg.target);
    m5_image_free(c, &outB);
    m5_image_free(c, &outC);
    m5_video_free(c, &video);
    xrWorldDestroy(c);
    free(c);
}


// ---- supersample --------------------------------------------------------------------------
// Upstream asked the compositor to supersample the picture's layer
// (XR_FB_composition_layer_settings); SteamVR has no such setting. This
// measures what the app side pass would bring if SteamVR samples a quad
// layer the plain way, bilinear from a one level image (its swapchain has no
// mips): the picture 2560x1440 at the default placement (3 m wide, 3 m away)
// covers about 918 of the eye's pixels across (1728 over ~100 degrees), a
// minification of 2.79. Compared against the ideal (each display pixel the
// area average of the picture under it), at a sub pixel phase the compositor
// does not share with the app: (A) bilinear straight from the picture, (B)
// the supersample pass to the footprint, then bilinear 1:1.

#define SS_W 2560
#define SS_H 1440

static uint32_t hashu(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}

// Left: a zone plate sweeping up to the picture's Nyquist; right: desktop
// text, 1 px strokes in 6 x 10 cells
static float ssSource(int x, int y) {
    if (x < SS_W / 2) {
        float dx = x - SS_W / 4.0f, dy = y - SS_H / 2.0f;
        float r2 = dx * dx + dy * dy;
        return 0.5f + 0.5f * cosf((float)M_PI * r2 / (SS_H / 2.0f) * 0.5f);
    }
    int cx = x / 6, cy = y / 10, ix = x % 6, iy = y % 10;
    if (ix == 5 || iy >= 8 || (cy % 3) == 2) return 0.12f;  // gaps and line spacing
    uint32_t h = hashu((uint32_t)cx * 7919u + (uint32_t)cy * 104729u);
    int stroke = (ix == (int)(h % 5)) || (iy == (int)((h >> 3) % 8)) || ((h >> 7) & 1 ? ix == 0 : iy == 7);
    return stroke ? 0.92f : 0.12f;
}

static float bilinear(const float* img, int w, int h, float fx, float fy) {
    if (fx < 0) fx = 0;
    if (fy < 0) fy = 0;
    if (fx > w - 1) fx = (float)(w - 1);
    if (fy > h - 1) fy = (float)(h - 1);
    int x0 = (int)fx, y0 = (int)fy;
    int x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
    float ax = fx - x0, ay = fy - y0;
    return (img[y0 * w + x0] * (1 - ax) + img[y0 * w + x1] * ax) * (1 - ay)
         + (img[y1 * w + x0] * (1 - ax) + img[y1 * w + x1] * ax) * ay;
}

static void supersampleGroup(void) {
    XrCtx* c = newCtx();
    const float ratio = 2.79f;
    const int tw = (int)lroundf(SS_W / ratio), th = (int)lroundf(SS_H / ratio);
    const float phx = 0.31f, phy = 0.17f;
    float* src = malloc(sizeof(float) * SS_W * SS_H);
    uint8_t* rgba = malloc((size_t)SS_W * SS_H * 4);
    for (int y = 0; y < SS_H; y++) {
        for (int x = 0; x < SS_W; x++) {
            float v = ssSource(x, y);
            uint8_t b = (uint8_t)lroundf(v * 255.0f);
            src[y * SS_W + x] = b / 255.0f;
            uint8_t* p = rgba + ((size_t)y * SS_W + x) * 4;
            p[0] = p[1] = p[2] = b;
            p[3] = 255;
        }
    }
    M5Image pic, small;
    m5_image(&g, c, &pic, SS_W, SS_H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
             VK_IMAGE_ASPECT_COLOR_BIT);
    m5_upload(&g, pic.img.image, SS_W, SS_H, 4, rgba);
    m5_image(&g, c, &small, tw, th, VK_FORMAT_R8G8B8A8_UNORM,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    // The ideal display pixels
    float* ref = malloc(sizeof(float) * tw * th);
    for (int y = 0; y < th; y++) {
        for (int x = 0; x < tw; x++) {
            float cx = (x + 0.5f + phx) * ratio, cy = (y + 0.5f + phy) * ratio;
            double sum = 0;
            for (int j = 0; j < 12; j++) {
                for (int i = 0; i < 12; i++) {
                    int sx = (int)floorf(cx + ((i + 0.5f) / 12.0f - 0.5f) * ratio);
                    int sy = (int)floorf(cy + ((j + 0.5f) / 12.0f - 0.5f) * ratio);
                    sx = sx < 0 ? 0 : sx >= SS_W ? SS_W - 1 : sx;
                    sy = sy < 0 ? 0 : sy >= SS_H ? SS_H - 1 : sy;
                    sum += src[sy * SS_W + sx];
                }
            }
            ref[y * tw + x] = (float)(sum / 144.0);
        }
    }
    // (A) the compositor's bilinear straight from the picture
    double errA[2] = { 0, 0 };
    int nReg[2] = { 0, 0 };
    for (int y = 2; y < th - 2; y++) {
        for (int x = 2; x < tw - 2; x++) {
            float v = bilinear(src, SS_W, SS_H, (x + 0.5f + phx) * ratio - 0.5f, (y + 0.5f + phy) * ratio - 0.5f);
            int reg = x >= tw / 2;
            double d = (v - ref[y * tw + x]) * 255.0;
            errA[reg] += d * d;
            nReg[reg]++;
        }
    }
    printf("supersampling, picture 2560x1440 shown %dx%d (minification %.2f), RMS error against the ideal, 0..255:\n",
           tw, th, ratio);
    printf("  (A) compositor bilinear only:              zone plate %5.1f, text %5.1f\n", sqrt(errA[0] / nReg[0]),
           sqrt(errA[1] / nReg[1]));
    double bestB[2] = { 1e9, 1e9 };
    uint8_t* out = malloc((size_t)tw * th * 4);
    float* sm = malloc(sizeof(float) * tw * th);
    int tapsList[2] = { 2, 4 };
    for (int k = 0; k < 2; k++) {
        VkCommandBuffer cmd = m5_begin(&g);
        mlxr_barrier(cmd, small.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        MlxrTarget t;
        memset(&t, 0, sizeof(t));
        t.view = small.img.view;
        t.format = VK_FORMAT_R8G8B8A8_UNORM;
        t.rect.extent = (VkExtent2D){ (uint32_t)tw, (uint32_t)th };
        MlxrSupersampleParams sp;
        memset(&sp, 0, sizeof(sp));
        sp.src = pic.img.view;
        sp.srcRect[2] = sp.srcRect[3] = 1.0f;
        sp.taps = tapsList[k];
        mlxr_pass_supersample(g.passes, cmd, &t, &sp);
        m5_submit(&g, cmd, NULL, 0);
        m5_readback(&g, small.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, tw, th, out);
        for (int i = 0; i < tw * th; i++) sm[i] = out[i * 4] / 255.0f;
        double errB[2] = { 0, 0 };
        for (int y = 2; y < th - 2; y++) {
            for (int x = 2; x < tw - 2; x++) {
                float v = bilinear(sm, tw, th, x + phx, y + phy);
                int reg = x >= tw / 2;
                double d = (v - ref[y * tw + x]) * 255.0;
                errB[reg] += d * d;
            }
        }
        printf("  (B) supersample pass, %d taps, then bilinear: zone plate %5.1f, text %5.1f\n", tapsList[k],
               sqrt(errB[0] / nReg[0]), sqrt(errB[1] / nReg[1]));
        for (int r = 0; r < 2; r++) {
            if (errB[r] < bestB[r]) bestB[r] = errB[r];
        }
    }
    CHECK(bestB[0] < errA[0] && bestB[1] < errA[1]);
    free(out);
    free(sm);
    free(ref);
    free(src);
    free(rgba);
    m5_image_free(c, &pic);
    m5_image_free(c, &small);
    xrWorldDestroy(c);
    free(c);
}

// ---- frame_models -----------------------------------------------------------------------

// A .room (MXR3) of one painted part: one triangle in the z = 0 plane facing +z, `size` metres
// across the grip and moved `shiftX` along x, in one colour; cut short by an index when asked to
static void writeTriRoom(const char* path, float size, float shiftX, const float rgb[3], int truncate) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    uint32_t head[5] = { 0x3352584d /* 'MXR3' */, 3, 3, 1, 0 };
    fwrite(head, 4, 5, f);
    uint32_t part[3] = { 0, 3, 0xffffffffu };
    fwrite(part, 4, 3, f);
    uint32_t channels = 0;
    fwrite(&channels, 4, 1, f);
    const float pos[3][2] = { { -size, -size }, { size, -size }, { 0, size } };
    for (int i = 0; i < 3; i++) {
        float v[11] = { pos[i][0] + shiftX, pos[i][1], 0, 0, 0, 1, 0, 0, rgb[0], rgb[1], rgb[2] };
        fwrite(v, 4, 11, f);
    }
    uint32_t idx[3] = { 0, 1, 2 };
    fwrite(idx, 4, truncate ? 2 : 3, f);
    fclose(f);
}

// Native: a textured .model (MXFM 1) of one 10 cm square facing +z, moved
// shiftX along x, one component, a 4 x 4 texture of one colour (sRGB bytes)
static void writeQuadModel(const char* path, float shiftX, const uint8_t rgb[3]) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    uint32_t head[8] = { 0x4d46584d /* 'MXFM' */, 1, 4, 6, 1, 4, 4, 0 };
    fwrite(head, 4, 8, f);
    unsigned char rec[208];
    memset(rec, 0, sizeof(rec));
    snprintf((char*)rec, 32, "body");
    uint32_t u[4] = { 0, 6, 0, 0 };
    memcpy(rec + 64, u, sizeof(u));
    fwrite(rec, 1, sizeof(rec), f);
    const float p[4][2] = { { -0.05f, -0.05f }, { 0.05f, -0.05f }, { 0.05f, 0.05f }, { -0.05f, 0.05f } };
    for (int i = 0; i < 4; i++) {
        float v[12] = { p[i][0] + shiftX, p[i][1], 0, 0, 0, 1, 1, 0, 0, -1, p[i][0] > 0 ? 1.0f : 0.0f, p[i][1] > 0 ? 0.0f : 1.0f };
        fwrite(v, 4, 12, f);
    }
    uint32_t idx[6] = { 0, 1, 2, 0, 2, 3 };
    fwrite(idx, 4, 6, f);
    for (int i = 0; i < 16; i++) {
        uint8_t c[4] = { rgb[0], rgb[1], rgb[2], 255 };
        fwrite(c, 1, 4, f);
    }
    for (int i = 0; i < 16; i++) {
        uint8_t n[4] = { 128, 128, 255, 128 };
        fwrite(n, 1, 4, f);
    }
    fclose(f);
}

// An empty assets folder (lane fix-polish: the generic controller that went in it is gone)
static void stageAssets(const char* dir) {
    char cmd[1600];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s/models'", dir, dir);
    CHECK(system(cmd) == 0);
}

static XrCtx* ctxWithAssets(const char* dir) {
    XrCtx* c = newCtx();
    snprintf(c->assetsDir, sizeof(c->assetsDir), "%s", dir);
    c->modelOn = 1;
    m5_frame(&g, c, NULL, NULL);
    return c;
}

static void unloadWith(XrCtx* c) {
    xrWorldDestroy(c);
    free(c);
}

typedef struct {
    M5Image colour, depth;
    XrView views[2];
    int w, h;
} FrameShot;

static void frameModelBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    FrameShot* s = user;
    mlxr_barrier(cmd, s->colour.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    mlxr_barrier(cmd, s->depth.img.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    XrEyeTargets t = xrEyesSideBySide(s->colour.img.image, s->colour.img.view, VK_FORMAT_R8G8B8A8_SRGB, s->w, s->h);
    t.depthImage = s->depth.img.image;
    t.depthView = s->depth.img.view;
    xrModelRecord(ctx, cmd, &t, s->views);
}

// Mean red and blue of the drawn pixels of the left eye with only `hand` shown at the grip
static void handColour(XrCtx* c, FrameShot* s, int hand, double* red, double* blue, int* drawn, double* meanX) {
    c->modelShown[hand] = 1;
    c->modelShown[1 - hand] = 0;
    c->modelGrip[hand] = (XrPosef){ { 0, 0, 0, 1 }, { 0.0f, 0.0f, -0.5f } };
    m5_frame(&g, c, frameModelBody, s);
    uint8_t* px = malloc((size_t)2 * s->w * s->h * 4);
    m5_readback(&g, s->colour.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 2 * s->w, s->h, px);
    double r = 0, b = 0, sx = 0;
    int n = 0;
    for (int y = 0; y < s->h; y++) {
        for (int x = 0; x < s->w; x++) {
            const uint8_t* p = px + ((size_t)y * 2 * s->w + x) * 4;
            if (p[3] > 0) {
                r += p[0];
                b += p[2];
                sx += x;
                n++;
            }
        }
    }
    free(px);
    *red = n ? r / n : 0;
    *blue = n ? b / n : 0;
    *drawn = n;
    *meanX = n ? sx / n : 0;
}

static void frameModelsGroup(void) {
    const char* dir = "/tmp/mlxr-frame-models-test";
    char path[700];
    const float red[3] = { 1, 0, 0 }, blue[3] = { 0, 0, 1 };
    FILE* f = NULL;

    // Nothing of the Frame's: no model (lane fix-polish: no generic controller to fall back on), said
    // so, not a crash
    stageAssets(dir);
    XrCtx* c = ctxWithAssets(dir);
    CHECK(!c->modelReady && c->model == NULL && c->modelLoadFailed && c->modelKindAsked == CONTROLLER_MODEL_FRAME);
    unloadWith(c);

    // Both hands there and valid: the pair, each hand its own range
    snprintf(path, sizeof(path), "%s/models/frame_controller_left.room", dir);
    writeTriRoom(path, 0.10f, 0.15f, red, 0);
    snprintf(path, sizeof(path), "%s/models/frame_controller_right.room", dir);
    writeTriRoom(path, 0.10f, 0.15f, blue, 0);
    c = ctxWithAssets(dir);
    CHECK(c->modelReady && c->model && c->model->perHand);
    CHECK(c->model->vertexCount == 6 && c->model->indexCount == 6);
    CHECK(c->model->handFirstIndex[0] == 0 && c->model->handFirstIndex[1] == 3);
    CHECK(c->model->handIndexCount[0] == 3 && c->model->handIndexCount[1] == 3);
    CHECK(c->model->handVertexOffset[0] == 0 && c->model->handVertexOffset[1] == 3);
    FrameShot s;
    memset(&s, 0, sizeof(s));
    s.w = 256;
    s.h = 256;
    m5_image(&g, c, &s.colour, 2 * s.w, s.h, VK_FORMAT_R8G8B8A8_SRGB,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &s.depth, 2 * s.w, s.h, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_DEPTH_BIT);
    s.views[0] = m5_view(60.0f, s.w, s.h, 0.0f);
    s.views[1] = s.views[0];
    for (int e = 0; e < 2; e++) c->modelViews[e] = s.views[e];
    double r, b, xl, xr;
    int n;
    handColour(c, &s, HAND_LEFT, &r, &b, &n, &xl);
    printf("  left hand: %d px, red %.0f blue %.0f, mean x %.1f of %d\n", n, r, b, xl, s.w);
    CHECK(n > 1000 && r > 50 && b < 5);
    handColour(c, &s, HAND_RIGHT, &r, &b, &n, &xr);
    printf("  right hand: %d px, red %.0f blue %.0f, mean x %.1f of %d\n", n, r, b, xr, s.w);
    CHECK(n > 1000 && b > 50 && r < 5);
    // Not mirrored: both triangles were made 0.15 m to the right and both are drawn there (a
    // one-mesh model's left would be flipped to the left of the grip)
    CHECK(xl > s.w / 2 + 20 && xr > s.w / 2 + 20);
    m5_image_free(c, &s.colour);
    m5_image_free(c, &s.depth);
    unloadWith(c);

    // Native: the textured pair beside the painted one: the textured one,
    // drawn through xrModelRecord (MLXR_PASS_MODEL_TEX), each hand its own,
    // not mirrored, a red and a blue texture coming out red and blue
    const uint8_t texRed[3] = { 220, 20, 20 }, texBlue[3] = { 20, 20, 220 };
    snprintf(path, sizeof(path), "%s/models/frame_controller_left.model", dir);
    writeQuadModel(path, 0.15f, texRed);
    snprintf(path, sizeof(path), "%s/models/frame_controller_right.model", dir);
    writeQuadModel(path, 0.15f, texBlue);
    c = ctxWithAssets(dir);
    CHECK(c->modelReady && c->model && c->model->perHand && c->model->textured);
    CHECK(c->model->vertexCount == 8 && c->model->indexCount == 12 && c->model->handFirstIndex[1] == 6);
    memset(&s, 0, sizeof(s));
    s.w = 256;
    s.h = 256;
    m5_image(&g, c, &s.colour, 2 * s.w, s.h, VK_FORMAT_R8G8B8A8_SRGB,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &s.depth, 2 * s.w, s.h, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_DEPTH_BIT);
    s.views[0] = m5_view(60.0f, s.w, s.h, 0.0f);
    s.views[1] = s.views[0];
    for (int e = 0; e < 2; e++) c->modelViews[e] = s.views[e];
    handColour(c, &s, HAND_LEFT, &r, &b, &n, &xl);
    printf("  textured left hand: %d px, red %.0f blue %.0f, mean x %.1f of %d\n", n, r, b, xl, s.w);
    CHECK(n > 1000 && r > b + 5);
    handColour(c, &s, HAND_RIGHT, &r, &b, &n, &xr);
    printf("  textured right hand: %d px, red %.0f blue %.0f, mean x %.1f of %d\n", n, r, b, xr, s.w);
    CHECK(n > 1000 && b > r + 5);
    CHECK(xl > s.w / 2 + 20 && xr > s.w / 2 + 20);
    m5_image_free(c, &s.colour);
    m5_image_free(c, &s.depth);
    unloadWith(c);
    // A textured half that does not parse: the painted pair again
    snprintf(path, sizeof(path), "%s/models/frame_controller_right.model", dir);
    f = fopen(path, "wb");
    fputs("not a model", f);
    fclose(f);
    c = ctxWithAssets(dir);
    CHECK(c->modelReady && c->model && c->model->perHand && !c->model->textured);
    unloadWith(c);
    remove(path);
    snprintf(path, sizeof(path), "%s/models/frame_controller_left.model", dir);
    remove(path);

    // One hand missing: no model (never half a pair)
    snprintf(path, sizeof(path), "%s/models/frame_controller_left.room", dir);
    remove(path);
    c = ctxWithAssets(dir);
    CHECK(!c->modelReady && c->model == NULL && c->modelLoadFailed);
    unloadWith(c);

    // One hand cut short (a file that does not parse), or not a mesh at all: no model, and it is
    // said so (not a crash)
    writeTriRoom(path, 0.10f, 0.15f, red, 1);
    c = ctxWithAssets(dir);
    CHECK(!c->modelReady && c->model == NULL && c->modelLoadFailed);
    unloadWith(c);
    writeTriRoom(path, 0.10f, 0.15f, red, 0);
    snprintf(path, sizeof(path), "%s/models/frame_controller_right.room", dir);
    f = fopen(path, "wb");
    fputs("this is not a mesh", f);
    fclose(f);
    c = ctxWithAssets(dir);
    CHECK(!c->modelReady && c->model == NULL && c->modelLoadFailed);
    unloadWith(c);
}

// ---- native: the model by kind, and a change of kind in a running session ----------------
// Show controllers: the first frame the switch is on loads the kind asked for; a change of kind loads
// the new one on the next frame and frees the old one once the GPU is past it; the same kind, or the
// switch going off and on again, loads nothing

// Native (lane beam-streak): whether the Steam Frame's own controller models are in the assets.
// They are made from the local SteamVR (tools/frame-models) and are never in git, so a fresh
// checkout and CI have none; the groups that draw them skip without them, the way the rooms do
// without ASTC.
static int frameModelsHere(void) {
    const char* side[2] = { "left", "right" };
    for (int k = 0; k < 2; k++) {
        char path[700];
        snprintf(path, sizeof(path), "%s/models/frame_controller_%s.model", MLXR_ASSETS_DIR, side[k]);
        if (access(path, R_OK) != 0) {
            return 0;
        }
    }
    return 1;
}

static void modelKindGroup(void) {
    const char* cfg = "/tmp/mlxr-model-kind-cfg";
    char path[700];
    char cmd[1000];
    const uint8_t texRed[3] = { 220, 20, 20 };
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s/models'", cfg, cfg);
    CHECK(system(cmd) == 0);
    setenv("MLXR_CONFIG_DIR", cfg, 1);

    XrCtx* c = newCtx();
    snprintf(c->assetsDir, sizeof(c->assetsDir), "%s", MLXR_ASSETS_DIR);
    // Off: nothing is read
    m5_frame(&g, c, NULL, NULL);
    CHECK(!c->modelReady && c->model == NULL);
    // The gun, the first load: aim pose, a real pair, the trigger animated
    c->modelOn = 1;
    c->modelKind = CONTROLLER_MODEL_GUN;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->modelReady && c->model && c->model != NULL && c->model->kind == CONTROLLER_MODEL_GUN);
    CHECK(c->modelKindAsked == CONTROLLER_MODEL_GUN);
    CHECK(c->model->space == MODEL_SPACE_AIM && c->model->textured && c->model->perHand && !c->model->mirrorLeft);
    MlxrModel* gun = c->model;
    // The same kind again is the same model
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->model == gun);
    // Off keeps what is loaded and loads nothing; on again with the same kind is the same model
    c->modelOn = 0;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->model == gun);
    c->modelOn = 1;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->model == gun);
    // On with no kind stored reads as the Frame's. With no Frame models converted (a fresh checkout,
    // CI) that loads nothing: lane fix-polish took the generic controller out, so no model is drawn,
    // not even the gun that was, and it is said so once. Native (lane beam-streak): with them (made
    // from the local SteamVR) it is the Frame's.
    int frame = frameModelsHere();
    printf("  the Frame's own controller models are %s\n", frame ? "here" : "not here");
    c->modelKind = 0;
    m5_frame(&g, c, NULL, NULL);
    if (frame) {
        CHECK(c->modelKindAsked == CONTROLLER_MODEL_FRAME && c->model != NULL && c->modelReady
              && c->model->kind == CONTROLLER_MODEL_FRAME);
    }
    else {
        CHECK(c->modelKindAsked == CONTROLLER_MODEL_FRAME && c->model == NULL && !c->modelReady && c->modelLoadFailed);
    }
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->modelKindAsked == CONTROLLER_MODEL_FRAME && (c->model != NULL) == frame);
    // Custom with nothing in the config folder: the same fall back, to the Frame's or to nothing
    c->modelKind = CONTROLLER_MODEL_CUSTOM;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->modelKindAsked == CONTROLLER_MODEL_CUSTOM);
    if (frame) {
        CHECK(c->model != NULL && c->modelReady && c->model->kind == CONTROLLER_MODEL_FRAME);
    }
    else {
        CHECK(c->model == NULL && !c->modelReady);
    }
    m5_frame(&g, c, NULL, NULL);
    CHECK((c->model != NULL) == frame);
    // A custom file dropped in, and the kind asked for again from another kind: the file loads, mirrored
    snprintf(path, sizeof(path), "%s/models/custom.model", cfg);
    writeQuadModel(path, 0.15f, texRed);
    c->modelKind = CONTROLLER_MODEL_GUN;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->model && c->model->kind == CONTROLLER_MODEL_GUN);
    c->modelKind = CONTROLLER_MODEL_CUSTOM;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->model && c->model->kind == CONTROLLER_MODEL_CUSTOM && c->model->textured && c->model->mirrorLeft);
    // and it draws, the left hand mirrored to the other side of its grip
    FrameShot s;
    memset(&s, 0, sizeof(s));
    s.w = 256;
    s.h = 256;
    m5_image(&g, c, &s.colour, 2 * s.w, s.h, VK_FORMAT_R8G8B8A8_SRGB,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &s.depth, 2 * s.w, s.h, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_DEPTH_BIT);
    s.views[0] = m5_view(60.0f, s.w, s.h, 0.0f);
    s.views[1] = s.views[0];
    for (int e = 0; e < 2; e++) c->modelViews[e] = s.views[e];
    double r, b, xl, xr;
    int n;
    handColour(c, &s, HAND_RIGHT, &r, &b, &n, &xr);
    handColour(c, &s, HAND_LEFT, &r, &b, &n, &xl);
    printf("  custom: right hand mean x %.1f, left hand %.1f of %d\n", xr, xl, s.w);
    CHECK(n > 1000 && r > b + 5);
    // the quad is 0.15 m right of the grip; mirrored for the left hand it is 0.15 m left of it
    CHECK(xr > s.w / 2 + 20 && xl < s.w / 2 - 20);
    m5_image_free(c, &s.colour);
    m5_image_free(c, &s.depth);
    // A gun of the user's own (both halves in the config folder) is drawn instead of the bundled one
    snprintf(path, sizeof(path), "%s/models/gun_right.model", cfg);
    writeQuadModel(path, 0.15f, texRed);
    snprintf(path, sizeof(path), "%s/models/gun_left.model", cfg);
    writeQuadModel(path, -0.15f, texRed);
    c->modelKind = CONTROLLER_MODEL_GUN;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->model && c->model->kind == CONTROLLER_MODEL_GUN && c->model->space == MODEL_SPACE_AIM);
    CHECK(c->model && strstr(c->model->source, cfg) != NULL && strstr(c->model->source, "gun_left.model") != NULL);
    CHECK(c->model && c->model->vertexCount < 100);
    // A broken one gives way to the bundled gun
    FILE* broken = fopen(path, "wb");
    if (broken) fclose(broken);
    c->modelKind = CONTROLLER_MODEL_CUSTOM;
    m5_frame(&g, c, NULL, NULL);
    c->modelKind = CONTROLLER_MODEL_GUN;
    m5_frame(&g, c, NULL, NULL);
    CHECK(c->model && c->model->kind == CONTROLLER_MODEL_GUN && strstr(c->model->source, cfg) == NULL);
    CHECK(c->model && c->model->vertexCount > 1000);
    unloadWith(c);
    unsetenv("MLXR_CONFIG_DIR");
}

// ---- native (lane eye-swapchains): an image per eye ---------------------------------------
// The session draws every projection layer into a swapchain per eye (SteamVR
// downsamples a texture past 3458 px, and two 2160 eyes side by side are 4320).
// Each pass drawn that way must give the very pixels the side by side draw
// gave each half, and cost no more.

static void shotMake(XrCtx* c, RoomShot* r, int w, int h, int perEye) {
    memset(r, 0, sizeof(*r));
    r->eyeW = w;
    r->eyeH = h;
    r->perEye = perEye;
    VkImageUsageFlags u = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (perEye) {
        for (int e = 0; e < 2; e++) m5_image(&g, c, &r->eye[e], w, h, VK_FORMAT_R8G8B8A8_SRGB, u, VK_IMAGE_ASPECT_COLOR_BIT);
    }
    else {
        m5_image(&g, c, &r->colour, 2 * w, h, VK_FORMAT_R8G8B8A8_SRGB, u, VK_IMAGE_ASPECT_COLOR_BIT);
    }
    m5_image(&g, c, &r->depth, perEye ? w : 2 * w, h, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_DEPTH_BIT);
    r->views[0] = m5_view(100.0f, w, h, -0.032f);
    r->views[1] = m5_view(100.0f, w, h, 0.032f);
}

static void shotFree(XrCtx* c, RoomShot* r) {
    m5_image_free(c, &r->colour);
    m5_image_free(c, &r->eye[0]);
    m5_image_free(c, &r->eye[1]);
    m5_image_free(c, &r->depth);
}

static void runOnce(XrCtx* c, PassFn fn, void* user) {
    VkCommandBuffer cmd = m5_begin(&g);
    c->frameCmd = cmd;
    fn(c, cmd, user);
    c->frameCmd = VK_NULL_HANDLE;
    m5_submit(&g, cmd, NULL, 0);
}

// Each eye of the per eye shot against its half of the side by side one: the
// largest channel difference, the pixels drawn (alpha or colour above the
// clear) and the largest difference between an eye and the other half
static void compareEyes(RoomShot* side, RoomShot* per, int* maxDiff, long* drawn, int* crossDiff) {
    int w = side->eyeW, h = side->eyeH;
    uint8_t* a = malloc((size_t)2 * w * h * 4);
    uint8_t* b = malloc((size_t)w * h * 4);
    m5_readback(&g, side->colour.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 2 * w, h, a);
    *maxDiff = 0;
    *drawn = 0;
    *crossDiff = 0;
    for (int e = 0; e < 2; e++) {
        m5_readback(&g, per->eye[e].img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, w, h, b);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const uint8_t* p = b + ((size_t)y * w + x) * 4;
                const uint8_t* q = a + ((size_t)y * 2 * w + e * w + x) * 4;
                const uint8_t* o = a + ((size_t)y * 2 * w + (1 - e) * w + x) * 4;
                if (p[3] > 8 || p[0] + p[1] + p[2] > 24) (*drawn)++;
                for (int k = 0; k < 4; k++) {
                    int d = abs(p[k] - q[k]), od = abs(p[k] - o[k]);
                    if (d > *maxDiff) *maxDiff = d;
                    if (od > *crossDiff) *crossDiff = od;
                }
            }
        }
    }
    free(a);
    free(b);
}

static void eyeImagesGroup(void) {
    XrCtx* c = newCtx();
    m5_frame(&g, c, NULL, NULL);
    m5_video(&g, c, &video, 1920, 1080, twoColour);
    c->ambilightOn = 1;
    c->ambiIntensity = 0.6f;
    for (int f = 0; f < 3; f++) m5_frame(&g, c, glowBody, NULL);
    c->ambiSeeded = 1;
    c->roomLightOn = 1;
    xrSetEnvironment(c, roomCellForStyle(ROOM_STYLE_THEATER));
    untilBuilt(c, ROOM_STYLE_THEATER, NULL);
    c->modelOn = 1;
    m5_frame(&g, c, NULL, NULL);
    c->modelShown[0] = c->modelShown[1] = 1;
    Vec3 ax = { 1, 0, 0 };
    c->modelGrip[0] = (XrPosef){ axisAngleQuat(ax, -0.5f), { -0.18f, -0.22f, -0.45f } };
    c->modelGrip[1] = (XrPosef){ axisAngleQuat(ax, -0.5f), { 0.20f, -0.20f, -0.50f } };
    WarpShot pic;
    memset(&pic, 0, sizeof(pic));
    pic.w = 1920;
    pic.h = 1080;
    m5_image(&g, c, &pic.target, 1920, 1080, VK_FORMAT_R8G8B8A8_UNORM,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    {
        VkCommandBuffer cmd = m5_begin(&g);
        c->frameCmd = cmd;
        warpBody(c, cmd, &pic);
        mlxr_barrier(cmd, pic.target.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        c->frameCmd = VK_NULL_HANDLE;
        m5_submit(&g, cmd, NULL, 0);
    }

    // The same pixels, an eye at a time into its own image
    const char* names[3] = { "room (home theater)", "controller models", "curved picture + glow" };
    PassFn fns[3] = { drawRoomBody, modelsBody, curveBody };
    RoomShot side, per;
    shotMake(c, &side, 480, 432, 0);
    shotMake(c, &per, 480, 432, 1);
    printf("an image per eye against the halves of one image (480x432 an eye):\n");
    for (int k = 0; k < 3; k++) {
        CurveShot cs[2] = { { &side, pic.target.img.view }, { &per, pic.target.img.view } };
        runOnce(c, fns[k], k == 2 ? (void*)&cs[0] : (void*)&side);
        runOnce(c, fns[k], k == 2 ? (void*)&cs[1] : (void*)&per);
        int maxDiff, crossDiff;
        long drawn;
        compareEyes(&side, &per, &maxDiff, &drawn, &crossDiff);
        printf("  %-24s max diff %d, %ld pixels drawn, the other eye's half differs by up to %d\n", names[k],
               maxDiff, drawn, crossDiff);
        CHECK(maxDiff <= 2);
        CHECK(drawn > 1000);
        // each eye drawn from its own view, not the other's
        CHECK(crossDiff > 16);
    }
    shotFree(c, &side);
    shotFree(c, &per);

    // The cost at the Frame's 2160 an eye: each eye drawn once either way
    Timer t;
    VkQueryPoolCreateInfo qi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = 2;
    vkCreateQueryPool(g.vk.device, &qi, NULL, &t.q);
    t.tickNs = g.props.limits.timestampPeriod;
    shotMake(c, &side, 2160, 2160, 0);
    shotMake(c, &per, 2160, 2160, 1);
    printf("GPU time at 2160x2160 an eye, median of 25 (side by side 4320 wide / an image per eye):\n");
    for (int k = 0; k < 3; k++) {
        CurveShot cs[2] = { { &side, pic.target.img.view }, { &per, pic.target.img.view } };
        double a = timePass(c, &t, fns[k], k == 2 ? (void*)&cs[0] : (void*)&side);
        double b = timePass(c, &t, fns[k], k == 2 ? (void*)&cs[1] : (void*)&per);
        printf("  %-24s %.3f ms / %.3f ms\n", names[k], a, b);
        CHECK_BUDGET(b <= a * 1.3 + 0.3);
    }
    shotFree(c, &side);
    shotFree(c, &per);
    vkDestroyQueryPool(g.vk.device, t.q, NULL);
    m5_image_free(c, &pic.target);
    m5_video_free(c, &video);
    xrWorldDestroy(c);
    free(c);
}

// ---- room detail ([vr] env_res_auto) ------------------------------------------------------
// The curved picture's layer as curveRecord puts it together: the room into a half size
// image of its own (reduced, three quarters of that each way), blitted into the eye, the
// picture over it. No ASTC needed: the theater's own mesh with its atlases taken off.

#define RD_W 960
#define RD_H 864

// home_theater.room into dir with no atlases and a colour a vertex, so every part draws those
static int unpaintedTheater(const char* dir) {
    char cmd[1600], path[1400];
    stageAssets(dir);
    snprintf(cmd, sizeof(cmd), "mkdir -p '%s/rooms'", dir);
    CHECK(system(cmd) == 0);
    snprintf(path, sizeof(path), "%s/rooms/home_theater.room", MLXR_ASSETS_DIR);
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char* d = malloc((size_t)n);
    int ok = fread(d, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    uint32_t parts;
    memcpy(&parts, d + 12, 4);
    memset(d + 16, 0, 4);
    for (uint32_t i = 0; i < parts; i++) memset(d + 20 + i * 12 + 8, 0xff, 4);
    uint32_t verts;
    memcpy(&verts, d + 4, 4);
    for (uint32_t i = 0; i < verts; i++) {
        uint32_t h = (i + 1) * 2654435761u;
        float rgb[3] = { 0.1f + (h >> 24) / 512.0f, 0.1f + ((h >> 16) & 255) / 512.0f, 0.1f + ((h >> 8) & 255) / 512.0f };
        memcpy(d + 24 + parts * 12 + (size_t)i * 11 * 4 + 8 * 4, rgb, sizeof(rgb)); // model floats 8..10
    }
    snprintf(path, sizeof(path), "%s/rooms/home_theater.room", dir);
    f = fopen(path, "wb");
    ok = ok && f && fwrite(d, 1, (size_t)n, f) == (size_t)n;
    if (f) fclose(f);
    free(d);
    return ok;
}

typedef struct {
    M5Image off[2], offDepth, eye[2];
    XrView views[2];
    VkImageView picture;
    int room, drawW, drawH;
    float left[3]; // what the room image holds before it is drawn into
} DetailShot;

static void detailBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    DetailShot* s = user;
    VkImage offImg[2] = { s->off[0].img.image, s->off[1].img.image };
    VkImageView offView[2] = { s->off[0].img.view, s->off[1].img.view };
    VkImage eyeImg[2] = { s->eye[0].img.image, s->eye[1].img.image };
    VkImageView eyeView[2] = { s->eye[0].img.view, s->eye[1].img.view };
    XrEyeTargets tg = xrEyesPerImage(eyeImg, eyeView, VK_FORMAT_R8G8B8A8_SRGB, RD_W, RD_H);
    tg.clear = 1;
    ctx->screenPose.orientation.w = 1.0f;
    ctx->screenPose.position.z = -2.5f;
    MlxrPanelParams pp;
    memset(&pp, 0, sizeof(pp));
    pp.src = s->picture;
    pp.width = 2.4f;
    pp.height = 2.4f * 9.0f / 16.0f;
    pp.radius = 4.0f;
    pp.segments = 96;
    pp.color[0] = pp.color[1] = pp.color[2] = pp.color[3] = 1.0f;
    for (int e = 0; e < 2; e++) {
        xrCurveMvp(s->views[e].fov, s->views[e].pose, ctx->screenPose, pp.mvp[e]);
        pp.uvRect[e][2] = pp.uvRect[e][3] = 1.0f;
        mlxr_barrier(cmd, eyeImg[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    if (s->room) {
        XrOccluder occ = { ctx->screenPose, pp.width * (1.0f - 2.0f * GLOW_HOLE_FILTER_FRAC),
                           pp.height * (1.0f - 2.0f * GLOW_HOLE_FILTER_FRAC), pp.radius, pp.segments };
        mlxr_barrier(cmd, s->offDepth.img.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        // One colour all over first: what a full frame before leaves past the part drawn
        for (int e = 0; e < 2; e++) {
            mlxr_barrier(cmd, offImg[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            MlxrTarget t;
            memset(&t, 0, sizeof(t));
            t.view = offView[e];
            t.format = VK_FORMAT_R8G8B8A8_SRGB;
            t.rect.extent = (VkExtent2D){ RD_W / 2, RD_H / 2 };
            t.clear = 1;
            memcpy(t.clearColor, s->left, sizeof(s->left));
            t.clearColor[3] = 1.0f;
            MlxrRoomParams none;
            memset(&none, 0, sizeof(none));
            none.depth = s->offDepth.img.view;
            none.depthFormat = VK_FORMAT_D32_SFLOAT;
            mlxr_pass_room(ctx->passes, cmd, &t, &none);
            mlxr_barrier(cmd, offImg[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        xrRoomDrawSize(ctx, RD_W / 2, RD_H / 2, &s->drawW, &s->drawH);
        XrEyeTargets rtg = xrEyesPerImage(offImg, offView, VK_FORMAT_R8G8B8A8_SRGB, s->drawW, s->drawH);
        rtg.depthView = s->offDepth.img.view;
        rtg.depthImage = s->offDepth.img.image;
        rtg.occluder = &occ;
        CHECK(xrRoomRecordInto(ctx, cmd, &rtg, s->views));
        for (int e = 0; e < 2; e++) {
            mlxr_barrier(cmd, offImg[e], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            MlxrTarget bt = xrEyeTarget(&tg, e);
            mlxr_pass_blit(ctx->passes, cmd, &bt, offView[e], s->drawW, s->drawH, RD_W / 2, RD_H / 2);
        }
        xrEyesBarrier(cmd, &tg);
        tg.clear = 0;
    }
    xrEyesPanel(ctx, cmd, &tg, &pp, NULL);
}

static void detailShot(XrCtx* c, DetailShot* s, uint8_t* out) {
    runOnce(c, detailBody, s);
    m5_readback(&g, s->eye[0].img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, RD_W, RD_H, out);
}

// Whether the pixels r round (x, y) are all of the picture (in), or none of them (!in)
static int allOf(const uint8_t* mask, int x, int y, int r, int in) {
    for (int j = y - r; j <= y + r; j++) {
        for (int i = x - r; i <= x + r; i++) {
            if (i < 0 || j < 0 || i >= RD_W || j >= RD_H) continue;
            if ((mask[((size_t)j * RD_W + i) * 4 + 3] == 255) != in) return 0;
        }
    }
    return 1;
}

static void roomDetailGroup(void) {
    char dir[1024];
    snprintf(dir, sizeof(dir), "/tmp/mlxr-room-detail-%d", (int)getpid());
    CHECK(unpaintedTheater(dir));
    XrCtx* c = ctxWithAssets(dir);
    c->modelOn = 0;
    m5_video(&g, c, &video, 1920, 1080, twoColour);
    c->ambiSeeded = 1;
    c->roomLightOn = 1;
    xrSetEnvironment(c, roomCellForStyle(ROOM_STYLE_THEATER));
    untilBuilt(c, ROOM_STYLE_THEATER, NULL);
    c->roomInPicture = 1;
    WarpShot pic;
    memset(&pic, 0, sizeof(pic));
    pic.w = 1920;
    pic.h = 1080;
    m5_image(&g, c, &pic.target, 1920, 1080, VK_FORMAT_R8G8B8A8_UNORM,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    {
        VkCommandBuffer cmd = m5_begin(&g);
        c->frameCmd = cmd;
        warpBody(c, cmd, &pic);
        mlxr_barrier(cmd, pic.target.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        c->frameCmd = VK_NULL_HANDLE;
        m5_submit(&g, cmd, NULL, 0);
    }
    DetailShot s;
    memset(&s, 0, sizeof(s));
    s.picture = pic.target.img.view;
    s.left[0] = s.left[2] = 1.0f;
    VkImageUsageFlags u = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (int e = 0; e < 2; e++) {
        m5_image(&g, c, &s.off[e], RD_W / 2, RD_H / 2, VK_FORMAT_R8G8B8A8_SRGB, u, VK_IMAGE_ASPECT_COLOR_BIT);
        m5_image(&g, c, &s.eye[e], RD_W, RD_H, VK_FORMAT_R8G8B8A8_SRGB, u | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                 VK_IMAGE_ASPECT_COLOR_BIT);
        s.views[e] = m5_view(100.0f, RD_W, RD_H, e ? 0.032f : -0.032f);
    }
    m5_image(&g, c, &s.offDepth, RD_W / 2, RD_H / 2, VK_FORMAT_D32_SFLOAT,
             VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);

    size_t bytes = (size_t)RD_W * RD_H * 4;
    uint8_t* mask = malloc(bytes);
    uint8_t* full = malloc(bytes);
    uint8_t* off = malloc(bytes);
    uint8_t* low = malloc(bytes);
    detailShot(c, &s, mask); // the picture alone, on nothing
    s.room = 1;
    detailShot(c, &s, full);
    CHECK(s.drawW == RD_W / 2 && s.drawH == RD_H / 2);
    // env_res_auto on and the frames fine: nothing moves
    c->roomAuto = 1;
    detailShot(c, &s, off);
    CHECK(s.drawW == RD_W / 2 && !memcmp(full, off, bytes));
    c->roomReduced = 1;
    detailShot(c, &s, low);
    CHECK(s.drawW == 3 * RD_W / 8 && s.drawH == 3 * RD_H / 8);
    // nothing past the part drawn is read: the same with another colour left there
    s.left[0] = s.left[2] = 0.0f;
    s.left[1] = 1.0f;
    detailShot(c, &s, off);
    CHECK(!memcmp(low, off, bytes));
    // and back
    c->roomReduced = 0;
    detailShot(c, &s, off);
    CHECK(!memcmp(full, off, bytes));

    long picPx = 0, picDiff = 0, roomPx = 0, roomSum = 0, moved = 0, ringMax = 0;
    for (int y = 0; y < RD_H; y++) {
        for (int x = 0; x < RD_W; x++) {
            size_t i = ((size_t)y * RD_W + x) * 4;
            int d = 0;
            for (int k = 0; k < 3; k++) {
                int dk = abs(full[i + k] - low[i + k]);
                if (dk > d) d = dk;
            }
            if (allOf(mask, x, y, 1, 1)) {
                picPx++;
                if (memcmp(full + i, low + i, 4)) picDiff++;
            }
            else if (allOf(mask, x, y, 1, 0)) {
                roomPx++;
                roomSum += d;
                if (d > 0) moved++;
                // just outside the picture, where the occluder's hole would show
                if (!allOf(mask, x, y, 6, 0) && d > ringMax) ringMax = d;
            }
        }
    }
    printf("  room detail: picture %ld pixels, %ld differ; room %ld pixels, mean difference %.2f, %ld moved, "
           "most just outside the picture %ld\n", picPx, picDiff, roomPx,
           roomPx ? (double)roomSum / roomPx : 0.0, moved, ringMax);
    CHECK(picPx > 50000 && picDiff == 0);
    CHECK(ringMax <= 32); // room edges softened, no hole or clear colour showing past the picture
    CHECK(roomPx > 100000 && moved > 0);
    CHECK(roomSum < 4 * roomPx);

    free(mask);
    free(full);
    free(off);
    free(low);
    for (int e = 0; e < 2; e++) {
        m5_image_free(c, &s.off[e]);
        m5_image_free(c, &s.eye[e]);
    }
    m5_image_free(c, &s.offDepth);
    m5_image_free(c, &pic.target);
    m5_video_free(c, &video);
    unloadWith(c);
    char cmd[1100];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0);
}

// ---- the edge fade (native, lane picture-160) ----------------------------------------------

static void flatGlowBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    RoomShot* r = user;
    XrEyeTargets tg = shotTargets(r, cmd);
    tg.clear = 1;
    ctx->screenPose.orientation.w = 1.0f;
    ctx->screenPose.position.z = -2.5f;
    ctx->screenWidth = 3.0f;
    xrWorldFlatGlowInto(ctx, &tg, r->views);
}

// The glow is left out under the opaque middle of a picture in the projection layer, and has to be there under
// the faded edges, which it shows through
static void edgeFadeGroup(void) {
    float w, h;
    XrCtx* c = newCtx();
    xrPictureOpaque(c, 3.2f, 1.8f, &w, &h);
    CHECK(w == 3.2f && h == 1.8f);
    c->pictureFade = 0.1f;
    xrPictureOpaque(c, 3.2f, 1.8f, &w, &h);
    CHECK_NEAR(w, 3.2 - 0.36, 1e-5);
    CHECK_NEAR(h, 1.8 - 0.36, 1e-5);
    c->pictureFade = 0.5f;
    xrPictureOpaque(c, 3.2f, 1.8f, &w, &h);
    CHECK(w > 0.0f && h < 1e-6f);
    // Native (lane looks-160): the box inside rounded corners, each of its own on their arcs; the further in of the two
    c->pictureFade = 0.0f;
    c->pictureCorner = 0.2f;
    xrPictureOpaque(c, 3.2f, 1.8f, &w, &h);
    float r = 0.2f * 1.8f, in = r - (3.2f - w) * 0.5f;
    CHECK(w < 3.2f && fabsf((3.2f - w) - (1.8f - h)) < 1e-5f && in * in * 2.0f <= r * r && in * in * 2.0f > 0.95f * r * r);
    c->pictureFade = 0.1f;
    xrPictureOpaque(c, 3.2f, 1.8f, &w, &h);
    CHECK_NEAR(w, 3.2 - 0.36, 1e-5);
    c->pictureCorner = 0.0f;

    m5_frame(&g, c, NULL, NULL);
    m5_video(&g, c, &video, 1920, 1080, twoColour);
    c->ambilightOn = 1;
    c->ambiIntensity = 1.0f;
    c->cylinderSupported = 1;
    c->stereoMode = DEPTH_MODE_SBS;   // flat, in the picture's projection layer
    c->stereoLive = 1;
    CHECK(xrPictureProjected(c));
    for (int i = 0; i < 12; i++) m5_frame(&g, c, glowBody, NULL);
    RoomShot shot;
    memset(&shot, 0, sizeof(shot));
    shot.eyeW = shot.eyeH = 512;
    m5_image(&g, c, &shot.colour, 1024, 512, VK_FORMAT_R8G8B8A8_SRGB,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    m5_image(&g, c, &shot.depth, 1024, 512, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
             VK_IMAGE_ASPECT_DEPTH_BIT);
    shot.views[0] = shot.views[1] = m5_view(100.0f, 512, 512, 0.0f);
    uint8_t* px = malloc(1024 * 512 * 4);
    int alpha[2][2];
    for (int on = 0; on < 2; on++) {
        c->pictureFade = on ? 0.25f : 0.0f;
        runOnce(c, flatGlowBody, &shot);
        m5_readback(&g, shot.colour.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 1024, 512, px);
        // The picture is 258 pixels across: its middle, and a tenth of the way in from its left edge
        alpha[on][0] = px[(256 * 1024 + 256) * 4 + 3];
        alpha[on][1] = px[(256 * 1024 + 153) * 4 + 3];
    }
    printf("  glow's alpha under the picture's middle and near its edge: %d %d, with the fade %d %d\n", alpha[0][0],
           alpha[0][1], alpha[1][0], alpha[1][1]);
    CHECK(alpha[0][0] == 0 && alpha[0][1] == 0 && alpha[1][0] == 0 && alpha[1][1] > 0);
    free(px);
    m5_image_free(c, &shot.colour);
    m5_image_free(c, &shot.depth);
    m5_video_free(c, &video);
    xrWorldDestroy(c);
    free(c);
}

// ---- native (lane splitcurve-160): a split's screens in the picture's own layer ---------------
// Each eye's pixel against the ray through it: the screen the hit test names, and the part of the
// picture it says is there, flat screens and bent ones, one in front of another, and nothing off them.

static void splitCode(float u, float v, float out[3]) {
    out[0] = u;
    out[1] = v;
    out[2] = 0.5f;
}

typedef struct {
    RoomShot* shot;
    VkImageView src;
} SplitShot;

static void splitBody(XrCtx* ctx, VkCommandBuffer cmd, void* user) {
    SplitShot* ss = user;
    XrEyeTargets tg = shotTargets(ss->shot, cmd);
    MlxrPanelParams pp, screens[SPLIT_MAX];
    memset(&pp, 0, sizeof(pp));
    pp.src = ss->src;
    pp.segments = 96;
    pp.color[0] = pp.color[1] = pp.color[2] = pp.color[3] = 1.0f;
    int n = xrPictureSurfaces(ctx, ss->shot->views, &pp, screens);
    CHECK(n == splitCount(ctx->split.live));
    for (int k = 0; k < n; k++) {
        tg.clear = k == 0;
        if (k > 0) xrEyesBarrier(cmd, &tg);
        xrEyesPanel(ctx, cmd, &tg, &screens[k], NULL);
    }
}

// Native (lane detect-160): [screen] shape: the whole frame, no part of it cut, drawn at the size the shape comes to,
// and the glow round it in that shape
static void shapeGroup(void) {
    static const float WANT[] = { 16.0f / 9.0f, 4.0f / 3.0f, 1.6f, 16.0f / 9.0f, 64.0f / 27.0f, 32.0f / 9.0f };
    XrCtx* c = newCtx();
    m5_frame(&g, c, NULL, NULL);
    m5_video(&g, c, &video, 1920, 1080, splitCode);
    c->ambilightOn = 1;
    c->ambiIntensity = 1.0f;
    for (int k = 0; k < PICTURE_SHAPE_COUNT; k++) {
        c->pictureShape = k;
        CHECK(xrPictureShape(c, 1920, 1080) || k == PICTURE_SHAPE_SENT || k == PICTURE_SHAPE_16_9);
        int w = c->videoWidth, h = c->videoHeight;
        CHECK_NEAR((float)w / (float)h, WANT[k], 2e-3);
        WarpShot pic;
        memset(&pic, 0, sizeof(pic));
        pic.w = w;
        pic.h = h;
        m5_image(&g, c, &pic.target, w, h, VK_FORMAT_R8G8B8A8_UNORM,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        VkCommandBuffer cmd = m5_begin(&g);
        c->frameCmd = cmd;
        warpBody(c, cmd, &pic);
        c->frameCmd = VK_NULL_HANDLE;
        m5_submit(&g, cmd, NULL, 0);
        uint8_t* px = malloc((size_t)w * h * 4);
        m5_readback(&g, pic.target.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, w, h, px);
        int worst = 0;
        for (int y = 0; y <= 8; y++) {
            for (int x = 0; x <= 8; x++) {
                int at[2] = { x * (w - 1) / 8, y * (h - 1) / 8 };
                const uint8_t* p = &px[((size_t)at[1] * w + at[0]) * 4];
                int du = abs(p[0] - (int)(255.0f * (at[0] + 0.5f) / w)), dv = abs(p[1] - (int)(255.0f * (at[1] + 0.5f) / h));
                if (du > worst) worst = du;
                if (dv > worst) worst = dv;
            }
        }
        CHECK(worst <= 6);
        free(px);
        for (int i = 0; i < 4; i++) m5_frame(&g, c, glowBody, NULL);
        CHECK_NEAR(c->glowDrawnShape.aspect * WANT[k], 1.0, 2e-3);
        printf("  shape %d: a 1920x1080 frame at %dx%d, off by %d at most, the glow's screen %.3f\n", k, w, h, worst,
               (double)c->glowDrawnShape.aspect);
        m5_image_free(c, &pic.target);
    }
    m5_video_free(c, &video);
    xrWorldDestroy(c);
    free(c);
}

static void splitGroup(void) {
    enum { W = 1920, H = 804, EYE = 640 };
    XrCtx* c = newCtx();
    m5_frame(&g, c, NULL, NULL);
    m5_video(&g, c, &video, W, H, splitCode);
    WarpShot pic;
    memset(&pic, 0, sizeof(pic));
    pic.w = W;
    pic.h = H;
    m5_image(&g, c, &pic.target, W, H, VK_FORMAT_R8G8B8A8_UNORM,
             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
             VK_IMAGE_ASPECT_COLOR_BIT);
    VkCommandBuffer cmd = m5_begin(&g);
    c->frameCmd = cmd;
    warpBody(c, cmd, &pic);
    c->frameCmd = VK_NULL_HANDLE;
    m5_submit(&g, cmd, NULL, 0);
    uint8_t* from = malloc((size_t)W * H * 4);
    m5_readback(&g, pic.target.img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, W, H, from);
    cmd = m5_begin(&g);
    mlxr_barrier(cmd, pic.target.img.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    m5_submit(&g, cmd, NULL, 0);
    RoomShot shot;
    shotMake(c, &shot, EYE, EYE, 1);
    SplitShot ss = { &shot, pic.target.img.view };
    uint8_t* px = malloc((size_t)EYE * EYE * 4);
    c->cylinderSupported = 1;
    c->placementValid = 1;
    for (int crop = 0; crop < 2; crop++) {
        // 192 columns and 84 rows cut off: what a crop leaves is the picture the split divides
        c->cropX = crop ? 192 : 0;
        c->cropY = crop ? 84 : 0;
        c->videoWidth = W - c->cropX;
        c->videoHeight = H - c->cropY;
        c->picWidth = crop ? W : 0;
        c->picHeight = crop ? H : 0;
        for (int mode = SPLIT_TWO; mode < SPLIT_MODES; mode++) {
            xrSplitHold(c);
            xrSplitRelease(c, mode);
            // The first flat, the next bent less than the last, which stands in front of its neighbour
            SplitLayout* l = &c->split.layout[mode];
            int n = splitCount(mode);
            for (int i = 1; i < n; i++) {
                xrSplitSelect(c, i);
                xrSplitBend(c, i == n - 1 ? 1.0f : 0.5f);
            }
            c->screenPose.position.x -= 0.35f;
            c->screenPose.position.z += 0.4f;
            xrSplitSelect(c, 0);
            SplitPlace at[SPLIT_MAX];
            for (int i = 0; i < n; i++) xrSplitPlace(c, i, &at[i]);
            CHECK(at[0].radius == 0.0f && at[n - 1].radius > 0.5f && xrPictureProjected(c));
            splitOrder(at, n, c->split.order);
            CHECK(c->split.order[n - 1] == n - 1 && l->at[0].curve == 0.0f);
            runOnce(c, splitBody, &ss);
            // A software Vulkan filters with a few levels of noise either way; a picture out of its place is out
            // the same way all over, which the mean of each screen shows
            int seen[SPLIT_MAX] = { 0 }, bad = 0, off = 0, offBad = 0, worst = 0;
            long lean[SPLIT_MAX][2] = { { 0 } };
            for (int e = 0; e < 2; e++) {
                m5_readback(&g, shot.eye[e].img.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, EYE, EYE, px);
                const XrView* view = &shot.views[e];
                for (int y = 3; y < EYE; y += 7) {
                    for (int x = 3; x < EYE; x += 7) {
                        float u[5], v[5];
                        int on[5];
                        // a pixel an edge runs through, or beside one, says nothing
                        static const float DX[] = { 0, -1.5f, 1.5f, 0, 0 }, DY[] = { 0, 0, 0, -1.5f, 1.5f };
                        for (int k = 0; k < 5; k++) {
                            float tx = tanf(view->fov.angleLeft) + (tanf(view->fov.angleRight) - tanf(view->fov.angleLeft)) * ((float)x + 0.5f + DX[k]) / EYE;
                            float ty = tanf(view->fov.angleUp) + (tanf(view->fov.angleDown) - tanf(view->fov.angleUp)) * ((float)y + 0.5f + DY[k]) / EYE;
                            Vec3 d = vecNorm(quatRotate(view->pose.orientation, (Vec3){ tx, ty, -1.0f }));
                            XrPosef aim = view->pose;
                            aim.orientation = quatNorm((XrQuaternionf){ d.y, -d.x, 0.0f, 1.0f - d.z });
                            on[k] = xrSplitHit(c, aim, &u[k], &v[k]);
                        }
                        if (on[1] != on[0] || on[2] != on[0] || on[3] != on[0] || on[4] != on[0]) continue;
                        const uint8_t* p = px + ((size_t)y * EYE + x) * 4;
                        if (on[0] < 0) {
                            off++;
                            offBad += p[3] != 0;
                            continue;
                        }
                        seen[on[0]]++;
                        int sx = c->cropX + (int)(splitU(mode, on[0], c->videoWidth, u[0]) * (float)c->videoWidth);
                        int sy = c->cropY + (int)(v[0] * (float)c->videoHeight);
                        sx = sx >= W ? W - 1 : sx;
                        sy = sy >= H ? H - 1 : sy;
                        const uint8_t* q = from + ((size_t)sy * W + sx) * 4;
                        int d = abs(p[0] - q[0]) > abs(p[1] - q[1]) ? abs(p[0] - q[0]) : abs(p[1] - q[1]);
                        worst = d > worst ? d : worst;
                        bad += d > 8 || p[3] != 255;
                        lean[on[0]][0] += p[0] - q[0];
                        lean[on[0]][1] += p[1] - q[1];
                    }
                }
            }
            printf("  split %s%s: %d, %d, %d pixels on the screens, the furthest %d from the picture's; %d off them\n",
                   splitName(mode), crop ? ", cropped" : "", seen[0], seen[1], seen[2], worst, off);
            CHECK(bad == 0 && offBad == 0 && off > 500);
            for (int i = 0; i < n; i++) {
                CHECK(seen[i] > 100);
                for (int a = 0; a < 2 && seen[i] > 0; a++) {
                    float mean = (float)lean[i][a] / (float)seen[i];
                    if (fabsf(mean) >= 0.7f) printf("  screen %d leans %.2f %s\n", i, mean, a ? "down" : "across");
                    CHECK(fabsf(mean) < 0.7f);
                }
            }
            xrSplitReset(c);
        }
    }
    CHECK(!xrPictureProjected(c));   // flat again: quads, and none of this
    free(px);
    free(from);
    shotFree(c, &shot);
    m5_image_free(c, &pic.target);
    m5_video_free(c, &video);
    xrWorldDestroy(c);
    free(c);
}

int main(int argc, char** argv) {
    const char* grp = argc > 1 ? argv[1] : "all";
    int all = !strcmp(grp, "all");
    int gpu = m5_gpu_init(&g);
    if (gpu != 0) {
        fprintf(stderr, "no Vulkan device\n");
        return gpu == M5_GPU_NO_DEVICE ? 77 : 1;
    }
    // The rooms' atlases are ASTC: on a device without textureCompressionASTC_LDR
    // (lavapipe) no room loads, so the groups that draw one skip there
    // Native (lane beam-streak): leaks, timing and eye_images draw the Frame's own controller models
    // too, which are never in git (frameModelsHere), so they skip the same way without them
    int skipped = 0;
    int frame = frameModelsHere();
    int roomsAndModels = g.astc && frame;
    if (g.astc && !frame) {
        printf("no Frame controller models in %s/models (made by packaging/install.sh from SteamVR): "
               "the groups that draw them skip\n", MLXR_ASSETS_DIR);
    }
    if (all || !strcmp(grp, "leaks")) {
        if (roomsAndModels) leaksGroup();
        else skipped++;
    }
    if (all || !strcmp(grp, "timing")) {
        if (roomsAndModels) timingGroup();
        else skipped++;
    }
    if (all || !strcmp(grp, "glow")) glowGroup();
    if (all || !strcmp(grp, "pair_notice")) pairNoticeGroup();
    if (all || !strcmp(grp, "room_detail")) roomDetailGroup();
    if (all || !strcmp(grp, "curve")) curveGroup();
    if (all || !strcmp(grp, "edge_fade")) edgeFadeGroup();
    if (all || !strcmp(grp, "supersample")) supersampleGroup();
    if (all || !strcmp(grp, "split")) splitGroup();
    if (all || !strcmp(grp, "shape")) shapeGroup();
    if (all || !strcmp(grp, "frame_models")) frameModelsGroup();
    if (all || !strcmp(grp, "model_kind")) modelKindGroup();
    if (all || !strcmp(grp, "eye_images")) {
        if (roomsAndModels) eyeImagesGroup();
        else skipped++;
    }
    m5_gpu_free(&g);
    if (skipped) printf("%d group(s) skipped: %s\n", skipped,
                        g.astc ? "no Frame controller models" : "no textureCompressionASTC_LDR for the rooms' atlases");
    if (skipped && !all) return 77;
    char name[32];
    snprintf(name, sizeof(name), "m5 world %s", grp);
    return checksDone(name);
}
