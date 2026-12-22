// perf-<stamp>.csv, next to vrtiming.log: one row every 5 s while the stats
// are on, each with the configuration it was measured in (stream size and
// rate, bitrate asked for, codec, display rate, 3D, room, sharpening) beside
// the figures, so runs in different configurations can be compared offline.
// The hottest CPU and GPU thermal zones (cpu_c, gpu_c) come after every older
// column, and after them (1.3.4) the last three: whether the kernel slows the
// CPU or the GPU down for heat (cpu_slowed, gpu_slowed: the cooling state, 0
// not slowed) and the GPU's clock in MHz (gpu_mhz).
// The load, the frame times and the picture's set-up come after those: the CPU,
// GPU, memory and power are the sampler's newest second (xr_sysload.h), the
// frame figures every frame since the row before; curve is percent (0 flat),
// glow 0 or 1, source_3d off, depth, sbs or top-bottom. The rows are written
// while the stats are on, or all through a stream with [debug] perf_log.
// Only numbers and fixed words go in: nothing in it names a host or a network.
//
// Native (lane wave3-hud). PLAN 4b.15. GPLv3.
#ifndef XR_PERFLOG_H
#define XR_PERFLOG_H

#include <stddef.h>

#include "xr_hud.h"
#include "xr_sysload.h"

typedef struct MlxrPerfRow {
    double tSec;               // seconds since the stream's first row
    int width, height;         // the picture the stream sends
    int streamFps;             // the rate asked of the host
    int bitrateKbps;           // asked of the host
    int codec;                 // Settings.codec: 0 auto, 1 av1, 2 hevc, 3 h264
    double displayHz;          // what the display is on
    int stereo;                // 3D on
    int environment;           // Settings.environment (0 auto, 1 passthrough, 2 void, 3.. rooms)
    int sharpen, supersample;  // 0 off, 1 normal, 2 quality
    int slow;                  // the slow connection badge was up
    MlxrHudFigures fig;
    MlxrCompositorMetrics comp;
    // Native (lane heat-guard): the hottest CPU and GPU thermal zones, degrees
    // C, last on the line so older readers keep their columns; empty when not read
    int haveCpuC, haveGpuC;
    float cpuC, gpuC;
    // Native (1.3.4): the cooling states and the GPU's clock, after those; empty when not read
    int haveCpuSlow, haveGpuSlow, haveGpuMhz;
    int cpuSlow, gpuSlow, gpuMhz;
    // Last: the newest sample (haveLoad 0 before the first; a figure not read is SYS_NONE), the frames
    // since the row before (frames 0: none), and the picture's set-up
    int haveLoad;
    SysSample load;
    FrameFigures frames;
    int haveView;
    int curve, glow;
    int source3d;              // MLXR_PERF_3D_*
    // Native (lane streaming-160): the negotiated video, the last columns; empty with no stream
    int streamCodec;           // MLXR_HUD_CODEC_*
    int tenBit, hdr;
} MlxrPerfRow;

#define MLXR_PERF_3D_OFF 0
#define MLXR_PERF_3D_DEPTH 1
#define MLXR_PERF_3D_SBS 2
#define MLXR_PERF_3D_TB 3

// Room for the header, and for any row
#define MLXR_PERF_LINE 1024

// The first line of the file
size_t mlxr_perf_header(char* buf, size_t cap);
// One row, newline ended. Returns the length written, 0 when it did not fit.
size_t mlxr_perf_row(const MlxrPerfRow* r, char* buf, size_t cap);

// <dir>/perf-<stamp>.csv for a stream that began at the local time given
// (year as 4 digits, month 1..12): 1 when it fitted
int mlxr_perf_path(const char* dir, int year, int mon, int day, int hour, int min, int sec,
                   char* out, size_t cap);

#endif
