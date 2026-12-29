// Moonlight XR Native (lane flatvr-140): VR and the flat window in one run, the parts with no GPU or window
// in them, so they can be tested: the flatvr.ini file (its own file next to config.ini: a version before 1.4.0
// drops keys it doesn't know when it saves config.ini, and Last Used must survive that), where a stream starts,
// and what runs after a presenter ends. GPLv3.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Start Streams In
typedef enum MlxrStartMode {
    MLXR_START_LAST = 0, // Last Used (default)
    MLXR_START_VR = 1,
    MLXR_START_FLAT = 2,
} MlxrStartMode;

typedef struct MlxrFlatVrPrefs {
    MlxrStartMode start;
    int lastFlat;   // the mode last shown: 1 the flat window, 0 VR (Last Used)
    int flatWindow; // 1 (default): the client can show the flat window and switch; 0: VR only, as 1.3.4
} MlxrFlatVrPrefs;

void flatvr_prefs_defaults(MlxrFlatVrPrefs* p);
// Reads "key = value" lines (start_mode = last|vr|flat, last_mode = vr|flat, flat_window = 0|1); unknown keys
// and bad values are skipped. Returns the number of keys taken.
int flatvr_prefs_parse(const char* text, MlxrFlatVrPrefs* p);
// The file's text; returns its length (or what it would need)
int flatvr_prefs_format(const MlxrFlatVrPrefs* p, char* buf, size_t cap);
const char* flatvr_start_name(MlxrStartMode m);
int flatvr_start_parse(const char* s, MlxrStartMode* out);

// The file's path: $MLXR_CONFIG_DIR/flatvr.ini, else ~/.config/moonlight-xr/flatvr.ini. The crash marker
// (flat-running) is beside it.
const char* flatvr_prefs_path(char* buf, size_t cap);
const char* flatvr_marker_path(char* buf, size_t cap);
// 0 read, 1 no file yet (defaults), -1 unreadable (defaults)
int flatvr_prefs_load(const char* path, MlxrFlatVrPrefs* p);
// Atomic (a temporary file renamed over it). 0 ok.
int flatvr_prefs_save(const char* path, const MlxrFlatVrPrefs* p);

// Where this stream opens. once: --start vr|flat for this stream only (-1 none, 0 VR, 1 flat). profile: --start-profile
// vr|flat, what the stream's profile says (-1 none, 0 VR, 1 flat; native 1.6.0). crashed: the
// flat-running marker was left by the last run (a Flat run that didn't close properly): VR once. Returns 1 for
// the flat window; *why says why (static text, for the log).
int flatvr_resolve_start(const MlxrFlatVrPrefs* p, int once, int profile, int crashed, const char** why);
// Native (1.6.0): 1 when that start is in VR because the flat window was wanted and did not close properly
int flatvr_crash_start(const MlxrFlatVrPrefs* p, int once, int profile, int crashed);

// The launcher's answer to the Nth "MLXR_MODE to-vr" (--mode-stdin): "MLXR_MODE_OK leave-flat N" (from 1.4.0), or
// without N from a launcher that doesn't number them (then it answers the latest one, asked). Returns the switch
// it answers, -1 for another line. A late answer to an earlier switch is never taken for the one waiting.
int flatvr_leave_ack(const char* line, int asked);

// What runs after a presenter ended
typedef enum MlxrFlatVrNext {
    MLXR_NEXT_QUIT = 0,
    MLXR_NEXT_VR,
    MLXR_NEXT_FLAT,
    MLXR_NEXT_FAILED, // nothing could run: the process ends with the failure
} MlxrFlatVrNext;

// Notices said with a next step
typedef enum MlxrFlatVrNotice {
    MLXR_FV_NOTICE_NONE = 0,
    MLXR_FV_NOTICE_FLAT_FAILED, // Couldn't switch to Flat: staying in VR
    MLXR_FV_NOTICE_VR_FAILED,   // Couldn't switch to VR: staying in Flat
} MlxrFlatVrNotice;

typedef struct MlxrFlatVrRun {
    int flat;        // the presenter running or last run: 1 flat
    int runs;        // presenters started
    int fellBack;    // the run going now is a fallback after a failed switch or start
    int shownOnce;   // the presenter now running has shown a picture
    int switches;    // switches made (both ways)
} MlxrFlatVrRun;

void flatvr_run_init(MlxrFlatVrRun* r, int startFlat);
// rc: the presenter's return (0 quit, 1 failed, 2 XR_APP_SWITCH_FLAT, 3 XR_APP_SWITCH_VR). Updates r for the
// next run and returns what it is; *notice a notice to show in it.
MlxrFlatVrNext flatvr_run_ended(MlxrFlatVrRun* r, int rc, MlxrFlatVrNotice* notice);

// Native (1.6.0): Last Used once a presenter has shown (flat): the mode shown. In a stream whose profile chose where it
// opens (byProfile) it stays as it was until the user switches by hand.
int flatvr_last_used(int lastFlat, int flat, int byProfile, const MlxrFlatVrRun* r);

// The confirm hold of the flat window (Menu held 3 s asks "Switch to VR?"): fed every frame with whether the
// button is down and the time; returns 1 once when the hold reaches holdMs, then nothing until it is let go.
typedef struct MlxrHold {
    int64_t downSinceMs; // -1 up
    int fired;
} MlxrHold;
void flatvr_hold_init(MlxrHold* h);
int flatvr_hold_update(MlxrHold* h, int down, int64_t nowMs, int64_t holdMs);
