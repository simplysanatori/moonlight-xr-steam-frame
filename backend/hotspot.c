/* The Frame's Wireless Adapter hotspot paused while a stream goes over Wi-Fi (hotspot.h). GPLv3. */
#define _GNU_SOURCE
#include "hotspot.h"

#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "internal.h"
#include "netpath.h"

/* ---------------------------------------------------------------- the state's JSON */

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

/* Past a JSON string starting at its opening quote; NULL when it never ends */
static const char *skip_string(const char *p)
{
    for (p++; *p; p++) {
        if (*p == '\\') {
            if (!p[1]) return NULL;
            p++;
        }
        else if (*p == '"') return p + 1;
    }
    return NULL;
}

/* Unescape a JSON string starting at its opening quote into out (NUL-terminated). Rejects control chars (\0,\t,\r,\n)
 * so socket tab framing cannot be broken. Returns pointer past closing quote, or NULL on error/overflow, with out
 * left empty (never a prefix of the value). */
static const char *copy_json_string(const char *p, char *out, size_t cap)
{
    if (cap == 0) return NULL;
    out[0] = 0;
    if (*p != '"') return NULL;
    size_t n = 0;
    for (p++; *p; p++) {
        char c;
        if (*p == '"') {
            out[n] = 0;
            return p + 1;
        }
        if (*p == '\\') {
            p++;
            if (!*p) break;
            switch (*p) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            default: c = 0; break; /* control escapes (\n, \t, \r, \u) rejected */
            }
        }
        else {
            c = *p;
        }
        if ((unsigned char)c < 0x20) break;
        if (n + 1 >= cap) break;
        out[n++] = c;
    }
    explicit_bzero(out, n + 1);
    return NULL;
}

