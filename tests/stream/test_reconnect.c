// Moonlight XR Native (lane wave3-session): auto-reconnect (stream/reconnect.h)
// driven by a fake session on a clock the test moves. GPLv3.
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../xrcore/check.h"
#include "../../stream/reconnect.h"

// The fake session: what the app would do, recorded
typedef struct {
    int64_t now;
    MlxrReconnectOutcome script[4]; // what each try comes to
    int scripted;
    int tries, noticed, resumed, gaveUp;
    int noticeAttempt[8], noticeMax[8], noticeN;
    int tryAt[4];                   // the clock when each try began
    int gaveUpCode;
    MlxrReconnectOutcome gaveUpLast;
    int64_t tryTakes;               // how long a try runs on the clock
} Fake;

static void fkScheduled(void* u, int attempt, int max, int code) {
    Fake* f = u;
    f->noticed++;
    (void)code;
    if (f->noticeN < 8) {
        f->noticeAttempt[f->noticeN] = attempt;
        f->noticeMax[f->noticeN] = max;
        f->noticeN++;
    }
}
static MlxrReconnectOutcome fkAttempt(void* u, int attempt) {
    Fake* f = u;
    if (f->tries < 4) f->tryAt[f->tries] = (int)f->now;
    MlxrReconnectOutcome o = f->tries < f->scripted ? f->script[f->tries] : MLXR_RC_FAILED;
    f->tries++;
    (void)attempt;
    f->now += f->tryTakes;
    return o;
}
static void fkResumed(void* u, int attempt) { (void)attempt; ((Fake*)u)->resumed++; }
static void fkGaveUp(void* u, int code, MlxrReconnectOutcome last) {
    Fake* f = u;
    f->gaveUp++;
    f->gaveUpCode = code;
    f->gaveUpLast = last;
}
static int64_t fkNow(void* u) { return ((Fake*)u)->now; }

static MlxrReconnectOps opsFor(Fake* f, int withClock) {
    MlxrReconnectOps ops = { f, fkScheduled, fkAttempt, fkResumed, fkGaveUp, withClock ? fkNow : NULL };
    return ops;
}

// Runs the loop's polls every 100 ms until nothing is scheduled; returns the last event
static MlxrReconnectEvent runOut(MlxrReconnect* r, const MlxrReconnectOps* ops, Fake* f, int64_t limitMs) {
    MlxrReconnectEvent ev = MLXR_RC_EV_NONE, last = MLXR_RC_EV_NONE;
    int64_t end = f->now + limitMs;
    while (mlxr_reconnect_active(r) && f->now < end) {
        ev = mlxr_reconnect_poll(r, ops, f->now);
        if (ev != MLXR_RC_EV_WAITING && ev != MLXR_RC_EV_NONE) last = ev;
        if (ev == MLXR_RC_EV_RESUMED || ev == MLXR_RC_EV_GAVE_UP) break;
        f->now += 100;
    }
    return last;
}

static void testCodes(void) {
    // The ones the plan names, and the control stream's own
    CHECK(mlxr_reconnect_retryable(-100));   // no video traffic
    CHECK(mlxr_reconnect_retryable(-102));   // early termination
    CHECK(mlxr_reconnect_retryable(-101));   // no video frame
    CHECK(mlxr_reconnect_retryable(-1));     // control stream timeout, unannounced close
    CHECK(mlxr_reconnect_retryable(MLXR_TERM_DECODER_FAILED)); // the hardware decoder failed: a fresh one
    CHECK(mlxr_reconnect_retryable(ETIMEDOUT));
    CHECK(mlxr_reconnect_retryable(ECONNRESET));
    CHECK(mlxr_reconnect_retryable(ENETUNREACH));
    CHECK(mlxr_reconnect_retryable(EHOSTUNREACH));
    CHECK(mlxr_reconnect_retryable(ENETDOWN));
    // The host ended it (the user quit the app on the PC, or the app exited), or cannot encode
    CHECK(!mlxr_reconnect_retryable(0));
    CHECK(!mlxr_reconnect_retryable(-103));  // protected content
    CHECK(!mlxr_reconnect_retryable(-104));  // frame conversion
    CHECK(!mlxr_reconnect_retryable(-2));
    CHECK(!mlxr_reconnect_retryable(-1000));
    CHECK(!mlxr_reconnect_retryable(EACCES));
    CHECK(!mlxr_reconnect_retryable(0x0100));
}

