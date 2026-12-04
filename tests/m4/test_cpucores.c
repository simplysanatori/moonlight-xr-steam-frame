// Moonlight XR Native (1.4.0): Use all CPU cores' decisions (app/cpu_cores.h): what decides, what each thread
// gets (the depth model's own CPUs left alone), the session's CPUs over the client's restart, when the row shows,
// and the walk over this process's threads. GPLv3.
#include "cpu_cores.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"

static cpu_set_t setOf(const char* list, int online) {
    cpu_set_t s;
    cpuCoresParse(list, online, &s);
    return s;
}

static void decides(void) {
    const char* why = NULL;
    CHECK(cpuCoresWantAll(NULL, 1, &why) == 1 && strcmp(why, "Use all CPU cores on") == 0);
    CHECK(cpuCoresWantAll(NULL, 0, &why) == 0 && strcmp(why, "Use all CPU cores off") == 0);
    CHECK(cpuCoresWantAll("", 0, &why) == 0 && strcmp(why, "Use all CPU cores off") == 0);
    CHECK(cpuCoresWantAll("keep", 1, &why) == 0 && strcmp(why, "MLXR_CPU_AFFINITY=keep") == 0);
    CHECK(cpuCoresWantAll("all", 0, &why) == 1 && strcmp(why, "MLXR_CPU_AFFINITY=all") == 0);
    CHECK(cpuCoresWantAll("ALL", 0, &why) == 0 && strstr(why, "ignored") != NULL);
    CHECK(cpuCoresWantAll("bogus", 1, &why) == 1 && strstr(why, "ignored") != NULL);
    CHECK(cpuCoresWantAll("keep", 1, NULL) == 0);
}

// The Frame under SteamOS 0.5.11: the session 0-4, all 0-7, the depth model's threads 3-6
static void perThread(void) {
    cpu_set_t session = setOf("0-4", 8), all = setOf("0-7", 8), depth = setOf("3-6", 8), one = setOf("2", 8);
    CHECK(cpuCoresThreadAction(&session, &session, &all, 1) == CPU_THREAD_ALL);
    CHECK(cpuCoresThreadAction(&all, &session, &all, 1) == CPU_THREAD_LEAVE);
    CHECK(cpuCoresThreadAction(&all, &session, &all, 0) == CPU_THREAD_SESSION);
    CHECK(cpuCoresThreadAction(&session, &session, &all, 0) == CPU_THREAD_LEAVE);
    for (int want = 0; want < 2; want++) {
        CHECK(cpuCoresThreadAction(&depth, &session, &all, want) == CPU_THREAD_LEAVE);
        CHECK(cpuCoresThreadAction(&one, &session, &all, want) == CPU_THREAD_LEAVE);
    }
}

static void lists(void) {
    char text[64];
    cpu_set_t s = setOf("0-4", 8);
    CHECK(CPU_COUNT(&s) == 5 && CPU_ISSET(0, &s) && CPU_ISSET(4, &s) && !CPU_ISSET(5, &s));
    cpuCoresText(&s, 8, text, sizeof text);
    CHECK(strcmp(text, "0-4") == 0);
    s = setOf("0,2-3,7", 8);
    cpuCoresText(&s, 8, text, sizeof text);
    CHECK(strcmp(text, "0,2-3,7") == 0);
    s = setOf("5", 8);
    cpuCoresText(&s, 8, text, sizeof text);
    CHECK(strcmp(text, "5") == 0);
    cpu_set_t bad;
    static const char* const BAD[] = { NULL, "", "8", "0-8", "4-2", "a", "1,", ",1", "1--2", "-1", "1 2" };
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) CHECK(cpuCoresParse(BAD[i], 8, &bad) == 0);
    CHECK(cpuCoresParse("0-4", 0, &bad) == 0);
    char small[4];
    s = setOf("0,2,4,6", 8);
    cpuCoresText(&s, 8, small, sizeof small);   // cut short, never past the buffer
    CHECK(strlen(small) < sizeof small);
}

