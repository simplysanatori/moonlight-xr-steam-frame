#!/usr/bin/env python3
#
# Shared by the depth model conversion scripts: the download checks and the
# run of the written ncnn model against a torch reference.

import hashlib
import os

import numpy as np

# Downloads, clones and intermediate files. Covered by the build/ line in
# .gitignore; only the model files under assets/depth are kept.
BUILD_DIR = "tools/build"


def pattern(rng, width, height=None):
    """One plausible image: soft waves, hard blobs and a little noise."""
    height = height or width
    yy = np.mgrid[0:height, 0:width][0] / (height - 1.0)
    xx = np.mgrid[0:height, 0:width][1] / (width - 1.0)
    img = np.zeros((height, width, 3), np.float32)
    for c in range(3):
        img[..., c] = 0.3 + 0.4 * np.sin(
            6.28 * (rng.uniform(0.5, 3) * xx + rng.uniform(0, 1))
        ) * np.cos(6.28 * (rng.uniform(0, 1) * yy + rng.uniform(0, 1)))
    for _ in range(6):
        cx, cy, r = rng.uniform(0.2, 0.8, 3)
        r *= 0.25
        img[((xx - cx) ** 2 + (yy - cy) ** 2) < r * r] = rng.uniform(0, 1, 3)
    img += rng.normal(0, 0.03, img.shape).astype(np.float32)
    return np.clip(img, 0, 1)


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def download(url, path, size, digest):
    """
    Fetches url to path unless a good copy is already there: the expected
    length and SHA-256, checked on a copy already there as well as on a
    fresh download, so neither a replaced upload nor a file swapped in
    tools/build reaches the conversion.
    """
    import urllib.request

    if os.path.isfile(path):
        if os.path.getsize(path) == size and sha256(path) == digest:
            return path
        print("%s is not the file expected, fetching it again" % path)
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    print("downloading " + url)
    part = path + ".part"
    urllib.request.urlretrieve(url, part)
    got = os.path.getsize(part)
    if got != size:
        os.remove(part)
        raise SystemExit("%s came down as %d bytes, expected %d" % (url, got, size))
    got = sha256(part)
    if got != digest:
        os.remove(part)
        raise SystemExit("%s came down with SHA-256 %s, expected %s" % (url, got, digest))
    os.replace(part, path)
    return path


def verify(model, param, weight, width, height=None):
    """
    Loads the ncnn pair the way the app does and runs one synthetic image
    through it and through the torch model it was exported from.

    The input is 1 x 3 x height x width float32 in 0..1 (ncnn's Mat is
    planar NCHW, the same order the model was exported in) and the output
    one value per pixel. The two runs have to agree closely: they are the
    same arithmetic by different code paths, so anything past fp32 noise
    means the conversion lost something.
    """
    import ncnn
    import torch

    height = height or width
    image = pattern(np.random.default_rng(1), width, height)
    x = np.ascontiguousarray(image.transpose(2, 0, 1))[np.newaxis].astype(np.float32)
    with torch.no_grad():
        ref = model(torch.from_numpy(x)).numpy().reshape(-1)
    if not np.isfinite(ref).all():
        raise SystemExit("the torch reference is not finite")

    net = ncnn.Net()
    net.load_param(param)
    net.load_model(weight)
    ex = net.create_extractor()
    # ncnn.Mat from a buffer is a view on the array, which has to stay alive
    mat = ncnn.Mat(x[0])
    ex.input("in0", mat)
    ret, out = ex.extract("out0")
    got = np.asarray(out.numpy()).astype(np.float32).reshape(-1)
    if (out.w, out.h, out.c) != (width, height, 1) or got.shape != ref.shape:
        raise SystemExit("the ncnn output is %dx%dx%d, expected %dx%dx1"
                         % (out.w, out.h, out.c, width, height))
    if not np.isfinite(got).all():
        raise SystemExit("the ncnn output is not finite")
    lo, hi = float(got.min()), float(got.max())
    if hi - lo < 1e-3:
        raise SystemExit("the ncnn output range is flat: %f to %f" % (lo, hi))
    diff = np.abs(got - ref)
    print("calibration run: %f to %f, mean %f" % (lo, hi, float(got.mean())))
    print("vs the torch model: mean |d| %.5f, max |d| %.5f"
          % (float(diff.mean()), float(diff.max())))
    if float(diff.max()) > 5e-3:
        raise SystemExit("the ncnn model and the torch model disagree")