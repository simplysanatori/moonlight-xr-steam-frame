/* Moonlight XR Native - network path choice (home Wi-Fi / Steam Frame adapter / USB cable). GPLv3.
 *
 * The PC can be reached over three links: the Steam Frame's own wireless adapter (the Frame hosts an
 * access point, the PC's Steam Frame USB adapter joins it), the home network (the Frame's
 * ordinary Wi-Fi or ethernet) and a USB data cable between the Frame's USB-C port and the PC (the
 * Frame's USB gadget network, see below). The `network_path` setting says which to use:
 * auto | home | adapter | usb.
 *
 * Setting precedence: the MLXR_NETWORK environment variable (a testing override, strongest), then
 * the --network flag (the flat launcher passes its own setting that way), then config.ini's
 * network_path, then auto.
 *
 * Classifying an address: the interface it is on-link with (longest matching subnet among the
 * interfaces' IPv4 addresses, else the interface of the default route) and that interface's mode.
 * An access-point interface (nl80211 type AP) is the adapter path; a managed Wi-Fi or an ethernet
 * interface is the home path. Where nl80211 is unavailable an interface that is Wi-Fi, has no
 * default route while another interface has one, counts as the AP. Nothing is hard-coded.
 *
 * Choosing (auto), all candidates probed in parallel within a time budget (default 1.5 s) by
 * a serverinfo round trip over HTTP (is it the PC? how long does it take) and several TCP
 * connects to the same port, whose handshake times are the network round trips (the PC's web server
 * takes a quarter second to answer serverinfo, which would drown the difference between the links).
 * Per candidate: failed samples, median and 90th percentile round trip, jitter and the Wi-Fi link
 * (signal dBm and tx bitrate of the station on that interface, read-only from nl80211, logged only).
 * Within one path the candidates are ranked like the paths are.
 *
 * Native (lane netpath-quality): Automatic prefers the lower latency and the fewer losses. Each
 * candidate gets a score, lower is better (mlxr_net_score):
 *     median rtt + jitter + (p90 rtt - median rtt) + 50 ms per failed probe + history penalty
 * The history penalty (nethistory.h) is 20 ms per percent of frames the path's last stream lost on
 * the network, once that is over 0.5 percent, capped at 150 ms; no history, no penalty. The lowest
 * score wins. Scores within 3 ms of each other are a tie: the better link quality breaks it
 * (more than 5 points apart), then Wi-Fi. A path that did not answer is never chosen. The link
 * (signal, tx rate) no longer rules out a path by itself.
 * The reason is kept in plan->reason ("chose adapter: score 6.1 ms against Wi-Fi 31.7 ms; ...").
 *
 * Addresses: hosts.ini, the one named by the caller, ARP entries carrying the PC's MAC and mDNS
 * answers on every interface (A records for <hostname>.local). Serverinfo's LocalIP is only the
 * address the request came in on, so it cannot reveal the other path's.
 *
 * home / adapter: the first (in address order) answering candidate on that path. Choosing a path
 * means that path: if nothing answers the probe is repeated for retry_ms (4 s) before the other path
 * is tried, with a toast that names the addresses that failed and how.
 * User-visible names follow Steam's: "Wi-Fi" and "Steam Frame Wireless Adapter".
 *
 * Native (lane adapter-detect): is the adapter there at all? Before probing, the plan looks at the
 * Frame's own access point interface (wlanap) without root: does it exist and is it up, is a station
 * associated (iw, else nl80211, else the neighbour table), is the PC's address in the neighbour table.
 * No station means no adapter: auto never probes or picks the adapter path, and a forced adapter
 * setting falls back to Wi-Fi with the usual toast. When the station list cannot be read at all the
 * adapter is assumed present (the old behaviour). See mlxr_net_adapter_detect().
 *
 * Native (lane wave4c-usb): the USB cable. In developer mode the Frame's own USB gadget (NCM) brings
 * up a network interface, `usb0`, at a small subnet (a /29 on the shipped image) with the Frame on
 * one address and a DHCP lease for the PC on the next. The interface is DOWN, without carrier, until
 * a data cable reaches a PC. It is a path of its own, "USB cable" (setting value `usb`):
 *   - an interface counts as USB when it is named usb*, or the kernel says its device type is
 *     "gadget" (uevent DEVTYPE=gadget; the net device hangs below the gadget device, which also shows
 *     in its sysfs path). A USB interface is a candidate only while it is UP with carrier.
 *   - the PC's address is never hard-coded: the candidates are the other usable addresses of the
 *     interface's own subnet (mlxr_net_subnet_peers: not the network, not the broadcast, not the
 *     Frame's own), the one after the Frame's own address first. Discovery over the cable is unicast
 *     (the PC's mDNS does not listen on that adapter), so each is probed directly with serverinfo.
 *   - the score is the same as for the others; the cable has no radio jitter, so it normally wins.
 *   - hot-plug: the table is read afresh each time a path is chosen; the launcher rescans every
 *     10 s (mlxr_usb_watch below) so a cable plugged in after the app started is noticed and logged.
 *
 * Native (lane vpn-fallback): VPN addresses. A PC is often also reachable through a VPN (an overlay
 * network that reaches it from anywhere). At home the VPN address answers too, sometimes faster on the
 * probe than the home network, but the stream over it is worse (the tunnel's own overhead, a relay, an
 * MTU that splits the video packets). So every candidate is classified as direct or VPN
 * (mlxr_net_addr_is_vpn, mlxr_net_plan_classify):
 *   - VPN: an IPv4 address in 100.64.0.0/10 (the shared carrier-grade NAT range, which overlay VPNs
 *     hand out), an IPv6 address in fd7a:115c:a1e0::/48, an address reached through an interface whose
 *     name starts with tailscale, wg, tun, tap, zt or utun (the subnet the interface owns, the interface
 *     of the default route, or, when the plan reads the system's table, the kernel's own route lookup,
 *     which also sees policy routing), and a loopback address (a local port forward into a VPN that
 *     runs in user space; hosts.ini never gets one from the flat launcher, which drops loopback).
 *   - direct: everything else (the home Wi-Fi or ethernet, the adapter, the USB cable).
 * The path of a VPN candidate stays what the interface says (normally Wi-Fi); `vpn` is a flag beside it.
 * With `[stream] vpn_only_away` (default true, plan->vpn_only_away) every candidate is still probed, but
 * a VPN candidate is chosen only when no direct candidate answered within the budget: Automatic, a path
 * set by hand and the fallback to the other paths alike. Automatic's grace time after the first answer
 * starts only with a direct answer (or once every direct candidate has finished without one), and a
 * path set by hand lets a VPN candidate win only after every direct one on it has finished. False:
 * the old rule, the best score wins whatever the address. plan->vpn_note has the one line for the log.
 * The failover (failover.h) never moves a stream from a direct path to a VPN one; from VPN to direct
 * it may. A stream over a VPN address is not written into the history (its losses say nothing about
 * the home link). mlxr_net_learn_addresses saves the direct addresses that discovery found into the
 * host's extra_addresses, so at home the next choice probes them from the start; it never removes one.
 */
