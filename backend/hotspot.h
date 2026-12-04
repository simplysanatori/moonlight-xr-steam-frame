/* Moonlight XR Native (lane flatfix2): the Frame's Wireless Adapter hotspot paused while a stream goes over Wi-Fi.
 *
 * The Frame's soft AP (hostapd on wlanap, 5 GHz; root's softapmanager.service) is what the Steam Frame Wireless
 * Adapter joins. It shares the single ath12k radio with the Wi-Fi client (wlan0, often 6 GHz), so the radio hops
 * between two channels; the owner measured 100-430 ms receive gaps from it, gone with the AP torn down (2026-12-04).
 *
 * Communication goes directly over softapmanager's Unix socket (/var/run/softapmanager.socket, tab-separated commands,
 * trailing NUL). At stream start, when [network] hotspot_off is on, the stream goes over a Wi-Fi station (wlan0),
 * wlanap is up, and `state` reports zero clients/stations and non-empty AP credentials, the AP is torn down and its
 * SSID, password, mode and route are kept in volatile process RAM only (never logged, never written to disk, never
 * passed via argv). At stream end or exit, `create` is sent directly over the socket with those exact credentials
 * (avoiding softapmanager's `-` password bug and preserving adapter pairing) and the RAM struct is wiped with
 * explicit_bzero. Never tears down when a client is connected. Lines start "hotspot:". GPLv3. */
#ifndef MLXR_HOTSPOT_H
#define MLXR_HOTSPOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* `state` JSON: the number of entries in its "clients" array (a number there is taken as is), -1 when there is no
 * such key or it can't be read. */
int mlxr_hotspot_parse_clients(const char *json);

/* What the start-of-stream check found */
typedef struct {
    bool setting;               /* [network] hotspot_off */
    bool via_station;           /* the stream's interface is a Wi-Fi station (not the adapter's AP side, not wired) */
    bool ap_up;                 /* wlanap is there and up */
    bool state_read;            /* softapmanager state ran and answered */
    int clients;                /* its clients (-1 not understood) */
} mlxr_hotspot_facts;

enum {
    MLXR_HOTSPOT_TEARDOWN = 0,  /* tear it down */
    MLXR_HOTSPOT_SETTING_OFF,   /* the setting is off */
    MLXR_HOTSPOT_NOT_STATION,   /* the stream doesn't go over a Wi-Fi station */
    MLXR_HOTSPOT_AP_DOWN,       /* no AP running */
    MLXR_HOTSPOT_NO_STATE,      /* softapmanager missing, failed, or its answer not understood */
    MLXR_HOTSPOT_HAS_CLIENTS,   /* something is on the AP (the adapter): left alone */
};
/* The decision; *why (may be NULL) gets a phrase for the log */
int mlxr_hotspot_decide(const mlxr_hotspot_facts *f, const char **why);

typedef struct {
    bool active;                /* this app tore the AP down for the stream: end() creates it again */
    int64_t torndown_ms;        /* monotonic ms when teardown ran (for settle spacing on rapid end) */
    char ssid[64];              /* volatile RAM only: AP SSID from "ap" object; wiped on end() */
    char password[128];         /* volatile RAM only: AP password from "ap" object; wiped on end() */
    char mode[16];              /* whitelisted mode ("hbs6", "hbs", "scs") */
    char route[16];             /* whitelisted route ("noroute", "nat") */
} mlxr_hotspot_guard;

/* At stream start. `host_addr` is the PC's address (the interface it is reached through is the stream's). Does
 * nothing when !setting except say so. Env: MLXR_SOFTAP_SOCK overrides /var/run/softapmanager.socket (tests),
 * MLXR_HOTSPOT_AP names the AP interface (default wlanap), MLXR_CONFIG_DIR the marker's folder (default
 * ~/.config/moonlight-xr). */
void mlxr_hotspot_begin(mlxr_hotspot_guard *g, const char *host_addr, bool setting);
/* begin()'s second half, from the facts it gathered (tests give their own): state queried when the stream goes over
 * a station and the AP is up (f->state_read, f->clients filled in), the decision logged and carried out. */
void mlxr_hotspot_apply(mlxr_hotspot_guard *g, mlxr_hotspot_facts *f, const char *viaName);
/* At stream end or exit: the AP recreated over the socket if begin() tore it down, and g wiped. Safe to call twice. */
void mlxr_hotspot_end(mlxr_hotspot_guard *g);
/* At the app's start: cleans up any marker left by a hard crash and logs that Steam or a restart will restore it. */
void mlxr_hotspot_recover(void);
/* The marker's path */
const char *mlxr_hotspot_marker_path(char *buf, size_t cap);

#endif
