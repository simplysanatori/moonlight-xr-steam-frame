// report/: the masking's cases a report must never miss (the stream PC's name and address, the home
// folder, MACs, the user), the envelope as Send would POST it (built here, nothing sent), a crash record
// round trip through a real fatal signal, the DSN reading, and the build without a DSN. GPLv3.
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "collect.h"
#include "crash.h"
#include "elfid.h"
#include "mask.h"
#include "report.h"
#include "sentry.h"

static int g_fail;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)
#define HAS(hay, needle) ((hay) && strstr((hay), (needle)) != NULL)

static char g_tmp[512];

static void write_file(const char* dir, const char* name, const char* text) {
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE* f = fopen(p, "w");
    if (!f) { perror(p); exit(2); }
    fputs(text, f);
    fclose(f);
}

static void mkdirp(const char* p) {
    char b[1024];
    snprintf(b, sizeof b, "%s", p);
    for (char* c = b + 1; *c; c++) if (*c == '/') { *c = 0; mkdir(b, 0755); *c = '/'; }
    mkdir(b, 0755);
}

// ---- the masking ---------------------------------------------------------------------------------

static void test_scrubber(void) {
    MlxrMasker* m = mlxr_masker_new("/home/someone");
    mlxr_masker_add_name(m, "  GAMING-RIG  ");   // the stream PC, as the VR client names it
    mlxr_masker_add_name(m, "gaming-rig");        // the same name again: one entry
    mlxr_masker_add_user(m, "someone");
    mlxr_masker_add_ssid(m, "My Home WiFi");
    char* texts[2];
    texts[0] = strdup("host GAMING-RIG answers at 192.168.1.23\n"
                      "paths /home/someone/Games/x and /var/home/user/y\n"
                      "mac 02:6b:00:12:34:56 and 02-6B-00-12-34-56, user someone said hi, someones stay\n"
                      "connected to My Home WiFi via 2001:db8:abcd::17\n"
                      "streaming from gaming-rig.local at https://gaming-rig:47984/x\n"
                      "decode 4.1 ms, 90.00 Hz, version 3.23.0.74, at 0x0000ffff8a1b2c3d\n");
    texts[1] = strdup("Note: my PC Gaming-Rig froze; its address is 192.168.1.23\n");
    CHECK(mlxr_mask_files(m, texts, 2) == 0);
    const char* t = texts[0];
    CHECK(!HAS(t, "GAMING-RIG") && !HAS(t, "gaming-rig"));
    CHECK(!HAS(t, "192.168.1.23") && HAS(t, "<ip1:lan>"));
    CHECK(!HAS(t, "/home/someone") && HAS(t, "~/Games/x") && !HAS(t, "/var/home/user/y"));
    CHECK(!HAS(t, "02:6b") && !HAS(t, "02-6B") && HAS(t, "<mac>"));
    CHECK(HAS(t, "user <user> said") && HAS(t, "someones stay"));
    CHECK(!HAS(t, "My Home WiFi") && HAS(t, "<ssid>"));
    CHECK(!HAS(t, "2001:db8:abcd::17") && HAS(t, "<ipv6-1>"));
    CHECK(HAS(t, "4.1 ms") && HAS(t, "90.00 Hz") && HAS(t, "3.23.0.74") && HAS(t, "0x0000ffff8a1b2c3d"));
    // the same address and name are the same token in another file
    CHECK(!HAS(texts[1], "Gaming-Rig") && HAS(texts[1], "<host1>") && HAS(texts[1], "<ip1:lan>"));
    free(texts[0]);
    free(texts[1]);
    mlxr_masker_free(m);

    // a name learned from one line ("host <name> answers") is masked on every other line too
    m = mlxr_masker_new("");
    char* l[1] = { strdup("host quiet-box answers\napp list of quiet-box: 3 apps\n") };
    CHECK(mlxr_mask_files(m, l, 1) == 0);
    CHECK(!HAS(l[0], "quiet-box") && HAS(l[0], "app list of <host1>"));
    free(l[0]);
    mlxr_masker_free(m);

    // config.ini: settings only
    char* cfg = mlxr_filter_config("[stream]\nhost = 192.168.1.23\nresolution = 2560x1440\nlast_server_name = x\n[vr]\nglow = true\n");
    CHECK(cfg && HAS(cfg, "resolution = 2560x1440") && HAS(cfg, "glow = true") && !HAS(cfg, "192.168") && !HAS(cfg, "server"));
    free(cfg);
}