/* Skip any JSON value (string, object, array, primitive); NULL on malformed input */
static const char *skip_value(const char *p)
{
    p = skip_ws(p);
    if (!*p) return NULL;
    if (*p == '"') return skip_string(p);
    if (*p == '{' || *p == '[') {
        int depth = 1;
        for (p++; *p && depth > 0; ) {
            if (*p == '"') {
                p = skip_string(p);
                if (!p) return NULL;
            }
            else {
                if (*p == '{' || *p == '[') depth++;
                else if (*p == '}' || *p == ']') depth--;
                p++;
            }
        }
        return depth == 0 ? p : NULL;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
    return p;
}

int mlxr_hotspot_parse_clients(const char *json)
{
    if (!json) return -1;
    /* the key "clients" (as a key: a string followed by a colon), anywhere; strings are skipped whole so a
     * password or an SSID that reads "clients" is never taken for it */
    const char *p = json;
    while (*p) {
        if (*p != '"') { p++; continue; }
        const char *end = skip_string(p);
        if (!end) return -1;
        bool isKey = (size_t)(end - p) == strlen("\"clients\"") && strncmp(p, "\"clients\"", 9) == 0;
        p = skip_ws(end);
        if (!isKey || *p != ':') continue;
        p = skip_ws(p + 1);
        if (*p >= '0' && *p <= '9') return (int)strtol(p, NULL, 10);
        if (*p != '[') return -1;
        /* the array's top-level entries */
        int depth = 0, n = 0, any = 0;
        for (p++; *p; ) {
            p = skip_ws(p);
            if (!*p) return -1;
            if (*p == '"') {
                if (depth == 0 && !any) any = 1;
                p = skip_string(p);
                if (!p) return -1;
                continue;
            }
            if (*p == '[' || *p == '{') { if (depth == 0 && !any) any = 1; depth++; p++; continue; }
            if (*p == ']' || *p == '}') {
                if (depth == 0) return *p == ']' ? n + any : -1;
                depth--;
                p++;
                continue;
            }
            if (*p == ',' && depth == 0) { n += any; any = 0; p++; continue; }
            if (depth == 0) any = 1;
            p++;
        }
        return -1;
    }
    return -1;
}

/* Whitelisted softapmanager create arguments */
static const char *safe_mode(const char *s)
{
    if (s && strcasecmp(s, "hbs") == 0) return "hbs";
    if (s && strcasecmp(s, "scs") == 0) return "scs";
    return "hbs6";
}

static const char *safe_route(const char *s)
{
    if (s && strcasecmp(s, "nat") == 0) return "nat";
    return "noroute";
}

/* Parse "ap" object ("SSID", "password") and "status" object ("mode", "route", "stations") from top-level state JSON.
 * Reading SSID strictly inside "ap" guarantees we never pick up "sta"."SSID" (the user's home Wi-Fi name). */
static void parse_state_objects(const char *json, char ssid[64], char pw[128], char mode[16], char route[16],
                                int *stations)
{
    ssid[0] = 0;
    pw[0] = 0;
    mlxr_strlcpy(mode, "hbs6", 16);
    mlxr_strlcpy(route, "noroute", 16);
    if (stations) *stations = 0;
    if (!json) return;
    int credsBad = 0;
    const char *p = skip_ws(json);
    if (*p != '{') return;
    p++;
    while (*p) {
        p = skip_ws(p);
        if (!*p || *p == '}') break;
        if (*p == ',') { p++; continue; }
        if (*p != '"') break;
        char topKey[32] = "";
        p = copy_json_string(p, topKey, sizeof topKey);
        if (!p) break;
        p = skip_ws(p);
        if (*p != ':') break;
        p = skip_ws(p + 1);
        int isAp = strcmp(topKey, "ap") == 0;
        int isStatus = strcmp(topKey, "status") == 0;
        if ((isAp || isStatus) && *p == '{') {
            p++;
            while (*p) {
                p = skip_ws(p);
                if (!*p || *p == '}') { if (*p == '}') p++; break; }
                if (*p == ',') { p++; continue; }
                if (*p != '"') { p = skip_value(p); if (!p) return; continue; }
                char subKey[32] = "";
                const char *after = copy_json_string(p, subKey, sizeof subKey);
                if (!after) { p = skip_string(p); if (!p) return; continue; }
                p = skip_ws(after);
                if (*p != ':') return;
                p = skip_ws(p + 1);
                if (isAp && (strcmp(subKey, "SSID") == 0 || strcmp(subKey, "password") == 0) && *p == '"') {
                    /* a value this can't copy whole means no credentials at all (an AP torn down could not be
                     * created again as it was), and none taken from a later key either */
                    int isSsid = strcmp(subKey, "SSID") == 0;
                    const char *e = credsBad ? NULL : copy_json_string(p, isSsid ? ssid : pw, isSsid ? 64 : 128);
                    if (!e) {
                        credsBad = 1;
                        explicit_bzero(ssid, 64);
                        explicit_bzero(pw, 128);
                    }
                    p = e ? e : skip_string(p);
                }
                else if (isStatus && strcmp(subKey, "mode") == 0 && *p == '"') {
                    char tmp[32] = "";
                    const char *e = copy_json_string(p, tmp, sizeof tmp);
                    if (e) mlxr_strlcpy(mode, safe_mode(tmp), 16);
                    p = e ? e : skip_string(p);
                }
                else if (isStatus && strcmp(subKey, "route") == 0 && *p == '"') {
                    char tmp[32] = "";
                    const char *e = copy_json_string(p, tmp, sizeof tmp);
                    if (e) mlxr_strlcpy(route, safe_route(tmp), 16);
                    p = e ? e : skip_string(p);
                }
                else if (isStatus && strcmp(subKey, "stations") == 0 && *p >= '0' && *p <= '9') {
                    if (stations) *stations = (int)strtol(p, NULL, 10);
                    p = skip_value(p);
                }
                else {
                    p = skip_value(p);
                }
                if (!p) return;
            }
        }
        else {
            p = skip_value(p);
            if (!p) break;
        }
    }
}

int mlxr_hotspot_decide(const mlxr_hotspot_facts *f, const char **why)
{
    int r;
    const char *w;
    if (!f->setting) r = MLXR_HOTSPOT_SETTING_OFF, w = "the setting is off";
    else if (!f->via_station) r = MLXR_HOTSPOT_NOT_STATION, w = "the stream doesn't go over a Wi-Fi network";
    else if (!f->ap_up) r = MLXR_HOTSPOT_AP_DOWN, w = "the hotspot isn't running";
    else if (!f->state_read || f->clients < 0)
        r = MLXR_HOTSPOT_NO_STATE, w = "softapmanager state gave no answer it understood: left as is";
    else if (f->clients > 0) r = MLXR_HOTSPOT_HAS_CLIENTS, w = "something is connected to it (the adapter?): left on";
    else r = MLXR_HOTSPOT_TEARDOWN, w = "nothing is connected to it";
    if (why) *why = w;
    return r;
}

/* ---------------------------------------------------------------- the system side */

static const char *sock_path(void)
{
    const char *e = getenv("MLXR_SOFTAP_SOCK");
    return e && *e ? e : "/var/run/softapmanager.socket";
}

static const char *ap_name(void)
{
    const char *e = getenv("MLXR_HOTSPOT_AP");
    return e && *e ? e : "wlanap";
}

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

const char *mlxr_hotspot_marker_path(char *buf, size_t cap)
{
    const char *dir = getenv("MLXR_CONFIG_DIR");
    if (dir && *dir) snprintf(buf, cap, "%s/hotspot-off", dir);
    else {
        const char *home = getenv("HOME");
        snprintf(buf, cap, "%s/.config/moonlight-xr/hotspot-off", home && *home ? home : ".");
    }
    return buf;
}

/* Talk directly to softapmanager's Unix socket (same wire protocol as /usr/bin/softapcmd: tab-separated tokens ending
 * in NUL). Never forks, never exposes credentials in argv or /proc/pid/cmdline. */
static bool softap_rpc(const char *req, size_t req_len, char *out, size_t cap, int timeout_ms)
{
    if (out && cap) out[0] = 0;
    const char *path = sock_path();
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    if (strlen(path) >= sizeof sa.sun_path) return false;
    sa.sun_family = AF_UNIX;
    mlxr_strlcpy(sa.sun_path, path, sizeof sa.sun_path);

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return false;
    }
    size_t sent = 0;
    while (sent < req_len) {
        ssize_t n = send(fd, req + sent, req_len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        sent += (size_t)n;
    }
    bool ok = false;
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    int pr = poll(&pfd, 1, timeout_ms);
    if (pr > 0 && (pfd.revents & POLLIN)) {
        char tmp[64];
        char *dst = (out && cap > 1) ? out : tmp;
        size_t lim = (out && cap > 1) ? cap - 1 : sizeof tmp - 1;
        ssize_t n = read(fd, dst, lim);
        if (n > 0) {
            dst[n] = 0;
            ok = true;
        }
    }
    close(fd);
    return ok;
}

static int read_state(bool *ran, char ssid[64], char pw[128], char mode[16], char route[16])
{
    ssid[0] = 0;
    pw[0] = 0;
    mlxr_strlcpy(mode, "hbs6", 16);
    mlxr_strlcpy(route, "noroute", 16);
    char *out = calloc(1, 8192);
    if (!out) { *ran = false; return -1; }
    static const char REQ[] = "state";
    *ran = softap_rpc(REQ, sizeof REQ, out, 8192, 5000);
    int n = *ran ? mlxr_hotspot_parse_clients(out) : -1;
    int st = 0;
    if (*ran && n >= 0) {
        parse_state_objects(out, ssid, pw, mode, route, &st);
        if (st > n) n = st;
    }
    explicit_bzero(out, 8192);
    free(out);
    return n;
}

static bool send_teardown(void)
{
    static const char REQ[] = "teardown";
    char out[256];
    bool ok = softap_rpc(REQ, sizeof REQ, out, sizeof out, 5000);
    return ok && strncmp(out, "1\t", 2) == 0;
}

/* The create request into req (its trailing NUL included in the length); 0 when it can't be made */
static size_t build_create(char *req, size_t cap, const char *ssid, const char *pw, const char *mode, const char *route)
{
    if (!ssid || !ssid[0] || !pw || !pw[0]) return 0;
    int len = snprintf(req, cap, "create\t%s\t%s\t%s\t%s", ssid, pw, safe_mode(mode), safe_route(route));
    if (len <= 0 || (size_t)len + 1 > cap) {
        explicit_bzero(req, cap);
        return 0;
    }
    return (size_t)len + 1;
}

/* One try; the caller logs */
static bool send_create(const char *ssid, const char *pw, const char *mode, const char *route, int timeout_ms)
{
    char req[320];
    size_t len = build_create(req, sizeof req, ssid, pw, mode, route);
    if (!len) return false;
    char out[256];
    bool ok = softap_rpc(req, len, out, sizeof out, timeout_ms) && strncmp(out, "1\t", 2) == 0;
    explicit_bzero(req, sizeof req);
    return ok;
}

/* ---------------------------------------------------------------- a fatal signal */

/* The create request for a crash with the AP torn down (mlxr_hotspot_fatal_restore), made when it goes down and
 * wiped when it is created again: process RAM only, as the guard's copy. Its length is set last and taken first. */
static char g_fatalReq[320];
static struct sockaddr_un g_fatalSa;
static char g_fatalMarker[600];
static atomic_size_t g_fatalLen;

static void fatal_disarm(void)
{
    atomic_store(&g_fatalLen, 0);
    explicit_bzero(g_fatalReq, sizeof g_fatalReq);
}

static void fatal_arm(const mlxr_hotspot_guard *g)
{
    fatal_disarm();
    const char *path = sock_path();
    if (strlen(path) >= sizeof g_fatalSa.sun_path) return;
    memset(&g_fatalSa, 0, sizeof g_fatalSa);
    g_fatalSa.sun_family = AF_UNIX;
    mlxr_strlcpy(g_fatalSa.sun_path, path, sizeof g_fatalSa.sun_path);
    mlxr_hotspot_marker_path(g_fatalMarker, sizeof g_fatalMarker);
    size_t len = build_create(g_fatalReq, sizeof g_fatalReq, g->ssid, g->password, g->mode, g->route);
    if (len) atomic_store(&g_fatalLen, len);
}

/* Async-signal-safe calls only: socket, connect, send, poll, read, close, unlink. No log. */
void mlxr_hotspot_fatal_restore(void)
{
    size_t len = atomic_exchange(&g_fatalLen, 0);
    if (!len) return;
    int e = errno;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        if (connect(fd, (struct sockaddr *)&g_fatalSa, sizeof g_fatalSa) == 0) {
            size_t sent = 0;
            while (sent < len) {
                ssize_t n = send(fd, g_fatalReq + sent, len - sent, MSG_NOSIGNAL);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                sent += (size_t)n;
            }
            /* the answer is waited for (a short while: the crash handler's alarm ends the process at 5 s), so
             * softapmanager never writes it to a closed socket; the marker goes when the AP is back */
            struct pollfd pfd = { .fd = fd, .events = POLLIN };
            char out[8];
            if (sent == len && poll(&pfd, 1, 1500) > 0 && (pfd.revents & POLLIN) && read(fd, out, sizeof out) >= 2 &&
                out[0] == '1' && out[1] == '\t')
                unlink(g_fatalMarker);
        }
        close(fd);
    }
    for (volatile char *q = g_fatalReq; q < g_fatalReq + sizeof g_fatalReq; q++) *q = 0;
    errno = e;
}

