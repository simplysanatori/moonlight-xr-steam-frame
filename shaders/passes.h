// Moonlight XR Native: mlxr_passes, the Vulkan ports of Moonlight XR's GL ES
// programs (xr_shaders.c) as pipelines, and plain C calls that record each
// pass into a command buffer from a parameter struct. GPLv3.
//
// Device requirements: Vulkan 1.2 with VK_KHR_dynamic_rendering and
// VK_KHR_push_descriptor enabled; samplerYcbcrConversion enabled when the
// NV12 variants are built (info.nv12); samplerAnisotropy when
// info.atlasAnisotropy > 1.
//
// State: everything lives in the MlxrPasses object; there are no globals.
// The object is not thread safe: record from one thread at a time.
// Pipelines are built on first use of a (pass, video kind, target format)
// combination and kept; mlxr_passes_warm() builds one ahead of time.
//
// Layouts the record calls expect (the caller owns every barrier, see
// mlxr_barrier()):
//   every sampled input   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
//   every colour target   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
//   every depth target    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL (no
//                         separateDepthStencilLayouts needed)
// Each record call begins and ends its own dynamic rendering instance, so
// barriers go between calls, never inside one.
//
// Orientation: row 0 of every image is the top of the picture, the way the
// decoder writes it and the Vulkan compositor reads it. Upstream's GL images
// were bottom row first, and its passes read and wrote the same memory rows
// as these do, so no pass flips anything (see docs/dev/reports/shaders.md).
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

// The colour sample the ambilight and the room's light come from, and the
// glow image (xr_glow.h AMBI_SAMPLE_TEX and GLOW_TEX)
#define MLXR_AMBI_TEX 32
#define MLXR_GLOW_TEX 256
// Floats a vertex in the room's buffer (upstream ROOM_VERTEX_FLOATS) and in
// the controller model's (ROOM_MESH_VERTEX_FLOATS)
#define MLXR_ROOM_VERTEX_FLOATS 10
#define MLXR_MODEL_VERTEX_FLOATS 11
// New: a vertex of the textured controller model (tools/frame-models, MXFM):
// position 3, normal 3, tangent 4 (w the bitangent's sign), uv 2
#define MLXR_MODEL_TEX_VERTEX_FLOATS 12
// The format of every intermediate a pass writes and a later pass samples:
// downscale, upsample, offset and ambi, as upstream's GL_RGBA8
#define MLXR_PASS_FORMAT VK_FORMAT_R8G8B8A8_UNORM

typedef struct MlxrPasses MlxrPasses;

typedef enum MlxrVideoKind {
    MLXR_VIDEO_YUV420P = 0, // three R8_UNORM planes, Y full size, U and V half (software decode)
    MLXR_VIDEO_NV12 = 1,    // G8_B8R8_2PLANE_420_UNORM through the library's VkSamplerYcbcrConversion
    // Native (lane hdr10): 10-bit, planes[0] Y (R16_UNORM) and planes[1] CbCr (R16G16_UNORM, half size), the
    // 10 bits at the top of 16 as P010 keeps them, chroma sited left; converted in the shader by `colour`, HDR
    // tone mapped to the SDR screen, and dithered to the 8-bit target by the warp
    MLXR_VIDEO_P010 = 2,
    // Pre-decoded RGBA8_UNORM in planes[0] (single linear sampler2D), used by the 3D mono pre-pass so
    // downscale, upsample, and both stereo warp eyes avoid redundant P010/HDR/guidedChroma work
    MLXR_VIDEO_RGBA = 3,
} MlxrVideoKind;

// Native (lane hdr10): MlxrVideo.colour, the 10-bit kind's colour description
#define MLXR_COLOUR_FULL_RANGE 1u // else limited (video) range
#define MLXR_COLOUR_BT2020 2u     // BT.2020 matrix and primaries (else BT.709)
#define MLXR_COLOUR_PQ 4u         // SMPTE ST 2084 transfer (HDR10)
#define MLXR_COLOUR_HLG 8u        // ARIB STD-B67 transfer
// The peak a PQ picture is fitted from until one is known (FramePlayerX's DEFAULT_PEAK), in nits
#define MLXR_HDR_DEFAULT_PEAK 1000.0f
// The PQ code (0..1) of a brightness in nits
float mlxr_pq_from_nits(float nits);