// ---- reports and the envelope --------------------------------------------------------------------

static void dirs_for(MlxrReportDirs* d, const char* base) {
    memset(d, 0, sizeof *d);
    snprintf(d->home, sizeof d->home, "%s/home", base);
    snprintf(d->log_dir, sizeof d->log_dir, "%s/logs", base);
    snprintf(d->cfg_dir, sizeof d->cfg_dir, "%s/cfg", base);
    snprintf(d->out_dir, sizeof d->out_dir, "%s/reports", base);
    mkdirp(d->home);
    mkdirp(d->log_dir);
    mkdirp(d->cfg_dir);
    mkdirp(d->out_dir);
}

// The envelope's items: each header's length is what follows it
static int envelope_ok(const char* env, size_t len, int* items) {
    const char* p = memchr(env, '\n', len);
    if (!p || strncmp(env, "{\"event_id\":\"", 13) != 0) return 0;
    p++;
    *items = 0;
    while (p < env + len && *p != '\n') {
        const char* nl = memchr(p, '\n', (size_t)(env + len - p));
        if (!nl) return 0;
        const char* l = strstr(p, "\"length\":");
        if (!l || l > nl) return 0;
        size_t n = strtoul(l + 9, NULL, 10);
        p = nl + 1 + n;
        if (p > env + len || *p != '\n') return 0;
        p++;
        (*items)++;
    }
    return p == env + len || (p == env + len - 1 && *p == '\n');
}

static void test_reports(void) {
    char base[700];
    snprintf(base, sizeof base, "%s/rep", g_tmp);
    MlxrReportDirs d;
    dirs_for(&d, base);
    char hosts[1024];
    snprintf(hosts, sizeof hosts, "[ABC]\nname = saved-pc-name\naddress = 10.0.0.9\n");
    write_file(d.cfg_dir, "hosts.ini", hosts);
    char log[2048];
    snprintf(log, sizeof log,
             "12:00:00.000 I vulkan: Turnip Adreno (TM) 750, device api 1.3, runtime accepts 1.0..1.3, 0 extra device extensions\n"
             "12:00:00.001 I host stream-pc-name answers at 10.0.0.9\n"
             "12:00:00.002 I config %s/.config/moonlight-xr/config.ini\n"
             "12:00:00.003 I xr: 90.0 fps (display 90 Hz)\n", d.home);
    write_file(d.log_dir, "moonlight.log", log);
    write_file(d.log_dir, "vrtiming.log", "t 11.1 ms\n");

    // Report a Problem: the note is needed
    MlxrReport r;
    char err[300];
    MlxrReportRequest none = { MLXR_REPORT_PROBLEM, "", "vr", NULL, NULL, NULL };
    CHECK(mlxr_report_build(&none, &d, &r, err, sizeof err) != 0);
    MlxrReportRequest rq = { MLXR_REPORT_PROBLEM, "It froze on stream-pc-name (10.0.0.9) again", "vr",
                             "Resolution: 2560x1440\nCodec: HEVC\n", "stream-pc-name", NULL };
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(HAS(r.report_txt, "Report: Report a Problem") && HAS(r.report_txt, "Resolution: 2560x1440") &&
          HAS(r.report_txt, "GPU: Turnip Adreno (TM) 750") && HAS(r.report_txt, "Display: 90 Hz"));
    size_t len = 0;
    MlxrAttachment a[3] = { { "report.txt", "text/plain", r.report_txt, strlen(r.report_txt) },
                            { r.log_name, "text/plain", r.log_txt, r.log_txt ? strlen(r.log_txt) : 0 },
                            { "vrtiming.log", "text/plain", r.vrtiming_txt, r.vrtiming_txt ? strlen(r.vrtiming_txt) : 0 } };
    char* env = mlxr_envelope_build(r.event_id, r.event_json, a, 3, &len);
    int items = 0;
    CHECK(env && envelope_ok(env, len, &items) && items == 4);
    // nothing that names the user, the PC or this machine, nor fields Sentry's SDKs add
    CHECK(env && !HAS(env, "stream-pc-name") && !HAS(env, "saved-pc-name") && !HAS(env, "10.0.0.9") && !HAS(env, d.home));
    CHECK(env && !HAS(env, "\"user\"") && !HAS(env, "server_name") && !HAS(env, "\"modules\"") && !HAS(env, "breadcrumbs") &&
          HAS(env, "\"infer_ip\":\"never\"") && HAS(env, "\"report\":\"problem\""));
    CHECK(HAS(r.event_json, "Report a Problem: It froze on <host"));
    free(env);
    mlxr_report_free(&r);

    // Suggest a Feature: the words, the version and the headset's basics only
    MlxrReportRequest blank = { MLXR_REPORT_FEATURE, "  \n ", "vr", NULL, NULL, NULL };
    CHECK(mlxr_report_build(&blank, &d, &r, err, sizeof err) != 0);
    MlxrReportRequest fq = { MLXR_REPORT_FEATURE, "Please add a curved 32:9 mode", "vr", "Resolution: 2560x1440\n", NULL, NULL };
    CHECK(mlxr_report_build(&fq, &d, &r, err, sizeof err) == 0);
    CHECK(r.log_txt == NULL && r.vrtiming_txt == NULL && !HAS(r.report_txt, "Resolution") && !HAS(r.report_txt, "GPU"));
    CHECK(HAS(r.event_json, "\"level\":\"info\"") && HAS(r.event_json, "\"report\":\"feature\"") && !HAS(r.event_json, "\"gpu\""));
    env = mlxr_envelope_build(r.event_id, r.event_json, NULL, 0, &len);
    CHECK(env && envelope_ok(env, len, &items) && items == 1);
    free(env);
    // no DSN in this build: Send says so and sends nothing
    if (!mlxr_report_can_send()) CHECK(mlxr_report_send(&r, err, sizeof err) != 0 && HAS(err, "no DSN"));
    char path[900];
    CHECK(mlxr_report_save(&r, &d, path, sizeof path, err, sizeof err) == 0 && HAS(path, "/feature-"));
    FILE* sf = fopen(path, "r");
    char saved[2048] = "";
    if (sf) { saved[fread(saved, 1, sizeof saved - 1, sf)] = 0; fclose(sf); }
    CHECK(HAS(saved, "Please add a curved 32:9 mode") && HAS(saved, "Report: Suggest a Feature") && !HAS(saved, "Resolution"));
    mlxr_report_free(&r);
}

