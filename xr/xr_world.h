// Moonlight XR Native: the GPU side the ported room, glow and controller
// models share (xr_world.c). Upstream's GL code made its swapchains, buffers
// and textures with the GL context current and let the driver order the work;
// natively each of them records into the frame's one command buffer
// (ctx->frameCmd), images acquired on the way are released by the host after
// the submission, and anything a frame in flight may still read is freed only
// once the GPU has passed the serial that last used it. GPLv3.
#ifndef XR_WORLD_H
#define XR_WORLD_H

#include "xr_renderer.h"
#include "passes.h"
#include "room_gpu.h"
#include "xr_vk.h"

// ---- small helpers ---------------------------------------------------------------
// An image of the app's own with one view, left UNDEFINED
int xrVkImageMake(XrCtx* ctx, XrVkImage* img, int w, int h, VkFormat format, VkImageUsageFlags usage,
                  VkImageAspectFlags aspect);
void xrVkImageFree(XrCtx* ctx, XrVkImage* img);
// Moves an image to a layout from the one it was left in (ctx->frameCmd)
void xrVkImageTo(XrCtx* ctx, XrVkImage* img, VkImageAspectFlags aspect, VkImageLayout to);
// The rooms' loader's view of the device
MlxrGpu xrWorldGpu(XrCtx* ctx);

// Upstream's createArtSwapchain: an R8G8B8A8_SRGB swapchain made mid session
// (counted in swapchainsAlive), its images and a view of each
int createArtSwapchain(XrCtx* ctx, int width, int height, const char* what, XrSwapchain* out,
                       XrSwapchainImageVulkan2KHR** images, VkImageView** views, uint32_t* count);
void destroyArtSwapchain(XrCtx* ctx, XrSwapchain* swapchain, XrSwapchainImageVulkan2KHR** images,
                         VkImageView** views, uint32_t* count);
// Acquires and waits for an image (0 on failure, nothing left acquired)
int xrArtAcquire(XrSwapchain swapchain, const char* what, uint32_t* index);

// The depth image the room and the models draw with, at least w x h, in
// DEPTH_STENCIL_ATTACHMENT_OPTIMAL after this (ordered after any earlier
// depth pass of the frame)
VkImageView xrWorldDepth(XrCtx* ctx, int w, int h);

// ---- native (lane eye-swapchains): an image per eye ---------------------------------------
// SteamVR 2.18's client library downsamples, every frame, in a pass inside our
// process, any scene texture past STEAMVR_TEXTURE_MAX (3458) on a side
// (rooms/room_logic.h). Both eyes side by side in one swapchain went past it
// at the recommended 2160 per eye, so every projection layer has a swapchain
// per eye: the two views of a layer each name their own XrSwapchainSubImage.
// One projection layer a frame still (xrWorldPlanLayers). The passes draw
// into an XrEyeTargets: an image per eye (the session), or the two halves of
// one side by side image (the tests' and the snapshot tool's readbacks:
// view[0] == view[1], x[1] == eyeW), drawn in one pass as before. Each eye is
// drawn once either way.
// Native (lane gpu-144): a surface the room is not shaded behind (XrEyeTargets.occluder): the
// picture's opaque middle, in the views' space, drawn into the room's depth first
typedef struct XrOccluder {
    XrPosef pose;                 // the surface's middle, as the panel pass places it
    float width, height, radius;  // radius 0: flat
    int segments;
} XrOccluder;

typedef struct XrEyeTargets {
    VkImage image[ROOM_EYES];     // for the barriers between two passes
    VkImageView view[ROOM_EYES];
    int x[ROOM_EYES];             // the eye's left edge in its image
    int eyeW, eyeH;
    VkFormat format;
    int clear;                    // the next panel pass clears each eye's rect first
    float clearColor[4];          // to this (premultiplied), nothing when zeroed (native, lane wave3-visual)
    // The depth the room's and the models' passes clear and use: eyeW x eyeH
    // at least for an image per eye, 2 eyeW x eyeH side by side
    VkImage depthImage;
    VkImageView depthView;
    // Native (lane gpu-144): the passes drawn into these targets chain (MlxrTarget.chain, depthView
    // attached by the pass that opens the chain); the caller ends it (mlxr_pass_chain_end) and
    // orders the shared depth between eyes. eyeMask, when not 0, the eyes drawn (bit per eye) of
    // an image per eye, for one chain per image. occluder: see XrOccluder (the room only).
    int chain;
    int eyeMask;
    const XrOccluder* occluder;
} XrEyeTargets;
XrEyeTargets xrEyesPerImage(const VkImage image[ROOM_EYES], const VkImageView view[ROOM_EYES], VkFormat format,
                            int eyeW, int eyeH);
