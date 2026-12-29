// See crash.h. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "crash.h"

#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <dirent.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "elfid.h"

#define MAX_FRAMES 64
static const int SIGNALS[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS };
#define NSIGS (int)(sizeof SIGNALS / sizeof SIGNALS[0])

static volatile sig_atomic_t g_started;   // volatile: the quit signals' handler clears it
static char g_dir[512];
static char g_part[16];
static char g_marker[600];
static char g_crash[600];
static char g_marker_tmp[620];   // write_marker_locked's temporary file
static char g_version[64];
static char g_exe[512];
static char g_build_id[130];
static long long g_started_at;
static int g_in_vr;
static int g_quitting;   // mlxr_crash_quitting
static char g_settings[2048];
static char g_cause[32];
static char g_detail[256];
static char g_boot_id[48];
static struct sigaction g_old[NSIGS];
static atomic_long g_handling_tid;   // the thread writing the record, 0 for none
// 1.4.0: a quit signal and the marker's writer never cross: the writer says it is writing, then looks for the
// signal; the handler says the signal came, then waits for a writer under way (a few ms) before it removes the
// marker. One of the two always sees the other, so no marker comes back after the handler removed it.
static atomic_int g_quit_sig;
static atomic_long g_writer_tid;     // the thread in write_marker_locked, 0 for none
static char g_altstack[64 * 1024];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;   // the marker's fields and its file
static atomic_llong g_heartbeat, g_alive;
static long long g_mono0, g_boot0;   // the clocks at the start: their gap grows by the time suspended
static atomic_long g_slept;
static atomic_int g_thermal_max;     // millidegrees, the hottest zone seen
void (*mlxr_crash_test_in_handler)(int sig);
void (*mlxr_crash_in_handler)(void);

static long long clock_s(clockid_t c) {
    struct timespec ts;
    clock_gettime(c, &ts);
    return (long long)ts.tv_sec;
}

void mlxr_crash_boot_id(char* out, size_t cap) {
    out[0] = 0;
    FILE* f = fopen("/proc/sys/kernel/random/boot_id", "r");
    if (!f) return;
    if (fgets(out, (int)cap, f)) out[strcspn(out, "\r\n")] = 0;
    fclose(f);
}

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

// The caller holds g_lock
static void write_marker_locked(void) {
    if (!g_started) return;
    atomic_store(&g_writer_tid, (long)syscall(SYS_gettid));
    if (atomic_load(&g_quit_sig)) {
        atomic_store(&g_writer_tid, 0);
        return;
    }
    const char* tmp = g_marker_tmp;
    FILE* f = fopen(tmp, "w");
    if (!f) {
        atomic_store(&g_writer_tid, 0);
        return;
    }
    fprintf(f, "part=%s\npid=%d\nstarted=%lld\nversion=%s\nexe=%s\nbuild_id=%s\nboot_id=%s\nin_vr=%d\ncause=%s\ndetail=%s\n",
            g_part, (int)getpid(), g_started_at, g_version, g_exe, g_build_id, g_boot_id, g_in_vr, g_cause, g_detail);
    if (g_quitting) fprintf(f, "quitting=1\n");
    fprintf(f, "alive=%lld\nheartbeat=%lld\nslept=%ld\nthermal_max=%d\n", (long long)atomic_load(&g_alive),
            (long long)atomic_load(&g_heartbeat), (long)atomic_load(&g_slept), atomic_load(&g_thermal_max));
    const char* s = g_settings;
    while (*s) {
        const char* e = strchr(s, '\n');
        size_t n = e ? (size_t)(e - s) : strlen(s);
        if (n) fprintf(f, "setting=%.*s\n", (int)n, s);
        s += n + (e ? 1 : 0);
    }
    fclose(f);
    rename(tmp, g_marker);
    atomic_store(&g_writer_tid, 0);
}

static void write_marker(void) {
    pthread_mutex_lock(&g_lock);
    write_marker_locked();
    pthread_mutex_unlock(&g_lock);
}

void mlxr_crash_note_vr(int in_vr) {
    pthread_mutex_lock(&g_lock);
    if (g_in_vr != (in_vr != 0)) {
        g_in_vr = in_vr != 0;
        write_marker_locked();
    }
    pthread_mutex_unlock(&g_lock);
}

