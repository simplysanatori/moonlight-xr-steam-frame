// Depth model tests: the shipped model on ray traced scenes with known depth
// (ordering, rank correlation with the truth), run-to-run and thread-count
// stability, ncnn's GPU path against its CPU path and fp16 arithmetic against
// fp32, the normalisation, and the threaded engine's hand-off and rate.
// GPLv3.
//   test_depth [group]   groups: spec order stable gpu arith norm motion steady scale engine stop hang
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "depth_engine.h"
#include "ncnn_backend.h"
#include "scene.h"
#include "xr_depthmap.h"

#ifndef MLXR_DEPTH_ASSETS
#define MLXR_DEPTH_ASSETS "assets/depth"
#endif

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; \
    printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char* modelPath(MlxrDepthModelId id) {
    static char buf[MLXR_DEPTH_MODEL_COUNT][1024];
    snprintf(buf[id], sizeof buf[id], "%s/%s", MLXR_DEPTH_ASSETS, mlxr_depth_model_spec(id)->file);
    return buf[id];
}

static MlxrDepthModel* load(MlxrDepthModelId id, int threads, unsigned flags) {
    char err[256];
    MlxrDepthModelOptions o = { threads, flags };
    MlxrDepthModel* m = mlxr_depth_model_load(modelPath(id), &o, err, sizeof err);
    CHECK(m != NULL, "load %s: %s", mlxr_depth_model_spec(id)->name, err);
    return m;
}

// Runs the model on a scene; returns a malloc'd copy of the output
static float* runScene(MlxrDepthModel* m, SceneId s, float shift) {
    int w = mlxr_depth_model_width(m), h = mlxr_depth_model_height(m);
    uint8_t* rgba = malloc((size_t)w * h * 4);
    sceneRender(s, w, h, shift, rgba, NULL);
    mlxr_depth_rgba8_to_input(rgba, (size_t)w * 4, w, h, 0, mlxr_depth_model_input(m));
    free(rgba);
    int rc = mlxr_depth_model_run(m, NULL);
    CHECK(rc == 0, "run");
    float* out = malloc((size_t)w * h * sizeof(float));
    memcpy(out, mlxr_depth_model_output(m), (size_t)w * h * sizeof(float));
    return out;
}

static int cmpf(const void* a, const void* b) {
    float x = *(const float*)a, y = *(const float*)b;
    return x < y ? -1 : x > y;
}

// Median of v where part == want (and, with rowLo/rowHi, in those rows)
static float medianWhere(const float* v, const uint8_t* part, int w, int h, int want,
                         int rowLo, int rowHi) {
    float* tmp = malloc((size_t)w * h * sizeof(float));
    int n = 0;
    for (int y = rowLo; y < rowHi; y++)
        for (int x = 0; x < w; x++)
            if (part[y * w + x] == want) tmp[n++] = v[y * w + x];
    float med = NAN;
    if (n > 0) {
        qsort(tmp, (size_t)n, sizeof(float), cmpf);
        med = tmp[n / 2];
    }
    free(tmp);
    return med;
}

typedef struct { float v; int i; } Ranked;
static int cmpr(const void* a, const void* b) {
    float x = ((const Ranked*)a)->v, y = ((const Ranked*)b)->v;
    return x < y ? -1 : x > y;
}
static void ranks(const float* v, int n, float* r) {
    Ranked* t = malloc(sizeof(Ranked) * n);
    for (int i = 0; i < n; i++) { t[i].v = v[i]; t[i].i = i; }
    qsort(t, (size_t)n, sizeof(Ranked), cmpr);
    for (int i = 0; i < n;) {
        int j = i;
        while (j + 1 < n && t[j + 1].v == t[i].v) j++;
        float rank = 0.5f * (i + j);
        for (int k = i; k <= j; k++) r[t[k].i] = rank;
        i = j + 1;
    }
    free(t);
}
// Spearman rank correlation
static float spearman(const float* a, const float* b, int n) {
    float* ra = malloc(sizeof(float) * n);
    float* rb = malloc(sizeof(float) * n);
    ranks(a, n, ra);
    ranks(b, n, rb);
    double ma = 0, mb = 0;
    for (int i = 0; i < n; i++) { ma += ra[i]; mb += rb[i]; }
    ma /= n; mb /= n;
    double sab = 0, saa = 0, sbb = 0;
    for (int i = 0; i < n; i++) {
        double x = ra[i] - ma, y = rb[i] - mb;
        sab += x * y; saa += x * x; sbb += y * y;
    }
    free(ra);
    free(rb);
    return (float)(sab / sqrt(saa * sbb));
}

// Min-max to 0..1 over the robust range, as the map is normalised
static void normalise(const float* v, int n, float* out) {
    float lo, hi;
    robustRange(v, n, &lo, &hi);
    for (int i = 0; i < n; i++) {
        float x = (v[i] - lo) / (hi - lo);
        out[i] = x < 0 ? 0 : (x > 1 ? 1 : x);
    }
}

// The share of a .ncnn.param's convolution weights in the layers up to and
// with the one that makes blob; -1 when none does
static double weightShareAt(const MlxrDepthModelSpec* s, const char* blob) {
    char path[1024], line[1024];
    snprintf(path, sizeof path, "%s/%s", MLXR_DEPTH_ASSETS, s->file);
    FILE* f = fopen(path, "r");
    if (f == NULL) return -1;
    double sum = 0, at = -1;
    while (fgets(line, sizeof line, f) != NULL) {
        char type[64], name[64], tok[64];
        int ins, outs, used = 0, made = 0;
        if (sscanf(line, "%63s %63s %d %d%n", type, name, &ins, &outs, &used) != 4) continue;
        const char* p = line + used;
        for (int i = 0, n; sscanf(p, "%63s%n", tok, &n) == 1; i++, p += n) {
            if (i >= ins && i < ins + outs) made |= strcmp(tok, blob) == 0;
            if (i >= ins + outs && strncmp(tok, "6=", 2) == 0 && strncmp(type, "Convolution", 11) == 0) {
                sum += atof(tok + 2);
            }
        }
        if (made) at = sum;
    }
    fclose(f);
    return sum > 0 && at >= 0 ? at / sum : -1;
}

