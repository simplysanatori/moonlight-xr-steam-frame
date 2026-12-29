// The three reports a user can choose to send (each one offered, looked at and sent only on a press;
// nothing goes in the background and no setting sends by itself):
//   Crash              the next start after the VR client or the flat window ended badly
//   Report a Problem   the user's note, the main settings, the logs' last lines
//   Suggest a Feature  the user's words, the version and the headset's basics, nothing else
// Every text is masked (mask.h) before it is shown, saved or sent; what "See What's Sent" shows is what
// Send sends (sentry.h). GPLv3.
#ifndef MLXR_REPORT_REPORT_H
#define MLXR_REPORT_REPORT_H

#include <stddef.h>

#include "collect.h"
#include "sentry.h"

typedef enum { MLXR_REPORT_PROBLEM = 0, MLXR_REPORT_FEATURE = 1, MLXR_REPORT_CRASH = 2 } MlxrReportKind;

// How many lines of each log a Crash or Report a Problem holds
#define MLXR_REPORT_LOG_LINES 2000
#define MLXR_REPORT_VRTIMING_LINES 600

typedef struct {
    MlxrReportKind kind;
    const char* note;         // the user's words (Report a Problem and Suggest a Feature need some)
    const char* part;         // "vr" or "launcher": whose crash (Crash), who asks (the others)
    const char* settings;     // "Label: value" lines now (Report a Problem; a Crash has its run's)
    const char* more_names;   // more names to mask, colon separated: the stream PC's
    const char* crash_dir;    // NULL: crash.h's default
    // Native (1.4.0)
    const char* event_id;     // keep this one (a retry of the same report); NULL: new (a Crash keeps its own)
    const char* perf;         // Report a Problem: the stream's figures, "Label: value" lines (xr_report.c)
    const char* area;         // Suggest a Feature: streaming, display, controls, audio, launcher, other or NULL
    const char* during;       // Report a Problem: stream, menu, start or NULL
} MlxrReportRequest;

// The longest suggestion, in characters
#define MLXR_REPORT_FEATURE_MAX 500

typedef struct {
    MlxrReportKind kind;
    char part[16];
    char reason_key[24];      // crashed, abort, out-of-memory, device-lost, xr-lost, decoder, froze, killed,
                              // launcher, unexpected ("" for the others)
    char reason[128];         // "Moonlight XR Crashed (SIGSEGV)"
    char version[64];
    char event_id[33];
    char* report_txt;         // masked
    char* log_txt;            // masked, NULL for none
    char log_name[48];        // "moonlight.log" or "moonlight-launcher.log"
    size_t log_lines;
    char* vrtiming_txt;       // masked, NULL for none
    size_t vrtiming_lines;
    char* event_json;
    char* note_masked;
    char note_hash[17];       // what "already sent" compares: the kind and the note (a Crash: its event ID)
    int count;                // a Crash: how many of this kind folded into it
    long long first;          // and since when
} MlxrReport;

// 1 when this build can send (it has a DSN)
int mlxr_report_can_send(void);

// Builds the report (reads the logs, masks, writes the event). 0, or -1 and a reason.
int mlxr_report_build(const MlxrReportRequest* rq, const MlxrReportDirs* d, MlxrReport* out, char* err, size_t ecap);
void mlxr_report_free(MlxrReport* r);

// What "See What's Sent" shows: report.txt, then one line per log that goes with it
char* mlxr_report_preview(const MlxrReport* r);
// The exact files that would go, in <out_dir>/outgoing (event.json, report.txt, the logs), replaced
// each time, for a closer look on the desktop. The folder into dir.
int mlxr_report_write_outgoing(const MlxrReport* r, const MlxrReportDirs* d, char* dir, size_t cap);
void mlxr_report_clear_outgoing(const MlxrReportDirs* d);
// Save: a zip of the report's files (a Crash, Report a Problem) or the words (Suggest a Feature) in
// <out_dir>. The path into path.
int mlxr_report_save(const MlxrReport* r, const MlxrReportDirs* d, char* path, size_t cap, char* err, size_t ecap);
// ---- sending (outbox.c) ------------------------------------------------------------------------------
// Only ever on a press. Our own limits first (one send in 30 s, ten a day, the same report not twice:
// reports/sent.log), then Sentry's (Retry-After). Not sent for want of a network, an answer or because of
// a limit: kept in reports/outgoing/queue (five at most, a week) for Send Saved Reports. Not accepted:
// saved as a zip for a GitHub issue.
typedef struct {
    MlxrSendResult result;
    int wait_minutes;         // RATE_LIMITED
    char ref[9];              // the reference shown: the event ID's first 8 characters (OK, ALREADY)
    char event_id[33];
    char saved[700];          // where it was kept (queued, or the zip of a rejected one)
    char log[300];            // why, for the log only
} MlxrSendOutcome;
MlxrSendResult mlxr_report_send(const MlxrReport* r, const MlxrReportDirs* d, MlxrSendOutcome* out);
// Reports waiting in the queue (older than a week are dropped here)
int mlxr_report_queue_count(const MlxrReportDirs* d);
// Send Saved Reports: oldest first, stops at the first that cannot go; out says how the last one went,
// sent how many went. Our own limit after one went is MLXR_SEND_OK with that one's reference; only ones that
// can't be read (dropped) is MLXR_SEND_UNREADABLE, with no reference
MlxrSendResult mlxr_report_queue_send(const MlxrReportDirs* d, MlxrSendOutcome* out, int* sent);
// The headline and hint for a reason key (English; the apps have their own string tables)
const char* mlxr_report_title(const char* key);
const char* mlxr_report_hint(const char* key);

// A crash report waiting for an answer: 1 and what it says, 0 for none. in_vr: whether that run had
// reached VR (the headset offers it) or not (the flat window offers it).
int mlxr_report_pending(const char* crash_dir, const char* part, int* in_vr, char* reason_key, size_t kcap, char* reason, size_t rcap);
// The same, with how many crashes folded into it and since when
int mlxr_report_pending_count(const char* crash_dir, const char* part, int* count, long long* first);

// ---- for the tests ----------------------------------------------------------------------------------
typedef struct {
    int signal, code;
    unsigned long long addr, pc;
    char thread[32];
    int nframes;
    unsigned long long frames[64];
    int in_vr, oom_killed, ended_signal;
    long long started, crashed_at, log_end;
    char version[64], exe[512], build_id[130], cause[32], detail[256], log_path[512];
    char part[16], boot_id[48], event_id[33];
    long long alive, heartbeat, first;
    long slept;
    int thermal_max, count, offered;
    char settings[2048];
    const char* maps;   // into the text parsed
} MlxrLastRun;
int mlxr_report_parse_pending(const char* text, MlxrLastRun* out);
// Names the reason: the key and the words
void mlxr_report_classify(const MlxrLastRun* run, char* key, size_t kcap, char* words, size_t wcap);
const char* mlxr_signal_name(int sig);

#endif
