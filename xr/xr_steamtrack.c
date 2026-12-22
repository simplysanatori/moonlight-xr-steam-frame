// Moonlight XR Native (lane steam-controller): see xr_steamtrack.h. GPLv3.
#define _GNU_SOURCE
#include "xr_steamtrack.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "mlxr_log.h"

extern char** environ;

// Asked again whether the driver is there, and a helper that ended is started again, after this long;
// one that keeps ending is left alone
#define LOOK_NS 15000000000LL
#define STARTS_MAX 5

struct ScTrack {
    pid_t pid;
    int fd;
    int64_t lookNs;
    int starts;
    unsigned char buf[sizeof(ScWire) * 64];
    int len;
    ScWire last;
    int have;
    int test;
};

ScTrack* scTrackNew(void) {
    ScTrack* t = calloc(1, sizeof(*t));
    if (t) t->fd = -1;
    return t;
}

static void stop(ScTrack* t) {
    if (t->fd >= 0) {
        close(t->fd);   // its next write fails, which ends it
        t->fd = -1;
    }
    if (t->pid > 0) {
        kill(t->pid, SIGTERM);
        // Ended by now or in a moment; not waited for in the frame loop (reaped by scTrackRead or the exit)
        if (waitpid(t->pid, NULL, WNOHANG) == t->pid) t->pid = 0;
    }
    t->len = 0;
    t->have = 0;
}

void scTrackFree(ScTrack* t) {
    if (!t) return;
    stop(t);
    for (int i = 0; t->pid > 0 && i < 50; i++) {
        if (waitpid(t->pid, NULL, WNOHANG) != 0) t->pid = 0;
        else usleep(10000);
    }
    free(t);
}

int scTrackDriverThere(const char* vrpath) {
    char path[1024];
    if (!vrpath) {
        const char* cfg = getenv("XDG_CONFIG_HOME");
        const char* home = getenv("HOME");
        if (cfg && *cfg) snprintf(path, sizeof(path), "%s/openvr/openvrpaths.vrpath", cfg);
        else snprintf(path, sizeof(path), "%s/.config/openvr/openvrpaths.vrpath", home ? home : "");
        vrpath = path;
    }
    FILE* f = fopen(vrpath, "r");
    if (!f) return 0;
    static char text[65536];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    // Every string that is a folder with a driver's manifest that says it is Controller Utils'
    for (char* p = strchr(text, '"'); p; p = strchr(p, '"')) {
        char* end = strchr(++p, '"');
        if (!end) break;
        char file[1200];
        if (*p == '/' && end - p < 1000) {
            snprintf(file, sizeof(file), "%.*s/driver.vrdrivermanifest", (int)(end - p), p);
            FILE* m = fopen(file, "r");
            if (m) {
                char manifest[2048];
                size_t k = fread(manifest, 1, sizeof(manifest) - 1, m);
                fclose(m);
                manifest[k] = 0;
                if (strstr(manifest, "\"controllerutils_native\"")) return 1;
            }
        }
        p = end + 1;
    }
    return 0;
}

int scTrackTake(unsigned char* buf, int* len, ScWire* out) {
    int n = *len / (int)sizeof(ScWire);
    if (n == 0) return 0;
    memcpy(out, buf + (size_t)(n - 1) * sizeof(ScWire), sizeof(*out));
    *len -= n * (int)sizeof(ScWire);
    memmove(buf, buf + (size_t)n * sizeof(ScWire), (size_t)*len);
    return out->magic == SC_WIRE_MAGIC ? 1 : -1;
}

static int toolPath(char* out, size_t cap) {
    const char* env = getenv("MLXR_FRAME_TOOLS");
    if (env && *env) return snprintf(out, cap, "%s", env) < (int)cap;
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n <= 0) return 0;
    out[n] = 0;
    char* sl = strrchr(out, '/');
    if (!sl || (size_t)(sl - out) + sizeof("/mlxr-frame-tools") > cap) return 0;
    strcpy(sl, "/mlxr-frame-tools");
    return access(out, X_OK) == 0;
}