// Every model's GPU slices (MLXR_DEPTH_CHUNK) fall where Full's do in the
// network. The names alone would not say: most of Full's exist in EdgePad's
// graph too, at other places.
static void checkMilestones(void) {
    static const int presets[] = { 3, 4, 11 };
    const MlxrDepthModelSpec* full = mlxr_depth_model_spec(MLXR_DEPTH_ZIPDEPTH_512x288);
    for (int id = 0; id < MLXR_DEPTH_MODEL_COUNT; id++) {
        const MlxrDepthModelSpec* s = mlxr_depth_model_spec((MlxrDepthModelId)id);
        for (int p = 0; p < 3; p++) {
            int n = 0, nFull = 0;
            const char* const* ms = mlxr_depth_model_milestones(s->id, presets[p], &n);
            const char* const* fs = mlxr_depth_model_milestones(full->id, presets[p], &nFull);
            CHECK(n > 0 && n == nFull, "%s preset %d: %d milestones", s->key, presets[p], n);
            for (int i = 0; i < n && i < nFull; i++) {
                double a = weightShareAt(s, ms[i]), b = weightShareAt(full, fs[i]);
                CHECK(a > 0 && b > 0 && fabs(a - b) < 0.01, "%s preset %d: blob %s at %.3f of the weights, Full's %s at %.3f",
                      s->key, presets[p], ms[i], a, fs[i], b);
            }
        }
    }
    int n = 1;
    CHECK(mlxr_depth_model_milestones(full->id, 0, &n) == NULL && n == 0, "preset 0 slices nothing");
}

static void groupSpec(void) {
    printf("spec\n");
    for (int i = 0; i < MLXR_DEPTH_MODEL_COUNT; i++) {
        const MlxrDepthModelSpec* s = mlxr_depth_model_spec((MlxrDepthModelId)i);
        CHECK(s != NULL && (int)s->id == i, "spec %d", i);
        CHECK(mlxr_depth_model_find(s->key) == s, "find key %s", s->key);
        CHECK(mlxr_depth_model_find(s->file) == s, "find file %s", s->file);
        // Every model's weights are in the assets (Light loads Full's)
        char bin[512];
        snprintf(bin, sizeof bin, "%s/%s", MLXR_DEPTH_ASSETS, s->weights);
        CHECK(access(bin, R_OK) == 0, "%s weights %s", s->key, bin);
    }
    // ZipDepth Full and ZipDepth Light: config.ini's depth_source names, one
    // set of weights, Light the smaller map
    const MlxrDepthModelSpec* full = mlxr_depth_model_find("zipdepth");
    const MlxrDepthModelSpec* light = mlxr_depth_model_find("zipdepth-light");
    CHECK(full != NULL && full->id == MLXR_DEPTH_ZIPDEPTH_512x288, "zipdepth is Full");
    CHECK(light != NULL && light->id == MLXR_DEPTH_ZIPDEPTH_352x192, "zipdepth-light is Light");
    CHECK(light != NULL && full != NULL && strcmp(light->weights, full->weights) == 0, "Light shares Full's weights");
    CHECK(light != NULL && full != NULL && light->width * light->height < full->width * full->height / 2,
          "Light is under half Full's pixels");
    CHECK(mlxr_depth_model_find("/some/dir/zipdepth_352x192.ncnn.param") == light, "find by path");
    const MlxrDepthModelSpec* edge = mlxr_depth_model_find("edgepad");
    CHECK(edge != NULL && edge->id == MLXR_DEPTH_EDGEPAD_512x288, "edgepad is EdgePad");
    CHECK(edge != NULL && full != NULL && edge->width == full->width && edge->height == full->height
          && strcmp(edge->weights, full->weights) != 0, "EdgePad is Full's size with its own weights");
    CHECK(mlxr_depth_model_find("nope") == NULL, "unknown key");
    checkMilestones();
    char err[256] = "";
    MlxrDepthModelOptions o = { 1, 0 };
    CHECK(mlxr_depth_model_load("/nonexistent.ncnn", &o, err, sizeof err) == NULL && err[0],
          "missing file fails with a reason");
}

// Near brighter: larger output on the sphere than on the wall, on the floor's
// near rows than its far rows, and a rank correlation with 1/z (the truth)
static void groupOrder(void) {
    printf("order\n");
    for (int id = 0; id < MLXR_DEPTH_MODEL_COUNT; id++) {
        const MlxrDepthModelSpec* spec = mlxr_depth_model_spec((MlxrDepthModelId)id);
        MlxrDepthModel* m = load((MlxrDepthModelId)id, 4, 0);
        if (m == NULL) continue;
        int w = mlxr_depth_model_width(m), h = mlxr_depth_model_height(m), n = w * h;
        CHECK(w == spec->width && h == spec->height, "%s size %dx%d", spec->name, w, h);
        float* z = malloc(sizeof(float) * n);
        uint8_t* rgba = malloc((size_t)n * 4);
        uint8_t* part = malloc((size_t)n);
        sceneRender(SCENE_ROOM, w, h, 0.0f, rgba, z);
        scenePart(SCENE_ROOM, w, h, 0.0f, part);
        free(rgba);
        float* out = runScene(m, SCENE_ROOM, 0.0f);
        int finite = 1;
        for (int i = 0; i < n; i++) finite &= isfinite(out[i]) != 0;
        CHECK(finite, "%s output finite", spec->name);
        float* nrm = malloc(sizeof(float) * n);
        normalise(out, n, nrm);
        float near = medianWhere(nrm, part, w, h, PART_NEAR, 0, h);
        float wall = medianWhere(nrm, part, w, h, PART_WALL, 0, h);
        float box = medianWhere(nrm, part, w, h, PART_BOX, 0, h);
        float floorNear = medianWhere(nrm, part, w, h, PART_FLOOR, h * 9 / 10, h);
        float floorFar = medianWhere(nrm, part, w, h, PART_FLOOR, h / 2, h * 6 / 10);
        float* inv = malloc(sizeof(float) * n);
        for (int i = 0; i < n; i++) inv[i] = 1.0f / z[i];
        float rho = spearman(out, inv, n);
        printf("  %-26s room: sphere %.2f box %.2f wall %.2f floor near %.2f far %.2f, "
               "spearman vs 1/z %.3f\n", spec->name, near, box, wall, floorNear, floorFar, rho);
        CHECK(near > wall + 0.2f, "%s: sphere %.2f nearer than wall %.2f", spec->name, near, wall);
        CHECK(box > wall, "%s: box %.2f nearer than wall %.2f", spec->name, box, wall);
        CHECK(near > box, "%s: sphere %.2f nearer than box %.2f", spec->name, near, box);
        CHECK(floorNear > floorFar, "%s: floor near %.2f > far %.2f", spec->name, floorNear, floorFar);
        CHECK(rho > 0.75f, "%s: spearman %.3f", spec->name, rho);
        free(out);

        sceneRender(SCENE_DISC, w, h, 0.0f, (rgba = malloc((size_t)n * 4)), z);
        free(rgba);
        scenePart(SCENE_DISC, w, h, 0.0f, part);
        out = runScene(m, SCENE_DISC, 0.0f);
        normalise(out, n, nrm);
        float disc = medianWhere(nrm, part, w, h, PART_NEAR, 0, h);
        float back = medianWhere(nrm, part, w, h, PART_WALL, 0, h);
        printf("  %-26s disc: disc %.2f backdrop %.2f\n", spec->name, disc, back);
        // No floor, no perspective: only the occlusion edge and the size say
        // which is nearer, so the margin is smaller than the room's
        CHECK(disc > back + 0.05f, "%s: disc %.2f nearer than backdrop %.2f", spec->name, disc, back);
        free(out);
        free(nrm);
        free(inv);
        free(z);
        free(part);
        mlxr_depth_model_free(m);
    }
}