static void testNoRetryForOtherCodes(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 0);
    // The host closed the stream: straight to the old way out, nothing scheduled, no notice
    CHECK(mlxr_reconnect_on_drop(&r, &ops, 0, 5000) == MLXR_RC_EV_GAVE_UP);
    CHECK(!mlxr_reconnect_active(&r) && f.noticed == 0 && f.gaveUp == 1 && f.gaveUpCode == 0);
    CHECK(mlxr_reconnect_on_drop(&r, &ops, -103, 6000) == MLXR_RC_EV_GAVE_UP);
    CHECK(f.gaveUp == 2 && f.gaveUpCode == -103 && f.tries == 0);
    CHECK(mlxr_reconnect_poll(&r, &ops, 99000) == MLXR_RC_EV_NONE);
}

static void testBackoffAndSuccess(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    f.script[0] = MLXR_RC_OK;
    f.scripted = 1;
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 1);
    f.now = 10000;
    CHECK(mlxr_reconnect_on_drop(&r, &ops, -100, f.now) == MLXR_RC_EV_SCHEDULED);
    CHECK(f.noticeN == 1 && f.noticeAttempt[0] == 1 && f.noticeMax[0] == 2);   // "(1/2)"
    CHECK(r.state == MLXR_RC_WAITING && r.dueMs == 12000);
    CHECK(mlxr_reconnect_poll(&r, &ops, 11999) == MLXR_RC_EV_WAITING && f.tries == 0);
    f.now = 12000;
    CHECK(mlxr_reconnect_poll(&r, &ops, f.now) == MLXR_RC_EV_RESUMED);
    CHECK(f.tries == 1 && f.tryAt[0] == 12000 && f.resumed == 1 && f.gaveUp == 0);
    CHECK(!mlxr_reconnect_active(&r));
    CHECK(f.noticeN == 1);   // success is silent: no further notice
}

static void testBackoffSecondTry(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    f.script[0] = MLXR_RC_FAILED;
    f.script[1] = MLXR_RC_OK;
    f.scripted = 2;
    f.tryTakes = 1500;   // a try takes a moment: the 5 s counts from its end
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 1);
    f.now = 0;
    mlxr_reconnect_on_drop(&r, &ops, -102, 0);
    MlxrReconnectEvent last = runOut(&r, &ops, &f, 60000);
    CHECK(last == MLXR_RC_EV_RESUMED);
    CHECK(f.tries == 2 && f.tryAt[0] == 2000);
    CHECK(f.tryAt[1] == 2000 + 1500 + 5000);
    CHECK(f.noticeN == 2 && f.noticeAttempt[0] == 1 && f.noticeAttempt[1] == 2 && f.noticeMax[1] == 2);   // "(2/2)"
    CHECK(f.resumed == 1 && f.gaveUp == 0);
}

static void testGiveUpAfterTwo(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    f.scripted = 0;   // every try fails
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 1);
    mlxr_reconnect_on_drop(&r, &ops, ETIMEDOUT, 0);
    MlxrReconnectEvent last = runOut(&r, &ops, &f, 60000);
    CHECK(last == MLXR_RC_EV_GAVE_UP);
    CHECK(f.tries == 2 && f.gaveUp == 1 && f.gaveUpCode == ETIMEDOUT && f.gaveUpLast == MLXR_RC_FAILED);
    CHECK(f.tryAt[0] == 2000 && f.tryAt[1] == 7000);   // 2 s after the drop, 5 s after the first failure
    CHECK(!mlxr_reconnect_active(&r) && f.resumed == 0);
    CHECK(mlxr_reconnect_poll(&r, &ops, 100000) == MLXR_RC_EV_NONE && f.tries == 2);
}

static void testFatalStopsAtOnce(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    f.script[0] = MLXR_RC_FATAL;   // not paired / the certificate changed / the host's session is gone
    f.scripted = 1;
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 1);
    mlxr_reconnect_on_drop(&r, &ops, -1, 0);
    CHECK(runOut(&r, &ops, &f, 60000) == MLXR_RC_EV_GAVE_UP);
    CHECK(f.tries == 1 && f.gaveUp == 1 && f.gaveUpLast == MLXR_RC_FATAL && f.noticeN == 1);
}

