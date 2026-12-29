// See collect.h. The bug report zip follows tools/bug-report.sh step by step; the script stays for
// now, and tests/report/test_mask_parity.sh checks that both make the same files. GPLv3.
#define _GNU_SOURCE
#include "collect.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef MLXR_VERSION
#define MLXR_VERSION "0"
#endif

extern char** environ;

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
static void sprintf_(Str* s, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void sprintf_(Str* s, const char* fmt, ...) {
    char b[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) sput(s, b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}
static char* sdone(Str* s) { return s->p ? s->p : strdup(""); }

void mlxr_report_dirs_from_env(MlxrReportDirs* d) {
    memset(d, 0, sizeof *d);
    const char* home = getenv("HOME");
    if (!home || !*home) home = ".";
    snprintf(d->home, sizeof d->home, "%s", home);
    const char* e = getenv("MLXR_LOG_DIR");
    if (e && *e) snprintf(d->log_dir, sizeof d->log_dir, "%s", e);
    else snprintf(d->log_dir, sizeof d->log_dir, "%s/Games/MoonlightXRNative", home);
    e = getenv("MLXR_CONFIG_DIR");
    if (e && *e) snprintf(d->cfg_dir, sizeof d->cfg_dir, "%s", e);
    else snprintf(d->cfg_dir, sizeof d->cfg_dir, "%s/.config/moonlight-xr", home);
    e = getenv("REPORT_DIR");
    if (e && *e) snprintf(d->out_dir, sizeof d->out_dir, "%s", e);
    else snprintf(d->out_dir, sizeof d->out_dir, "%s/Games/MoonlightXRNative/reports", home);
    e = getenv("MLXR_EXTRA_NAMES");
    snprintf(d->extra_names, sizeof d->extra_names, "%s", e ? e : "");
}

// ---- files -----------------------------------------------------------------------------------------

static char* read_file(const char* path, long long limit, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    Str s = {0};
    char buf[65536];
    long long have = 0;
    for (;;) {
        size_t want = sizeof buf;
        if (limit >= 0 && have + (long long)want > limit) want = (size_t)(limit - have);
        if (want == 0) break;
        size_t r = fread(buf, 1, want, f);
        if (r == 0) break;
        sput(&s, buf, r);
        have += (long long)r;
    }
    fclose(f);
    char* p = sdone(&s);
    if (len) *len = s.p ? s.n : 0;
    return p;
}

// Python's text mode: \r\n and \r read as \n
static void unify_newlines(char* t) {
    char* w = t;
    for (char* r = t; *r; r++) {
        if (*r == '\r') {
            *w++ = '\n';
            if (r[1] == '\n') r++;
        }
        else *w++ = *r;
    }
    *w = 0;
}

char* mlxr_read_tail(const char* path, size_t lines, long long end) {
    size_t len = 0;
    char* all = read_file(path, end, &len);
    if (!all) return NULL;
    size_t i = len, count = 0, start = 0;
    if (len > 0 && all[len - 1] == '\n') i = len - 1;
    while (i > 0) {
        i--;
        if (all[i] == '\n' && ++count == lines) {
            start = i + 1;
            break;
        }
    }
    if (lines == 0) start = len;
    memmove(all, all + start, len - start + 1);
    unify_newlines(all);
    return all;
}

char* mlxr_read_head(const char* path, size_t bytes) {
    char* t = read_file(path, (long long)bytes, NULL);
    if (t) unify_newlines(t);
    return t;
}

size_t mlxr_count_lines(const char* t) {
    size_t n = 0;
    for (const char* c = t; *c; c++) if (*c == '\n') n++;
    if (*t && t[strlen(t) - 1] != '\n') n++;
    return n;
}

// ---- running a tool ------------------------------------------------------------------------------

char* mlxr_run_capture(char* const argv[], int timeout_ms) {
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return NULL;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid;
    int rc = posix_spawnp(&pid, argv[0], &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    if (rc != 0) {
        close(fds[0]);
        return NULL;
    }
    Str s = {0};
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        long left = timeout_ms - ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000);
        if (left <= 0) {
            kill(pid, SIGKILL);
            break;
        }
        struct pollfd p = { fds[0], POLLIN, 0 };
        int pr = poll(&p, 1, left > 500 ? 500 : (int)left);
        if (pr < 0 && errno != EINTR) break;
        if (pr <= 0) continue;
        char buf[4096];
        ssize_t r = read(fds[0], buf, sizeof buf);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        if (s.n < (4u << 20)) sput(&s, buf, (size_t)r);
    }
    close(fds[0]);
    int st;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return sdone(&s);
}

// ---- the system ----------------------------------------------------------------------------------

static void strip_quotes(char* v) {
    size_t n = strlen(v);
    if (n >= 2 && ((v[0] == '"' && v[n - 1] == '"') || (v[0] == '\'' && v[n - 1] == '\''))) {
        memmove(v, v + 1, n - 2);
        v[n - 2] = 0;
    }
}

// The first "<word> <number>" in a file (grep -m1 -oE 'word [0-9][0-9.]*')
static int grep_version(const char* path, const char* word, char* out, size_t cap) {
    char* t = read_file(path, -1, NULL);
    if (!t) return 0;
    size_t wl = strlen(word);
    int found = 0;
    for (char* p = t; (p = strstr(p, word)) != NULL; p += wl) {
        char* v = p + wl;
        if (*v != ' ' || !isdigit((unsigned char)v[1])) continue;
        v++;
        size_t n = strspn(v, "0123456789.");
        snprintf(out, cap, "%.*s", (int)n, v);
        found = 1;
        break;
    }
    free(t);
    return found;
}

static void package_version(const char* prefix, char* out, size_t cap) {
    DIR* d = opendir("/var/lib/pacman/local");
    if (!d) return;
    struct dirent* e;
    size_t pl = strlen(prefix);
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, prefix, pl) == 0 && (isdigit((unsigned char)e->d_name[pl]) || e->d_name[pl + 1] == ':')) {
            const char* v = e->d_name + pl;
            const char* colon = strchr(v, ':');
            if (colon && colon - v < 3) v = colon + 1;   // the epoch
            snprintf(out, cap, "Mesa %s", v);
            break;
        }
    }
    closedir(d);
}