static float maxAbsDiff(const float* a, const float* b, int n, float* range) {
    float d = 0, lo = INFINITY, hi = -INFINITY;
    for (int i = 0; i < n; i++) {
        d = fmaxf(d, fabsf(a[i] - b[i]));
        lo = fminf(lo, a[i]);
        hi = fmaxf(hi, a[i]);
    }
    *range = hi - lo;
    return d;
}

// The same input twice gives the same map; 1 and 4 threads agree
static void groupStable(void) {
    printf("stable\n");
    for (int id = 0; id < MLXR_DEPTH_MODEL_COUNT; id++) {
        const MlxrDepthModelSpec* spec = mlxr_depth_model_spec((MlxrDepthModelId)id);
        MlxrDepthModel* m4 = load((MlxrDepthModelId)id, 4, 0);
        MlxrDepthModel* m1 = load((MlxrDepthModelId)id, 1, 0);
        if (m4 == NULL || m1 == NULL) { mlxr_depth_model_free(m4); mlxr_depth_model_free(m1); continue; }
        int n = mlxr_depth_model_width(m4) * mlxr_depth_model_height(m4);
        float* a = runScene(m4, SCENE_ROOM, 0.0f);
        float* other = runScene(m4, SCENE_DISC, 0.0f);
        float* b = runScene(m4, SCENE_ROOM, 0.0f);
        float* c = runScene(m1, SCENE_ROOM, 0.0f);
        float range;
        float dRepeat = maxAbsDiff(a, b, n, &range);
        float dThreads = maxAbsDiff(a, c, n, &range);
        printf("  %-26s repeat max diff %.3g, 1 vs 4 threads %.3g (range %.3g)\n", spec->name,
               dRepeat, dThreads, range);
        CHECK(dRepeat == 0.0f, "%s repeat differs by %g", spec->name, dRepeat);
        CHECK(dThreads <= 1e-3f * range, "%s threads differ by %g of %g", spec->name, dThreads, range);
        free(a); free(b); free(c); free(other);
        mlxr_depth_model_free(m4);
        mlxr_depth_model_free(m1);
    }
}