static void testCancel(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 0);
    // The user presses Exit or Disconnect while a try waits: nothing more is tried
    mlxr_reconnect_on_drop(&r, &ops, -100, 0);
    CHECK(mlxr_reconnect_active(&r));
    mlxr_reconnect_cancel(&r);
    CHECK(!mlxr_reconnect_active(&r));
    CHECK(mlxr_reconnect_poll(&r, &ops, 50000) == MLXR_RC_EV_NONE && f.tries == 0 && f.gaveUp == 0);

    // Between the two tries as well
    memset(&f, 0, sizeof(f));
    mlxr_reconnect_init(&r);
    mlxr_reconnect_on_drop(&r, &ops, -100, 0);
    CHECK(mlxr_reconnect_poll(&r, &ops, 2000) == MLXR_RC_EV_SCHEDULED && f.tries == 1);
    CHECK(r.state == MLXR_RC_WAITING && r.attempt == 2);
    mlxr_reconnect_cancel(&r);
    CHECK(mlxr_reconnect_poll(&r, &ops, 60000) == MLXR_RC_EV_NONE && f.tries == 1 && f.gaveUp == 0);

    // A cancelled series is forgotten: the next drop starts from the first try
    CHECK(mlxr_reconnect_drop(&r, -100, 70000) == 1 && r.attempt == 1 && r.dueMs == 72000);
}

static void testFlappingLinkDoesNotLoopForever(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    f.script[0] = MLXR_RC_OK;
    f.script[1] = MLXR_RC_OK;
    f.script[2] = MLXR_RC_OK;
    f.scripted = 3;
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 1);
    // Up, drops, comes back, drops again within the stable time: the second drop has only one try left
    f.now = 0;
    mlxr_reconnect_on_drop(&r, &ops, -100, f.now);
    f.now = 2000;
    CHECK(mlxr_reconnect_poll(&r, &ops, f.now) == MLXR_RC_EV_RESUMED);
    f.now = 8000;   // 6 s later it drops again
    CHECK(mlxr_reconnect_on_drop(&r, &ops, -100, f.now) == MLXR_RC_EV_SCHEDULED);
    CHECK(r.attempt == 2 && r.dueMs == 13000);   // try 2 of 2, with its 5 s
    f.now = 13000;
    CHECK(mlxr_reconnect_poll(&r, &ops, f.now) == MLXR_RC_EV_RESUMED);
    f.now = 15000;   // and again: the tries are used
    CHECK(mlxr_reconnect_on_drop(&r, &ops, -100, f.now) == MLXR_RC_EV_GAVE_UP);
    CHECK(f.gaveUp == 1 && !mlxr_reconnect_active(&r));

    // A link that held for the stable time is a recovery: a fresh series of two
    f.now = 15000 + 40000;
    CHECK(mlxr_reconnect_on_drop(&r, &ops, -100, f.now) == MLXR_RC_EV_SCHEDULED && r.attempt == 1);
}

static void testStableThenDrop(void) {
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    CHECK(mlxr_reconnect_drop(&r, -100, 0) == 1);
    CHECK(mlxr_reconnect_due(&r, 2000) == 1);
    CHECK(mlxr_reconnect_result(&r, MLXR_RC_OK, 2500) == 0);
    CHECK(r.upMs == 2500 && r.state == MLXR_RC_IDLE);
    CHECK(mlxr_reconnect_drop(&r, -100, 2500 + MLXR_RECONNECT_STABLE_MS - 1) == 1 && r.attempt == 2);
    mlxr_reconnect_cancel(&r);
    CHECK(mlxr_reconnect_drop(&r, -100, 2500 + MLXR_RECONNECT_STABLE_MS) == 1 && r.attempt == 1);
    // due() before the time, or when idle, starts nothing
    CHECK(mlxr_reconnect_due(&r, 2500 + MLXR_RECONNECT_STABLE_MS) == 0);
    mlxr_reconnect_cancel(&r);
    CHECK(mlxr_reconnect_due(&r, 999999) == 0);
    CHECK(mlxr_reconnect_result(&r, MLXR_RC_OK, 5) == 0 && r.upMs == 2500);   // a result with no try under way is ignored
}

