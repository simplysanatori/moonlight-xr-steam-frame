// See xr_report.h. Native (lane sentry-reports). GPLv3.
#define _GNU_SOURCE
#include "xr_report.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "crash.h"
#include "report.h"
#include "sentry.h"
#include "xr_shared.h"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_launcherOffers;
static void (*g_settings)(char* buf, size_t cap);
static char g_pcName[256];
static atomic_int g_focused;
static int g_offerChecked;
static atomic_int g_state;   // 0 idle, 1 running, 2 finished and not yet polled
static atomic_int g_badge;
static atomic_int g_queued = -1;
static atomic_llong g_queuedAt;

// the job, and the report the last preview made (Send sends that one when nothing changed)
static int g_job, g_kind;
static char* g_note;
static char* g_settingsNow;
static char* g_perfNow;
static char g_area[16], g_during[16];
static char g_dir[512];
static XrReportResult g_result;
static MlxrReport g_built;
static int g_builtValid, g_builtKind;
static char* g_builtNote;
static char g_builtArea[16], g_builtDuring[16];
static char g_eventId[33];   // one report, one event ID, until it is sent or dropped (under g_lock)

// the stream's last minute, a window a second
#define PERF_N 60
typedef struct {
    double fps, hz, loss, decode, latency, mbps;
} PerfWin;
static PerfWin g_perf[PERF_N];
static int g_perfN, g_perfAt;
static char g_codec[32];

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

void xrReportForget(void) {
    pthread_mutex_lock(&g_lock);
    g_eventId[0] = 0;
    pthread_mutex_unlock(&g_lock);
}

void xrReportPerfWindow(double fps, double displayHz, double lossPct, double decodeMs, double latencyMs, double mbps,
                        const char* codec) {
    pthread_mutex_lock(&g_lock);
    g_perf[g_perfAt] = (PerfWin){ fps, displayHz, lossPct, decodeMs, latencyMs, mbps };
    g_perfAt = (g_perfAt + 1) % PERF_N;
    if (g_perfN < PERF_N) g_perfN++;
    if (codec) snprintf(g_codec, sizeof g_codec, "%s", codec);
    pthread_mutex_unlock(&g_lock);
}

// Report a Problem's figures as report.c reads them; "" with no stream in the last minute
static char* perfText(void) {
    pthread_mutex_lock(&g_lock);
    int n = g_perfN;
    PerfWin sum = { 0 };
    for (int i = 0; i < n; i++) {
        sum.fps += g_perf[i].fps;
        sum.hz += g_perf[i].hz;
        sum.loss += g_perf[i].loss;
        sum.decode += g_perf[i].decode;
        sum.latency += g_perf[i].latency;
        sum.mbps += g_perf[i].mbps;
    }
    char codec[32];
    snprintf(codec, sizeof codec, "%s", g_codec);
    pthread_mutex_unlock(&g_lock);
    char* out = NULL;
    if (n == 0) return strdup("");   // no stream yet: no summary
    if (asprintf(&out, "Frame rate: %.1f fps (display %.0f Hz)\nNetwork loss: %.1f%%\nLatency: decode %.1f ms, total %.1f ms\n"
                       "Bitrate: %.1f Mb/s\nCodec: %s\n",
                 sum.fps / n, sum.hz / n, sum.loss / n, sum.decode / n, sum.latency / n, sum.mbps / n, codec[0] ? codec : "unknown") < 0)
        return NULL;
    return out;
}

static MlxrReportKind kindOf(int k) {
    return k == REPORT_KIND_CRASH ? MLXR_REPORT_CRASH : k == REPORT_KIND_FEATURE ? MLXR_REPORT_FEATURE : MLXR_REPORT_PROBLEM;
}

static void dirsFor(MlxrReportDirs* d, const char* outDir) {
    mlxr_report_dirs_from_env(d);
    if (outDir && *outDir) snprintf(d->out_dir, sizeof d->out_dir, "%s", outDir);
}

