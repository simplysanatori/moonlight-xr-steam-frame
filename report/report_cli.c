// mlxr-cli report ...: the flat launcher's way to the reports (it runs these and shows what they print),
// the native bug report zip, and the tests' way in. GPLv3.
//   report status                      can_send=0|1
//   report pending vr|launcher         exit 0 and key=value lines when a crash report waits, else 1
//   report preview KIND [options]      what would be sent (also written to <reports>/outgoing)
//   report send KIND [options]         builds it and sends it; with --previewed, sends what preview wrote
//                                      (what the user saw); prints "sent <id>"
//   report save KIND [options]         prints "wrote <path>"
//   report discard vr|launcher         Don't Send: the waiting crash report goes
//   report envelope KIND [options]     the envelope Send would POST, on stdout; nothing is sent
//   report zip                         the masked bug report zip (tools/bug-report.sh's, natively)
//   report mask RAWDIR OUTDIR          masks every file of RAWDIR into OUTDIR, as the zip does (tests)
// KIND: problem, feature or crash. Options: --part vr|launcher, --note-file FILE (/dev/stdin works),
// --names a:b, --settings-file FILE, --previewed (send only).
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "collect.h"
#include "crash.h"
#include "report.h"
#include "report_cli.h"
#include "sentry.h"

static char* read_all(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, n = 0;
    char* b = malloc(cap);
    size_t r;
    while (b && (r = fread(b + n, 1, cap - n - 1, f)) > 0) {
        n += r;
        if (n + 1 >= cap) {
            char* nb = realloc(b, cap *= 2);
            if (!nb) { free(b); b = NULL; }
            else b = nb;
        }
    }
    fclose(f);
    if (b) b[n] = 0;
    return b;
}

static int kind_of(const char* s, MlxrReportKind* k) {
    if (!strcmp(s, "problem")) *k = MLXR_REPORT_PROBLEM;
    else if (!strcmp(s, "feature")) *k = MLXR_REPORT_FEATURE;
    else if (!strcmp(s, "crash")) *k = MLXR_REPORT_CRASH;
    else return -1;
    return 0;
}

typedef struct {
    MlxrReportKind kind;
    char part[16];
    char* note;
    char* settings;
    const char* names;
    int previewed;
} Opts;

static int parse_opts(int argc, char** argv, Opts* o) {
    memset(o, 0, sizeof *o);
    if (argc < 1 || kind_of(argv[0], &o->kind) != 0) return -1;
    snprintf(o->part, sizeof o->part, "vr");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--part") && i + 1 < argc) snprintf(o->part, sizeof o->part, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--note-file") && i + 1 < argc) o->note = read_all(argv[++i]);
        else if (!strcmp(argv[i], "--settings-file") && i + 1 < argc) o->settings = read_all(argv[++i]);
        else if (!strcmp(argv[i], "--names") && i + 1 < argc) o->names = argv[++i];
        else if (!strcmp(argv[i], "--previewed")) o->previewed = 1;
        else return -1;
    }
    if (o->note) {   // the dialog's text ends with what the user typed: no trailing new lines
        size_t n = strlen(o->note);
        while (n > 0 && (o->note[n - 1] == '\n' || o->note[n - 1] == '\r')) o->note[--n] = 0;
    }
    return strcmp(o->part, "vr") && strcmp(o->part, "launcher") ? -1 : 0;
}

static int build(const Opts* o, const MlxrReportDirs* d, MlxrReport* r) {
    MlxrReportRequest rq = { o->kind, o->note, o->part, o->settings, o->names, NULL };
    char err[256];
    if (mlxr_report_build(&rq, d, r, err, sizeof err) != 0) {
        fprintf(stderr, "report: %s\n", err);
        return -1;
    }
    return 0;
}

