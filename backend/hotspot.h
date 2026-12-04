/* Moonlight XR Native (lane flatfix2): the Frame's Wi-Fi adapter hotspot off while a stream goes over Wi-Fi.
 *
 * The Frame's soft AP (hostapd on wlanap, 5 GHz, SSID frame_XXXX; root's softapmanager.service) is what the Steam
 * Frame Wireless Adapter joins. It shares the one ath12k radio with the Wi-Fi client (wlan0, often 6 GHz), so the
 * radio hops between the two channels; the owner measured 100-430 ms receive gaps from it, gone with the AP torn
 * down (2026-12-04). softapcmd (/usr/bin/softapcmd, softapmanager's client, runs as the user) can tear it down and
 * create it again.
 *
 * At stream start, when [network] hotspot_off is on, the stream goes over a Wi-Fi station (wlan0, not the adapter's
 * link), wlanap is up and `softapcmd state` says no client is on it, the AP is torn down; a marker file says so
 * first, so a crash is put right at the next start. At stream end (and at exit) it is created again, only if it was
 * this app that tore it down. Never with a client on it (the adapter joined, or anything else): Steam may want that
 * link. The state's JSON carries the AP's password: it is never logged or kept, only its "clients" are read.
 * Lines start "hotspot:". GPLv3. */
#ifndef MLXR_HOTSPOT_H
#define MLXR_HOTSPOT_H

#include <stdbool.h>
#include <stddef.h>

/* `softapcmd state`'s JSON: the number of entries in its "clients" array (a number there is taken as is), -1 when
 * there is no such key or it can't be read. Nothing else in it is looked at. */
int mlxr_hotspot_parse_clients(const char *json);

/* What the start-of-stream check found */
typedef struct {
    bool setting;               /* [network] hotspot_off */
    bool via_station;           /* the stream's interface is a Wi-Fi station (not the adapter's AP side, not wired) */
    bool ap_up;                 /* wlanap is there and up */
    bool state_read;            /* softapcmd state ran and answered */
    int clients;                /* its clients (-1 not understood) */
} mlxr_hotspot_facts;

enum {
    MLXR_HOTSPOT_TEARDOWN = 0,  /* tear it down */
    MLXR_HOTSPOT_SETTING_OFF,   /* the setting is off */
    MLXR_HOTSPOT_NOT_STATION,   /* the stream doesn't go over a Wi-Fi station */
    MLXR_HOTSPOT_AP_DOWN,       /* no AP running */
    MLXR_HOTSPOT_NO_STATE,      /* softapcmd missing, failed, or its answer not understood */
    MLXR_HOTSPOT_HAS_CLIENTS,   /* something is on the AP (the adapter): left alone */
};
/* The decision; *why (may be NULL) gets a phrase for the log */
int mlxr_hotspot_decide(const mlxr_hotspot_facts *f, const char **why);

typedef struct {
    bool active;                /* this app tore the AP down for the stream: end() creates it again */
} mlxr_hotspot_guard;

/* At stream start. `host_addr` is the PC's address (the interface it is reached through is the stream's). Does
 * nothing when !setting except say so. Env: MLXR_SOFTAPCMD names the tool (tests), MLXR_HOTSPOT_AP the AP's
 * interface (default wlanap), MLXR_CONFIG_DIR the marker's folder (default ~/.config/moonlight-xr). */
void mlxr_hotspot_begin(mlxr_hotspot_guard *g, const char *host_addr, bool setting);
/* begin()'s second half, from the facts it gathered (tests give their own): softapcmd state asked when the stream
 * goes over a station and the AP is up (f->state_read, f->clients filled in), the decision logged and carried out.
 * viaName is the stream's interface for the log. */
void mlxr_hotspot_apply(mlxr_hotspot_guard *g, mlxr_hotspot_facts *f, const char *viaName);
/* At stream end or exit: the AP created again if begin() tore it down. Safe to call twice or without begin(). */
void mlxr_hotspot_end(mlxr_hotspot_guard *g);
/* At the app's start: a marker left by a run that ended without end() (a crash, a kill): the AP created again. */
void mlxr_hotspot_recover(void);
/* The marker's path */
const char *mlxr_hotspot_marker_path(char *buf, size_t cap);

#endif
