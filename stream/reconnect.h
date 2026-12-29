// Moonlight XR Native (lane wave3-session): when a dropped stream is worth
// trying again, and the retry schedule. No network, no headset, no clock of
// its own (the caller passes milliseconds), so a test drives all of it with a
// fake session. GPLv3.
//
// The app keeps the scene (room, screen, 3D state) up while it retries: two
// tries on the same app, the first 2 s after the drop and the second 5 s
// after the first one failed. Each try asks the host to resume its running
// session, so the app is never launched twice. A user's exit or disconnect
// cancels the series; a refusal that retrying cannot fix (not paired, the
// certificate changed) ends it. When it is over the caller takes the old way
// out: back to the launcher with the stream-ended exit code.
//
// Native (1.6.0): with [stream] reconnect_longer the series goes on after those
// two, eight tries in all over about a minute, the gaps growing.
#pragma once
#include <stdint.h>

#define MLXR_RECONNECT_TRIES 2
// Milliseconds from the drop (try 1) or from the failure of the previous try
// (try 2) to the try
#define MLXR_RECONNECT_DELAY1_MS 2000
#define MLXR_RECONNECT_DELAY2_MS 5000
// Native (1.6.0): the longer series, with Moonlight XR's own gaps (StreamRecovery: 1, 2, 4, 8, then 12 s; the table is
// in reconnect.c). The first counts from the drop, the others from the start of the try before, which can take
// seconds on a PC that is gone, so that the whole is about a minute; never less than LONG_REST_MS after its end.
#define MLXR_RECONNECT_LONG_TRIES 8
#define MLXR_RECONNECT_LONG_REST_MS 1000
// A reconnected stream that lasts this long counts as a recovery: a drop after
// it starts a fresh series. A shorter one is a flapping link, and the tries
// already used stay used, so the series cannot go on for ever.
#define MLXR_RECONNECT_STABLE_MS 30000

// Whether a termination code of moonlight-common-c's connectionTerminated is a
// dropped connection worth another try: -100 no video traffic, -101 no video
// frame, -102 early termination, -1 the control stream timed out or was
// closed without a word, and the socket errors (an errno, positive) that a
// lost link ends with. Not 0 (the host ended the stream: the app exited or
// the user quit it there), -103 protected content and -104 frame conversion
// (the host cannot encode, retrying meets the same wall) or anything else.
int mlxr_reconnect_retryable(int termCode);
// Native (lane decoder-recovery): not a common-c code. The session ends the stream with it when the hardware
// decoder failed for good; a retry opens a fresh decoder, so it is retryable.
#define MLXR_TERM_DECODER_FAILED (-1001)

// What a try came to
typedef enum {
    MLXR_RC_OK = 0,      // the stream is up again
    MLXR_RC_FAILED = 1,  // did not connect: the next try, if any, may
    MLXR_RC_FATAL = 2,   // refused for a reason a retry will not change (pairing, certificate, the host's session is gone)
    // Native (1.6.0)
    MLXR_RC_STOPPED = 3, // the user left during it; the caller's stop does the rest
    MLXR_RC_NO_ANSWER = 4 // failed, and the PC did not answer
} MlxrReconnectOutcome;

typedef enum {
    MLXR_RC_IDLE = 0,
    MLXR_RC_WAITING,     // a try is scheduled
    MLXR_RC_TRYING,      // a try is under way (the caller is inside the connect)
    MLXR_RC_PAUSED       // native (1.6.0): the lower bitrate offer is up, a try waits behind it (mlxr_reconnect_go_on)
} MlxrReconnectState;

typedef struct MlxrReconnect {
    int state;           // MlxrReconnectState
    int used;            // tries started in this series (kept when a short-lived reconnect drops again)
    int attempt;         // the try waiting or under way, 1-based; 0 idle
    int64_t dueMs;       // when the waiting try starts
    int64_t upMs;        // when the last try succeeded, -1 never
    int lastCode;        // the termination code that began the series
    // Native (1.6.0)
    int longer;          // the longer series
    int64_t tryMs;       // when the last try started
    int wake;            // the PC's wake packet: 0 no try has failed yet, 1 one has, 2 sent
    int64_t startMs;     // when the series began
    int answered;        // its tries that the PC answered
} MlxrReconnect;

void mlxr_reconnect_init(MlxrReconnect* r);

// Native (1.6.0): the longer series or the two tries, from the next drop: a series under way keeps its own
void mlxr_reconnect_set_longer(MlxrReconnect* r, int longer);
// The tries of a series: 2, or 8 with the longer one
int mlxr_reconnect_tries(const MlxrReconnect* r);
// 1 once a series, from the first failed try on, and only in the longer one: the PC may be asleep, wake it now
int mlxr_reconnect_take_wake(MlxrReconnect* r);