// Where the 4:2:0 chroma samples sit. LEFT is H.264/HEVC's default
// (chroma_sample_loc_type 0: co-sited with the even luma column, midway
// between rows); CENTER is midway on both axes (what xr/shaders/yuv420p.frag
// in M1 assumes).
typedef enum MlxrChroma {
    MLXR_CHROMA_LEFT = 0,
    MLXR_CHROMA_CENTER = 1,
} MlxrChroma;

typedef struct MlxrPassesInfo {
    VkPhysicalDevice phys;
    VkDevice device;
    VkPipelineCache cache;       // may be VK_NULL_HANDLE
    int nv12;                    // also build the NV12 variants (VkSamplerYcbcrConversion)
    MlxrChroma nv12Chroma;       // chroma siting the NV12 conversion assumes
    float atlasAnisotropy;       // room atlas sampler; 0 or 1 is off
    int fsrPipeline;             // device enabled VK_KHR_fragment_shading_rate pipelineFragmentShadingRate
    int nv12FullRange;           // the 8-bit video is full range (0-255), not limited (16-235)
} MlxrPassesInfo;

int mlxr_passes_create(const MlxrPassesInfo* info, MlxrPasses** out);
void mlxr_passes_destroy(MlxrPasses* p);

// Once, before the first pass is recorded: clears the 1x1 white image the
// library stands in for a missing input (a mono warp's depth, a room part
// with no atlas) and moves it to SHADER_READ_ONLY_OPTIMAL.
void mlxr_passes_prepare(MlxrPasses* p, VkCommandBuffer cmd);

// The NV12 conversion (NULL without info.nv12). Every image view sampled
// through the NV12 path must be made with it (VkSamplerYcbcrConversionInfo
// in the view's pNext); mlxr_passes_nv12_view() does that for a plain
// G8_B8R8_2PLANE_420_UNORM image.
VkSamplerYcbcrConversion mlxr_passes_nv12_conversion(const MlxrPasses* p);
VkResult mlxr_passes_nv12_view(const MlxrPasses* p, VkImage image, VkImageView* out);
// What the NV12 conversion ended up with (the device may refuse linear
// chroma filtering or a siting): VK_FILTER_*, VK_CHROMA_LOCATION_* x and y
void mlxr_passes_nv12_caps(const MlxrPasses* p, VkFilter* chromaFilter, VkChromaLocation* x, VkChromaLocation* y);

typedef enum MlxrPassId {
    MLXR_PASS_WARP = 0,     // FRAGMENT_SRC: colour pass, grade, tint, 3D warp, (new) sharpen
    MLXR_PASS_UPSAMPLE,     // UPSAMPLE_FRAGMENT_SRC
    MLXR_PASS_OFFSET,       // OFFSET_FRAGMENT_SRC
    MLXR_PASS_DOWNSCALE,    // DOWNSCALE_FRAGMENT_SRC
    MLXR_PASS_AMBI,         // AMBI_FRAGMENT_SRC ("frame colour sample")
    MLXR_PASS_GLOW_ZONES,   // new (issue #7): the glow's zone colours
    MLXR_PASS_GLOW_SPREAD,  // new (issue #7): those spread round the edge
    MLXR_PASS_BACKLIGHT,    // new (issue #7): the glow image
    MLXR_PASS_ROOM,         // ROOM_VERTEX_SRC + ROOM_FRAGMENT_SRC
    MLXR_PASS_MODEL,        // MODEL_VERTEX_SRC + MODEL_FRAGMENT_SRC
    MLXR_PASS_SUPERSAMPLE,  // new: app side supersampling (no FB layer settings on the Frame)
    MLXR_PASS_PANEL,        // new: texture on a flat or curved surface (no cylinder layers on the Frame)
    MLXR_PASS_MODEL_TEX,    // new: the textured controller model (the Frame's own, mlxr_pass_model with textured)
    MLXR_PASS_PANEL_DEPTH,  // new (lane gpu-144): a panel's surface into the depth only (the room's occluder)
    MLXR_PASS_BLIT,         // fullscreen bilinear blit of an offscreen colour target (half-res room -> eye)
    // Native (lane picture-160): the same programs with the picture's edges faded, only used with a fade
    MLXR_PASS_WARP_FADE,
    MLXR_PASS_SUPERSAMPLE_FADE,
    MLXR_PASS_PANEL_FADE,
    MLXR_PASS_PANEL_ERASE,  // native (lane pass-160): and that one taking away what is under it, colour and alpha
    MLXR_PASS_COUNT
} MlxrPassId;

