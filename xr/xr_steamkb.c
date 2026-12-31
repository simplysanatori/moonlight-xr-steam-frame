// Moonlight XR Native (lane steamkb-160): see xr_steamkb.h. GPLv3.
#define _GNU_SOURCE
#include "xr_steamkb.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "flat_ui.h"
#include "xr_native.h"
#include "xr_renderer.h"

extern char** environ;

// No answer from the helper in this long: it isn't coming
#define OPEN_WAIT_NS 6000000000LL
// A helper told to close the keyboard is given this long
#define CLOSE_WAIT_NS 3000000000LL
#define PROBE_AFTER_NS 10000000000LL

#define PROBE_OFF 0
#define PROBE_ASKED 1
#define PROBE_RUNS 2

static int toolPath(char* out, size_t cap) {
    const char* env = getenv("MLXR_FRAME_TOOLS");
    if (env && *env) return snprintf(out, cap, "%s", env) < (int)cap && access(out, X_OK) == 0;
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n <= 0) return 0;
    out[n] = 0;
    char* sl = strrchr(out, '/');
    if (!sl || (size_t)(sl - out) + sizeof("/mlxr-frame-tools") > cap) return 0;
    strcpy(sl, "/mlxr-frame-tools");
    return access(out, X_OK) == 0;
}

void xrSteamKbStart(XrCtx* ctx, SteamKbKey key, SteamKbText text, void* user) {
    XrSteamKb* s = &ctx->steamKb;
    s->in = s->out = -1;
    s->key = key;
    s->text = text;
    s->user = user;
    const char* lib = getenv("MLXR_OPENVR_LIB");
    char tool[1100];
    const char* why = strstr(ctx->runtimeLabel, "SteamVR") == NULL ? "the runtime is not SteamVR"
            : access(lib && *lib ? lib : "/opt/steamvr/bin/linuxarm64/libopenvr_api.so", R_OK) != 0 ? "no OpenVR library"
            : !toolPath(tool, sizeof(tool)) ? "no mlxr-frame-tools beside the client" : NULL;
    s->dead = why ? COG_DEAD_NO_STEAMVR : COG_LIVE;
    const char* probe = getenv("MLXR_STEAM_KEYBOARD_PROBE");
    int probes = probe && probe[0] == '1';
    s->probe = probes && !why ? PROBE_ASKED : PROBE_OFF;
    if (s->setting != KEYBOARD_OURS || probes) {
        LOGEV("steam keyboard: %s%s%s", why ? "can't be used here, " : "can be asked for", why ? why : "",
              s->probe ? "; the probe starts 10 s into the stream" : "");
    }
}

int xrSteamKbUp(const XrCtx* ctx) {
    return ctx->steamKb.up && !ctx->steamKb.fullKb;
}

int xrSteamKbFocus(const XrCtx* ctx) {
    return ctx->sessionState == XR_SESSION_STATE_FOCUSED
            || (ctx->sessionState == XR_SESSION_STATE_VISIBLE && ctx->steamKb.up);
}

int xrSteamKbWhy(XrCtx* ctx) {
    const XrSteamKb* s = &ctx->steamKb;
    return s->dead != COG_LIVE ? s->dead
            : ctx->pointerSource != POINTER_SOURCE_CONTROLLER ? COG_DEAD_KB_HEAD : COG_LIVE;
}

// A program of the user's by this name, running
static int runs(const char* name) {
    DIR* d = opendir("/proc");
    int found = 0;
    for (struct dirent* e; d && !found && (e = readdir(d)) != NULL;) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        char path[300], comm[32];
        snprintf(path, sizeof(path), "/proc/%s/comm", e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        ssize_t n = read(fd, comm, sizeof(comm) - 1);
        close(fd);
        if (n <= 0) continue;
        comm[n] = 0;
        comm[strcspn(comm, "\n")] = 0;
        found = strcmp(comm, name) == 0;
    }
    if (d) closedir(d);
    return found;
}

