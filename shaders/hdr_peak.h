// Moonlight XR Native (lane hdr10): each HDR scene's peak, measured from its pictures, for the tone mapping
// (video.glsl's 10-bit variant): FramePlayerX's way (src/peak.rs and src/hdr.rs PeakDetector,
// https://github.com/remotesojourner/frameplayerx, Copyright 2026 remotesojourner, Apache-2.0, ported to C): a
// 128-bin histogram of the PQ-coded brightest channel of a grid of samples, its 99.99th percentile, followed
// over about 20 pictures, jumping at a scene cut. Changed for a live stream: the histogram is read back from a
// ring of buffers four pictures later instead of waiting for the GPU. GPLv3 for the changes.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>

#include "passes.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MLXR_HDR_PEAK_BINS 128
#define MLXR_HDR_PEAK_SLOTS 4

// The detector alone (no GPU): add histograms in order, read the peak in nits (MLXR_HDR_DEFAULT_PEAK until one)
typedef struct MlxrPeakDetector {
    int have;
    float peak, average; // PQ codes
} MlxrPeakDetector;
void mlxr_peak_detector_add(MlxrPeakDetector* d, const uint32_t hist[MLXR_HDR_PEAK_BINS]);
float mlxr_peak_detector_nits(const MlxrPeakDetector* d);

typedef struct MlxrHdrPeak MlxrHdrPeak;
// The compute pass (VK_KHR_push_descriptor on the device). 0 or -1.
int mlxr_hdr_peak_create(VkPhysicalDevice phys, VkDevice dev, MlxrHdrPeak** out);
void mlxr_hdr_peak_destroy(MlxrHdrPeak* p);
// Records a measurement of a 10-bit picture (v->kind MLXR_VIDEO_P010, its planes in SHADER_READ_ONLY_OPTIMAL and
// readable by the compute stage). The slot it goes into was last written MLXR_HDR_PEAK_SLOTS measurements ago;
// its histogram is added to the detector first (the caller keeps at most MLXR_HDR_PEAK_SLOTS - 1 frames in flight).
void mlxr_hdr_peak_record(MlxrHdrPeak* p, VkCommandBuffer cmd, const MlxrVideo* v);
// The scene's peak in nits; 0 before the first measurement came back
float mlxr_hdr_peak_nits(const MlxrHdrPeak* p);
// A new stream or a switch to SDR: the next measurement starts over
void mlxr_hdr_peak_reset(MlxrHdrPeak* p);

#ifdef __cplusplus
}
#endif
