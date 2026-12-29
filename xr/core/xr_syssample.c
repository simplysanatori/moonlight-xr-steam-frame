// See xr_syssample.h. GPLv3.
#define _GNU_SOURCE
#include "xr_syssample.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define CPUS_MAX 64
#define GPU_FDS_MAX 256
#define GPU_CLIENTS_MAX 128
// How often the other processes are walked for GPU descriptors (and the power sensor looked for again)
#define SCAN_NS 10000000000LL
#define SAMPLER_NICE 10
// sysReaderDevices: every fifth read a second apart, and the devices it has room for
#define DEVICES_NS 4500000000LL
#define DEVICES_MAX 8

typedef struct {
    uint64_t busy, total;
} CpuTimes;

typedef struct {
    int pid, fd;        // pid 0: ourselves
} GpuFd;

typedef struct {
    uint64_t id, engineNs, residentKib;
    int ours;
} GpuClient;

struct SysReader {
    char proc[400], hwmon[400];
    HeatSensor* heat;
    CpuTimes all, core[CPUS_MAX];
    uint64_t self;
    int haveAll, haveSelf;
    // The other processes' descriptors of the GPU, from the last walk
    GpuFd others[GPU_FDS_MAX];
    int otherCount;
    int64_t scanNs;
    GpuClient before[GPU_CLIENTS_MAX];
    int beforeCount;
    int64_t beforeNs;
    // Our own clients when the devices' line was last made, and the line
    GpuClient device[DEVICES_MAX];
    int deviceCount;
    int64_t devicesNs;
    char devices[256];
    int powerFd;
};

// A small file from its start, NUL ended. The length, or -1.
static int readFile(const char* path, char* buf, size_t cap) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    size_t n = 0;
    ssize_t got;
    while (n + 1 < cap && (got = read(fd, buf + n, cap - 1 - n)) > 0) {
        n += (size_t)got;
    }
    close(fd);
    buf[n] = '\0';
    return (int)n;
}

static float share(uint64_t part, uint64_t whole) {
    double p = 100.0 * (double)part / (double)whole;
    return p > 100.0 ? 100.0f : (float)p;
}

// ---- CPU and memory

static void readCpu(SysReader* r, SysSample* out) {
    char path[500], text[16384];
    snprintf(path, sizeof(path), "%s/stat", r->proc);
    if (readFile(path, text, sizeof(text)) <= 0) {
        r->haveAll = r->haveSelf = 0;
        return;
    }
    uint64_t allDelta = 0;
    float top = SYS_NONE;
    for (char* line = text; line != NULL && strncmp(line, "cpu", 3) == 0; ) {
        char* next = strchr(line, '\n');
        if (next != NULL) {
            *next++ = '\0';
        }
        int core = -1;
        if (isdigit((unsigned char)line[3])) {
            core = atoi(line + 3);
        }
        // user nice system idle iowait irq softirq steal (guest time is in user already)
        unsigned long long v[8] = { 0 };
        char* p = strchr(line, ' ');
        if (p != NULL && sscanf(p, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                                &v[6], &v[7]) >= 4 && core < CPUS_MAX) {
            CpuTimes now = { v[0] + v[1] + v[2] + v[5] + v[6] + v[7], 0 };
            now.total = now.busy + v[3] + v[4];
            CpuTimes* was = core < 0 ? &r->all : &r->core[core];
            // A core that was offline has no time before, or less of it: skipped this once
            if (was->total != 0 && now.total > was->total && now.busy >= was->busy) {
                float pct = share(now.busy - was->busy, now.total - was->total);
                if (core < 0) {
                    out->cpuPct = pct;
                    allDelta = now.total - was->total;
                }
                else if (pct > top) {
                    top = pct;
                }
            }
            *was = now;
        }
        line = next;
    }
    out->cpuTopPct = top;
    snprintf(path, sizeof(path), "%s/self/stat", r->proc);
    const char* paren = readFile(path, text, sizeof(text)) > 0 ? strrchr(text, ')') : NULL;
    unsigned long long ut = 0, st = 0;
    if (paren != NULL && sscanf(paren + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &ut, &st) == 2) {
        if (r->haveSelf && allDelta > 0 && ut + st >= r->self) {
            out->cpuAppPct = share(ut + st - r->self, allDelta);
        }
        r->self = ut + st;
        r->haveSelf = 1;
    }
    else {
        r->haveSelf = 0;
    }
}

