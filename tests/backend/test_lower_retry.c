/* Lane streaming-160: the reconnect series fails on a host that still runs the app, then one try at the lower
 * bitrate resumes it, as app/main.c drives it (offerLowerRate, lowerOfferTick): the real HTTP client against the
 * fake host, the stream itself standing in as a connect that fails above a rate. And the user leaving during a try on a
 * PC that does not answer (app/main.c's leftWhileDown). GPLv3. */
#include "backend.h"
#include "check.h"
#include "fake_host.h"

#include "netpath.h"

#include "../../stream/lower_rate.h"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <time.h>

#define APP 881448767

typedef struct {
    mlxr_server *s;
    mlxr_computer c;
    mlxr_launch_params p;
    int kbps, lowered;      /* what a start would use, and what the session is held to */
    int linkKbps;           /* the most the link carries */
    int goneCode, startedKbps;
    MlxrReconnectOutcome goneLast;
    int64_t now;
    int tries, answered;
    MlxrLowerOffer offer;
    int asked;              /* the offer was up: once a stream */
} Session;

/* A try as launchStream makes it: only the app the host still runs is resumed, then the stream connects */
static int start(Session *se)
{
    mlxr_error e;
    char *url = NULL;
    if (mlxr_server_get_info(se->s, false, &se->c, NULL, &e) != MLXR_OK || se->c.current_game != APP) return -1;
    if (mlxr_server_launch_or_resume(se->s, &se->c, APP, &se->p, &url, &e) != MLXR_OK) return -1;
    free(url);
    se->startedKbps = mlxr_lower_apply(se->kbps, se->lowered);
    return se->startedKbps <= se->linkKbps ? 0 : -1;
}

static MlxrReconnectOutcome attempt(void *u, int n)
{
    (void)n;
    return start(u) == 0 ? MLXR_RC_OK : MLXR_RC_FAILED;
}
static void gaveUp(void *u, int code, MlxrReconnectOutcome last)
{
    Session *se = u;
    se->goneCode = code;
    se->goneLast = last;
}
static int64_t now(void *u) { return ((Session *)u)->now; }

/* [stream] reconnect_longer: app/main.c's rcAttempt, with whether the PC answered, and rcOffer */
static MlxrReconnectOutcome attemptLonger(void *u, int n)
{
    Session *se = u;
    mlxr_error e;
    (void)n;
    se->tries++;
    se->answered = mlxr_server_get_info(se->s, false, &se->c, NULL, &e) == MLXR_OK;
    return start(se) == 0 ? MLXR_RC_OK : se->answered ? MLXR_RC_FAILED : MLXR_RC_NO_ANSWER;
}
static int offerLonger(void *u, int code)
{
    Session *se = u;
    if (!se->answered) return 0;
    MlxrLowerCase lc = {.enabled = 1, .lowered = se->lowered > 0 || se->asked, .kbps = se->kbps, .termCode = code,
                        .last = MLXR_RC_FAILED};
    int kbps = mlxr_lower_may_offer(&lc);
    if (!kbps || !mlxr_lower_pc_ready(1, se->c.current_game, APP)) return 0;
    mlxr_lower_open(&se->offer, kbps, se->now);
    se->asked = 1;
    return 1;
}
/* The worker's turns after a drop, until the series is over. The user's press on the offer, if one comes: WAIT leaves it
 * to run out (lowerOfferTick) */
static MlxrReconnectEvent runLonger(Session *se, MlxrLowerChoice press)
{
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    mlxr_reconnect_set_longer(&r, 1);
    MlxrReconnectOps ops = { se, NULL, attemptLonger, NULL, gaveUp, now, offerLonger };
    se->tries = se->asked = 0;
    MlxrReconnectEvent ev = mlxr_reconnect_on_drop(&r, &ops, -1, se->now);
    for (int64_t end = se->now + 180000; mlxr_reconnect_active(&r) && se->now < end;) {
        se->now += 100;
        if (!se->offer.kbps) {
            ev = mlxr_reconnect_poll(&r, &ops, se->now);
            continue;
        }
        int kbps = se->offer.kbps;
        MlxrLowerChoice c = mlxr_lower_step(&se->offer, press, se->now);
        if (c == MLXR_LOWER_CLOSE) return MLXR_RC_EV_OFFERED;
        if (c == MLXR_LOWER_TRY) {
            se->lowered = kbps;
            if (start(se) == 0) return MLXR_RC_EV_RESUMED;
        }
        if (c != MLXR_LOWER_WAIT) ev = mlxr_reconnect_go_on(&r, &ops, se->now);
    }
    return ev;
}