// Builds the pipeline a record call would build on first use. depthFormat
// matters for ROOM and MODEL only.
int mlxr_passes_warm(MlxrPasses* p, MlxrPassId pass, MlxrVideoKind kind, VkFormat colorFormat, VkFormat depthFormat);

// Where a pass draws
typedef struct MlxrTarget {
    VkImageView view;
    VkFormat format;      // the view's format: picks the pipeline, and an _SRGB format turns on OUT_LINEAR
    VkRect2D rect;        // render area, viewport and scissor
    int clear;            // clear the rect to clearColor before drawing (else load)
    float clearColor[4];
    // Native (lane gpu-144): 1 leaves the rendering open after the draw, and draws into one a chained
    // pass left open rather than beginning its own (no store and load of the image between them, which
    // on the Adreno's tiles is a full image's write and read). mlxr_pass_chain_end closes it. The
    // pass that opens a chain attaches chainDepth (cleared), if set, so the passes after it that need
    // a depth (the room's, the models') can join; chainDepthFormat is its format.
    int chain;
    VkImageView chainDepth;
    VkFormat chainDepthFormat;
} MlxrTarget;

// Native (lane gpu-144): ends the rendering a chained pass left open, if one is
void mlxr_pass_chain_end(MlxrPasses* p, VkCommandBuffer cmd);

typedef struct MlxrVideo {
    MlxrVideoKind kind;
    VkImageView planes[3];       // YUV420P: Y, U, V. NV12: planes[0], made with the NV12 conversion
    uint32_t width, height;      // the picture, in luma pixels
    uint32_t texWidth, texHeight; // the luma allocation when the decoder pads it (0: same as the picture)
    MlxrChroma chroma;           // YUV420P only (NV12's is fixed in the conversion)
    uint32_t colour;             // native (lane hdr10): P010 only, MLXR_COLOUR_* bits
    float hdrPeak;               // native (lane hdr10): P010 with PQ or HLG, the scene's peak in nits (0: default)
    float hdrWhite;              // native (lane hdr10): the screen's white HDR is fitted to, in nits (0: 200)
    // native (lane hdr10): HDR's Black level (-50..50, 0 as it is) and HDR saturation less one (-1..0.5 for 0 to
    // 150 %, 0 as it is)
    float hdrBlack;
    float hdrSaturationLess1;
    // RGBA only: the image holds more than 8 bits a channel (the 10-bit picture's 3D pre-pass,
    // MLXR_PREPASS_DEEP_FORMAT), so the warp dithers it down to an 8-bit target as it does P010
    int deep;
} MlxrVideo;

// The 3D pre-pass's image for a 10-bit picture: 10 bits a channel in the bytes of RGBA8 (a format
// every Vulkan device renders to and filters). The pre-pass of an 8-bit picture stays
// MLXR_PASS_FORMAT.
#define MLXR_PREPASS_DEEP_FORMAT VK_FORMAT_A2B10G10R10_UNORM_PACK32