static int buildNow(MlxrReportDirs* d, char* err, size_t ecap) {
    if (g_builtValid && g_builtKind == g_kind && g_builtNote && strcmp(g_builtNote, g_note) == 0 && !strcmp(g_builtArea, g_area)
        && !strcmp(g_builtDuring, g_during))
        return 0;
    if (g_builtValid) mlxr_report_free(&g_built);
    g_builtValid = 0;
    free(g_builtNote);
    g_builtNote = NULL;
    char names[300], eid[33];
    pthread_mutex_lock(&g_lock);
    snprintf(names, sizeof names, "%s", g_pcName);
    if (!g_eventId[0]) mlxr_event_id(g_eventId);
    snprintf(eid, sizeof eid, "%s", g_eventId);
    pthread_mutex_unlock(&g_lock);
    MlxrReportRequest rq = { kindOf(g_kind), g_note, "vr", g_settingsNow, names[0] ? names : NULL, NULL,
                             eid, g_perfNow, g_area[0] ? g_area : NULL, g_during[0] ? g_during : NULL };
    if (mlxr_report_build(&rq, d, &g_built, err, ecap) != 0) return -1;
    g_builtValid = 1;
    g_builtKind = g_kind;
    g_builtNote = strdup(g_note);
    snprintf(g_builtArea, sizeof g_builtArea, "%s", g_area);
    snprintf(g_builtDuring, sizeof g_builtDuring, "%s", g_during);
    return 0;
}

static void refreshQueued(const MlxrReportDirs* d) {
    atomic_store(&g_queued, mlxr_report_queue_count(d));
    atomic_store(&g_queuedAt, (long long)time(NULL));
}

static void sendDone(XrReportResult* r, const MlxrSendOutcome* o, MlxrSendResult res) {
    r->send = (int)res;
    r->ok = res == MLXR_SEND_OK || res == MLXR_SEND_ALREADY;
    r->waitMinutes = o->wait_minutes;
    snprintf(r->ref, sizeof r->ref, "%s", o->ref);
    snprintf(r->message, sizeof r->message, "%s%s%s", o->log, o->saved[0] ? "; kept in " : "", o->saved);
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
    if (g_job == XR_REPORT_SEND_QUEUE) {
        MlxrSendOutcome o;
        int sent = 0;
        MlxrSendResult res = mlxr_report_queue_send(&d, &o, &sent);
        sendDone(&r, &o, res);
        refreshQueued(&d);
    }
    else if (buildNow(&d, err, sizeof err) != 0) {
        snprintf(r.message, sizeof r.message, "%s", err);
    }
    else if (g_job == XR_REPORT_PREVIEW) {
        char dir[700];
        mlxr_report_write_outgoing(&g_built, &d, dir, sizeof dir);
        r.preview = mlxr_report_preview(&g_built);
        r.logLines = (int)g_built.log_lines;
        r.vrtimingLines = (int)g_built.vrtiming_lines;
        snprintf(r.logName, sizeof r.logName, "%s", g_built.log_name);
        r.ok = r.preview != NULL;
    }
    else if (g_job == XR_REPORT_SEND) {
        MlxrSendOutcome o;
        MlxrSendResult res = mlxr_report_send(&g_built, &d, &o);
        sendDone(&r, &o, res);
        if (res != MLXR_SEND_NO_DSN) {
            // sent, queued or saved as a zip: the report is answered, the next one is new
            if (g_kind == REPORT_KIND_CRASH) {
                mlxr_crash_pending_done(NULL, "vr");
                mlxr_state_set(NULL, "dont-send", 0);
                atomic_store(&g_badge, 0);
            }
            if (res == MLXR_SEND_OK || res == MLXR_SEND_ALREADY) mlxr_report_clear_outgoing(&d);
            mlxr_report_free(&g_built);
            g_builtValid = 0;
            xrReportForget();
        }
        refreshQueued(&d);
    }
    else {
        char path[700];
        if (mlxr_report_save(&g_built, &d, path, sizeof path, err, sizeof err) == 0) {
            r.ok = 1;
            snprintf(r.message, sizeof r.message, "%s", path);
            if (g_kind == REPORT_KIND_CRASH) {
                mlxr_crash_pending_done(NULL, "vr");
                mlxr_state_set(NULL, "dont-send", 0);
                atomic_store(&g_badge, 0);
            }
        }
        else snprintf(r.message, sizeof r.message, "%s", err);
    }
    pthread_mutex_lock(&g_lock);
    g_result = r;
    pthread_mutex_unlock(&g_lock);
    atomic_store(&g_state, 2);
    return NULL;
}

