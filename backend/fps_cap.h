/* The most the host is ever told about the headset's refresh rate. GPLv3.
 *
 * The Steam Frame's display runs at 72, 90, 120 or 144 Hz, one rate per app: SteamVR's per-app
 * setting preferredRefreshRate picks it, and the OpenXR runtime then offers that one rate. A stream
 * request above the rate the display is on (a Moonlight setting picked on a flat screen, a 165 or
 * 360 Hz gamescope output) makes a Windows Sunshine host build a virtual display at a rate the
 * headset does not show. The launch URL's mode, the STREAM_CONFIGURATION's fps and
 * clientRefreshRateX100 all go through this one cap.
 * Native (lane refresh): the ceiling was 90; it is now 144, and the cap is the display's own rate.
 * Header only, so the VR client, the stream code and the tests share it. */
#ifndef MLXR_FPS_CAP_H
#define MLXR_FPS_CAP_H

#define MLXR_FPS_CAP 144        /* the ceiling, whatever the display reports */
#define MLXR_FPS_CAP_FLOOR 30   /* a reported display rate below this is not believed */
/* Native (lane refresh): the cap while SteamVR has not said what the display is on: the rate
 * packaging/install.sh sets for the app, so a 120 or 144 fps stream only starts on a display
 * known to run at that rate */
#define MLXR_FPS_CAP_UNKNOWN 90

/* The highest fps to ask the host for, given the rate SteamVR reports for the headset's display
 * (0 or less when not known yet): that rate up to the 144 ceiling (72, 90, 120 or 144 on the
 * Frame), 144 for a faster display, 90 while it is not known. */
static inline int mlxr_fps_cap_for_display(int display_hz)
{
    if (display_hz < MLXR_FPS_CAP_FLOOR) return MLXR_FPS_CAP_UNKNOWN;
    return display_hz < MLXR_FPS_CAP ? display_hz : MLXR_FPS_CAP;
}

/* fps limited to cap (the cap itself limited to the ceiling; cap <= 0 means the ceiling). */
static inline int mlxr_fps_clamp(int fps, int cap)
{
    if (cap <= 0 || cap > MLXR_FPS_CAP) cap = MLXR_FPS_CAP;
    return fps > cap ? cap : fps;
}

/* Native (lane artemis-settings): the fps to ask for. match (the flat page's "Match headset",
 * --fps match): the display's own rate under the ceiling; else the requested rate, capped. */
static inline int mlxr_fps_for_request(int requested, int display_hz, int match)
{
    int cap = mlxr_fps_cap_for_display(display_hz);
    if (match || requested <= 0) return cap;
    return requested > cap ? cap : requested;
}

/* Native (1.6.0): the display rate a stream started in the flat window goes by. Nothing reports the headset's rate
 * there, and the 90 for a rate not known held every such stream at 90 fps whatever was picked. known_hz: a rate VR
 * reported or measured earlier in this run, 0 for none. window_hz: what the window's display says, 0 or less while
 * unknown; "Match headset" goes by it. A rate picked is asked for as it is, up to the ceiling. */
static inline int mlxr_fps_flat_display(int known_hz, int window_hz, int match)
{
    if (known_hz >= MLXR_FPS_CAP_FLOOR) return known_hz;
    return match ? window_hz : MLXR_FPS_CAP;
}

/* Native (1.6.0): a Match headset launch in Flat waits for that window_hz, polled every MLXR_WINDOW_RATE_POLL_MS. The
 * launch comes before the window is open (on the Frame it opens 2.2 to 2.5 s after the start, the PC is found at 0.1 to
 * 1.2 s), and the window opens at one rate and can move to another: first its first rate, 5 s at most, then the same
 * rate for 0.3 s, 1.5 s at most. A rate picked waits for nothing. */
#define MLXR_WINDOW_RATE_POLL_MS 100
#define MLXR_WINDOW_RATE_OPEN_POLLS 50
#define MLXR_WINDOW_RATE_SETTLE_POLLS 15
#define MLXR_WINDOW_RATE_SAME 3

typedef struct MlxrWindowRate {
    int hz;      /* the window's rate so far: 0 not said yet, less than 0 it can't say */
    int same;    /* polls in a row that gave the same rate as the one before */
    int polls;   /* before the first rate, then since it */
} MlxrWindowRate;

/* One poll, w zeroed before the first; 1 when the wait is over and w->hz is the answer. */
static inline int mlxr_window_rate_step(MlxrWindowRate* w, int match, int hz)
{
    if (!match) return 1;
    if (hz == 0 && w->hz == 0) return ++w->polls >= MLXR_WINDOW_RATE_OPEN_POLLS;
    if (w->hz == 0) w->polls = 0;
    w->same = hz == w->hz ? w->same + 1 : 0;
    w->hz = hz;
    return hz < 0 || w->same >= MLXR_WINDOW_RATE_SAME || ++w->polls >= MLXR_WINDOW_RATE_SETTLE_POLLS;
}

