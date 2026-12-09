#!/usr/bin/env python3
#
# Rebuilds assets/depth/zipdepth_512x288.ncnn.param and .ncnn.bin, the depth
# model the app runs on ncnn (the Vulkan backend on the Frame's Adreno, the
# CPU path as the fallback): ZipDepth Full. With --width 352 --height 192 it
# writes zipdepth_352x192.ncnn.param, ZipDepth Light (below).
#
# Source model is ZipDepth, MIT License, Copyright (c) 2026 Fabio Tosi,
# https://github.com/fabiotosi92/ZipDepth, fetched as a shallow clone at
# REPO_COMMIT. Its README says the weights were distilled from Depth Anything
# V2 Large pseudo labels.
#
# 512x288 is 16:9, so a 16:9 frame reaches the model unsquashed, and it has
# the pixels of 384 square, the size the ZipDepth repo and paper run at. Both
# sides are multiples of 32. Nothing in the graph is tied to a square.
#
# The model normalizes its own input (ImageNet mean and std inside
# ZipDepth.forward), so the graph takes plain RGB in 0..1, and its output is
# relative inverse depth, larger is nearer.
#
# The checkpoint is zipdepth_base_npu.pth, the repository's own edge export:
# the README says it "replaces the unfold operation with an NPU-friendly
# equivalent" of the base checkpoint's convex upsampling head and is the one
# to use "for ONNX export targeting mobile or edge devices". It is numerically
# the model the app shipped before this conversion: against the fp16 TFLite
# it replaces, on the calibration image, mean |d| 0.00004 and max |d| 0.00063
# over an output range of 0 to 0.118, which is fp16 rounding, on both the CPU
# and the Vulkan fp16 paths.
#
# Conversion is the repository's own ONNX export path (the patches scripts/
# export.py applies, then torch.onnx.export) with the legacy exporter, since
# pnnx reads the classic graph, and then pnnx, which writes the ncnn pair.
# pnnx writes the conv/FC weights in fp16 in .ncnn.bin by default (fp32 bias/BN);
# the app asks ncnn for fp16 storage and arithmetic on the GPU where supported.
#
# ZipDepth Light is the same model at 352x192: the same weights (pnnx writes
# a .ncnn.bin byte for byte the same as 512x288's, so the app loads Full's),
# only the pooling and resize sizes in the .ncnn.param differ. 352x192 is
# 67584 pixels, about the 65536 of the 256 square 1.4.0's Light ran at, so
# about 46% of Full's work, and at 1.83:1 it is the 16:9-ish shape nearest
# that count with both sides multiples of 32 (320x192 is 1.67:1 and 6% fewer
# pixels; 256 square squashes a 16:9 frame by 44%). Its blob names are
# Full's, so the GPU slices (ncnn_backend.cpp, MLXR_DEPTH_CHUNK) fall at the
# same places.
#
# Any other export is written to tools/build rather than the assets.
#
# Setup: pip install torch numpy pnnx, and the ncnn python module for the
# verification (build ncnn with -DNCNN_PYTHON=ON and put its ncnn package on
# the path).
#   ./venv/bin/python tools/xr/convert_zipdepth.py [--width W --height H]
#   ./venv/bin/python tools/xr/convert_zipdepth.py [size]

import argparse
import filecmp
import os
import shutil
import subprocess
import sys
import types

import torch
import torch.nn.functional as F

from convert_common import BUILD_DIR, verify

ARGS = argparse.ArgumentParser()
ARGS.add_argument("size", nargs="?", type=int)
ARGS.add_argument("--width", type=int)
ARGS.add_argument("--height", type=int)
ARGS = ARGS.parse_args()
if (ARGS.width is None) != (ARGS.height is None):
    raise SystemExit("give both --width and --height")
if ARGS.size is not None and ARGS.width is not None:
    raise SystemExit("give a square size or --width and --height, not both")
SQUARE = ARGS.size is not None
WIDTH = ARGS.size or ARGS.width or 512
HEIGHT = ARGS.size or ARGS.height or 288
if WIDTH % 32 != 0 or HEIGHT % 32 != 0:
    raise SystemExit("the size has to be a multiple of 32")
# "256" for a square, "512x288" for a rectangle, as the asset names have it
SHAPE = "%d" % WIDTH if SQUARE else "%dx%d" % (WIDTH, HEIGHT)
# The exports the app loads, so the ones written to the assets: Full with its
# weights, Light (352x192) only its .ncnn.param, as it loads Full's weights
FULL = "512x288"
SHIPPED = (FULL, "352x192")
REPO_URL = "https://github.com/fabiotosi92/ZipDepth"
# The commit the shipped assets were exported from
REPO_COMMIT = "91f3fd21e131641f51e8d35736d1958350180e3a"
REPO_DIR = os.path.join(BUILD_DIR, "ZipDepth")
ASSET_DIR = "assets/depth"

# The repository's edge checkpoint, with the plain upsampling head
CHECKPOINT = os.path.join(REPO_DIR, "checkpoints", "zipdepth_base_npu.pth")
# pnnx writes the pair to tools/build; the shipped files are copied from there
ASSET = os.path.join(BUILD_DIR, "zipdepth_%s.ncnn" % SHAPE)
FULL_BIN = os.path.join(ASSET_DIR, "zipdepth_%s.ncnn.bin" % FULL)