int xrFullKeyboardFound(void) {
    const char* env = getenv("MLXR_FULL_KEYBOARD");
    if (env && *env) return access(env, X_OK) == 0;
    const char* home = getenv("HOME");
    char path[1100];
    return (home && snprintf(path, sizeof(path), "%s/.local/bin/framekeyboard", home) < (int)sizeof(path)
            && access(path, X_OK) == 0) || runs("framekeyboard");
}

int xrSteamKbChoose(XrCtx* ctx, int keyboard) {
    static const char* const NAMES[] = { "moonlight", "steam", "full_keyboard" };
    XrSteamKb* s = &ctx->steamKb;
    if (keyboard < KEYBOARD_OURS || keyboard > KEYBOARD_FULLKB) return 0;
    if (keyboard == KEYBOARD_FULLKB && !xrFullKeyboardFound()) {
        LOGEV("keyboard: full_keyboard from the panel, but it isn't installed: %s stays", NAMES[s->setting]);
        xrPanelsNoticeMore(ctx, ui_str(UIS_NATIVE_FULLKB_MISSING), ui_str(UIS_NATIVE_FULLKB_MISSING_MORE));
        return 0;
    }
    s->setting = keyboard;
    s->failed = s->noticed = 0;
    LOGEV("keyboard: %s from the panel", NAMES[keyboard]);
    return 1;
}

// The keyboards that work through this and can be told by where their own installers put them. That one is
// installed says nothing about which one Steam shows
static void sayOthers(XrSteamKb* s) {
    if (s->saidOthers) return;
    s->saidOthers = 1;
    static const struct { const char* name; const char* at; } KNOWN[] = {
        { "BetterFrame Keyboard", ".config/systemd/user/betterframe-overlay.service" },
        { "polykey", ".local/share/polykey/current" },
    };
    const char* home = getenv("HOME");
    for (size_t i = 0; home && i < sizeof(KNOWN) / sizeof(KNOWN[0]); i++) {
        char path[1100];
        snprintf(path, sizeof(path), "%s/%s", home, KNOWN[i].at);
        if (access(path, F_OK) == 0) LOGEV("steam keyboard: %s is installed", KNOWN[i].name);
    }
}

// The environment without what makes SteamVR (and Steam's overlay) take the helper for the game, and the game's
// app id by another name for the window route
static char** helperEnv(char* appid, size_t cap) {
    static const char* const DROP[] = { "SteamAppId=", "SteamGameId=", "SteamOverlayGameId=", "LD_PRELOAD=" };
    int n = 0;
    while (environ[n]) n++;
    char** e = calloc((size_t)n + 2, sizeof(char*));
    if (!e) return NULL;
    int k = 0;
    for (int i = 0; i < n; i++) {
        int drop = 0;
        for (size_t d = 0; d < sizeof(DROP) / sizeof(DROP[0]); d++) drop |= !strncmp(environ[i], DROP[d], strlen(DROP[d]));
        if (!drop) e[k++] = environ[i];
    }
    const char* app = getenv("SteamAppId");
    const char* game = getenv("SteamGameId");
    unsigned long long id = app && *app ? strtoull(app, NULL, 10) : 0;
    if (id == 0 && game) id = strtoull(game, NULL, 10) >> 32;   // a non-Steam shortcut's
    snprintf(appid, cap, "MLXR_STEAM_APPID=%llu", id);
    e[k] = appid;
    return e;
}