// Native (lane wave1-failover): a deliberate move to another network path. The stream is up, a series of tries
// starts at once (500 ms) with all its tries, without the "connection lost" notice; a failed first try is followed
// by the second as for a drop; a series already waiting is not doubled.
static void testSwitch(void) {
    Fake f;
    memset(&f, 0, sizeof(f));
    f.script[0] = MLXR_RC_OK;
    f.scripted = 1;
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = opsFor(&f, 1);
    f.now = 90000;
    CHECK(mlxr_reconnect_switch(&r, f.now) == 1);
    CHECK(r.state == MLXR_RC_WAITING && r.attempt == 1 && r.dueMs == 90500 && r.used == 0 && r.lastCode == MLXR_RC_CODE_SWITCH);
    CHECK(f.noticed == 0);   // the caller says the move itself
    CHECK(mlxr_reconnect_switch(&r, f.now) == 0 && r.dueMs == 90500);   // a series is waiting: not started twice
    CHECK(mlxr_reconnect_poll(&r, &ops, 90499) == MLXR_RC_EV_WAITING && f.tries == 0);
    f.now = 90500;
    CHECK(mlxr_reconnect_poll(&r, &ops, f.now) == MLXR_RC_EV_RESUMED);
    CHECK(f.tries == 1 && f.tryAt[0] == 90500 && !mlxr_reconnect_active(&r) && r.upMs == 90500);

    // The first try fails: the second follows after the usual 5 s, then the series is over
    memset(&f, 0, sizeof(f));
    f.scripted = 0;
    mlxr_reconnect_init(&r);
    ops = opsFor(&f, 1);
    f.now = 1000;
    CHECK(mlxr_reconnect_switch(&r, f.now) == 1);
    CHECK(runOut(&r, &ops, &f, 60000) == MLXR_RC_EV_GAVE_UP);
    CHECK(f.tries == 2 && f.tryAt[0] == 1500 && f.tryAt[1] == 6500 && f.gaveUp == 1 && f.gaveUpCode == MLXR_RC_CODE_SWITCH);

    // A try is under way or waiting after a drop: a switch is refused
    mlxr_reconnect_init(&r);
    CHECK(mlxr_reconnect_drop(&r, -100, 0) == 1);
    CHECK(mlxr_reconnect_switch(&r, 10) == 0 && r.dueMs == 2000);
    CHECK(mlxr_reconnect_due(&r, 2000) == 1 && r.state == MLXR_RC_TRYING);
    CHECK(mlxr_reconnect_switch(&r, 2001) == 0);

    // The code is no drop: a cancelled switch is forgotten like any series
    mlxr_reconnect_init(&r);
    CHECK(mlxr_reconnect_switch(&r, 0) == 1);
    mlxr_reconnect_cancel(&r);
    CHECK(!mlxr_reconnect_active(&r) && !mlxr_reconnect_retryable(MLXR_RC_CODE_SWITCH));
}

// Native (1.6.0): the longer series ([stream] reconnect_longer)
typedef struct {
    int64_t now, takes;             // the clock, and how long a try runs on it
    int tries, notices, lastMax, resumed, gaveUp, offers;
    int64_t at[16];
    int offerFrom;                  // the offer comes up from this ask on (1-based), 0 never
    int worksAt, stopsAt;           // the try that gets the stream back, the one the user leaves in; 0 none
    int silent;                     // the tries up to this one get no answer from the PC
} Long;
static void lgScheduled(void* u, int attempt, int max, int code) {
    Long* f = u;
    (void)code;
    f->notices++;
    f->lastMax = max;
    CHECK(attempt == f->tries + 1);
}
static MlxrReconnectOutcome lgAttempt(void* u, int attempt) {
    Long* f = u;
    if (f->tries < 16) f->at[f->tries] = f->now;
    f->tries++;
    f->now += f->takes;
    return attempt == f->worksAt ? MLXR_RC_OK : attempt == f->stopsAt ? MLXR_RC_STOPPED
         : attempt <= f->silent ? MLXR_RC_NO_ANSWER : MLXR_RC_FAILED;
}
static void lgResumed(void* u, int attempt) { (void)attempt; ((Long*)u)->resumed++; }
static void lgGaveUp(void* u, int code, MlxrReconnectOutcome last) { (void)code; (void)last; ((Long*)u)->gaveUp++; }
static int64_t lgNow(void* u) { return ((Long*)u)->now; }
static int lgOffer(void* u, int code) {
    Long* f = u;
    CHECK(code == -100);
    return ++f->offers == f->offerFrom;
}
static MlxrReconnectOps lgOps(Long* f) {
    MlxrReconnectOps ops = { f, lgScheduled, lgAttempt, lgResumed, lgGaveUp, lgNow, lgOffer };
    return ops;
}
// Until the series is over or the offer is up
static MlxrReconnectEvent lgPoll(MlxrReconnect* r, Long* f) {
    MlxrReconnectOps ops = lgOps(f);
    MlxrReconnectEvent ev = MLXR_RC_EV_NONE;
    while (mlxr_reconnect_active(r) && r->state != MLXR_RC_PAUSED && f->now < 600000) {
        f->now += 100;
        ev = mlxr_reconnect_poll(r, &ops, f->now);
    }
    return ev;
}
static MlxrReconnectEvent lgRun(MlxrReconnect* r, Long* f, int longer) {
    MlxrReconnectOps ops = lgOps(f);
    mlxr_reconnect_init(r);
    mlxr_reconnect_set_longer(r, longer);
    MlxrReconnectEvent ev = mlxr_reconnect_on_drop(r, &ops, -100, f->now);
    return mlxr_reconnect_active(r) ? lgPoll(r, f) : ev;
}