XrEyeTargets xrEyesSideBySide(VkImage image, VkImageView view, VkFormat format, int eyeW, int eyeH);
// Both eyes in one image (one pass draws both)
int xrEyesShared(const XrEyeTargets* t);
// One eye's rect of its image as a pass target (clear from t->clear)
MlxrTarget xrEyeTarget(const XrEyeTargets* t, int eye);
// Orders the next pass after the last one, on each image (COLOR -> COLOR)
void xrEyesBarrier(VkCommandBuffer cmd, const XrEyeTargets* t);
// Points the targets at the room's and the models' shared depth image, made
// large enough (xrWorldDepth); 0 when it could not be made
int xrEyesWorldDepth(XrCtx* ctx, XrEyeTargets* t);
// mlxr_pass_panel for both eyes: pp's mvp[e] and uvRect[e] per eye (its
// eyeRect and eyes are filled here); src, when not NULL, the image each eye
// samples (an image per eye of a 3D picture), else pp->src for both
void xrEyesPanel(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* t, const MlxrPanelParams* pp,
                 const VkImageView* src);

// Native (lane splitcurve-160): what the picture's own projection layer draws of it, back to front, how many: the
// picture as pp has it, or each of a split's screens on its own surface, flat or bent, with its part of the one image
int xrPictureSurfaces(const XrCtx* ctx, const XrView* views, const MlxrPanelParams* pp, MlxrPanelParams out[SPLIT_MAX]);

// ---- the frame -------------------------------------------------------------------------
// Where the rooms and the controller model are read from: ./assets (the
// installed app runs from its own directory), else beside the binary, else
// the source tree's
void xrWorldFindAssets(XrCtx* ctx);
// Once the frame's command buffer is recording (ctx->frameCmd set) and the
// GPU has finished up to ctx->gpuDone: frees what is no longer in use, reads
// the last frame's timings, brings up the ambilight's images and the
// controller model, and gets the room ready (prepareRoom)
void xrWorldFrameBegin(XrCtx* ctx);
// Uploads recorded off the frame loop that must go ahead of the frame's own
// command buffer, in this submission; then the serial it signalled
int xrWorldTakeUploads(XrCtx* ctx, VkCommandBuffer* out, int max);
void xrWorldSubmitted(XrCtx* ctx, uint64_t serial);
// Releases the room's, the models' and the glow's swapchain images acquired
// this frame (after the submission that drew them)
void xrWorldReleaseImages(XrCtx* ctx);
// Everything, at the end of the session (the device idle)
void xrWorldDestroy(XrCtx* ctx);

// A new picture was drawn (upstream renderVideoFrame's ambilight part): the
// colour sample when the glow or a room wants it, the glow, the letterbox
// detection. A picture standing still: the glow drawn again when its switch
// or level moved (redrawGlow). Both record into ctx->frameCmd.
void xrWorldVideoFrame(XrCtx* ctx, const MlxrVideo* video);
void xrWorldStillFrame(XrCtx* ctx, const MlxrVideo* video);
// Whether the room up takes light from the picture: Screen light on and its Light level above 0. The
// colour sample is only taken for it.
int xrRoomLit(XrCtx* ctx);
// The stream stopped: nothing sampled from it stays
void xrWorldVideoGone(XrCtx* ctx);
// Whether the glow goes up flat this frame, and if so copies the newest glow
// into its swapchain (the quad layer's image)
void xrWorldFlatGlow(XrCtx* ctx, int curved);
// Whether the glow shows at all now (switch, level, a picture up)
int xrWorldGlowShown(XrCtx* ctx);
// The glow drawn level with the curved picture's surface, into a projection layer target (the curved picture's own; native, there being no
// cylinder layers): one draw per eye
void xrWorldCurvedGlow(XrCtx* ctx, const XrEyeTargets* target, const XrView* views);
// Native (lane gpu-144): whether the curved or flat glow drawn into the picture's layer leaves out
// what the picture's opaque middle covers (MLXR_GLOW_HOLE, default on)
int xrGlowHoleOn(void);
// Native: the flat glow drawn the same way, into the picture's own projection
// layer under the picture (flat in 3D): SteamVR puts quad layers over a
// projection layer whatever their order, so the glow quad would cover it
void xrWorldFlatGlowInto(XrCtx* ctx, const XrEyeTargets* target, const XrView* views);