// The controls that open and close the keyboard, by name with commas: the helper watches them while SteamVR keeps the
// controllers from us. The pointer's table (xr_input.c pointerTable); no chords
static void keyboardButtons(const XrCtx* ctx, char* out, size_t cap) {
    const XrBindTable* t = ctx->oneHandKeys != 0 ? &ctx->bindOneHand[ctx->oneHandKeys - 1] : &ctx->bindRunTable[XR_BIND_MODE_POINTER];
    size_t n = 0;
    out[0] = 0;
    for (int i = 0; i < XR_BIND_SRC_COUNT; i++) {
        if (t->single[i].kind != XR_BIND_ACT_APP || t->single[i].code != XR_BIND_APP_KEYBOARD) continue;
        int w = snprintf(out + n, cap - n, "%s%s", n ? "," : "", xrBindSourceName(i));
        if (w < 0 || (size_t)w >= cap - n) {
            out[n] = 0;
            return;
        }
        n += (size_t)w;
    }
}

static int spawnHelper(XrCtx* ctx, const char* route) {
    XrSteamKb* s = &ctx->steamKb;
    char tool[1100], appid[64], buttons[256];
    int in[2], out[2];
    if (!toolPath(tool, sizeof(tool))) return ENOENT;
    if (pipe2(in, O_CLOEXEC) != 0) return errno;
    if (pipe2(out, O_CLOEXEC) != 0) {
        int err = errno;
        close(in[0]);
        close(in[1]);
        return err;
    }
    fcntl(out[0], F_SETFL, O_NONBLOCK);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&fa, out[1], STDOUT_FILENO);
    keyboardButtons(ctx, buttons, sizeof(buttons));
    char* argv[] = { tool, "steam-keyboard", (char*)route, buttons[0] && !strcmp(route, "overlay") ? buttons : NULL, NULL };
    char** env = helperEnv(appid, sizeof(appid));
    pid_t pid = 0;
    int err = env ? posix_spawn(&pid, tool, &fa, NULL, argv, env) : ENOMEM;
    free(env);
    posix_spawn_file_actions_destroy(&fa);
    close(in[0]);
    close(out[1]);
    if (err != 0) {
        close(in[1]);
        close(out[0]);
        return err;
    }
    s->pid = pid;
    s->in = in[1];
    s->out = out[0];
    s->lineLen = 0;
    LOGEV("steam keyboard: asked for (%s), its helper is process %d", route, (int)pid);
    return 0;
}

// Our ends of the pipes: the helper closes the keyboard, if it is still open, and ends
static void letGo(XrSteamKb* s, int64_t now) {
    if (s->in >= 0) close(s->in);
    if (s->out >= 0) close(s->out);
    if (s->in >= 0) s->closedNs = now;
    s->in = s->out = -1;
}

static void send(void* user, int vk, const char* text) {
    XrSteamKb* s = &((XrCtx*)user)->steamKb;
    if (vk) {
        s->keys++;
        if (s->key) {
            s->key(s->user, vk, 1, 0);
            s->key(s->user, vk, 0, 0);
        }
        return;
    }
    for (const char* p = text; *p; p++) s->texts += (*p & 0xC0) != 0x80;
    if (s->text) s->text(s->user, text);
}

// Nothing stays held on the PC
static void letKeysGo(XrSteamKb* s) {
    for (int vk = 1; vk < 256; vk++) {
        if (!(s->held[vk / 8] & 1u << (vk % 8))) continue;
        if (s->key) s->key(s->user, vk, 0, 0);
    }
    memset(s->held, 0, sizeof(s->held));
}

static void down(XrCtx* ctx, const char* why) {
    XrSteamKb* s = &ctx->steamKb;
    if (s->probe == PROBE_RUNS) s->probe = PROBE_OFF;   // once, however it ends
    int64_t now = nowNs();
    kbTextEnd(&s->typed, 1, send, ctx);
    letKeysGo(s);
    LOGEV("steam keyboard: closed (%s) after %.1f s: %d characters and %d keys, %d bytes left out, %d presses kept "
          "from the PC", why, s->opened ? (double)(now - s->openedNs) / 1e9 : 0.0, s->texts, s->keys,
          s->typed.dropped + s->typed.heldLen, s->kept);
    s->up = s->opened = 0;
    kbTextReset(&s->typed);
    letGo(s, now);
}