static void readMemory(SysReader* r, SysSample* out) {
    char path[500], text[8192];
    snprintf(path, sizeof(path), "%s/meminfo", r->proc);
    if (readFile(path, text, sizeof(text)) <= 0) {
        return;
    }
    const char* t = strstr(text, "MemTotal:");
    const char* a = strstr(text, "MemAvailable:");
    unsigned long long total = 0, avail = 0;
    if (t == NULL || sscanf(t + 9, "%llu", &total) != 1 || total == 0) {
        return;
    }
    out->ramTotalMb = (float)((double)total / 1024.0);
    if (a != NULL && sscanf(a + 13, "%llu", &avail) == 1 && avail <= total) {
        out->ramUsedMb = (float)((double)(total - avail) / 1024.0);
    }
}

// ---- the GPU

// The number after key, at the start of a line
static const char* field(const char* text, const char* key) {
    size_t n = strlen(key);
    for (const char* p = text; (p = strstr(p, key)) != NULL; p += n) {
        if (p == text || p[-1] == '\n') {
            return p + n;
        }
    }
    return NULL;
}

// One descriptor's fdinfo, when it is the msm driver's
static int readClient(const char* path, GpuClient* c) {
    char text[4096];
    if (readFile(path, text, sizeof(text)) <= 0) {
        return 0;
    }
    const char* driver = field(text, "drm-driver:");
    if (driver == NULL) {
        return 0;
    }
    while (*driver == ' ' || *driver == '\t') {
        driver++;
    }
    if (strncmp(driver, "msm", 3) != 0 || (driver[3] != '\n' && driver[3] != '\0')) {
        return 0;
    }
    const char* id = field(text, "drm-client-id:");
    const char* engine = field(text, "drm-engine-gpu:");
    const char* mem = field(text, "drm-resident-memory:");
    memset(c, 0, sizeof(*c));
    unsigned long long v = 0;
    char unit[8] = "";
    if (id == NULL || sscanf(id, "%llu", &v) != 1) {
        return 0;
    }
    c->id = v;
    if (engine != NULL && sscanf(engine, "%llu", &v) == 1) {
        c->engineNs = v;
    }
    // "123 KiB"; the kernel writes MiB or bytes for some sizes
    if (mem != NULL && sscanf(mem, "%llu %7[A-Za-z]", &v, unit) >= 1) {
        c->residentKib = strcmp(unit, "MiB") == 0 ? v * 1024 : unit[0] == '\0' ? v / 1024 : v;
    }
    return 1;
}

// A client counts once, however many descriptors and processes hold it
static void addClient(GpuClient* list, int* count, const GpuClient* c, int ours) {
    for (int i = 0; i < *count; i++) {
        if (list[i].id == c->id) {
            list[i].ours |= ours;
            return;
        }
    }
    if (*count < GPU_CLIENTS_MAX) {
        list[*count] = *c;
        list[*count].ours = ours;
        (*count)++;
    }
}