// FRAGMENT_SRC. One eye per call: target.rect picks the half of a double
// wide image, as upstream's glViewport(eye * videoWidth, ...) did.
typedef struct MlxrWarpParams {
    MlxrVideo video;
    VkImageView depth;     // u_depth: RGBA8, depth in alpha (the raw map or the upsample); NULL: white
    VkImageView offsets;   // u_offsets: the offset pass's output; NULL: white (only read with occlusion)
    float disparity;       // u_disparity: +separation left eye, -separation right, 0 mono
    int eye;               // u_eyeIndex
    float convergence;     // u_convergence
    float dispTexels;      // u_dispTexels: separation * upsample width
    float lowResWidth;     // u_lowResWidth: the upsample's width
    float srcInset;        // u_srcInset: 0.5 / video width, or -1 for no hold
    float edgeFade;        // u_edgeFade: edge fade px / video width
    int occlusion;         // u_occlusion
    int depthCubic;        // u_depthCubic
    int showDepth;         // u_showDepth
    int barTest;           // u_barTest
    int gradeOn;           // u_gradeOn
    float grade[4];        // u_grade: PictureGrade offset, contrast, exponent, saturation
    float tint[3];         // u_tint, {1, 1, 1} normally
    float sharpen;         // new: 0 off (upstream), up to 1
    // New (PLAN 4.3): a host-rendered stereo pair in the one frame. split
    // MLXR_SPLIT_NONE reads the whole picture (everything above as ever);
    // SBS or TB reads only half (0 the left or top, 1 the right or bottom),
    // stretched over the target, held a texel clear of the seam, moved
    // sideways by shift (a fraction of the half's width, signed per eye), and
    // the depth inputs are not read.
    int split;
    int half;
    float shift;
    // New (PLAN 4b.6): the part of the picture that fills the target, the
    // zoom's rectangle in the picture's uv: x0, y0, and the side (the picture's
    // shape, so one number). The picture is the whole frame, or with a split
    // the eye's half. 0 for size is the whole picture, so zeroed params are
    // as they were. The depth maps are in frame space, and are read at the
    // zoomed position.
    float zoomX, zoomY, zoomSize;
    // New (lane text-clarity): chroma from luma (warp.frag guidedChroma), 0
    // the plain bilinear chroma of before
    int chromaGuided;
    // Native (lane picture-160): how far in from each edge the picture fades out (premultiplied), a share of its
    // short side; 0 none, opaque. For the flat 2D picture alone: disparity must be 0 and nothing split. fadeRect is
    // what is shown of the target, x0, y0, w, h in its uv, all 0 for all of it.
    float feather;
    float fadeRect[4];
    // Native (lane looks-160): and its corners' radius, a share of the short side under 1 (0 square), with or without
    // a fade. cornerSplit 1, 2 or 3 (xr_split.h's modes) rounds each screen of a split, which has no fade.
    float corner;
    int cornerSplit;
} MlxrWarpParams;
#define MLXR_SPLIT_NONE 0
#define MLXR_SPLIT_SBS 1
#define MLXR_SPLIT_TB 2
void mlxr_pass_warp(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrWarpParams* w);

// UPSAMPLE_FRAGMENT_SRC, into a MLXR_PASS_FORMAT image a quarter of the video
// on each axis, every video frame
typedef struct MlxrUpsampleParams {
    MlxrVideo video;
    VkImageView depth;     // the map: RGBA8, guide colour rgb, depth a
    uint32_t depthWidth, depthHeight; // its size (u_depthSize)
    float sigmaR;          // u_sigmaR
    float sharp;           // u_sharp
} MlxrUpsampleParams;
void mlxr_pass_upsample(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrUpsampleParams* u);