// Whether there is a PC to type to
static int streams(const XrCtx* ctx) {
    return ctx->streaming && ctx->launcher == LAUNCHER_NONE && !ctx->headsetOff && ctx->sessionRunning;
}

// Ours in its place, with one notice a session. dead: it won't be asked for again before the next one
static void fallBack(XrCtx* ctx, const char* why, int dead) {
    XrSteamKb* s = &ctx->steamKb;
    LOGW("steam keyboard: %s; ours opens instead%s", why, dead ? " from now on" : "");
    down(ctx, "failed");
    if (dead) s->failed = 1;
    if (!s->noticed) {
        s->noticed = 1;
        xrPanelsNoticeMore(ctx, ui_str(s->fullKb ? UIS_NATIVE_FULLKB_FAILED : UIS_NATIVE_STEAMKB_FAILED), ui_str(UIS_NATIVE_STEAMKB_FAILED_MORE));
    }
    if (!panelUp(ctx)) {
        ctx->kbOpen = 1;
        ctx->kbState = KB_STATE_LOWER;
        kbPlace(ctx);
    }
}

static int hexDigit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static void takeLine(XrCtx* ctx, const char* l) {
    XrSteamKb* s = &ctx->steamKb;
    if (strncmp(l, "text ", 5) == 0) {
        for (const char* p = l + 5; hexDigit(p[0]) >= 0 && hexDigit(p[1]) >= 0; p += 2) {
            char c = (char)(hexDigit(p[0]) << 4 | hexDigit(p[1]));
            kbTextFeed(&s->typed, &c, 1, send, ctx);
        }
    }
    else if (strncmp(l, "key ", 4) == 0 || strncmp(l, "char ", 5) == 0) {
        int vk = 0, isDown = 0, mods = 0, shift = 0;
        if (sscanf(strchr(l, ' ') + 1, "%d %d %d", &vk, &isDown, &mods) != 3 || vk <= 0 || vk > 255) return;
        if (l[0] == 'c' && !flatui_char_key((unsigned char)vk, &vk, &shift)) return;
        if (vk == 0xA0 || vk == 0xA1) return;   // Shift rides on the keys
        mods |= shift;
        kbTextEnd(&s->typed, 1, send, ctx);   // what was typed before it goes first
        unsigned char bit = (unsigned char)(1u << (vk % 8));
        if (isDown) {
            s->keys++;
            s->held[vk / 8] |= bit;
        }
        else s->held[vk / 8] &= (unsigned char)~bit;
        if (s->key) s->key(s->user, vk, isDown != 0, mods);
    }
    else if (strcmp(l, "steams") == 0) {
        LOGW("steam keyboard: Steam's own keyboard is up, not Full Keyboard");
        if (!s->noticed) {
            s->noticed = 1;
            xrPanelsNoticeMore(ctx, ui_str(UIS_NATIVE_FULLKB_FAILED), ui_str(UIS_NATIVE_FULLKB_STEAM_MORE));
        }
    }
    else if (strncmp(l, "dash ", 5) == 0) LOGEV("steam keyboard: closed the dashboard that came up with it (%s)", l + 5);
    else if (strncmp(l, "focus ", 6) == 0) {
        if (l[6] != '1') letKeysGo(s);
        LOGEV("steam keyboard: the helper's window %s the keyboard focus", l[6] == '1' ? "has" : "lost");
    }
    else if (strcmp(l, "open") == 0) {
        s->opened = 1;
        s->openedNs = nowNs();
        LOGEV("steam keyboard: open, %.0f ms after it was asked for", (double)(s->openedNs - s->askedNs) / 1e6);
    }
    else if (strncmp(l, "fail ", 5) == 0) fallBack(ctx, l + 5, 1);
    else if (strncmp(l, "busy ", 5) == 0) fallBack(ctx, l + 5, 0);
    else if (strncmp(l, "closed ", 7) == 0) down(ctx, l + 7);
    else if (strncmp(l, "press ", 6) == 0) down(ctx, "its button again");
    else if (strncmp(l, "button ", 7) == 0) LOGEV("steam keyboard: its button while it is up: %s", l + 7);
    else if (strncmp(l, "panel ", 6) == 0) LOGEV("steam keyboard: Full Keyboard is %s", l[6] == '1' ? "visible" : "not visible");
    else if (strncmp(l, "visible ", 8) == 0) LOGEV("steam keyboard: %s", l[8] == '1' ? "visible" : "not visible");
    else if (strncmp(l, "other ", 6) == 0) LOGEV("steam keyboard: another keyboard is up in its place (%s)", l + 6);
    else if (strncmp(l, "log ", 4) == 0) LOGEV("steam keyboard probe: %s", l + 4);
    else if (strncmp(l, "note ", 5) == 0) xrPanelsNotice(ctx, l + 5);
    else LOGW("steam keyboard: the helper said something else");
}