// The descriptors of one process ("self" or a pid) that are the GPU's: those linked to /dev/dri, or,
// where the link cannot be read, those whose fdinfo says so. Each is added to fds (when not NULL) or
// read into the clients at once.
static void walkProcess(SysReader* r, const char* name, int pid, GpuFd* fds, int* fdCount, GpuClient* clients,
                        int* clientCount) {
    char path[700];
    snprintf(path, sizeof(path), "%s/%s/fdinfo", r->proc, name);
    DIR* d = opendir(path);
    if (d == NULL) {
        return;
    }
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (!isdigit((unsigned char)e->d_name[0])) {
            continue;
        }
        char link[700], target[64];
        snprintf(link, sizeof(link), "%s/%s/fd/%.20s", r->proc, name, e->d_name);
        ssize_t n = readlink(link, target, sizeof(target) - 1);
        if (n >= 0) {
            target[n] = '\0';
            if (strncmp(target, "/dev/dri/", 9) != 0) {
                continue;
            }
        }
        snprintf(path, sizeof(path), "%s/%s/fdinfo/%.20s", r->proc, name, e->d_name);
        GpuClient c;
        if (fds == NULL) {
            if (readClient(path, &c)) {
                addClient(clients, clientCount, &c, 1);
            }
        }
        else if (*fdCount < GPU_FDS_MAX && (n >= 0 || readClient(path, &c))) {
            fds[*fdCount].pid = pid;
            fds[*fdCount].fd = atoi(e->d_name);
            (*fdCount)++;
        }
    }
    closedir(d);
}

static void scanOthers(SysReader* r) {
    r->otherCount = 0;
    DIR* d = opendir(r->proc);
    if (d == NULL) {
        return;
    }
    int self = (int)getpid();
    uid_t uid = getuid();
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (!isdigit((unsigned char)e->d_name[0])) {
            continue;
        }
        int pid = atoi(e->d_name);
        char path[700];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%.20s", r->proc, e->d_name);
        if (pid == self || stat(path, &st) != 0 || st.st_uid != uid) {
            continue;
        }
        walkProcess(r, e->d_name, pid, r->others, &r->otherCount, NULL, NULL);
    }
    closedir(d);
}

static void makeDevices(SysReader* r, int64_t nowNs, const GpuClient* now, int count) {
    int64_t span = nowNs - r->devicesNs;
    int first = r->devicesNs == 0;
    if (!first && span < DEVICES_NS) {
        return;
    }
    GpuClient ours[DEVICES_MAX];
    int n = 0;
    size_t used = 0;
    char line[sizeof(r->devices)] = "";
    for (int i = 0; i < count && n < DEVICES_MAX; i++) {
        if (!now[i].ours) {
            continue;
        }
        // A client new since the last line has no time before it
        uint64_t was = now[i].engineNs;
        for (int j = 0; j < r->deviceCount; j++) {
            if (r->device[j].id == now[i].id && r->device[j].engineNs < was) {
                was = r->device[j].engineNs;
            }
        }
        if (used < sizeof(line)) {
            int w = snprintf(line + used, sizeof(line) - used, "%sclient %llu %.1f ms/s", used ? ", " : "",
                             (unsigned long long)now[i].id, (double)(now[i].engineNs - was) * 1e3 / (double)span);
            if (w > 0) {
                used += (size_t)w;
            }
        }
        ours[n++] = now[i];
    }
    if (!first) {
        snprintf(r->devices, sizeof(r->devices), "%s", n > 0 ? line : "none");
    }
    memcpy(r->device, ours, (size_t)n * sizeof(ours[0]));
    r->deviceCount = n;
    r->devicesNs = nowNs;
}

