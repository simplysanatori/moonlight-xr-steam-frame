// Moonlight XR Native (1.4.0): which CPUs the client's threads run on. SteamOS 0.5.11 starts every Steam app on
// CPUs 0-4 only (systemd CPUAffinity), leaving out the faster cores 5-7. It is only an inherited mask (no cpuset),
// so the client can widen it to every online CPU, and narrow it back to the session's. The Picture tab's Use All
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
// model's threads, which is neither the session's nor all), CPU_THREAD_ALL or CPU_THREAD_SESSION
#define CPU_THREAD_LEAVE 0
#define CPU_THREAD_ALL 1
#define CPU_THREAD_SESSION 2
int cpuCoresThreadAction(const cpu_set_t* now, const cpu_set_t* session, const cpu_set_t* all, int wantAll);

// "0-4,6" from a mask, the first `online` CPUs looked at
void cpuCoresText(const cpu_set_t* set, int online, char* out, int cap);
// A CPU list ("0-4,6") into a mask; 0 when it is empty, malformed or names a CPU at or past online
int cpuCoresParse(const char* text, int online, cpu_set_t* out);

// The session's CPUs: saved (CPU_CORES_SESSION_ENV's value, may be NULL) when it is a valid list inside now, else
// now itself. Returns 1 when saved was used.
int cpuCoresSession(const char* saved, const cpu_set_t* now, int online, cpu_set_t* out);
// Whether the session left out any online CPU, which is when the Picture tab and the Settings page show the row
int cpuCoresLimited(const cpu_set_t* session, int online);

// Every thread of this process to all CPUs (wantAll) or the session's, those with a mask of their own left alone.
// Each list is read twice, for threads started meanwhile. Counts what it did (any may be NULL).
void cpuCoresApply(int wantAll, const cpu_set_t* session, int online, int* changed, int* own, int* failed);