// The model on ncnn's Vulkan path against its CPU path, in two steps. The
// fp32 GPU path must compute the same map as the CPU: that is the check on
// the plumbing, the staging and the output layout, and on the Frame it comes
// out bit for bit. The fp16 GPU path is what the engine ships, and fp16
// arithmetic drifts from fp32 on sharp content — a few percent on the disc
// scene's edges, less on the room — so it gets the looser bounds and keeps
// the order of the parts. Without a usable device ncnn drops the GPU and
// every load is the CPU path, which agrees exactly.
static void groupGpu(void) {
    printf("gpu\n");
    for (int id = 0; id < MLXR_DEPTH_MODEL_COUNT; id++) {
        const MlxrDepthModelSpec* spec = mlxr_depth_model_spec((MlxrDepthModelId)id);
        MlxrDepthModel* cpu = load((MlxrDepthModelId)id, 4, 0);
        MlxrDepthModel* g32 = load((MlxrDepthModelId)id, 4, MLXR_DEPTH_GPU);
        MlxrDepthModel* g16 = load((MlxrDepthModelId)id, 4, MLXR_DEPTH_GPU | MLXR_DEPTH_FP16);
        // fp16 asked for on the CPU path, or on a GPU load that fell back to
        // it: fp32 all the same
        MlxrDepthModel* c16 = load((MlxrDepthModelId)id, 4, MLXR_DEPTH_FP16);
        if (c16 != NULL) {
            CHECK(!mlxr_depth_model_gpu(c16) && !(mlxr_depth_model_flags(c16) & MLXR_DEPTH_FP16),
                  "%s: the CPU path runs fp32 when fp16 is asked for", spec->name);
            mlxr_depth_model_free(c16);
        }
        if (g16 != NULL && !mlxr_depth_model_gpu(g16)) {
            CHECK(!(mlxr_depth_model_flags(g16) & MLXR_DEPTH_FP16),
                  "%s: the CPU fallback of a GPU load runs fp32", spec->name);
        }
        if (cpu == NULL || g32 == NULL || g16 == NULL) {
            mlxr_depth_model_free(cpu); mlxr_depth_model_free(g32); mlxr_depth_model_free(g16);
            continue;
        }
        int w = mlxr_depth_model_width(cpu), h = mlxr_depth_model_height(cpu), n = w * h;
        CHECK(w == mlxr_depth_model_width(g32) && h == mlxr_depth_model_height(g32), "%s sizes differ", spec->name);
        printf("  %-26s cpu: gpu %d fp16 %d; gpu fp32: gpu %d fp16 %d; gpu fp16: gpu %d fp16 %d\n", spec->name,
               mlxr_depth_model_gpu(cpu) != 0, (mlxr_depth_model_flags(cpu) & MLXR_DEPTH_FP16) != 0,
               mlxr_depth_model_gpu(g32) != 0, (mlxr_depth_model_flags(g32) & MLXR_DEPTH_FP16) != 0,
               mlxr_depth_model_gpu(g16) != 0, (mlxr_depth_model_flags(g16) & MLXR_DEPTH_FP16) != 0);
        uint8_t* part = malloc((size_t)n);
        for (int s = 0; s < 2; s++) {
            scenePart((SceneId)s, w, h, 0.0f, part);
            float* a = runScene(cpu, (SceneId)s, 0.0f);
            float* b = runScene(g32, (SceneId)s, 0.0f);
            float* c = runScene(g16, (SceneId)s, 0.0f);
            float *na = malloc(sizeof(float) * n), *nb = malloc(sizeof(float) * n), *nc = malloc(sizeof(float) * n);
            normalise(a, n, na); normalise(b, n, nb); normalise(c, n, nc);
            double m32 = 0, m16 = 0;
            for (int i = 0; i < n; i++) { m32 += fabsf(nb[i] - na[i]); m16 += fabsf(nc[i] - na[i]); }
            m32 /= n; m16 /= n;
            float rho32 = spearman(a, b, n), rho16 = spearman(a, c, n);
            float nearA = medianWhere(na, part, w, h, PART_NEAR, 0, h);
            float farA = medianWhere(na, part, w, h, PART_WALL, 0, h);
            float nearC = medianWhere(nc, part, w, h, PART_NEAR, 0, h);
            float farC = medianWhere(nc, part, w, h, PART_WALL, 0, h);
            printf("  %s: fp32 vs cpu madm %.4f rho %.4f | fp16 vs cpu madm %.4f rho %.4f "
                   "(near/far fp16 %.2f/%.2f cpu %.2f/%.2f)\n",
                   s == 0 ? "room" : "disc", m32, rho32, m16, rho16, nearC, farC, nearA, farA);
            CHECK(m32 < 0.005 && rho32 > 0.999f,
                  "%s: the fp32 GPU path differs from the CPU path (madm %.4f rho %.4f)", spec->name, m32, rho32);
            CHECK(m16 < 0.05f && rho16 > 0.97f,
                  "%s: the fp16 GPU path differs by %.4f of the range (rho %.3f)", spec->name, m16, rho16);
            CHECK(nearA > farA && nearC > farC, "%s: gpu and cpu agree on near vs far", spec->name);
            free(na); free(nb); free(nc); free(a); free(b); free(c);
        }
        free(part);
        mlxr_depth_model_free(cpu);
        mlxr_depth_model_free(g32);
        mlxr_depth_model_free(g16);
    }
}

// ncnn's Vulkan fp16 arithmetic against its fp32 on the same model. The CPU
// path has no fp16 and ignores the flag, so without a GPU both loads are the
// CPU path and agree exactly.
static void groupArith(void) {
    printf("arith\n");
    for (int id = 0; id < MLXR_DEPTH_MODEL_COUNT; id++) {
        const MlxrDepthModelSpec* spec = mlxr_depth_model_spec((MlxrDepthModelId)id);
        MlxrDepthModel* a = load((MlxrDepthModelId)id, 4, MLXR_DEPTH_GPU);
        MlxrDepthModel* b = load((MlxrDepthModelId)id, 4, MLXR_DEPTH_GPU | MLXR_DEPTH_FP16);
        if (a == NULL || b == NULL) { mlxr_depth_model_free(a); mlxr_depth_model_free(b); continue; }
        int n = mlxr_depth_model_width(a) * mlxr_depth_model_height(a);
        float* x = runScene(a, SCENE_ROOM, 0.0f);
        float* y = runScene(b, SCENE_ROOM, 0.0f);
        float* nx = malloc(sizeof(float) * n);
        float* ny = malloc(sizeof(float) * n);
        normalise(x, n, nx);
        normalise(y, n, ny);
        double mad = 0;
        float mx = 0;
        for (int i = 0; i < n; i++) { float d = fabsf(nx[i] - ny[i]); mad += d; mx = fmaxf(mx, d); }
        mad /= n;
        printf("  %-26s fp16 vs fp32 arithmetic: normalised mean abs diff %.4f, max %.4f "
               "(%.2f / %.2f levels of 255)\n", spec->name, mad, mx, mad * 255, mx * 255);
        CHECK(mad < 0.01, "%s fp16 arithmetic mean diff %.4f", spec->name, mad);
        free(x); free(y); free(nx); free(ny);
        mlxr_depth_model_free(a);
        mlxr_depth_model_free(b);
    }
}

