// Moonlight XR Native (1.4.0): which CPUs the client's threads run on. SteamOS starts every Steam app on some CPUs
// only (systemd CPUAffinity: 0-4 under 0.5.11, 3-7 on a later Frame), leaving out others. It is only an inherited
// mask (no cpuset), so the client can widen it, and narrow it back to the session's. Widened means the session's
// CPUs and the fast ones it left out (cpuCoresFastSet: never the chip's slowest cluster). The Picture tab's Use All
// CPU Cores row ([display] cpu_all_cores) picks, MLXR_CPU_AFFINITY=keep or =all overrides it. The decisions are
// pure (tested in tests/m4/test_cpucores.c); cpuCoresApply walks /proc/self/task. GPLv3.
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE // cpu_set_t, CPU_SET (include this header first)
#endif
#include <sched.h>

// The session's own CPUs, carried over the client's own restart (Foveated rendering's execv) so the fresh process
// still knows what the session gave it after this one widened it: a CPU list ("0-4", "0,1,2")
#define CPU_CORES_SESSION_ENV "MLXR_SESSION_CPUS"

// All CPUs or the session's: 1 all, 0 the session's. why says what decided ("MLXR_CPU_AFFINITY=keep", "Use all CPU
// cores on", ...). env is MLXR_CPU_AFFINITY's value or NULL; anything but keep and all is ignored (and said in why).
int cpuCoresWantAll(const char* env, int settingOn, const char** why);

// What one thread gets, from its mask now: CPU_THREAD_LEAVE (already right, or a mask of its own, such as the depth
// model's threads, which is neither the session's nor the widened one), CPU_THREAD_ALL (the widened mask) or
// CPU_THREAD_SESSION
#define CPU_THREAD_LEAVE 0
#define CPU_THREAD_ALL 1
#define CPU_THREAD_SESSION 2
int cpuCoresThreadAction(const cpu_set_t* now, const cpu_set_t* session, const cpu_set_t* wide, int wantAll);

// Native (lane flat-perf): each CPU's speed, its highest clock (cpufreq's cpuinfo_max_freq, kHz) for every online
// CPU, else the scheduler's cpu_capacity for every one, under root (NULL: /sys/devices/system/cpu). Returns
// CPU_SPEED_FREQ, CPU_SPEED_CAPACITY or CPU_SPEED_NONE (speed all 0).
#define CPU_SPEED_NONE 0
#define CPU_SPEED_FREQ 1
#define CPU_SPEED_CAPACITY 2
int cpuCoresReadSpeeds(const char* root, int online, long* speed);
// The widened mask: the session's CPUs and every online CPU it left out that is at least as fast as the session's
// slowest, never one of the chip's slowest cluster (when the CPUs differ at all). speed[c] for each online CPU.
// Returns the number of CPUs added (0: the session has every fast core already); -1 when a speed is unknown (0),
// with out = every online CPU (the widening of 1.4.0 Dev 11).
int cpuCoresFastSet(const cpu_set_t* session, const long* speed, int online, cpu_set_t* out);

// "0-4,6" from a mask, the first `online` CPUs looked at
void cpuCoresText(const cpu_set_t* set, int online, char* out, int cap);
// A CPU list ("0-4,6") into a mask; 0 when it is empty, malformed or names a CPU at or past online
int cpuCoresParse(const char* text, int online, cpu_set_t* out);

// The session's CPUs: saved (CPU_CORES_SESSION_ENV's value, may be NULL) when it is a valid list inside now, else
// now itself. Returns 1 when saved was used.
int cpuCoresSession(const char* saved, const cpu_set_t* now, int online, cpu_set_t* out);
// Whether the session left out any online CPU, which is when the Picture tab and the Settings page show the row
int cpuCoresLimited(const cpu_set_t* session, int online);

// Every thread of this process to the widened mask (wantAll) or the session's, those with a mask of their own left
// alone. Each list is read twice, for threads started meanwhile. Counts what it did (any may be NULL).
void cpuCoresApply(int wantAll, const cpu_set_t* session, const cpu_set_t* wide, int* changed, int* own, int* failed);