// The session's CPUs: as now, or carried over the restart (the widened process exec'd itself with them in the env)
static void session(void) {
    cpu_set_t now = setOf("0-4", 8), all = setOf("0-7", 8), out;
    CHECK(cpuCoresSession(NULL, &now, 8, &out) == 0 && CPU_EQUAL(&out, &now));
    CHECK(cpuCoresLimited(&out, 8));
    CHECK(cpuCoresSession("0-4", &all, 8, &out) == 1 && CPU_EQUAL(&out, &now) && cpuCoresLimited(&out, 8));
    // a list this process could not have had (not inside what it has now), or a bad one: now
    CHECK(cpuCoresSession("5-7", &now, 8, &out) == 0 && CPU_EQUAL(&out, &now));
    CHECK(cpuCoresSession("junk", &all, 8, &out) == 0 && CPU_EQUAL(&out, &all) && !cpuCoresLimited(&out, 8));
    // every CPU given: the row is hidden; one machine with one CPU too
    CHECK(!cpuCoresLimited(&all, 8));
    cpu_set_t only = setOf("0", 1);
    CHECK(!cpuCoresLimited(&only, 1));
    cpu_set_t none;
    CPU_ZERO(&none);
    CHECK(!cpuCoresLimited(&none, 8));
}

// The walk over this process's threads: a thread with the session's CPUs goes to all and back, one with CPUs of its
// own stays. Needs two CPUs at least; the session is this machine's CPU 0 alone.
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static int g_stop;
static void* idle(void* arg) {
    (void)arg;
    pthread_mutex_lock(&g_lock);
    while (!g_stop) pthread_cond_wait(&g_cond, &g_lock);
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static void walk(void) {
    long online = sysconf(_SC_NPROCESSORS_ONLN);
    cpu_set_t was;
    if (online < 2 || online > CPU_SETSIZE || sched_getaffinity(0, sizeof was, &was) != 0 || !CPU_ISSET(0, &was)
        || !CPU_ISSET(1, &was)) {
        printf("cpu walk skipped: needs CPUs 0 and 1\n");
        return;
    }
    cpu_set_t session = setOf("0", (int)online), own = setOf("1", (int)online), all, got;
    CPU_ZERO(&all);
    for (int c = 0; c < online; c++) CPU_SET(c, &all);
    CHECK(sched_setaffinity(0, sizeof session, &session) == 0);
    pthread_t plain, mine;
    CHECK(pthread_create(&plain, NULL, idle, NULL) == 0);   // inherits the session's
    CHECK(pthread_create(&mine, NULL, idle, NULL) == 0);
    CHECK(pthread_setaffinity_np(mine, sizeof own, &own) == 0);
    int changed = -1, kept = -1, failed = -1;
    cpuCoresApply(1, &session, &all, &changed, &kept, &failed);
    // this thread and plain moved, mine left (at least: a runtime such as qemu-user may add threads of its own)
    CHECK(changed >= 2 && kept >= 1 && failed == 0);
    CHECK(sched_getaffinity(0, sizeof got, &got) == 0 && CPU_COUNT(&got) == online);
    CHECK(pthread_getaffinity_np(plain, sizeof got, &got) == 0 && CPU_EQUAL(&got, &all));
    CHECK(pthread_getaffinity_np(mine, sizeof got, &got) == 0 && CPU_EQUAL(&got, &own));
    cpuCoresApply(0, &session, &all, &changed, &kept, &failed);
    CHECK(changed >= 2 && kept >= 1 && failed == 0);
    CHECK(pthread_getaffinity_np(plain, sizeof got, &got) == 0 && CPU_EQUAL(&got, &session));
    CHECK(pthread_getaffinity_np(mine, sizeof got, &got) == 0 && CPU_EQUAL(&got, &own));
    // again: nothing to move
    cpuCoresApply(0, &session, &all, &changed, &kept, &failed);
    CHECK(kept >= 1 && failed == 0);
    pthread_mutex_lock(&g_lock);
    g_stop = 1;
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_lock);
    pthread_join(plain, NULL);
    pthread_join(mine, NULL);
    sched_setaffinity(0, sizeof was, &was);
}

// Native (lane flat-perf): the widened set is the session's and the fast CPUs it left out. The Frame's clocks
// (cpuinfo_max_freq, kHz): 0-1 2.27 GHz, 2-4 3.15, 5-6 2.96, 7 3.05.
static const long FRAME[8] = { 2265600, 2265600, 3148800, 3148800, 3148800, 2956800, 2956800, 3052800 };