void mlxr_hotspot_begin(mlxr_hotspot_guard *g, const char *host_addr, bool setting)
{
    bool wasActive = g->active;
    if (!wasActive) explicit_bzero(g, sizeof *g);
    mlxr_hotspot_facts f = { 0 };
    f.setting = setting;
    f.clients = -1;
    const char *why = NULL;
    if (!setting) {
        if (wasActive) mlxr_hotspot_end(g);
        mlxr_hotspot_decide(&f, &why);
        mlxr_log(1, "hotspot: left as is (%s)", why);
        return;
    }
    mlxr_netifs *t = malloc(sizeof *t);
    if (!t) return;
    mlxr_netifs_read(t);
    const mlxr_netif *via = NULL;
    mlxr_net_classify(t, host_addr, &via);
    char viaName[16] = "none";
    if (via) {
        mlxr_strlcpy(viaName, via->name, sizeof viaName);
        f.via_station = via->wifi && via->wifi_type != 2 && strcmp(via->name, ap_name()) != 0;
    }
    for (int i = 0; i < t->n; i++)
        if (strcmp(t->v[i].name, ap_name()) == 0) f.ap_up = t->v[i].up;
    free(t);
    mlxr_hotspot_apply(g, &f, viaName);
}

void mlxr_hotspot_apply(mlxr_hotspot_guard *g, mlxr_hotspot_facts *fp, const char *viaName)
{
    mlxr_hotspot_facts f = *fp;
    if (g->active) {
        if (f.setting && f.via_station) {
            mlxr_log(1, "hotspot: still off across reconnect (stream over %s)", viaName);
            return;
        }
        mlxr_hotspot_end(g);
    }
    const char *why = NULL;
    bool ran = false;
    char ssid[64] = "", pw[128] = "", mode[16] = "hbs6", route[16] = "noroute";
    if (f.via_station && f.ap_up) f.clients = read_state(&ran, ssid, pw, mode, route);
    f.state_read = ran;
    *fp = f;
    int r = mlxr_hotspot_decide(&f, &why);
    char clients[24] = "not asked";
    if (f.via_station && f.ap_up) {
        if (f.clients >= 0) snprintf(clients, sizeof clients, "%d", f.clients);
        else snprintf(clients, sizeof clients, "%s", ran ? "not understood" : "no answer");
    }
    mlxr_log(1, "hotspot: the stream goes over %s (%s); %s %s; clients %s", viaName,
             f.via_station ? "a Wi-Fi network" : "not a Wi-Fi network", ap_name(), f.ap_up ? "up" : "down or missing",
             clients);
    if (r != MLXR_HOTSPOT_TEARDOWN) {
        mlxr_log(1, "hotspot: left as is (%s)", why);
        explicit_bzero(ssid, sizeof ssid);
        explicit_bzero(pw, sizeof pw);
        return;
    }
    if (!ssid[0] || !pw[0]) {
        mlxr_log(1, "hotspot: left as is (softapmanager state gave no AP credentials to restore)");
        explicit_bzero(ssid, sizeof ssid);
        explicit_bzero(pw, sizeof pw);
        return;
    }
    /* Marker note only (never stores SSID or password) */
    char mp[600];
    mlxr_hotspot_marker_path(mp, sizeof mp);
    FILE *m = fopen(mp, "w");
    if (m) {
        fprintf(m, "paused\n");
        fclose(m);
    }
    if (send_teardown()) {
        g->active = true;
        g->torndown_ms = mono_ms();
        mlxr_strlcpy(g->ssid, ssid, sizeof g->ssid);
        mlxr_strlcpy(g->password, pw, sizeof g->password);
        mlxr_strlcpy(g->mode, mode, sizeof g->mode);
        mlxr_strlcpy(g->route, route, sizeof g->route);
        fatal_arm(g);
        mlxr_log(1, "hotspot: turned off for the stream (%s); created again when it ends", why);
    }
    else {
        mlxr_log(1, "hotspot: softapmanager teardown failed: left as is");
        unlink(mp);
    }
    explicit_bzero(ssid, sizeof ssid);
    explicit_bzero(pw, sizeof pw);
}