void mlxr_crash_quitting(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_quitting) {
        g_quitting = 1;
        write_marker_locked();
    }
    pthread_mutex_unlock(&g_lock);
}

void mlxr_crash_note_settings(const char* lines) {
    char clean[sizeof g_settings];
    snprintf(clean, sizeof clean, "%s", lines ? lines : "");
    for (char* c = clean; *c; c++) if (*c == '\r' || *c == '=') *c = *c == '=' ? ':' : ' ';
    pthread_mutex_lock(&g_lock);
    if (strcmp(clean, g_settings) != 0) {
        snprintf(g_settings, sizeof g_settings, "%s", clean);
        write_marker_locked();
    }
    pthread_mutex_unlock(&g_lock);
}

void mlxr_crash_note_cause(const char* key, const char* detail) {
    pthread_mutex_lock(&g_lock);
    if (!g_cause[0] && key && *key) {   // the first cause is the one that led to the rest
        snprintf(g_cause, sizeof g_cause, "%s", key);
        snprintf(g_detail, sizeof g_detail, "%s", detail ? detail : "");
        for (char* c = g_detail; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
        write_marker_locked();
    }
    pthread_mutex_unlock(&g_lock);
}

void mlxr_crash_clear_cause(const char* key) {
    pthread_mutex_lock(&g_lock);
    if (g_cause[0] && key && !strcmp(g_cause, key)) {
        g_cause[0] = 0;
        g_detail[0] = 0;
        write_marker_locked();
    }
    pthread_mutex_unlock(&g_lock);
}

void mlxr_crash_heartbeat(void) {
    atomic_store(&g_heartbeat, (long long)time(NULL));
}

long mlxr_crash_slept_seconds(void) {
    return atomic_load(&g_slept);
}

// The hottest thermal zone now, millidegrees (0 when none can be read)
static int thermal_now(void) {
    DIR* d = opendir("/sys/class/thermal");
    if (!d) return 0;
    int best = 0;
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "thermal_zone", 12) != 0) continue;
        char p[300];
        snprintf(p, sizeof p, "/sys/class/thermal/%s/temp", e->d_name);
        FILE* f = fopen(p, "r");
        if (!f) continue;
        int t = 0;
        if (fscanf(f, "%d", &t) == 1 && t > best && t < 200000) best = t;
        fclose(f);
    }
    closedir(d);
    return best;
}

static int alive_period_ms(void) {
    const char* e = getenv("MLXR_CRASH_ALIVE_MS");   // tests
    int ms = e && *e ? atoi(e) : 5000;
    return ms < 50 ? 50 : ms;
}

// Every few seconds: the process still runs (alive=), what the main loop said last (heartbeat=),
// time asleep and heat, into the marker
static void* watchdog(void* arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "mlxr-crashwatch");
    const int ms = alive_period_ms();
    int round = 0;
    for (;;) {
        struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
        while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
        if (!g_started) break;
        long long gap = (clock_s(CLOCK_BOOTTIME) - g_boot0) - (clock_s(CLOCK_MONOTONIC) - g_mono0);
        atomic_store(&g_slept, (long)(gap > 0 ? gap : 0));
        if (round++ % 6 == 0) {
            int t = thermal_now();
            if (t > atomic_load(&g_thermal_max)) atomic_store(&g_thermal_max, t);
        }
        atomic_store(&g_alive, (long long)time(NULL));
        write_marker();
    }
    return NULL;
}

void mlxr_crash_clean_exit(void) {
    if (!g_started) return;
    pthread_mutex_lock(&g_lock);
    g_started = 0;   // the watchdog writes no marker after this
    unlink(g_crash);
    unlink(g_marker);
    pthread_mutex_unlock(&g_lock);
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

// The signal ends the process as it would have without us
static void die_with(int sig) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
    sigset_t un;
    sigemptyset(&un);
    sigaddset(&un, sig);
    sigprocmask(SIG_UNBLOCK, &un, NULL);
    raise(sig);
    _exit(128 + sig);
}

