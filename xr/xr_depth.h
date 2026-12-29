// Moonlight XR Native: realtime 2D to 3D (M6). Upstream's xr_depth.c (the
// downscale capture, the readback the stage thread finishes, the map upload)
// and the 3D half of xr_gl.c's renderVideoFrame (upsample, offset search, a
// warp per eye with opposite disparity), rewritten for Vulkan around lane D's
// depth engine (depth/depth_engine.h) and lane S's passes. GPLv3.
//
//   frame loop   xrDepthFrame once a display frame: the engine's lifecycle
//                (started the first time the 3D is on, flat with a toast on
//                FAILED), the governor's rate, the newest map copied into
//                the next of DEPTH_TEX_COUNT depth textures (staging buffer
//                per texture, nothing allocated per frame), the end of a
//                stereoWaiting
//   frame loop   xrDepthPicture before a picture is warped: when the engine
//                says a capture is due, mlxr_pass_downscale into the model
//                sized image and a copy into one of DEPTH_PAIRS host visible
//                buffers, keyed by the frame's timeline value; the upsample
//                and the offset search; what each eye's warp takes
//   frame loop   xrDepthRecordWarp: one mlxr_pass_warp per eye into the
//                halves of a double wide target; xrDepthRecordWarpEyes
//                (native, lane eye-swapchains) into an image per eye
//   frame loop   xrDepthSubmitted after the submission: the captures it
//                carries go to the stage thread
//   stage thread waits for the timeline value, mlxr_depth_submit()s the
//                mapped pixels (model input conversion and the scene cut
//                check happen in there), frees the buffer
//   depth thread (the engine's) runs the model and normalises the map
#ifndef XR_DEPTH_H
#define XR_DEPTH_H

#include "xr_renderer.h"
#include "passes.h"
#include "depth_engine.h"

struct Settings;

// The engine behind the 3D, as a table so the tests can put a fake one in
// (tests/m6). The real one is depth/depth_engine.h, present when the depth
// library is built in (MLXR_HAVE_DEPTH).
typedef struct XrDepthEngineOps {
    const MlxrDepthModelSpec* (*spec)(MlxrDepthModelId id);
    MlxrDepthEngine* (*start)(const MlxrDepthConfig* cfg);
    int (*stop)(MlxrDepthEngine* e);  // 1: the thread was let go (mlxr_depth_stop)
    MlxrDepthState (*state)(MlxrDepthEngine* e);
    MlxrDepthState (*waitReady)(MlxrDepthEngine* e, int timeoutMs, char* err, size_t errLen);
    void (*size)(MlxrDepthEngine* e, int* w, int* h);
    void (*setRate)(MlxrDepthEngine* e, int perSecond);
    void (*setParams)(MlxrDepthEngine* e, const MlxrDepthParams* p);
    void (*reset)(MlxrDepthEngine* e);
    int (*due)(MlxrDepthEngine* e, int64_t nowNs);
    int (*submit)(MlxrDepthEngine* e, const uint8_t* rgba, size_t stride, int w, int h, int flip,
                  uint64_t frameId, int64_t captureNs);
    const MlxrDepthResult* (*acquire)(MlxrDepthEngine* e, uint64_t haveSeq);
    void (*release)(MlxrDepthEngine* e, const MlxrDepthResult* r);
    void (*stats)(MlxrDepthEngine* e, MlxrDepthStats* s);
    void (*trim)(MlxrDepthEngine* e);  // may be NULL
} XrDepthEngineOps;

// How long the model has nothing to do before its engine is trimmed, 30 s (a variable for the tests)
extern int64_t xrDepthTrimNs;

// The engine in use (NULL: none, the models are unavailable). Set before
// xrApplySettings: the host hands in xrDepthRealOps() when the depth library
// is built in (MLXR_HAVE_DEPTH), the tests a fake.
const XrDepthEngineOps* xrDepthEngineOps(void);
void xrDepthSetEngineOps(const XrDepthEngineOps* ops);
// depth/depth_engine.h's, in xr_depth_engine.c (library mlxr_xrdepth, only
// with ncnn)
const XrDepthEngineOps* xrDepthRealOps(void);

// config.ini's 3D choices into the context: stereoMode from depth_source
// (a model whose file is in assets/depth, a test pattern, or off with the
// reason in depthReason), the switch as it was last left, the debug view.
// Called from xrApplySettings, after ctx->assetsDir is known.
void xrDepthConfigure(XrCtx* ctx, const struct Settings* s);
// The model's file for the session's model, "" when there is none
const char* xrDepthModelPath(XrCtx* ctx);

// The width of the picture's swapchain (and the curved picture's own image)
// for a picture this wide: double with a stereo mode, as upstream's chain
int xrDepthChainWidth(XrCtx* ctx, int pictureWidth);