// The normalisation: the range, near = 1, the guide colour, the resets
static void groupNorm(void) {
    printf("norm\n");
    const int w = 64, h = 32, n = w * h;
    MlxrDepthNorm* nm = mlxr_depth_norm_create(w, h);
    float* raw = malloc(sizeof(float) * n);
    float* guide = malloc(sizeof(float) * n * 3);
    uint8_t* rgba = malloc((size_t)n * 4);
    float* depth = malloc(sizeof(float) * n);
    for (int i = 0; i < n; i++) {
        raw[i] = 10.0f + 90.0f * (float)(i % w) / (w - 1);  // larger to the right = nearer
        guide[i * 3 + 0] = 0.25f; guide[i * 3 + 1] = 0.5f; guide[i * 3 + 2] = 1.0f;
    }
    raw[5] = NAN;
    MlxrDepthParams p;
    mlxr_depth_params_default(&p);
    int64_t t = 1000000000LL;
    mlxr_depth_norm_run(nm, &p, raw, guide, 0, t, rgba, depth);
    CHECK(depth[0] < 0.05f && depth[w - 1] > 0.95f, "range spans the map: %.3f %.3f", depth[0], depth[w - 1]);
    CHECK(depth[5] == 0.0f, "NaN reads as far: %.3f", depth[5]);
    CHECK(rgba[0] == 64 && rgba[1] == 128 && rgba[2] == 255, "guide rgb %d %d %d", rgba[0], rgba[1], rgba[2]);
    int alphaOk = 1, mono = 1;
    for (int i = 0; i < n; i++) alphaOk &= rgba[i * 4 + 3] == (uint8_t)(depth[i] * 255.0f + 0.5f);
    for (int x = 7; x < w; x++) mono &= depth[x] >= depth[x - 1];
    CHECK(alphaOk, "alpha is the depth");
    CHECK(mono, "monotonic in the model output");
    // A scene twice as deep 10 ms later: the averages hold the old one back...
    for (int i = 0; i < n; i++) raw[i] = 100.0f - 90.0f * (float)(i % w) / (w - 1);
    mlxr_depth_norm_run(nm, &p, raw, guide, 0, t + 10000000LL, rgba, depth);
    float held = depth[w - 1];
    // ...and a texel+range reset takes the new one as it is
    mlxr_depth_norm_run(nm, &p, raw, guide, DEPTH_RESET_TEXEL | DEPTH_RESET_RANGE,
                        t + 20000000LL, rgba, depth);
    printf("  after a flip: averaged right edge %.3f, after reset %.3f\n", held, depth[w - 1]);
    CHECK(held > 0.3f, "averages carry over: %.3f", held);
    CHECK(depth[w - 1] < 0.02f && depth[0] > 0.98f, "reset takes the new map: %.3f %.3f",
          depth[0], depth[w - 1]);
    // The remap pulls the overall shape toward convergence
    p.global = 0.5f;
    p.local = 1.4f;
    p.tauMs = 0;
    p.rangeTauMs = 0;
    mlxr_depth_norm_run(nm, &p, raw, guide, 0, t + 30000000LL, rgba, depth);
    CHECK(depth[w / 2] > 0.2f && depth[w / 2] < 0.8f && depth[0] <= 1.0f, "remap stays in range");
    free(raw); free(guide); free(rgba); free(depth);
    mlxr_depth_norm_free(nm);
}

// [3d] steady_depth through the whole step: the page's wobble is held down
// more than the plain average holds it, and an object that moves is not
static void groupSteady(void) {
    printf("steady\n");
    const int w = 64, h = 16, n = w * h;
    float* raw = malloc(sizeof(float) * n);
    float* guide = calloc((size_t)n * 3, sizeof(float));
    float still[2], moved[2];
    for (int pass = 0; pass < 2; pass++) {
        MlxrDepthParams p;
        mlxr_depth_params_default(&p);
        CHECK(p.steady == 0, "off by default");
        p.steady = pass;
        MlxrDepthNorm* nm = mlxr_depth_norm_create(w, h);
        for (int i = 0; i < n; i++) raw[i] = i % w >= 10 && i % w < 20 ? 60.0f : 20.0f;
        mlxr_depth_norm_run(nm, &p, raw, guide, 0, 1000000000LL, NULL, NULL);
        for (int i = 0; i < n; i++) raw[i] = i % w >= 30 && i % w < 40 ? 60.0f : 20.4f;
        mlxr_depth_norm_run(nm, &p, raw, guide, 0, 1050000000LL, NULL, NULL);
        const float* avg = mlxr_depth_norm_average(nm);
        still[pass] = avg[8 * w + 50] - 20.0f;
        moved[pass] = avg[8 * w + 35];
        mlxr_depth_norm_free(nm);
    }
    printf("  page wobble %.3f -> %.3f of 0.4, moved object %.2f -> %.2f of 60\n", still[0], still[1], moved[0],
           moved[1]);
    CHECK(still[1] > 0.0f && still[1] < 0.5f * still[0], "the wobble is held down: %.3f from %.3f", still[1], still[0]);
    CHECK(moved[1] >= moved[0], "the moved object lags no more: %.2f from %.2f", moved[1], moved[0]);
    free(raw);
    free(guide);
}

// Native (lane wave5-depth, PLAN 5.4): an edge in the guide moves between two
// maps. With the motion reset the average starts again where the picture
// changed and keeps its history where it did not; without it every texel
// carries the old depth for a while
static void groupMotion(void) {
    printf("motion\n");
    const int w = 64, h = 16, n = w * h;
    float* raw = malloc(sizeof(float) * n);
    float* guide = malloc(sizeof(float) * n * 3);
    MlxrDepthParams p;
    mlxr_depth_params_default(&p);
    p.rangeTauMs = 0;
    for (int pass = 0; pass < 2; pass++) {
        p.motion = pass == 0 ? 0.0f : 0.10f;
        MlxrDepthNorm* nm = mlxr_depth_norm_create(w, h);
        int64_t t = 1000000000LL;
        // First map: a bright object over columns 10..19, near (60) on a far
        // page (20)
        for (int i = 0; i < n; i++) {
            int x = i % w;
            int in = x >= 10 && x < 20;
            float g = in ? 0.9f : 0.1f;
            guide[i * 3 + 0] = guide[i * 3 + 1] = guide[i * 3 + 2] = g;
            raw[i] = in ? 60.0f : 20.0f;
        }
        mlxr_depth_norm_run(nm, &p, raw, guide, 0, t, NULL, NULL);
        // 20 ms on the object has moved to columns 30..39; the model also
        // wobbles the far page a little (21) where nothing moved
        for (int i = 0; i < n; i++) {
            int x = i % w;
            int in = x >= 30 && x < 40;
            float g = in ? 0.9f : 0.1f;
            guide[i * 3 + 0] = guide[i * 3 + 1] = guide[i * 3 + 2] = g;
            raw[i] = in ? 60.0f : 21.0f;
        }
        mlxr_depth_norm_run(nm, &p, raw, guide, 0, t + 20000000LL, NULL, NULL);
        const float* avg = mlxr_depth_norm_average(nm);
        int row = 8 * w;
        float oldSpot = avg[row + 15], newSpot = avg[row + 35], still = avg[row + 50];
        int resets = mlxr_depth_norm_motion_resets(nm);
        printf("  motion %.2f: where it was %.2f, where it is %.2f, the still page %.2f, %d texels started again\n",
               p.motion, oldSpot, newSpot, still, resets);
        // The still page keeps averaging either way: between 20 and 21
        CHECK(still > 20.0f && still < 21.0f, "still page averaged: %.3f", still);
        if (pass == 0) {
            CHECK(oldSpot > 30.0f && newSpot < 50.0f, "without it the old depth trails: %.2f %.2f", oldSpot, newSpot);
            CHECK(resets == 0, "off: no texel starts again (%d)", resets);
        } else {
            CHECK(oldSpot == 21.0f && newSpot == 60.0f, "with it the moved texels take the new map: %.2f %.2f",
                  oldSpot, newSpot);
            CHECK(resets == 20 * h, "the two moved bands start again, nothing else (%d)", resets);
        }
        mlxr_depth_norm_free(nm);
    }
    free(raw);
    free(guide);
}

