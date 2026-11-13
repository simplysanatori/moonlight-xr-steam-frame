// See report.h. GPLv3.
#define _GNU_SOURCE
#include "report.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "crash.h"
#include "elfid.h"
#include "sentry.h"

#ifndef MLXR_SENTRY_ENVIRONMENT
#define MLXR_SENTRY_ENVIRONMENT "release"
#endif

typedef struct {
    char* p;
    size_t n, cap;
} Str;
static void sput(Str* s, const char* t, size_t n) {
    if (s->n + n + 1 > s->cap) {
        size_t c = s->cap ? s->cap : 1024;
        while (c < s->n + n + 1) c *= 2;
        char* q = realloc(s->p, c);
        if (!q) return;
        s->p = q;
        s->cap = c;
    }
    memcpy(s->p + s->n, t, n);
    s->n += n;
    s->p[s->n] = 0;
}
static void sputs(Str* s, const char* t) { sput(s, t, strlen(t)); }
static void sfmt(Str* s, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void sfmt(Str* s, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char* b = NULL;
    int n = vasprintf(&b, fmt, ap);
    va_end(ap);
    if (n > 0 && b) sput(s, b, (size_t)n);
    free(b);
}
static char* sdone(Str* s) { return s->p ? s->p : strdup(""); }

int mlxr_report_can_send(void) {
    MlxrDsn d;
    return mlxr_dsn_parse(mlxr_sentry_dsn(), &d) == 0;
}

const char* mlxr_signal_name(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    case SIGABRT: return "SIGABRT";
    case SIGTRAP: return "SIGTRAP";
    case SIGSYS: return "SIGSYS";
    case SIGKILL: return "SIGKILL";
    case SIGTERM: return "SIGTERM";
    case SIGINT: return "SIGINT";
    case SIGHUP: return "SIGHUP";
    default: return NULL;
    }
}
static void signal_text(int sig, char* out, size_t cap) {
    const char* n = mlxr_signal_name(sig);
    if (n) snprintf(out, cap, "%s", n);
    else snprintf(out, cap, "signal %d", sig);
}

// ---- the pending crash ---------------------------------------------------------------------------

int mlxr_report_parse_pending(const char* text, MlxrLastRun* r) {
    memset(r, 0, sizeof *r);
    r->log_end = -1;
    const char* p = text;
    size_t sl = 0;
    while (p && *p) {
        const char* e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == 5 && strncmp(p, "maps:", 5) == 0) {
            r->maps = e ? e + 1 : p + n;
            break;
        }
        const char* eq = memchr(p, '=', n);
        if (eq) {
            size_t kl = (size_t)(eq - p), vl = n - kl - 1;
            char key[32], val[2048];
            snprintf(key, sizeof key, "%.*s", (int)(kl < 31 ? kl : 31), p);
            snprintf(val, sizeof val, "%.*s", (int)(vl < sizeof val - 1 ? vl : sizeof val - 1), eq + 1);
            if (!strcmp(key, "signal")) r->signal = atoi(val);
            else if (!strcmp(key, "code")) r->code = atoi(val);
            else if (!strcmp(key, "addr")) r->addr = strtoull(val, NULL, 0);
            else if (!strcmp(key, "pc")) r->pc = strtoull(val, NULL, 0);
            else if (!strcmp(key, "thread")) snprintf(r->thread, sizeof r->thread, "%s", val);
            else if (!strcmp(key, "in_vr")) r->in_vr = atoi(val);
            else if (!strcmp(key, "oom_killed")) r->oom_killed = atoi(val);
            else if (!strcmp(key, "ended_signal")) r->ended_signal = atoi(val);
            else if (!strcmp(key, "started")) r->started = atoll(val);
            else if (!strcmp(key, "crashed_at")) r->crashed_at = atoll(val);
            else if (!strcmp(key, "log_end")) r->log_end = atoll(val);
            else if (!strcmp(key, "version")) snprintf(r->version, sizeof r->version, "%s", val);
            else if (!strcmp(key, "exe")) snprintf(r->exe, sizeof r->exe, "%s", val);
            else if (!strcmp(key, "build_id")) snprintf(r->build_id, sizeof r->build_id, "%s", val);
            else if (!strcmp(key, "cause")) snprintf(r->cause, sizeof r->cause, "%s", val);
            else if (!strcmp(key, "detail")) snprintf(r->detail, sizeof r->detail, "%s", val);
            else if (!strcmp(key, "log_path")) snprintf(r->log_path, sizeof r->log_path, "%s", val);
            else if (!strcmp(key, "setting") && sl + strlen(val) + 2 < sizeof r->settings) {
                sl += (size_t)snprintf(r->settings + sl, sizeof r->settings - sl, "%s\n", val);
            }
            else if (!strcmp(key, "frames")) {
                char* s = val;
                while (*s && r->nframes < 64) {
                    char* end;
                    unsigned long long v = strtoull(s, &end, 0);
                    if (end == s) break;
                    r->frames[r->nframes++] = v;
                    s = end;
                }
            }
        }
        if (!e) break;
        p = e + 1;
    }
    return 0;
}