static int64_t clockMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static int64_t g_leaveAt;   /* when the user leaves, -1 stays */
static bool left(void) { return g_leaveAt >= 0 && clockMs() >= g_leaveAt; }

static void testLeaving(const mlxr_identity *id)
{
    /* it takes connections and never says a word */
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t al = sizeof a;
    CHECK(bind(fd, (struct sockaddr *)&a, sizeof a) == 0 && listen(fd, 16) == 0);
    CHECK(getsockname(fd, (struct sockaddr *)&a, &al) == 0);
    uint16_t port = ntohs(a.sin_port);

    mlxr_error e = {0};
    mlxr_computer c;
    mlxr_server *s = mlxr_server_new(id, "127.0.0.1", port);
    mlxr_server_set_stop(s, left);
    g_leaveAt = -1;
    CHECK_EQ_INT(mlxr_server_get_info(s, true, &c, NULL, &e), MLXR_E_TIMEOUT);    /* nobody leaves: its 2 s */
    g_leaveAt = clockMs() + 100;
    CHECK_EQ_INT(mlxr_server_get_info(s, false, &c, NULL, &e), MLXR_E_NET);       /* broken off, not its 5 s */
    CHECK_EQ_INT(mlxr_server_get_info(s, false, &c, NULL, &e), MLXR_E_NET);       /* the next is not made */
    mlxr_server_free(s);

    /* the probe: nothing is waited for, and a path picked by hand is not asked again and again */
    static mlxr_net_plan p;
    mlxr_net_plan_init(&p, MLXR_NET_AUTO, "test", port, "", "");
    mlxr_net_plan_add(&p, "127.0.0.1", 0);
    p.stop = left;
    mlxr_net_probe(&p, NULL, 5, false);
    CHECK(p.c[0].probed && p.c[0].sent == 0);
    static mlxr_netifs t;
    mlxr_net_plan_init(&p, MLXR_NET_HOME, "test", 1, "", "");   /* port 1: refused */
    mlxr_net_plan_add(&p, "127.0.0.1", 0);
    p.retry_ms = 60000;
    p.stop = left;
    int64_t from = clockMs();
    CHECK_EQ_INT(mlxr_net_select(&p, &t), -1);
    CHECK(clockMs() - from < 20000);
    close(fd);
}