void mlxr_hotspot_end(mlxr_hotspot_guard *g)
{
    if (!g->active) {
        explicit_bzero(g, sizeof *g);
        return;
    }
    /* Give softapmanager time to finish stopping hostapd if the stream ended right after starting */
    int64_t elapsed = mono_ms() - g->torndown_ms;
    if (elapsed >= 0 && elapsed < 1500 && !getenv("MLXR_HOTSPOT_NO_SETTLE"))
        usleep((useconds_t)((1500 - elapsed) * 1000));
    /* A few tries with a short wait between (softapmanager may still be busy), 6 s at the most in all: this runs on
     * the stream's worker thread and at exit. The credentials go after the last try either way; the marker stays
     * when every try failed. */
    static const int WAIT_MS[] = { 250, 750, 1500 };
    const int tries = (int)(sizeof WAIT_MS / sizeof WAIT_MS[0]) + 1;
    bool noWait = getenv("MLXR_HOTSPOT_NO_SETTLE") != NULL;
    int64_t deadline = mono_ms() + 6000;
    bool ok = false;
    int i = 0;
    for (;;) {
        int64_t left = deadline - mono_ms();
        ok = send_create(g->ssid, g->password, g->mode, g->route, left < 5000 ? (int)(left > 0 ? left : 0) : 5000);
        if (ok || ++i >= tries) break;
        int wait = noWait ? 0 : WAIT_MS[i - 1];
        if (deadline - mono_ms() <= wait) break;
        mlxr_log(1, "hotspot: create failed (try %d of %d): trying again", i, tries);
        if (wait) usleep((useconds_t)wait * 1000);
    }
    const char *m = safe_mode(g->mode), *r = safe_route(g->route);
    char mp[600];
    if (ok) {
        mlxr_log(1, "hotspot: created again (the stream ended; %s %s)", m, r);
        unlink(mlxr_hotspot_marker_path(mp, sizeof mp));
    }
    else
        mlxr_log(1, "hotspot: restore failed (the stream ended; %s %s): the hotspot may stay off until the Frame restarts",
                 m, r);
    fatal_disarm();
    explicit_bzero(g, sizeof *g);
}

void mlxr_hotspot_recover(void)
{
    char mp[600];
    mlxr_hotspot_marker_path(mp, sizeof mp);
    if (access(mp, F_OK) != 0) return;
    mlxr_log(1, "hotspot: the last run ended abruptly with the hotspot turned off and did not create it again; it stays "
                "off until the Frame restarts");
    unlink(mp);
}
