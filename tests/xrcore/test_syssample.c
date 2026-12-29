// The stats' sampler (xr_syssample.c) over a fake /proc, hwmon and thermal tree,
// and its thread on this machine's own, with what a sample costs.
#define _GNU_SOURCE
#include "check.h"
#include "xr_syssample.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SEC 1000000000LL

static char g_root[256];

// A file under the fake tree, its folders made
__attribute__((format(printf, 2, 3))) static void put(const char* rel, const char* fmt, ...) {
    char path[700];
    snprintf(path, sizeof(path), "%s/%s", g_root, rel);
    for (char* p = path + strlen(g_root) + 1; (p = strchr(p, '/')) != NULL; p++) {
        *p = '\0';
        mkdir(path, 0755);
        *p = '/';
    }
    FILE* f = fopen(path, "w");
    if (f == NULL) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}

static void linkFd(const char* proc, int fd, const char* target) {
    char rel[100], path[700];
    snprintf(rel, sizeof(rel), "proc/%s/fd/.keep", proc);
    put(rel, "%s", "");
    snprintf(path, sizeof(path), "%s/proc/%s/fd/%d", g_root, proc, fd);
    unlink(path);
    CHECK(symlink(target, path) == 0);
}

static void drm(const char* proc, int fd, const char* driver, int id, long long ns, long kib) {
    char rel[100];
    snprintf(rel, sizeof(rel), "proc/%s/fdinfo/%d", proc, fd);
    put(rel, "pos:\t0\ndrm-driver:\t%s\ndrm-client-id:\t%d\ndrm-engine-gpu:\t%lld ns\ndrm-resident-memory:\t%ld KiB\n",
        driver, id, ns, kib);
}

static void cpu(long busy0, long busy1, long idle0, long idle1, long ours) {
    put("proc/stat", "cpu  %ld 0 0 %ld 0 0 0 0 0 0\ncpu0 %ld 0 0 %ld 0 0 0 0 0 0\ncpu1 %ld 0 0 %ld 0 0 0 0 0 0\n"
        "intr 5 1 2\n", busy0 + busy1, idle0 + idle1, busy0, idle0, busy1, idle1);
    put("proc/self/stat", "42 (moon light) x) S 1 1 1 0 -1 0 0 0 0 0 %ld %d 0 0 20 0\n", ours, 0);
}

