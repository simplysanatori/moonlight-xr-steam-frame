// See crash.h. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "crash.h"

#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "elfid.h"

#define MAX_FRAMES 64
static const int SIGNALS[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS };
#define NSIGS (int)(sizeof SIGNALS / sizeof SIGNALS[0])

static int g_started;
static char g_dir[512];
static char g_part[16];
static char g_marker[600];
static char g_crash[600];
static char g_version[64];
static char g_exe[512];
static char g_build_id[130];
static long long g_started_at;
static int g_in_vr;
static char g_settings[2048];
static char g_cause[32];
static char g_detail[256];
static struct sigaction g_old[NSIGS];
static volatile sig_atomic_t g_handling;
static char g_altstack[64 * 1024];

void mlxr_crash_default_dir(char* out, size_t cap) {
    const char* e = getenv("MLXR_CRASH_DIR");
    if (e && *e) { snprintf(out, cap, "%s", e); return; }
    e = getenv("XDG_STATE_HOME");
    if (e && *e == '/') { snprintf(out, cap, "%s/moonlight-xr", e); return; }
    const char* home = getenv("HOME");
    snprintf(out, cap, "%s/.local/state/moonlight-xr", home && *home ? home : ".");
}

static void mkdirs(const char* path) {
    char p[600];
    snprintf(p, sizeof p, "%s", path);
    for (char* s = p + 1; *s; s++)
        if (*s == '/') { *s = 0; mkdir(p, 0700); *s = '/'; }
    mkdir(p, 0700);
}

// ---- the marker (normal context) ---------------------------------------------------------------------

static void write_marker(void) {
    if (!g_started) return;
    char tmp[620];
    snprintf(tmp, sizeof tmp, "%s.tmp", g_marker);
    FILE* f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "part=%s\npid=%d\nstarted=%lld\nversion=%s\nexe=%s\nbuild_id=%s\nin_vr=%d\ncause=%s\ndetail=%s\n", g_part,
            (int)getpid(), g_started_at, g_version, g_exe, g_build_id, g_in_vr, g_cause, g_detail);
    const char* s = g_settings;
    while (*s) {
        const char* e = strchr(s, '\n');
        size_t n = e ? (size_t)(e - s) : strlen(s);
        if (n) fprintf(f, "setting=%.*s\n", (int)n, s);
        s += n + (e ? 1 : 0);
    }
    fclose(f);
    rename(tmp, g_marker);
}

void mlxr_crash_note_vr(int in_vr) {
    if (g_in_vr == (in_vr != 0)) return;
    g_in_vr = in_vr != 0;
    write_marker();
}

void mlxr_crash_note_settings(const char* lines) {
    char clean[sizeof g_settings];
    snprintf(clean, sizeof clean, "%s", lines ? lines : "");
    for (char* c = clean; *c; c++) if (*c == '\r' || *c == '=') *c = *c == '=' ? ':' : ' ';
    if (strcmp(clean, g_settings) == 0) return;
    snprintf(g_settings, sizeof g_settings, "%s", clean);
    write_marker();
}

