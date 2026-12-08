/* Tests for backend/hotspot (lane flatfix2): Wireless Adapter hotspot paused over Wi-Fi via softapmanager's Unix
 * socket. Verifies JSON parsing (clients + stations + ap-only SSID/password, never sta SSID, password never logged or
 * written to marker), decision rules, teardown/reconnect/create wire framing against a local AF_UNIX test server, and
 * RAM wiping. Nothing touches the system's network. GPLv3. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "check.h"
#include "backend.h"
#include "hotspot.h"

static char g_dir[256], g_sock[320], g_marker[320];
static char g_log[16384];

static void logHook(int level, const char *msg, void *ud)
{
    (void)level; (void)ud;
    size_t n = strlen(g_log);
    snprintf(g_log + n, sizeof g_log - n, "%s\n", msg);
}

/* Local AF_UNIX stand-in for /var/run/softapmanager.socket */
static struct {
    int lfd;
    pthread_t th;
    volatile int stop;
    char state_json[4096];
    int fail_teardown;
    int fail_create;
    char cmds[4096];
    pthread_mutex_t mu;
} g_srv;

static void *srv_thread(void *arg)
{
    (void)arg;
    for (;;) {
        int cfd = accept(g_srv.lfd, NULL, NULL);
        if (cfd < 0) break;
        if (g_srv.stop) { close(cfd); break; }
        char req[1024];
        ssize_t n = read(cfd, req, sizeof req - 1);
        if (n > 0) {
            /* Expect trailing NUL as softapcmd sends */
            int has_nul = (req[n - 1] == '\0');
            req[n] = 0;
            pthread_mutex_lock(&g_srv.mu);
            size_t len = strlen(g_srv.cmds);
            snprintf(g_srv.cmds + len, sizeof g_srv.cmds - len, "%s%s\n", req, has_nul ? "" : " [NO-NUL]");
            const char *reply = "0\tUnknown";
            char state_copy[4096];
            if (strcmp(req, "state") == 0) {
                snprintf(state_copy, sizeof state_copy, "%s", g_srv.state_json);
                reply = state_copy;
            }
            else if (strcmp(req, "teardown") == 0) {
                reply = g_srv.fail_teardown ? "0\tFailed" : "1\tTearing down";
            }
            else if (strncmp(req, "create\t", 7) == 0) {
                /* fail_create: how many creates fail before one works (a big number: all of them) */
                reply = g_srv.fail_create > 0 ? "0\tFailed" : "1\tCreating";
                if (g_srv.fail_create > 0) g_srv.fail_create--;
            }
            pthread_mutex_unlock(&g_srv.mu);
            if (reply[0]) {
                ssize_t w = write(cfd, reply, strlen(reply));
                (void)w;
            }
        }
        close(cfd);
    }
    return NULL;
}

static void srv_start(void)
{
    memset(&g_srv, 0, sizeof g_srv);
    pthread_mutex_init(&g_srv.mu, NULL);
    snprintf(g_dir, sizeof g_dir, "%s/mlxr-hs-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    CHECK(mkdtemp(g_dir) != NULL);
    snprintf(g_sock, sizeof g_sock, "%s/softap.sock", g_dir);
    g_srv.lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(g_srv.lfd >= 0);
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof sa.sun_path, "%s", g_sock);
    CHECK(bind(g_srv.lfd, (struct sockaddr *)&sa, sizeof sa) == 0);
    CHECK(listen(g_srv.lfd, 8) == 0);
    CHECK(pthread_create(&g_srv.th, NULL, srv_thread, NULL) == 0);
    setenv("MLXR_SOFTAP_SOCK", g_sock, 1);
    setenv("MLXR_CONFIG_DIR", g_dir, 1);
    setenv("MLXR_HOTSPOT_NO_SETTLE", "1", 1);
    mlxr_hotspot_marker_path(g_marker, sizeof g_marker);
    mlxr_set_log(logHook, NULL);
}

static void srv_stop(void)
{
    g_srv.stop = 1;
    shutdown(g_srv.lfd, SHUT_RDWR);
    close(g_srv.lfd);
    pthread_join(g_srv.th, NULL);
    pthread_mutex_destroy(&g_srv.mu);
    unlink(g_sock);
    unlink(g_marker);
    rmdir(g_dir);
}

static void reset(const char *state)
{
    pthread_mutex_lock(&g_srv.mu);
    g_srv.cmds[0] = 0;
    g_srv.fail_teardown = 0;
    g_srv.fail_create = 0;
    snprintf(g_srv.state_json, sizeof g_srv.state_json, "%s", state);
    pthread_mutex_unlock(&g_srv.mu);
    g_log[0] = 0;
}