static void testFake(void) {
    char proc[400], hwmon[400], thermal[400];
    snprintf(proc, sizeof(proc), "%s/proc", g_root);
    snprintf(hwmon, sizeof(hwmon), "%s/hwmon", g_root);
    snprintf(thermal, sizeof(thermal), "%s/thermal", g_root);
    cpu(100, 100, 900, 900, 10);
    put("proc/meminfo", "MemTotal:       16384000 kB\nMemFree:  1 kB\nMemAvailable:   11264000 kB\n");
    // the battery's rail comes first and is not the one
    put("hwmon/hwmon0/name", "battery\n");
    put("hwmon/hwmon0/power1_label", "vbat\n");
    put("hwmon/hwmon0/power1_input", "99000000\n");
    put("hwmon/hwmon7/name", "max34417_9_10\n");
    put("hwmon/hwmon7/power1_label", "vph\n");
    put("hwmon/hwmon7/power1_input", "3700000\n");
    put("thermal/thermal_zone0/type", "cpu0-thermal\n");
    put("thermal/thermal_zone0/temp", "84000\n");
    put("thermal/thermal_zone1/type", "gpuss-0-thermal\n");
    put("thermal/thermal_zone1/temp", "82000\n");
    // ours: one client on two descriptors, and a file that is not the GPU
    linkFd("self", 3, "/dev/dri/renderD128");
    linkFd("self", 4, "/dev/dri/renderD128");
    linkFd("self", 5, "/tmp/file");
    drm("self", 3, "msm", 7, 1000000000LL, 204800);
    drm("self", 4, "msm", 7, 1000000000LL, 204800);
    drm("self", 5, "msm", 99, 0, 999999);
    // the compositor, which also holds our client; another driver's descriptor; and one with no
    // link to read, told by its fdinfo
    linkFd("200", 10, "/dev/dri/renderD128");
    drm("200", 10, "msm", 9, 5000000000LL, 409600);
    linkFd("200", 11, "/dev/dri/renderD128");
    drm("200", 11, "msm", 7, 1000000000LL, 204800);
    linkFd("200", 12, "/dev/dri/renderD129");
    drm("200", 12, "amdgpu", 50, 0, 999999);
    drm("300", 4, "msm", 11, 0, 10240);

    HeatSensor heat;
    CHECK(heatSensorOpen(&heat, thermal) == 2);
    SysReader* r = sysReaderOpen(proc, hwmon, &heat);
    SysSample s;
    sysReaderRead(r, 100 * SEC, &s);
    // shares of time need a read before
    CHECK(s.atNs == 100 * SEC && s.cpuPct == SYS_NONE && s.cpuTopPct == SYS_NONE && s.cpuAppPct == SYS_NONE);
    CHECK(s.gpuPct == SYS_NONE && s.gpuAppPct == SYS_NONE);
    CHECK(s.gpuMemMb == 610.0f && s.gpuMemAppMb == 200.0f);
    CHECK(s.ramTotalMb == 16000.0f && s.ramUsedMb == 5000.0f);
    CHECK_NEAR(s.watts, 3.7, 1e-5);
    CHECK(s.cpuC == 84.0f && s.gpuC == 82.0f && s.fps == SYS_NONE);

    // core 0 20 of 100 ticks, core 1 60 of 100, ours 30 of the 200
    cpu(120, 160, 980, 940, 40);
    drm("self", 3, "msm", 7, 1300000000LL, 204800);
    drm("self", 4, "msm", 7, 1300000000LL, 204800);
    drm("200", 10, "msm", 9, 5110000000LL, 409600);
    drm("200", 11, "msm", 7, 1300000000LL, 204800);
    put("hwmon/hwmon7/power1_input", "11200000\n");
    sysReaderRead(r, 101 * SEC, &s);
    CHECK(s.cpuPct == 40.0f && s.cpuTopPct == 60.0f && s.cpuAppPct == 15.0f);
    CHECK_NEAR(s.gpuPct, 41.0, 1e-4);
    CHECK_NEAR(s.gpuAppPct, 30.0, 1e-4);
    CHECK_NEAR(s.watts, 11.2, 1e-5);

    // a new process is found on the next walk, 10 s on, and counts from the read after
    linkFd("400", 3, "/dev/dri/renderD128");
    drm("400", 3, "msm", 20, 0, 102400);
    sysReaderRead(r, 102 * SEC, &s);
    CHECK(s.gpuMemMb == 610.0f && s.gpuPct == 0.0f);
    sysReaderRead(r, 110 * SEC, &s);
    CHECK(s.gpuMemMb == 710.0f);
    sysReaderClose(r);
    heatSensorClose(&heat);
}

// Our own devices for the log, over five seconds: every client of this process, and no other's
static void testDevices(void) {
    char proc[400], none[400], line[256];
    snprintf(proc, sizeof(proc), "%s/proc", g_root);
    snprintf(none, sizeof(none), "%s/none", g_root);
    linkFd("self", 6, "/dev/dri/renderD128");
    drm("self", 3, "msm", 7, 1000000000LL, 1);
    drm("self", 4, "msm", 7, 1000000000LL, 1);
    drm("self", 6, "msm", 8, 0, 1);
    SysReader* r = sysReaderOpen(proc, none, NULL);
    SysSample s;
    sysReaderRead(r, 200 * SEC, &s);
    drm("self", 3, "msm", 7, 1600000000LL, 1);
    drm("self", 4, "msm", 7, 1600000000LL, 1);
    drm("self", 6, "msm", 8, 10000000LL, 1);
    for (int t = 201; t < 205; t++) {
        sysReaderRead(r, t * SEC, &s);
        sysReaderDevices(r, line, sizeof(line));
        CHECK(strcmp(line, "unknown") == 0);
    }
    sysReaderRead(r, 205 * SEC, &s);
    sysReaderDevices(r, line, sizeof(line));
    CHECK(strcmp(line, "client 7 120.0 ms/s, client 8 2.0 ms/s") == 0
          || strcmp(line, "client 8 2.0 ms/s, client 7 120.0 ms/s") == 0);
    sysReaderClose(r);
    // Nothing of ours on the GPU
    r = sysReaderOpen(none, none, NULL);
    sysReaderRead(r, SEC, &s);
    sysReaderRead(r, 6 * SEC, &s);
    sysReaderDevices(r, line, sizeof(line));
    CHECK(strcmp(line, "none") == 0);
    sysReaderClose(r);
}