void mlxr_crash_note_cause(const char* key, const char* detail) {
    snprintf(g_cause, sizeof g_cause, "%s", key ? key : "");
    snprintf(g_detail, sizeof g_detail, "%s", detail ? detail : "");
    for (char* c = g_detail; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
    write_marker();
}

void mlxr_crash_clean_exit(void) {
    if (!g_started) return;
    unlink(g_crash);
    unlink(g_marker);
}

// ---- the handler (async-signal-safe only) ----------------------------------------------------------

static void put(int fd, const char* s) {
    size_t n = strlen(s);
    while (n > 0) {
        ssize_t w = write(fd, s, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return;
        s += w;
        n -= (size_t)w;
    }
}
static void put_hex(int fd, uintptr_t v) {
    char b[24];
    int i = 23;
    b[i] = 0;
    do { b[--i] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && i > 2);
    b[--i] = 'x';
    b[--i] = '0';
    put(fd, b + i);
}
static void put_dec(int fd, long v) {
    char b[24];
    int i = 23, neg = v < 0;
    unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    b[i] = 0;
    do { b[--i] = (char)('0' + u % 10); u /= 10; } while (u && i > 1);
    if (neg) b[--i] = '-';
    put(fd, b + i);
}

static void handler(int sig, siginfo_t* si, void* uc) {
    if (g_handling) {
        // another thread is writing the record: wait for it to end the process
        for (;;) pause();
    }
    g_handling = 1;
    int fd = open(g_crash, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        uintptr_t pc = 0;
#if defined(__aarch64__)
        if (uc) pc = (uintptr_t)((ucontext_t*)uc)->uc_mcontext.pc;
#elif defined(__x86_64__)
        if (uc) pc = (uintptr_t)((ucontext_t*)uc)->uc_mcontext.gregs[REG_RIP];
#endif
        char name[17] = "";
        prctl(PR_GET_NAME, name, 0, 0, 0);
        name[16] = 0;
        put(fd, "signal=");
        put_dec(fd, sig);
        put(fd, "\ncode=");
        put_dec(fd, si ? si->si_code : 0);
        put(fd, "\naddr=");
        put_hex(fd, si ? (uintptr_t)si->si_addr : 0);
        put(fd, "\npc=");
        put_hex(fd, pc);
        put(fd, "\nthread=");
        for (char* c = name; *c; c++) if (*c == '\n' || *c == '=') *c = ' ';
        put(fd, name);
        put(fd, "\ncrashed_at=");
        put_dec(fd, (long)time(NULL));
        void* fr[MAX_FRAMES];
        int n = backtrace(fr, MAX_FRAMES);
        put(fd, "\nframes=");
        for (int i = 0; i < n; i++) {
            if (i) put(fd, " ");
            put_hex(fd, (uintptr_t)fr[i]);
        }
        put(fd, "\nmaps:\n");
        int mf = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
        if (mf >= 0) {
            char buf[4096];
            for (;;) {
                ssize_t r = read(mf, buf, sizeof buf);
                if (r < 0 && errno == EINTR) continue;
                if (r <= 0) break;
                ssize_t off = 0;
                while (off < r) {
                    ssize_t w = write(fd, buf + off, (size_t)(r - off));
                    if (w < 0 && errno == EINTR) continue;
                    if (w <= 0) break;
                    off += w;
                }
            }
            close(mf);
        }
        close(fd);
    }
    // the signal takes the process as it would have
    for (int i = 0; i < NSIGS; i++)
        if (SIGNALS[i] == sig) sigaction(sig, &g_old[i], NULL);
    raise(sig);
}

void mlxr_crash_start(const char* dir, const char* part, const char* version) {
    if (g_started) return;
    char d[512];
    if (dir && *dir) snprintf(d, sizeof d, "%s", dir);
    else mlxr_crash_default_dir(d, sizeof d);
    mkdirs(d);
    snprintf(g_dir, sizeof g_dir, "%s", d);
    snprintf(g_part, sizeof g_part, "%s", part ? part : "vr");
    snprintf(g_marker, sizeof g_marker, "%s/%s-running", g_dir, g_part);
    snprintf(g_crash, sizeof g_crash, "%s/%s-crash", g_dir, g_part);
    snprintf(g_version, sizeof g_version, "%s", version ? version : "");
    ssize_t n = readlink("/proc/self/exe", g_exe, sizeof g_exe - 1);
    g_exe[n > 0 ? n : 0] = 0;
    if (mlxr_elf_build_id(g_exe[0] ? g_exe : "/proc/self/exe", g_build_id, sizeof g_build_id) != 0) g_build_id[0] = 0;
    g_started_at = (long long)time(NULL);
    g_started = 1;
    unlink(g_crash);
    write_marker();
    // backtrace loads the unwinder on its first call: do that here, not in the handler
    void* warm[2];
    backtrace(warm, 2);
    stack_t ss;
    memset(&ss, 0, sizeof ss);
    ss.ss_sp = g_altstack;
    ss.ss_size = sizeof g_altstack;
    sigaltstack(&ss, NULL);
    for (int i = 0; i < NSIGS; i++) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = handler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGNALS[i], &sa, &g_old[i]);
    }
}

void mlxr_crash_test_crash(void) {
#ifdef MLXR_REPORT_TEST_HOOKS
    volatile int* p = (volatile int*)(uintptr_t)16;
    *p = 1;
#endif
}

// ---- the next start ------------------------------------------------------------------------------

long mlxr_crash_oom_kills(void) {
    FILE* f = fopen("/proc/self/cgroup", "r");
    if (!f) return -1;
    char line[1024], path[1200] = "";
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "0::", 3) == 0) {
            line[strcspn(line, "\n")] = 0;
            snprintf(path, sizeof path, "/sys/fs/cgroup%s/memory.events", line + 3);
            break;
        }
    }
    fclose(f);
    if (!path[0]) return -1;
    f = fopen(path, "r");
    if (!f) return -1;
    long v = -1;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "oom_kill %ld", &v) == 1) break;
    fclose(f);
    return v;
}