static void testLonger(void) {
    MlxrReconnect r;
    // Tries that fail at once: Moonlight XR's gaps, about a minute, eight tries counted on the notice
    Long f = { 0 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_GAVE_UP);
    CHECK(f.tries == MLXR_RECONNECT_LONG_TRIES && f.notices == 8 && f.lastMax == 8 && f.gaveUp == 1);
    static const int64_t kAt[8] = { 1000, 3000, 7000, 15000, 27000, 39000, 51000, 63000 };
    for (int i = 0; i < 8; i++) CHECK(f.at[i] == kAt[i]);

    // Tries that take 4 s each on a PC that is gone: the gaps count from a try's start, so it stays about a minute, with
    // a second's rest after each
    f = (Long){ .takes = 4000 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_GAVE_UP && f.tries == 8);
    for (int i = 1; i < 8; i++) CHECK(f.at[i] >= f.at[i - 1] + 4000 + MLXR_RECONNECT_LONG_REST_MS);
    CHECK(f.at[1] == 6000 && f.now <= 75000);

    // Off: the two tries, as they were, and never the offer in between
    f = (Long){ 0 };
    CHECK(lgRun(&r, &f, 0) == MLXR_RC_EV_GAVE_UP);
    CHECK(f.tries == 2 && f.lastMax == 2 && f.at[0] == 2000 && f.at[1] == 7000 && f.offers == 0);

    // The PC is back after half a minute
    f = (Long){ .worksAt = 6 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_RESUMED && f.tries == 6 && f.resumed == 1 && f.gaveUp == 0);

    // A series under way keeps its length when the setting changes; the next one has the new
    mlxr_reconnect_init(&r);
    CHECK(mlxr_reconnect_drop(&r, -100, 0) == 1);
    mlxr_reconnect_set_longer(&r, 1);
    CHECK(mlxr_reconnect_tries(&r) == 2);
    mlxr_reconnect_cancel(&r);
    mlxr_reconnect_set_longer(&r, 1);
    CHECK(mlxr_reconnect_tries(&r) == 8 && mlxr_reconnect_drop(&r, -100, 0) == 1 && r.dueMs == 1000);
}

static void testLongerFatalAndStop(void) {
    // A refusal or an app that is gone ends the longer series at once too
    Fake k;
    memset(&k, 0, sizeof(k));
    k.script[0] = MLXR_RC_FAILED;
    k.script[1] = MLXR_RC_FAILED;
    k.script[2] = MLXR_RC_FATAL;
    k.scripted = 3;
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    mlxr_reconnect_set_longer(&r, 1);
    MlxrReconnectOps ops = opsFor(&k, 1);
    mlxr_reconnect_on_drop(&r, &ops, -1, 0);
    CHECK(runOut(&r, &ops, &k, 60000) == MLXR_RC_EV_GAVE_UP && k.tries == 3 && k.gaveUpLast == MLXR_RC_FATAL);

    // The user leaves while a try runs: nothing more is tried or said, and it is not a series that gave up (the stop
    // waiting in the launcher says how the stream ended)
    for (int longer = 0; longer < 2; longer++) {
        Long f = { .stopsAt = 1, .takes = 3000 };
        CHECK(lgRun(&r, &f, longer) == MLXR_RC_EV_NONE);
        CHECK(f.tries == 1 && f.notices == 1 && f.gaveUp == 0 && !mlxr_reconnect_active(&r));
        CHECK(mlxr_reconnect_drop(&r, -100, 900000) == 1 && r.attempt == 1);
        mlxr_reconnect_cancel(&r);
    }
}