void mlxr_report_classify(const MlxrLastRun* r, char* key, size_t kcap, char* words, size_t wcap) {
    char sig[32];
    if (!strcmp(r->cause, "device-lost")) {
        snprintf(key, kcap, "device-lost");
        snprintf(words, wcap, "The Graphics Driver Stopped Responding");
    }
    else if (r->signal > 0) {
        signal_text(r->signal, sig, sizeof sig);
        snprintf(key, kcap, "crashed");
        snprintf(words, wcap, "Moonlight XR Crashed (%s)", sig);
    }
    else if (r->oom_killed) {
        snprintf(key, kcap, "out-of-memory");
        snprintf(words, wcap, "Moonlight XR Ran Out of Memory");
    }
    else if (r->ended_signal > 0) {
        signal_text(r->ended_signal, sig, sizeof sig);
        snprintf(key, kcap, "killed");
        snprintf(words, wcap, "Moonlight XR Was Stopped (%s)", sig);
    }
    else {
        snprintf(key, kcap, "unexpected");
        snprintf(words, wcap, "Moonlight XR Closed Unexpectedly");
    }
}

static char* slurp(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    Str s = {0};
    char b[65536];
    size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0) sput(&s, b, r);
    fclose(f);
    return sdone(&s);
}

int mlxr_report_pending(const char* crash_dir, const char* part, int* in_vr, char* key, size_t kcap, char* reason, size_t rcap) {
    char p[600];
    mlxr_crash_pending_path(crash_dir, part, p, sizeof p);
    char* t = slurp(p);
    if (!t) return 0;
    MlxrLastRun r;
    mlxr_report_parse_pending(t, &r);
    if (in_vr) *in_vr = r.in_vr;
    char k[24], w[128];
    mlxr_report_classify(&r, k, sizeof k, w, sizeof w);
    if (key) snprintf(key, kcap, "%s", k);
    if (reason) snprintf(reason, rcap, "%s", w);
    free(t);
    return 1;
}

// ---- modules and frames --------------------------------------------------------------------------

typedef struct {
    char path[512];
    unsigned long long base, end;
    char build_id[130];
} Module;
typedef struct {
    unsigned long long start, end;
    int module;
} Range;

