# Depth runtime evaluation: ncnn, MNN and LiteRT

What to run the ZipDepth (and MiDaS) depth model on, after the LiteRT GPU
delegate failed on the Frame ([HANDOFF-DEPTH-GPU-RUNTIME.md](../HANDOFF-DEPTH-GPU-RUNTIME.md)).
The LiteRT CPU path (XNNPACK) keeps working; this document is about getting the
model onto a GPU without the heat cost of the CPU path (issue
[#6](https://github.com/simplysanatori/moonlight-xr-steam-frame/issues/6)).

**Outcome (2026-12-04):** ncnn was built and adopted. The depth backend is
`depth/ncnn_backend.cpp` on ncnn's Vulkan backend (fp16 where the driver has
it, ncnn's CPU path as fallback), ncnn is built outside the repo by
`depth/tools/build-ncnn.sh`, and the model was converted with pnnx from
ZipDepth's edge checkpoint and checked against PyTorch while it converts
(`tools/xr/convert_zipdepth.py`). MiDaS is gone; ZipDepth is the one depth
model. The Frame run in the verification plan below is still pending.

Evidence for every claim below is in the cloned trees at the repository root
(`ncnn/`, `MNN/`, `ZipDepth/`) and in the LiteRT 2.21.0 source under
`~/Games/MoonlightXRNative/third-party-build/litert/src/tensorflow-2.21.0/`
on the Frame. Clones checked 2026-12-03: ncnn `c8a41dfa`, MNN `6b44e230d`
(`3.6.2-100-g6b44e230d`), both same-day fresh.

## 1. The model and every op it needs

Ground truth is the shipped asset `assets/depth/zipdepth_512x288_fp16.tflite`
(15 opcodes, 1 subgraph, 221 tensors, 110 operators, NCHW input
`1x3x288x512`, output `1x288x512` relative inverse depth). Dumped with a
flatbuffers op reader against LiteRT's own generated schema
(`/tmp/mlxr-gpu-repro/opdump.cc` on the Frame, output in `opdump.txt` there).

| Op (TFLite builtin) | Count | Where it is in ZipDepth |
| --- | --- | --- |
| CONV_2D | 37 | Encoder blocks (24/48/96/192/384 ch, stride-2 stages), SE-attention 1x1 convs, decoder convs, head `where_conv` (1x1 and 1x1) |
| MUL | 17 | Input normalisation `(x-mean)*invstd`, SE channel scaling, the head blend `alpha*depth_nn` and `(1-alpha)*depth_bi` |
| ADD | 16 | Residual adds, decoder skip adds, bias adds |
| RESIZE_BILINEAR | 6 | Decoder x2 upsampling stages, head: alpha and depth bilinear |
| SUB | 7 | Normalisation `x-mean`, `1-alpha` |
| DEPTHWISE_CONV_2D | 4 | Encoder efficient blocks (48 and 96 ch), head `where_conv` 5x5 depthwise |
| CONCATENATION | 3 | Encoder-to-decoder skip concatenations, ASPP branch concat |
| PAD | 5 | Explicit padding the exporter kept (one standalone pad feeding the head blend) |
| MAX_POOL_2D | 3 | ASPP image-pooling branch (3x3 SAME) and encoder pooling |
| LOGISTIC | 3 | Head sigmoid gate `alpha` |
| MEAN | 4 | SE global average pooling (spatial mean) |
| RESIZE_NEAREST_NEIGHBOR | 2 | Head `depth_nn` |
| AVERAGE_POOL_2D | 1 | Encoder |
| RESHAPE | 1 | Head output reshape |
| TRANSPOSE | 1 | NCHW to NHWC after normalisation |

Architecture, from `ZipDepth/zipdepth/model/architecture.py`: encoder
(MobileNet-style with SE blocks) to 384 ch, an ASPP-like dilated head, an
FPN/UNet-style decoder with bilinear skips, then `FastConvexUpsample`
(architecture.py:366). The shipped asset is the **NPU head**
(`use_unfold=False`): `where_conv` (1x1 conv+BN+ReLU, 5x5 depthwise+BN+ReLU,
1x1 conv) produces alpha at half resolution, alpha is upsampled bilinearly and
gated through a sigmoid, then blended with the nearest and bilinear upsamples
of the coarse depth. The **GPU head** (`use_unfold=True`, architecture.py:378)
uses `mask_pred` convs, a 9-way softmax, `F.unfold` 3x3, a weighted sum and
`pixel_shuffle` — it is *not* in the current asset, and neither ncnn nor MNN
has an `unfold` op, so the NPU head is the conversion target for both.
`ZipDepth/scripts/export.py --npu --format onnx` exports the NPU head to ONNX.

One discrepancy to settle when re-exporting: the PyTorch head ends with
`F.relu(out)` but the shipped tflite contains **no ReLU op** (the blend result
goes straight to the output reshape). Whichever runtime is adopted, compare
its output against the shipped tflite/XNNPACK reference and keep the behaviour
that matches it.

## 2. The criteria

The three asked for, then the rest this evaluation found worth grading
(marked +):

1. **GPU op coverage for this model** — more of the 15 op types on the GPU is
   better. The heavy ops are the 41 convs and the 8 resizes; a runtime that
   leaves concat/pad/transpose on the CPU loses little.
2. **Backend fit** — Vulkan > OpenCL >>> OpenGL >>>>>>> CPU. On the Frame,
   Vulkan means Turnip (the same stack the renderer uses, proven), OpenCL
   means the bundled rusticl (the stack the LiteRT GPU path died on), OpenGL
   means zink with an 80-SSBO limit.
3. **Model format and conversion ease** — an easy, reproducible path from the
   ZipDepth PyTorch checkpoint to the runtime's model file.
4. + **Failure isolation / CPU fallback** — LiteRT's all-or-nothing delegate
   (any delegate failure rolls the whole subgraph back and kills the
   interpreter) is what turned a partial failure into "the picture stays
   flat". A runtime that runs unsupported ops on the CPU per-op cannot do
   that.
5. + **Device and queue sharing with the renderer** — running depth inference
   on the app's own VkInstance/queue avoids a second driver context and extra
   synchronisation objects. Not strictly needed: the current C API
   (`depth/litert_backend.h`) hands depth back as host floats anyway.
6. + **Zero-copy I/O potential** — for later, if the depth map ever stays on
   the GPU for the warp pass.
7. + **fp16** — the current asset is fp16 weights; the A720/X4 and Adreno all
   have fp16 paths.
8. + **Footprint and build effort** — the project keeps the port lightweight;
   this decides how much a backend adds to the build and the install.
9. + **Licence and maintenance** — both must be permissive and alive.

## 3. ncnn

BSD 3-Clause (`ncnn/LICENSE.txt`), commit `c8a41dfa` (2026-12-03).

**Backends: Vulkan and CPU only.** The OpenCL backend is gone entirely — no
`ncnn/src/layer/opencl/`, no OpenCL strings anywhere in the CMake files. So
ncnn answers criterion 2 with Vulkan (Turnip on the Frame) or CPU; there is no
OpenCL or GL path to fall into.

**GPU op coverage: 15/15 for this model.** 69 Vulkan layer implementations
(139 files with headers) in `ncnn/src/layer/vulkan/`, including every op type
the model needs:

| Model op | ncnn layer | Vulkan implementation |
| --- | --- | --- |
| CONV_2D | Convolution | `convolution_vulkan.cpp` |
| DEPTHWISE_CONV_2D | ConvolutionDepthWise | `convolutiondepthwise_vulkan.cpp` |
| ADD / MUL / SUB | BinaryOp | `binaryop_vulkan.cpp` |
| LOGISTIC | Sigmoid | `sigmoid_vulkan.cpp` (note: `unaryop.h` has no sigmoid; it is its own layer) |
| MEAN | Reduction | `reduction_vulkan.cpp:129` (`ReductionOp_MEAN`) |
| MAX/AVERAGE_POOL_2D | Pooling | `pooling_vulkan.cpp` (SAME padding via an internal `ncnn::Layer* padding`, pooling_vulkan.h) |
| RESIZE_BILINEAR / NEAREST | Interp | `interp_vulkan.cpp:288,385` (nearest and bilinear) |
| CONCATENATION | Concat | `concat_vulkan.cpp` |
| PAD | Padding | `padding_vulkan.cpp` |
| TRANSPOSE | Permute | `permute_vulkan.cpp` |
| RESHAPE | Reshape | stride change, no GPU work needed |

fp16: `ncnn/src/option.h:104-106` has `use_fp16_packed`, `use_fp16_storage`,
`use_fp16_arithmetic`, and 27 Vulkan layer files reference fp16. ncnn's Vulkan
backend is the default GPU backend on Android, so it is battle-tested on
Adreno/Turnip exactly like the Frame.

**Conversion: two routes, both covering the model.**

- `ncnn/tools/onnx/onnx2ncnn.cpp` handles every op in the list: Conv
  (:3207, :3670, with ConvolutionDepthWise mapping at :3682), ConvTranspose
  (:3215), Pad (:3312, :3871), AveragePool/MaxPool (:3630, :4095), ReduceMean
  (:3891, :5537, to a Reduction layer), Resize, Concat, Transpose (weight
  transposition patterns at :461 and elsewhere), Add/Mul/Sub/Div (:2851,
  :2893, to BinaryOp), Sigmoid, PixelShuffle (in the converter's op list —
  would cover the unfold head's `pixel_shuffle` if that head is ever wanted).
- `ncnn/tools/pnnx` converts PyTorch straight to ncnn, bypassing ONNX export
  quirks. Useful insurance if an ONNX export ever mangles a head.

**Integration: its own VkInstance.** `ncnn/src/gpu.cpp` dlopens libvulkan and
creates its own instance (`vkCreateInstance` at gpu.cpp:3315); the public API
only exposes a getter (`get_gpu_instance()`, gpu.h:25) — there is no way to
hand ncnn the app's instance. It does declare
`support_VK_KHR_external_memory_capabilities` (gpu.h:130), so shared memory is
possible in principle, but that is plumbing work. Two VkInstances on one GPU
is legitimate and cheap; the depth map crosses to host floats anyway under the
current API, so this costs little. Criterion 5: no. Criterion 6: only with
external-memory work.

**Footprint: small.** Plain C++, no protobuf, no flatbuffers at runtime
(`ncnn2mem` packs models), a handful of source files plus 139 Vulkan layers.
Vulkan shaders are pre-compiled at build time with glslangValidator — the
repository already carries the toolchain machinery for that (it builds Mesa
and SPIRV-LLVM the same way).

## 4. MNN

Apache 2.0 (`MNN/LICENSE.txt`), commit `6b44e230d` (2026-12-03).

**Backends: Vulkan, OpenCL, CPU and more** (`MNN/source/backend/{vulkan,
opencl,cpu,metal,cuda,...}`). Criterion 2 is answered by Vulkan; its OpenCL
backend exists and is full-featured (Conv, ConvWinograd, DepthwiseConv, Pool,
Reduction, Interp, Binary, ... in `source/backend/opencl/execution/`), but on
the Frame OpenCL means the bundled rusticl — the same stack whose
`clCreateImage` failure killed the LiteRT GPU path. Treat MNN's OpenCL as a
last-resort secondary, not a win.

**GPU op coverage: ~12/15 for this model.** The Vulkan backend's registered
op creators (`addCreator` calls, 71 total) include Convolution,
**ConvolutionDepthwise** (`VulkanConvolution.hpp:52`), BinaryOp, **Sigmoid**
(`VulkanUnary.cpp:61`, registered at :193), Reduction, Pooling, Interp,
Softmax, Raster and friends. That covers every heavy op: 41 convs, 40
binary ops, 3 sigmoids, 4 reductions, 4 poolings, 8 resizes. Not registered
for Vulkan: **Concat, Pad, Transpose** — those run on the CPU backend. In
this model that is 3 concats, one standalone pad (node 88, feeding the head
blend) and one transpose: about 5-7 of 110 ops, all cheap. MNN's converter
also folds Pad into following Conv pads (`OnnxPad.cpp`,
`OnnxConvolutionMerge.cpp`), so the count can shrink further.

fp16: `VulkanRuntime.cpp:186` reports `STATUS_SUPPORT_FP16`, the backend
carries `BackendConfig::PrecisionMode mPrecision` (`VulkanRuntime.hpp:72`,
default Normal, Low enables fp16) and there are fp16 kernels
(`Conv1x1CoopAFP16`).

**Conversion: ONNX in two stages.** The ONNX frontend
(`MNN/tools/converter/source/onnx/`) registers converters for Add, Mul, Sub,
Concat, Constant, Reshape, Resize, ReduceMean, Sigmoid, Transpose, Tile,
Expand and dozens more (`REGISTER_CONVERTER` across the `*_Onnx.cpp` files).
Ops without a frontend converter — Conv, Pooling, Pad, BatchNorm — go through
`DefaultonnxOpConverter` (`onnxOpConverter.cpp:107`) as `OpType_Extra` with
`engine="ONNX"`, and the optimizer passes in
`source/optimizer/onnxextra/` (`OnnxExtraManager`, `OnnxPooling`, `OnnxPad`,
`OnnxBatchNormMerge`, `OnnxConvolutionMerge`, `OnnxSoftmax`, `OnnxMean`, ...)
rewrite them into real MNN ops. It works, but it is a two-stage pipeline with
less obvious failure points than a single converter. Tools:
`MNNRevert2Buffer.cpp`, `MNNDump2Json.cpp`, `tools/script`. Runtime config:
`MNN_FORWARD_VULKAN` plus GPU mode bits (`MNNForwardType.h:69-84`, tuning and
`MNN_GPU_RECORD_BATCH`).

**Integration: the best of the three.** `MNN/include/MNN/MNNSharedContext.h`
(public header, under `MNN_VULKAN`) defines:

```c
struct MNNVulkanContext {
    VkInstance pInstance;
    VkPhysicalDevice pPhysicalDevice;
    VkDevice pDevice;
    VkQueue pQueue;
    uint32_t iQueueFamilyIndex;
};
struct MNNVulkanTensorContent {
    VkBuffer buffer; VkDeviceSize size; VkDeviceSize offset; halide_type_t realType; ...
};
```

MNN's Vulkan runtime wraps a caller-supplied instance
(`VulkanRuntime.cpp:46`, non-owning `VulkanInstance(VkInstance)` at
`VulkanInstance.hpp:20`, `VulkanDevice(shared_ptr<VulkanInstance>,
VkPhysicalDevice, VkDevice, ...)` at `VulkanDevice.hpp:21-22`). So depth
inference can run on the app's exact device and queue, and `MNNVulkanTensorContent`
is built for zero-copy tensor I/O. Criterion 5: yes, publicly. Criterion 6:
yes. (Neither is required by the current host-float API, but both are real
doors that ncnn does not have.)

**Failure isolation: per-op CPU fallback is core design.** MNN's session
splits the graph per op across backends; an op without a Vulkan execution
simply runs on the CPU. There is no all-or-nothing delegate rollback like
LiteRT's. Criterion 4: yes, by construction.

**Footprint: medium.** More code than ncnn (many backends), trimmable to
vulkan+cpu at build time; runtime model files are flatbuffers.

## 5. LiteRT, for comparison

Apache 2.0, 2.21.0, already vendored (`depth/tools/build-litert.sh`), and the
CPU path (XNNPACK) is what ships today and works.

**No Vulkan backend at all**: `tensorflow/lite/delegates/gpu/` has `cl/`,
`gl/` and `metal/` only. On the Frame its OpenCL path means rusticl and its
fallback means zink — both already ruled out by the failure chain in
[HANDOFF-DEPTH-GPU-RUNTIME.md](../HANDOFF-DEPTH-GPU-RUNTIME.md): `MEAN`
(with axes) and `TRANSPOSE` are unsupported (25 of 110 ops to CPU even when
it works), `clCreateImage` returns `CL_INVALID_IMAGE_DESCRIPTOR` on rusticl,
the GL fallback exceeds the 80-SSBO binding limit, and the delegate rollback
at `subgraph.cc:2491` kills the interpreter — no CPU fallback, the picture
stays flat.

**Conversion works** (litert-torch produced the current asset) and XNNPACK is
an excellent CPU fallback. But criterion 1 fails outright on this device,
criterion 2 fails (no Vulkan), and criterion 4 fails (all-or-nothing). LiteRT
stays as the CPU backend, not a GPU candidate.

## 6. Scorecard

| Criterion | ncnn | MNN | LiteRT (today) |
| --- | --- | --- | --- |
| 1. GPU op coverage, this model | **15/15** | ~12/15 (concat/pad/transpose on CPU, pad foldable) | broken; 25/110 on CPU even when it runs |
| 2. Backend fit (Vulkan first) | **Vulkan only** (Turnip-proven) | Vulkan + OpenCL(rusticl risk) + CPU | OpenCL(rusticl)/GL, no Vulkan |
| 3. Conversion from ZipDepth | ONNX (onnx2ncnn) **or PNNX from PyTorch** | ONNX, two-stage (frontend + Extra passes) | litert-torch (asset exists) |
| 4. Failure isolation / CPU fallback | full GPU coverage makes it moot | **per-op, by design** | none — fatal rollback |
| 5. Share app VkInstance/queue | no (own instance) | **yes, public API** | n/a |
| 6. Zero-copy I/O potential | only via external memory | **yes (VkBuffer tensors)** | n/a |
| 7. fp16 | **yes** (storage/packed/arithmetic) | yes (Precision Low) | yes (current asset) |
| 8. Footprint / build effort | **small, no proto deps** | medium, trimmable | already vendored |
| 9. Licence / maintenance | BSD-3, active (2026-12-03) | Apache-2, active (2026-12-03) | Apache-2 |

## 7. Recommendation

**ncnn (Vulkan) first, MNN (Vulkan) as the alternative.**

- The criterion that matters most here — ops on the GPU — is where ncnn is
  clean: every op type this model has a Vulkan implementation, so the whole
  graph runs on Turnip with no CPU stragglers and no fallback question.
- ncnn is the lighter port (criterion 8), which matches how this project is
  kept, and PNNX gives a second conversion route straight from PyTorch.
- MNN's advantages (shared device/queue, zero-copy tensors, per-op CPU
  fallback) are real but none is required by the current API — depth crosses
  to host floats today, at 20 Hz, ~2 MB/s of traffic. If a later zero-copy
  warp or a shared-queue latency win justifies the heavier integration, MNN
  is the one to revisit, and its public `MNNVulkanContext` makes that a
  known door rather than a research project.
- Whichever is adopted, **keep the LiteRT/XNNPACK CPU backend as the
  fallback** behind the same C API: load the GPU runtime first, fall back to
  CPU on any load failure. That fixes LiteRT's all-or-nothing flaw by design
  instead of hoping a delegate works.

### What changes in the repository

- A new `depth/ncnn_backend.cpp` (or `mnn_backend.cpp`) implementing the
  existing C API in `depth/litert_backend.h`
  (`mlxr_depth_model_load/free/run/input/output`, `mlxr_depth_model_gpu`, ...)
  — `depth_engine.c` and everything above it untouched. The header stays C;
  the new backend is C++ behind `extern "C"`.
- Model assets: convert with `ZipDepth/scripts/export.py --npu --format onnx`
  then `onnx2ncnn` (or PNNX), pack with `ncnn2mem`/MNN's tooling, install
  under `assets/depth/` next to the tflite files.
- CMake: vendor ncnn (or MNN vulkan+cpu), link into the app; the rusticl
  bundle stays for now (the renderer does not need it, but nothing else
  breaks if it stays).
- `docs/dev/reports/depth.md` updated with the new backend and measurements.

### Verification plan

1. Export the NPU head to ONNX from the PyTorch checkpoint; convert with both
   ncnn and MNN; run each on the Frame.
2. Compare depth maps against the shipped tflite/XNNPACK reference on two or
   three frames (MAE and cosine) — this also settles the missing-ReLU
   question from section 1.
3. Measure depth rate (target: the current 20/s or better) and thermals —
   the point of the whole exercise is issue #6.
4. In-headset A/B: 3D mode quality, frame pacing, and the stats window.

## 8. Where the evidence lives

- Op dump: `/tmp/mlxr-gpu-repro/opdump.cc` and `opdump.txt` on the Frame
  (flatbuffers reader against
  `src/tensorflow-2.21.0/tensorflow/compiler/mlir/lite/schema/schema_generated.h`).
- LiteRT failure chain and repro:
  [HANDOFF-DEPTH-GPU-RUNTIME.md](../HANDOFF-DEPTH-GPU-RUNTIME.md), repro in
  `/tmp/mlxr-gpu-repro/` on the Frame.
- Earlier LiteRT GPU attempts: [HANDOFF-DEPTH-GPU.md](../HANDOFF-DEPTH-GPU.md),
  [HANDOFF-RTLITE-GL.md](../HANDOFF-RTLITE-GL.md),
  [HANDOFF-GPU-BUILD-FIX.md](../HANDOFF-GPU-BUILD-FIX.md).