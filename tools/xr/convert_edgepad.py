#!/usr/bin/env python3
#
# Rebuilds assets/depth/edgepad_512x288.ncnn.param and .ncnn.bin: EdgePad, the
# depth model beside ZipDepth Full and Light, for ncnn (depth/ncnn_backend.h).
#
# EdgePad is Nightfall's fine-tune of ZipDepth's decoder (zipdepth_base.pth,
# the checkpoint with the learned upsampling head) for 16:9 video. The weights
# and the graph are MIT (Fabio Tosi, the Nightfall authors), published at
# https://github.com/tB0nE/nightfall/releases/tag/edgepad-models-2026-10-08
# with their own LICENSE; Nightfall's program is GPLv3 and nothing of it is
# used here. The ONNX file is taken as it is published: RGB in 0..1, NCHW, the
# ImageNet mean and std inside the graph, relative inverse depth out, larger
# is nearer.
#
# pnnx writes the ncnn pair, with the weights in fp16, as in
# convert_zipdepth.py. It has no rule for ONNX's DepthToSpace and leaves the
# layer in the .param under a name ncnn does not have, so that line is
# rewritten to ncnn's PixelShuffle. The two order the channels differently in
# general, but not with the one output channel here.
#
# The blob names are this export's own. After a new export check the
# milestones in depth/ncnn_backend.cpp (ctest -R depth_spec does).
#
# Setup: pip install numpy onnxruntime torch pnnx ncnn
#   ./venv/bin/python tools/xr/convert_edgepad.py

import os
import re
import shutil
import subprocess
import sys

from convert_common import BUILD_DIR, download, verify

RELEASE = "https://github.com/tB0nE/nightfall/releases/download/edgepad-models-2026-10-08/"
MODEL = ("zipdepth_wide_512x288.onnx", 24625797,
         "197d598f50ee3270b12831096dbab260c6bd5979bab13b87f01a28fad0268274")
LICENSE = ("LICENSE", 1206,
           "1d4389fc42eef7a0c0feec87235720c7e1c0a9efc70f68ccdcb2715d451c37c3")
WIDTH, HEIGHT = 512, 288
WORK = os.path.join(BUILD_DIR, "edgepad")
STEM = "edgepad_512x288.ncnn"
ASSET_DIR = "assets/depth"


def fetch(entry):
    name, size, digest = entry
    return download(RELEASE + name, os.path.join(WORK, name), size, digest)


def to_ncnn(onnx_file, param, weight):
    # pnnx.pnnx() reads sys.argv and ends the process, so it gets its own
    subprocess.run([sys.executable, "-c", "import pnnx; pnnx.pnnx()", onnx_file,
                    "inputshape=[1,3,%d,%d]" % (HEIGHT, WIDTH),
                    "ncnnparam=" + param, "ncnnbin=" + weight], check=True)
    with open(param) as f:
        text = f.read()
    text, n = re.subn(r"^DepthToSpace +\S+ +(1 1 \S+ \S+)$",
                      r"PixelShuffle             pixelshuffle_0          \1 0=2", text,
                      flags=re.MULTILINE)
    if n != 1:
        raise SystemExit("expected one DepthToSpace layer in %s, found %d" % (param, n))
    with open(param, "w") as f:
        f.write(text)


def onnx_model(path):
    """The published graph as verify() calls its reference: tensor in, tensor out."""
    import onnxruntime
    import torch

    session = onnxruntime.InferenceSession(path, providers=["CPUExecutionProvider"])
    name = session.get_inputs()[0].name
    return lambda x: torch.from_numpy(session.run(None, {name: x.numpy()})[0])


def main():
    os.makedirs(WORK, exist_ok=True)
    onnx_file = fetch(MODEL)
    licence = fetch(LICENSE)
    param = os.path.join(WORK, STEM + ".param")
    weight = os.path.join(WORK, STEM + ".bin")
    to_ncnn(onnx_file, param, weight)
    verify(onnx_model(onnx_file), param, weight, WIDTH, HEIGHT)
    for src, dst in ((param, os.path.join(ASSET_DIR, STEM + ".param")),
                     (weight, os.path.join(ASSET_DIR, STEM + ".bin")),
                     (licence, os.path.join(ASSET_DIR, "edgepad_LICENSE.txt")),
                     (licence, "assets/licenses/edgepad_LICENSE.txt")):
        shutil.copyfile(src, dst)
        print("shipped " + dst)


if __name__ == "__main__":
    main()