static void readGpu(SysReader* r, int64_t nowNs, SysSample* out) {
    GpuClient now[GPU_CLIENTS_MAX];
    int count = 0;
    walkProcess(r, "self", 0, NULL, NULL, now, &count);
    for (int i = 0; i < r->otherCount; i++) {
        char path[700];
        GpuClient c;
        snprintf(path, sizeof(path), "%s/%d/fdinfo/%d", r->proc, r->others[i].pid, r->others[i].fd);
        if (readClient(path, &c)) {
            addClient(now, &count, &c, 0);
        }
    }
    if (count > 0) {
        uint64_t mem = 0, memOurs = 0, busy = 0, busyOurs = 0;
        int known = 0, knownOurs = 0, ours = 0;
        for (int i = 0; i < count; i++) {
            mem += now[i].residentKib;
            if (now[i].ours) {
                memOurs += now[i].residentKib;
                ours = 1;
            }
            // A client new since the last read has no time before it
            for (int j = 0; j < r->beforeCount; j++) {
                if (r->before[j].id == now[i].id && now[i].engineNs >= r->before[j].engineNs) {
                    uint64_t delta = now[i].engineNs - r->before[j].engineNs;
                    busy += delta;
                    known = 1;
                    if (now[i].ours) {
                        busyOurs += delta;
                        knownOurs = 1;
                    }
                    break;
                }
            }
        }
        out->gpuMemMb = (float)((double)mem / 1024.0);
        if (ours) {
            out->gpuMemAppMb = (float)((double)memOurs / 1024.0);
        }
        int64_t span = nowNs - r->beforeNs;
        if (known && span > 0) {
            out->gpuPct = share(busy, (uint64_t)span);
        }
        if (knownOurs && span > 0) {
            out->gpuAppPct = share(busyOurs, (uint64_t)span);
        }
    }
    makeDevices(r, nowNs, now, count);
    memcpy(r->before, now, (size_t)count * sizeof(now[0]));
    r->beforeCount = count;
    r->beforeNs = nowNs;
}

// ---- power

// The headset's whole draw is the rail labelled "vph"; the hwmon's number moves between boots
static void findPower(SysReader* r) {
    DIR* d = opendir(r->hwmon);
    if (d == NULL) {
        return;
    }
    struct dirent* e;
    while (r->powerFd < 0 && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') {
            continue;
        }
        char path[700], label[32];
        snprintf(path, sizeof(path), "%s/%s/power1_label", r->hwmon, e->d_name);
        if (readFile(path, label, sizeof(label)) <= 0 || (strcmp(label, "vph\n") != 0 && strcmp(label, "vph") != 0)) {
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s/power1_input", r->hwmon, e->d_name);
        r->powerFd = open(path, O_RDONLY | O_CLOEXEC);
    }
    closedir(d);
}

static void readPower(SysReader* r, SysSample* out) {
    char text[32];
    ssize_t n = r->powerFd >= 0 ? pread(r->powerFd, text, sizeof(text) - 1, 0) : -1;
    if (n <= 0) {
        return;
    }
    text[n] = '\0';
    char* end = NULL;
    long long uw = strtoll(text, &end, 10);
    // microwatts; a headset draws watts, not kilowatts
    if (end != text && uw >= 0 && uw < 1000000000LL) {
        out->watts = (float)((double)uw / 1e6);
    }
}

// ----

SysReader* sysReaderOpen(const char* procRoot, const char* hwmonRoot, HeatSensor* heat) {
    SysReader* r = calloc(1, sizeof(*r));
    if (r == NULL) {
        return NULL;
    }
    if (procRoot == NULL) {
        const char* env = getenv("MLXR_PROC_ROOT");
        procRoot = env != NULL && env[0] != '\0' ? env : "/proc";
    }
    if (hwmonRoot == NULL) {
        const char* env = getenv("MLXR_HWMON_ROOT");
        hwmonRoot = env != NULL && env[0] != '\0' ? env : "/sys/class/hwmon";
    }
    snprintf(r->proc, sizeof(r->proc), "%s", procRoot);
    snprintf(r->hwmon, sizeof(r->hwmon), "%s", hwmonRoot);
    snprintf(r->devices, sizeof(r->devices), "unknown");
    r->heat = heat;
    r->powerFd = -1;
    return r;
}

void sysReaderRead(SysReader* r, int64_t nowNs, SysSample* out) {
    sysSampleNone(out);
    out->atNs = nowNs;
    if (r->scanNs == 0 || nowNs - r->scanNs >= SCAN_NS) {
        scanOthers(r);
        if (r->powerFd < 0) {
            findPower(r);
        }
        r->scanNs = nowNs;
    }
    readCpu(r, out);
    readMemory(r, out);
    readGpu(r, nowNs, out);
    readPower(r, out);
    if (r->heat != NULL) {
        HeatReading h;
        heatSensorRead(r->heat, &h);
        if (h.haveCpu) out->cpuC = h.cpuC;
        if (h.haveGpu) out->gpuC = h.gpuC;
        if (h.haveGpuMhz) out->gpuMhz = (float)h.gpuMhz;
    }
}