// The environment without what makes SteamVR (and Steam's overlay) take the helper for the game
static char** helperEnv(void) {
    static const char* const DROP[] = { "SteamAppId=", "SteamGameId=", "SteamOverlayGameId=", "LD_PRELOAD=" };
    int n = 0;
    while (environ[n]) n++;
    char** e = calloc((size_t)n + 1, sizeof(char*));
    if (!e) return NULL;
    int k = 0;
    for (int i = 0; i < n; i++) {
        int drop = 0;
        for (int d = 0; d < (int)(sizeof(DROP) / sizeof(DROP[0])); d++) drop |= !strncmp(environ[i], DROP[d], strlen(DROP[d]));
        if (!drop) e[k++] = environ[i];
    }
    return e;
}

static void start(ScTrack* t) {
    char tool[1100];
    if (!toolPath(tool, sizeof(tool))) {
        MLOG_W("steam controller: Controller Utils is there, but no mlxr-frame-tools beside the client to read it with");
        t->starts = STARTS_MAX;
        return;
    }
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) return;
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], STDOUT_FILENO);
    char* argv[] = { tool, "steam-controller", NULL };
    char** env = helperEnv();
    pid_t pid = 0;
    int err = env ? posix_spawn(&pid, tool, &fa, NULL, argv, env) : ENOMEM;
    free(env);
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    t->starts++;
    if (err != 0) {
        close(p[0]);
        MLOG_W("steam controller: %s did not start: %s", tool, strerror(err));
        return;
    }
    t->pid = pid;
    t->fd = p[0];
    t->len = 0;
    MLOG_I("steam controller: Controller Utils' driver is there, its helper is process %d", (int)pid);
}

static void readPipe(ScTrack* t) {
    for (;;) {
        ssize_t n = read(t->fd, t->buf + t->len, sizeof(t->buf) - (size_t)t->len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return;   // nothing more for now
        if (n > 0) {
            t->len += (int)n;
            ScWire w;
            int got = scTrackTake(t->buf, &t->len, &w);
            if (got == 1) {
                t->last = w;
                t->have = 1;
            }
            if (got >= 0) continue;
            MLOG_W("steam controller: the helper sent something else");
            t->starts = STARTS_MAX;
        }
        int status = 0;
        int ended = waitpid(t->pid, &status, WNOHANG) == t->pid;
        MLOG_I("steam controller: the helper is gone%s%s", ended && WIFEXITED(status) ? ", exit " : "",
             ended && WIFEXITED(status) ? (WEXITSTATUS(status) == 0 ? "0" : "not 0 (its reason is on stderr)") : "");
        if (ended) t->pid = 0;
        stop(t);
        return;
    }
}

int scTrackRead(ScTrack* t, int wanted, int64_t now, ScWire* out) {
    if (t->test) {
        *out = t->last;
        return wanted && now - t->last.ns < SC_TRACK_FRESH_NS;
    }
    if (!wanted) {
        if (t->fd >= 0) stop(t);
        t->lookNs = 0;
        t->starts = 0;
        return 0;
    }
    if (t->fd < 0) {
        if (t->pid > 0 && waitpid(t->pid, NULL, WNOHANG) != 0) t->pid = 0;
        if (t->pid > 0 || t->starts >= STARTS_MAX || (t->lookNs != 0 && now - t->lookNs < LOOK_NS)) return 0;
        t->lookNs = now;
        if (!scTrackDriverThere(NULL)) return 0;
        start(t);
        if (t->fd < 0) return 0;
    }
    readPipe(t);
    if (!t->have || now - t->last.ns >= SC_TRACK_FRESH_NS) return 0;
    *out = t->last;
    return 1;
}

void scTrackTest(ScTrack* t, const ScWire* sample) {
    t->test = sample != NULL;
    if (sample) t->last = *sample;
}