#ifndef MLXR_NETPATH_H
#define MLXR_NETPATH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nethistory.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MLXR_NET_AUTO = 0, MLXR_NET_HOME, MLXR_NET_ADAPTER, MLXR_NET_USB } mlxr_net_pref;
typedef enum { MLXR_PATH_NONE = 0, MLXR_PATH_HOME, MLXR_PATH_ADAPTER, MLXR_PATH_USB } mlxr_net_path;

const char *mlxr_net_pref_name(mlxr_net_pref p);          /* "auto" "home" "adapter" "usb" (the config.ini value) */
const char *mlxr_net_path_label(mlxr_net_path p);         /* "Wi-Fi" "Steam Frame Wireless Adapter" "USB cable" "none" */
/* Case-insensitive; false (and *out untouched) for anything but auto, home, adapter or usb. */
bool mlxr_net_pref_parse(const char *s, mlxr_net_pref *out);
/* Precedence env > flag > config > auto. Each may be NULL or empty; an invalid one is skipped (and
 * said in *warn, if given, a short message). *source (static string) says which one won:
 * "flag" "env" "config" "default". */
mlxr_net_pref mlxr_net_pref_resolve(const char *flag, const char *env, const char *config,
                                    const char **source, const char **warn);

/* ---- interfaces ---- */