void mlxr_sysinfo(MlxrSysInfo* s, const MlxrReportDirs* d, int run_vulkaninfo) {
    memset(s, 0, sizeof *s);
    snprintf(s->steamos_version, sizeof s->steamos_version, "unknown");
    snprintf(s->steamos_build, sizeof s->steamos_build, "unknown");
    FILE* f = fopen("/etc/os-release", "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            char* v = eq + 1;
            strip_quotes(v);
            if (!strcmp(line, "VERSION_ID") && *v) snprintf(s->steamos_version, sizeof s->steamos_version, "%s", v);
            if (!strcmp(line, "BUILD_ID") && *v) snprintf(s->steamos_build, sizeof s->steamos_build, "%s", v);
        }
        fclose(f);
    }
    char p[700];
    snprintf(p, sizeof p, "%s/.local/share/Steam/logs/vrserver.txt", d->home);
    if (!grep_version(p, "vrserver", s->steamvr, sizeof s->steamvr)) {
        char* j = read_file("/opt/steamvr/bin/version.json", -1, NULL);
        if (j) {
            char* k = strstr(j, "\"version\"");
            if (k) {
                k += 9;
                while (*k == ' ') k++;
                if (*k == ':') {
                    k++;
                    while (*k == ' ') k++;
                    if (*k == '"' && isdigit((unsigned char)k[1])) {
                        size_t n = strspn(k + 1, "0123456789.");
                        if (k[1 + n] == '"') snprintf(s->steamvr, sizeof s->steamvr, "%.*s", (int)n, k + 1);
                    }
                }
            }
            free(j);
        }
    }
    if (!s->steamvr[0]) snprintf(s->steamvr, sizeof s->steamvr, "unknown");
    if (run_vulkaninfo) {
        char* argv[] = { "vulkaninfo", "--summary", NULL };
        char* out = mlxr_run_capture(argv, 20000);
        if (out) {
            char* l = strstr(out, "driverInfo");
            if (l) {
                char* eol = strchr(l, '\n');
                if (eol) *eol = 0;
                char* eq = strchr(l, '=');
                if (eq) {
                    eq++;
                    while (*eq == ' ' || *eq == '\t') eq++;
                    snprintf(s->mesa, sizeof s->mesa, "%s", eq);
                }
            }
            free(out);
        }
    }
    else {
        package_version("vulkan-freedreno-", s->mesa, sizeof s->mesa);
    }
    char log[700], prev[700];
    snprintf(log, sizeof log, "%s/moonlight.log", d->log_dir);
    snprintf(prev, sizeof prev, "%s/moonlight.previous.log", d->log_dir);
    char* lt = read_file(log, -1, NULL);
    if (!s->mesa[0] && lt) {
        for (char* m = lt; (m = strstr(m, "Mesa ")) != NULL; m += 5) {
            if (!isdigit((unsigned char)m[5])) continue;
            size_t n = 5 + strspn(m + 5, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.-");
            snprintf(s->mesa, sizeof s->mesa, "%.*s", (int)n, m);
            break;
        }
    }
    if (lt) {   // the GPU: the newest "vulkan: <device>, device api" line
        char* last = NULL;
        for (char* m = lt; (m = strstr(m, "vulkan: ")) != NULL; m += 8) last = m;
        if (last) {
            char* e = strstr(last, ", device api");
            char* nl = strchr(last, '\n');
            if (e && (!nl || e < nl)) snprintf(s->gpu, sizeof s->gpu, "%.*s", (int)(e - last - 8), last + 8);
        }
    }
    const char* files[2] = { log, prev };
    for (int k = 0; k < 2 && !s->display[0]; k++) {
        char* t = k == 0 ? lt : read_file(prev, -1, NULL);
        if (!t) continue;
        for (char* m = t; (m = strstr(m, "display ")) != NULL; m += 8) {
            char* v = m + 8;
            size_t n = strspn(v, "0123456789.");
            if (n && strncmp(v + n, " Hz", 3) == 0) {
                snprintf(s->display, sizeof s->display, "%.*s Hz", (int)n, v);
                break;
            }
        }
        if (k == 1) free(t);
        (void)files;
    }
    free(lt);
    struct utsname u;
    if (uname(&u) == 0) snprintf(s->kernel, sizeof s->kernel, "%s", u.release);
}

