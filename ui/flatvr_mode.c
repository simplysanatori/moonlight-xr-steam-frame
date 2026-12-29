// Moonlight XR Native (lane flatvr-140): see flatvr_mode.h. GPLv3.
#include "flatvr_mode.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void flatvr_prefs_defaults(MlxrFlatVrPrefs* p) {
    p->start = MLXR_START_LAST;
    p->lastFlat = 0;
    p->flatWindow = 1;
}

const char* flatvr_start_name(MlxrStartMode m) {
    return m == MLXR_START_VR ? "vr" : m == MLXR_START_FLAT ? "flat" : "last";
}

int flatvr_start_parse(const char* s, MlxrStartMode* out) {
    if (!strcmp(s, "last")) *out = MLXR_START_LAST;
    else if (!strcmp(s, "vr")) *out = MLXR_START_VR;
    else if (!strcmp(s, "flat")) *out = MLXR_START_FLAT;
    else return 0;
    return 1;
}

static char* trim(char* s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char* e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

int flatvr_prefs_parse(const char* text, MlxrFlatVrPrefs* p) {
    int taken = 0;
    const char* at = text;
    while (at && *at) {
        const char* nl = strchr(at, '\n');
        size_t n = nl ? (size_t)(nl - at) : strlen(at);
        char line[256];
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, at, n);
        line[n] = 0;
        at = nl ? nl + 1 : NULL;
        char* l = trim(line);
        if (!*l || *l == '#' || *l == ';' || *l == '[') continue;
        char* eq = strchr(l, '=');
        if (!eq) continue;
        *eq = 0;
        char* k = trim(l);
        char* v = trim(eq + 1);
        MlxrStartMode m;
        if (!strcmp(k, "start_mode") && flatvr_start_parse(v, &m)) {
            p->start = m;
            taken++;
        }
        else if (!strcmp(k, "last_mode") && (!strcmp(v, "vr") || !strcmp(v, "flat"))) {
            p->lastFlat = !strcmp(v, "flat");
            taken++;
        }
        else if (!strcmp(k, "flat_window") && (!strcmp(v, "0") || !strcmp(v, "1"))) {
            p->flatWindow = v[0] == '1';
            taken++;
        }
    }
    return taken;
}

int flatvr_prefs_format(const MlxrFlatVrPrefs* p, char* buf, size_t cap) {
    return snprintf(buf, cap,
                    "# Moonlight XR for Frame: VR and the flat window (written by the headset and the flat window)\n"
                    "# start_mode: last (Last Used), vr or flat. last_mode: where the last stream was. flat_window: 0\n"
                    "# keeps every stream in VR, with no flat window.\n"
                    "start_mode = %s\nlast_mode = %s\nflat_window = %d\n",
                    flatvr_start_name(p->start), p->lastFlat ? "flat" : "vr", p->flatWindow ? 1 : 0);
}

static const char* dirOf(char* buf, size_t cap) {
    const char* dir = getenv("MLXR_CONFIG_DIR");
    if (dir && *dir) snprintf(buf, cap, "%s", dir);
    else {
        const char* home = getenv("HOME");
        snprintf(buf, cap, "%s/.config/moonlight-xr", home && *home ? home : ".");
    }
    return buf;
}

const char* flatvr_prefs_path(char* buf, size_t cap) {
    char d[900];
    snprintf(buf, cap, "%s/flatvr.ini", dirOf(d, sizeof(d)));
    return buf;
}

const char* flatvr_marker_path(char* buf, size_t cap) {
    char d[900];
    snprintf(buf, cap, "%s/flat-running", dirOf(d, sizeof(d)));
    return buf;
}

int flatvr_prefs_load(const char* path, MlxrFlatVrPrefs* p) {
    flatvr_prefs_defaults(p);
    FILE* f = fopen(path, "rb");
    if (!f) return errno == ENOENT ? 1 : -1;
    char text[4096];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    int bad = ferror(f);
    fclose(f);
    text[n] = 0;
    if (bad) return -1;
    flatvr_prefs_parse(text, p);
    return 0;
}

