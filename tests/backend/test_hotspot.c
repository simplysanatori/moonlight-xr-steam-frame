/* Tests for backend/hotspot (lane flatfix2): the Wi-Fi adapter hotspot off while a stream goes over Wi-Fi. The
 * state's JSON read (its clients only; the password never logged), the decision, and the teardown / create / crash
 * marker against a stand-in softapcmd (a shell script that logs its commands and answers `state` from a file).
 * Nothing touches the system's network. GPLv3. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "backend.h"
#include "hotspot.h"

static char g_dir[256], g_tool[320], g_cmds[320], g_state[320], g_marker[320];
static char g_log[16384];

static void logHook(int level, const char *msg, void *ud)
{
    (void)level; (void)ud;
    size_t n = strlen(g_log);
    snprintf(g_log + n, sizeof g_log - n, "%s\n", msg);
}

static void writeFile(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static char *readFile(const char *path)
{
    static char buf[4096];
    buf[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return buf;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    return buf;
}

static const char *const STATE_FREE =
    "{\"state\": \"enabled\", \"ssid\": \"frame_1A2B\", \"password\": \"s3cret-clients\", \"channel\": 36,\n"
    " \"clients\": []}\n";
static const char *const STATE_ADAPTER =
    "{\"ssid\":\"frame_1A2B\",\"password\":\"s3cret-clients\",\"clients\":[{\"mac\":\"aa:bb:cc:dd:ee:ff\",\"name\":\"a,b]\"}]}";

static void test_parse(void)
{
    CHECK_EQ_INT(mlxr_hotspot_parse_clients(STATE_FREE), 0);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients(STATE_ADAPTER), 1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\":[\"aa\",\"bb\"]}"), 2);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\" : [ {\"a\":[1,2]}, {\"b\":{}} , 3 ]}"), 3);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"clients\": 2}"), 2);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"x\":{\"clients\":[]}}"), 0);   // nested: still found
    // the word inside a string (a password, an SSID) is not the key
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"password\":\"\\\"clients\\\": [1]\"}"), -1);
    CHECK_EQ_INT(mlxr_hotspot_parse_clients("{\"password\":\"clients\"}"), -1);
    // not understood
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
    f.via_station = false;   // the adapter's link, a cable, USB
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, NULL), MLXR_HOTSPOT_NOT_STATION);
    f.via_station = true;
    f.setting = false;
    CHECK_EQ_INT(mlxr_hotspot_decide(&f, NULL), MLXR_HOTSPOT_SETTING_OFF);
}

static void setUp(void)
{
    snprintf(g_dir, sizeof g_dir, "%s/mlxr-hotspot-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    CHECK(mkdtemp(g_dir) != NULL);
    snprintf(g_tool, sizeof g_tool, "%s/softapcmd", g_dir);
    snprintf(g_cmds, sizeof g_cmds, "%s/commands", g_dir);
    snprintf(g_state, sizeof g_state, "%s/state.json", g_dir);
    char script[1200];
    snprintf(script, sizeof script,
             "#!/bin/sh\n"
             "echo \"$1\" >> '%s'\n"
             "[ -e '%s'/fail-\"$1\" ] && exit 1\n"
             "[ \"$1\" = state ] && cat '%s'\n"
             "exit 0\n", g_cmds, g_dir, g_state);
    writeFile(g_tool, script);
    chmod(g_tool, 0755);
    setenv("MLXR_SOFTAPCMD", g_tool, 1);
    setenv("MLXR_CONFIG_DIR", g_dir, 1);
    mlxr_hotspot_marker_path(g_marker, sizeof g_marker);
    mlxr_set_log(logHook, NULL);
}

static void reset(const char *state)
{
    unlink(g_cmds);
    writeFile(g_state, state);
    g_log[0] = 0;
}

static void test_flow(void)
{
    setUp();
    CHECK(strstr(g_marker, g_dir) == g_marker && strstr(g_marker, "/hotspot-off"));
    mlxr_hotspot_guard g;
    // over Wi-Fi, the AP up, nobody on it: torn down, the marker there; the password never in the log
    reset(STATE_FREE);
    mlxr_hotspot_facts f = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &f, "wlan0");
    CHECK(g.active && f.state_read && f.clients == 0);
    CHECK_EQ_STR(readFile(g_cmds), "state\nteardown\n");
    CHECK(access(g_marker, F_OK) == 0);
    CHECK(strstr(g_log, "hotspot: the stream goes over wlan0 (a Wi-Fi network); wlanap up; clients 0") != NULL);
    CHECK(strstr(g_log, "hotspot: turned off for the stream") != NULL);
    CHECK(strstr(g_log, "s3cret") == NULL);
    // the stream ends: created again, the marker gone; twice is once
    unlink(g_cmds);
    mlxr_hotspot_end(&g);
    mlxr_hotspot_end(&g);
    CHECK(!g.active);
    CHECK_EQ_STR(readFile(g_cmds), "create\n");
    CHECK(access(g_marker, F_OK) != 0);

    // the adapter on it: asked, left on
    reset(STATE_ADAPTER);
    mlxr_hotspot_facts f2 = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &f2, "wlan0");
    CHECK(!g.active && f2.clients == 1);
    CHECK_EQ_STR(readFile(g_cmds), "state\n");
    CHECK(strstr(g_log, "left as is (something is connected to it") != NULL);
    CHECK(strstr(g_log, "s3cret") == NULL);
    mlxr_hotspot_end(&g);
    CHECK_EQ_STR(readFile(g_cmds), "state\n");   // nothing to create

    // the stream over the adapter's link (not a station), or the AP down: not even asked
    reset(STATE_FREE);
    mlxr_hotspot_facts f3 = { true, false, true, false, -1 };
    mlxr_hotspot_apply(&g, &f3, "wlanap");
    mlxr_hotspot_facts f4 = { true, true, false, false, -1 };
    mlxr_hotspot_apply(&g, &f4, "wlan0");
    CHECK(!g.active);
    CHECK_EQ_STR(readFile(g_cmds), "");

    // softapcmd's answer not understood (the manager not running): left as is
    reset("Error: could not connect to management socket.\n");
    mlxr_hotspot_facts f5 = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &f5, "wlan0");
    CHECK(!g.active);
    CHECK(strstr(g_log, "clients not understood") != NULL && strstr(g_log, "left as is (softapcmd state") != NULL);

    // teardown fails: left as is, no marker
    reset(STATE_FREE);
    char fail[400];
    snprintf(fail, sizeof fail, "%s/fail-teardown", g_dir);
    writeFile(fail, "");
    mlxr_hotspot_facts f6 = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &f6, "wlan0");
    CHECK(!g.active && access(g_marker, F_OK) != 0);
    CHECK(strstr(g_log, "softapcmd teardown failed") != NULL);
    unlink(fail);

    // the setting off: nothing asked (begin's own early way out)
    reset(STATE_FREE);
    mlxr_hotspot_begin(&g, "192.168.0.12", false);
    CHECK(!g.active);
    CHECK_EQ_STR(readFile(g_cmds), "");
    CHECK(strstr(g_log, "hotspot: left as is (the setting is off)") != NULL);

    // reconnect while still on Wi-Fi keeps it off without flapping; switching to non-Wi-Fi restores it
    reset(STATE_FREE);
    mlxr_hotspot_facts fr = { true, true, true, false, -1 };
    mlxr_hotspot_apply(&g, &fr, "wlan0");
    CHECK(g.active);
    unlink(g_cmds);
    mlxr_hotspot_facts fr2 = { true, true, false, false, -1 };
    mlxr_hotspot_apply(&g, &fr2, "wlan0");
    CHECK(g.active);
    CHECK_EQ_STR(readFile(g_cmds), "");
    mlxr_hotspot_facts fr3 = { true, false, false, false, -1 };
    mlxr_hotspot_apply(&g, &fr3, "usb0");
    CHECK(!g.active);
    CHECK_EQ_STR(readFile(g_cmds), "create\n");
    CHECK(access(g_marker, F_OK) != 0);

    // a crash after the teardown: the next start creates it again; a failed create keeps the marker for the next
    reset(STATE_FREE);
    writeFile(g_marker, "x\n");
    snprintf(fail, sizeof fail, "%s/fail-create", g_dir);
    writeFile(fail, "");
    mlxr_hotspot_recover();
    CHECK_EQ_STR(readFile(g_cmds), "create\n");
    CHECK(access(g_marker, F_OK) == 0);
    unlink(fail);
    mlxr_hotspot_recover();
    CHECK(access(g_marker, F_OK) != 0);
    CHECK(strstr(g_log, "created again (left off by the last run)") != NULL);
    // no marker: nothing
    reset(STATE_FREE);
    mlxr_hotspot_recover();
    CHECK_EQ_STR(readFile(g_cmds), "");

    unlink(g_tool);
    unlink(g_cmds);
    unlink(g_state);
    rmdir(g_dir);
}

int main(void)
{
    test_parse();
    test_decide();
    test_flow();
    TEST_DONE();
}