static int parse_maps(const char* maps, Module* mods, int mcap, Range* rng, int rcap, int* nr) {
    int nm = 0;
    *nr = 0;
    const char* p = maps;
    while (p && *p) {
        const char* e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char line[1024];
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
        unsigned long long s, en, off;
        char perms[8], dev[16];
        unsigned long inode;
        int pos = 0;
        if (sscanf(line, "%llx-%llx %7s %llx %15s %lu %n", &s, &en, perms, &off, dev, &inode, &pos) >= 6 && pos > 0 && inode != 0) {
            const char* path = line + pos;
            if (path[0] == '/' && strncmp(path, "/dev/", 5) != 0) {
                int m = -1;
                for (int i = 0; i < nm; i++) if (!strcmp(mods[i].path, path)) { m = i; break; }
                if (m < 0 && nm < mcap) {
                    m = nm++;
                    memset(&mods[m], 0, sizeof mods[m]);
                    snprintf(mods[m].path, sizeof mods[m].path, "%s", path);
                    mods[m].base = ~0ull;
                }
                if (m >= 0) {
                    if (off == 0 && s < mods[m].base) mods[m].base = s;
                    if (en > mods[m].end) mods[m].end = en;
                    if (*nr < rcap) rng[(*nr)++] = (Range){ s, en, m };
                }
            }
        }
        if (!e) break;
        p = e + 1;
    }
    for (int i = 0; i < nm; i++) if (mods[i].base == ~0ull) mods[i].base = 0;
    return nm;
}

static const char* base_name(const char* p) {
    const char* s = strrchr(p, '/');
    return s ? s + 1 : p;
}

typedef struct {
    unsigned long long addr;
    int module;
} Frame;

// The frames from the faulting one outward (the handler's own frames dropped)
static int crash_frames(const MlxrLastRun* r, const Range* rng, int nr, Frame* out, int cap) {
    int start = -1;
    for (int i = 0; i < r->nframes; i++) if (r->frames[i] == r->pc) { start = i; break; }
    int n = 0;
    if (start < 0) {
        if (r->pc && n < cap) out[n++].addr = r->pc;
        start = r->nframes > 2 ? 2 : r->nframes;
    }
    for (int i = start; i < r->nframes && n < cap; i++) out[n++].addr = r->frames[i];
    for (int i = 0; i < n; i++) {
        out[i].module = -1;
        for (int k = 0; k < nr; k++)
            if (out[i].addr >= rng[k].start && out[i].addr < rng[k].end) { out[i].module = rng[k].module; break; }
    }
    return n;
}

// a build id in groups of eight, which the masking leaves alone (it masks long hex runs)
static void grouped(const char* hex, char* out, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; hex[i] && o + 2 < cap; i++) {
        if (i && i % 8 == 0) out[o++] = ' ';
        out[o++] = hex[i];
    }
    out[o] = 0;
}

static const char* kind_key(MlxrReportKind k) {
    return k == MLXR_REPORT_CRASH ? "crash" : k == MLXR_REPORT_FEATURE ? "feature" : "problem";
}
static const char* part_words(const char* part) { return !strcmp(part, "launcher") ? "Flat window" : "VR client"; }

static void indent(Str* s, const char* text) {
    const char* p = text;
    while (*p) {
        const char* e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        sputs(s, "  ");
        sput(s, p, n);
        sputs(s, "\n");
        if (!e) break;
        p = e + 1;
    }
}

static void mask_one(MlxrMasker* m, char** t) {
    if (!*t) return;
    char* x = mlxr_mask_text(m, *t);
    if (!x) return;
    free(*t);
    *t = x;
}

