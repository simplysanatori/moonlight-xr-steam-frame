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

// 1 when this build can send (it was configured with a DSN)
int xrReportCanSend(void);

enum { XR_REPORT_PREVIEW = 1, XR_REPORT_SEND, XR_REPORT_SAVE };

// Starts a job for a report kind (REPORT_KIND_*) and note; 0 when one is still running
int xrReportStart(int job, int kind, const char* note, const char* reportDir);
int xrReportBusy(void);

typedef struct {
    int job, ok;
    int kind;              // REPORT_KIND_*
    char message[512];     // why it failed, or the saved file
    char* preview;         // XR_REPORT_PREVIEW: what is sent (the caller frees it)
    int logLines, vrtimingLines;
    char logName[48];
} XrReportResult;
// 1 and the finished job's result, once
int xrReportPoll(XrReportResult* out);

// A crash report from the last run to offer: 1 the first time it is asked after xrReportFocused, with
// the reason (crashed, out-of-memory, killed, device-lost, unexpected)
int xrReportTakeOffer(char* reasonKey, size_t cap);
// The user answered the crash offer without sending or saving (Don't Send): it is not offered again
void xrReportDismissCrash(void);

#endif