#define MLXR_NET_MAX_IFS 24

typedef struct {
    char name[16];
    int ifindex;
    bool up, loopback;
    bool wifi;                  /* a wireless interface */
    bool usb;                   /* Native (lane wave4c-usb): the USB gadget network (usb*, or sysfs DEVTYPE=gadget) */
    int wifi_type;              /* 0 unknown, 1 managed (station), 2 AP, 3 other */
    char ssid[33];              /* nl80211, "" unknown */
    int freq_mhz;               /* the channel's centre frequency, 0 unknown */
    uint32_t addr, mask;        /* IPv4, host byte order */
    bool default_route;         /* the default route leaves through it */
} mlxr_netif;

typedef struct {
    mlxr_netif v[MLXR_NET_MAX_IFS];
    int n;
    bool nl80211;               /* the Wi-Fi types came from nl80211 */
} mlxr_netifs;

/* Read the system's table (getifaddrs, /proc/net/route, nl80211). Returns the count. */
int mlxr_netifs_read(mlxr_netifs *t);
/* Native (lane vpn-fallback): the interface the kernel would send to `addr` through (a UDP socket connected
 * to it, no packet sent; its source address matched against the table, IPv6 against getifaddrs). Sees policy
 * routing, which /proc/net/route does not. False when there is no route or no match. */
bool mlxr_net_route_ifname(const mlxr_netifs *t, const char *addr, char *out, size_t cap);
/* The path of an address and the interface entry it goes through (NULL when none matched). */
mlxr_net_path mlxr_net_classify(const mlxr_netifs *t, const char *addr, const mlxr_netif **via);
bool mlxr_netif_is_ap(const mlxr_netifs *t, const mlxr_netif *i);

/* ---- VPN addresses (Native, lane vpn-fallback) ---- */

/* Pure. 100.64.0.0/10, host byte order. */
bool mlxr_net_ipv4_is_vpn(uint32_t a);
/* Pure. An interface name of a VPN: tailscale*, wg*, tun*, tap*, zt*, utun*. */
bool mlxr_net_ifname_is_vpn(const char *name);
/* Pure. Is `addr` a VPN address, reached through the interface `ifname` (may be NULL or "")? *why (may be
 * NULL) gets a static word for the log: "100.64.0.0/10", "fd7a:115c:a1e0::/48", "loopback", "interface". */
bool mlxr_net_addr_is_vpn(const char *addr, const char *ifname, const char **why);

/* ---- the USB cable (Native, lane wave4c-usb) ---- */

/* How many guesses of the PC's address one USB interface gets. */
#define MLXR_NET_USB_MAX_PEERS 3

/* Pure. The other usable addresses of the subnet addr/mask, host byte order, written to out[0..cap):
 * not the network address, not the broadcast, not `addr` itself; starting after `addr` and going up,
 * then wrapping to the bottom. Fewer than MLXR_NET_USB_MAX_PEERS when the subnet has fewer. A /31 has
 * its one other address, a /30 two, a /29 up to five. Subnets larger than a /24, a /32 and masks that
 * are not a prefix give none: a link that big is a LAN, not a cable, and the ARP table and mDNS find
 * the PC there. Returns the count. */
int mlxr_net_subnet_peers(uint32_t addr, uint32_t mask, uint32_t *out, int cap);

/* What the table says about the cable. `present` means a USB interface that is up with carrier and has
 * an address; `reason` is the sentence for logs and toasts: "usb0 up, carrier on, 1 peer candidate",
 * "usb0 down (no cable, or the PC end is not up)", "no USB network interface". */
typedef struct {
    bool checked;
    bool present;
    char ifname[16];
    int peers;                  /* candidate addresses (up to MLXR_NET_USB_MAX_PEERS per interface) */
    char reason[128];
} mlxr_usb_info;
void mlxr_net_usb_assess(const mlxr_netifs *t, mlxr_usb_info *out);
/* True when the USB path may be probed and chosen: not checked, or a cable present. */
bool mlxr_net_usb_usable(const mlxr_usb_info *u);