int flatvr_prefs_save(const char* path, const MlxrFlatVrPrefs* p) {
    char text[1024];
    int n = flatvr_prefs_format(p, text, sizeof(text));
    if (n <= 0 || n >= (int)sizeof(text)) return -1;
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char* slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        mkdir(dir, 0755); // config.ini's folder; the settings code makes the rest of the path
    }
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(text, 1, (size_t)n, f) == (size_t)n;
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int flatvr_resolve_start(const MlxrFlatVrPrefs* p, int once, int profile, int crashed, const char** why) {
    const char* w;
    int flat;
    if (!p->flatWindow) {
        w = "the flat window is off (flat_window = 0)";
        flat = 0;
    }
    else if (once == 0 || once == 1) {
        w = once ? "--start flat (this stream)" : "--start vr (this stream)";
        flat = once;
    }
    else if (profile == 1 && crashed) {
        w = "the stream's profile says Flat, but the last Flat run didn't close properly: VR once";
        flat = 0;
    }
    else if (profile == 0 || profile == 1) {
        w = profile ? "the stream's profile: Flat" : "the stream's profile: VR";
        flat = profile;
    }
    else if (p->start == MLXR_START_VR) {
        w = "Start Streams In: VR";
        flat = 0;
    }
    else if (p->start == MLXR_START_FLAT) {
        w = crashed ? "Start Streams In: Flat (the last Flat run didn't close properly, but Flat was chosen)"
                    : "Start Streams In: Flat";
        flat = 1;
    }
    else if (crashed && p->lastFlat) {
        w = "Last Used was Flat, but that run didn't close properly: VR once";
        flat = 0;
    }
    else {
        w = p->lastFlat ? "Last Used: Flat" : "Last Used: VR";
        flat = p->lastFlat;
    }
    if (why) *why = w;
    return flat;
}

int flatvr_crash_start(const MlxrFlatVrPrefs* p, int once, int profile, int crashed) {
    if (!crashed || flatvr_resolve_start(p, once, profile, 1, NULL)) return 0;
    return once < 0 && profile >= 0 ? profile == 1 : p->lastFlat;
}

int flatvr_last_used(int lastFlat, int flat, int byProfile, const MlxrFlatVrRun* r) {
    return byProfile && (r->switches == 0 || r->fellBack) ? lastFlat : flat;
}

int flatvr_leave_ack(const char* line, int asked) {
    static const char kAck[] = "MLXR_MODE_OK leave-flat";
    const size_t n = sizeof(kAck) - 1;
    if (!line || strncmp(line, kAck, n) != 0) return -1;
    const char* p = line + n;
    if (*p == 0) return asked;
    if (*p != ' ') return -1;
    char* end = NULL;
    long v = strtol(p + 1, &end, 10);
    if (end == p + 1 || *end != 0 || v < 1 || v > 1000000000L) return -1;
    return (int)v;
}

void flatvr_run_init(MlxrFlatVrRun* r, int startFlat) {
    memset(r, 0, sizeof(*r));
    r->flat = startFlat;
}

MlxrFlatVrNext flatvr_run_ended(MlxrFlatVrRun* r, int rc, MlxrFlatVrNotice* notice) {
    MlxrFlatVrNotice n = MLXR_FV_NOTICE_NONE;
    MlxrFlatVrNext next;
    int wasFlat = r->flat;
    r->runs++;
    if (rc == 0) {
        next = MLXR_NEXT_QUIT;
    }
    else if (rc == 2 && !wasFlat) { // XR_APP_SWITCH_FLAT from VR
        next = MLXR_NEXT_FLAT;
        r->switches++;
        r->fellBack = 0;
    }
    else if (rc == 3 && wasFlat) { // XR_APP_SWITCH_VR from the flat window
        next = MLXR_NEXT_VR;
        r->switches++;
        r->fellBack = 0;
    }
    else if (rc == 2 || rc == 3) {
        next = wasFlat ? MLXR_NEXT_FLAT : MLXR_NEXT_VR; // a switch to where it already is: run it again
    }
    else if (r->fellBack) {
        next = MLXR_NEXT_FAILED; // the way back failed too: no ping-pong
    }
    else if (wasFlat) {
        // A flat window that couldn't start (or died): VR, as a 1.3.4 run would be
        next = MLXR_NEXT_VR;
        r->fellBack = 1;
        if (r->runs > 1) n = MLXR_FV_NOTICE_FLAT_FAILED;
    }
    else if (r->runs > 1) {
        // VR after the flat window couldn't start: back to the flat window
        next = MLXR_NEXT_FLAT;
        r->fellBack = 1;
        n = MLXR_FV_NOTICE_VR_FAILED;
    }
    else {
        next = MLXR_NEXT_FAILED; // a VR start that failed: as 1.3.4 (no runtime, no headset)
    }
    if (next == MLXR_NEXT_VR) r->flat = 0;
    else if (next == MLXR_NEXT_FLAT) r->flat = 1;
    r->shownOnce = 0;
    if (notice) *notice = n;
    return next;
}

void flatvr_hold_init(MlxrHold* h) {
    h->downSinceMs = -1;
    h->fired = 0;
}

int flatvr_hold_update(MlxrHold* h, int down, int64_t nowMs, int64_t holdMs) {
    if (!down) {
        h->downSinceMs = -1;
        h->fired = 0;
        return 0;
    }
    if (h->downSinceMs < 0) h->downSinceMs = nowMs;
    if (!h->fired && nowMs - h->downSinceMs >= holdMs) {
        h->fired = 1;
        return 1;
    }
    return 0;
}