int xrReportStart(int job, int kind, const char* note, const XrReportChoice* choice, const char* reportDir) {
    int expected = 0;
    if (!atomic_compare_exchange_strong(&g_state, &expected, 1)) return 0;
    g_job = job;
    g_kind = kind;
    free(g_note);
    g_note = strdup(note ? note : "");
    snprintf(g_area, sizeof g_area, "%s", choice && choice->area ? choice->area : "");
    snprintf(g_during, sizeof g_during, "%s", choice && choice->during ? choice->during : "");
    free(g_settingsNow);
    g_settingsNow = NULL;
    free(g_perfNow);
    g_perfNow = NULL;
    if (kind == REPORT_KIND_PROBLEM) {
        if (g_settings) {
            char buf[2048] = "";
            g_settings(buf, sizeof buf);
            g_settingsNow = strdup(buf);
        }
        g_perfNow = perfText();
    }
    snprintf(g_dir, sizeof g_dir, "%s", reportDir ? reportDir : "");
    pthread_t t;
    if (!g_note || pthread_create(&t, NULL, worker, NULL) != 0) {
        memset(&g_result, 0, sizeof g_result);
        g_result.job = job;
        g_result.kind = kind;
        g_result.send = MLXR_SEND_OFFLINE;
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

int xrReportTakeOffer(char* reasonKey, size_t cap, int* count, long long* first) {
    if (g_offerChecked || !atomic_load(&g_focused)) return 0;
    g_offerChecked = 1;
    int inVr = 0;
    char key[32] = "";
    if (!mlxr_report_pending(NULL, "vr", &inVr, key, sizeof key, NULL, 0)) return 0;
    if (!inVr && g_launcherOffers) return 0;   // the flat window offers a crash from before VR
    if (mlxr_crash_offers_muted(NULL)) {
        atomic_store(&g_badge, 1);   // no offer: a quiet badge on the About tab
        return 0;
    }
    if (!mlxr_crash_offer(NULL, "vr")) return 0;   // offered twice already: dropped
    mlxr_report_pending_count(NULL, "vr", count, first);
    snprintf(reasonKey, cap, "%s", key);
    return 1;
}

int xrReportBadge(void) { return atomic_load(&g_badge); }

int xrReportWaiting(char* reasonKey, size_t cap, int* count, long long* first) {
    if (!atomic_load(&g_badge)) return 0;
    int inVr = 0;
    char key[32] = "";
    if (!mlxr_report_pending(NULL, "vr", &inVr, key, sizeof key, NULL, 0)) {
        atomic_store(&g_badge, 0);
        return 0;
    }
    mlxr_report_pending_count(NULL, "vr", count, first);
    snprintf(reasonKey, cap, "%s", key);
    return 1;
}

void xrReportDismissCrash(void) {
    mlxr_crash_pending_done(NULL, "vr");
    mlxr_state_set(NULL, "dont-send", mlxr_state_get(NULL, "dont-send") + 1);
    atomic_store(&g_badge, 0);
    MlxrReportDirs d;
    mlxr_report_dirs_from_env(&d);
    mlxr_report_clear_outgoing(&d);
    xrReportForget();
}

int xrReportQueued(void) {
    // a directory listing, at most every 10 s, and never while a job runs (it writes the queue)
    long long now = (long long)time(NULL);
    if ((atomic_load(&g_queued) < 0 || now - atomic_load(&g_queuedAt) >= 10) && atomic_load(&g_state) == 0) {
        MlxrReportDirs d;
        mlxr_report_dirs_from_env(&d);
        refreshQueued(&d);
    }
    int q = atomic_load(&g_queued);
    return q > 0 ? q : 0;
}

int xrReportConsentShown(void) { return mlxr_state_get(NULL, "consent") != 0; }
void xrReportConsentDone(void) { mlxr_state_set(NULL, "consent", 1); }
