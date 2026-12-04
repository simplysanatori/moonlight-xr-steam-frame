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

// Native (lane hdr10, ours, not FramePlayerX's): the PC's SDR white, for the PC's SDR brightness on Auto. A Windows
// HDR desktop draws all SDR content (the desktop, apps, a browser) at its SDR white level (80 to 480 nits), so its
// near-neutral samples make a narrow spike there: one holding at least 2 % of the picture, steady for about a second,
// is taken as the white, and the estimate glides to it over seconds, moving only for a change of more than 8 %. With
// no spike (an HDR game or film) the estimate stays where it was. The bins: MLXR_HDR_WHITE_BINS from 60 to 600 nits,
// even in PQ (about 1.8 % of a nit level each near 200 nits).
#define MLXR_HDR_WHITE_BINS 128
#define MLXR_HDR_WHITE_LO_NITS 60.0f
#define MLXR_HDR_WHITE_HI_NITS 600.0f
typedef struct MlxrWhiteDetector {
    float estimate;   // nits; 0 until a white was found
    float target;     // the white found last
    float candidate;  // the spike being watched, and since when (seconds)
    double since;
    int haveCandidate;
    double last;      // the time of the last measurement
    int haveLast;
} MlxrWhiteDetector;
// One measurement at time t (seconds): the fine near-neutral bins and the count of every sample
void mlxr_white_detector_add(MlxrWhiteDetector* d, const uint32_t white[MLXR_HDR_WHITE_BINS], uint64_t total, double t);
float mlxr_white_detector_nits(const MlxrWhiteDetector* d);
// The middle of a fine bin, in nits
float mlxr_white_bin_nits(int bin);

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
// The PC's SDR white as measured (MlxrWhiteDetector); 0 until one was found
float mlxr_hdr_peak_sdr_white(const MlxrHdrPeak* p);
// For tests: the histograms last read back (coarse, then the fine white bins); 0 when none was yet
int mlxr_hdr_peak_last(const MlxrHdrPeak* p, uint32_t coarse[MLXR_HDR_PEAK_BINS], uint32_t white[MLXR_HDR_WHITE_BINS]);
// A new stream or a switch to SDR: the next measurement starts over
void mlxr_hdr_peak_reset(MlxrHdrPeak* p);

#ifdef __cplusplus
}
#endif