static void handler(int sig, siginfo_t* si, void* uc) {
    long tid = (long)syscall(SYS_gettid);
    long none = 0;
    if (!atomic_compare_exchange_strong(&g_handling_tid, &none, tid)) {
        // the same thread again (a fault inside backtrace while handling SIGABRT): no second record
        if (none == tid) die_with(sig);
        // another thread is writing the record: wait for it to end the process (alarm is the backstop)
        for (;;) pause();
    }
    alarm(5);   // a record that cannot be finished must not leave the process hanging
    if (mlxr_crash_in_handler) mlxr_crash_in_handler();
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
        if (mlxr_crash_test_in_handler) mlxr_crash_test_in_handler(sig);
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
    // the signal takes the process as it would have (the handler before ours, if there was one)
    for (int i = 0; i < NSIGS; i++)
        if (SIGNALS[i] == sig) {
            if (g_old[i].sa_handler == SIG_IGN || g_old[i].sa_handler == SIG_DFL || (g_old[i].sa_flags & SA_SIGINFO)) die_with(sig);
            sigaction(sig, &g_old[i], NULL);
        }
    raise(sig);
}

static pthread_key_t g_stack_key;
static pthread_once_t g_stack_once = PTHREAD_ONCE_INIT;
static void stack_free(void* p) {
    stack_t off;
    memset(&off, 0, sizeof off);
    off.ss_flags = SS_DISABLE;
    sigaltstack(&off, NULL);
    free(p);
}
static void stack_key(void) { pthread_key_create(&g_stack_key, stack_free); }

