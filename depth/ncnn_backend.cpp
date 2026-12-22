// ncnn for the depth models: ZipDepth and EdgePad on the Frame's Vulkan stack (the
// Adreno GPU, fp16 where the driver has it), ncnn's CPU path as the
// fallback. See ncnn_backend.h.
// The wrapper is GPLv3; ncnn itself is BSD 3-Clause.
#include "ncnn_backend.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <new>

#include <ncnn/command.h>
#include <ncnn/datareader.h>
#include <ncnn/gpu.h>
#include <ncnn/mat.h>
#include <ncnn/net.h>
#include <ncnn/pipelinecache.h>

// ncnn-fence-timeout.patch: whether a fence wait ran out (the GPU stopped
// answering). Weak, so an ncnn built without the patch still links: then
// fence waits never run out and this is never asked.
extern "C" int mlxr_ncnn_gpu_hung(void) __attribute__((weak));

static int gpuHung(void) {
    return mlxr_ncnn_gpu_hung != NULL && mlxr_ncnn_gpu_hung() != 0;
}

int mlxr_depth_gpu_hung(void) {
    return gpuHung();
}

static const MlxrDepthModelSpec SPECS[MLXR_DEPTH_MODEL_COUNT] = {
    { MLXR_DEPTH_ZIPDEPTH_512x288, "zipdepth", "ZipDepth 512x288",
      "zipdepth_512x288.ncnn.param", "zipdepth_512x288.ncnn.bin", 512, 288, 6 },
    { MLXR_DEPTH_ZIPDEPTH_352x192, "zipdepth-light", "ZipDepth 352x192",
      "zipdepth_352x192.ncnn.param", "zipdepth_512x288.ncnn.bin", 352, 192, 6 },
    { MLXR_DEPTH_EDGEPAD_512x288, "edgepad", "EdgePad 512x288",
      "edgepad_512x288.ncnn.param", "edgepad_512x288.ncnn.bin", 512, 288, 6 },
};

// Where a GPU run is sliced, by blob name: MLXR_DEPTH_CHUNK 4 (the default,
// three milestones), 3 (two), 10 or more (ten, so eleven submissions).
// ZipDepth's exports share their names, Full and Light differing only in the
// pooling and resize sizes. EdgePad's graph has more small layers, so the
// same places in the network have other numbers there, and ZipDepth's names
// exist in it at the wrong places: a new export needs its own row.
#define MILESTONES_MAX 10
typedef struct Milestones {
    const char* three[2];
    const char* four[3];
    const char* eleven[MILESTONES_MAX];
} Milestones;
#define ZIPDEPTH_MILESTONES { { "15", "40" }, { "15", "38", "70" }, \
      { "8", "10", "15", "31", "36", "38", "40", "58", "87", "105" } }
static const Milestones MILESTONES[MLXR_DEPTH_MODEL_COUNT] = {
    ZIPDEPTH_MILESTONES,
    ZIPDEPTH_MILESTONES,
    { { "17", "53" }, { "17", "51", "95" },
      { "9", "11", "17", "43", "49", "51", "53", "83", "110", "125" } },
};

const char* const* mlxr_depth_model_milestones(MlxrDepthModelId id, int preset, int* count) {
    *count = 0;
    if ((unsigned)id >= MLXR_DEPTH_MODEL_COUNT || preset == 0) {
        return NULL;
    }
    const Milestones* m = &MILESTONES[id];
    if (preset == 3) {
        *count = (int)(sizeof m->three / sizeof m->three[0]);
        return m->three;
    }
    if (preset >= 10) {
        *count = (int)(sizeof m->eleven / sizeof m->eleven[0]);
        return m->eleven;
    }
    *count = (int)(sizeof m->four / sizeof m->four[0]);
    return m->four;
}

const MlxrDepthModelSpec* mlxr_depth_model_spec(MlxrDepthModelId id) {
    return (unsigned)id < MLXR_DEPTH_MODEL_COUNT ? &SPECS[id] : NULL;
}

const MlxrDepthModelSpec* mlxr_depth_model_find(const char* keyOrFile) {
    if (keyOrFile == NULL) {
        return NULL;
    }
    const char* base = strrchr(keyOrFile, '/');
    base = base != NULL ? base + 1 : keyOrFile;
    for (int i = 0; i < MLXR_DEPTH_MODEL_COUNT; i++) {
        if (strcmp(base, SPECS[i].key) == 0 || strcmp(base, SPECS[i].file) == 0) {
            return &SPECS[i];
        }
    }
    return NULL;
}

