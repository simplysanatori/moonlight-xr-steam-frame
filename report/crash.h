// What the next start needs to say why a run ended badly. Plain C with no dependencies beyond libc,
// so the flat launcher compiles it in too (launcher/build.sh copies it). GPLv3.
//
// mlxr_crash_start writes a run marker (<dir>/<part>-running: the pid, the version, the program's
// file and build id, the settings it runs with) and installs handlers for the fatal signals. A fatal
// signal writes <dir>/<part>-crash (the signal, the faulting address, the thread's name, the stack as
// addresses and /proc/self/maps) with async-signal-safe calls only, then lets the signal end the
// process as it would have. A clean quit removes both (mlxr_crash_clean_exit). A marker still there
// at the next start is a run that did not end cleanly: mlxr_crash_take turns it into
// <dir>/<part>-pending, which the report code reads (report.h) and which stays until the user
// answers the offer (Send, Save or Don't Send). Nothing here sends anything anywhere.
//
// <part> is "vr" (the VR client) or "launcher" (the flat window). <dir> is $MLXR_CRASH_DIR, else
// $XDG_STATE_HOME/moonlight-xr, else ~/.local/state/moonlight-xr.
#ifndef MLXR_REPORT_CRASH_H
#define MLXR_REPORT_CRASH_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void mlxr_crash_default_dir(char* out, size_t cap);

// Once per process. Writes the marker and installs the handlers (SIGSEGV, SIGBUS, SIGILL, SIGFPE,
// SIGABRT, SIGTRAP, SIGSYS), on an alternate stack.
void mlxr_crash_start(const char* dir, const char* part, const char* version);
// The VR session is up (1): a crash from now on is offered in the headset, before it by the flat
// window. Rewrites the marker.
void mlxr_crash_note_vr(int in_vr);
// The settings this run streams with, "Label: value" lines. Rewrites the marker.
void mlxr_crash_note_settings(const char* lines);
// Something noted before the end that says more than the signal does ("device-lost", a detail).
void mlxr_crash_note_cause(const char* key, const char* detail);
// A clean quit: the marker and any crash record go.
void mlxr_crash_clean_exit(void);

// The flat window, after the VR client it started ended on a signal: adds the signal and whether the
// kernel's out-of-memory killer took it (the oom_kill count of the cgroup went up) to that run's
// marker, which the client could not write itself.
void mlxr_crash_note_child_end(const char* dir, const char* part, int signal, int oom_killed);
// The oom_kill count of this process's cgroup (memory.events), -1 when it cannot be read
long mlxr_crash_oom_kills(void);

// A run of <part> that did not end cleanly becomes <dir>/<part>-pending (with log_end, the size of
// log_path now, so the report reads that run's lines and not the next's; NULL for none). Returns 1
// when there is a pending report (new or left from before), 0 when none. A marker whose process
// still runs is left alone.
int mlxr_crash_take(const char* dir, const char* part, const char* log_path);
// <dir>/<part>-pending
void mlxr_crash_pending_path(const char* dir, const char* part, char* out, size_t cap);
// The user answered: the pending report goes
void mlxr_crash_pending_done(const char* dir, const char* part);

// Test only (compiled out of release builds, MLXR_REPORT_TEST_HOOKS): crash now with SIGSEGV.
void mlxr_crash_test_crash(void);

#ifdef __cplusplus
}
#endif
#endif