/* Hot-plug: remember the last state, report what changed. The launcher calls mlxr_usb_watch_poll()
 * every MLXR_USB_WATCH_PERIOD_S seconds with a freshly read table. */
#define MLXR_USB_WATCH_PERIOD_S 10
typedef enum { MLXR_USB_EVENT_NONE = 0, MLXR_USB_EVENT_UP, MLXR_USB_EVENT_LOST } mlxr_usb_event;
typedef struct {
    bool known;                 /* a poll has happened */
    bool present;               /* ... and the cable was there */
    char ifname[16];
} mlxr_usb_watch;
/* UP: the cable appeared (also on the first poll when it is already there). LOST: it was there and is
 * gone. NONE: no change (the first poll without a cable is NONE). `now` (may be NULL) receives the
 * state. */
mlxr_usb_event mlxr_usb_watch_poll(mlxr_usb_watch *w, const mlxr_netifs *t, mlxr_usb_info *now);

/* ---- link quality (read-only, nl80211) ---- */

typedef struct {
    bool valid;
    bool wifi;                  /* false: wired or unknown, no radio numbers */
    int signal_dbm;             /* 0 unknown */
    double tx_mbps;             /* 0 unknown */
    char tx_desc[40];           /* "HE-MCS 3" "EHT-MCS 9" "MCS 7" */
    char ssid[33];              /* of the interface ("" unknown); for an AP it is the Frame's own network */
    int band;                   /* 24 (2.4 GHz), 5, 6; 0 unknown */
} mlxr_net_link;

/* The words the user sees for a path (Steam's own terms): "Wi-Fi", "Wi-Fi (Home 5GHz, 5 GHz)",
 * "Steam Frame Wireless Adapter", "Steam Frame Wireless Adapter (6 GHz)". `link` may be NULL. */
void mlxr_net_path_describe(mlxr_net_path p, const mlxr_net_link *link, char *out, size_t cap);

/* The station on interface `i` that is `peer` (matched by the ARP table's MAC), else the only or
 * the most recently active one. */
void mlxr_net_link_read(const mlxr_netif *i, const char *peer, mlxr_net_link *out);
/* 0..100 */
double mlxr_net_link_quality(const mlxr_net_link *l);

/* ---- is there a Steam Frame Wireless Adapter? (Native, lane adapter-detect) ---- */

typedef enum {
    MLXR_ADAPTER_NONE = 0,      /* the AP interface is missing or down */
    MLXR_ADAPTER_LINK_ONLY,     /* the AP is up, no station is associated */
    MLXR_ADAPTER_STATION        /* a station is associated (or the list could not be read) */
} mlxr_adapter_state;

typedef struct {
    bool checked;               /* false: not looked at, nothing is assumed */
    mlxr_adapter_state state;
    char ifname[16];            /* the AP interface, "wlanap" */
    bool exists, up;
    bool stations_known;        /* false: neither iw, nl80211 nor the neighbour table could say; state is STATION then */
    int stations;               /* associated stations (neighbour entries when from "neighbours") */
    int signal_dbm;             /* the strongest station's, 0 unknown */
    char stations_from[12];     /* "iw" "nl80211" "neighbours" "" */
    bool pc_known;              /* an address of the PC on the AP's subnet was given */
    bool pc_in_table;           /* ... and the neighbour table of the AP interface has it */
    char reason[128];           /* "wlanap up, no station" "wlanap down" "wlanap missing" "wlanap up, 1 station (-48 dBm)" */
} mlxr_adapter_info;

/* The raw facts, as text, so the tests can feed their own. mlxr_net_adapter_inputs_read() fills it
 * from the system; mlxr_net_adapter_assess() turns it into the answer (pure). */