static void testLongerOffer(void) {
    MlxrReconnect r;
    // Two tries the PC answered, and no sooner after the drop than the two tries alone would make it: at 7 s
    Long f = { .offerFrom = 1 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_OFFERED);
    CHECK(f.tries == 3 && f.now == 7000 && f.notices == 3 && f.offers == 1 && f.gaveUp == 0);
    // The series waits behind it, whatever the time
    MlxrReconnectOps ops = lgOps(&f);
    CHECK(mlxr_reconnect_active(&r) && mlxr_reconnect_poll(&r, &ops, f.now + 60000) == MLXR_RC_EV_NONE && f.tries == 3);
    CHECK(mlxr_reconnect_switch(&r, f.now) == 0);
    // Nobody answers it: the tries it has left are all made, the first after a rest, and counted on
    f.now += 20000;
    CHECK(mlxr_reconnect_go_on(&r, &ops, f.now) == MLXR_RC_EV_SCHEDULED && f.notices == 4);
    CHECK(r.attempt == 4 && r.dueMs == f.now + MLXR_RECONNECT_LONG_REST_MS);
    CHECK(mlxr_reconnect_go_on(&r, &ops, f.now) == MLXR_RC_EV_NONE);   // once
    CHECK(lgPoll(&r, &f) == MLXR_RC_EV_GAVE_UP);
    CHECK(f.tries == MLXR_RECONNECT_LONG_TRIES && f.gaveUp == 1 && f.at[3] == 28000 && f.at[4] == 40000);

    // Its own try fails at once: the next one keeps its time, and can work
    f = (Long){ .offerFrom = 1, .worksAt = 4 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_OFFERED);
    f.now += 2000;
    CHECK(mlxr_reconnect_go_on(&r, &ops, f.now) == MLXR_RC_EV_SCHEDULED && r.dueMs == 15000);
    CHECK(lgPoll(&r, &f) == MLXR_RC_EV_RESUMED && f.tries == 4);

    // Close, or the user leaving, ends it there; the two tries, and an offer after the last one, have nothing to go on with
    f = (Long){ .offerFrom = 1 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_OFFERED);
    mlxr_reconnect_cancel(&r);
    CHECK(mlxr_reconnect_go_on(&r, &ops, f.now) == MLXR_RC_EV_NONE && f.tries == 3);
    for (int longer = 0; longer < 2; longer++) {
        f = (Long){ 0 };
        CHECK(lgRun(&r, &f, longer) == MLXR_RC_EV_GAVE_UP);
        CHECK(mlxr_reconnect_go_on(&r, &ops, f.now) == MLXR_RC_EV_NONE && !mlxr_reconnect_active(&r));
    }

    // A PC that is back at the fourth try and fails that one has only answered once: the offer is after the fifth
    f = (Long){ .offerFrom = 1, .silent = 3 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_OFFERED && f.tries == 5 && f.offers == 1);
    // It could not be made then: the tries go on, and it is asked for after each
    f = (Long){ .offerFrom = 3 };
    CHECK(lgRun(&r, &f, 1) == MLXR_RC_EV_OFFERED && f.tries == 5 && f.offers == 3);

    // A link that comes back and drops again within the stable time: the offer comes at the third drop, not the ninth
    f = (Long){ .offerFrom = 1 };
    ops.scheduled = NULL;
    mlxr_reconnect_init(&r);
    mlxr_reconnect_set_longer(&r, 1);
    for (int i = 0; i < 2; i++) {
        CHECK(mlxr_reconnect_on_drop(&r, &ops, -100, f.now) == MLXR_RC_EV_SCHEDULED);
        f.now = r.dueMs;
        f.worksAt = i + 1;
        CHECK(mlxr_reconnect_poll(&r, &ops, f.now) == MLXR_RC_EV_RESUMED);
        f.now += 5000;
    }
    CHECK(mlxr_reconnect_on_drop(&r, &ops, -100, f.now) == MLXR_RC_EV_OFFERED && r.attempt == 3);
}