static void fast(void) {
    char text[64];
    cpu_set_t out;
    // SteamOS 0.5.11: 0-4 (the slow pair in it): every CPU, 5-7 added
    cpu_set_t s04 = setOf("0-4", 8);
    CHECK(cpuCoresFastSet(&s04, FRAME, 8, &out) == 3);
    cpuCoresText(&out, 8, text, sizeof text);
    CHECK(strcmp(text, "0-7") == 0);
    // Dev 11's Frame: 3-7; 2 is as fast as 5-6, the slow pair 0-1 never
    cpu_set_t s37 = setOf("3-7", 8);
    CHECK(cpuCoresFastSet(&s37, FRAME, 8, &out) == 1);
    cpuCoresText(&out, 8, text, sizeof text);
    CHECK(strcmp(text, "2-7") == 0);
    // every fast core given already: nothing added, the session's
    cpu_set_t s27 = setOf("2-7", 8);
    CHECK(cpuCoresFastSet(&s27, FRAME, 8, &out) == 0 && CPU_EQUAL(&out, &s27));
    // only the prime core: nothing is as fast as 3.05 GHz but 2-4 (3.15)
    cpu_set_t s7 = setOf("7", 8);
    CHECK(cpuCoresFastSet(&s7, FRAME, 8, &out) == 3);
    cpuCoresText(&out, 8, text, sizeof text);
    CHECK(strcmp(text, "2-4,7") == 0);
    // the slow pair only: everything but... the slow cluster is the session's own; the rest added
    cpu_set_t s01 = setOf("0-1", 8);
    CHECK(cpuCoresFastSet(&s01, FRAME, 8, &out) == 6);
    // one kind of core: every left-out CPU counts
    static const long SAME[4] = { 1000, 1000, 1000, 1000 };
    cpu_set_t s0 = setOf("0", 4);
    CHECK(cpuCoresFastSet(&s0, SAME, 4, &out) == 3 && CPU_COUNT(&out) == 4);
    // a speed unknown: every CPU, as before
    static const long PART[4] = { 1000, 0, 2000, 2000 };
    CHECK(cpuCoresFastSet(&s0, PART, 4, &out) == -1 && CPU_COUNT(&out) == 4);
    // the walk's decisions against the widened set, not every CPU
    cpu_set_t all = setOf("0-7", 8), wide;
    cpuCoresFastSet(&s37, FRAME, 8, &wide);
    CHECK(cpuCoresThreadAction(&s37, &s37, &wide, 1) == CPU_THREAD_ALL);
    CHECK(cpuCoresThreadAction(&wide, &s37, &wide, 0) == CPU_THREAD_SESSION);
    CHECK(cpuCoresThreadAction(&all, &s37, &wide, 1) == CPU_THREAD_LEAVE);   // every CPU is a mask of its own now
}

// The speeds read from a sysfs tree: cpufreq first, cpu_capacity when a CPU has no cpufreq, none at all
static void writeFile(const char* path, const char* text) {
    FILE* f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void sysfs(void) {
    const char* tmp = getenv("TMPDIR");
    char base[512];
    snprintf(base, sizeof base, "%s/mlxr-cpucores-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    char* dir = mkdtemp(base);
    CHECK(dir != NULL);
    if (!dir) return;
    char p[700];
    long speed[4];
    for (int c = 0; c < 4; c++) {
        snprintf(p, sizeof p, "mkdir -p %s/cpu%d/cpufreq", dir, c);
        CHECK(system(p) == 0);
        snprintf(p, sizeof p, "%s/cpu%d/cpu_capacity", dir, c);
        writeFile(p, c < 2 ? "600\n" : "1024\n");
    }
    CHECK(cpuCoresReadSpeeds(dir, 4, speed) == CPU_SPEED_CAPACITY && speed[0] == 600 && speed[3] == 1024);
    for (int c = 0; c < 4; c++) {
        snprintf(p, sizeof p, "%s/cpu%d/cpufreq/cpuinfo_max_freq", dir, c);
        writeFile(p, c < 2 ? "2265600\n" : "3148800\n");
    }
    CHECK(cpuCoresReadSpeeds(dir, 4, speed) == CPU_SPEED_FREQ && speed[1] == 2265600 && speed[2] == 3148800);
    snprintf(p, sizeof p, "rm -rf %s", dir);
    CHECK(system(p) == 0);
    CHECK(cpuCoresReadSpeeds(dir, 4, speed) == CPU_SPEED_NONE && speed[0] == 0);
}

int main(void) {
    decides();
    fast();
    sysfs();
    perThread();
    lists();
    session();
    walk();
    return checksDone("m4 cpucores");
}
