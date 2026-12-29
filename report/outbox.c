// Sending, and what happens when it cannot (report.h, "sending"). Only ever called on a press. GPLv3.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "report.h"

#define SEND_GAP_S 30
#define SENDS_A_DAY 10
#define QUEUE_MAX 5
#define QUEUE_DAYS 7

int mlxr_report_write_text(const char* path, const char* text);   // report.c

static const char* kind_word(MlxrReportKind k) {
    return k == MLXR_REPORT_CRASH ? "crash" : k == MLXR_REPORT_FEATURE ? "feature" : "problem";
}

static char* read_file(const char* path, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 65536, n = 0;
    char* b = malloc(cap);
    while (b) {
        if (n + 4096 > cap) {
            char* nb = realloc(b, cap *= 2);
            if (!nb) { free(b); b = NULL; break; }
            b = nb;
        }
        size_t r = fread(b + n, 1, cap - n - 1, f);
        n += r;
        if (r == 0) break;
    }
    fclose(f);
    if (!b) return NULL;
    b[n] = 0;
    if (len) *len = n;
    return b;
}

// ---- reports/sent.log: "<time> <kind> <event id> <hash>", one line a report sent -----------------

typedef struct {
    long long last;          // the newest send
    int today;               // sends in the last 24 h
    long long oldest_today;  // the oldest of them
} Sends;

static void sent_path(const MlxrReportDirs* d, char* p, size_t cap) { snprintf(p, cap, "%s/sent.log", d->out_dir); }

// The sends so far; with hash, its event ID into id when it was sent before (1)
static int sent_scan(const MlxrReportDirs* d, const char* hash, char* id, Sends* s) {
    memset(s, 0, sizeof *s);
    char p[700];
    sent_path(d, p, sizeof p);
    FILE* f = fopen(p, "r");
    if (!f) return 0;
    char line[256];
    int found = 0;
    long long now = (long long)time(NULL);
    while (fgets(line, sizeof line, f)) {
        long long t = 0;
        char kind[16], eid[40], h[24];
        if (sscanf(line, "%lld %15s %39s %23s", &t, kind, eid, h) != 4) continue;
        if (t > s->last) s->last = t;
        if (now - t < 24 * 3600) {
            if (!s->today || t < s->oldest_today) s->oldest_today = t;
            s->today++;
        }
        if (hash && !strcmp(h, hash)) {
            found = 1;
            if (id) snprintf(id, 33, "%s", eid);
        }
    }
    fclose(f);
    return found;
}

static void sent_add(const MlxrReportDirs* d, const char* kind, const char* id, const char* hash) {
    mkdir(d->out_dir, 0755);
    char p[700];
    sent_path(d, p, sizeof p);
    FILE* f = fopen(p, "a");
    if (!f) return;
    fprintf(f, "%lld %s %s %s\n", (long long)time(NULL), kind, id, hash);
    fclose(f);
}

// Our own limits: 0, or the minutes to wait
static int local_wait_minutes(const Sends* s) {
    long long now = (long long)time(NULL);
    if (s->last > 0 && now - s->last < SEND_GAP_S) return 1;
    if (s->today >= SENDS_A_DAY) {
        long long left = s->oldest_today + 24 * 3600 - now;
        return (int)((left + 59) / 60);
    }
    return 0;
}

// ---- reports/outgoing/queue/<event id>/ ------------------------------------------------------------

static void queue_dir(const MlxrReportDirs* d, char* p, size_t cap) { snprintf(p, cap, "%s/outgoing/queue", d->out_dir); }