void mlxr_crash_note_child_end(const char* dir, const char* part, int signal, int oom_killed) {
    char d[512], p[600];
    if (dir && *dir) snprintf(d, sizeof d, "%s", dir);
    else mlxr_crash_default_dir(d, sizeof d);
    snprintf(p, sizeof p, "%s/%s-running", d, part);
    if (access(p, F_OK) != 0) return;   // it quit cleanly, or wrote nothing
    FILE* f = fopen(p, "a");
    if (!f) return;
    fprintf(f, "ended_signal=%d\noom_killed=%d\n", signal, oom_killed ? 1 : 0);
    fclose(f);
}

void mlxr_crash_pending_path(const char* dir, const char* part, char* out, size_t cap) {
    char d[512];
    if (dir && *dir) snprintf(d, sizeof d, "%s", dir);
    else mlxr_crash_default_dir(d, sizeof d);
    snprintf(out, cap, "%s/%s-pending", d, part);
}

void mlxr_crash_pending_done(const char* dir, const char* part) {
    char p[600];
    mlxr_crash_pending_path(dir, part, p, sizeof p);
    unlink(p);
}

static char* slurp(const char* path, size_t* n) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 65536, len = 0;
    char* b = malloc(cap);
    while (b) {
        if (len + 4096 > cap) {
            char* nb = realloc(b, cap *= 2);
            if (!nb) { free(b); b = NULL; break; }
            b = nb;
        }
        size_t r = fread(b + len, 1, cap - len - 1, f);
        len += r;
        if (r == 0) break;
    }
    fclose(f);
    if (!b) return NULL;
    b[len] = 0;
    if (n) *n = len;
    return b;
}

// The marker's process still runs (another copy of the same program)
static int still_runs(const char* marker) {
    const char* p = strstr(marker, "pid=");
    if (!p || (p != marker && p[-1] != '\n')) return 0;
    int pid = atoi(p + 4);
    if (pid <= 1 || pid == (int)getpid()) return 0;
    char link[64], exe[512];
    snprintf(link, sizeof link, "/proc/%d/exe", pid);
    ssize_t n = readlink(link, exe, sizeof exe - 1);
    if (n <= 0) return 0;
    exe[n] = 0;
    const char* e = strstr(marker, "\nexe=");
    if (!e) return 0;
    e += 5;
    const char* end = strchr(e, '\n');
    size_t el = end ? (size_t)(end - e) : strlen(e);
    const char* b1 = strrchr(exe, '/');
    b1 = b1 ? b1 + 1 : exe;
    const char* b2 = e;
    for (const char* c = e; c < e + el; c++) if (*c == '/') b2 = c + 1;
    return strlen(b1) == (size_t)(e + el - b2) && strncmp(b1, b2, (size_t)(e + el - b2)) == 0;
}

int mlxr_crash_take(const char* dir, const char* part, const char* log_path) {
    char d[512], marker[600], crash[600], pending[600];
    if (dir && *dir) snprintf(d, sizeof d, "%s", dir);
    else mlxr_crash_default_dir(d, sizeof d);
    snprintf(marker, sizeof marker, "%s/%s-running", d, part);
    snprintf(crash, sizeof crash, "%s/%s-crash", d, part);
    snprintf(pending, sizeof pending, "%s/%s-pending", d, part);
    char* m = slurp(marker, NULL);
    if (m) {
        if (still_runs(m)) {
            free(m);
            return access(pending, F_OK) == 0;
        }
        size_t cn = 0;
        char* c = slurp(crash, &cn);
        char tmp[620];
        snprintf(tmp, sizeof tmp, "%s.tmp", pending);
        FILE* f = fopen(tmp, "w");
        if (f) {
            struct stat st;
            long long end = -1;
            if (log_path && stat(log_path, &st) == 0) end = (long long)st.st_size;
            fputs(m, f);
            if (m[0] && m[strlen(m) - 1] != '\n') fputc('\n', f);
            fprintf(f, "taken=%lld\nlog_path=%s\nlog_end=%lld\n", (long long)time(NULL), log_path ? log_path : "", end);
            if (c) fwrite(c, 1, cn, f);
            fclose(f);
            rename(tmp, pending);
        }
        free(c);
        free(m);
        unlink(crash);
        unlink(marker);
    }
    // a pending report older than a week is not offered any more
    struct stat ps;
    if (stat(pending, &ps) != 0) return 0;
    if (time(NULL) - ps.st_mtime > 7 * 24 * 3600) {
        unlink(pending);
        return 0;
    }
    return 1;
}