// The stream dropped with this code at nowMs. Returns 1 when a try was
// scheduled (state WAITING, attempt set), 0 when the drop is not worth one or
// the series has used its tries: the caller takes the old way out.
int mlxr_reconnect_drop(MlxrReconnect* r, int termCode, int64_t nowMs);

// Returns the try number to start now (from 1) and moves to TRYING, else 0
int mlxr_reconnect_due(MlxrReconnect* r, int64_t nowMs);

// How the try went. Returns 1 when another try was scheduled, 0 when the
// series is over (it worked, was fatal, or there are no tries left): idle.
int mlxr_reconnect_result(MlxrReconnect* r, MlxrReconnectOutcome outcome, int64_t nowMs);

// Native (lane wave1-failover): the stream is still up but leaves its network path for another one (the path
// failover, backend/failover.h; the caller has forced the path with mlxr_net_force_path). A try is scheduled
// MLXR_RECONNECT_SWITCH_DELAY_MS from now, as a fresh series of tries (a deliberate move is not a failure,
// the tries are all there) and the connect picks the path again, as every try does. Returns 1 when it was
// scheduled, 0 when a series is already waiting or under way. The caller tears the stream down as for a drop
// (the scene stays); lastCode is MLXR_RC_CODE_SWITCH.
#define MLXR_RECONNECT_SWITCH_DELAY_MS 500
#define MLXR_RC_CODE_SWITCH (-1000)
int mlxr_reconnect_switch(MlxrReconnect* r, int64_t nowMs);

// The user left (exit, disconnect): whatever was scheduled is dropped
void mlxr_reconnect_cancel(MlxrReconnect* r);

// 1 while a try is scheduled or under way
int mlxr_reconnect_active(const MlxrReconnect* r);

// Native (1.6.0): the flat window shows nothing of a reconnect but its notice, a toast that lasts 4 s, and the caller of
// the tries is inside one for longer than that. So the frame loop says it again: what, the notice's number (0: none is
// due), was said when it changed; show 0 where something else shows it. 1 when it is time.
#define MLXR_RECONNECT_SAY_MS 3000
typedef struct MlxrReconnectSay {
    int what;
    int64_t saidMs;
} MlxrReconnectSay;
int mlxr_reconnect_say_again(MlxrReconnectSay* s, int what, int show, int64_t nowMs);

// ---- the loop around it, with the session behind hooks ----

typedef struct MlxrReconnectOps {
    void* user;
    // A try is scheduled: the notice "Connection lost, reconnecting (n/max)"
    void (*scheduled)(void* user, int attempt, int max, int termCode);
    // Make the try; the same app, resuming the host's session
    MlxrReconnectOutcome (*attempt)(void* user, int attempt);
    // The stream is back
    void (*resumed)(void* user, int attempt);
    // No more tries: the caller takes the old way out
    void (*gaveUp)(void* user, int termCode, MlxrReconnectOutcome last);
    // Optional: the time now, in the caller's milliseconds. A try can take
    // seconds, and the next delay counts from its end; without this it
    // counts from the poll's own time.
    int64_t (*nowMs)(void* user);
    // Native (1.6.0), optional: the longer series would go on, and the PC has answered two of its tries, as in the two
    // alone. The lower bitrate offer comes here, no sooner after the drop than there: 1 when it is up, and the series
    // then waits for mlxr_reconnect_go_on or a cancel.
    int (*offer)(void* user, int termCode);
} MlxrReconnectOps;

typedef enum {
    MLXR_RC_EV_NONE = 0,   // nothing is scheduled
    MLXR_RC_EV_SCHEDULED,  // a try was scheduled (by the drop, or after a failed try)
    MLXR_RC_EV_RESUMED,
    MLXR_RC_EV_GAVE_UP,    // the drop was not worth a try, or the tries are used
    MLXR_RC_EV_WAITING,    // a series is waiting for its time
    MLXR_RC_EV_OFFERED     // native (1.6.0): the series waits with the offer up
} MlxrReconnectEvent;

// The stream dropped: decides, and calls scheduled() or gaveUp()
MlxrReconnectEvent mlxr_reconnect_on_drop(MlxrReconnect* r, const MlxrReconnectOps* ops, int termCode, int64_t nowMs);
// Once per loop turn: when a try is due, makes it and calls resumed(),
// scheduled() (the next try) or gaveUp(). NONE after a try the user left in: the series is over, nothing is said
MlxrReconnectEvent mlxr_reconnect_poll(MlxrReconnect* r, const MlxrReconnectOps* ops, int64_t nowMs);
// Native (1.6.0): the offer went by without a stream (nobody answered it, or its try failed): the longer series goes on
// with the tries it has left, and scheduled() is called. NONE when no series waits behind an offer: the two tries, or
// an offer made after the last try
MlxrReconnectEvent mlxr_reconnect_go_on(MlxrReconnect* r, const MlxrReconnectOps* ops, int64_t nowMs);