// OFFSET_FRAGMENT_SRC, both eyes into one MLXR_PASS_FORMAT image the
// upsample's size
typedef struct MlxrOffsetParams {
    VkImageView depth;     // the upsample's output
    float dispTexels;      // u_dispTexels: the larger eye's shift (as the warp is given it)
    float convergence;     // u_convergence
    // Native (lane wave5-depth, PLAN 5.2): u_holeStretch, how far apart (in
    // texels) a source segment may land before its pixels are a hole the
    // shift opened, filled from the background side (offset.frag); 0 off,
    // which is upstream's search exactly
    float holeStretch;
    // Native (lane wave3-visual), 3D Eye Balance -1..1: the left eye is shifted
    // by (1 + balance) separations and the right by (1 - balance), where
    // dispTexels was sized for the larger of them. 0 (zeroed params) is an even
    // split, a whole separation each way.
    float balance;
} MlxrOffsetParams;
// The stretch the 3D runs with: a segment spread over more than one and a
// half texels. Measured on a thin dark bar over a bright page with a model
// soft depth edge (tests/shaders warp_fur): the edge of the bar the shift
// uncovers went from 3 or 4 pixels of smear to 1, the same as the other eye.
#define MLXR_HOLE_STRETCH 1.5f
void mlxr_pass_offset(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrOffsetParams* o);

// DOWNSCALE_FRAGMENT_SRC, into a MLXR_PASS_FORMAT image the depth map's size
// (u_texel comes from t->rect)
void mlxr_pass_downscale(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrVideo* v);

// AMBI_FRAGMENT_SRC, into the 32x32 MLXR_PASS_FORMAT colour sample. The new
// sample is mixed into what the target holds by `blend` (upstream's
// ambiSmooth via glBlendColor); 1 replaces it, which is the first frame and
// the letterbox detector. With blend < 1 the target must hold the old sample
// (t->clear 0).
typedef struct MlxrAmbiParams {
    MlxrVideo video;
    float crop[4];         // u_crop x0 y0 w h, {0, 0, 1, 1} for the whole frame
    int gradeOn;
    float grade[4];
    float blend;
} MlxrAmbiParams;
void mlxr_pass_ambi(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrAmbiParams* a);

// Native (issue #7): the glow, in three passes after FramePlayerX's glow (the shaders
// carry its notice). The zones: one colour for each of 64 strips round the picture's edge, linear, into
// a 64 x 1 MLXR_GLOW_LIGHT_FORMAT image, mixed into what it holds by `a.blend` as the colour sample is.
// zonesAcross of them along the top and as many along the bottom, the rest down the sides (glowZonesAcross).
#define MLXR_GLOW_LIGHT_FORMAT VK_FORMAT_R16G16B16A16_SFLOAT
#define MLXR_GLOW_ZONES 64
#define MLXR_GLOW_SPREAD_W (MLXR_GLOW_ZONES + 2)
#define MLXR_GLOW_SPREAD_H 3
void mlxr_pass_glow_zones(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrAmbiParams* a,
                          int zonesAcross);
// The zones spread over their neighbours, three ways, into a MLXR_GLOW_SPREAD_W x _H MLXR_GLOW_LIGHT_FORMAT image
void mlxr_pass_glow_spread(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, VkImageView zones);
typedef struct MlxrBacklightParams {
    VkImageView spread;
    float scaleX, scaleY;  // the glow image's size in screen widths and heights
    float aspect;          // the screen's height over its width
    int zonesAcross;
    float reach;           // in screen widths: how far the light goes
    float level;           // its brightness beside the screen, a share of the picture's edge
    int projected;         // 1 for the panel pass (curved, flat 3D), in a MLXR_GLOW_LIGHT_FORMAT image; 0 for a quad layer
} MlxrBacklightParams;
void mlxr_pass_backlight(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrBacklightParams* b);

