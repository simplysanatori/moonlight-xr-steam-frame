// Moonlight XR Native (1.4.0): which CPUs the client's threads run on, see cpu_cores.h. GPLv3.
#include "cpu_cores.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

int cpuCoresWantAll(const char* env, int settingOn, const char** why) {
    const char* w;
    int all;
    if (env && strcmp(env, "keep") == 0) {
        all = 0;
        w = "MLXR_CPU_AFFINITY=keep";
    }
    else if (env && strcmp(env, "all") == 0) {
        all = 1;
        w = "MLXR_CPU_AFFINITY=all";
    }
    else if (env && *env) {
        all = settingOn != 0;
        w = all ? "Use all CPU cores on (MLXR_CPU_AFFINITY not keep or all, ignored)"
                : "Use all CPU cores off (MLXR_CPU_AFFINITY not keep or all, ignored)";
    }
    else {
        all = settingOn != 0;
        w = all ? "Use all CPU cores on" : "Use all CPU cores off";
    }
    if (why) *why = w;
    return all;
}

int cpuCoresThreadAction(const cpu_set_t* now, const cpu_set_t* session, const cpu_set_t* wide, int wantAll) {
    const cpu_set_t* want = wantAll ? wide : session;
    if (CPU_EQUAL(now, want)) return CPU_THREAD_LEAVE;
    if (!CPU_EQUAL(now, session) && !CPU_EQUAL(now, wide)) return CPU_THREAD_LEAVE;   // a mask of its own
    return wantAll ? CPU_THREAD_ALL : CPU_THREAD_SESSION;
}

static long readLong(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    long v = 0;
    if (fscanf(f, "%ld", &v) != 1 || v < 0) v = 0;
    fclose(f);
    return v;
}

int cpuCoresReadSpeeds(const char* root, int online, long* speed) {
    if (!root) root = "/sys/devices/system/cpu";
    static const char* const FILES[2] = { "cpufreq/cpuinfo_max_freq", "cpu_capacity" };
    for (int k = 0; k < 2; k++) {
        int all = online > 0;
        for (int c = 0; c < online; c++) {
            char path[256];
            snprintf(path, sizeof path, "%s/cpu%d/%s", root, c, FILES[k]);
            speed[c] = readLong(path);
            if (speed[c] <= 0) all = 0;
        }
        if (all) return k == 0 ? CPU_SPEED_FREQ : CPU_SPEED_CAPACITY;
    }
    for (int c = 0; c < online; c++) speed[c] = 0;
    return CPU_SPEED_NONE;
}

int cpuCoresFastSet(const cpu_set_t* session, const long* speed, int online, cpu_set_t* out) {
    CPU_ZERO(out);
    long slowestChip = 0, fastestChip = 0, slowestSession = 0;
    int known = online > 0;
    for (int c = 0; c < online && c < CPU_SETSIZE; c++) {
        if (speed[c] <= 0) known = 0;
        if (!slowestChip || speed[c] < slowestChip) slowestChip = speed[c];
        if (speed[c] > fastestChip) fastestChip = speed[c];
        if (CPU_ISSET(c, session) && (!slowestSession || speed[c] < slowestSession)) slowestSession = speed[c];
    }
    if (!known || !slowestSession) {
        for (int c = 0; c < online && c < CPU_SETSIZE; c++) CPU_SET(c, out);
        return -1;
    }
    int added = 0;
    for (int c = 0; c < online && c < CPU_SETSIZE; c++) {
        if (CPU_ISSET(c, session)) {
            CPU_SET(c, out);
            continue;
        }
        // the slowest cluster never, where the chip has more than one kind of core
        if (speed[c] >= slowestSession && (speed[c] > slowestChip || slowestChip == fastestChip)) {
            CPU_SET(c, out);
            added++;
        }
    }
    return added;
}

void cpuCoresText(const cpu_set_t* set, int online, char* out, int cap) {
    int n = 0;
    if (cap <= 0) return;
    out[0] = 0;
    for (int c = 0; c < online && c < CPU_SETSIZE; c++) {
        if (!CPU_ISSET(c, set)) continue;
        int e = c;
        while (e + 1 < online && e + 1 < CPU_SETSIZE && CPU_ISSET(e + 1, set)) e++;
        int w = e > c ? snprintf(out + n, (size_t)(cap - n), "%s%d-%d", n ? "," : "", c, e)
                      : snprintf(out + n, (size_t)(cap - n), "%s%d", n ? "," : "", c);
        if (w < 0 || w >= cap - n) {
            out[n] = 0;
            return;
        }
        n += w;
        c = e;
    }
}

int cpuCoresParse(const char* text, int online, cpu_set_t* out) {
    CPU_ZERO(out);
    if (!text || !*text || online <= 0) return 0;
    const char* p = text;
    for (;;) {
        char* end;
        long a = strtol(p, &end, 10);
        if (end == p || a < 0) return 0;
        long b = a;
        p = end;
        if (*p == '-') {
            const char* q = p + 1;
            b = strtol(q, &end, 10);
            if (end == q || b < a) return 0;
            p = end;
        }
        if (b >= online || b >= CPU_SETSIZE) return 0;
        for (long c = a; c <= b; c++) CPU_SET((int)c, out);
        if (*p == 0) break;
        if (*p != ',') return 0;
        p++;
    }
    return CPU_COUNT(out) > 0;
}

int cpuCoresSession(const char* saved, const cpu_set_t* now, int online, cpu_set_t* out) {
    cpu_set_t s, both;
    if (cpuCoresParse(saved, online, &s)) {
        // a valid list, and every CPU of it still allowed now (else it was not this process's session)
        CPU_AND(&both, &s, now);
        if (CPU_EQUAL(&both, &s)) {
            *out = s;
            return 1;
        }
    }
    CPU_ZERO(out);
    for (int c = 0; c < online && c < CPU_SETSIZE; c++)
        if (CPU_ISSET(c, now)) CPU_SET(c, out);
    return 0;
}

int cpuCoresLimited(const cpu_set_t* session, int online) {
    int n = 0;
    for (int c = 0; c < online && c < CPU_SETSIZE; c++) n += CPU_ISSET(c, session) != 0;
    return n > 0 && n < online;
}

void cpuCoresApply(int wantAll, const cpu_set_t* session, const cpu_set_t* wide, int* changed, int* own, int* failed) {
    int nChanged = 0, nOwn = 0, nFailed = 0;
    // twice: a thread started while the first pass ran has its creator's mask, which the second pass finds
    for (int pass = 0; pass < 2; pass++) {
        DIR* d = opendir("/proc/self/task");
        if (!d) {
            nFailed++;
            break;
        }
        struct dirent* e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
            pid_t tid = (pid_t)atoi(e->d_name);
            cpu_set_t now;
            CPU_ZERO(&now);
            if (sched_getaffinity(tid, sizeof now, &now) != 0) continue;   // gone meanwhile
            int act = cpuCoresThreadAction(&now, session, wide, wantAll);
            if (act == CPU_THREAD_LEAVE) {
                if (pass == 1 && !CPU_EQUAL(&now, wantAll ? wide : session)) nOwn++;
                continue;
            }
            if (sched_setaffinity(tid, sizeof(cpu_set_t), act == CPU_THREAD_ALL ? wide : session) == 0) nChanged++;
            else if (pass == 1) nFailed++;
        }
        closedir(d);
    }
    if (changed) *changed = nChanged;
    if (own) *own = nOwn;
    if (failed) *failed = nFailed;
}