struct MlxrDepthModel {
    ncnn::Net net;
    ncnn::Mat in;      // planar NCHW, transposed from rgb before each run
    ncnn::Mat out;     // the last output
    float* rgb;        // the NHWC staging buffer, width*height*3 floats
    char* param;       // the .ncnn.param text, NUL terminated, referenced by
                       // the net's DataReader
    char* weight;      // the .ncnn.bin the net references its weights from
    ncnn::PipelineCache* cache;  // the GPU pipeline cache, NULL off the GPU
    char cachePath[1024];        // where the cache is saved, "" when no GPU
    int cacheSaved;
    int width, height;
    int threads;
    unsigned flags;    // what it really runs with
    int gpu;
    int chunkBlobs[16];
    int chunkCount;    // the milestones found in the graph
    int chunkWanted;   // the milestones the preset names
    int hung;          // a run ran out of time on the GPU: its work may still
                       // be in flight, so nothing of it is ever freed
    float loadMs;
};

static void fail(char* err, size_t errLen, const char* fmt, ...) {
    if (err == NULL || errLen == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errLen, fmt, ap);
    va_end(ap);
}

static double nowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

// Reads the whole file, 64 byte aligned: ncnn reads the param and the
// weights through the DataReader and may load aligned words from them. The
// param text gets a NUL at the end. NULL when the file cannot be read.
static char* readFile(const char* path, size_t* size) {
    FILE* fp = fopen(path, "rb");
    if (fp == NULL) {
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (n < 0) {
        fclose(fp);
        return NULL;
    }
    char* buf = (char*)aligned_alloc(64, ((size_t)n + 63) / 64 * 64 + 64);
    if (buf == NULL) {
        fclose(fp);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)n, fp);
    fclose(fp);
    if (got != (size_t)n) {
        free(buf);
        return NULL;
    }
    buf[n] = 0;
    *size = (size_t)n;
    return buf;
}

// The model's .ncnn.bin (spec->weights) in the .ncnn.param's directory: its
// own stem for Full and EdgePad, Full's for Light. 1 when the param name really is a
// .ncnn.param and the bin path was written.
static int binPathFor(const char* param, const MlxrDepthModelSpec* spec, char* out, size_t outLen) {
    size_t n = strlen(param);
    static const char suffix[] = ".ncnn.param";
    size_t slen = sizeof suffix - 1;
    if (n < slen || strcmp(param + n - slen, suffix) != 0) {
        return 0;
    }
    const char* base = strrchr(param, '/');
    size_t dir = base != NULL ? (size_t)(base + 1 - param) : 0;
    int w = snprintf(out, outLen, "%.*s%s", (int)dir, param, spec->weights);
    return w > 0 && (size_t)w < outLen;
}