// Native (lane wave5-depth, PLAN 5.6): the depth scale. At 100 and 100 the
// map is exactly the plain normalisation; otherwise every texel is
// convergence + global * (shape - convergence) + local * (detail), the shape
// the map's box low pass (radius 11 texels of a 256 map, scaled with it) and
// the detail what is left, held to 0..1
static void groupScale(void) {
    printf("scale\n");
    const int w = 64, h = 32, n = w * h;
    float* raw = malloc(sizeof(float) * n);
    float* guide = malloc(sizeof(float) * n * 3);
    float* plain = malloc(sizeof(float) * n);
    float* got = malloc(sizeof(float) * n);
    float* base = malloc(sizeof(float) * n);
    float* low = malloc(sizeof(float) * n);
    float* scratch = malloc(sizeof(float) * n);
    float* cols = malloc(sizeof(float) * w);
    for (int i = 0; i < n; i++) {
        int x = i % w, y = i / w;
        // A slope (the overall shape) with a bump on it (local detail). The
        // bump stays inside the slope's span, so the plain map does not
        // already hold its top at 1 and leave a larger local gain nothing to
        // show
        raw[i] = 10.0f + 40.0f * (float)y / (h - 1) + ((x - 40) * (x - 40) + (y - 12) * (y - 12) < 25 ? 10.0f : 0.0f);
        guide[i * 3 + 0] = guide[i * 3 + 1] = guide[i * 3 + 2] = 0.5f;
    }
    MlxrDepthParams p;
    mlxr_depth_params_default(&p);
    p.tauMs = 0;
    p.rangeTauMs = 0;
    MlxrDepthNorm* nm = mlxr_depth_norm_create(w, h);
    mlxr_depth_norm_run(nm, &p, raw, guide, 0, 1000000000LL, NULL, plain);
    // 100 and 100 is the plain map, bit for bit
    p.global = 1.0f;
    p.local = 1.0f;
    mlxr_depth_norm_run(nm, &p, raw, guide, 0, 1010000000LL, NULL, got);
    CHECK(memcmp(plain, got, sizeof(float) * n) == 0, "100/100 leaves the map alone");
    lowPass(plain, low, scratch, cols, w, h, 11 * w / 256, 11 * h / 256);
    int bump = 12 * w + 40, beside = 12 * w + 20;
    CHECK(plain[bump] < 0.99f && low[bump] < plain[bump],
          "the bump is detail inside the range: plain %.3f, its shape %.3f", plain[bump], low[bump]);
    const float gains[][2] = { { 1.0f, 1.5f }, { 0.5f, 1.0f }, { 0.6f, 1.4f }, { 1.0f, 0.0f } };
    for (size_t k = 0; k < sizeof gains / sizeof gains[0]; k++) {
        p.global = gains[k][0];
        p.local = gains[k][1];
        mlxr_depth_norm_run(nm, &p, raw, guide, 0, 1020000000LL + (int64_t)k * 10000000LL, NULL, got);
        float worst = 0.0f, spreadBase = 0.0f, spreadGot = 0.0f;
        for (int i = 0; i < n; i++) {
            float want = p.convergence + p.global * (low[i] - p.convergence) + p.local * (plain[i] - low[i]);
            want = want < 0.0f ? 0.0f : (want > 1.0f ? 1.0f : want);
            worst = fmaxf(worst, fabsf(got[i] - want));
        }
        // The bump over the slope beside it, against the same global gain
        // with the local gain at 1, so only the local gain differs
        float l = p.local;
        p.local = 1.0f;
        mlxr_depth_norm_run(nm, &p, raw, guide, 0, 1060000000LL + (int64_t)k * 10000000LL, NULL, base);
        p.local = l;
        spreadBase = base[bump] - base[beside];
        spreadGot = got[bump] - got[beside];
        printf("  global %.1f local %.1f: worst %.2g from the formula, bump over its row %.3f (local 1: %.3f)\n",
               p.global, p.local, worst, spreadGot, spreadBase);
        CHECK(worst < 1e-5f, "global %.1f local %.1f follows the remap (%.2g)", p.global, p.local, worst);
        if (p.local > 1.0f) CHECK(spreadGot > spreadBase, "more local gain pops the bump out more");
        if (p.local == 0.0f) CHECK(fabsf(got[bump] - low[bump]) < 1e-5f, "no local gain leaves the shape alone");
    }
    // The whole map toward the screen plane: half the global gain halves the
    // shape's distance from the convergence where there is no detail
    int flatSpot = 28 * w + 5;
    p.global = 0.5f;
    p.local = 1.0f;
    mlxr_depth_norm_run(nm, &p, raw, guide, 0, 1100000000LL, NULL, got);
    CHECK(fabsf((got[flatSpot] - p.convergence) - 0.5f * (low[flatSpot] - p.convergence)
                - (plain[flatSpot] - low[flatSpot])) < 1e-5f, "global 0.5 halves the shape");
    mlxr_depth_norm_free(nm);
    free(raw); free(guide); free(plain); free(got); free(base); free(low); free(scratch); free(cols);
}

