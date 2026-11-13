// Native (lane sentry-reports): the headset's side of report/report.h. Making a report (masking it) and
// sending it run off the frame loop, one at a time; the frame loop starts a job and polls for its end.
// Nothing runs without a press on the report sheet. GPLv3.
#ifndef MLXR_XR_REPORT_H
#define MLXR_XR_REPORT_H

#include <stddef.h>

// main.c, once: whether the flat launcher started this run (it offers a crash from before VR came up
// itself), and how to write the main settings as "Label: value" lines (called on the frame loop)
void xrReportConfigure(int launcherOffersPreVr, void (*settings)(char* buf, size_t cap));
// The stream PC's name, masked in every report like the saved PCs' (any thread)
void xrReportSetPcName(const char* name);
// The VR session is up and focused (any thread): a crash from the last run may be offered now
void xrReportFocused(void);

// Suggest a Feature's most characters (report.h's MLXR_REPORT_FEATURE_MAX)
#define XR_REPORT_FEATURE_MAX 500

// 1 when this build can send (it was configured with a DSN)
int xrReportCanSend(void);

enum { XR_REPORT_PREVIEW = 1, XR_REPORT_SEND, XR_REPORT_SAVE, XR_REPORT_SEND_QUEUE };

// The sheet's choices that go with a report (Suggest a Feature's Area, Report a Problem's Happened During):
// report.h's words, or NULL
typedef struct {
    const char* area;
    const char* during;
} XrReportChoice;

// Starts a job for a report kind (REPORT_KIND_*) and note; 0 when one is still running. One report keeps
// one event ID until it is sent or the sheet is opened afresh (xrReportForget).
int xrReportStart(int job, int kind, const char* note, const XrReportChoice* choice, const char* reportDir);
int xrReportBusy(void);
// The sheet opened afresh, or what it had was dropped: the next report is a new one
void xrReportForget(void);

typedef struct {
    int job, ok;
    int kind;              // REPORT_KIND_*
    int send;              // XR_REPORT_SEND and XR_REPORT_SEND_QUEUE: MlxrSendResult
    int waitMinutes;       // MLXR_SEND_RATE_LIMITED
    char ref[9];           // the event ID's first 8 characters
    char message[512];     // why it failed (for the log), or the saved file
    char* preview;         // XR_REPORT_PREVIEW: what is sent (the caller frees it)
    int logLines, vrtimingLines;
    char logName[48];
} XrReportResult;
// 1 and the finished job's result, once
int xrReportPoll(XrReportResult* out);

// A crash report from the last run to offer: 1 the first time it is asked after xrReportFocused, with
// the reason key (report.h), how many folded into it and since when. Muted offers (Don't Ask Again, two
// Don't Send answers) return 0 and leave the badge (xrReportBadge).
int xrReportTakeOffer(char* reasonKey, size_t cap, int* count, long long* first);
// A crash report waits and its offer is muted: the About tab's quiet badge
int xrReportBadge(void);
// The badge was pressed (Report a Problem with the badge on): the waiting crash report's reason key, count
// and since when, without counting it as an offer; 0 when none waits
int xrReportWaiting(char* reasonKey, size_t cap, int* count, long long* first);
// The user answered the crash offer with Don't Send: it goes, and it is counted
void xrReportDismissCrash(void);
// Reports kept for Send Saved Reports (cached; refreshed after each job and at most every few seconds)
int xrReportQueued(void);
// The first Send's screen was shown (it is never shown again)
int xrReportConsentShown(void);
void xrReportConsentDone(void);

// The stream's figures, once a second while it streams (xr_session.c): kept for a minute for Report a
// Problem's performance summary
void xrReportPerfWindow(double fps, double displayHz, double lossPct, double decodeMs, double latencyMs, double mbps,
                        const char* codec);

#endif