// Native (PLAN 4.3): the 3D tab's 3D source row (STEREO_SOURCE_*), live.
// SBS and Top-bottom make the mode DEPTH_MODE_SBS (no model runs), Depth
// goes back to what depth_source gave (off if the model gave up). Any change
// switches the 3D on, as a preset does. 1 when something changed.
int xrDepthSetSource(XrCtx* ctx, int source);

// ---- the 3D a tag in the app's name starts (native, lane sbs-ipd; core/xr_stream3d.h) ----
// It outlives the context (Switch to Flat and back) and never goes into the Settings.
// A stream of app starts, on any thread before its first picture: a tag in the name ("Game [SBS]") takes the 3D
// source for this stream and turns the 3D on, unless profileSets (the app's settings profile has a 3D source,
// which config.ini holds during the stream). Not for a reconnect: that is the same stream. Logs where the 3D
// source came from.
void xrStream3dStart(const struct Settings* s, const char* app, int profileSets);
// The stream is over: the settings' own 3D again
void xrStream3dEnd(void);
// The 3D source and switch in force with these settings
void xrStream3dInForce(const struct Settings* s, int* source, int* stereo);
// The picture the screen's Size is kept at for a decoded frame of frameW x frameH: one eye's of a full size pair, its
// 3D on or off (xrDepthPairShape without a session, for the flat window)
void xrStream3dPictureSize(const struct Settings* s, int frameW, int frameH, int* w, int* h);
// Native (lane detect-160): and the size the flat window shows it at, a pair with both its halves
void xrStream3dWholeSize(const struct Settings* s, int frameW, int frameH, int* w, int* h);
// Native (lane detect-160): [3d] pair_notice, said once a stream when a picture shown as 2D looks like a pair
// (xr_pairlook.h). On: the setting and the notices are, the 3D is off and neither the settings, a tag, a profile nor
// the user has a 3D source for this stream (the last three hold with the next look, xrPairLookDue). Nothing is drawn
// or read for it otherwise.
int xrPairLookOn(const XrCtx* ctx);
int xrPairLookDue(const XrCtx* ctx, int64_t now);
#define PAIR_NOTICE_NS 6000000000LL   // how long it stays up, two lines to read
// The notice's two lines for a pair of this STEREO_SOURCE_*: what it looks like, and how to see it in 3D
void xrPairNoticeText(const XrCtx* ctx, int kind, char* text, size_t textCap, char* more, size_t moreCap);
// The copy asked for is there, 32x32 RGBA8
void xrPairLook(XrCtx* ctx, int64_t now, const unsigned char* rgba);
// Once a frame, before xrDepthFrame: takes a start or an end into the context
void xrStream3dFrame(XrCtx* ctx, const struct Settings* s);
// The headset's 3D switch (ctx->stereoLive) into the settings, but for one a tag turned on. 1 when they changed.
int xrStream3dStoreStereo(XrCtx* ctx, struct Settings* s);
// The same, but for a switch the user didn't turn: the model gave up, or the heat guard stopped the 3D. A pair
// from the PC picked after the model gave up is the user's again.
int xrDepthStoreSwitch(XrCtx* ctx, struct Settings* s, int heatStopped);
// And a source picked on the 3D tab: what the settings should hold for it (setting: what they hold now)
int xrStream3dStoreSource(XrCtx* ctx, int source, int setting);
// Native (1.3.3): the 3D tab's Depth model row, a depth_source naming a model
// (DEPTH_SOURCE_FULL, _LIGHT or _EDGEPAD). With the depth model in force and
// that model's file there, the next xrDepthFrame stops the engine, frees its
// GPU work (after the device is idle) and starts again with it, the 3D
// waiting flat for its first map. 1 when the change is under way.
int xrDepthChangeModel(XrCtx* ctx, int source);
// Native (lane perapp-160): the settings' 3D source and depth model, after another app's look (or none) went into them.
// The next xrStream3dFrame takes the source in, with a tag in the app's name over it as ever.
void xrDepthLook(XrCtx* ctx, const struct Settings* s);
// The depth_source in force for the 3D tab's row: the model chosen last, or
// the session's, as its config.ini value; -1 for none (the 3D off, SBS)
int xrDepthModelSource(XrCtx* ctx);
// The picture one eye sees from a decoded frame this size: half the frame
// for a full size pair (ctx->sbsFull: 3840x1080 side by side is 1920x1080),
// else the frame (a half size pair is stretched back to the frame's shape).
// Native (lane picture-160): with the 3D off a pair is the whole frame
void xrDepthPictureSize(XrCtx* ctx, int frameW, int frameH, int* w, int* h);
// The same with the 3D on, whether it is or not: the shape the screen's saved Size is kept for, so the 3D's
// switch never changes config.ini
void xrDepthPairShape(XrCtx* ctx, int frameW, int frameH, int* w, int* h);
// Native (lane detect-160): and with it off: a pair's two halves, else the same
void xrDepthWholeSize(XrCtx* ctx, int frameW, int frameH, int* w, int* h);
// How far the convergence track moves the left eye's half sideways, as a
// fraction of its width (the right eye's the other way): 0 at 0.5, up to
// SBS_SHIFT_MAX at either end, positive (behind the screen) above 0.5
float xrDepthSbsShift(float convergence);
// Where a point on the picture (u, v, 0..1 from the top left) is on the PC's
// desktop, as a fraction of it: with a host-rendered pair the desktop holds
// both eyes, and the pointer goes to the left (or top) eye's half (with the
// 3D off the whole desktop is shown, and it goes where it points). Native
// (PLAN 4b.6): through the zoom first (the part of the picture shown), so the
// zoom is inside the half
void xrDepthPointerUv(XrCtx* ctx, float* u, float* v);