typedef struct {
    bool exists;                /* /sys/class/net/<if> is there */
    char operstate[32];         /* its operstate file ("up", "down", "unknown") */
    char carrier[8];            /* its carrier file ("1" "0" ""), */
    bool has_iw;                /* `iw dev <if> station dump` ran and succeeded */
    char iw_dump[8192];
    int nl_stations;            /* nl80211's station count, -1 unavailable */
    int nl_signal;
    bool has_arp;               /* /proc/net/arp was readable */
    char arp[16384];
} mlxr_adapter_inputs;

/* Reads the inputs from the system (sysfs, /proc/net/arp, iw if the user can run it, nl80211). No root. */
void mlxr_net_adapter_inputs_read(const char *ifname, mlxr_adapter_inputs *in);
/* Pure. `pc_addrs` are the PC's candidate addresses on the AP's subnet (may be NULL). */
void mlxr_net_adapter_assess(const mlxr_adapter_inputs *in, const char *ifname, const char *const *pc_addrs, int n_pc,
                             mlxr_adapter_info *out);
/* Reads and assesses in one go: what the flat launcher calls to grey the Steam Frame Wireless
 * Adapter option (grey it when out->state != MLXR_ADAPTER_STATION). `ifname` NULL means "wlanap". */
void mlxr_net_adapter_detect(const char *ifname, const char *const *pc_addrs, int n_pc, mlxr_adapter_info *out);
/* The words for a log line: "no adapter found (wlanap up, no station)", "present (wlanap up, ...)". */
void mlxr_net_adapter_text(const mlxr_adapter_info *a, char *out, size_t cap);
/* True when the adapter path may be probed and chosen: not checked, or a station present. */
bool mlxr_net_adapter_usable(const mlxr_adapter_info *a);

/* ---- candidates and the choice ---- */

#define MLXR_NET_MAX_CANDS 16
#define MLXR_NET_MAX_SAMPLES 16
/* Native (lane netpath-quality): probes per candidate in auto (the first asks serverinfo) */
#define MLXR_NET_AUTO_SAMPLES 15
/* Native (lane netpath-quality): the score's constants, ms */
#define MLXR_NET_FAIL_PENALTY_MS 50.0
#define MLXR_NET_TIE_MS 3.0
#define MLXR_NET_HIST_LOSS_FREE_PCT 0.5     /* losses up to this are not charged */
#define MLXR_NET_HIST_MS_PER_PCT 20.0
#define MLXR_NET_HIST_CAP_MS 150.0

typedef struct {
    char address[128];
    uint16_t port;              /* 0: the plan's default */
    mlxr_net_path path;
    char ifname[16];
    mlxr_net_link link;
    double link_quality;
    bool poor;                  /* signal < -70 dBm, or PHY rate < 4x the session bitrate */
    bool onlink;                /* an interface's subnet contains it (else it goes via the default route) */
    char source[16];            /* "hosts.ini" "launcher" "arp" "mdns" "serverinfo" */
    /* probe */
    bool probed, done;
    int sent, ok, failed;
    double rtt_ms[MLXR_NET_MAX_SAMPLES];    /* TCP connect times: the network round trip */
    double info_ms;             /* the serverinfo round trip as a whole (host processing included) */
    int n_rtt;
    double median_ms, jitter_ms;
    double p90_ms;              /* Native (lane netpath-quality): 90th percentile of the round trips */
    double hist_loss_pct;       /* the path's last stream: percent of frames lost, -1 no history */
    double hist_penalty_ms;     /* ... and what it costs in the score */
    bool other_host;            /* answered, but as another PC (uuid differs) */
    char error[96];             /* the last failure */
    bool skipped;               /* Native (lane adapter-detect): not probed, there is no adapter */
    /* Native (lane vpn-fallback) */
    bool vpn;                   /* a VPN address (mlxr_net_plan_classify); direct when false */
    char vpn_why[24];           /* "100.64.0.0/10" "loopback" "wg0" ... ("" direct) */
} mlxr_net_cand;