void mlxr_crash_thread_start(void) {
    static _Thread_local int done;   // cheap enough for a callback that runs every few milliseconds
    if (done) return;
    done = 1;
    stack_t cur;
    if (sigaltstack(NULL, &cur) == 0 && !(cur.ss_flags & SS_DISABLE)) return;   // it has one
    pthread_once(&g_stack_once, stack_key);
    size_t n = 64 * 1024;
    void* mem = malloc(n);
    if (!mem) return;
    stack_t ss;
    memset(&ss, 0, sizeof ss);
    ss.ss_sp = mem;
    ss.ss_size = n;
    if (sigaltstack(&ss, NULL) != 0) {
        free(mem);
        return;
    }
    pthread_setspecific(g_stack_key, mem);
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
    snprintf(g_marker_tmp, sizeof g_marker_tmp, "%s.tmp", g_marker);
    snprintf(g_version, sizeof g_version, "%s", version ? version : "");
    ssize_t n = readlink("/proc/self/exe", g_exe, sizeof g_exe - 1);
    g_exe[n > 0 ? n : 0] = 0;
    if (mlxr_elf_build_id(g_exe[0] ? g_exe : "/proc/self/exe", g_build_id, sizeof g_build_id) != 0) g_build_id[0] = 0;
    g_started_at = (long long)time(NULL);
    mlxr_crash_boot_id(g_boot_id, sizeof g_boot_id);
    g_mono0 = clock_s(CLOCK_MONOTONIC);
    g_boot0 = clock_s(CLOCK_BOOTTIME);
    atomic_store(&g_alive, g_started_at);
    atomic_store(&g_heartbeat, 0);   // none until the main loop runs: a slow start is no freeze
    g_started = 1;
    unlink(g_crash);
    write_marker();
    pthread_t wt;
    if (pthread_create(&wt, NULL, watchdog, NULL) == 0) pthread_detach(wt);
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

// 1.4.0: a quit signal ends the process at once, as the default action does, and as a clean quit: the marker goes
// first (async-signal-safe calls only), so SteamOS or Steam closing the app is not offered as a crash
static void quit_handler(int sig) {
    int e = errno;
    atomic_store(&g_quit_sig, 1);
    g_started = 0;   // the watchdog writes no marker after this
    // a writer on another thread finishes first (one interrupted on this thread can't: it is under us)
    long me = (long)syscall(SYS_gettid);
    for (int i = 0; i < 500; i++) {
        long w = atomic_load(&g_writer_tid);
        if (w == 0 || w == me) break;
        struct timespec ts = { 0, 1000000L };
        nanosleep(&ts, NULL);
    }
    unlink(g_marker_tmp);
    unlink(g_marker);
    unlink(g_crash);
    signal(sig, SIG_DFL);
    raise(sig);
    errno = e;
}

void mlxr_crash_quit_signals(void) {
    static const int QUIT[] = { SIGTERM, SIGINT, SIGHUP };
    for (size_t i = 0; i < sizeof QUIT / sizeof QUIT[0]; i++) {
        struct sigaction sa, old;
        // one the process was started with ignored stays ignored (nohup)
        if (sigaction(QUIT[i], NULL, &old) == 0 && old.sa_handler == SIG_IGN) continue;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = quit_handler;
        sigemptyset(&sa.sa_mask);
        sigaction(QUIT[i], &sa, NULL);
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

// The crashed run's log beside its pending report: <part>-pending.log, a second name for the file, so it is still that
// run's when the log is rotated before the report is answered
static void drop_pending(const char* pending) {
    char kept[620];
    snprintf(kept, sizeof kept, "%s.log", pending);
    unlink(kept);
    unlink(pending);
}

void mlxr_crash_pending_done(const char* dir, const char* part) {
    char p[600];
    mlxr_crash_pending_path(dir, part, p, sizeof p);
    drop_pending(p);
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

// A line's value ("" when absent)
static void field(const char* text, const char* key, char* out, size_t cap) {
    out[0] = 0;
    if (!text) return;
    size_t kl = strlen(key);
    for (const char* p = text; p && *p;) {
        if (strncmp(p, "maps:\n", 6) == 0) break;
        if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
            const char* v = p + kl + 1;
            size_t n = strcspn(v, "\n");
            snprintf(out, cap, "%.*s", (int)(n < cap - 1 ? n : cap - 1), v);
            return;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
}

// What kind of end this was, roughly, so crashes of one kind fold into one offer
static void fold_key(const char* marker, const char* record, char* out, size_t cap) {
    char v[64];
    field(marker, "cause", v, sizeof v);
    if (v[0]) { snprintf(out, cap, "cause:%s", v); return; }
    field(record, "signal", v, sizeof v);
    if (v[0]) { snprintf(out, cap, "signal:%s", v); return; }
    field(marker, "ended_signal", v, sizeof v);
    snprintf(out, cap, "end:%s", v);
}

static void new_event_id(char out[33]) {
    unsigned char b[16];
    if (getrandom(b, sizeof b, 0) != (ssize_t)sizeof b) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        unsigned long long x = (unsigned long long)ts.tv_nsec ^ ((unsigned long long)getpid() << 32) ^ (unsigned long long)ts.tv_sec;
        for (int i = 0; i < 16; i++) { x = x * 6364136223846793005ULL + 1442695040888963407ULL; b[i] = (unsigned char)(x >> 56); }
    }
    b[6] = (unsigned char)((b[6] & 0x0f) | 0x40);
    b[8] = (unsigned char)((b[8] & 0x3f) | 0x80);
    for (int i = 0; i < 16; i++) snprintf(out + 2 * i, 3, "%02x", b[i]);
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
        char was_boot[64], now_boot[64];
        field(m, "boot_id", was_boot, sizeof was_boot);
        mlxr_crash_boot_id(now_boot, sizeof now_boot);
        if (was_boot[0] && now_boot[0] && strcmp(was_boot, now_boot) != 0 && !c) {
            // the headset powered off (or rebooted) under it: not a crash, no offer
            free(m);
            unlink(marker);
            return access(pending, F_OK) == 0;
        }
        // 1.4.0: killed while it was only shutting down after a clean quit, with no crash record and no
        // out-of-memory kill: not offered
        char quitting[8], oom[8];
        field(m, "quitting", quitting, sizeof quitting);
        field(m, "oom_killed", oom, sizeof oom);
        if (!strcmp(quitting, "1") && !c && strcmp(oom, "1") != 0) {
            free(m);
            unlink(marker);
            return access(pending, F_OK) == 0;
        }
        // the same kind as the report still waiting: one offer, counted
        char* old = slurp(pending, NULL);
        char key[96], old_key[96], v[64];
        fold_key(m, c, key, sizeof key);
        field(old, "fold_key", old_key, sizeof old_key);
        int count = 1, offered = 0;
        long long first = 0;
        char event_id[40] = "";
        if (old && !strcmp(key, old_key)) {
            field(old, "count", v, sizeof v);
            count = atoi(v) + 1;
            field(old, "offered", v, sizeof v);
            offered = atoi(v);
            field(old, "first", v, sizeof v);
            first = atoll(v);
            field(old, "event_id", event_id, sizeof event_id);
        }
        free(old);
        if (strlen(event_id) != 32) new_event_id(event_id);
        if (first <= 0) {
            field(m, "started", v, sizeof v);
            first = atoll(v);
        }
        char tmp[620];
        snprintf(tmp, sizeof tmp, "%s.tmp", pending);
        FILE* f = fopen(tmp, "w");
        if (f) {
            struct stat st;
            long long end = -1;
            if (log_path && stat(log_path, &st) == 0) end = (long long)st.st_size;
            char kept[620];
            snprintf(kept, sizeof kept, "%s.log", pending);
            unlink(kept);
            if (end >= 0 && link(log_path, kept) == 0) log_path = kept;   // on another file system: the path as it is
            fputs(m, f);
            if (m[0] && m[strlen(m) - 1] != '\n') fputc('\n', f);
            fprintf(f, "taken=%lld\nlog_path=%s\nlog_end=%lld\nevent_id=%s\nfold_key=%s\ncount=%d\nfirst=%lld\noffered=%d\n",
                    (long long)time(NULL), log_path ? log_path : "", end, event_id, key, count, first, offered);
            if (c) fwrite(c, 1, cn, f);
            fclose(f);
            rename(tmp, pending);
        }
        free(c);
        free(m);
        unlink(crash);
        unlink(marker);
    }
    // a pending report older than a week is not offered any more (its time is the newest crash's)
    struct stat ps;
    if (stat(pending, &ps) != 0) return 0;
    if (time(NULL) - ps.st_mtime > 7 * 24 * 3600) {
        drop_pending(pending);
        return 0;
    }
    return 1;
}

int mlxr_crash_offer(const char* dir, const char* part) {
    char p[600];
    mlxr_crash_pending_path(dir, part, p, sizeof p);
    size_t n = 0;
    char* t = slurp(p, &n);
    if (!t) return 0;
    char v[32];
    field(t, "offered", v, sizeof v);
    int offered = atoi(v);
    if (offered >= 2) {
        free(t);
        drop_pending(p);
        return 0;
    }
    // rewrite offered= (the line is in the head, before maps:)
    char tmp[620];
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE* f = fopen(tmp, "w");
    if (f) {
        int done = 0, in_maps = 0;
        for (const char* l = t; l && *l;) {
            const char* e = strchr(l, '\n');
            size_t ln = e ? (size_t)(e - l + 1) : strlen(l);
            if (!in_maps && strncmp(l, "maps:\n", 6) == 0) {
                if (!done) fprintf(f, "offered=%d\n", offered + 1);
                done = in_maps = 1;
            }
            if (!in_maps && !done && strncmp(l, "offered=", 8) == 0) {
                fprintf(f, "offered=%d\n", offered + 1);
                done = 1;
            }
            else fwrite(l, 1, ln, f);
            l = e ? e + 1 : NULL;
        }
        if (!done) fprintf(f, "offered=%d\n", offered + 1);
        fclose(f);
        rename(tmp, p);
    }
    free(t);
    return 1;
}

static void state_path(const char* dir, const char* name, char* out, size_t cap) {
    char d[512];
    if (dir && *dir) snprintf(d, sizeof d, "%s", dir);
    else mlxr_crash_default_dir(d, sizeof d);
    snprintf(out, cap, "%s/%s", d, name);
}

int mlxr_state_get(const char* dir, const char* name) {
    char p[600];
    state_path(dir, name, p, sizeof p);
    FILE* f = fopen(p, "r");
    if (!f) return 0;
    int v = 0;
    if (fscanf(f, "%d", &v) != 1) v = 0;
    fclose(f);
    return v;
}

void mlxr_state_set(const char* dir, const char* name, int value) {
    char p[600], d[512];
    if (dir && *dir) snprintf(d, sizeof d, "%s", dir);
    else mlxr_crash_default_dir(d, sizeof d);
    mkdirs(d);
    state_path(dir, name, p, sizeof p);
    if (value == 0) {
        unlink(p);
        return;
    }
    FILE* f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "%d\n", value);
    fclose(f);
}

int mlxr_crash_offers_muted(const char* dir) {
    return mlxr_state_get(dir, "dont-ask") != 0 || mlxr_state_get(dir, "dont-send") >= 2;
}