int main(void)
{
    mlxr_error e;
    mlxr_identity id;
    CHECK_OK(mlxr_identity_generate(&id, &e));
    testLeaving(&id);
    fake_opts o = {.pin = "4821", .gen = 7};
    fake_host *h = fake_host_start(&o);
    CHECK(h != NULL);
    Session se = {.kbps = 80000, .linkKbps = 50000};
    se.s = mlxr_server_new(&id, "127.0.0.1", fake_host_http_port(h));
    CHECK_OK(mlxr_server_get_info(se.s, false, &se.c, NULL, &e));
    char *cert = NULL;
    CHECK_OK(mlxr_pair(se.s, se.c.app_version, "4821", 10000, &cert, &e));
    free(cert);
    CHECK_OK(mlxr_server_get_info(se.s, false, &se.c, NULL, &e));
    CHECK_OK(mlxr_launch_params_init(&se.p));
    se.p.width = 2560; se.p.height = 1440; se.p.fps = 90;
    char *url = NULL;
    CHECK_OK(mlxr_server_launch_or_resume(se.s, &se.c, APP, &se.p, &url, &e));
    free(url);

    /* the drop, and both tries fail at the normal rate */
    MlxrReconnect r;
    mlxr_reconnect_init(&r);
    MlxrReconnectOps ops = { &se, NULL, attempt, NULL, gaveUp, now };
    MlxrReconnectEvent ev = mlxr_reconnect_on_drop(&r, &ops, -1, se.now);
    while (mlxr_reconnect_active(&r) && se.now < 60000) {
        se.now += 100;
        ev = mlxr_reconnect_poll(&r, &ops, se.now);
    }
    CHECK_EQ_INT(ev, MLXR_RC_EV_GAVE_UP);
    CHECK_EQ_INT(fake_host_count(h, "resume"), 2);

    MlxrLowerCase lc = {.enabled = 1, .kbps = se.kbps, .termCode = se.goneCode, .last = se.goneLast};
    int kbps = mlxr_lower_may_offer(&lc);
    CHECK_EQ_INT(kbps, 40000);
    CHECK_OK(mlxr_server_get_info(se.s, false, &se.c, NULL, &e));
    CHECK(mlxr_lower_pc_ready(1, se.c.current_game, APP));
    MlxrLowerOffer offer = {0};
    mlxr_lower_open(&offer, kbps, se.now);
    CHECK_EQ_INT(mlxr_lower_step(&offer, MLXR_LOWER_TRY, se.now + 3000), MLXR_LOWER_TRY);
    se.lowered = kbps;
    CHECK_EQ_INT(start(&se), 0);
    CHECK_EQ_INT(se.startedKbps, 40000);
    CHECK_EQ_INT(se.kbps, 80000);                     /* nothing saved: the normal rate is as it was */
    CHECK_EQ_INT(fake_host_count(h, "resume"), 3);
    CHECK_EQ_INT(fake_host_count(h, "launch"), 1);    /* the app was never started again */

    /* the longer reconnect on the same link: the offer still comes, about when the two tries make it, and its try gets the
       stream back; a stream lowered already gets no second offer, so its tries all run */
    se.lowered = 0;
    CHECK_EQ_INT(runLonger(&se, MLXR_LOWER_TRY), MLXR_RC_EV_RESUMED);
    CHECK_EQ_INT(se.tries, 3);
    CHECK_EQ_INT(se.startedKbps, 40000);
    se.linkKbps = 30000;
    CHECK_EQ_INT(runLonger(&se, MLXR_LOWER_TRY), MLXR_RC_EV_GAVE_UP);
    CHECK_EQ_INT(se.tries, MLXR_RECONNECT_LONG_TRIES);
    CHECK_EQ_INT(se.asked, 0);

    /* nobody answers the offer, or its try fails too: the tries go on to the last, the offer not made again. Close ends
       it there */
    for (int press = 0; press < 3; press++) {
        static const MlxrLowerChoice kPress[] = { MLXR_LOWER_WAIT, MLXR_LOWER_TRY, MLXR_LOWER_CLOSE };
        se.lowered = 0;
        int64_t from = se.now;
        CHECK_EQ_INT(runLonger(&se, kPress[press]), press == 2 ? MLXR_RC_EV_OFFERED : MLXR_RC_EV_GAVE_UP);
        CHECK_EQ_INT(se.tries, press == 2 ? 3 : MLXR_RECONNECT_LONG_TRIES);
        CHECK_EQ_INT(se.lowered, press == 1 ? 40000 : 0);
        CHECK(se.now - from < 90000 && se.offer.kbps == 0);
    }
    CHECK_EQ_INT(fake_host_count(h, "launch"), 1);

    /* the app gone from the PC, then the PC gone: no offer */
    CHECK_OK(mlxr_server_quit_app(se.s, &e));
    CHECK_OK(mlxr_server_get_info(se.s, false, &se.c, NULL, &e));
    CHECK(!mlxr_lower_pc_ready(1, se.c.current_game, APP));
    CHECK_EQ_INT(start(&se), -1);
    fake_host_stop(h);
    int answered = mlxr_server_get_info(se.s, false, &se.c, NULL, &e) == MLXR_OK;
    CHECK(!mlxr_lower_pc_ready(answered, APP, APP));
    se.lowered = 0;
    CHECK_EQ_INT(runLonger(&se, MLXR_LOWER_TRY), MLXR_RC_EV_GAVE_UP);  /* a PC that is gone: all the tries, no offer */
    CHECK_EQ_INT(se.tries, MLXR_RECONNECT_LONG_TRIES);
    mlxr_server_free(se.s);
    TEST_DONE();
}