// The room's own pass into any target (renderRoom's draw; the snapshot tool
// draws through it too). The colour images in COLOR_ATTACHMENT_OPTIMAL, the
// depth (target->depthView) in DEPTH_STENCIL_ATTACHMENT_OPTIMAL. Native (lane
// eye-swapchains): an image per eye or both side by side (XrEyeTargets).
// Whether the rooms are drawn reduced (env_res_auto under load, or
// MLXR_ROOM_REDUCED=1), and the size to draw into an image of w x h then:
// three quarters each way, the image itself kept
int xrRoomReduced(const XrCtx* ctx);
void xrRoomDrawSize(const XrCtx* ctx, int w, int h, int* outW, int* outH);
// For the stats line: "" with neither switch on
const char* xrRoomDetailText(const XrCtx* ctx);
void xrRoomRecord(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views);
// The models' pass the same way, clearing round them
void xrModelRecord(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views);
// The resident room's style (0 none) and whether a load is under way
int xrRoomResident(XrCtx* ctx);
// Native: frames the room was drawn on and frames it kept an older image on,
// since the last call (the 5 s stats line)
void xrRoomTakeCounts(int* drawn, int* stale);
// MLXR_ROOM_FSR, read once: the room's shading rate in the eyes' own pass (1, 2 or 4), 0 when unset
int xrRoomFsrSwitch(void);
// Native: one projection layer a frame (XrCtx roomInPicture and the rest).
// pictureProjected: the picture's own projection layer goes up this frame.
// Decided after updateControllerModels and before anything draws.
void xrWorldPlanLayers(XrCtx* ctx, int pictureProjected);
// 0 with MLXR_ONE_PROJECTION=0
int xrOneProjection(void);
// Native (lane pass-160): the passthrough window (xr_passwin.c). The layer it goes in, decided with the others;
// taken out of what an image has so far, in the next pass or the chain that is open; and a whole layer image
// with it, for a flat picture: the room or the void's colour, the glow, the opening, the models
void xrPassWinPlan(XrCtx* ctx, int pictureProjected);
void xrPassWinCut(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views);
void xrPassWinRecord(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views, int room,
                     int models);
// The room as the background of another layer's image, clearing it, from that
// layer's views; 1 if it drew
int xrRoomRecordInto(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views);
// The models over what an image already holds (the picture's or the room's),
// from that image's views (the target's images, for the barrier)
void xrModelRecordOver(XrCtx* ctx, VkCommandBuffer cmd, const XrEyeTargets* target, const XrView* views);
int xrRoomLoading(XrCtx* ctx);
// Rooms freed since the start and rooms waiting on the GPU (tests)
int xrRoomsRetired(XrCtx* ctx);
// Native, for the rooms: let the loader finish and adopt what it made
// (tests, the snapshot tool; the frame loop polls instead)
void xrRoomWaitLoader(XrCtx* ctx);

// ---- GPU time ----------------------------------------------------------------------------
// M6: the depth model's capture (downscale + readback copy), the depth
// upsample and the offset search have their own
enum { GPU_WARP, GPU_GLOW, GPU_ROOM, GPU_MODELS, GPU_CURVE, GPU_DOWNSCALE, GPU_UPSAMPLE, GPU_OFFSET, GPU_PREPASS, GPU_SECTIONS };
void xrGpuTimeBegin(XrCtx* ctx, int section);
void xrGpuTimeEnd(XrCtx* ctx, int section);
// The averages since the last call, for the stats line ("" when none)
void xrGpuTimesLine(XrCtx* ctx, char* buf, int len);
// Native (lane gpu-144): the curved picture's chain this frame carries the room, so its time
// (room, glow, picture and models in one rendering, not timed apart) stands in for the room's in
// the 3D rate budget
void xrGpuCurveCarriesRoom(XrCtx* ctx);
// Native (lane frames-in-flight): returns once the GPU has finished the submission that signals
// serial (at once when ctx->gpuDone is already past it), and moves ctx->gpuDone up to where the
// GPU is. For CPU writes into memory a frame still in flight may read (the atlas staging, the
// software picture's staging). Native (lane fif-sync): a serial past ctx->gpuSubmitted waits for
// that one instead, and the wait gives up (logged) after 250 ms rather than hang the loop
void xrGpuWaitFor(XrCtx* ctx, uint64_t serial);
// The averages of one section since the last xrGpuTimesLine (0 when none)
double xrGpuTimeAvg(XrCtx* ctx, int section, int* samples);

// ---- the click (xr_session.c sets the player) --------------------------------------------
// The input pass asked for a click this frame (IN_CLICK) and the setting is on
// (upstream XrRenderer.updateClickSound): calls the player, 1 if it did
extern void (*xrClickPlayer)(void);
int xrClickFrame(XrCtx* ctx, const float* in);
// Native (owner's request): the click helper's counters (audio/click.h
// MlxrClickStats: asked, capped, played, silenced, frames cut), 0 if it is not
// running; the session sets it with the player
extern int (*xrClickCounters)(long* out5);

#endif
