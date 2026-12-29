// Moonlight XR Native (lane wave1-burst): config.ini's [stream] values the stream session
// (stream/session.c) reads when a stream starts. main sets them from config.ini before any stream (a stream
// that stays in Flat never runs xrApplySettings), and xrApplySettings (xr_prefs.c) again in VR. GPLv3.
#pragma once

#define MLXR_RFI_IDR_MS_DEFAULT 500 // ui/settings.c's default for [stream] rfi_idr_ms

/** [stream] rfi_idr_ms: at most one IDR frame request of the client's own per this many ms (0: no cap). */
void xrStreamPrefsSetRfiIdrMs(int ms);
int xrStreamPrefsRfiIdrMs(void);

/** Native (lane wave1-failover) [stream] failover (0 off, 1 on) and failover_burst_ms: the path failover
 *  (stream/failover.h) reads them every second, so a change applies to the running stream. */
void xrStreamPrefsSetFailover(int on, int burstMs);
int xrStreamPrefsFailover(void);
int xrStreamPrefsFailoverBurstMs(void);

/** All of them from the settings. */
struct Settings;
void xrStreamPrefsFromSettings(const struct Settings* s);