static void rm_tree(const char* dir) {
    DIR* dd = opendir(dir);
    if (!dd) return;
    struct dirent* e;
    while ((e = readdir(dd)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[1100];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        unlink(p);
    }
    closedir(dd);
    rmdir(dir);
}

typedef struct {
    char id[40];
    long long created;
} Item;

// The items, oldest first; those older than a week go
static int queue_list(const MlxrReportDirs* d, Item* items, int cap) {
    char q[700];
    queue_dir(d, q, sizeof q);
    DIR* dd = opendir(q);
    if (!dd) return 0;
    int n = 0;
    struct dirent* e;
    long long now = (long long)time(NULL);
    while ((e = readdir(dd)) != NULL) {
        if (e->d_name[0] == '.' || strlen(e->d_name) != 32) continue;
        char p[800];
        snprintf(p, sizeof p, "%s/%s", q, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (now - (long long)st.st_mtime > QUEUE_DAYS * 24 * 3600) {
            rm_tree(p);
            continue;
        }
        if (n < cap) {
            snprintf(items[n].id, sizeof items[n].id, "%s", e->d_name);
            items[n].created = (long long)st.st_mtime;
            n++;
        }
    }
    closedir(dd);
    for (int i = 0; i < n; i++)
        for (int k = i + 1; k < n; k++)
            if (items[k].created < items[i].created) { Item t = items[i]; items[i] = items[k]; items[k] = t; }
    return n;
}

int mlxr_report_queue_count(const MlxrReportDirs* d) {
    Item items[64];
    return queue_list(d, items, 64);
}

static int queue_add(const MlxrReportDirs* d, const MlxrReport* r, const char* env, size_t len, char* where, size_t cap) {
    Item items[64];
    int n = queue_list(d, items, 64);
    char q[700], dir[800], p[900];
    queue_dir(d, q, sizeof q);
    snprintf(dir, sizeof dir, "%s/%s", q, r->event_id);
    struct stat st;
    if (stat(dir, &st) != 0) {
        for (int i = 0; n - i >= QUEUE_MAX; i++) {   // five at most: the oldest go
            snprintf(p, sizeof p, "%s/%s", q, items[i].id);
            rm_tree(p);
        }
    }
    char o[700];
    snprintf(o, sizeof o, "%s/outgoing", d->out_dir);
    mkdir(d->out_dir, 0755);
    mkdir(o, 0700);
    mkdir(q, 0700);
    mkdir(dir, 0700);
    snprintf(where, cap, "%s", dir);
    snprintf(p, sizeof p, "%s/envelope", dir);
    FILE* f = fopen(p, "wb");
    if (!f) return -1;
    int ok = fwrite(env, 1, len, f) == len;
    if (fclose(f) != 0 || !ok) {   // the disk is full: part of an envelope is no report
        unlink(p);
        return -1;
    }
    snprintf(p, sizeof p, "%s/meta", dir);
    char meta[256];
    snprintf(meta, sizeof meta, "kind=%s\nhash=%s\nversion=%s\n", kind_word(r->kind), r->note_hash, r->version);
    int rc = mlxr_report_write_text(p, meta);
    if (r->report_txt) {
        snprintf(p, sizeof p, "%s/report.txt", dir);
        rc |= mlxr_report_write_text(p, r->report_txt);
    }
    if (r->log_txt) {
        snprintf(p, sizeof p, "%s/%s", dir, r->log_name);
        rc |= mlxr_report_write_text(p, r->log_txt);
    }
    if (r->vrtiming_txt) {
        snprintf(p, sizeof p, "%s/vrtiming.log", dir);
        rc |= mlxr_report_write_text(p, r->vrtiming_txt);
    }
    return rc;
}

static void meta_value(const char* meta, const char* key, char* out, size_t cap) {
    out[0] = 0;
    size_t kl = strlen(key);
    for (const char* p = meta; p && *p;) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            size_t n = strcspn(p + kl + 1, "\n");
            snprintf(out, cap, "%.*s", (int)(n < cap - 1 ? n : cap - 1), p + kl + 1);
            return;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
}

// A queued report Sentry would not take: its files as a zip for a GitHub issue
static int queue_to_zip(const MlxrReportDirs* d, const char* dir, const char* kind, char* path, size_t cap) {
    static const char* const FILES[] = { "report.txt", "moonlight.log", "moonlight-launcher.log", "vrtiming.log" };
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    snprintf(path, cap, "%s/mlxr-%s-%s.zip", d->out_dir, kind, stamp);
    char names[4][160];
    const char* np[4];
    char* data[4];
    size_t sizes[4];
    int n = 0;
    for (int i = 0; i < 4; i++) {
        char p[900];
        snprintf(p, sizeof p, "%s/%s", dir, FILES[i]);
        size_t len = 0;
        char* b = read_file(p, &len);
        if (!b) continue;
        snprintf(names[n], sizeof names[n], "mlxr-%s-%s/%s", kind, stamp, FILES[i]);
        np[n] = names[n];
        data[n] = b;
        sizes[n] = len;
        n++;
    }
    int rc = n > 0 ? mlxr_zip_write(path, np, data, sizes, n) : -1;
    for (int i = 0; i < n; i++) free(data[i]);
    return rc;
}

static void fill_ref(MlxrSendOutcome* out, const char* id) {
    snprintf(out->event_id, sizeof out->event_id, "%s", id);
    snprintf(out->ref, sizeof out->ref, "%.8s", id);
}

// ---- sending ------------------------------------------------------------------------------------------

MlxrSendResult mlxr_report_send(const MlxrReport* r, const MlxrReportDirs* d, MlxrSendOutcome* out) {
    memset(out, 0, sizeof *out);
    fill_ref(out, r->event_id);
    if (!mlxr_report_can_send()) {
        snprintf(out->log, sizeof out->log, "this build has no DSN: Save only");
        return out->result = MLXR_SEND_NO_DSN;
    }
    Sends s;
    char before[40] = "";
    if (sent_scan(d, r->note_hash, before, &s)) {
        fill_ref(out, before);
        snprintf(out->log, sizeof out->log, "the same report was sent before (%s)", before);
        return out->result = MLXR_SEND_ALREADY;
    }
    MlxrAttachment a[3];
    int n = 0;
    if (r->kind != MLXR_REPORT_FEATURE) {
        a[n++] = (MlxrAttachment){ "report.txt", "text/plain", r->report_txt, strlen(r->report_txt) };
        if (r->log_txt) a[n++] = (MlxrAttachment){ r->log_name, "text/plain", r->log_txt, strlen(r->log_txt) };
        if (r->vrtiming_txt) a[n++] = (MlxrAttachment){ "vrtiming.log", "text/plain", r->vrtiming_txt, strlen(r->vrtiming_txt) };
    }
    size_t len = 0;
    char* env = mlxr_envelope_build(r->event_id, r->event_json, a, n, &len);
    if (!env) {
        snprintf(out->log, sizeof out->log, "out of memory");
        return out->result = MLXR_SEND_OFFLINE;
    }
    MlxrSendResult res;
    int wait = local_wait_minutes(&s);
    MlxrSendInfo info;
    memset(&info, 0, sizeof info);
    if (wait > 0) {
        res = MLXR_SEND_RATE_LIMITED;
        snprintf(info.why, sizeof info.why, "our own limit: one send in %d s, %d a day", SEND_GAP_S, SENDS_A_DAY);
        info.retry_after = wait * 60L;
    }
    else res = mlxr_envelope_send(mlxr_sentry_dsn(), r->version, env, len, &info);
    snprintf(out->log, sizeof out->log, "%s", info.why);
    if (res == MLXR_SEND_OK) {
        sent_add(d, kind_word(r->kind), r->event_id, r->note_hash);
        char q[700], dir[800];
        queue_dir(d, q, sizeof q);
        snprintf(dir, sizeof dir, "%s/%s", q, r->event_id);
        rm_tree(dir);
    }
    else if (res == MLXR_SEND_REJECTED) {
        char err[200];
        if (mlxr_report_save(r, d, out->saved, sizeof out->saved, err, sizeof err) != 0) out->saved[0] = 0;
    }
    else {
        if (res == MLXR_SEND_RATE_LIMITED) out->wait_minutes = (int)((info.retry_after + 59) / 60);
        if (queue_add(d, r, env, len, out->saved, sizeof out->saved) != 0) out->saved[0] = 0;
    }
    free(env);
    return out->result = res;
}

MlxrSendResult mlxr_report_queue_send(const MlxrReportDirs* d, MlxrSendOutcome* out, int* sent) {
    memset(out, 0, sizeof *out);
    if (sent) *sent = 0;
    if (!mlxr_report_can_send()) return out->result = MLXR_SEND_NO_DSN;
    Item items[64];
    int n = queue_list(d, items, 64);
    char q[700];
    queue_dir(d, q, sizeof q);
    MlxrSendResult res = MLXR_SEND_OK;
    char went[40] = "";   // the last one sent
    char had[40] = "";    // or, with none sent now, the last that had gone already
    int unread = 0;
    for (int i = 0; i < n; i++) {
        char dir[800], p[900];
        snprintf(dir, sizeof dir, "%s/%s", q, items[i].id);
        snprintf(p, sizeof p, "%s/meta", dir);
        char* meta = read_file(p, NULL);
        char kind[16], hash[24], version[64];
        meta_value(meta ? meta : "", "kind", kind, sizeof kind);
        meta_value(meta ? meta : "", "hash", hash, sizeof hash);
        meta_value(meta ? meta : "", "version", version, sizeof version);
        free(meta);
        fill_ref(out, items[i].id);
        Sends s;
        char before[40] = "";
        if (sent_scan(d, hash, before, &s)) {   // it went after all
            snprintf(had, sizeof had, "%s", before);
            fill_ref(out, before);
            rm_tree(dir);
            continue;
        }
        snprintf(p, sizeof p, "%s/envelope", dir);
        size_t len = 0;
        char* env = read_file(p, &len);
        if (!env || len == 0) {   // nothing of it can be sent, now or after the wait
            free(env);
            unread++;
            rm_tree(dir);
            continue;
        }
        int wait = local_wait_minutes(&s);
        if (wait > 0) {
            free(env);
            snprintf(out->log, sizeof out->log, "our own limit: one send in %d s, %d a day", SEND_GAP_S, SENDS_A_DAY);
            if (went[0]) {   // this press did send: that is its answer, the rest wait for the next one
                fill_ref(out, went);
                return out->result = MLXR_SEND_OK;
            }
            out->wait_minutes = wait;
            return out->result = MLXR_SEND_RATE_LIMITED;
        }
        MlxrSendInfo info;
        res = mlxr_envelope_send(mlxr_sentry_dsn(), version, env, len, &info);
        free(env);
        snprintf(out->log, sizeof out->log, "%s", info.why);
        if (res == MLXR_SEND_OK) {
            sent_add(d, kind[0] ? kind : "problem", items[i].id, hash[0] ? hash : items[i].id);
            rm_tree(dir);
            if (sent) (*sent)++;
            snprintf(went, sizeof went, "%s", items[i].id);
        }
        else if (res == MLXR_SEND_REJECTED) {
            if (queue_to_zip(d, dir, kind[0] ? kind : "problem", out->saved, sizeof out->saved) != 0) out->saved[0] = 0;
            rm_tree(dir);
        }
        else {
            if (res == MLXR_SEND_RATE_LIMITED) out->wait_minutes = (int)((info.retry_after + 59) / 60);
            snprintf(out->saved, sizeof out->saved, "%s", dir);
            return out->result = res;
        }
    }
    if (went[0] && res == MLXR_SEND_OK) fill_ref(out, went);   // not that of one dropped after it
    else if (unread && res == MLXR_SEND_OK) {
        fill_ref(out, had);
        snprintf(out->log, sizeof out->log, "%d saved report(s) without a readable envelope dropped", unread);
        if (!had[0]) res = MLXR_SEND_UNREADABLE;
    }
    return out->result = res;
}