// The report preview wrote, read back, so Send sends exactly what was shown
static int load_outgoing(const Opts* o, const MlxrReportDirs* d, MlxrReport* r) {
    memset(r, 0, sizeof *r);
    char p[900];
    snprintf(p, sizeof p, "%s/outgoing/event.json", d->out_dir);
    r->event_json = read_all(p);
    if (!r->event_json) return -1;
    const char* id = strstr(r->event_json, "\"event_id\":\"");
    if (!id || strlen(id) < 12 + 32) { mlxr_report_free(r); return -1; }
    memcpy(r->event_id, id + 12, 32);
    r->event_id[32] = 0;
    const char* kind = strstr(r->event_json, "\"report\":\"");
    const char* want = o->kind == MLXR_REPORT_CRASH ? "crash" : o->kind == MLXR_REPORT_FEATURE ? "feature" : "problem";
    if (!kind || strncmp(kind + 10, want, strlen(want)) != 0) { mlxr_report_free(r); return -1; }
    r->kind = o->kind;
    snprintf(r->part, sizeof r->part, "%s", o->part);
    mlxr_report_version(r->version, sizeof r->version);
    snprintf(p, sizeof p, "%s/outgoing/report.txt", d->out_dir);
    r->report_txt = read_all(p);
    if (!r->report_txt) r->report_txt = strdup("");
    static const char* const LOGS[] = { "moonlight.log", "moonlight-launcher.log" };
    for (int i = 0; i < 2 && !r->log_txt; i++) {
        snprintf(p, sizeof p, "%s/outgoing/%s", d->out_dir, LOGS[i]);
        r->log_txt = read_all(p);
        if (r->log_txt) snprintf(r->log_name, sizeof r->log_name, "%s", LOGS[i]);
    }
    snprintf(p, sizeof p, "%s/outgoing/vrtiming.log", d->out_dir);
    r->vrtiming_txt = read_all(p);
    return 0;
}

static int cmd_mask(const char* rawdir, const char* outdir, const MlxrReportDirs* d) {
    DIR* dd = opendir(rawdir);
    if (!dd) return fprintf(stderr, "cannot read %s\n", rawdir), 1;
    char* names[64];
    int n = 0;
    struct dirent* e;
    while ((e = readdir(dd)) != NULL && n < 64)
        if (e->d_name[0] != '.') names[n++] = strdup(e->d_name);
    closedir(dd);
    for (int i = 0; i < n; i++)
        for (int k = i + 1; k < n; k++)
            if (strcmp(names[k], names[i]) < 0) { char* t = names[i]; names[i] = names[k]; names[k] = t; }
    char* texts[64];
    for (int i = 0; i < n; i++) {
        char p[900];
        snprintf(p, sizeof p, "%s/%s", rawdir, names[i]);
        texts[i] = mlxr_read_head(p, (size_t)1 << 30);
        if (!texts[i]) texts[i] = strdup("");
    }
    MlxrMasker* m = mlxr_machine_masker(d, NULL, 2);
    int rc = m && mlxr_mask_files(m, texts, n) == 0 ? 0 : 1;
    mlxr_masker_free(m);
    mkdir(outdir, 0755);
    for (int i = 0; i < n; i++) {
        char p[900];
        snprintf(p, sizeof p, "%s/%s", outdir, names[i]);
        FILE* f = rc == 0 ? fopen(p, "wb") : NULL;
        if (f) {
            fputs(texts[i], f);
            fclose(f);
        }
        free(texts[i]);
        free(names[i]);
    }
    return rc;
}

