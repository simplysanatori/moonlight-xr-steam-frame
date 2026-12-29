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
//
// The marker also carries the boot ID (a different one at the next start means the headset powered
// off: no offer), and, from a watchdog thread every few seconds, alive= (the process ran) and
// heartbeat= (the last mlxr_crash_heartbeat from the main loop): a heartbeat well behind alive is a
// freeze that was then force-closed. The same thread notes a suspend (CLOCK_BOOTTIME running ahead of
// CLOCK_MONOTONIC) and the hottest thermal zone, which reports carry as tags only.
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
// Something noted before the end that says more than the signal does: "device-lost" (Vulkan),
// "xr-lost" (the OpenXR session or instance), "decoder" (the video decoder), and a short detail.
// The first cause noted stays. Safe from any thread.
void mlxr_crash_note_cause(const char* key, const char* detail);
// The cause was passed (a decoder that stalled gives pictures again): it goes, when it is still this key
void mlxr_crash_clear_cause(const char* key);
// The main loop is alive (cheap: one store; the watchdog writes it to the marker)
void mlxr_crash_heartbeat(void);
// The calling thread gets its own alternate signal stack, so a stack overflow on it still writes a
// record (sigaltstack is per thread). Call at the top of each long-lived thread; the main thread has
// one from mlxr_crash_start. Freed when the thread ends.
void mlxr_crash_thread_start(void);
// Seconds this run spent suspended so far (CLOCK_BOOTTIME ahead of CLOCK_MONOTONIC since the start)
long mlxr_crash_slept_seconds(void);
// A clean quit: the marker and any crash record go.
void mlxr_crash_clean_exit(void);
// 1.4.0: the run is quitting (its main loop ended cleanly) and only shutting down: a run killed from here on with no
// crash record (a slow shutdown force-closed) is not offered at the next start; a fatal signal or the
// out-of-memory killer still is.
void mlxr_crash_quitting(void);
// 1.4.0: SIGTERM, SIGINT and SIGHUP (unless ignored) end the process at once, as their default action does, but as
// a clean quit (the marker goes first): SteamOS or Steam closing the flat window is not a crash. After
// mlxr_crash_start. It replaces a handler set before (SDL's, which only asks the app to quit and comes and goes
// with SDL's subsystems; SDL leaves a handler that is not its own alone). The VR client quits its session on
// SIGTERM itself, so only the launcher calls this.
void mlxr_crash_quit_signals(void);

// The flat window, after the VR client it started ended on a signal: adds the signal and whether the
// kernel's out-of-memory killer took it (the oom_kill count of the cgroup went up) to that run's
// marker, which the client could not write itself.
void mlxr_crash_note_child_end(const char* dir, const char* part, int signal, int oom_killed);
// The oom_kill count of this process's cgroup (memory.events), -1 when it cannot be read
long mlxr_crash_oom_kills(void);

// A run of <part> that did not end cleanly becomes <dir>/<part>-pending (with log_end, the size of
// log_path now, so the report reads that run's lines and not the next's; NULL for none). The log is
// kept as <part>-pending.log for as long as the report waits, whatever becomes of log_path. Returns 1
// when there is a pending report (new or left from before), 0 when none. A marker whose process
// still runs is left alone.
int mlxr_crash_take(const char* dir, const char* part, const char* log_path);
// The offer of the pending report is shown once more: 1 to show it, 0 when it was shown twice already
// (it is dropped: a crash while the report is made must not loop). Folded crashes keep the count.
int mlxr_crash_offer(const char* dir, const char* part);
// The boot ID now ("" when unknown)
void mlxr_crash_boot_id(char* out, size_t cap);
// Small numbers kept in the state dir between runs (one file each): "dont-send" (Don't Send answers in a
// row), "dont-ask" (the Don't Ask Again setting), "consent" (the first Send's screen was shown). dir NULL:
// the default. A missing file reads 0.
int mlxr_state_get(const char* dir, const char* name);
void mlxr_state_set(const char* dir, const char* name, int value);
// Crash offers are muted: Don't Ask Again, or two Don't Send answers in a row (the About tab shows a badge)
int mlxr_crash_offers_muted(const char* dir);
// <dir>/<part>-pending
void mlxr_crash_pending_path(const char* dir, const char* part, char* out, size_t cap);
// The user answered: the pending report goes
void mlxr_crash_pending_done(const char* dir, const char* part);

// The app's own step in the fatal-signal handler, NULL for none: async-signal-safe calls only, no log. Called once,
// on the thread that writes the record, before it (the VR client: the hotspot's create, backend/hotspot.h).
extern void (*mlxr_crash_in_handler)(void);

// Test only (compiled out of release builds, MLXR_REPORT_TEST_HOOKS): crash now with SIGSEGV.
void mlxr_crash_test_crash(void);
// Tests only, NULL in the apps: called inside the fatal-signal handler, after the record's first line
extern void (*mlxr_crash_test_in_handler)(int sig);

#ifdef __cplusplus
}
#endif
#endif