typedef struct {
    mlxr_net_pref pref;
    const char *source;
    uint16_t default_port;      /* HTTP port, 47989 */
    char uuid[64];              /* the PC's uuid ("" accepts any) */
    char uniqueid[17];          /* ours, sent on the probe ("" a placeholder) */
    int budget_ms;              /* 1500 */
    int bitrate_kbps;           /* the session's, for judging the link (80000 if 0) */
    int retry_ms;               /* home/adapter: how long the asked-for path is retried (4000) */
    char hostname[64];          /* the PC's name, for mDNS ("" skips the name lookup) */
    uint8_t mac[6];
    bool has_mac;               /* the PC's MAC, for the ARP table */
    mlxr_net_cand c[MLXR_NET_MAX_CANDS];
    int n;
    /* the outcome */
    int chosen;                 /* index into c, -1 none answered */
    mlxr_net_path chosen_path;
    bool fell_back;             /* the asked-for path (home/adapter) had no answer */
    char toast[200];            /* the in-VR toast for a fallback: "Wi-Fi not reachable (192.168.1.10: connect timed out). Using Steam Frame Wireless Adapter." */
    char failure[160];          /* the asked-for path's failed addresses and how, "" none */
    char connected[128];        /* "Connected over Wi-Fi (5 GHz)." for the chosen path ("" none) */
    char reason[360];           /* "chose adapter: score 5.1 ms against Wi-Fi 31.7 ms; decided by failed probes (...)" */
    char chosen_desc[96];       /* "Wi-Fi (Home 5GHz, 5 GHz)" for the flat launcher to show */
    int grace_ms;               /* auto: how long the others get once a candidate answered (300) */
    char summary[160];          /* "adapter 10.35.50.27 " for the stats line */
    /* Native (lane adapter-detect) */
    mlxr_adapter_info adapter;  /* filled by mlxr_net_select (or mlxr_net_plan_detect_adapter) */
    const mlxr_adapter_inputs *adapter_inputs;   /* tests: facts to use instead of reading the system */
    bool adapter_absent_fallback;   /* the adapter setting was asked, no adapter is present, Wi-Fi used */
    /* Native (lane wave4c-usb) */
    mlxr_usb_info usb;          /* filled by mlxr_net_plan_add_usb (mlxr_net_select does it) */
    bool usb_absent_fallback;   /* the USB setting was asked, no cable link is up, another path used */
    /* Native (lane netpath-quality) */
    char history_dir[256];      /* the config directory: mlxr_net_select reads netpath-history.ini there ("" none) */
    mlxr_nethist hist;          /* the last streams per path; filled by mlxr_net_select, or by the tests */
    int64_t now_s;              /* Unix time for the history's age; 0 means the clock */
    /* Native (lane vpn-fallback) */
    bool vpn_only_away;         /* [stream] vpn_only_away: a VPN candidate only when no direct one answered (true) */
    bool route_lookup;          /* classify asks the kernel's routes too (mlxr_net_select sets it when it reads the
                                 * system's table itself; tests with a fake table leave it off) */
    bool vpn_set_aside;         /* the outcome: a VPN candidate answered and was not used, a direct one was */
    char vpn_note[200];         /* the log line about VPN addresses ("" when the PC has none) */
    /* Native (1.6.0) */
    bool (*stop)(void);         /* asked while probing, on the caller's thread: true breaks the probe off (NULL never) */
} mlxr_net_plan;

void mlxr_net_plan_init(mlxr_net_plan *p, mlxr_net_pref pref, const char *source, uint16_t http_port,
                        const char *uuid, const char *uniqueid);
/* Adds an address (deduplicated, case-insensitive); returns its index, or -1 for empty, loopback-less junk or a full table. */
int mlxr_net_plan_add(mlxr_net_plan *p, const char *address, uint16_t port);
/* The same, saying where the address came from (kept in the candidate, logged). */
int mlxr_net_plan_add_src(mlxr_net_plan *p, const char *address, uint16_t port, const char *source);
/* "a,b,c" */
void mlxr_net_plan_add_csv(mlxr_net_plan *p, const char *csv, uint16_t port);
/* Interface whose subnet contains the address (NULL if none or not an IPv4 literal). */
const mlxr_netif *mlxr_net_onlink_if(const mlxr_netifs *t, const char *addr);
/* Addresses of the PC the interfaces can see: ARP entries with its MAC (if has_mac) and mDNS
 * answers for <hostname>.local, asked on every up interface for up to budget_ms. Returns the count
 * written to out (cap entries of 128 bytes), with out_src[i] "arp" or "mdns". Nothing is verified:
 * the probe checks the uuid. */