int mlxr_report_cli(int argc, char** argv) {
    MlxrReportDirs d;
    mlxr_report_dirs_from_env(&d);
    if (argc < 1) goto usage;
    const char* sub = argv[0];
    if (!strcmp(sub, "status")) {
        printf("can_send=%d\n", mlxr_report_can_send());
        return 0;
    }
    if (!strcmp(sub, "pending") && argc >= 2) {
        int in_vr = 0;
        char key[32], reason[160];
        if (!mlxr_report_pending(NULL, argv[1], &in_vr, key, sizeof key, reason, sizeof reason)) return 1;
        printf("part=%s\nin_vr=%d\nreason_key=%s\nreason=%s\ncan_send=%d\n", argv[1], in_vr, key, reason, mlxr_report_can_send());
        return 0;
    }
    if (!strcmp(sub, "discard") && argc >= 2) {
        mlxr_crash_pending_done(NULL, argv[1]);
        mlxr_report_clear_outgoing(&d);
        return 0;
    }
    if (!strcmp(sub, "zip")) {
        char path[900], err[300];
        if (mlxr_bugzip_make(&d, path, sizeof path, err, sizeof err) != 0) {
            fprintf(stderr, "%s\n", err);
            return 1;
        }
        printf("wrote %s\n", path);
        printf("Look inside before you share it. Nothing was sent anywhere.\n");
        return 0;
    }
    if (!strcmp(sub, "mask") && argc >= 3) return cmd_mask(argv[1], argv[2], &d);
    if (!strcmp(sub, "preview") || !strcmp(sub, "send") || !strcmp(sub, "save") || !strcmp(sub, "envelope")) {
        Opts o;
        if (parse_opts(argc - 1, argv + 1, &o) != 0) goto usage;
        MlxrReport r;
        int rc = 1;
        if (!strcmp(sub, "send") && o.previewed && load_outgoing(&o, &d, &r) == 0) {
            // what preview showed
        }
        else if (build(&o, &d, &r) != 0) {
            free(o.note);
            free(o.settings);
            return 1;
        }
        char err[300], path[900];
        if (!strcmp(sub, "preview")) {
            char* pv = mlxr_report_preview(&r);
            mlxr_report_write_outgoing(&r, &d, path, sizeof path);
            fputs(pv, stdout);
            free(pv);
            rc = 0;
        }
        else if (!strcmp(sub, "envelope")) {
            MlxrAttachment a[3];
            int n = 0;
            if (r.kind != MLXR_REPORT_FEATURE) {
                a[n++] = (MlxrAttachment){ "report.txt", "text/plain", r.report_txt, strlen(r.report_txt) };
                if (r.log_txt) a[n++] = (MlxrAttachment){ r.log_name, "text/plain", r.log_txt, strlen(r.log_txt) };
                if (r.vrtiming_txt) a[n++] = (MlxrAttachment){ "vrtiming.log", "text/plain", r.vrtiming_txt, strlen(r.vrtiming_txt) };
            }
            size_t len = 0;
            char* env = mlxr_envelope_build(r.event_id, r.event_json, a, n, &len);
            if (env) {
                fwrite(env, 1, len, stdout);
                rc = 0;
            }
            free(env);
        }
        else if (!strcmp(sub, "save")) {
            if (mlxr_report_save(&r, &d, path, sizeof path, err, sizeof err) == 0) {
                printf("wrote %s\n", path);
                rc = 0;
                if (o.kind == MLXR_REPORT_CRASH) mlxr_crash_pending_done(NULL, o.part);
            }
            else fprintf(stderr, "%s\n", err);
        }
        else {
            if (mlxr_report_send(&r, err, sizeof err) == 0) {
                printf("sent %s\n", r.event_id);
                rc = 0;
                if (o.kind == MLXR_REPORT_CRASH) mlxr_crash_pending_done(NULL, o.part);
                mlxr_report_clear_outgoing(&d);
            }
            else fprintf(stderr, "%s\n", err);
        }
        mlxr_report_free(&r);
        free(o.note);
        free(o.settings);
        return rc;
    }
usage:
    fprintf(stderr,
            "usage: mlxr-cli report status | pending vr|launcher | discard vr|launcher | zip | mask RAWDIR OUTDIR\n"
            "       mlxr-cli report preview|send|save|envelope problem|feature|crash [--part vr|launcher] [--note-file F]\n"
            "                 [--settings-file F] [--names a:b] [--previewed]\n");
    return 2;
}
