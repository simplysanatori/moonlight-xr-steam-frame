#!/bin/bash
# Builds ncnn for the depth lane, outside the repo:
#   $ROOT/src/ncnn             the source (the pinned commit below, with its
#                              glslang submodule)
#   $ROOT/build                the CMake build (Vulkan, simplevk, simpleomp)
#   $ROOT/dist/lib/libncnn.a   the library
#   $ROOT/dist/lib/libglslang.a, libSPIRV.a
#                              the glslang static libs ncnn's Vulkan backend
#                              compiles its shaders through
#   $ROOT/dist/include/ncnn/   the public headers
# depth/CMakeLists.txt finds dist/ through MLXR_NCNN_DIR (default this ROOT).
# ~10 min build at -j3 on the Frame, first time (the clone and the configure
# step download ncnn and glslang from GitHub). GPLv3 (this script); ncnn is
# BSD 3-Clause and so is the glslang it vendors (dist/LICENSE.*).
#
# Patch applied here (ncnn-low-priority.patch):
#   1. Guard vkDestroyInstance in destroy_gpu_instance() when instance is NULL.
#   2. Optional VK_KHR_global_priority / VK_EXT_global_priority LOW on ncnn's
#      Vulkan queues (opt-in via MLXR_NCNN_LOW_PRIORITY=1; default normal
#      priority paired with chunked submissions in ncnn_backend.cpp avoids
#      Turnip GPU starvation behind 144 Hz VR rendering).
# Patch applied after it (ncnn-fence-timeout.patch):
#   3. Fence waits time out after MLXR_NCNN_FENCE_TIMEOUT_MS (2000 by default,
#      0 waits forever) and return an error, so a GPU hang cannot block the
#      depth thread for good; after one, the work's objects are leaked rather
#      than destroyed under the GPU and destroy_gpu_instance() skips the
#      device.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="${MLXR_NCNN_ROOT:-$HOME/Games/MoonlightXRNative/third-party-build/ncnn}"
# The commit the depth lane was verified against (20261020 plus the x86
# packed-weight fix); the glslang submodule pin comes with it
NCNN_COMMIT=c8a41dfa3b769ad42ddf3fd391acfb64ecdf4e1a
SRC="$ROOT/src/ncnn"
B="$ROOT/build"
JOBS="${JOBS:-3}"
mkdir -p "$ROOT/src"
if [ ! -d "$SRC/.git" ]; then
    rm -rf "$SRC"
    git clone https://github.com/Tencent/ncnn.git "$SRC"
fi
# Land on the pinned commit, and bring its glslang submodule with it
if ! git -C "$SRC" cat-file -e "$NCNN_COMMIT^{commit}" 2>/dev/null; then
    git -C "$SRC" fetch -q origin
fi
# The files the patches touch, back to the pinned state first
git -C "$SRC" checkout -q -- src/gpu.cpp src/command.cpp 2>/dev/null || true
git -C "$SRC" checkout -q "$NCNN_COMMIT"
git -C "$SRC" submodule update --init glslang
for patch in ncnn-low-priority.patch ncnn-fence-timeout.patch; do
    git -C "$SRC" apply "$SCRIPT_DIR/$patch"
done

mkdir -p "$B"
# Reconfigure when the build dir is missing or was configured without Vulkan
# (the dist is rebuilt every run, so a stale config would silently leave the
# Vulkan backend out and the probe would only catch it at link time)
if [ ! -f "$B/build.ninja" ] || ! grep -q "^NCNN_VULKAN:BOOL=ON" "$B/CMakeCache.txt"; then
    nice -n 10 cmake -G Ninja -S "$SRC" -B "$B" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        -DNCNN_VULKAN=ON -DNCNN_SIMPLEVK=ON -DNCNN_SIMPLEOMP=ON \
        -DNCNN_BUILD_SHARED_LIBS=OFF -DNCNN_BUILD_TESTS=OFF -DNCNN_BUILD_BENCHMARK=OFF \
        -DNCNN_BUILD_TOOLS=OFF -DNCNN_BUILD_EXAMPLES=OFF \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON
fi
# Everything, not just ncnn: glslang's install rules install seven targets
# when the build is static (MachineIndependent and GenericCodeGen are stubs
# whose sources go into libglslang.a, plus OSDependent, SPIRV, resource-
# limits and standalone), and cmake --install fails outright if any of them
# was never built. None is excluded from all, so a plain build covers them.
nice -n 10 ninja -C "$B" -j"$JOBS"

# Build the dist in a staging dir and swap it in on success: a failed probe
# must not leave the good dist empty.
D="$ROOT/dist"
D_NEW="$ROOT/dist.new"
rm -rf "$D_NEW" && mkdir -p "$D_NEW/lib" "$D_NEW/include"
# The headers and libncnn.a through ncnn's own install rules
nice -n 10 cmake --install "$B" --prefix "$D_NEW/stage" >/dev/null
mv "$D_NEW/stage/include/ncnn" "$D_NEW/include/ncnn"
cp "$D_NEW"/stage/lib*/libncnn.a "$D_NEW/lib/"
rm -rf "$D_NEW/stage"
# The glslang static libs beside it
cp "$B/glslang/glslang/libglslang.a" "$B/glslang/SPIRV/libSPIRV.a" "$D_NEW/lib/"

# A probe that touches every ncnn symbol the depth backend uses, linked the
# way the app links: it says the headers, the archives and their order work
rm -rf "$ROOT/probe" && mkdir -p "$ROOT/probe"
cat > "$ROOT/probe/probe.cpp" <<'CPP'
#include <ncnn/datareader.h>
#include <ncnn/gpu.h>
#include <ncnn/mat.h>
#include <ncnn/net.h>
#include <ncnn/pipelinecache.h>

int main() {
    ncnn::create_gpu_instance();
    int count = ncnn::get_gpu_count();
    int index = ncnn::get_default_gpu_index();
    ncnn::Net net;
    net.opt.num_threads = 2;
    net.opt.use_vulkan_compute = count > 0;
    net.opt.use_fp16_packed = 1;
    net.opt.use_fp16_storage = 1;
    net.opt.use_fp16_arithmetic = 1;
    ncnn::VulkanDevice* dev = count > 0 ? ncnn::get_gpu_device(index) : 0;
    ncnn::PipelineCache* cache = dev != 0 ? new ncnn::PipelineCache(dev) : 0;
    if (cache != 0) {
        cache->load_cache("/nonexistent");
        cache->save_cache("/nonexistent");
        delete cache;
    }
    const char param[] = "7767517\n0 0\n";
    const unsigned char* pmem = (const unsigned char*)param;
    ncnn::DataReaderFromMemory dr(pmem, sizeof param);
    net.load_param(dr);
    ncnn::Mat in(8, 8, 3);
    in.channel(0)[0] = 1.0f;
    ncnn::Extractor ex = net.create_extractor();
    ex.input("in0", in);
    ncnn::Mat out;
    ex.extract("out0", out);
    return out.total() >= 0 && in.total() > 0 ? 0 : 1;
}
CPP
if ! clang++ -O2 "$ROOT/probe/probe.cpp" -I"$D_NEW/include" -o "$ROOT/probe/probe" \
    "$D_NEW/lib/libncnn.a" "$D_NEW/lib/libglslang.a" "$D_NEW/lib/libSPIRV.a" \
    -static-libstdc++ -static-libgcc -lpthread -ldl -lm; then
    echo "probe link failed"
    exit 1
fi

cp "$SRC/LICENSE.txt" "$D_NEW/LICENSE.ncnn"
cp "$SRC/glslang/LICENSE.txt" "$D_NEW/LICENSE.glslang"
rm -rf "$D" && mv "$D_NEW" "$D"
{
    echo "ncnn $NCNN_COMMIT"
    echo "glslang $(git -C "$SRC/glslang" rev-parse HEAD)"
    echo "vulkan on, simplevk on, simpleomp on, static"
} | tee "$D/VERSION"
echo "ncnn dist ready: $(du -h "$D/lib/libncnn.a" | cut -f1) libncnn.a"