static void testMissing(void) {
    char none[400];
    snprintf(none, sizeof(none), "%s/none", g_root);
    SysReader* r = sysReaderOpen(none, none, NULL);
    SysSample s;
    sysReaderRead(r, SEC, &s);
    sysReaderRead(r, 2 * SEC, &s);
    CHECK(s.cpuPct == SYS_NONE && s.cpuTopPct == SYS_NONE && s.cpuAppPct == SYS_NONE);
    CHECK(s.gpuPct == SYS_NONE && s.gpuAppPct == SYS_NONE && s.gpuMemMb == SYS_NONE && s.gpuMemAppMb == SYS_NONE);
    CHECK(s.ramUsedMb == SYS_NONE && s.ramTotalMb == SYS_NONE && s.watts == SYS_NONE);
    CHECK(s.cpuC == SYS_NONE && s.gpuC == SYS_NONE && s.gpuMhz == SYS_NONE);
    sysReaderClose(r);
}

static double cpuMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

// This machine's /proc: what a read costs, the walk of every process apart
static void testCost(void) {
    SysReader* r = sysReaderOpen("/proc", "/sys/class/hwmon", NULL);
    SysSample s;
    double a = cpuMs();
    sysReaderRead(r, SEC, &s);
    double walk = cpuMs() - a;
    a = cpuMs();
    for (int i = 0; i < 9; i++) {
        sysReaderRead(r, SEC + i * SEC / 10, &s);
    }
    double each = (cpuMs() - a) / 9;
    sysReaderClose(r);
    // ten seconds are one walk and nine reads without
    double pct = (walk + 9 * each) / 10000.0 * 100.0;
    printf("sampler: read %.2f ms, with the walk %.2f ms: %.3f %% of a core at a sample a second\n", each, walk, pct);
    CHECK(pct < 1.0);
}

static void testThread(void) {
    SysSampler* t = sysSamplerStart(NULL);
    CHECK(t != NULL);
    SysSample s;
    int got = 0;
    for (int i = 0; i < 300 && got < 3; i++) {
        usleep(10000);
        got += sysSamplerTake(t, &s);
    }
    CHECK(got >= 2 && s.atNs > 0 && s.cpuPct != SYS_NONE && s.ramUsedMb > 0.0f);
    CHECK(!sysSamplerTake(t, &s));
    printf("sampler: thread used %.2f ms of CPU in %d samples\n", (double)sysSamplerCpuNs(t) / 1e6, got);
    CHECK(sysSamplerCpuNs(t) > 0);
    char line[256];
    sysSamplerDevices(t, line, sizeof(line));
    CHECK(strcmp(line, "unknown") == 0);
    sysSamplerDevices(NULL, line, sizeof(line));
    CHECK(strcmp(line, "unknown") == 0);
    sysSamplerStop(t);
}

int main(void) {
    const char* tmp = getenv("TMPDIR");
    snprintf(g_root, sizeof(g_root), "%s/mlxr-sysload-XXXXXX", tmp != NULL ? tmp : "/tmp");
    if (mkdtemp(g_root) == NULL) {
        return 1;
    }
    testFake();
    testDevices();
    testMissing();
    testCost();
    testThread();
    char cmd[400];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    if (system(cmd) != 0) {
        fprintf(stderr, "could not remove %s\n", g_root);
    }
    return checksDone("syssample");
}