int mlxr_net_discover(const mlxr_netifs *t, const char *hostname, const uint8_t *mac, int budget_ms,
                      char out[][128], const char **out_src, int cap);
/* Addresses in the A records named `want` ("<hostname>.local" lower case, "" for any) of one mDNS
 * message, appended to out[n..] (source "mdns"); returns the new count. Exposed for the tests. */
int mlxr_net_mdns_parse(const uint8_t *msg, size_t len, const char *want, char out[][128], const char **src, int n,
                        int cap);
/* Native (lane wave4c-usb): looks at the table for USB interfaces that are up with carrier, stores the
 * answer in plan->usb and adds the other usable addresses of each one's subnet as candidates
 * (source "usb"). Returns how many were added. Call before mlxr_net_plan_classify. mlxr_net_select does it. */
int mlxr_net_plan_add_usb(mlxr_net_plan *p, const mlxr_netifs *t);
/* The record's address and extra_addresses (hosts.ini), in that order. */
void mlxr_net_plan_add_record(mlxr_net_plan *p, const char *address, const char *extra_addresses);
/* Sets path, ifname of each candidate from the table. */
void mlxr_net_plan_classify(mlxr_net_plan *p, const mlxr_netifs *t);
/* Native (lane vpn-fallback): remembering the PC's addresses. Every direct candidate that answered as this PC
 * (the ones discovery found through ARP or mDNS above all, the launcher's, the record's own) and serverinfo's
 * LocalIP `local_ip` (may be NULL; only when the chosen candidate is direct: over a VPN it is the PC's VPN side) are
 * appended to the comma list `extra` (cap bytes, hosts.ini's extra_addresses) unless already there or equal to
 * `address` (the record's own). Not learned: VPN and loopback addresses (the user saves those, and they stay), and
 * the USB cable's (worked out afresh each time). Nothing is removed. Returns how many were added; `learned` (may be
 * NULL) gets them, comma separated. */
int mlxr_net_learn_addresses(const mlxr_net_plan *p, const char *address, const char *local_ip, char *extra, size_t cap,
                             char *learned, size_t learned_cap);
/* Native (lane adapter-detect): looks for the adapter (plan->adapter_inputs if set, else the system),
 * stores the answer in plan->adapter and marks the adapter-path candidates `skipped` when there is no
 * station. Call after mlxr_net_plan_classify. mlxr_net_select does it. */
void mlxr_net_plan_detect_adapter(mlxr_net_plan *p, const mlxr_netifs *t);
/* Fills link and link_quality of each candidate (reads nl80211 through the table's interfaces). */
void mlxr_net_plan_read_links(mlxr_net_plan *p, const mlxr_netifs *t);

/* Sets c->poor from its link and the session bitrate. */
void mlxr_net_cand_judge(mlxr_net_cand *c, int bitrate_kbps);
/* Native (lane netpath-quality): the score in ms, lower is better: median + jitter + (p90 - median) +
 * 50 per failed probe + the history penalty. Needs mlxr_net_cand_stats (and the history) to have run. */
double mlxr_net_score(const mlxr_net_cand *c);
/* Native (lane wave4c-usb): the slot of a path in the history (MLXR_NETHIST_*), -1 for none. */
int mlxr_net_hist_index(mlxr_net_path path);
/* The history penalty for a loss of `pct` percent: 0 up to 0.5 percent, then 20 ms per percent, at most 150. */
double mlxr_net_hist_penalty(double pct);
/* Sets hist_loss_pct and hist_penalty_ms of each candidate from plan->hist (-1 and 0 for a path without
 * usable history: none, too old, too few frames). mlxr_net_choose does it. */
void mlxr_net_plan_apply_history(mlxr_net_plan *p);
/* True when a is the better choice. Both must have answered, and been judged: the lower score,
 * unless the scores are within 3 ms; then the better link quality (more than 5 points apart), then
 * Wi-Fi, then the USB cable, then the adapter. */
