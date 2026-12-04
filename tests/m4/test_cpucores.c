// Moonlight XR Native (1.4.0): Use all CPU cores' decisions (app/cpu_cores.h): what decides, what each thread
// gets (the depth model's own CPUs left alone), the session's CPUs over the client's restart, when the row shows,
// and the walk over this process's threads. GPLv3.
#include "cpu_cores.h"

#include <pthread.h>
#include <stdio.h>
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
    cpuCoresApply(1, &session, (int)online, &changed, &kept, &failed);
    // this thread and plain moved, mine left (at least: a runtime such as qemu-user may add threads of its own)
    CHECK(changed >= 2 && kept >= 1 && failed == 0);
    CHECK(sched_getaffinity(0, sizeof got, &got) == 0 && CPU_COUNT(&got) == online);
    CHECK(pthread_getaffinity_np(plain, sizeof got, &got) == 0 && CPU_EQUAL(&got, &all));
    CHECK(pthread_getaffinity_np(mine, sizeof got, &got) == 0 && CPU_EQUAL(&got, &own));
    cpuCoresApply(0, &session, (int)online, &changed, &kept, &failed);
    CHECK(changed >= 2 && kept >= 1 && failed == 0);
    CHECK(pthread_getaffinity_np(plain, sizeof got, &got) == 0 && CPU_EQUAL(&got, &session));
    CHECK(pthread_getaffinity_np(mine, sizeof got, &got) == 0 && CPU_EQUAL(&got, &own));
    // again: nothing to move
    cpuCoresApply(0, &session, (int)online, &changed, &kept, &failed);
    CHECK(kept >= 1 && failed == 0);
    pthread_mutex_lock(&g_lock);
    g_stop = 1;
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_lock);
    pthread_join(plain, NULL);
    pthread_join(mine, NULL);
    sched_setaffinity(0, sizeof was, &was);
}

int main(void) {
    decides();
    perThread();
    lists();
    session();
    walk();
    return checksDone("m4 cpucores");
}