// ---- crash record round trip ------------------------------------------------------------------------

static void test_crash_round_trip(void) {
    char base[700], cdir[800], logp[900];
    snprintf(base, sizeof base, "%s/crash", g_tmp);
    MlxrReportDirs d;
    dirs_for(&d, base);
    snprintf(cdir, sizeof cdir, "%s/state", base);
    snprintf(logp, sizeof logp, "%s/moonlight.log", d.log_dir);
    write_file(d.log_dir, "moonlight.log", "12:00:00.000 I the crashed run's line\n");
    setenv("MLXR_CRASH_DIR", cdir, 1);

    // a run that quits cleanly leaves nothing
    pid_t pid = fork();
    if (pid == 0) {
        mlxr_crash_start(cdir, "vr", "9.9.9");
        mlxr_crash_clean_exit();
        _exit(0);
    }
    int st;
    waitpid(pid, &st, 0);
    CHECK(mlxr_crash_take(cdir, "vr", logp) == 0);

    // a fatal signal
    pid = fork();
    if (pid == 0) {
        mlxr_crash_start(cdir, "vr", "9.9.9");
        mlxr_crash_note_settings("Resolution: 1920x1080\nCodec: HEVC");
        mlxr_crash_note_vr(1);
        volatile int* bad = (volatile int*)(uintptr_t)8;
        *bad = 1;
        _exit(0);
    }
    waitpid(pid, &st, 0);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV);   // the handler let the signal end it as before
    char pending[900];
    mlxr_crash_pending_path(cdir, "vr", pending, sizeof pending);
    // the next run takes the record before it opens its own log
    CHECK(mlxr_crash_take(cdir, "vr", logp) == 1);
    int in_vr = 0;
    char key[32], reason[160];
    CHECK(mlxr_report_pending(cdir, "vr", &in_vr, key, sizeof key, reason, sizeof reason) == 1);
    CHECK(in_vr == 1 && !strcmp(key, "crashed") && HAS(reason, "SIGSEGV"));
    MlxrReport r;
    char err[300];
    MlxrReportRequest rq = { MLXR_REPORT_CRASH, "", "vr", NULL, NULL, cdir };
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(HAS(r.report_txt, "Reason: Moonlight XR Crashed (SIGSEGV)") && HAS(r.report_txt, "Resolution: 1920x1080") &&
          HAS(r.report_txt, "SIGSEGV (11)") && HAS(r.report_txt, "#0 "));
    int crash_ok = HAS(r.report_txt, "report_test + 0x") && HAS(r.report_txt, "report_test  build id ") &&
                   HAS(r.event_json, "\"exception\"") && HAS(r.event_json, "\"signalhandler\"") &&
                   HAS(r.event_json, "\"debug_meta\"") && HAS(r.event_json, "\"code_file\":\"report_test\"") &&
                   HAS(r.event_json, "\"level\":\"fatal\"");
    CHECK(crash_ok);
    if (!crash_ok) fprintf(stderr, "---- report.txt\n%s\n---- event\n%s\n", r.report_txt, r.event_json);
    CHECK(r.log_txt && HAS(r.log_txt, "the crashed run's line"));
    // Save: a zip; the offer is answered
    char path[900];
    CHECK(mlxr_report_save(&r, &d, path, sizeof path, err, sizeof err) == 0 && HAS(path, "mlxr-crash-"));
    mlxr_report_free(&r);
    mlxr_crash_pending_done(cdir, "vr");
    CHECK(access(pending, F_OK) != 0);

    // killed with no record, the flat launcher saw the out-of-memory killer: Ran Out of Memory
    pid = fork();
    if (pid == 0) {
        mlxr_crash_start(cdir, "vr", "9.9.9");
        raise(SIGKILL);
        _exit(0);
    }
    waitpid(pid, &st, 0);
    mlxr_crash_note_child_end(cdir, "vr", SIGKILL, 1);
    CHECK(mlxr_crash_take(cdir, "vr", logp) == 1);
    CHECK(mlxr_report_pending(cdir, "vr", &in_vr, key, sizeof key, reason, sizeof reason) == 1 && !strcmp(key, "out-of-memory") &&
          in_vr == 0);
    mlxr_crash_pending_done(cdir, "vr");
    unsetenv("MLXR_CRASH_DIR");
}

