/* The Frame's Wi-Fi adapter hotspot off while a stream goes over Wi-Fi (hotspot.h). GPLv3. */
#define _GNU_SOURCE
#include "hotspot.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

int mlxr_hotspot_decide(const mlxr_hotspot_facts *f, const char **why)
{
    int r;
    const char *w;
    if (!f->setting) r = MLXR_HOTSPOT_SETTING_OFF, w = "the setting is off";
    else if (!f->via_station) r = MLXR_HOTSPOT_NOT_STATION, w = "the stream doesn't go over a Wi-Fi network";
    else if (!f->ap_up) r = MLXR_HOTSPOT_AP_DOWN, w = "the hotspot isn't running";
    else if (!f->state_read || f->clients < 0)
        r = MLXR_HOTSPOT_NO_STATE, w = "softapcmd state gave no answer it understood: left as is";
    else if (f->clients > 0) r = MLXR_HOTSPOT_HAS_CLIENTS, w = "something is connected to it (the adapter?): left on";
    else r = MLXR_HOTSPOT_TEARDOWN, w = "nothing is connected to it";
    if (why) *why = w;
    return r;
}

/* ---------------------------------------------------------------- the system side */

static const char *tool(void)
{
    const char *e = getenv("MLXR_SOFTAPCMD");
    return e && *e ? e : "softapcmd";
}

static const char *ap_name(void)
{
    const char *e = getenv("MLXR_HOTSPOT_AP");
    return e && *e ? e : "wlanap";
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

static bool run_tool(const char *cmd, char *out, size_t cap)
{
    char *argv[] = { "softapcmd", (char *)cmd, NULL };
    return mlxr_net_run_tool(tool(), argv, out, cap, 8000);
}

/* `softapcmd state`: its clients, -1 when it failed or wasn't understood. The answer (it holds the AP's password)
 * is wiped before the buffer goes. */
static int read_clients(bool *ran)
{
    char *out = calloc(1, 8192);
    if (!out) { *ran = false; return -1; }
    *ran = run_tool("state", out, 8192);
    int n = *ran ? mlxr_hotspot_parse_clients(out) : -1;
    explicit_bzero(out, 8192);
    free(out);
    return n;
}

static bool create_ap(const char *when)
{
    char out[512];
    bool ok = run_tool("create", out, sizeof out);
    if (ok) mlxr_log(1, "hotspot: created again (%s)", when);
    else mlxr_log(1, "hotspot: softapcmd create failed (%s): the hotspot may stay off until the Frame restarts", when);
    return ok;
}

void mlxr_hotspot_begin(mlxr_hotspot_guard *g, const char *host_addr, bool setting)
{
    bool wasActive = g->active;
    if (!wasActive) memset(g, 0, sizeof *g);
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
    if (f.via_station && f.ap_up) f.clients = read_clients(&ran);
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
        return;
    }
    /* the marker first: a crash after the teardown is put right at the next start */
    char mp[600];
    mlxr_hotspot_marker_path(mp, sizeof mp);
    FILE *m = fopen(mp, "w");
    if (m) {
        fprintf(m, "the Wi-Fi adapter hotspot was turned off for a stream; the next start creates it again\n");
        fclose(m);
    }
    else mlxr_log(1, "hotspot: the marker %s could not be written (%s): a crash would leave it off", mp, strerror(errno));
    char out[512];
    if (run_tool("teardown", out, sizeof out)) {
        g->active = true;
        mlxr_log(1, "hotspot: turned off for the stream (%s); created again when it ends", why);
    }
    else {
        mlxr_log(1, "hotspot: softapcmd teardown failed: left as is");
        unlink(mp);
    }
}

void mlxr_hotspot_end(mlxr_hotspot_guard *g)
{
    if (!g->active) return;
    g->active = false;
    char mp[600];
    if (create_ap("the stream ended")) unlink(mlxr_hotspot_marker_path(mp, sizeof mp));
}

void mlxr_hotspot_recover(void)
{
    char mp[600];
    mlxr_hotspot_marker_path(mp, sizeof mp);
    if (access(mp, F_OK) != 0) return;
    mlxr_log(1, "hotspot: the last run turned it off and didn't create it again (%s)", mp);
    if (create_ap("left off by the last run")) unlink(mp);
}