// ROOM_*_SRC: both eyes into one image (target.rect the whole of it), each
// part from its own atlas or its vertex colours, cleared to clearColor and
// depth 1 first (t->clear is ignored: the room always clears).
typedef struct MlxrRoomPart {
    uint32_t firstIndex, indexCount;
    VkImageView atlas;     // ASTC UNORM with mips; NULL: the white stand in
    float texMix;          // u_texMix: the room's mix for a textured part, 0 for a painted one
} MlxrRoomPart;
typedef struct MlxrRoomParams {
    VkImageView ambi;      // the colour sample
    VkBuffer vertices;     // MLXR_ROOM_VERTEX_FLOATS floats a vertex
    VkBuffer indices;      // uint32
    const MlxrRoomPart* parts;
    uint32_t partCount;
    int eyes;              // 1 or 2
    float viewProj[2][16]; // per eye, column major, GL clip conventions (projectionFromFov * viewFromPose)
    VkRect2D eyeRect[2];
    float spillGain;       // u_spillGain (0 when the room is unlit)
    float dim;             // u_dim
    // Native (lane wave3-visual): the Background dim, 0 (zeroed params) leaves
    // the room as it is, 1 is black; the whole of the room's colour, the
    // wash of the picture's light included, is scaled by 1 - bgDim
    float bgDim;
    VkImageView depth;     // depth attachment covering target.rect
    VkFormat depthFormat;
    // Native (lane gpu-144): drawn into the depth first, per eye (its eyes, mvp and eyeRect as the
    // room's), so the room is not shaded behind it: the opaque middle of the picture drawn over the
    // room later in the same image. NULL draws none.
    const struct MlxrPanelParams* occluder;
    // Coarse fragment shading rate for the room draw (0/1 = 1x1, 2 = 2x2, 4 = 4x4)
    // when pipelineFragmentShadingRate is enabled; screen/panel stays 1x1.
    uint32_t shadingRate;
} MlxrRoomParams;
void mlxr_pass_room(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrRoomParams* r);

// MODEL_*_SRC: both eyes, each shown hand at its grip, over a clear to
// nothing (premultiplied as it stands), with its own depth.
//
// Moonlight XR Native: textured 1 draws the Steam Frame's own controllers as
// SteamVR ships them (MLXR_PASS_MODEL_TEX, MLXR_MODEL_TEX_VERTEX_FLOATS a
// vertex): each hand samples its colour image (an _SRGB format, the ambient
// occlusion in alpha) and its surface image (UNORM: tangent space normal,
// OpenGL green, roughness in alpha), both with mips, lit by a key light and a
// sky/ground fill fixed in the room, with GGX highlights and a reflection of
// that sky, so the near black plastic still shows its shape. A hand's parts
// (handPartCount > 0) are drawn one by one, each moved by its own transform in
// grip space (the moving buttons); none: the hand's whole range at once.
typedef struct MlxrModelPart {
    uint32_t firstIndex, indexCount; // into the index buffer (absolute)
    float transform[16];             // column major, grip space; rigid
} MlxrModelPart;
typedef struct MlxrModelParams {
    VkBuffer vertices;     // MLXR_MODEL_VERTEX_FLOATS floats a vertex
    VkBuffer indices;
    uint32_t indexCount;
    // Moonlight XR Native: perHand 0 (zeroed params): one mesh drawn for both
    // hands, indexCount of it. perHand 1: each hand its own range of the
    // buffers (first index, index count, vertex offset in vertices).
    int perHand;
    uint32_t handFirstIndex[2];
    uint32_t handIndexCount[2];
    int32_t handVertexOffset[2];
    int eyes;
    float viewProj[2][16];
    VkRect2D eyeRect[2];
    int shown[2];          // per hand
    float model[2][16];    // per hand, controllerModelMatrix()
    VkImageView depth;
    VkFormat depthFormat;
    // Moonlight XR Native: the textured path (perHand must be 1)
    int textured;
    VkImageView handColour[2];  // R8G8B8A8_SRGB: base colour, AO in alpha
    VkImageView handSurface[2]; // R8G8B8A8_UNORM: normal xyz, roughness in alpha
    uint32_t handPartCount[2];
    const MlxrModelPart* handParts[2];
    int debugView;              // 0 lit; 1 normals; 2 lit without the normal map; 3 base colour * AO
    float gain;                 // the base colour times this in linear light (0: 1)
    // Native: draw over what the target holds rather than clearing it to
    // nothing (the models in another layer's image: one projection layer a
    // frame, xr_world.c xrWorldPlanLayers). The depth is cleared either way.
    int over;
} MlxrModelParams;
void mlxr_pass_model(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrModelParams* m);