// Once a display frame on the frame loop, after the input pass and before a
// picture is drawn. With ctx->frameCmd recording, a new map goes into the
// next depth texture.
void xrDepthFrame(XrCtx* ctx);

// What one picture's warp takes, per eye, on top of the video, the grade
// and the sharpening (filled by xrDepthPicture)
typedef struct XrDepthDraw {
    int eyes;              // 1 flat (into the left half, or the whole of a mono target), 2 stereo
    int upsampled, occluded;
    MlxrWarpParams eye[2]; // depth, offsets, disparity, eye, convergence, ... (video and grade left 0)
} XrDepthDraw;

// Before a picture is warped (a new decoded frame: newFrame 1; or the one
// in hand drawn again), into ctx->frameCmd: the capture for the model when
// one is due, the upsample and the offset search, and each eye's warp
// parameters. frameIndex counts the stream's frames, frameNs is when this
// one arrived (CLOCK_MONOTONIC).
void xrDepthPicture(XrCtx* ctx, const MlxrVideo* video, int newFrame, uint64_t frameIndex, int64_t frameNs,
                    XrDepthDraw* out);

// The warp of every eye the draw asks for: eye e into target->rect moved
// right by e times its width (upstream's glViewport(eye * videoWidth, ...)).
// common carries the video, the grade, the tint and the sharpening.
void xrDepthRecordWarp(XrCtx* ctx, VkCommandBuffer cmd, const MlxrTarget* target, const MlxrWarpParams* common,
                       const XrDepthDraw* draw);
// Native (lane eye-swapchains): the same with each eye's own target (eye e
// into eyes[e], an image of its own for the curved and 3D picture)
void xrDepthRecordWarpEyes(XrCtx* ctx, VkCommandBuffer cmd, const MlxrTarget eyes[2], const MlxrWarpParams* common,
                           const XrDepthDraw* draw);

// After the frame's submission that signalled serial on ctx->gpuTimeline:
// the captures it recorded go to the stage thread
void xrDepthSubmitted(XrCtx* ctx, uint64_t serial);

// The 5 s stats line's 3D part and the Stats overlay's lines ("" without a
// stereo mode). The line's counters start again after each call.
void xrDepthStatsLine(XrCtx* ctx, char* buf, int len);
void xrDepthOverlay(XrCtx* ctx, char* buf, int len);

// Numbers for tests and the report
typedef struct XrDepthInfo {
    int engineState;       // -1 not started, else MlxrDepthState
    int mapW, mapH;
    uint64_t captures;     // downscales recorded
    uint64_t submitted;    // handed to the engine by the stage thread
    uint64_t submitFailed;
    uint64_t skipsNoPair;  // a capture was due with both buffers in use
    uint64_t uploads;      // maps copied into a depth texture
    uint64_t uploadBlocked;// a slot the GPU could still be reading (must stay 0)
    uint64_t pairReuseBad; // a buffer recorded into while the stage thread held it (must stay 0)
    uint64_t lastFrameId;  // of the newest map uploaded
    uint64_t frameIdBackwards; // maps whose frame id went backwards (must stay 0)
    int readIndex;
    int rateSet;           // the rate last handed to the engine
    double ageMsAvg;       // capture to display, over the stats window
    double ageFramesAvg;
    float stageWaitMsAvg;  // timeline wait in the stage thread
    float submitMsAvg;     // mlxr_depth_submit
    // the engine's own (MlxrDepthStats), when it is ready
    uint64_t maps, replaced;
    float mapsPerSecond, modelMsAvg, modelMsP95, latencyMsAvg, loadMs, warmupMs;
    int threads;
    VkImageView depthView[DEPTH_TEX_COUNT];
    VkImage depthImage[DEPTH_TEX_COUNT];
    VkImage upsampleImage, offsetImage, downscaleImage;
} XrDepthInfo;
void xrDepthGetInfo(XrCtx* ctx, XrDepthInfo* info);

// End of the session (the device idle): stage thread joined, engine stopped,
// everything freed
void xrDepthDestroy(XrCtx* ctx);

#endif