// closing: we are the ones closing it, so its end is no failure
static void readHelper(XrCtx* ctx, int closing) {
    XrSteamKb* s = &ctx->steamKb;
    int got = 0;
    while (s->out >= 0) {
        ssize_t n = read(s->out, s->line + s->lineLen, sizeof(s->line) - 1 - (size_t)s->lineLen);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) break;   // nothing more for now
        if (n == 0 && closing) return;
        if (n == 0) {
            if (s->probe == PROBE_RUNS) down(ctx, "the probe is done");
            else fallBack(ctx, s->opened ? "its helper ended" : "its helper ended without a word", !s->opened);
            return;
        }
        got = 1;
        s->lineLen += (int)n;
        s->line[s->lineLen] = 0;
        char* from = s->line;
        for (char* nl; s->out >= 0 && (nl = strchr(from, '\n')) != NULL; from = nl + 1) {
            *nl = 0;
            takeLine(ctx, from);
        }
        if (s->out < 0) return;   // that was its last
        s->lineLen = (int)strlen(from);
        memmove(s->line, from, (size_t)s->lineLen + 1);
        if (s->lineLen >= (int)sizeof(s->line) - 1) s->lineLen = 0;   // no line of ours is that long
    }
    if (s->up) kbTextEnd(&s->typed, !got, send, ctx);
}

int xrSteamKbToggle(XrCtx* ctx, const char* from) {
    XrSteamKb* s = &ctx->steamKb;
    if (s->up) {
        if (s->probe != PROBE_RUNS) xrSteamKbHide(ctx, from);
        return 1;
    }
    // (with a panel up, our keyboard included, or no PC to type to, it is ours)
    if (s->setting == KEYBOARD_OURS || s->failed || panelUp(ctx) || !streams(ctx) || xrSteamKbWhy(ctx) != COG_LIVE) return 0;
    if (s->setting == KEYBOARD_FULLKB && !xrFullKeyboardFound()) {   // each time: it may be installed meanwhile
        LOGW("steam keyboard: Full Keyboard isn't installed; ours opens instead");
        xrPanelsNoticeMore(ctx, ui_str(UIS_NATIVE_FULLKB_MISSING), ui_str(UIS_NATIVE_STEAMKB_FAILED_MORE));
        return 0;
    }
    s->fullKb = s->setting == KEYBOARD_FULLKB;
    if (!s->fullKb) sayOthers(s);
    s->up = 1;
    s->opened = 0;
    s->askedNs = nowNs();
    s->texts = s->keys = s->kept = 0;
    kbTextReset(&s->typed);
    LOGEV("steam keyboard: wanted by %s", from);
    return 1;
}

void xrSteamKbHide(XrCtx* ctx, const char* why) {
    if (!ctx->steamKb.up) return;
    readHelper(ctx, 1);   // what was typed just before
    if (ctx->steamKb.up) down(ctx, why);
}