/* Native (lane rate-match): the fps to ask the host for again once the rate the headset really runs at
 * (display_hz, whole Hz, 0 or less while it is being measured) is known, when the launch's own rule
 * (mlxr_fps_for_request on requested, the rate asked for before the cap) gives another fps than the
 * stream's (stream_fps); 0 to leave the stream as it is. With match ("Match headset") that is the
 * display's rate; with a set rate it is that rate under the display's, so a cap taken from a stale rate is
 * lifted (or lowered) and a rate under the display's is never changed. SteamVR can report a stale rate when
 * the session starts (90 Hz with the display on its per-app 144) and moves the rate mid session, so this
 * is asked again after each. */
static inline int mlxr_fps_rematch(int match, int requested, int stream_fps, int display_hz)
{
    if (stream_fps <= 0 || display_hz < MLXR_FPS_CAP_FLOOR) return 0;
    int want = mlxr_fps_for_request(requested > 0 ? requested : stream_fps, display_hz, match);
    return want != stream_fps ? want : 0;
}

/* Restarts for the rate a stream started by the user may take, so a display that keeps moving (or a
 * measurement that keeps changing its mind) cannot keep the stream reconnecting */
#define MLXR_FPS_REMATCH_MAX 3

/* Native (lane vrrate): a stream switched from the flat window to VR keeps the rate it started at (the
 * window's, 90 while no headset rate was known), and VR can run faster (144 Hz). With [display]
 * vr_rate_restart on, the stream is started again at VR's rate once per switch: armed by the switch,
 * decided on the first measured display rate after it (the arm goes then, whatever the answer), only
 * upward (a lower measured rate was SteamVR pacing the app at half rate in 1.3.3, not the display), never
 * on a custom (Apollo) rate, and only on a PC and app seen keeping the app when the client leaves
 * (host_ends: stream/host_app.h's value, MLXR_HOSTAPP_KEEPS (-1); 0 nothing known, more than 0 seen ending it):
 * a PC set to end the app on disconnect would end the game. */
typedef struct MlxrVrRate {
    int armed;   /* a switch to VR waits for its decision */
} MlxrVrRate;

static inline void mlxr_vrrate_arm(MlxrVrRate* v) { v->armed = 1; }
static inline void mlxr_vrrate_disarm(MlxrVrRate* v) { v->armed = 0; }

/* Why mlxr_vrrate_step answered as it did, for the log */
enum {
    MLXR_VRRATE_RESTART = 0,   /* restart at the returned fps */
    MLXR_VRRATE_IDLE,          /* no switch waiting */
    MLXR_VRRATE_MEASURING,     /* armed, the display rate not measured yet: ask again */
    MLXR_VRRATE_SETTING_OFF,
    MLXR_VRRATE_CUSTOM,        /* a custom (Apollo) rate keeps its own cap */
    MLXR_VRRATE_HOST_ENDS,     /* this PC was seen ending the app on a disconnect */
    MLXR_VRRATE_MATCHES,       /* the stream is at (or over) what VR's rate gives already */
    MLXR_VRRATE_HOST_UNKNOWN,  /* this PC and app not seen keeping the app on a disconnect yet */
};

/* The fps to restart at (more than 0), else 0 with *why set. The arm goes with any answer but MEASURING,
 * so one switch restarts once at the most. */
static inline int mlxr_vrrate_step(MlxrVrRate* v, int on, int custom, int host_ends, int match, int requested,
                                   int stream_fps, int display_hz, int* why)
{
    int w = MLXR_VRRATE_IDLE, want = 0;
    if (!v->armed) w = MLXR_VRRATE_IDLE;
    else if (display_hz < MLXR_FPS_CAP_FLOOR) w = MLXR_VRRATE_MEASURING;
    else {
        int r = mlxr_fps_rematch(match, requested, stream_fps, display_hz);
        w = !on ? MLXR_VRRATE_SETTING_OFF : custom ? MLXR_VRRATE_CUSTOM : host_ends > 0 ? MLXR_VRRATE_HOST_ENDS
          : r <= stream_fps ? MLXR_VRRATE_MATCHES : host_ends < 0 ? MLXR_VRRATE_RESTART : MLXR_VRRATE_HOST_UNKNOWN;
        if (w == MLXR_VRRATE_RESTART) want = r;
        v->armed = 0;
    }
    if (why) *why = w;
    return want;
}

#endif