static void mkdirParents(const char* path) {
    char tmp[512];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof tmp) {
        return;
    }
    memcpy(tmp, path, len + 1);
    for (char* p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

// Where the GPU pipeline cache lives: ~/Games/MoonlightXRNative/
// depth-kernels/<stem>-ncnn.pipelinecache. Writes "" into out when HOME is
// not set or the directory cannot be made.
static void cachePathFor(const char* param, char* out, size_t outLen) {
    out[0] = 0;
    const char* home = getenv("HOME");
    if (home == NULL) {
        return;
    }
    char dir[512];
    snprintf(dir, sizeof dir, "%s/Games/MoonlightXRNative/depth-kernels", home);
    mkdirParents(dir);
    if (access(dir, F_OK) != 0) {
        return;
    }
    const char* base = strrchr(param, '/');
    base = base != NULL ? base + 1 : param;
    size_t n = strlen(base);
    static const char suffix[] = ".ncnn.param";
    size_t slen = sizeof suffix - 1;
    char stem[128];
    if (n >= slen && strcmp(base + n - slen, suffix) == 0) {
        n -= slen;
    }
    snprintf(stem, sizeof stem, "%.*s", (int)n, base);
    snprintf(out, outLen, "%s/%s-ncnn.pipelinecache", dir, stem);
}

MlxrDepthModel* mlxr_depth_model_load(const char* path, const MlxrDepthModelOptions* opt,
                                      char* err, size_t errLen) {
    double start = nowMs();
    int threads = opt != NULL && opt->threads > 0 ? opt->threads : 2;
    unsigned flags = opt != NULL ? opt->flags : 0;

    // The model the file is: the size comes from the spec, as the engine's
    // own spec table does
    const MlxrDepthModelSpec* spec = mlxr_depth_model_find(path);
    if (spec == NULL) {
        fail(err, errLen, "%s is not a known depth model", path);
        return NULL;
    }
    const int width = spec->width;
    const int height = spec->height;

    MlxrDepthModel* m = new (std::nothrow) MlxrDepthModel();
    if (m == NULL) {
        fail(err, errLen, "out of memory");
        return NULL;
    }
    m->width = width;
    m->height = height;

    // Read the param and the weights into memory: ncnn references the
    // weights from there for as long as the model lives, so the paths may
    // go away
    char bin[1024];
    if (!binPathFor(path, spec, bin, sizeof bin)) {
        fail(err, errLen, "%s is not a .ncnn.param", path);
        goto bad;
    }
    size_t psize, wsize;
    m->param = readFile(path, &psize);
    m->weight = readFile(bin, &wsize);
    if (m->param == NULL || m->weight == NULL) {
        fail(err, errLen, "cannot read %s or %s", path, bin);
        goto bad;
    }

    // The staging buffer, allocated once so a GPU->CPU fallback can reuse it.
    m->rgb = (float*)calloc((size_t)width * height * 3, sizeof(float));
    if (m->rgb == NULL) {
        fail(err, errLen, "out of memory");
        goto bad;
    }
    m->in = ncnn::Mat(width, height, 3);
    if (m->in.empty()) {
        fail(err, errLen, "out of memory");
        goto bad;
    }
    for (int i = 0; i < width * height * 3; i++) {
        m->rgb[i] = 0.5f;
    }

    // Try GPU first when requested; if Vulkan load or trial inference fails,
    // cleanly fall back to ncnn's CPU path before giving up.
    for (int attempt = 0; attempt < 2; attempt++) {
        const int wantGpu = (attempt == 0) && ((flags & MLXR_DEPTH_GPU) != 0);
        if (attempt > 0) {
            m->net.clear();
            delete m->cache;
            m->cache = NULL;
            m->cachePath[0] = 0;
            m->cacheSaved = 0;
            m->net.opt = ncnn::Option();
        }
        if (wantGpu) {
            ncnn::create_gpu_instance();
            // The device ncnn would pick, checked as load_param does, so a
            // device it would drop never leaves the fp16 flags on for its
            // CPU fallback
            ncnn::VulkanDevice* dev = ncnn::get_gpu_count() > 0
                    ? ncnn::get_gpu_device(ncnn::get_default_gpu_index()) : NULL;
            if (dev != NULL && dev->is_valid()) {
                m->net.opt.use_vulkan_compute = 1;
                // The pipeline cache: the shaders the first run compiles, saved
                // for the next start
                cachePathFor(path, m->cachePath, sizeof m->cachePath);
                if (m->cachePath[0] != 0) {
                    m->cache = new (std::nothrow) ncnn::PipelineCache(dev);
                    if (m->cache != NULL) {
                        m->cache->load_cache(m->cachePath);  // quiet when missing
                        m->net.opt.pipeline_cache = m->cache;
                    }
                }
            }
        }
        // fp16 on the GPU only: on the CPU (MLXR_DEPTH_CPU, no device, or the
        // fallback after a failed GPU load) ncnn's fp16 storage and
        // arithmetic would turn on its ARMv8.2 fp16 kernels, which the CPU
        // path was never checked against
        const int fp16 = (flags & MLXR_DEPTH_FP16) && m->net.opt.use_vulkan_compute;
        m->net.opt.use_fp16_packed = fp16;
        m->net.opt.use_fp16_storage = fp16;
        m->net.opt.use_fp16_arithmetic = fp16;
        m->net.opt.num_threads = threads;

        int loaded = 1;
        {
            const unsigned char* pmem = (const unsigned char*)m->param;
            ncnn::DataReaderFromMemory drParam(pmem, psize);
            if (m->net.load_param(drParam) != 0) {
                fail(err, errLen, "%s is not a readable ncnn param", path);
                loaded = 0;
            }
            if (loaded) {
                const unsigned char* wmem = (const unsigned char*)m->weight;
                ncnn::DataReaderFromMemory drWeight(wmem, wsize);
                if (m->net.load_model(drWeight) != 0) {
                    fail(err, errLen, "%s is not a readable ncnn model", bin);
                    loaded = 0;
                }
            }
        }
        if (loaded) {
            m->gpu = m->net.opt.use_vulkan_compute ? 1 : 0;
            m->flags = m->gpu ? MLXR_DEPTH_GPU : 0;
            if (m->net.opt.use_fp16_packed || m->net.opt.use_fp16_storage ||
                m->net.opt.use_fp16_arithmetic) {
                m->flags |= MLXR_DEPTH_FP16;
            }
            m->threads = m->net.opt.num_threads > 0 ? m->net.opt.num_threads : threads;
            // On the GPU the run goes in slices, one submission up to each
            // milestone blob and the last to out0, so the 144 Hz VR frames
            // get the GPU between them. MLXR_DEPTH_CHUNK picks the preset
            // (MILESTONES above). A new export renames the blobs, so the
            // count found against the count wanted is in the stats
            // (mlxr_depth_model_chunks) for the app to log.
            m->chunkCount = 0;
            m->chunkWanted = 0;
            const char* chunkEnv = getenv("MLXR_DEPTH_CHUNK");
            int chunkPreset = (chunkEnv != NULL && chunkEnv[0] != '\0') ? atoi(chunkEnv) : 4;
            if (m->gpu && chunkPreset != 0) {
                int nm = 0;
                const char* const* ms = mlxr_depth_model_milestones(spec->id, chunkPreset, &nm);
                m->chunkWanted = nm;
                const std::vector<ncnn::Blob>& blobs = m->net.blobs();
                for (int i = 0; i < nm && m->chunkCount < 16; i++) {
                    for (size_t b = 0; b < blobs.size(); b++) {
                        if (blobs[b].name == ms[i]) {
                            m->chunkBlobs[m->chunkCount++] = (int)b;
                            break;
                        }
                    }
                }
            }
            if (mlxr_depth_model_run(m, NULL) == 0) {
                m->loadMs = (float)(nowMs() - start);
                return m;
            }
            fail(err, errLen, "the model does not run at %dx%d", width, height);
        }
        if (m->net.opt.use_vulkan_compute && gpuHung()) {
            // An upload or the trial run never came back: the GPU may still
            // be working on the net's buffers and pipelines, so it is left
            // as it is (a CPU fallback would clear it under the GPU)
            fail(err, errLen, "the GPU stopped answering while the depth model loaded");
            m->hung = 1;
            mlxr_depth_model_free(m);
            return NULL;
        }
        if (!wantGpu || !m->net.opt.use_vulkan_compute) {
            break;
        }
    }
    goto bad;

bad:
    mlxr_depth_model_free(m);
    return NULL;
}

void mlxr_depth_model_free(MlxrDepthModel* m) {
    if (m == NULL || m->hung) {
        // (hung: left to the process exit, see MlxrDepthModel.hung)
        return;
    }
    // Tear down the net first so its layers release any pipeline-cache and
    // weight references before we free those backing buffers.
    m->net.clear();
    delete m->cache;
    free(m->rgb);
    free(m->param);
    free(m->weight);
    delete m;
}

int mlxr_depth_model_width(const MlxrDepthModel* m) {
    return m != NULL ? m->width : 0;
}

int mlxr_depth_model_height(const MlxrDepthModel* m) {
    return m != NULL ? m->height : 0;
}

int mlxr_depth_model_threads(const MlxrDepthModel* m) {
    return m != NULL ? m->threads : 0;
}

unsigned mlxr_depth_model_flags(const MlxrDepthModel* m) {
    return m != NULL ? m->flags : 0;
}

int mlxr_depth_model_gpu(const MlxrDepthModel* m) {
    return m != NULL ? m->gpu : 0;
}

int mlxr_depth_model_chunks(const MlxrDepthModel* m, int* wanted) {
    if (wanted != NULL) {
        *wanted = m != NULL ? m->chunkWanted : 0;
    }
    return m != NULL ? m->chunkCount : 0;
}

float mlxr_depth_model_load_ms(const MlxrDepthModel* m) {
    return m != NULL ? m->loadMs : 0.0f;
}

float* mlxr_depth_model_input(MlxrDepthModel* m) {
    return m != NULL ? m->rgb : NULL;
}

int mlxr_depth_model_run(MlxrDepthModel* m, float* ms) {
    if (m == NULL) {
        return -1;
    }
    double start = nowMs();

    // The NHWC staging buffer to the planar NCHW tensor the model takes:
    // ncnn's Mat is planar, one plane per channel, rows top first
    const int width = m->width;
    const int height = m->height;
    for (int c = 0; c < 3; c++) {
        float* dst = m->in.channel(c);
        const float* src = m->rgb;
        for (int y = 0; y < height; y++) {
            const float* row = src + (size_t)y * width * 3 + c;
            float* out = dst + (size_t)y * width;
            for (int x = 0; x < width; x++) {
                out[x] = row[(size_t)x * 3];
            }
        }
    }

    int runRc = 0;
    if (m->gpu && m->chunkCount > 0 && m->net.vulkan_device() != NULL) {
        const ncnn::VulkanDevice* vkdev = m->net.vulkan_device();
        ncnn::VkAllocator* blobAlloc = vkdev->acquire_blob_allocator();
        ncnn::VkAllocator* stagingAlloc = vkdev->acquire_staging_allocator();
        {
            ncnn::Extractor ex = m->net.create_extractor();
            ex.set_blob_vkallocator(blobAlloc);
            ex.set_workspace_vkallocator(blobAlloc);
            ex.set_staging_vkallocator(stagingAlloc);
            if (ex.input("in0", m->in) != 0) {
                runRc = -1;
            } else {
                {
                    ncnn::VkCompute cmd(vkdev);
                    for (int i = 0; i < m->chunkCount && runRc == 0; i++) {
                        ncnn::VkMat tmp;
                        if (ex.extract(m->chunkBlobs[i], tmp, cmd) != 0 ||
                            cmd.submit_and_wait() != 0 ||
                            cmd.reset() != 0) {
                            runRc = -1;
                        }
                    }
                }
                if (runRc == 0 && ex.extract("out0", m->out) != 0) {
                    runRc = -1;
                }
            }
        }
        vkdev->reclaim_blob_allocator(blobAlloc);
        vkdev->reclaim_staging_allocator(stagingAlloc);
    } else {
        ncnn::Extractor ex = m->net.create_extractor();
        if (ex.input("in0", m->in) != 0 || ex.extract("out0", m->out) != 0) {
            runRc = -1;
        }
    }
    if (runRc != 0) {
        if (m->gpu && gpuHung()) {
            m->hung = 1;
            return MLXR_DEPTH_RUN_HUNG;
        }
        return -1;
    }
    if (m->out.data == NULL || m->out.w != width || m->out.h != height ||
        (size_t)m->out.total() != (size_t)width * height) {
        return -1;
    }

    // The first run compiled every pipeline: save the cache atomically for the
    // next start
    if (m->cache != NULL && !m->cacheSaved && m->cachePath[0] != 0) {
        char tmpPath[1040];
        snprintf(tmpPath, sizeof tmpPath, "%s.tmp.%ld", m->cachePath, (long)getpid());
        if (m->cache->save_cache(tmpPath) == 0 && rename(tmpPath, m->cachePath) == 0) {
            m->cacheSaved = 1;
        } else {
            unlink(tmpPath);
        }
    }

    if (ms != NULL) {
        *ms = (float)(nowMs() - start);
    }
    return 0;
}

void mlxr_depth_model_trim(MlxrDepthModel* m) {
    if (m == NULL || !m->gpu || m->net.vulkan_device() == NULL) {
        return;
    }
    // The run takes the device's first free allocators and hands them back
    // (one thread, so always the same ones): those are the ones that pool
    const ncnn::VulkanDevice* vkdev = m->net.vulkan_device();
    ncnn::VkAllocator* blobAlloc = vkdev->acquire_blob_allocator();
    ncnn::VkAllocator* stagingAlloc = vkdev->acquire_staging_allocator();
    blobAlloc->clear();
    stagingAlloc->clear();
    vkdev->reclaim_blob_allocator(blobAlloc);
    vkdev->reclaim_staging_allocator(stagingAlloc);
}

const float* mlxr_depth_model_output(const MlxrDepthModel* m) {
    if (m == NULL || m->out.data == NULL) {
        return NULL;
    }
    return (const float*)m->out.data;
}

void mlxr_depth_rgba8_to_input(const uint8_t* rgba, size_t stride, int w, int h, int flip,
                               float* dst) {
    const float k = 1.0f / 255.0f;
    for (int y = 0; y < h; y++) {
        const uint8_t* src = rgba + (size_t)(flip ? h - 1 - y : y) * stride;
        float* d = dst + (size_t)y * w * 3;
        for (int x = 0; x < w; x++) {
            d[x * 3 + 0] = src[x * 4 + 0] * k;
            d[x * 3 + 1] = src[x * 4 + 1] * k;
            d[x * 3 + 2] = src[x * 4 + 2] * k;
        }
    }
}