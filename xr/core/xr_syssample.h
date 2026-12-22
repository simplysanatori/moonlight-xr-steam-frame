// The stats' sampler (xr_sysload.h's SysSample): what the headset is doing,
// read once a second on a low priority thread of its own, so the frame loop
// only copies a finished sample.
//
// CPU from /proc/stat and /proc/self/stat, memory from /proc/meminfo, the GPU's
// use and memory from the msm driver's lines in /proc/<pid>/fdinfo (ours each
// second; the other processes' GPU descriptors, ours by user, found every 10 s),
// power from the hwmon whose power1_label is "vph", and the heat and the GPU's
// clock through the heat guard's sensor (xr_heat.h), read with pread and so
// safe beside the frame loop's own reads.
//
// GPLv3.
#ifndef XR_SYSSAMPLE_H
#define XR_SYSSAMPLE_H

#include <stdint.h>

#include "xr_heat.h"
#include "xr_sysload.h"

typedef struct SysReader SysReader;

// The readings without the thread. procRoot and hwmonRoot NULL: MLXR_PROC_ROOT
// and MLXR_HWMON_ROOT, else /proc and /sys/class/hwmon. heat may be NULL, and
// must outlive the reader.
SysReader* sysReaderOpen(const char* procRoot, const char* hwmonRoot, HeatSensor* heat);
// One sample at nowNs (CLOCK_MONOTONIC). The shares of CPU and GPU time are
// over the time since the read before: SYS_NONE on the first.
void sysReaderRead(SysReader* r, int64_t nowNs, SysSample* out);
void sysReaderClose(SysReader* r);

typedef struct SysSampler SysSampler;

// The thread, a sample a second. NULL when it cannot be started.
SysSampler* sysSamplerStart(HeatSensor* heat);
// The newest sample into out: 1 when there is one not taken yet. Never waits.
// fps, displayHz, latencyMs, mbps and lossPct are the caller's to fill.
int sysSamplerTake(SysSampler* s, SysSample* out);
// The CPU time the thread has used so far
int64_t sysSamplerCpuNs(SysSampler* s);
void sysSamplerStop(SysSampler* s);

#endif