void xrSteamKbSession(XrCtx* ctx, int was, int is) {
    static const char* const NAMES[] = { "UNKNOWN", "IDLE", "READY", "SYNCHRONIZED", "VISIBLE", "FOCUSED", "STOPPING", "LOSS_PENDING", "EXITING" };
    const XrSteamKb* s = &ctx->steamKb;
    if (!s->up) return;
    int n = (int)(sizeof(NAMES) / sizeof(NAMES[0]));
    LOGEV("steam keyboard%s: our session %s -> %s while it is up", s->probe == PROBE_RUNS ? " probe" : "",
          was >= 0 && was < n ? NAMES[was] : "?", is >= 0 && is < n ? NAMES[is] : "?");
}

// The helper before this one, told to close, is over
static void reap(XrSteamKb* s, int64_t now) {
    if (s->pid <= 0 || s->out >= 0) return;
    if (waitpid(s->pid, NULL, WNOHANG) != 0) s->pid = 0;
    else if (now - s->closedNs > CLOSE_WAIT_NS) {
        LOGW("steam keyboard: its helper doesn't end, stopped");
        kill(s->pid, SIGKILL);
        s->closedNs = now;
    }
}

static void probeStep(XrCtx* ctx, int64_t now) {
    XrSteamKb* s = &ctx->steamKb;
    if (ctx->sessionState != XR_SESSION_STATE_FOCUSED || !ctx->streaming || ctx->headsetOff || s->up || panelUp(ctx)) {
        s->probeNs = 0;
        return;
    }
    if (s->probeNs == 0) s->probeNs = now;
    if (now - s->probeNs < PROBE_AFTER_NS) return;
    s->probe = PROBE_RUNS;
    s->up = s->opened = 1;
    s->fullKb = 0;
    s->askedNs = s->openedNs = now;
    s->texts = s->keys = s->kept = 0;
    LOGEV("steam keyboard probe: starting");
}

void xrSteamKbFrame(XrCtx* ctx, int64_t now) {
    XrSteamKb* s = &ctx->steamKb;
    if (s->probe == PROBE_ASKED) probeStep(ctx, now);
    if (!s->up && s->pid <= 0) return;
    reap(s, now);
    if (!s->up) return;
    if (!streams(ctx)) {
        xrSteamKbHide(ctx, "no stream to type to");
        return;
    }
    // A panel of ours: some of them type on our keyboard. The probe goes on
    if (panelUp(ctx) && s->probe != PROBE_RUNS) {
        xrSteamKbHide(ctx, "a panel opened");
        return;
    }
    if (s->out < 0) {
        if (s->pid > 0) return;   // the last one first: its closing would close this one's
        const char* route = getenv("MLXR_STEAM_KEYBOARD_ROUTE");
        int err = spawnHelper(ctx, s->probe == PROBE_RUNS ? "probe" : route && *route ? route : s->fullKb ? "keys" : "overlay");
        if (err != 0) {
            fallBack(ctx, strerror(err), 1);
            return;
        }
    }
    readHelper(ctx, 0);
    if (s->up && !s->opened && now - s->askedNs > OPEN_WAIT_NS) fallBack(ctx, "no answer from SteamVR", 1);
}

void xrSteamKbDestroy(XrCtx* ctx) {
    XrSteamKb* s = &ctx->steamKb;
    if (s->up) down(ctx, "the session ends");
    // It closes the keyboard in a moment: given it, or Steam's would be left standing
    for (int i = 0; s->pid > 0 && i < 100; i++) {
        if (waitpid(s->pid, NULL, WNOHANG) != 0) s->pid = 0;
        else usleep(10000);
    }
    if (s->pid > 0) {
        LOGW("steam keyboard: its helper does not end, stopping it");
        kill(s->pid, SIGKILL);
        waitpid(s->pid, NULL, 0);
    }
    s->pid = 0;
}