// ---- DSN, debug id, and the build without a DSN ------------------------------------------------------

static void test_dsn(void) {
    MlxrDsn d;
    char url[300], auth[300];
    CHECK(mlxr_dsn_parse("https://publickey@example.invalid/42", &d) == 0);
    mlxr_dsn_envelope_url(&d, url, sizeof url);
    CHECK(!strcmp(url, "https://example.invalid/api/42/envelope/"));
    mlxr_dsn_auth_header(&d, "1.2.3", auth, sizeof auth);
    CHECK(HAS(auth, "sentry_key=publickey,") && HAS(auth, "sentry_version=7"));
    CHECK(mlxr_dsn_parse("https://k@example.invalid:9000/prefix/7", &d) == 0);
    mlxr_dsn_envelope_url(&d, url, sizeof url);
    CHECK(!strcmp(url, "https://example.invalid:9000/prefix/api/7/envelope/"));
    CHECK(mlxr_dsn_parse("http://k@example.invalid/7", &d) != 0);   // https only
    CHECK(mlxr_dsn_parse("https://example.invalid/7", &d) != 0);
    CHECK(mlxr_dsn_parse("", &d) != 0);
    char dbg[40];
    CHECK(mlxr_debug_id("000102030405060708090a0b0c0d0e0f10111213", dbg, sizeof dbg) == 0 &&
          !strcmp(dbg, "03020100-0504-0706-0809-0a0b0c0d0e0f"));
    // the build: Send only with a DSN, and this test build says which it is
    CHECK(mlxr_report_can_send() == (mlxr_sentry_dsn()[0] != 0));
    char id[33];
    mlxr_event_id(id);
    CHECK(strlen(id) == 32 && id[12] == '4');
}

int main(void) {
    const char* t = getenv("TMPDIR");
    snprintf(g_tmp, sizeof g_tmp, "%s/mlxr-report-XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(g_tmp)) return 2;
    setenv("PATH", "/nonexistent", 1);   // no iw, nmcli or vulkaninfo: the test machine's networks stay out
    test_scrubber();
    test_reports();
    test_crash_round_trip();
    test_dsn();
    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_tmp);
    if (system(cmd) != 0) fprintf(stderr, "could not remove %s\n", g_tmp);
    if (g_fail) {
        fprintf(stderr, "%d check(s) failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