// New: an image drawn smaller than it is, filtered over each destination
// pixel's footprint. taps 2 normal, 4 quality.
typedef struct MlxrSupersampleParams {
    VkImageView src;
    float srcRect[4];      // region of src in uv
    int taps;
    float feather;         // native (lane picture-160): as MlxrWarpParams', at the target's edges
    float corner;          // native (lane looks-160): as MlxrWarpParams'
    int cornerSplit;
} MlxrSupersampleParams;
void mlxr_pass_supersample(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrSupersampleParams* s);

// New: a premultiplied texture on a flat (radius 0) or cylindrical surface,
// blended over what the target holds, per eye
typedef struct MlxrPanelParams {
    VkImageView src;
    int eyes;
    float mvp[2][16];      // per eye viewProj * model (model: the surface's pose), GL conventions
    VkRect2D eyeRect[2];
    float uvRect[2][4];    // per eye region of src (a stereo picture's halves)
    float width, height, radius;
    int segments;          // across; 1 is enough for a flat one
    float color[4];        // premultiplied multiplier, {1, 1, 1, 1} normally
    // New (lane text-clarity), for the curved or 3D picture's own image (with
    // its mip chain): 1 the picture's footprint filter (panel.frag), 0 one
    // trilinear read as for the glow and the panels; and with it, sharpen
    // (0 off, 0.5 normal, 1 quality) at the eye's pixel scale; sharpenReach
    // (lane polish-3), over high contrast how far towards the footprint's
    // darkest or brightest read a pixel may be pushed (0 or 1: all the way)
    int pictureFilter;
    float sharpen;
    float sharpenReach;
    // Native (lane gpu-144): a hole left out of the surface, |u - 0.5| < holeU and |v - 0.5| < holeV
    // in the surface's own uv (0..1 across the drawn width and height), rounded inward to whole
    // segments; 0 for none. The glow under the picture's opaque middle, which would never be seen.
    float holeU, holeV;
    float feather;         // native (lane picture-160): as MlxrWarpParams', at the surface's edges; no hole with it
    float corner;          // native (lane looks-160): as MlxrWarpParams', of the surface; no hole with it either
    int erase;             // native (lane pass-160): 1 leaves the target see-through where the surface is opaque
} MlxrPanelParams;
void mlxr_pass_panel(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, const MlxrPanelParams* pp);

// Fullscreen bilinear copy of `src` into `t` (supports t->chain; overwrites the whole target).
// The top left drawnW x drawnH of src (w x h), stretched over the target
void mlxr_pass_blit(MlxrPasses* p, VkCommandBuffer cmd, const MlxrTarget* t, VkImageView src, int drawnW,
                    int drawnH, int w, int h);

// A full mip chain of a colour image from level 0, each level a linear blit
// of the one above (the curved and 3D picture's own image). Level 0 is in
// COLOR_ATTACHMENT_OPTIMAL on entry and the other levels in it or UNDEFINED;
// every level is SHADER_READ_ONLY_OPTIMAL after.
void mlxr_record_mips(VkCommandBuffer cmd, VkImage image, uint32_t width, uint32_t height, uint32_t levels);
// Interleaved mip chain for a stereo pair (batches image barriers for both eyes at each level).
void mlxr_record_mips_pair(VkCommandBuffer cmd, VkImage img0, VkImage img1, uint32_t width, uint32_t height,
                           uint32_t levels);

// An image barrier whose stages and access masks follow from the two
// layouts (UNDEFINED, TRANSFER_DST/SRC, COLOR_ATTACHMENT,
// DEPTH_STENCIL_ATTACHMENT, SHADER_READ_ONLY; anything else as all commands)
void mlxr_barrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, VkImageLayout from,
                  VkImageLayout to);

#ifdef __cplusplus
}
#endif
