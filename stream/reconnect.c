// See reconnect.h. GPLv3.
#include "reconnect.h"

#include <errno.h>
#include <string.h>

int mlxr_reconnect_retryable(int termCode) {
    switch (termCode) {
    case -100: // ML_ERROR_NO_VIDEO_TRAFFIC
    case -101: // ML_ERROR_NO_VIDEO_FRAME
    case -102: // ML_ERROR_UNEXPECTED_EARLY_TERMINATION
    case -1:   // the control stream timed out, was closed unannounced, or a thread failed
    case MLXR_TERM_DECODER_FAILED:
        return 1;
    case ENETDOWN:
    case ENETUNREACH:
    case ENETRESET:
    case ECONNABORTED:
    case ECONNRESET:
    case ENOTCONN:
    case ETIMEDOUT:
    case EHOSTDOWN:
    case EHOSTUNREACH:
    case EPIPE:
        return 1;
    default:
        return 0; // 0 graceful, -103 protected content, -104 frame conversion, the host's short reasons
    }
}

void mlxr_reconnect_init(MlxrReconnect* r) {
    memset(r, 0, sizeof(*r));
    r->upMs = -1;
}

static const int kLongMs[MLXR_RECONNECT_LONG_TRIES] = { 1000, 2000, 4000, 8000, 12000, 12000, 12000, 12000 };

void mlxr_reconnect_set_longer(MlxrReconnect* r, int longer) {
    if (r->state == MLXR_RC_IDLE) r->longer = longer != 0;
}

int mlxr_reconnect_tries(const MlxrReconnect* r) {
    return r->longer ? MLXR_RECONNECT_LONG_TRIES : MLXR_RECONNECT_TRIES;
}

int mlxr_reconnect_take_wake(MlxrReconnect* r) {
    if (!r->longer || r->wake != 1) return 0;
    r->wake = 2;
    return 1;
}

// When the next try starts: afterTry, the one before it has just failed
static void schedule(MlxrReconnect* r, int afterTry, int64_t nowMs) {
    r->attempt = r->used + 1;
    r->state = MLXR_RC_WAITING;
    if (!r->longer) {
        r->dueMs = nowMs + (r->attempt <= 1 ? MLXR_RECONNECT_DELAY1_MS : MLXR_RECONNECT_DELAY2_MS);
        return;
    }
    r->dueMs = (afterTry ? r->tryMs : nowMs) + kLongMs[r->attempt - 1];
    if (afterTry && r->dueMs < nowMs + MLXR_RECONNECT_LONG_REST_MS) r->dueMs = nowMs + MLXR_RECONNECT_LONG_REST_MS;
}

static void idle(MlxrReconnect* r) {
    r->state = MLXR_RC_IDLE;
    r->attempt = 0;
}

static void begin(MlxrReconnect* r, int64_t nowMs) {
    r->startMs = nowMs;
    r->answered = 0;
}

int mlxr_reconnect_drop(MlxrReconnect* r, int termCode, int64_t nowMs) {
    if (!mlxr_reconnect_retryable(termCode)) {
        idle(r);
        r->used = 0;
        return 0;
    }
    // A stream that held for the stable time is a recovery: a new series. A flapping one carries on with the
    // tries it has used.
    if (r->upMs < 0 || nowMs - r->upMs >= MLXR_RECONNECT_STABLE_MS) r->used = 0;
    if (r->used == 0) begin(r, nowMs);
    r->lastCode = termCode;
    if (r->used >= mlxr_reconnect_tries(r)) {
        idle(r);
        r->used = 0;
        return 0;
    }
    schedule(r, 0, nowMs);
    return 1;
}

int mlxr_reconnect_switch(MlxrReconnect* r, int64_t nowMs) {
    if (r->state != MLXR_RC_IDLE) return 0;
    r->used = 0;
    begin(r, nowMs);
    r->lastCode = MLXR_RC_CODE_SWITCH;
    r->attempt = 1;
    r->dueMs = nowMs + MLXR_RECONNECT_SWITCH_DELAY_MS;
    r->state = MLXR_RC_WAITING;
    return 1;
}

int mlxr_reconnect_due(MlxrReconnect* r, int64_t nowMs) {
    if (r->state != MLXR_RC_WAITING || nowMs < r->dueMs) return 0;
    r->state = MLXR_RC_TRYING;
    r->used = r->attempt;
    r->tryMs = nowMs;
    if (r->attempt == 1) r->wake = 0;
    return r->attempt;
}