static char *readMarker(void)
{
    static char buf[256];
    buf[0] = 0;
    FILE *f = fopen(g_marker, "r");
    if (!f) return buf;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    return buf;
}

/* Matches real Frame softapmanager JSON shape: "sta" SSID first (must never be picked!), then "ap" SSID + password */
static const char *const STATE_FREE =
    "{ \"sta\" : { \"frequency\" : 6135, \"SSID\":\"HomeWifi6G\", \"connected\" : 1, \"isAP\" : 0 },"
    "\"ap\" : { \"frequency\" : 5180, \"channel\" : 36, \"SSID\":\"frame_1A2B\", \"password\":\"s3cret-pw\", \"isAP\" : 1 },"
    "\"status\" : { \"country\" : \"CA\", \"mode\" : \"HBS6\", \"route\" : \"No Route\", \"state\" : 2, \"stations\" : 0 },"
    "\"clients\" : [] }";
static const char *const STATE_ADAPTER =
    "{ \"ap\" : { \"SSID\":\"frame_1A2B\", \"password\":\"s3cret-pw\" },"
    "\"status\" : { \"mode\" : \"HBS6\", \"route\" : \"No Route\", \"stations\" : 1 },"
    "\"clients\":[{\"mac\":\"aa:bb:cc:dd:ee:ff\",\"name\":\"a,b]\"}]}";

static void test_parse(void)
{
    CHECK_EQ_INT(mlxr_hotspot_parse_clients(STATE_FREE), 0);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients(STATE_ADAPTER), 1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\":[\"aa\",\"bb\"]}"), 2);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\" : [ {\"a\":[1,2]}, {\"b\":{}} , 3 ]}"), 3);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\": 2}"), 2);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"x\":{\"clients\":[]}}"), 0);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"password\":\"\\\"clients\\\": [1]\"}"), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"password\":\"clients\"}"), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients(""), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients(NULL), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("Error: could not connect to management socket.\n"), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\": [1, 2"), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\": null}"), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"password\":\"unterminated"), -1);
}

static void test_decide(void)
{
    mlxr_hotspot_facts f = { true, true, true, true, 0 };
    const char *why = NULL;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, &why), MLXR_HOTSPOT_TEARDOWN);
    CHECK(why && why[0]);
    f.clients = 1;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, &why), MLXR_HOTSPOT_HAS_CLIENTS);
    f.clients = -1;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, NULL), MLXR_HOTSPOT_NO_STATE);
    f.clients = 0;
    f.state_read = false;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, NULL), MLXR_HOTSPOT_NO_STATE);
    f.state_read = true;
    f.ap_up = false;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, NULL), MLXR_HOTSPOT_AP_DOWN);
    f.ap_up = true;
    f.via_station = false;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, NULL), MLXR_HOTSPOT_NOT_STATION);
    f.via_station = true;
    f.setting = false;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, NULL), MLXR_HOTSPOT_SETTING_OFF);
}