void sysReaderDevices(const SysReader* r, char* buf, size_t size) {
    snprintf(buf, size, "%s", r->devices);
}

void sysReaderClose(SysReader* r) {
    if (r == NULL) {
        return;
    }
    if (r->powerFd >= 0) {
        close(r->powerFd);
    }
    free(r);
}

// ---- the thread

struct SysSampler {
    SysReader* reader;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;       // on CLOCK_MONOTONIC
    int stop;
    SysSample latest;
    char devices[256];
    unsigned made, taken;
    atomic_llong cpuNs;
};

static int64_t clockNs(clockid_t clock) {
    struct timespec ts;
    clock_gettime(clock, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void* samplerRun(void* arg) {
    SysSampler* s = arg;
    pthread_setname_np(pthread_self(), "mlxr-sysload");
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), SAMPLER_NICE);
    int64_t due = clockNs(CLOCK_MONOTONIC);
    pthread_mutex_lock(&s->lock);
    while (!s->stop) {
        pthread_mutex_unlock(&s->lock);
        SysSample one;
        int64_t now = clockNs(CLOCK_MONOTONIC);
        sysReaderRead(s->reader, now, &one);
        atomic_store(&s->cpuNs, clockNs(CLOCK_THREAD_CPUTIME_ID));
        // a second after the last one was due, or after now when that has gone by (the headset asleep)
        due += 1000000000LL;
        if (due <= now) {
            due = now + 1000000000LL;
        }
        struct timespec until = { (time_t)(due / 1000000000LL), (long)(due % 1000000000LL) };
        pthread_mutex_lock(&s->lock);
        s->latest = one;
        sysReaderDevices(s->reader, s->devices, sizeof(s->devices));
        s->made++;
        while (!s->stop && pthread_cond_timedwait(&s->wake, &s->lock, &until) == 0) {
        }
    }
    pthread_mutex_unlock(&s->lock);
    return NULL;
}

SysSampler* sysSamplerStart(HeatSensor* heat) {
    SysSampler* s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    s->reader = sysReaderOpen(NULL, NULL, heat);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&s->wake, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&s->lock, NULL);
    // Its own policy, not the frame loop's
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_OTHER);
    int ok = s->reader != NULL && pthread_create(&s->thread, &a, samplerRun, s) == 0;
    pthread_attr_destroy(&a);
    if (!ok) {
        sysReaderClose(s->reader);
        pthread_cond_destroy(&s->wake);
        pthread_mutex_destroy(&s->lock);
        free(s);
        return NULL;
    }
    return s;
}

int sysSamplerTake(SysSampler* s, SysSample* out) {
    if (s == NULL || pthread_mutex_trylock(&s->lock) != 0) {
        return 0;
    }
    int fresh = s->made != s->taken;
    if (fresh) {
        *out = s->latest;
        s->taken = s->made;
    }
    pthread_mutex_unlock(&s->lock);
    return fresh;
}

void sysSamplerDevices(SysSampler* s, char* buf, size_t size) {
    int have = s != NULL && pthread_mutex_trylock(&s->lock) == 0;
    snprintf(buf, size, "%s", have && s->devices[0] != '\0' ? s->devices : "unknown");
    if (have) {
        pthread_mutex_unlock(&s->lock);
    }
}

int64_t sysSamplerCpuNs(SysSampler* s) {
    return s != NULL ? (int64_t)atomic_load(&s->cpuNs) : 0;
}

void sysSamplerStop(SysSampler* s) {
    if (s == NULL) {
        return;
    }
    pthread_mutex_lock(&s->lock);
    s->stop = 1;
    pthread_cond_signal(&s->wake);
    pthread_mutex_unlock(&s->lock);
    pthread_join(s->thread, NULL);
    sysReaderClose(s->reader);
    pthread_cond_destroy(&s->wake);
    pthread_mutex_destroy(&s->lock);
    free(s);
}