bool mlxr_net_better(const mlxr_net_cand *a, const mlxr_net_cand *b);
/* Fills the median, 90th percentile and jitter from the samples. */
void mlxr_net_cand_stats(mlxr_net_cand *c);
/* The choice over the probed candidates (pure): sets chosen, chosen_path, fell_back, toast,
 * summary. Returns chosen. For home/adapter with no answer on that path it returns the first
 * answering one of the other path. */
int mlxr_net_choose(mlxr_net_plan *p);

/* Probes the candidates with which[i] set (all if which is NULL) in parallel, `samples` probes each (the
 * first with serverinfo), within budget_ms. With first_wins it stops as soon as one candidate answered
 * and every earlier one has finished (for home/adapter). Fills the probe fields. */
void mlxr_net_probe(mlxr_net_plan *p, const bool *which, int samples, bool first_wins);

/* Everything: classify, read the links, probe, choose, log each candidate and the choice.
 * `t` may be NULL (the system's table is read). Returns the chosen index or -1. */
int mlxr_net_select(mlxr_net_plan *p, const mlxr_netifs *t);
/* One log line per candidate (to the backend's log hook), the history and the choice; also used by the CLI. */
void mlxr_net_log_plan(const mlxr_net_plan *p);
/* Native (lane wave4b-abr): the path kind for a start bitrate (xr/core/xr_abr.h: 0 Wi-Fi, 1 Steam Frame Wireless
 * Adapter, 2 wired network, 3 USB cable, -1 none). The home path is a wired network when the interface it went
 * through is not a Wi-Fi one (the same test that makes mlxr_net_path_describe say "Wired network"). `l` may be NULL. */
int mlxr_net_bitrate_kind(mlxr_net_path p, const mlxr_net_link *l);
/* The kind of the path mlxr_net_select last chose for this address (the chosen candidate's address, which is what
 * the app keeps as the PC's address for the stream); -1 when it never chose it. Thread safe. */
int mlxr_net_kind_for_address(const char *addr);
/* Native (lane wave1-failover): what the last choice measured per path, for a failover to another path in the
 * middle of a stream (failover.h). Filled by mlxr_net_select; indexed by mlxr_net_path (1..3). Thread safe. */
typedef struct {
    bool present;               /* a candidate on this path answered the probe */
    double score_ms;            /* its score (mlxr_net_score), -1 when not present */
    int64_t probed_ms;          /* CLOCK_MONOTONIC milliseconds of that probe */
    char address[128];
    bool vpn;                   /* Native (lane vpn-fallback): ... and it is a VPN address (no direct one answered on it) */
} mlxr_net_path_quality;
typedef struct {
    bool valid;                 /* a choice was made */
    bool pref_auto;             /* the setting was Automatic (a path set by hand is never left) */
    mlxr_net_path chosen;
    bool chosen_vpn;            /* Native (lane vpn-fallback): the stream's address is a VPN one */
    bool vpn_only_away;         /* ... and the setting: then a direct path is never left for a VPN one */
    int generation;             /* counts the unforced choices (a new stream, a reconnect) */
    mlxr_net_path_quality p[4];
} mlxr_net_quality;
void mlxr_net_quality_get(mlxr_net_quality *out);
/* The stream left this path for another: it is not a candidate again until the next unforced choice. */
void mlxr_net_quality_abandon(mlxr_net_path path);
/* The next mlxr_net_select (within 60 s) goes for this path alone, with no retry wait; if nothing answers on it
 * the other paths are tried as for a path set by hand. One shot. Used by the failover after a switch is decided. */
void mlxr_net_force_path(mlxr_net_path path);
/* Pure helpers for the tests: the same state without a plan. */
void mlxr_net_quality_reset(void);
bool mlxr_net_force_pending(mlxr_net_path *path);

/* Address and port the stream should use: the chosen candidate's. */
const char *mlxr_net_chosen_address(const mlxr_net_plan *p, uint16_t *port);

#ifdef __cplusplus
}
#endif
#endif