def fetch():
    os.makedirs(BUILD_DIR, exist_ok=True)
    if not os.path.isdir(REPO_DIR):
        subprocess.run(["git", "init", "-q", REPO_DIR], check=True)
        subprocess.run(["git", "-C", REPO_DIR, "fetch", "--depth", "1", REPO_URL,
                        REPO_COMMIT], check=True)
        subprocess.run(["git", "-C", REPO_DIR, "checkout", "-q", "FETCH_HEAD"],
                       check=True)
    head = subprocess.run(["git", "-C", REPO_DIR, "rev-parse", "HEAD"], check=True,
                          capture_output=True, text=True).stdout.strip()
    if head != REPO_COMMIT:
        raise SystemExit("%s is at %s, not %s" % (REPO_DIR, head, REPO_COMMIT))
    if not os.path.isfile(CHECKPOINT):
        raise SystemExit(CHECKPOINT + " is missing from the clone")


def repo_export():
    """The repository's scripts/export.py, for load_model."""
    sys_path = os.path.join(REPO_DIR, "scripts")
    if sys_path not in sys.path:
        sys.path.insert(0, sys_path)
    import export
    return export


def export_patches(model):
    """
    The patches the repository's scripts/export.py applies before exporting
    to ONNX: the strip and global pools as reductions the exporter keeps
    static, and the cross-scale fusion's interpolate at a fixed size.
    Copied from export_onnx there; the export runs on the legacy exporter
    (dynamo=False below), which is the one pnnx reads.
    """
    h, w = HEIGHT // 16, WIDTH // 16
    for m in model.modules():
        if type(m).__name__ == "GlobalContextBlock":
            def context(self_m, x, _h=h, _w=w):
                return x + self_m.transform(F.avg_pool2d(x, kernel_size=(_h, _w)))
            m.forward = types.MethodType(context, m)
        elif type(m).__name__ == "StripPoolingAttention":
            def strip(self_m, x):
                _, _, h2, w2 = x.shape
                gate = self_m.gate_conv(F.adaptive_avg_pool2d(x, (h2, 1))
                                        + F.adaptive_avg_pool2d(x, (1, w2)))
                return x * gate
            m.forward = types.MethodType(strip, m)
    cross = model.encoder.cross_scale

    def cross_scale(self_cs, x_high, x_low, _s=(h, w)):
        lo = F.interpolate(self_cs.low_to_high(x_low), size=_s, mode="nearest")
        hi = F.avg_pool2d(self_cs.high_to_low(x_high), 2, 2)
        return x_high + lo * 0.3, x_low + hi * 0.3

    cross.forward = types.MethodType(cross_scale, cross)


def load(export):
    return export.load_model(CHECKPOINT, "base", "balanced", "cpu",
                             upsample_unfold=False)


def to_ncnn(onnx_file, param, weight):
    """pnnx over the ONNX graph, writing the ncnn pair."""
    import pnnx

    argv = ["pnnx", onnx_file, "inputshape=[1,3,%d,%d]" % (HEIGHT, WIDTH),
            "ncnnparam=" + param, "ncnnbin=" + weight]
    old = sys.argv
    try:
        sys.argv = argv
        # pnnx.pnnx() ends with SystemExit(pnnx's exit code), even on success
        pnnx.pnnx()
    except SystemExit as e:
        if e.code not in (0, None):
            raise SystemExit("pnnx failed with %s" % e.code)
    finally:
        sys.argv = old


def ship():
    """The written pair into the assets, for the shipped sizes."""
    if SHAPE not in SHIPPED:
        return
    param = os.path.join(ASSET_DIR, "zipdepth_%s.ncnn.param" % SHAPE)
    shutil.copyfile(ASSET + ".param", param)
    print("shipped " + param)
    if SHAPE == FULL:
        shutil.copyfile(ASSET + ".bin", FULL_BIN)
        print("shipped " + FULL_BIN)
    elif not filecmp.cmp(ASSET + ".bin", FULL_BIN, shallow=False):
        # Light loads Full's weights: they have to be the same bytes
        raise SystemExit("the %s weights differ from %s: export %s first"
                         % (SHAPE, FULL_BIN, FULL))


def main():
    fetch()
    export = repo_export()
    model = load(export)
    export_patches(model)
    model = model.eval()
    sample = torch.zeros(1, 3, HEIGHT, WIDTH)
    with torch.no_grad():
        print("torch output", tuple(model(sample).shape))

    # the intermediate ONNX graph, never in the assets
    raw = os.path.join(BUILD_DIR, "zipdepth_%s_raw.onnx" % SHAPE)
    with torch.no_grad():
        torch.onnx.export(model, sample, raw,
                          input_names=["image"], output_names=["depth"],
                          opset_version=17, do_constant_folding=True,
                          dynamo=False)
    print("raw onnx %s (%d bytes)" % (raw, os.path.getsize(raw)))

    to_ncnn(raw, ASSET + ".param", ASSET + ".bin")
    for suffix in (".param", ".bin"):
        path = ASSET + suffix
        if not os.path.isfile(path) or os.path.getsize(path) == 0:
            raise SystemExit("pnnx did not write " + path)
        print("wrote %s (%d bytes)" % (path, os.path.getsize(path)))
    verify(model, ASSET + ".param", ASSET + ".bin", WIDTH, HEIGHT)
    ship()


if __name__ == "__main__":
    main()