int mlxr_report_build(const MlxrReportRequest* rq, const MlxrReportDirs* d, MlxrReport* out, char* err, size_t ecap) {
    memset(out, 0, sizeof *out);
    out->kind = rq->kind;
    snprintf(out->part, sizeof out->part, "%s", rq->part && *rq->part ? rq->part : "vr");
    mlxr_report_version(out->version, sizeof out->version);
    mlxr_event_id(out->event_id);
    const char* note = rq->note ? rq->note : "";
    if (rq->kind != MLXR_REPORT_CRASH && note[strspn(note, " \t\r\n")] == 0) {
        snprintf(err, ecap, rq->kind == MLXR_REPORT_FEATURE ? "a suggestion needs a few words" : "a report needs a note");
        return -1;
    }
    MlxrSysInfo si;
    mlxr_sysinfo(&si, d, 0);

    MlxrLastRun run;
    char* pending = NULL;
    memset(&run, 0, sizeof run);
    if (rq->kind == MLXR_REPORT_CRASH) {
        char p[600];
        mlxr_crash_pending_path(rq->crash_dir, out->part, p, sizeof p);
        pending = slurp(p);
        if (!pending) {
            snprintf(err, ecap, "no crash report is waiting");
            return -1;
        }
        mlxr_report_parse_pending(pending, &run);
        mlxr_report_classify(&run, out->reason_key, sizeof out->reason_key, out->reason, sizeof out->reason);
    }

    // the logs
    char* log = NULL;
    char* vrt = NULL;
    if (rq->kind != MLXR_REPORT_FEATURE) {
        char path[700];
        long long end = -1;
        if (rq->kind == MLXR_REPORT_CRASH && run.log_path[0]) {
            snprintf(path, sizeof path, "%s", run.log_path);
            end = run.log_end;
        }
        else if (!strcmp(out->part, "launcher")) snprintf(path, sizeof path, "%s/moonlight-launcher.log", d->log_dir);
        else snprintf(path, sizeof path, "%s/moonlight.log", d->log_dir);
        snprintf(out->log_name, sizeof out->log_name, "%s", strstr(base_name(path), "launcher") ? "moonlight-launcher.log" : "moonlight.log");
        log = mlxr_read_tail(path, MLXR_REPORT_LOG_LINES, end);
        snprintf(path, sizeof path, "%s/vrtiming.log", d->log_dir);
        vrt = mlxr_read_tail(path, MLXR_REPORT_VRTIMING_LINES, -1);
    }

    // report.txt
    Str t = {0};
    sfmt(&t, "Moonlight XR for Steam Frame %s\n", rq->kind == MLXR_REPORT_CRASH && run.version[0] ? run.version : out->version);
    sfmt(&t, "Report: %s\n", rq->kind == MLXR_REPORT_CRASH ? "Crash" : rq->kind == MLXR_REPORT_FEATURE ? "Suggest a Feature" : "Report a Problem");
    if (rq->kind == MLXR_REPORT_CRASH) {
        sfmt(&t, "Reason: %s\n", out->reason);
        if (run.detail[0]) sfmt(&t, "Detail: %s\n", run.detail);
    }
    if (rq->kind != MLXR_REPORT_FEATURE) sfmt(&t, "Part: %s\n", part_words(out->part));
    sfmt(&t, "SteamOS: %s, build %s\n", si.steamos_version, si.steamos_build);
    sfmt(&t, "SteamVR: %s\n", si.steamvr);
    if (rq->kind != MLXR_REPORT_FEATURE) {
        sfmt(&t, "GPU: %s\n", si.gpu[0] ? si.gpu : "not logged");
        sfmt(&t, "Driver: %s\n", si.mesa[0] ? si.mesa : "unknown");
        sfmt(&t, "Kernel: %s\n", si.kernel);
        sfmt(&t, "Display: %s\n", si.display[0] ? si.display : "not logged");
        const char* settings = rq->kind == MLXR_REPORT_CRASH ? run.settings : rq->settings;
        if (settings && settings[0]) {
            sputs(&t, "\nSettings:\n");
            indent(&t, settings);
        }
    }
    if (note[0]) {
        sputs(&t, rq->kind == MLXR_REPORT_FEATURE ? "\nSuggestion:\n" : "\nNote:\n");
        indent(&t, note);
    }

    Module* mods = calloc(256, sizeof(Module));
    Range* rng = calloc(1024, sizeof(Range));
    Frame frames[64];
    if (!mods || !rng) {
        free(mods);
        free(rng);
        free(log);
        free(vrt);
        free(pending);
        free(t.p);
        snprintf(err, ecap, "out of memory");
        return -1;
    }
    int nm = 0, nr = 0, nf = 0;
    if (rq->kind == MLXR_REPORT_CRASH && run.signal > 0) {
        if (run.maps) nm = parse_maps(run.maps, mods, 256, rng, 1024, &nr);
        nf = crash_frames(&run, rng, nr, frames, 64);
        for (int i = 0; i < nm; i++) {
            if (run.exe[0] && !strcmp(mods[i].path, run.exe) && run.build_id[0])
                snprintf(mods[i].build_id, sizeof mods[i].build_id, "%s", run.build_id);
            else if (mlxr_elf_build_id(mods[i].path, mods[i].build_id, sizeof mods[i].build_id) != 0)
                mods[i].build_id[0] = 0;
        }
        char sig[32];
        signal_text(run.signal, sig, sizeof sig);
        sputs(&t, "\nCrash:\n");
        sfmt(&t, "  %s (%d), code %d, at 0x%llx, thread %s\n", sig, run.signal, run.code, run.addr, run.thread[0] ? run.thread : "?");
        if (run.started && run.crashed_at >= run.started) {
            long long s = run.crashed_at - run.started;
            sfmt(&t, "  after %lld min %lld s\n", s / 60, s % 60);
        }
        for (int i = 0; i < nf; i++) {
            if (frames[i].module >= 0)
                sfmt(&t, "  #%-2d 0x%016llx %s + 0x%llx\n", i, frames[i].addr, base_name(mods[frames[i].module].path),
                     frames[i].addr - mods[frames[i].module].base);
            else sfmt(&t, "  #%-2d 0x%016llx ?\n", i, frames[i].addr);
        }
        int listed = 0;
        for (int k = 0; k < nm; k++) {
            int used = 0;
            for (int i = 0; i < nf; i++) if (frames[i].module == k) used = 1;
            if (!used) continue;
            if (!listed++) sputs(&t, "\nModules:\n");
            char g[160];
            grouped(mods[k].build_id[0] ? mods[k].build_id : "none", g, sizeof g);
            sfmt(&t, "  %s  build id %s\n", base_name(mods[k].path), g);
        }
    }
    char* report = sdone(&t);
    char* note_m = strdup(note);

    // masked, all with one masker so a token means the same thing in every file
    MlxrMasker* m = mlxr_machine_masker(d, rq->more_names, 1);
    if (!m || !report || !note_m) {
        mlxr_masker_free(m);
        free(report);
        free(note_m);
        free(log);
        free(vrt);
        free(pending);
        free(mods);
        free(rng);
        snprintf(err, ecap, "out of memory");
        return -1;
    }
    char* texts[4] = { report, log ? log : strdup(""), vrt ? vrt : strdup(""), note_m };
    int ok = mlxr_mask_files(m, texts, 4) == 0;
    // the module names the event carries, masked the same way
    char* modname[256] = {0};
    for (int k = 0; k < nm && ok; k++) {
        modname[k] = strdup(base_name(mods[k].path));
        mask_one(m, &modname[k]);
        if (modname[k]) mlxr_mask_learned(m, &modname[k]);
    }
    mlxr_masker_free(m);
    if (!ok) {
        for (int i = 0; i < 4; i++) free(texts[i]);
        for (int k = 0; k < nm; k++) free(modname[k]);
        free(pending);
        free(mods);
        free(rng);
        snprintf(err, ecap, "masking failed; nothing is sent");
        return -1;
    }
    out->report_txt = texts[0];
    out->log_txt = log ? texts[1] : NULL;
    if (!log) free(texts[1]);
    out->vrtiming_txt = vrt ? texts[2] : NULL;
    if (!vrt) free(texts[2]);
    out->note_masked = texts[3];
    out->log_lines = out->log_txt ? mlxr_count_lines(out->log_txt) : 0;
    out->vrtiming_lines = out->vrtiming_txt ? mlxr_count_lines(out->vrtiming_txt) : 0;

    // the event
    MlxrJson j = {0};
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "event_id", out->event_id);
    char num[64];
    snprintf(num, sizeof num, "%lld", (long long)time(NULL));
    mlxr_json_key(&j, "timestamp");
    mlxr_json_raw(&j, num);
    j.need_comma = 1;
    mlxr_json_kv(&j, "platform", "native");
    mlxr_json_kv(&j, "level", rq->kind == MLXR_REPORT_CRASH ? "fatal" : rq->kind == MLXR_REPORT_FEATURE ? "info" : "error");
    mlxr_json_kv(&j, "logger", "moonlight-xr.report");
    char rel[128];
    snprintf(rel, sizeof rel, "moonlight-xr-steam-frame@%s", rq->kind == MLXR_REPORT_CRASH && run.version[0] ? run.version : out->version);
    mlxr_json_kv(&j, "release", rel);
    mlxr_json_kv(&j, "environment", MLXR_SENTRY_ENVIRONMENT);
    {
        Str msg = {0};
        if (rq->kind == MLXR_REPORT_CRASH) sputs(&msg, out->reason);
        else sputs(&msg, rq->kind == MLXR_REPORT_FEATURE ? "Suggest a Feature: " : "Report a Problem: ");
        if (out->note_masked[0]) {
            if (rq->kind == MLXR_REPORT_CRASH) sputs(&msg, "\n\n");
            sputs(&msg, out->note_masked);
        }
        mlxr_json_key(&j, "message");
        mlxr_json_open(&j, '{');
        mlxr_json_kv(&j, "formatted", msg.p ? msg.p : "");
        mlxr_json_close(&j, '}');
        free(msg.p);
    }
    mlxr_json_key(&j, "tags");
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "report", kind_key(rq->kind));
    if (rq->kind != MLXR_REPORT_FEATURE) mlxr_json_kv(&j, "part", out->part);
    if (rq->kind == MLXR_REPORT_CRASH) mlxr_json_kv(&j, "reason", out->reason_key);
    mlxr_json_close(&j, '}');
    mlxr_json_key(&j, "contexts");
    mlxr_json_open(&j, '{');
    mlxr_json_key(&j, "os");
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "name", "SteamOS");
    mlxr_json_kv(&j, "version", si.steamos_version);
    mlxr_json_kv(&j, "build", si.steamos_build);
    mlxr_json_close(&j, '}');
    mlxr_json_key(&j, "device");
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "family", "Steam Frame");
    mlxr_json_close(&j, '}');
    mlxr_json_key(&j, "runtime");
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "name", "SteamVR");
    mlxr_json_kv(&j, "version", si.steamvr);
    mlxr_json_close(&j, '}');
    if (rq->kind != MLXR_REPORT_FEATURE) {
        mlxr_json_key(&j, "gpu");
        mlxr_json_open(&j, '{');
        mlxr_json_kv(&j, "name", si.gpu[0] ? si.gpu : "unknown");
        if (si.mesa[0]) mlxr_json_kv(&j, "version", si.mesa);
        mlxr_json_close(&j, '}');
    }
    mlxr_json_close(&j, '}');
    mlxr_json_key(&j, "sdk");
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "name", "moonlight-xr.report");
    mlxr_json_kv(&j, "version", out->version);
    mlxr_json_key(&j, "settings");
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "infer_ip", "never");
    mlxr_json_close(&j, '}');
    mlxr_json_close(&j, '}');
    if (rq->kind == MLXR_REPORT_CRASH && run.signal > 0) {
        char sig[32];
        signal_text(run.signal, sig, sizeof sig);
        mlxr_json_key(&j, "exception");
        mlxr_json_open(&j, '{');
        mlxr_json_key(&j, "values");
        mlxr_json_open(&j, '[');
        mlxr_json_item(&j);
        mlxr_json_open(&j, '{');
        mlxr_json_kv(&j, "type", sig);
        mlxr_json_kv(&j, "value", out->reason);
        mlxr_json_key(&j, "mechanism");
        mlxr_json_open(&j, '{');
        mlxr_json_kv(&j, "type", "signalhandler");
        mlxr_json_key(&j, "handled");
        mlxr_json_raw(&j, "false");
        j.need_comma = 1;
        mlxr_json_key(&j, "meta");
        mlxr_json_open(&j, '{');
        mlxr_json_key(&j, "signal");
        mlxr_json_open(&j, '{');
        snprintf(num, sizeof num, "%d", run.signal);
        mlxr_json_key(&j, "number");
        mlxr_json_raw(&j, num);
        j.need_comma = 1;
        snprintf(num, sizeof num, "%d", run.code);
        mlxr_json_key(&j, "code");
        mlxr_json_raw(&j, num);
        j.need_comma = 1;
        mlxr_json_kv(&j, "name", sig);
        mlxr_json_close(&j, '}');
        mlxr_json_close(&j, '}');
        mlxr_json_close(&j, '}');
        mlxr_json_key(&j, "stacktrace");
        mlxr_json_open(&j, '{');
        mlxr_json_kv(&j, "instruction_addr_adjustment", "all_but_first");
        mlxr_json_key(&j, "frames");
        mlxr_json_open(&j, '[');
        for (int i = nf - 1; i >= 0; i--) {   // Sentry wants the crashing frame last
            mlxr_json_item(&j);
            mlxr_json_open(&j, '{');
            snprintf(num, sizeof num, "0x%llx", frames[i].addr);
            mlxr_json_kv(&j, "instruction_addr", num);
            if (frames[i].module >= 0 && modname[frames[i].module]) mlxr_json_kv(&j, "package", modname[frames[i].module]);
            mlxr_json_close(&j, '}');
        }
        mlxr_json_close(&j, ']');
        mlxr_json_close(&j, '}');
        mlxr_json_close(&j, '}');
        mlxr_json_close(&j, ']');
        mlxr_json_close(&j, '}');
        mlxr_json_key(&j, "debug_meta");
        mlxr_json_open(&j, '{');
        mlxr_json_key(&j, "images");
        mlxr_json_open(&j, '[');
        for (int k = 0; k < nm; k++) {
            int used = 0;
            for (int i = 0; i < nf; i++) if (frames[i].module == k) used = 1;
            if (!used || !mods[k].build_id[0]) continue;
            char dbg[40];
            if (mlxr_debug_id(mods[k].build_id, dbg, sizeof dbg) != 0) continue;
            mlxr_json_item(&j);
            mlxr_json_open(&j, '{');
            mlxr_json_kv(&j, "type", "elf");
            mlxr_json_kv(&j, "code_file", modname[k] ? modname[k] : "?");
            mlxr_json_kv(&j, "debug_id", dbg);
            mlxr_json_kv(&j, "code_id", mods[k].build_id);
            snprintf(num, sizeof num, "0x%llx", mods[k].base);
            mlxr_json_kv(&j, "image_addr", num);
            snprintf(num, sizeof num, "%llu", mods[k].end - mods[k].base);
            mlxr_json_key(&j, "image_size");
            mlxr_json_raw(&j, num);
            j.need_comma = 1;
            mlxr_json_close(&j, '}');
        }
        mlxr_json_close(&j, ']');
        mlxr_json_close(&j, '}');
    }
    mlxr_json_close(&j, '}');
    out->event_json = j.p;
    for (int k = 0; k < nm; k++) free(modname[k]);
    free(pending);
    free(mods);
    free(rng);
    if (!out->event_json) {
        mlxr_report_free(out);
        snprintf(err, ecap, "out of memory");
        return -1;
    }
    return 0;
}