static void test_flow(void)
{
    srv_start();
    CHECK(strstr(g_marker, g_dir) == g_marker && strstr(g_marker, "/hotspot-off"));
    mlxr_hotspot_guard g = { 0 };

    // Over Wi-Fi, AP up, nobody on it: torn down; marker has NO creds; log has NO password or SSID
    reset(STATE_FREE);
    mlxr_hotspot_facts f = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &f, "wlan0");
    CHECK(g.active && f.state_read && f.clients == 0);
    CHECK_EQ_STR(g_srv.cmds, "state\nteardown\n");
    CHECK(access(g_marker, F_OK) == 0);
    CHECK(strstr(readMarker(), "s3cret") == NULL && strstr(readMarker(), "frame_1A2B") == NULL);
    CHECK(strstr(g_log, "s3cret") == NULL && strstr(g_log, "frame_1A2B") == NULL && strstr(g_log, "HomeWifi6G") == NULL);

    // Stream ends: creates with ap's exact SSID + password + mode + route (never sta SSID, never "- -"), wipes RAM
    g_srv.cmds[0] = 0;
    mlxr_hotspot_end(&g);
    mlxr_hotspot_end(&g);
    CHECK(!g.active && g.ssid[0] == 0 && g.password[0] == 0);
    CHECK_EQ_STR(g_srv.cmds, "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n");
    CHECK(access(g_marker, F_OK) != 0);
    CHECK(strstr(g_log, "s3cret") == NULL && strstr(g_log, "frame_1A2B") == NULL);

    // Adapter connected: left on
    reset(STATE_ADAPTER);
    mlxr_hotspot_facts f2 = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &f2, "wlan0");
    CHECK(!g.active && f2.clients == 1);
    CHECK_EQ_STR(g_srv.cmds, "state\n");
    CHECK(strstr(g_log, "s3cret") == NULL);

    // Stations > 0 even with empty clients array: left on
    reset("{\"ap\":{\"SSID\":\"frame_1A2B\",\"password\":\"s3cret-pw\"},\"status\":{\"stations\":1},\"clients\":[]}");
    mlxr_hotspot_facts fst = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fst, "wlan0");
    CHECK(!g.active && fst.clients == 1);
    CHECK_EQ_STR(g_srv.cmds, "state\n");

    // Empty AP creds in state: refuses teardown so we never pause what we cannot restore
    reset("{\"sta\":{\"SSID\":\"HomeWifi6G\"},\"ap\":{\"SSID\":\"\",\"password\":\"\"},\"clients\":[]}");
    mlxr_hotspot_facts fnc = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fnc, "wlan0");
    CHECK(!g.active);
    CHECK_EQ_STR(g_srv.cmds, "state\n");
    CHECK(strstr(g_log, "no AP credentials to restore") != NULL);

    // A password this can't copy whole (a \u escape, or longer than the buffer): no teardown, never a prefix of it
    reset("{\"ap\":{\"SSID\":\"frame_1A2B\",\"password\":\"s3cret\\u0041pw\"},\"status\":{\"stations\":0},\"clients\":[]}");
    mlxr_hotspot_facts fesc = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fesc, "wlan0");
    CHECK(!g.active && g.password[0] == 0 && access(g_marker, F_OK) != 0);
    CHECK_EQ_STR(g_srv.cmds, "state\n");
    CHECK(strstr(g_log, "no AP credentials to restore") != NULL);
    char longPw[300];
    memset(longPw, 'p', 200);
    longPw[200] = 0;
    char longState[512];
    snprintf(longState, sizeof longState, "{\"ap\":{\"SSID\":\"frame_1A2B\",\"password\":\"%s\"},\"clients\":[]}", longPw);
    reset(longState);
    mlxr_hotspot_facts flong = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &flong, "wlan0");
    CHECK(!g.active);
    CHECK_EQ_STR(g_srv.cmds, "state\n");
    // A bad SSID first is not made good by a later one
    reset("{\"ap\":{\"SSID\":\"frame\\n1A2B\",\"password\":\"s3cret-pw\",\"SSID\":\"frame_1A2B\"},\"clients\":[]}");
    mlxr_hotspot_facts fdup = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fdup, "wlan0");
    CHECK(!g.active);
    CHECK_EQ_STR(g_srv.cmds, "state\n");

    // Non-station or AP down: not even queried
    reset(STATE_FREE);
    mlxr_hotspot_facts f3 = { true, false, true, false, -1 };
    mlxr_hotspot_apply(&g, &f3, "wlanap");
    mlxr_hotspot_facts f4 = { true, true, false, false, -1 };
    mlxr_hotspot_apply(&g, &f4, "wlan0");
    CHECK(!g.active);
    CHECK_EQ_STR(g_srv.cmds, "");

    // Teardown fails: left as is, marker removed, creds wiped
    reset(STATE_FREE);
    g_srv.fail_teardown = 1;
    mlxr_hotspot_facts f6 = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &f6, "wlan0");
    CHECK(!g.active && g.password[0] == 0 && access(g_marker, F_OK) != 0);

    // Reconnect on Wi-Fi keeps it off without flapping; switching to USB restores with HBS + NAT
    reset("{\"ap\":{\"SSID\":\"frame_99\",\"password\":\"pw99\"},\"status\":{\"mode\":\"HBS\",\"route\":\"NAT\",\"stations\":0},\"clients\":[]}");
    mlxr_hotspot_facts fr = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fr, "wlan0");
    CHECK(g.active);
    g_srv.cmds[0] = 0;
    mlxr_hotspot_facts fr2 = { true, true, false, false, -1 };
    mlxr_hotspot_apply(&g, &fr2, "wlan0");
    CHECK(g.active);
    CHECK_EQ_STR(g_srv.cmds, "");
    mlxr_hotspot_facts fr3 = { true, false, false, false, -1 };
    mlxr_hotspot_apply(&g, &fr3, "usb0");
    CHECK(!g.active && g.password[0] == 0);
    CHECK_EQ_STR(g_srv.cmds, "create\tframe_99\tpw99\thbs\tnat\n");

    // Create fails twice, then works: tried again, marker gone, RAM wiped
    reset(STATE_FREE);
    mlxr_hotspot_facts fc = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fc, "wlan0");
    CHECK(g.active && access(g_marker, F_OK) == 0);
    pthread_mutex_lock(&g_srv.mu);
    g_srv.cmds[0] = 0;
    g_srv.fail_create = 2;
    pthread_mutex_unlock(&g_srv.mu);
    mlxr_hotspot_end(&g);
    CHECK(!g.active && g.password[0] == 0);
    CHECK_EQ_STR(g_srv.cmds, "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n"
                             "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n"
                             "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n");
    CHECK(access(g_marker, F_OK) != 0);
    CHECK(strstr(g_log, "created again") != NULL && strstr(g_log, "restore failed") == NULL);

    // Create never works: a bounded number of tries, RAM wiped all the same, marker kept for the next start
    reset(STATE_FREE);
    mlxr_hotspot_facts fcf = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fcf, "wlan0");
    CHECK(g.active);
    pthread_mutex_lock(&g_srv.mu);
    g_srv.cmds[0] = 0;
    g_srv.fail_create = 1000;
    pthread_mutex_unlock(&g_srv.mu);
    mlxr_hotspot_end(&g);
    CHECK(!g.active && g.ssid[0] == 0 && g.password[0] == 0);
    CHECK_EQ_STR(g_srv.cmds, "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n"
                             "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n"
                             "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n"
                             "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n");
    CHECK(access(g_marker, F_OK) == 0);
    CHECK(strstr(g_log, "restore failed") != NULL);
    CHECK(strstr(g_log, "s3cret") == NULL && strstr(g_log, "frame_1A2B") == NULL);
    unlink(g_marker);

    // A crash with the AP torn down: the fatal-signal step creates it with the same request and removes the marker,
    // once; end() afterwards finds the guard's own copy and creates it as usual
    reset(STATE_FREE);
    mlxr_hotspot_facts fk = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fk, "wlan0");
    CHECK(g.active && access(g_marker, F_OK) == 0);
    pthread_mutex_lock(&g_srv.mu);
    g_srv.cmds[0] = 0;
    pthread_mutex_unlock(&g_srv.mu);
    g_log[0] = 0;
    mlxr_hotspot_fatal_restore();
    CHECK_EQ_STR(g_srv.cmds, "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n");
    CHECK(access(g_marker, F_OK) != 0);
    CHECK_EQ_STR(g_log, "");
    mlxr_hotspot_fatal_restore();
    CHECK_EQ_STR(g_srv.cmds, "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n");
    mlxr_hotspot_end(&g);
    CHECK(!g.active);

    // After a normal end the fatal step has nothing to send
    reset(STATE_FREE);
    mlxr_hotspot_facts fk2 = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fk2, "wlan0");
    mlxr_hotspot_end(&g);
    pthread_mutex_lock(&g_srv.mu);
    g_srv.cmds[0] = 0;
    pthread_mutex_unlock(&g_srv.mu);
    mlxr_hotspot_fatal_restore();
    CHECK_EQ_STR(g_srv.cmds, "");

    // The crash-time create refused: the marker stays for the next start
    reset(STATE_FREE);
    mlxr_hotspot_facts fk3 = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fk3, "wlan0");
    pthread_mutex_lock(&g_srv.mu);
    g_srv.cmds[0] = 0;
    g_srv.fail_create = 1;
    pthread_mutex_unlock(&g_srv.mu);
    mlxr_hotspot_fatal_restore();
    CHECK_EQ_STR(g_srv.cmds, "create\tframe_1A2B\ts3cret-pw\thbs6\tnoroute\n");
    CHECK(access(g_marker, F_OK) == 0);
    mlxr_hotspot_end(&g);
    CHECK(access(g_marker, F_OK) != 0);

    // Setting off: nothing queried
    reset(STATE_FREE);
    mlxr_hotspot_begin(&g, "192.168.1.10", false);
    CHECK(!g.active);
    CHECK_EQ_STR(g_srv.cmds, "");

    // Crash marker: logged & removed without touching softapmanager
    reset(STATE_FREE);
    FILE *mf = fopen(g_marker, "w");
    CHECK(mf != NULL);
    fputs("paused\n", mf);
    fclose(mf);
    mlxr_hotspot_recover();
    CHECK(access(g_marker, F_OK) != 0);
    CHECK_EQ_STR(g_srv.cmds, "");
    CHECK(strstr(g_log, "ended abruptly") != NULL && strstr(g_log, "until the Frame restarts") != NULL);

    srv_stop();
}

int main(void)
{
    test_parse();
    test_decide();
    test_flow();
    TEST_DONE();
}