static void sleepMs(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

// The engine: ready, frame ids through, a replaced capture, near > far in the
// published map, the rate held
static void groupEngine(void) {
    printf("engine\n");
    MlxrDepthConfig cfg = { 0 };
    cfg.modelPath = modelPath(MLXR_DEPTH_ZIPDEPTH_512x288);
    cfg.threads = 3;
    cfg.keepRaw = 1;
    // The stops here wait the thread out however long its run takes (a map
    // takes over 2 s on the CPU under qemu): the default limit would let it
    // go, and then no engine starts again in this process
    cfg.stopTimeoutMs = -1;
    mlxr_depth_params_default(&cfg.params);
    MlxrDepthEngine* e = mlxr_depth_start(&cfg);
    CHECK(e != NULL, "engine starts");
    if (e == NULL) return;
    char err[256];
    MlxrDepthState st = mlxr_depth_wait_ready(e, 30000, err, sizeof err);
    CHECK(st == MLXR_DEPTH_READY, "engine ready: %s", err);
    int w, h;
    mlxr_depth_size(e, &w, &h);
    const MlxrDepthModelSpec* spec = mlxr_depth_model_spec(MLXR_DEPTH_ZIPDEPTH_512x288);
    CHECK(w == spec->width && h == spec->height, "engine size %dx%d", w, h);
    uint8_t* rgba = malloc((size_t)w * h * 4);
    uint8_t* part = malloc((size_t)w * h);
    sceneRender(SCENE_ROOM, w, h, 0.0f, rgba, NULL);
    scenePart(SCENE_ROOM, w, h, 0.0f, part);
    CHECK(mlxr_depth_submit(e, rgba, (size_t)w * 4, 128, 128, 0, 1, 0) == -1, "wrong size refused");
    CHECK(mlxr_depth_acquire(e, 0) == NULL, "nothing before the first map");
    int64_t t0 = mlxr_depth_now_ns();
    int r1 = mlxr_depth_submit(e, rgba, (size_t)w * 4, w, h, 0, 101, t0);
    CHECK(r1 == 1, "first submit queued (%d)", r1);
    const MlxrDepthResult* r = NULL;
    for (int i = 0; i < 2000 && r == NULL; i++) {
        r = mlxr_depth_acquire(e, 0);
        if (r == NULL) sleepMs(1);
    }
    CHECK(r != NULL, "a map comes back");
    if (r != NULL) {
        CHECK(r->frameId == 101 && r->captureNs == t0 && r->seq == 1, "frame id %llu seq %llu",
              (unsigned long long)r->frameId, (unsigned long long)r->seq);
        CHECK(r->width == w && r->height == h && r->raw != NULL, "result shape");
        CHECK(r->doneNs >= r->startNs && r->startNs >= r->submitNs, "times in order");
        float* d = malloc(sizeof(float) * w * h);
        memcpy(d, r->depth, sizeof(float) * w * h);
        float near = medianWhere(d, part, w, h, PART_NEAR, 0, h);
        float wall = medianWhere(d, part, w, h, PART_WALL, 0, h);
        printf("  engine map: sphere %.2f wall %.2f, model %.1f ms, convert %.2f ms, "
               "normalise %.2f ms\n", near, wall, r->modelMs, r->convertMs, r->normMs);
        CHECK(near > wall + 0.2f, "engine map near %.2f > far %.2f", near, wall);
        int alphaOk = 1, guideOk = 1;
        for (int i = 0; i < w * h; i++) {
            alphaOk &= r->rgba[i * 4 + 3] == (uint8_t)(r->depth[i] * 255.0f + 0.5f);
            for (int c = 0; c < 3; c++) guideOk &= r->rgba[i * 4 + c] == rgba[i * 4 + c];
        }
        CHECK(alphaOk, "map alpha is the depth");
        CHECK(guideOk, "map rgb is the frame it came from");
        CHECK(mlxr_depth_acquire(e, r->seq) == NULL, "nothing newer yet");
        mlxr_depth_release(e, r);
        free(d);
    }
    // Hold the depth thread to a slow rate so captures queue, then replace
    mlxr_depth_set_rate(e, 2);
    sleepMs(5);
    mlxr_depth_submit(e, rgba, (size_t)w * 4, w, h, 0, 200, mlxr_depth_now_ns());
    int rr = mlxr_depth_submit(e, rgba, (size_t)w * 4, w, h, 0, 201, mlxr_depth_now_ns());
    CHECK(rr == 0, "a second waiting capture replaces the first (%d)", rr);
    CHECK(mlxr_depth_due(e, mlxr_depth_now_ns()) == 0, "not due while a capture waits");
    MlxrDepthStats s;
    mlxr_depth_stats(e, &s);
    CHECK(s.replaced >= 1, "replaced counted");
    // A 60 fps feed for 2 s at 10 maps/s
    mlxr_depth_set_rate(e, 0);
    r = NULL;
    for (int i = 0; i < 2000 && r == NULL; i++) {
        r = mlxr_depth_acquire(e, 1);
        if (r == NULL) sleepMs(1);
    }
    CHECK(r != NULL && r->frameId == 201, "the newest capture ran (frame %llu)",
          r ? (unsigned long long)r->frameId : 0ULL);
    uint64_t have = r ? r->seq : 1;
    mlxr_depth_release(e, r);
    mlxr_depth_set_rate(e, 10);
    mlxr_depth_stats(e, &s);
    uint64_t maps0 = s.maps;
    // Rendered ahead: the ray tracer is slower than a frame and would make
    // the feed itself late
    enum { FEED = 8 };
    uint8_t* feed[FEED];
    for (int i = 0; i < FEED; i++) {
        feed[i] = malloc((size_t)w * h * 4);
        sceneRender(SCENE_ROOM, w, h, i * 0.05f, feed[i], NULL);
    }
    int64_t start = mlxr_depth_now_ns(), next = start;
    uint64_t frame = 1000, lastFrame = 0;
    int ordered = 1;
    while (mlxr_depth_now_ns() - start < 2000000000LL) {
        int64_t now = mlxr_depth_now_ns();
        if (now < next) { sleepMs(1); continue; }
        next += 16666667;
        frame++;
        if (mlxr_depth_due(e, now)) {
            mlxr_depth_submit(e, feed[frame % FEED], (size_t)w * 4, w, h, 0, frame, now);
        }
        const MlxrDepthResult* x = mlxr_depth_acquire(e, have);
        if (x) {
            ordered &= x->frameId > lastFrame;
            lastFrame = x->frameId;
            have = x->seq;
            mlxr_depth_release(e, x);
        }
    }
    mlxr_depth_stats(e, &s);
    float rate = (float)(s.maps - maps0) / 2.0f;
    printf("  at a 10/s target: %.1f maps/s, model avg %.1f ms p95 %.1f ms, submit to map %.1f ms\n",
           rate, s.modelMsAvg, s.modelMsP95, s.latencyMsAvg);
    CHECK(rate >= 8.0f && rate <= 11.0f, "rate held: %.1f maps/s", rate);
    CHECK(ordered, "maps come in frame order");
    mlxr_depth_reset(e);
    for (int i = 0; i < FEED; i++) free(feed[i]);
    free(rgba);
    free(part);
    CHECK(mlxr_depth_stop(e) == 0, "a stop waits the thread out");

    // A model that will not load says so
    cfg.modelPath = "/nonexistent.ncnn";
    e = mlxr_depth_start(&cfg);
    CHECK(e != NULL, "an engine starts after a stop that waited");
    if (e == NULL) return;
    st = mlxr_depth_wait_ready(e, 5000, err, sizeof err);
    CHECK(st == MLXR_DEPTH_FAILED && err[0], "a bad model fails: %s", err);
    CHECK(mlxr_depth_due(e, mlxr_depth_now_ns()) == 0, "never due when failed");
    CHECK(mlxr_depth_stop(e) == 0, "a failed engine stops");
}

// A stop that cannot wait the thread out (here: still loading and warming
// up, as a run stuck on a hung GPU would be) lets it go instead of blocking,
// says so, and no engine starts after it; the thread frees the engine itself
// when it ends. Its own process: the refusal to start again is for good.
static void groupStop(void) {
    printf("stop\n");
    MlxrDepthConfig cfg = { 0 };
    cfg.modelPath = modelPath(MLXR_DEPTH_ZIPDEPTH_512x288);
    cfg.threads = 1;
    cfg.warmupRuns = 3;
    cfg.stopTimeoutMs = 1;
    mlxr_depth_params_default(&cfg.params);
    MlxrDepthEngine* e = mlxr_depth_start(&cfg);
    CHECK(e != NULL, "engine starts");
    if (e == NULL) return;
    int64_t t0 = mlxr_depth_now_ns();
    int rc = mlxr_depth_stop(e);
    float stopMs = (float)(mlxr_depth_now_ns() - t0) / 1e6f;
    printf("  stop with a 1 ms limit while loading: %d after %.1f ms\n", rc, stopMs);
    CHECK(rc == 1, "a stop that runs out of time lets the thread go");
    CHECK(stopMs < 500.0f, "and does not wait for it (%.1f ms)", stopMs);
    CHECK(mlxr_depth_start(&cfg) == NULL, "no engine starts after a thread was let go");
    // The orphan finishes its load, sees the exit and frees the engine
    CHECK(mlxr_depth_threads_live() == 1, "the thread let go is still running (%d)", mlxr_depth_threads_live());
    int left = -1;
    for (int i = 0; i < 1200 && (left = mlxr_depth_threads_live()) > 0; i++) sleepMs(100);
    CHECK(left == 0, "the thread that was let go ends on its own (%d left)", left);
}

// A GPU that stops answering (run with MLXR_NCNN_FENCE_TIMEOUT_MS=1, so the
// first fence wait runs out): the load fails without falling back to the CPU
// under the GPU's feet or freeing what it may still use, says so, and no
// engine starts after it. The process ends cleanly (ncnn leaves the device
// alone at exit). Skipped (77) without a Vulkan device or the ncnn patch.
static int hangSkipped;
static void groupHang(void) {
    printf("hang\n");
    char err[256] = "";
    MlxrDepthModelOptions o = { 2, MLXR_DEPTH_GPU | MLXR_DEPTH_FP16 };
    MlxrDepthModel* m = mlxr_depth_model_load(modelPath(MLXR_DEPTH_ZIPDEPTH_512x288), &o, err, sizeof err);
    if (!mlxr_depth_gpu_hung()) {
        // No device (the CPU path loaded), or an ncnn without the patch
        printf("  no fence ran out (%s): skipped\n", m != NULL && mlxr_depth_model_gpu(m) ? "GPU" : "no GPU");
        mlxr_depth_model_free(m);
        hangSkipped = 1;
        return;
    }
    printf("  load with a 1 ms fence limit: %s (%s)\n", m != NULL ? "loaded" : "failed", err);
    if (m != NULL) {
        // The load got through (its trial run's waits held): the next run hangs
        int rc = mlxr_depth_model_run(m, NULL);
        CHECK(rc == MLXR_DEPTH_RUN_HUNG || rc == 0, "a run says it hung (%d)", rc);
        mlxr_depth_model_free(m);
    } else {
        CHECK(strstr(err, "GPU") != NULL, "the load says the GPU stopped answering: %s", err);
    }
    MlxrDepthConfig cfg = { 0 };
    cfg.modelPath = modelPath(MLXR_DEPTH_ZIPDEPTH_512x288);
    cfg.threads = 1;
    mlxr_depth_params_default(&cfg.params);
    CHECK(mlxr_depth_start(&cfg) == NULL, "no engine starts after the GPU hung");
}

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : NULL;
    struct { const char* name; void (*fn)(void); } groups[] = {
        { "spec", groupSpec }, { "order", groupOrder }, { "stable", groupStable },
        { "gpu", groupGpu }, { "arith", groupArith }, { "norm", groupNorm }, { "motion", groupMotion }, { "steady", groupSteady },
        { "scale", groupScale },
        { "engine", groupEngine }, { "stop", groupStop }, { "hang", groupHang },
    };
    for (size_t i = 0; i < sizeof groups / sizeof groups[0]; i++) {
        if (only == NULL || strcmp(only, groups[i].name) == 0) groups[i].fn();
    }
    printf("%d checks, %d failures\n", checks, failures);
    if (hangSkipped && failures == 0) return 77;
    return failures ? 1 : 0;
}
