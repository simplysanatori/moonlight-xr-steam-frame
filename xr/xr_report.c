// See xr_report.h. Native (lane sentry-reports). GPLv3.
#define _GNU_SOURCE
#include "xr_report.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crash.h"
#include "report.h"
#include "xr_shared.h"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_launcherOffers;
static void (*g_settings)(char* buf, size_t cap);
static char g_pcName[256];
static atomic_int g_focused;
static int g_offerChecked;
static atomic_int g_state;   // 0 idle, 1 running, 2 finished and not yet polled

// the job, and the report the last preview made (Send sends that one when the note is the same)
static int g_job, g_kind;
static char* g_note;
static char* g_settingsNow;
static char g_dir[512];
static XrReportResult g_result;
static MlxrReport g_built;
static int g_builtValid, g_builtKind;
static char* g_builtNote;

void xrReportConfigure(int launcherOffersPreVr, void (*settings)(char* buf, size_t cap)) {
    g_launcherOffers = launcherOffersPreVr;
    g_settings = settings;
}

void xrReportSetPcName(const char* name) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_pcName, sizeof g_pcName, "%s", name ? name : "");
    pthread_mutex_unlock(&g_lock);
}

void xrReportFocused(void) { atomic_store(&g_focused, 1); }

int xrReportCanSend(void) { return mlxr_report_can_send(); }

int xrReportBusy(void) { return atomic_load(&g_state) != 0; }

static MlxrReportKind kindOf(int k) {
    return k == REPORT_KIND_CRASH ? MLXR_REPORT_CRASH : k == REPORT_KIND_FEATURE ? MLXR_REPORT_FEATURE : MLXR_REPORT_PROBLEM;
}

static void dirsFor(MlxrReportDirs* d, const char* outDir) {
    mlxr_report_dirs_from_env(d);
    if (outDir && *outDir) snprintf(d->out_dir, sizeof d->out_dir, "%s", outDir);
}

static int buildNow(MlxrReportDirs* d, char* err, size_t ecap) {
    if (g_builtValid && g_builtKind == g_kind && g_builtNote && strcmp(g_builtNote, g_note) == 0) return 0;
    if (g_builtValid) mlxr_report_free(&g_built);
    g_builtValid = 0;
    free(g_builtNote);
    g_builtNote = NULL;
    char names[300];
    pthread_mutex_lock(&g_lock);
    snprintf(names, sizeof names, "%s", g_pcName);
    pthread_mutex_unlock(&g_lock);
    MlxrReportRequest rq = { kindOf(g_kind), g_note, "vr", g_settingsNow, names[0] ? names : NULL, NULL };
    if (mlxr_report_build(&rq, d, &g_built, err, ecap) != 0) return -1;
    g_builtValid = 1;
    g_builtKind = g_kind;
    g_builtNote = strdup(g_note);
    return 0;
}

static void* worker(void* arg) {
    (void)arg;
    MlxrReportDirs d;
    dirsFor(&d, g_dir);
    XrReportResult r;
    memset(&r, 0, sizeof r);
    r.job = g_job;
    r.kind = g_kind;
    char err[400] = "";
    if (buildNow(&d, err, sizeof err) != 0) {
        snprintf(r.message, sizeof r.message, "%s", err);
    }
    else if (g_job == XR_REPORT_PREVIEW) {
        char dir[700];
        mlxr_report_write_outgoing(&g_built, &d, dir, sizeof dir);
        r.preview = strdup(g_built.report_txt ? g_built.report_txt : "");
        r.logLines = (int)g_built.log_lines;
        r.vrtimingLines = (int)g_built.vrtiming_lines;
        snprintf(r.logName, sizeof r.logName, "%s", g_built.log_name);
        r.ok = r.preview != NULL;
    }
    else if (g_job == XR_REPORT_SEND) {
        if (mlxr_report_send(&g_built, err, sizeof err) == 0) {
            r.ok = 1;
            if (g_kind == REPORT_KIND_CRASH) mlxr_crash_pending_done(NULL, "vr");
            mlxr_report_clear_outgoing(&d);
            mlxr_report_free(&g_built);
            g_builtValid = 0;
        }
        else snprintf(r.message, sizeof r.message, "%s", err);
    }
    else {
        char path[700];
        if (mlxr_report_save(&g_built, &d, path, sizeof path, err, sizeof err) == 0) {
            r.ok = 1;
            snprintf(r.message, sizeof r.message, "%s", path);
            if (g_kind == REPORT_KIND_CRASH) mlxr_crash_pending_done(NULL, "vr");
        }
        else snprintf(r.message, sizeof r.message, "%s", err);
    }
    pthread_mutex_lock(&g_lock);
    g_result = r;
    pthread_mutex_unlock(&g_lock);
    atomic_store(&g_state, 2);
    return NULL;
}

int xrReportStart(int job, int kind, const char* note, const char* reportDir) {
    int expected = 0;
    if (!atomic_compare_exchange_strong(&g_state, &expected, 1)) return 0;
    g_job = job;
    g_kind = kind;
    free(g_note);
    g_note = strdup(note ? note : "");
    free(g_settingsNow);
    g_settingsNow = NULL;
    if (g_settings && kind == REPORT_KIND_PROBLEM) {
        char buf[2048] = "";
        g_settings(buf, sizeof buf);
        g_settingsNow = strdup(buf);
    }
    snprintf(g_dir, sizeof g_dir, "%s", reportDir ? reportDir : "");
    pthread_t t;
    if (!g_note || pthread_create(&t, NULL, worker, NULL) != 0) {
        memset(&g_result, 0, sizeof g_result);
        g_result.job = job;
        g_result.kind = kind;
        snprintf(g_result.message, sizeof g_result.message, "could not start");
        atomic_store(&g_state, 2);
        return 1;
    }
    pthread_setname_np(t, "mlxr-report");
    pthread_detach(t);
    return 1;
}

int xrReportPoll(XrReportResult* out) {
    if (atomic_load(&g_state) != 2) return 0;
    pthread_mutex_lock(&g_lock);
    *out = g_result;
    memset(&g_result, 0, sizeof g_result);
    pthread_mutex_unlock(&g_lock);
    atomic_store(&g_state, 0);
    return 1;
}

int xrReportTakeOffer(char* reasonKey, size_t cap) {
    if (g_offerChecked || !atomic_load(&g_focused)) return 0;
    g_offerChecked = 1;
    int inVr = 0;
    char key[32] = "";
    if (!mlxr_report_pending(NULL, "vr", &inVr, key, sizeof key, NULL, 0)) return 0;
    if (!inVr && g_launcherOffers) return 0;   // the flat window offers a crash from before VR
    snprintf(reasonKey, cap, "%s", key);
    return 1;
}

void xrReportDismissCrash(void) {
    mlxr_crash_pending_done(NULL, "vr");
    MlxrReportDirs d;
    mlxr_report_dirs_from_env(&d);
    mlxr_report_clear_outgoing(&d);
}
