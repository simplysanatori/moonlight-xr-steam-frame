// The depth models on ncnn: ZipDepth and EdgePad on the Frame's Vulkan stack (the
// Adreno GPU, fp16 where the driver has it), ncnn's CPU path as the
// fallback. ZipDepth Full and ZipDepth Light are two exports of the one model,
// which tools/xr/convert_zipdepth.py writes (ONNX through pnnx); EdgePad comes
// from tools/xr/convert_edgepad.py. Every model takes plain RGB in 0..1, NHWC, rows top
// first (the graph normalises it itself), and gives relative inverse depth
// on an arbitrary scale, larger is nearer; depth_engine.h turns that into
// the map the warp samples. Not thread safe: one thread owns a model. Its
// worker threads are made on the thread that loads it and inherit that
// thread's CPU affinity. The ncnn wrapper is GPLv3, ncnn itself is BSD
// 3-Clause (assets/depth/ncnn_LICENSE.txt).

#ifndef MLXR_NCNN_BACKEND_H
#define MLXR_NCNN_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The shipped exports
typedef enum MlxrDepthModelId {
    // ZipDepth Full: ZipDepth (base head) at 16:9, 512x288, the pixels of
    // 384 square
    MLXR_DEPTH_ZIPDEPTH_512x288 = 0,
    // ZipDepth Light: the same weights at 352x192, about the pixels of 256
    // square, so about 46% of Full's work
    MLXR_DEPTH_ZIPDEPTH_352x192 = 1,
    // EdgePad: Nightfall's fine-tune of ZipDepth at 512x288, with the learned
    // upsampling head Full's export does without: slightly sharper depth edges on most pictures
    MLXR_DEPTH_EDGEPAD_512x288 = 2,
    MLXR_DEPTH_MODEL_COUNT
} MlxrDepthModelId;

typedef struct MlxrDepthModelSpec {
    MlxrDepthModelId id;
    const char* key;        // "zipdepth", "zipdepth-light", "edgepad"
    const char* name;       // for logs: "ZipDepth 512x288"
    const char* file;       // the .ncnn.param's file name under assets/depth/
    const char* weights;    // the .ncnn.bin beside it: Light shares Full's
    int width, height;      // the input and output size the export takes
    // Upstream's 3D pair for the model, in its preference units (tenths of a
    // percent of frame width): 6 for ZipDepth and EdgePad
    int defaultSeparation;
} MlxrDepthModelSpec;

const MlxrDepthModelSpec* mlxr_depth_model_spec(MlxrDepthModelId id);
// By key or file name; NULL when nothing matches
const MlxrDepthModelSpec* mlxr_depth_model_find(const char* keyOrFile);

// Flags for MlxrDepthModelOptions.flags
// fp16 on the GPU: ncnn's fp16 storage and arithmetic on the Vulkan
// backend. ncnn turns the flags off itself where the driver has not the
// feature, so this asks, it does not demand. The CPU path (asked for, or a
// fallback) runs fp32 whatever the flag says.
#define MLXR_DEPTH_FP16 0x1
// Run the model on the GPU: ncnn's Vulkan backend, the Frame's Adreno. ncnn
// falls back to its CPU path when there is no usable Vulkan device.
#define MLXR_DEPTH_GPU 0x2

typedef struct MlxrDepthModelOptions {
    int threads;            // CPU threads; <= 0 means 2
    unsigned flags;         // MLXR_DEPTH_*
} MlxrDepthModelOptions;

typedef struct MlxrDepthModel MlxrDepthModel;

// Reads the .ncnn.param and its spec's .ncnn.bin beside it (both copied into
// memory, so the paths may go away; ncnn references the weights from there
// for as long as the model lives), builds the net and transposes the input.
// Checks the input is 1x3xHxW float and the output H x W floats. NULL on
// failure with the reason in err. On the GPU the pipeline cache is read from
// and written to ~/Games/MoonlightXRNative/depth-kernels/, so the shader
// compile of a later start is cheap.
MlxrDepthModel* mlxr_depth_model_load(const char* path, const MlxrDepthModelOptions* opt,
                                      char* err, size_t errLen);
void mlxr_depth_model_free(MlxrDepthModel* m);

int mlxr_depth_model_width(const MlxrDepthModel* m);
int mlxr_depth_model_height(const MlxrDepthModel* m);
// The threads and the flags it really runs with (ncnn sanitises the fp16
// flags against the driver, and drops the GPU when there is no device)
int mlxr_depth_model_threads(const MlxrDepthModel* m);
unsigned mlxr_depth_model_flags(const MlxrDepthModel* m);
// 1 when the model really runs on the GPU (0: ncnn's CPU path)
int mlxr_depth_model_gpu(const MlxrDepthModel* m);
// The milestone blobs the GPU run is sliced at (MLXR_DEPTH_CHUNK) that the
// graph has, and in *wanted the ones the preset names (0 and 0 on the CPU
// or with slicing off). Fewer found than wanted: the export renamed its
// blobs and the slices are coarser than meant.
int mlxr_depth_model_chunks(const MlxrDepthModel* m, int* wanted);
// Those milestones by name, for a model and an MLXR_DEPTH_CHUNK preset, and
// their number in *count. Each export numbers its blobs its own way.
const char* const* mlxr_depth_model_milestones(MlxrDepthModelId id, int preset, int* count);
// Time to read, build and allocate, in ms
float mlxr_depth_model_load_ms(const MlxrDepthModel* m);

// The input, width x height x 3 floats, NHWC interleaved (the layout
// mlxr_depth_rgba8_to_input writes), rows top first; written before each run
// and transposed into the model's planar NCHW tensor there
float* mlxr_depth_model_input(MlxrDepthModel* m);
// Runs the model; 0 on success. Wall time of the run in *ms when not NULL.
// MLXR_DEPTH_RUN_HUNG when it failed on the GPU because a fence wait ran out
// (ncnn-fence-timeout.patch, MLXR_NCNN_FENCE_TIMEOUT_MS, 2 s): the GPU stopped
// answering and its work may still be in flight, so the model is never freed
// from then on (mlxr_depth_model_free leaves it). Other failures are -1.
#define MLXR_DEPTH_RUN_HUNG (-2)
int mlxr_depth_model_run(MlxrDepthModel* m, float* ms);
// Whether any of ncnn's fence waits ran out in this process (the GPU hung).
// No GPU work should be started after it. 0 with an ncnn without the patch.
int mlxr_depth_gpu_hung(void);
// Hands back the GPU memory ncnn pools for the run's blobs and staging (it
// comes back with the next run, which allocates again): for a model left
// idle. Nothing on the CPU path.
void mlxr_depth_model_trim(MlxrDepthModel* m);
// The output, width x height floats, rows top first, larger is nearer.
// Valid until the next run.
const float* mlxr_depth_model_output(const MlxrDepthModel* m);

// RGBA8 rows (stride in bytes; the downscale pass's MLXR_PASS_FORMAT) to the
// model's float RGB 0..1, alpha dropped. flip reads the rows bottom first, for
// a GL style readback; the Vulkan downscale is top first and needs none.
void mlxr_depth_rgba8_to_input(const uint8_t* rgba, size_t stride, int w, int h, int flip,
                               float* dst);

#ifdef __cplusplus
}
#endif

#endif