void mlxr_report_free(MlxrReport* r) {
    free(r->report_txt);
    free(r->log_txt);
    free(r->vrtiming_txt);
    free(r->event_json);
    free(r->note_masked);
    memset(r, 0, sizeof *r);
}

char* mlxr_report_preview(const MlxrReport* r) {
    Str s = {0};
    sputs(&s, r->report_txt ? r->report_txt : "");
    sputs(&s, "\n");
    if (r->log_txt) sfmt(&s, "Also sent: %s, its last %zu lines, masked\n", r->log_name, r->log_lines);
    if (r->vrtiming_txt) sfmt(&s, "Also sent: vrtiming.log, its last %zu lines, masked\n", r->vrtiming_lines);
    if (!r->log_txt && !r->vrtiming_txt) sputs(&s, "Nothing else is sent.\n");
    return sdone(&s);
}

static int write_text(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = strlen(text);
    int ok = fwrite(text, 1, n, f) == n;
    return fclose(f) == 0 && ok ? 0 : -1;
}

void mlxr_report_clear_outgoing(const MlxrReportDirs* d) {
    char dir[700];
    snprintf(dir, sizeof dir, "%s/outgoing", d->out_dir);
    DIR* dd = opendir(dir);
    if (!dd) return;
    struct dirent* e;
    while ((e = readdir(dd)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[1000];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        unlink(p);
    }
    closedir(dd);
    rmdir(dir);
}

int mlxr_report_write_outgoing(const MlxrReport* r, const MlxrReportDirs* d, char* dir, size_t cap) {
    mlxr_report_clear_outgoing(d);
    mkdir(d->out_dir, 0755);
    snprintf(dir, cap, "%s/outgoing", d->out_dir);
    if (mkdir(dir, 0700) != 0 && errno != EEXIST) return -1;
    char p[1000];
    int rc = 0;
    snprintf(p, sizeof p, "%s/event.json", dir);
    rc |= write_text(p, r->event_json);
    if (r->kind != MLXR_REPORT_FEATURE) {
        snprintf(p, sizeof p, "%s/report.txt", dir);
        rc |= write_text(p, r->report_txt);
    }
    if (r->log_txt) {
        snprintf(p, sizeof p, "%s/%s", dir, r->log_name);
        rc |= write_text(p, r->log_txt);
    }
    if (r->vrtiming_txt) {
        snprintf(p, sizeof p, "%s/vrtiming.log", dir);
        rc |= write_text(p, r->vrtiming_txt);
    }
    return rc;
}

int mlxr_report_save(const MlxrReport* r, const MlxrReportDirs* d, char* path, size_t cap, char* err, size_t ecap) {
    mkdir(d->out_dir, 0755);
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    if (r->kind == MLXR_REPORT_FEATURE) {
        snprintf(path, cap, "%s/feature-%s.txt", d->out_dir, stamp);
        if (write_text(path, r->report_txt) != 0) {
            snprintf(err, ecap, "could not write %s: %s", path, strerror(errno));
            return -1;
        }
        return 0;
    }
    const char* what = r->kind == MLXR_REPORT_CRASH ? "crash" : "problem";
    snprintf(path, cap, "%s/mlxr-%s-%s.zip", d->out_dir, what, stamp);
    char n[3][128];
    const char* names[3];
    char* data[3];
    size_t sizes[3];
    int k = 0;
    snprintf(n[k], sizeof n[k], "mlxr-%s-%s/report.txt", what, stamp);
    data[k] = r->report_txt;
    k++;
    if (r->log_txt) {
        snprintf(n[k], sizeof n[k], "mlxr-%s-%s/%s", what, stamp, r->log_name);
        data[k] = r->log_txt;
        k++;
    }
    if (r->vrtiming_txt) {
        snprintf(n[k], sizeof n[k], "mlxr-%s-%s/vrtiming.log", what, stamp);
        data[k] = r->vrtiming_txt;
        k++;
    }
    for (int i = 0; i < k; i++) {
        names[i] = n[i];
        sizes[i] = strlen(data[i]);
    }
    if (mlxr_zip_write(path, names, data, sizes, k) != 0) {
        snprintf(err, ecap, "could not write %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}

int mlxr_report_send(const MlxrReport* r, char* err, size_t ecap) {
    if (!mlxr_report_can_send()) {
        snprintf(err, ecap, "this build has no DSN: Save only");
        return -1;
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
        snprintf(err, ecap, "out of memory");
        return -1;
    }
    int rc = mlxr_envelope_send(mlxr_sentry_dsn(), r->version, env, len, err, ecap);
    free(env);
    return rc;
}
