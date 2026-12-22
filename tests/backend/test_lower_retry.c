/* Lane streaming-160: the reconnect series fails on a host that still runs the app, then one try at the lower
 * bitrate resumes it, as app/main.c drives it (offerLowerRate, lowerOfferTick): the real HTTP client against the
 * fake host, the stream itself standing in as a connect that fails above a rate. GPLv3. */
#include "backend.h"
#include "check.h"
#include "fake_host.h"

#include "../../stream/lower_rate.h"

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

int main(void)
{
    mlxr_error e;
    mlxr_identity id;
    CHECK_OK(mlxr_identity_generate(&id, &e));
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

    /* the app gone from the PC, then the PC gone: no offer */
    CHECK_OK(mlxr_server_quit_app(se.s, &e));
    CHECK_OK(mlxr_server_get_info(se.s, false, &se.c, NULL, &e));
    CHECK(!mlxr_lower_pc_ready(1, se.c.current_game, APP));
    CHECK_EQ_INT(start(&se), -1);
    fake_host_stop(h);
    int answered = mlxr_server_get_info(se.s, false, &se.c, NULL, &e) == MLXR_OK;
    CHECK(!mlxr_lower_pc_ready(answered, APP, APP));
    mlxr_server_free(se.s);
    TEST_DONE();
}