int mlxr_reconnect_result(MlxrReconnect* r, MlxrReconnectOutcome outcome, int64_t nowMs) {
    if (r->state != MLXR_RC_TRYING) return 0;
    if (outcome != MLXR_RC_NO_ANSWER) r->answered++;
    if (outcome == MLXR_RC_OK) {
        r->upMs = nowMs;
        idle(r);
        return 0;
    }
    if (outcome == MLXR_RC_FATAL || outcome == MLXR_RC_STOPPED || r->used >= mlxr_reconnect_tries(r)) {
        idle(r);
        r->used = 0;
        return 0;
    }
    if (!r->wake) r->wake = 1;
    schedule(r, 1, nowMs);
    return 1;
}

void mlxr_reconnect_cancel(MlxrReconnect* r) {
    idle(r);
    r->used = 0;
}

int mlxr_reconnect_active(const MlxrReconnect* r) {
    return r->state != MLXR_RC_IDLE;
}

int mlxr_reconnect_say_again(MlxrReconnectSay* s, int what, int show, int64_t nowMs) {
    if (what != s->what) {
        s->what = what;
        s->saidMs = nowMs;
        return 0;
    }
    if (!what || !show || nowMs - s->saidMs < MLXR_RECONNECT_SAY_MS) return 0;
    s->saidMs = nowMs;
    return 1;
}

static MlxrReconnectEvent sayNext(MlxrReconnect* r, const MlxrReconnectOps* ops) {
    if (ops->scheduled) ops->scheduled(ops->user, r->attempt, mlxr_reconnect_tries(r), r->lastCode);
    return MLXR_RC_EV_SCHEDULED;
}

// The next try is scheduled. The offer comes before it once the PC has answered as many tries as the shorter series has,
// and no sooner after the drop than that one is over
static MlxrReconnectEvent goOn(MlxrReconnect* r, const MlxrReconnectOps* ops, int64_t nowMs) {
    if (r->longer && r->answered >= MLXR_RECONNECT_TRIES && ops->offer
        && nowMs - r->startMs >= MLXR_RECONNECT_DELAY1_MS + MLXR_RECONNECT_DELAY2_MS && ops->offer(ops->user, r->lastCode)) {
        r->state = MLXR_RC_PAUSED;
        return MLXR_RC_EV_OFFERED;
    }
    return sayNext(r, ops);
}

MlxrReconnectEvent mlxr_reconnect_go_on(MlxrReconnect* r, const MlxrReconnectOps* ops, int64_t nowMs) {
    if (r->state != MLXR_RC_PAUSED) return MLXR_RC_EV_NONE;
    r->state = MLXR_RC_WAITING;
    if (r->dueMs < nowMs + MLXR_RECONNECT_LONG_REST_MS) r->dueMs = nowMs + MLXR_RECONNECT_LONG_REST_MS;
    return sayNext(r, ops);
}

MlxrReconnectEvent mlxr_reconnect_on_drop(MlxrReconnect* r, const MlxrReconnectOps* ops, int termCode, int64_t nowMs) {
    if (mlxr_reconnect_drop(r, termCode, nowMs)) return goOn(r, ops, nowMs);
    if (ops->gaveUp) ops->gaveUp(ops->user, termCode, MLXR_RC_FAILED);
    return MLXR_RC_EV_GAVE_UP;
}

MlxrReconnectEvent mlxr_reconnect_poll(MlxrReconnect* r, const MlxrReconnectOps* ops, int64_t nowMs) {
    if (r->state != MLXR_RC_WAITING) return MLXR_RC_EV_NONE;
    int attempt = mlxr_reconnect_due(r, nowMs);
    if (attempt == 0) return MLXR_RC_EV_WAITING;
    MlxrReconnectOutcome out = ops->attempt ? ops->attempt(ops->user, attempt) : MLXR_RC_FAILED;
    int64_t endMs = ops->nowMs ? ops->nowMs(ops->user) : nowMs;
    int more = mlxr_reconnect_result(r, out, endMs);
    if (out == MLXR_RC_OK) {
        if (ops->resumed) ops->resumed(ops->user, attempt);
        return MLXR_RC_EV_RESUMED;
    }
    if (more) return goOn(r, ops, endMs);
    if (out == MLXR_RC_STOPPED) return MLXR_RC_EV_NONE;
    if (ops->gaveUp) ops->gaveUp(ops->user, r->lastCode, out);
    return MLXR_RC_EV_GAVE_UP;
}