// Native (1.6.0): the notice in the flat window, whose toast lasts 4 s, frame by frame while a try takes 7.5 s
static void testSayAgain(void) {
    MlxrReconnectSay s = { 0 };
    int64_t said = 0, longest = 0;
    int again = 0;
    for (int64_t t = 0; t < 60000; t += 16) {
        int what = 1 + (int)(t / 8500);
        int fresh = what != s.what;   // the worker says a new one itself
        if (mlxr_reconnect_say_again(&s, what, 1, t)) again++;
        else if (!fresh) continue;
        if (t - said > longest) longest = t - said;
        said = t;
    }
    CHECK(longest < 4000 && again >= 14 && again < 30);

    // Nothing in VR; the window that takes over in the middle says it at once
    s = (MlxrReconnectSay){ 0 };
    for (int64_t t = 0; t < 6000; t += 16) CHECK(!mlxr_reconnect_say_again(&s, 3, 0, t));
    CHECK(mlxr_reconnect_say_again(&s, 3, 1, 6000));
    // Nothing once the series is over or the user has left
    for (int64_t t = 6016; t < 20000; t += 16) CHECK(!mlxr_reconnect_say_again(&s, 0, 1, t));
}

// Native (1.6.0): the PC's wake packet ([stream] reconnect_wake): once an outage, from the first failed try on
static void testWake(void) {
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    mlxr_reconnect_set_longer(&r, 1);
    int sent = 0;
    CHECK(mlxr_reconnect_drop(&r, -100, 0) == 1);
    CHECK(!mlxr_reconnect_take_wake(&r));                    // nothing has failed yet
    while (mlxr_reconnect_due(&r, r.dueMs)) {
        int more = mlxr_reconnect_result(&r, MLXR_RC_FAILED, r.dueMs + 100);
        if (more && mlxr_reconnect_take_wake(&r)) {
            CHECK(r.attempt == 2);
            sent++;
        }
        CHECK(!mlxr_reconnect_take_wake(&r));
        if (!more) break;
    }
    CHECK(sent == 1 && !mlxr_reconnect_active(&r));

    // The stream comes back and drops again soon: the same outage. After the stable time: another one
    for (int apart = 0; apart < 2; apart++) {
        mlxr_reconnect_init(&r);
        mlxr_reconnect_set_longer(&r, 1);
        mlxr_reconnect_drop(&r, -100, 0);
        mlxr_reconnect_due(&r, 1000);
        mlxr_reconnect_result(&r, MLXR_RC_FAILED, 1100);
        CHECK(mlxr_reconnect_take_wake(&r));
        mlxr_reconnect_due(&r, r.dueMs);
        mlxr_reconnect_result(&r, MLXR_RC_OK, 4000);
        CHECK(!mlxr_reconnect_take_wake(&r));
        int64_t t = 4000 + (apart ? MLXR_RECONNECT_STABLE_MS : 1000);
        CHECK(mlxr_reconnect_drop(&r, -100, t) == 1);
        CHECK(!mlxr_reconnect_take_wake(&r));
        mlxr_reconnect_due(&r, r.dueMs);
        mlxr_reconnect_result(&r, MLXR_RC_FAILED, r.dueMs + 100);
        CHECK(mlxr_reconnect_take_wake(&r) == apart);
    }

    // Never with the two tries, nor after a try that ended the series
    mlxr_reconnect_init(&r);
    mlxr_reconnect_drop(&r, -100, 0);
    mlxr_reconnect_due(&r, r.dueMs);
    CHECK(mlxr_reconnect_result(&r, MLXR_RC_FAILED, 3000) == 1 && !mlxr_reconnect_take_wake(&r));
    mlxr_reconnect_init(&r);
    mlxr_reconnect_set_longer(&r, 1);
    mlxr_reconnect_drop(&r, -100, 0);
    mlxr_reconnect_due(&r, r.dueMs);
    CHECK(mlxr_reconnect_result(&r, MLXR_RC_FATAL, 3000) == 0 && !mlxr_reconnect_take_wake(&r));
}

int main(void) {
    testCodes();
    testNoRetryForOtherCodes();
    testBackoffAndSuccess();
    testBackoffSecondTry();
    testGiveUpAfterTwo();
    testFatalStopsAtOnce();
    testCancel();
    testFlappingLinkDoesNotLoopForever();
    testStableThenDrop();
    testSwitch();
    testLonger();
    testLongerFatalAndStop();
    testLongerOffer();
    testSayAgain();
    testWake();
    return checksDone("stream reconnect");
}