void mlxr_report_version(char* out, size_t cap) {
    char exe[512];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    const char* where[3] = { NULL, NULL, NULL };
    char a[600] = "", b[600] = "";
    if (n > 0) {
        exe[n] = 0;
        char* sl = strrchr(exe, '/');
        if (sl) *sl = 0;
        snprintf(a, sizeof a, "%s/VERSION", exe);
        snprintf(b, sizeof b, "%s/../VERSION", exe);
        where[0] = a;
        where[1] = b;
    }
#ifdef MLXR_SOURCE_VERSION_FILE
    where[2] = MLXR_SOURCE_VERSION_FILE;
#endif
    for (int i = 0; i < 3; i++) {
        if (!where[i]) continue;
        FILE* f = fopen(where[i], "r");
        if (!f) continue;
        char line[128];
        if (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            snprintf(out, cap, "%s", line);
            fclose(f);
            return;
        }
        fclose(f);
    }
    snprintf(out, cap, "%s", MLXR_VERSION);
}

// ---- the names to mask ---------------------------------------------------------------------------

static size_t cp_count(const char* s) {
    size_t n = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) if ((*p & 0xC0) != 0x80) n++;
    return n;
}

// The script's filter: grep -vixE '.{0,2}|true|false|localhost|frame|steamdeck|steamfr(a|)me'
static int name_kept(const char* v) {
    static const char* const NO[] = { "true", "false", "localhost", "frame", "steamdeck", "steamframe", "steamfrme" };
    if (cp_count(v) <= 2) return 0;
    for (size_t i = 0; i < sizeof NO / sizeof NO[0]; i++) if (strcasecmp(v, NO[i]) == 0) return 0;
    return 1;
}
static void add_name(MlxrMasker* m, char* v) {
    // sed -E 's/^"(.*)"$/\1/'
    size_t n = strlen(v);
    if (n >= 2 && v[0] == '"' && v[n - 1] == '"') {
        memmove(v, v + 1, n - 2);
        v[n - 2] = 0;
    }
    if (name_kept(v)) mlxr_masker_add_name(m, v);
    // Qt's files have \" and \\ for " and \, and so do some of its log lines: the name as it is as well
    size_t w = 0;
    for (const char* p = v; *p; p++) {
        if (p[0] == '\\' && (p[1] == '"' || p[1] == '\\')) p++;
        v[w++] = *p;
    }
    if (w == strlen(v)) return;
    v[w] = 0;
    if (name_kept(v)) mlxr_masker_add_name(m, v);
}
static int is_sp(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

static void names_from_file(MlxrMasker* m, const char* path, int moonlight_conf) {
    char* t = read_file(path, -1, NULL);
    if (!t) return;
    char* save = NULL;
    for (char* line = strtok_r(t, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char* v = NULL;
        if (!moonlight_conf) {
            // ^[[:space:]]*name[[:space:]]*=[[:space:]]*(.*[^[:space:]])[[:space:]]*$
            char* p = line;
            while (is_sp(*p)) p++;
            if (strncmp(p, "name", 4) != 0) continue;
            p += 4;
            while (is_sp(*p)) p++;
            if (*p != '=') continue;
            p++;
            while (is_sp(*p)) p++;
            v = p;
        }
        else {
            // ^(hosts\\)?[0-9]+\\hostname=(.*[^[:space:]])[[:space:]]*$
            char* p = line;
            if (strncmp(p, "hosts\\", 6) == 0) p += 6;
            if (!isdigit((unsigned char)*p)) continue;
            while (isdigit((unsigned char)*p)) p++;
            if (strncmp(p, "\\hostname=", 10) != 0) continue;
            v = p + 10;
        }
        size_t n = strlen(v);
        while (n > 0 && is_sp(v[n - 1])) n--;
        if (n == 0) continue;
        v[n] = 0;
        add_name(m, v);
    }
    free(t);
}

// The flat launcher's own settings (launcher/patches/0002): PCs added there and never streamed to are in no other file.
// Its "Moonlight" profile is Moonlight's own
static void names_from_launcher(MlxrMasker* m, const char* home) {
    const char* xdg = getenv("XDG_CONFIG_HOME");
    const char* own = getenv("MLXR_LAUNCHER_PROFILE");
    char usual[600], p[1600];
    snprintf(usual, sizeof usual, "%s/.config", home);
    const char* dirs[2] = { usual, xdg && *xdg ? xdg : NULL };
    for (int i = 0; i < 2; i++) {
        if (!dirs[i]) continue;
        snprintf(p, sizeof p, "%s/Moonlight XR Native/Moonlight XR Native.conf", dirs[i]);
        names_from_file(m, p, 1);
        snprintf(p, sizeof p, "%s/Moonlight Game Streaming Project/Moonlight.conf", dirs[i]);
        names_from_file(m, p, 1);
        if (!own || !*own) continue;
        snprintf(p, sizeof p, "%s/%s/%s.conf", dirs[i], own, own);
        names_from_file(m, p, 1);
    }
}

static void ssids_from(MlxrMasker* m, char* out, int iw) {
    if (!out) return;
    char* save = NULL;
    for (char* line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char* v = line;
        if (iw) {
            while (is_sp(*v)) v++;
            if (strncmp(v, "ssid ", 5) != 0) continue;
            v += 5;
        }
        if (!*v || strcmp(v, "lo") == 0) continue;
        mlxr_masker_add_ssid(m, v);
    }
}

MlxrMasker* mlxr_machine_masker(const MlxrReportDirs* d, const char* more_names, int ask_wifi) {
    MlxrMasker* m = mlxr_masker_new(d->home);
    if (!m) return NULL;
    char hn[256] = "";
    if (gethostname(hn, sizeof hn - 1) == 0) add_name(m, hn);
    struct utsname u;
    if (uname(&u) == 0) add_name(m, u.nodename);
    const char* lists[2] = { d->extra_names, more_names };
    for (int k = 0; k < 2; k++) {
        if (!lists[k]) continue;
        char* dup = strdup(lists[k]);
        if (!dup) continue;
        char* save = NULL;
        for (char* t = strtok_r(dup, ":", &save); t; t = strtok_r(NULL, ":", &save)) add_name(m, t);
        free(dup);
    }
    char p[700];
    snprintf(p, sizeof p, "%s/hosts.ini", d->cfg_dir);
    names_from_file(m, p, 0);
    snprintf(p, sizeof p, "%s/.var/app/com.moonlight_stream.Moonlight/config/Moonlight Game Streaming Project/Moonlight.conf", d->home);
    names_from_file(m, p, 1);
    names_from_launcher(m, d->home);
    // the user name, as a word
    struct passwd* pw = getpwuid(geteuid());
    if (pw && pw->pw_name && cp_count(pw->pw_name) > 2) mlxr_masker_add_user(m, pw->pw_name);
    const char* user = getenv("USER");
    if (user && cp_count(user) > 2) mlxr_masker_add_user(m, user);
    if (ask_wifi) {
        char* a1[] = { "iw", "dev", NULL };
        char* o = mlxr_run_capture(a1, 10000);
        ssids_from(m, o, 1);
        free(o);
        char* a2[] = { "nmcli", "-t", "-f", "NAME", "connection", "show", NULL };
        o = mlxr_run_capture(a2, 10000);
        ssids_from(m, o, 0);
        free(o);
        char* a3[] = { "nmcli", "-g", "SSID", "device", "wifi", "list", NULL };
        o = ask_wifi >= 2 ? mlxr_run_capture(a3, 15000) : NULL;
        if (o) {
            // sed 's/\\:/:/g'
            char* w = o;
            for (char* r = o; *r; r++) {
                if (r[0] == '\\' && r[1] == ':') continue;
                *w++ = *r;
            }
            *w = 0;
        }
        ssids_from(m, o, 0);
        free(o);
        char* a4[] = { "nmcli", "-t", "-f", "NAME,TYPE", "connection", "show", NULL };
        o = mlxr_run_capture(a4, 10000);
        if (o) {
            char* save = NULL;
            for (char* line = strtok_r(o, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
                char* c = strrchr(line, ':');
                if (!c) continue;
                size_t tl = strlen(c + 1);
                if (tl < 8 || strcmp(c + 1 + tl - 8, "wireless") != 0) continue;
                *c = 0;
                char* a5[] = { "nmcli", "-g", "802-11-wireless.ssid", "connection", "show", line, NULL };
                char* s5 = mlxr_run_capture(a5, 10000);
                ssids_from(m, s5, 0);
                free(s5);
            }
            free(o);
        }
    }
    return m;
}

// ---- config.ini ----------------------------------------------------------------------------------

static int key_ok(const char* key) {
    static const char* const bad_words[] = { "key", "id", "mac", "app", "user", "pw", "ip", "dns", "url", "uri" };
    static const char* const bad_parts[] = { "host", "addr", "uuid", "name", "path", "dir", "token", "cert", "pem", "ssid", "serial",
                                             "secret", "pass", "private", "email", "mail", "login", "account", "steam", "pair",
                                             "unique", "domain", "server", "peer" };
    char k[256];
    size_t n = 0;
    for (; key[n] && n < sizeof k - 1; n++) k[n] = (char)tolower((unsigned char)key[n]);
    k[n] = 0;
    for (size_t i = 0; i < sizeof bad_parts / sizeof bad_parts[0]; i++) if (strstr(k, bad_parts[i])) return 0;
    char* save = NULL;
    for (char* w = strtok_r(k, "", &save); w; w = NULL) {
        // re.split(r"[^a-z0-9]+", k): the words between anything else
        char* p = w;
        while (*p) {
            while (*p && !(isdigit((unsigned char)*p) || (*p >= 'a' && *p <= 'z'))) p++;
            char* s = p;
            while (*p && (isdigit((unsigned char)*p) || (*p >= 'a' && *p <= 'z'))) p++;
            size_t wl = (size_t)(p - s);
            for (size_t i = 0; i < sizeof bad_words / sizeof bad_words[0]; i++)
                if (wl == strlen(bad_words[i]) && strncmp(s, bad_words[i], wl) == 0) return 0;
        }
    }
    return 1;
}

// -?\d{1,9}(\.\d{1,4})?|\d{3,5}x\d{3,5}|(true|false|yes|no|on|off)|[A-Za-z][A-Za-z0-9_+-]{0,23}
static int val_ok(const char* v) {
    size_t n = strlen(v);
    const char* p = v;
    if (*p == '-') p++;
    size_t d = strspn(p, "0123456789");
    if (d >= 1 && d <= 9) {
        if (!p[d]) return 1;
        if (p[d] == '.') {
            size_t f = strspn(p + d + 1, "0123456789");
            if (f >= 1 && f <= 4 && !p[d + 1 + f]) return 1;
        }
    }
    d = strspn(v, "0123456789");
    if (d >= 3 && d <= 5 && v[d] == 'x') {
        size_t e = strspn(v + d + 1, "0123456789");
        if (e >= 3 && e <= 5 && !v[d + 1 + e]) return 1;
    }
    if (n >= 1 && n <= 24 && isalpha((unsigned char)v[0]) && (v[0] & 0x80) == 0) {
        for (size_t i = 1; i < n; i++)
            if (!(isalnum((unsigned char)v[i]) || v[i] == '_' || v[i] == '+' || v[i] == '-') || (v[i] & 0x80)) return 0;
        return 1;
    }
    return 0;
}

static char* trim(char* s) {
    while (is_sp(*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && is_sp(s[n - 1])) s[--n] = 0;
    return s;
}

char* mlxr_filter_config(const char* text) {
    char* t = strdup(text ? text : "");
    if (!t) return NULL;
    unify_newlines(t);
    Str o = {0};
    char sect[64] = "";
    int pend = 0, first = 1;
    char* save = NULL;
    for (char* line = strtok_r(t, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char* l = trim(line);
        if (!*l || *l == '#' || *l == ';') continue;
        size_t ln = strlen(l);
        if (l[0] == '[' && l[ln - 1] == ']' && ln >= 3 && ln - 2 <= 24) {
            int ok = 1;
            for (size_t i = 1; i + 1 < ln; i++)
                if (!(isalnum((unsigned char)l[i]) || l[i] == '_' || l[i] == '.' || l[i] == '-') || (l[i] & 0x80)) ok = 0;
            if (ok) {
                snprintf(sect, sizeof sect, "%.*s", (int)ln, l);
                pend = 1;
                continue;
            }
        }
        char* eq = strchr(l, '=');
        if (!eq) continue;
        *eq = 0;
        char* k = trim(l);
        char* v = trim(eq + 1);
        if (key_ok(k) && val_ok(v)) {
            if (pend && sect[0]) {
                if (!first) sputs(&o, "\n");
                sputs(&o, sect);
                first = 0;
                pend = 0;
            }
            if (!first) sputs(&o, "\n");
            sprintf_(&o, "%s = %s", k, v);
            first = 0;
        }
    }
    sputs(&o, "\n");
    free(t);
    return sdone(&o);
}

// ---- zip -----------------------------------------------------------------------------------------

static uint32_t crc32_of(const char* p, size_t n) {
    static uint32_t table[256];
    static int ready;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ (unsigned char)p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
static void le16(Str* s, unsigned v) { char b[2] = { (char)(v & 0xFF), (char)((v >> 8) & 0xFF) }; sput(s, b, 2); }
static void le32(Str* s, uint32_t v) { le16(s, v & 0xFFFF); le16(s, v >> 16); }

int mlxr_zip_write(const char* path, const char* const* names, char* const* data, const size_t* sizes, int n) {
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    unsigned dtime = (unsigned)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
    unsigned ddate = (unsigned)(((tm.tm_year - 80) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
    Str z = {0}, cd = {0};
    for (int i = 0; i < n; i++) {
        uint32_t crc = crc32_of(data[i], sizes[i]);
        uint32_t off = (uint32_t)z.n;
        size_t nl = strlen(names[i]);
        le32(&z, 0x04034b50u); le16(&z, 10); le16(&z, 0x0800); le16(&z, 0); le16(&z, dtime); le16(&z, ddate);
        le32(&z, crc); le32(&z, (uint32_t)sizes[i]); le32(&z, (uint32_t)sizes[i]); le16(&z, (unsigned)nl); le16(&z, 0);
        sput(&z, names[i], nl);
        sput(&z, data[i], sizes[i]);
        le32(&cd, 0x02014b50u); le16(&cd, 0x031E); le16(&cd, 10); le16(&cd, 0x0800); le16(&cd, 0); le16(&cd, dtime);
        le16(&cd, ddate); le32(&cd, crc); le32(&cd, (uint32_t)sizes[i]); le32(&cd, (uint32_t)sizes[i]); le16(&cd, (unsigned)nl);
        le16(&cd, 0); le16(&cd, 0); le16(&cd, 0); le16(&cd, 0); le32(&cd, 0100644u << 16); le32(&cd, off);
        sput(&cd, names[i], nl);
    }
    uint32_t cdoff = (uint32_t)z.n;
    if (cd.p) sput(&z, cd.p, cd.n);
    le32(&z, 0x06054b50u); le16(&z, 0); le16(&z, 0); le16(&z, (unsigned)n); le16(&z, (unsigned)n);
    le32(&z, (uint32_t)cd.n); le32(&z, cdoff); le16(&z, 0);
    free(cd.p);
    if (!z.p) return -1;
    char tmp[700];
    snprintf(tmp, sizeof tmp, "%s.part", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    int rc = -1;
    if (fd >= 0) {
        size_t w = 0;
        while (w < z.n) {
            ssize_t r = write(fd, z.p + w, z.n - w);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            w += (size_t)r;
        }
        rc = (w == z.n && close(fd) == 0) ? 0 : -1;
        if (rc == 0) rc = rename(tmp, path);
        else unlink(tmp);
    }
    free(z.p);
    return rc;
}

// ---- the bug report zip --------------------------------------------------------------------------

typedef struct {
    char name[64];
    char* text;
} RawFile;

static int raw_cmp(const void* a, const void* b) { return strcmp(((const RawFile*)a)->name, ((const RawFile*)b)->name); }

typedef struct {
    char path[700];
    struct timespec mtime;
} Found;
static int found_cmp(const void* a, const void* b) {
    const Found* x = a;
    const Found* y = b;
    if (x->mtime.tv_sec != y->mtime.tv_sec) return x->mtime.tv_sec > y->mtime.tv_sec ? -1 : 1;
    if (x->mtime.tv_nsec != y->mtime.tv_nsec) return x->mtime.tv_nsec > y->mtime.tv_nsec ? -1 : 1;
    return strcmp(x->path, y->path);
}
// The files in dir matching the pattern, newest first (ls -t)
static int newest(const char* const* dirs, int ndirs, const char* pattern, Found* out, int cap) {
    int n = 0;
    for (int k = 0; k < ndirs; k++) {
        DIR* d = opendir(dirs[k]);
        if (!d) continue;
        struct dirent* e;
        while ((e = readdir(d)) != NULL && n < cap) {
            if (fnmatch(pattern, e->d_name, FNM_PERIOD) != 0) continue;
            snprintf(out[n].path, sizeof out[n].path, "%s/%s", dirs[k], e->d_name);
            struct stat st;
            if (stat(out[n].path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            out[n].mtime = st.st_mtim;
            n++;
        }
        closedir(d);
    }
    qsort(out, (size_t)n, sizeof *out, found_cmp);
    return n;
}

static void iso_now(char* out, size_t cap) {
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char z[8];
    strftime(z, sizeof z, "%z", &tm);
    char base[40];
    strftime(base, sizeof base, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(out, cap, "%s%.3s:%.2s", base, z, z + 3);
}

int mlxr_bugzip_make(const MlxrReportDirs* d, char* zip_path, size_t cap, char* err, size_t ecap) {
    RawFile raw[32];
    int nr = 0;
    static const char* const LOGS[] = { "moonlight.log", "moonlight.log.1", "moonlight.previous.log", "moonlight-console.log",
                                        "moonlight-launcher.log", "vrtiming.log" };
    char p[800];
    for (size_t i = 0; i < sizeof LOGS / sizeof LOGS[0]; i++) {
        snprintf(p, sizeof p, "%s/%s", d->log_dir, LOGS[i]);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        char* t = mlxr_read_tail(p, 20000, -1);
        if (!t) continue;
        snprintf(raw[nr].name, sizeof raw[nr].name, "%s", LOGS[i]);
        raw[nr++].text = t;
    }
    snprintf(p, sizeof p, "%s/config.ini", d->cfg_dir);
    char* cfg = read_file(p, -1, NULL);
    if (cfg) {
        snprintf(raw[nr].name, sizeof raw[nr].name, "config.ini");
        raw[nr++].text = mlxr_filter_config(cfg);
        free(cfg);
    }
    char rep2[700];
    snprintf(rep2, sizeof rep2, "%s/reports", d->log_dir);
    const char* rdirs[2] = { d->out_dir, rep2 };
    Found f[64];
    int nf = newest(rdirs, 2, "ray-*.csv", f, 64);
    if (nf > 0) {
        char* head = mlxr_read_head(f[0].path, 1 << 20);
        char* tail = mlxr_read_tail(f[0].path, 20000, -1);
        Str s = {0};
        if (head) {
            char* nl = strchr(head, '\n');
            sput(&s, head, nl ? (size_t)(nl - head) + 1 : strlen(head));
            if (!nl) sputs(&s, "\n");
        }
        if (tail) {
            char* save = NULL;
            for (char* line = strtok_r(tail, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
                if (!strncmp(line, "t_ns", 4) || !strncmp(line, "t,", 2)) continue;
                sputs(&s, line);
                sputs(&s, "\n");
            }
        }
        free(head);
        free(tail);
        snprintf(raw[nr].name, sizeof raw[nr].name, "ray.csv");
        raw[nr++].text = sdone(&s);
    }
    const char* odir[1] = { d->out_dir };
    nf = newest(odir, 1, "report-*.txt", f, 64);
    for (int i = 0; i < nf && i < 3; i++) {
        char* t = mlxr_read_head(f[i].path, 20000);
        if (!t) continue;
        snprintf(raw[nr].name, sizeof raw[nr].name, "headset-note-%d.txt", i + 1);
        raw[nr++].text = t;
    }
    char version[128] = "";
    {
        char ver[128];
        mlxr_report_version(ver, sizeof ver);
        snprintf(version, sizeof version, "%s", ver);
        snprintf(raw[nr].name, sizeof raw[nr].name, "VERSION");
        Str s = {0};
        sprintf_(&s, "%s\n", ver);
        raw[nr++].text = sdone(&s);
    }
    MlxrSysInfo si;
    mlxr_sysinfo(&si, d, 1);
    {
        char now[64];
        iso_now(now, sizeof now);
        Str s = {0};
        sprintf_(&s, "report: %s\n", now);
        sprintf_(&s, "moonlight-xr-steam-frame: %s\n", version);
        sprintf_(&s, "SteamOS: %s, build %s\n", si.steamos_version, si.steamos_build);
        sprintf_(&s, "SteamVR: %s\n", si.steamvr);
        sprintf_(&s, "Mesa: %s\n", si.mesa[0] ? si.mesa : "unknown");
        sprintf_(&s, "kernel: %s\n", si.kernel);
        sprintf_(&s, "display: %s\n", si.display[0] ? si.display : "not logged");
        snprintf(raw[nr].name, sizeof raw[nr].name, "system.txt");
        raw[nr++].text = sdone(&s);
    }
    qsort(raw, (size_t)nr, sizeof raw[0], raw_cmp);
    MlxrMasker* m = mlxr_machine_masker(d, NULL, 2);
    char* texts[32];
    for (int i = 0; i < nr; i++) texts[i] = raw[i].text;
    if (!m || mlxr_mask_files(m, texts, nr) != 0) {
        mlxr_masker_free(m);
        for (int i = 0; i < nr; i++) free(texts[i]);
        snprintf(err, ecap, "masking failed; nothing written");
        return -1;
    }
    mlxr_masker_free(m);
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    char mk[600];
    snprintf(mk, sizeof mk, "%s", d->out_dir);
    for (char* c = mk + 1; *c; c++) if (*c == '/') { *c = 0; mkdir(mk, 0755); *c = '/'; }
    mkdir(mk, 0755);
    snprintf(zip_path, cap, "%s/mlxr-report-%s.zip", d->out_dir, stamp);
    char names[32][128];
    const char* np[32];
    size_t sizes[32];
    for (int i = 0; i < nr; i++) {
        snprintf(names[i], sizeof names[i], "mlxr-report-%s/%s", stamp, raw[i].name);
        np[i] = names[i];
        sizes[i] = strlen(texts[i]);
    }
    int rc = mlxr_zip_write(zip_path, np, texts, sizes, nr);
    for (int i = 0; i < nr; i++) free(texts[i]);
    if (rc != 0) {
        snprintf(err, ecap, "could not write %s: %s", zip_path, strerror(errno));
        return -1;
    }
    return 0;
}
