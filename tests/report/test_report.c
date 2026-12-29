// report/: the masking's cases a report must never miss (the stream PC's name and address, the home
// folder, MACs, the user), the envelope as Send would POST it (built here, nothing sent), a crash record
// round trip through a real fatal signal, the DSN reading, and the build without a DSN. GPLv3.
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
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

    // a network named like a word of ours: the headset's adapter ID is masked all the same. And a network's name goes
    // wherever it stands, inside a longer one that isn't in the list too
    m = mlxr_masker_new("");
    mlxr_masker_add_ssid(m, "frame");
    mlxr_masker_add_ssid(m, "MyNet");
    char* w[1] = { strdup("adapter frame_1A2B3C4D, Wi-Fi (frame, 5 GHz)\nsaw MyNet-5G and MyNet_guest and OldMyNet2\n") };
    CHECK(mlxr_mask_files(m, w, 1) == 0);
    CHECK(!HAS(w[0], "1A2B3C4D") && HAS(w[0], "_<id>") && HAS(w[0], "Wi-Fi (<ssid>, 5 GHz)") && !HAS(w[0], "MyNet"));
    free(w[0]);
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

// PCs added in the flat launcher and never streamed to are only in its own settings file
static void test_launcher_names(void) {
    char base[700], dir[900], xdg[900];
    snprintf(base, sizeof base, "%s/names", g_tmp);
    MlxrReportDirs d;
    dirs_for(&d, base);
    snprintf(dir, sizeof dir, "%s/.config/Moonlight XR Native", d.home);
    mkdirp(dir);
    write_file(dir, "Moonlight XR Native.conf", "[General]\nwidth=2560\n\n[hosts]\n1\\hostname=SLEEPY-PC\n1\\uuid=x\n2\\hostname=Bob\\\"s Den\n"
                                                "3\\hostname=\"Attic\\\\Old; PC\"\nsize=3\n\n[hostsbackup]\n1\\hostname=\"Living Room; PC\"\nsize=1\n");
    snprintf(xdg, sizeof xdg, "%s/xdg", base);
    snprintf(dir, sizeof dir, "%s/Other Profile", xdg);
    mkdirp(dir);
    write_file(dir, "Other Profile.conf", "[hosts]\n1\\hostname=profile-pc\nsize=1\n");
    snprintf(dir, sizeof dir, "%s/Moonlight Game Streaming Project", xdg);
    mkdirp(dir);
    write_file(dir, "Moonlight.conf", "[hosts]\n1\\hostname=stock-pc\nsize=1\n");
    for (int k = 0; k < 2; k++) {
        if (k) {
            setenv("XDG_CONFIG_HOME", xdg, 1);
            setenv("MLXR_LAUNCHER_PROFILE", "Other Profile", 1);
        }
        MlxrMasker* m = mlxr_machine_masker(&d, NULL, 0);
        char* t[1] = { strdup("\"SLEEPY-PC\" is now offline\nSent WoL packet to Living Room; PC via x\n\"profile-pc\" is now offline\n"
                              "\"Bob\\\"s Den\" is now offline\nSent WoL packet to Bob\"s Den via x\nSent WoL packet to Attic\\Old; PC via x\n"
                              "\"stock-pc\" is now offline\n") };
        CHECK(m && mlxr_mask_files(m, t, 1) == 0);
        CHECK(!HAS(t[0], "SLEEPY-PC") && !HAS(t[0], "Living Room") && (k == 0 || (!HAS(t[0], "profile-pc") && !HAS(t[0], "stock-pc"))));
        CHECK(!HAS(t[0], "Den") && !HAS(t[0], "Attic"));   // as they are, and as Qt writes them
        free(t[0]);
        mlxr_masker_free(m);
    }
    unsetenv("XDG_CONFIG_HOME");
    unsetenv("MLXR_LAUNCHER_PROFILE");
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
    MlxrSendOutcome so;
    if (!mlxr_report_can_send()) CHECK(mlxr_report_send(&r, &d, &so) == MLXR_SEND_NO_DSN);
    char path[900];
    // Save: a zip for a GitHub issue (stored, so its words can be found in it)
    CHECK(mlxr_report_save(&r, &d, path, sizeof path, err, sizeof err) == 0 && HAS(path, "/mlxr-feature-") && HAS(path, ".zip"));
    FILE* sf = fopen(path, "rb");
    char saved[4096];
    size_t got = 0;
    if (sf) { got = fread(saved, 1, sizeof saved, sf); fclose(sf); }
    CHECK(memmem(saved, got, "Please add a curved 32:9 mode", 29) && memmem(saved, got, "Report: Suggest a Feature", 25) &&
          !memmem(saved, got, "Resolution", 10));
    mlxr_report_free(&r);

    // 500 characters at most; an Area and a Happened During go as tags
    char longer[1200];
    for (int i = 0; i < 501; i++) longer[i] = 'a';
    longer[501] = 0;
    MlxrReportRequest lq = { MLXR_REPORT_FEATURE, longer, "vr", NULL, NULL, NULL, NULL, NULL, "display", NULL };
    CHECK(mlxr_report_build(&lq, &d, &r, err, sizeof err) != 0);
    longer[500] = 0;
    CHECK(mlxr_report_build(&lq, &d, &r, err, sizeof err) == 0 && HAS(r.event_json, "\"area\":\"display\""));
    mlxr_report_free(&r);
    MlxrReportRequest dq = { MLXR_REPORT_PROBLEM, "stutter", "vr", NULL, NULL, NULL, NULL,
                             "Frame rate: 89.9 fps of 90 Hz\nLatency: decode 4.1 ms, total 21.0 ms\nBitrate: 80.0 Mbps\nCodec: HEVC\n",
                             NULL, "stream" };
    CHECK(mlxr_report_build(&dq, &d, &r, err, sizeof err) == 0 && HAS(r.event_json, "\"during\":\"stream\"") &&
          HAS(r.report_txt, "Performance (last minute):") && HAS(r.report_txt, "Codec: HEVC") && HAS(r.report_txt, "Happened During: Stream"));
    // one report keeps its event ID: built again for a retry, it is the same event
    char first_id[33];
    snprintf(first_id, sizeof first_id, "%s", r.event_id);
    mlxr_report_free(&r);
    dq.event_id = first_id;
    CHECK(mlxr_report_build(&dq, &d, &r, err, sizeof err) == 0 && !strcmp(r.event_id, first_id));
    mlxr_report_free(&r);
}

// ---- crash record round trip ------------------------------------------------------------------------

// 1.4.0: a thread rewriting the marker as fast as it can while the main thread gets SIGTERM
static void* marker_writer(void* arg) {
    (void)arg;
    for (int i = 0;; i++) mlxr_crash_note_vr(i & 1);
    return NULL;
}

static void test_crash_quit_race(const char* cdir, const char* logp) {
    int left = 0;
    for (int round = 0; round < 300; round++) {
        pid_t pid = fork();
        if (pid == 0) {
            mlxr_crash_start(cdir, "launcher", "9.9.9");
            mlxr_crash_quit_signals();
            pthread_t th;
            pthread_create(&th, NULL, marker_writer, NULL);
            struct timespec ts = { 0, (long)(round % 7) * 150000L };
            nanosleep(&ts, NULL);
            raise(SIGTERM);
            _exit(0);
        }
        int st;
        waitpid(pid, &st, 0);
        if (mlxr_crash_take(cdir, "launcher", logp) != 0) {
            left++;
            mlxr_crash_pending_done(cdir, "launcher");
        }
    }
    CHECK(left == 0);   // the marker never comes back after the quit signal removed it
    if (left) fprintf(stderr, "quit race: %d of 300 runs left a marker\n", left);
}

// mlxr_crash_in_handler in the child: async-signal-safe, leaves a file to show it ran
static char g_inHandlerPath[600];
static void in_handler_mark(void) {
    int fd = open(g_inHandlerPath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) close(fd);
}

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

    // 1.4.0: the flat launcher's quit signals (Steam closes it with SIGTERM): it still ends at once on the signal, and
    // as a clean quit; one ignored at the start (nohup) stays ignored
    for (int i = 0; i < 3; i++) {
        const int sigs[] = { SIGTERM, SIGINT, SIGHUP };
        pid = fork();
        if (pid == 0) {
            mlxr_crash_start(cdir, "launcher", "9.9.9");
            mlxr_crash_quit_signals();
            raise(sigs[i]);
            _exit(0);
        }
        waitpid(pid, &st, 0);
        CHECK(WIFSIGNALED(st) && WTERMSIG(st) == sigs[i]);
        CHECK(mlxr_crash_take(cdir, "launcher", logp) == 0);
    }
    pid = fork();
    if (pid == 0) {
        signal(SIGHUP, SIG_IGN);
        mlxr_crash_start(cdir, "launcher", "9.9.9");
        mlxr_crash_quit_signals();
        raise(SIGHUP);
        mlxr_crash_clean_exit();
        _exit(7);
    }
    waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 7);
    CHECK(mlxr_crash_take(cdir, "launcher", logp) == 0);
    test_crash_quit_race(cdir, logp);
    // SIGKILL is still a run that did not end cleanly
    pid = fork();
    if (pid == 0) {
        mlxr_crash_start(cdir, "launcher", "9.9.9");
        mlxr_crash_quit_signals();
        raise(SIGKILL);
        _exit(0);
    }
    waitpid(pid, &st, 0);
    CHECK(mlxr_crash_take(cdir, "launcher", logp) == 1);
    mlxr_crash_pending_done(cdir, "launcher");
    // 1.4.0: killed while only shutting down after a clean quit (mlxr_crash_quitting): no offer
    pid = fork();
    if (pid == 0) {
        mlxr_crash_start(cdir, "vr", "9.9.9");
        mlxr_crash_quitting();
        raise(SIGKILL);
        _exit(0);
    }
    waitpid(pid, &st, 0);
    CHECK(mlxr_crash_take(cdir, "vr", logp) == 0);
    // ... but a fatal signal while shutting down still is
    pid = fork();
    if (pid == 0) {
        mlxr_crash_start(cdir, "vr", "9.9.9");
        mlxr_crash_quitting();
        raise(SIGABRT);
        _exit(0);
    }
    waitpid(pid, &st, 0);
    CHECK(mlxr_crash_take(cdir, "vr", logp) == 1);
    mlxr_crash_pending_done(cdir, "vr");
    // ... and so does the out-of-memory killer
    pid = fork();
    if (pid == 0) {
        mlxr_crash_start(cdir, "vr", "9.9.9");
        mlxr_crash_quitting();
        raise(SIGKILL);
        _exit(0);
    }
    waitpid(pid, &st, 0);
    mlxr_crash_note_child_end(cdir, "vr", SIGKILL, 1);
    CHECK(mlxr_crash_take(cdir, "vr", logp) == 1);
    mlxr_crash_pending_done(cdir, "vr");

    // a fatal signal
    snprintf(g_inHandlerPath, sizeof g_inHandlerPath, "%s/in-handler", cdir);
    pid = fork();
    if (pid == 0) {
        mlxr_crash_in_handler = in_handler_mark;   // the app's own step (the VR client's hotspot create)
        mlxr_crash_start(cdir, "vr", "9.9.9");
        mlxr_crash_note_settings("Resolution: 1920x1080\nCodec: HEVC");
        mlxr_crash_note_vr(1);
        volatile int* bad = (volatile int*)(uintptr_t)8;
        *bad = 1;
        _exit(0);
    }
    waitpid(pid, &st, 0);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV);   // the handler let the signal end it as before
    CHECK(access(g_inHandlerPath, F_OK) == 0);
    unlink(g_inHandlerPath);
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

// ---- the review's fixes: re-entry, the alarm, per-thread stacks, ended signals, freezes, boot IDs ------

// Runs fn in a child; its wait status and how long it took (ms). A child still up after 15 s is killed.
static int run_child(void (*fn)(void), long* ms) {
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    pid_t pid = fork();
    if (pid == 0) {
        fn();
        _exit(0);
    }
    int st = 0;
    for (int i = 0; i < 1500; i++) {
        if (waitpid(pid, &st, WNOHANG) == pid) break;
        if (i == 1499) {
            kill(pid, SIGKILL);
            waitpid(pid, &st, 0);
        }
        usleep(10000);
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    if (ms) *ms = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
    return st;
}

static char g_cdir[800];

// A line of a state file, key=value, set to a new value
static void set_line(const char* path, const char* key, const char* value) {
    FILE* f = fopen(path, "r");
    if (!f) return;
    char buf[65536];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char out[66000];
    size_t o = 0, kl = strlen(key);
    for (char* l = buf; *l;) {
        char* e = strchr(l, '\n');
        size_t len = e ? (size_t)(e - l) : strlen(l);
        if (len > kl && !strncmp(l, key, kl) && l[kl] == '=') o += (size_t)snprintf(out + o, sizeof out - o, "%s=%s\n", key, value);
        else o += (size_t)snprintf(out + o, sizeof out - o, "%.*s\n", (int)len, l);
        l += len + (e ? 1 : 0);
    }
    f = fopen(path, "w");
    if (f) { fwrite(out, 1, o, f); fclose(f); }
}

static void fault_again(int sig) {
    (void)sig;
    volatile int* bad = (volatile int*)(uintptr_t)16;
    *bad = 2;   // a crash inside the crash handler, on the same thread
}
static void hang_in_handler(int sig) {
    (void)sig;
    for (;;) pause();   // the handler stuck: alarm(5) ends it
}
static void child_reentry(void) {
    mlxr_crash_start(g_cdir, "vr", "9.9.9");
    mlxr_crash_test_in_handler = fault_again;
    raise(SIGSEGV);
}
static void child_hang(void) {
    mlxr_crash_start(g_cdir, "vr", "9.9.9");
    mlxr_crash_test_in_handler = hang_in_handler;
    raise(SIGSEGV);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winfinite-recursion"
static int deep(int n) {
    volatile char pad[512];
    pad[0] = (char)n;
    return deep(n + 1) + pad[0];
}
#pragma GCC diagnostic pop
static void* overflow_thread(void* arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "saved-pc-name");   // a thread's name goes through the masker
    mlxr_crash_thread_start();
    return (void*)(intptr_t)deep(0);
}
static void child_thread_overflow(void) {
    mlxr_crash_start(g_cdir, "vr", "9.9.9");
    mlxr_crash_note_cause("decoder", "dequeue failed on 10.0.0.9");   // so does the cause's detail
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_t t;
    pthread_create(&t, &at, overflow_thread, NULL);
    pthread_join(t, NULL);
}
static void child_killed(void) {
    mlxr_crash_start(g_cdir, "vr", "9.9.9");
    raise(SIGKILL);
}
static void child_launcher_killed(void) {
    mlxr_crash_start(g_cdir, "launcher", "9.9.9");
    raise(SIGKILL);
}
static void child_watched(void) {
    setenv("MLXR_CRASH_ALIVE_MS", "50", 1);
    mlxr_crash_start(g_cdir, "vr", "9.9.9");
    mlxr_crash_heartbeat();
    usleep(1300 * 1000);   // the watchdog rewrites the marker meanwhile
    raise(SIGKILL);
}

static void take_key(const char* logp, char* key, size_t cap) {
    key[0] = 0;
    int in_vr = 0;
    char reason[160];
    if (mlxr_crash_take(g_cdir, "vr", logp) == 1) mlxr_report_pending(g_cdir, "vr", &in_vr, key, cap, reason, sizeof reason);
}

static void test_crash_review(void) {
    char base[700], logp[900], marker[900], key[32];
    snprintf(base, sizeof base, "%s/review", g_tmp);
    MlxrReportDirs d;
    dirs_for(&d, base);
    snprintf(g_cdir, sizeof g_cdir, "%s/state", base);
    snprintf(logp, sizeof logp, "%s/moonlight.log", d.log_dir);
    snprintf(marker, sizeof marker, "%s/vr-running", g_cdir);
    write_file(d.log_dir, "moonlight.log", "12:00:00.000 I a line\n");
    write_file(d.cfg_dir, "hosts.ini", "[ABC]\nname = saved-pc-name\naddress = 10.0.0.9\n");
    setenv("MLXR_CRASH_DIR", g_cdir, 1);
    long ms = 0;

    // 2: a crash inside the handler on the same thread ends the run at once, with the same signal
    int st = run_child(child_reentry, &ms);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV && ms < 4000);
    take_key(logp, key, sizeof key);
    CHECK(!strcmp(key, "crashed"));
    mlxr_crash_pending_done(g_cdir, "vr");
    // and a handler that hangs is ended by its alarm
    st = run_child(child_hang, &ms);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGALRM && ms >= 4000 && ms < 12000);
    take_key(logp, key, sizeof key);
    CHECK(!strcmp(key, "crashed"));
    mlxr_crash_pending_done(g_cdir, "vr");

    // 3: a stack overflow on a thread of its own still writes the record (its own alternate stack)
    st = run_child(child_thread_overflow, &ms);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV);
    CHECK(mlxr_crash_take(g_cdir, "vr", logp) == 1);
    MlxrReport r;
    char err[300];
    MlxrReportRequest rq = { MLXR_REPORT_CRASH, "", "vr", NULL, NULL, g_cdir };
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(HAS(r.report_txt, "SIGSEGV") && HAS(r.report_txt, "thread ") && !HAS(r.report_txt, "saved-pc-name") &&
          !HAS(r.report_txt, "10.0.0.9") && HAS(r.report_txt, "Detail: "));
    if (r.report_txt && HAS(r.report_txt, "saved-pc-name")) fprintf(stderr, "---- report.txt\n%s\n", r.report_txt);
    // the crash itself is the reason (the cause noted before it says what it was doing)
    CHECK(!strcmp(r.reason_key, "crashed") || !strcmp(r.reason_key, "decoder"));
    mlxr_report_free(&r);
    mlxr_crash_pending_done(g_cdir, "vr");
    //    a fatal signal with no record (the flat window saw it) is a crash, not Was Stopped
    run_child(child_killed, NULL);
    mlxr_crash_note_child_end(g_cdir, "vr", SIGBUS, 0);
    take_key(logp, key, sizeof key);
    CHECK(!strcmp(key, "crashed"));
    mlxr_crash_pending_done(g_cdir, "vr");
    run_child(child_killed, NULL);
    mlxr_crash_note_child_end(g_cdir, "vr", SIGABRT, 0);
    take_key(logp, key, sizeof key);
    CHECK(!strcmp(key, "abort"));
    mlxr_crash_pending_done(g_cdir, "vr");

    // 7: the watchdog writes alive= while the main loop's heartbeat stands; a stale one is a freeze
    run_child(child_watched, NULL);
    FILE* f = fopen(marker, "r");
    char mt[8192] = "";
    if (f) { mt[fread(mt, 1, sizeof mt - 1, f)] = 0; fclose(f); }
    CHECK(HAS(mt, "alive=") && HAS(mt, "heartbeat=") && HAS(mt, "boot_id="));
    long long alive = 0, beat = 0;
    const char* pa = strstr(mt, "\nalive=");
    const char* pb = strstr(mt, "\nheartbeat=");
    if (pa) alive = atoll(pa + 7);
    if (pb) beat = atoll(pb + 11);
    CHECK(alive >= beat && beat > 0);
    char v[32];
    snprintf(v, sizeof v, "%lld", alive - 30);
    set_line(marker, "heartbeat", v);
    mlxr_crash_note_child_end(g_cdir, "vr", SIGKILL, 0);
    take_key(logp, key, sizeof key);
    CHECK(!strcmp(key, "froze"));
    mlxr_crash_pending_done(g_cdir, "vr");
    run_child(child_watched, NULL);   // the same run with a fresh heartbeat: Was Stopped
    mlxr_crash_note_child_end(g_cdir, "vr", SIGKILL, 0);
    take_key(logp, key, sizeof key);
    CHECK(!strcmp(key, "killed"));
    mlxr_crash_pending_done(g_cdir, "vr");

    // 8: a marker from another boot (the headset powered off) is no crash and offers nothing
    run_child(child_killed, NULL);
    set_line(marker, "boot_id", "00000000-0000-4000-8000-000000000000");
    CHECK(mlxr_crash_take(g_cdir, "vr", logp) == 0);
    CHECK(access(marker, F_OK) != 0);

    // 4 and folding: two kills of the same kind are one report with one event ID, offered twice at most
    run_child(child_killed, NULL);
    mlxr_crash_take(g_cdir, "vr", logp);
    MlxrReportRequest cq = { MLXR_REPORT_CRASH, "", "vr", NULL, NULL, g_cdir };
    CHECK(mlxr_report_build(&cq, &d, &r, err, sizeof err) == 0);
    char id1[33];
    snprintf(id1, sizeof id1, "%s", r.event_id);
    mlxr_report_free(&r);
    CHECK(mlxr_report_build(&cq, &d, &r, err, sizeof err) == 0 && !strcmp(r.event_id, id1));   // built again: the same
    mlxr_report_free(&r);
    run_child(child_killed, NULL);
    mlxr_crash_take(g_cdir, "vr", logp);
    int count = 0;
    long long first = 0;
    CHECK(mlxr_report_pending_count(g_cdir, "vr", &count, &first) == 1 && count == 2 && first > 0);
    CHECK(mlxr_report_build(&cq, &d, &r, err, sizeof err) == 0 && !strcmp(r.event_id, id1) && r.count == 2);
    mlxr_report_free(&r);
    CHECK(mlxr_crash_offer(g_cdir, "vr") == 1);
    CHECK(mlxr_crash_offer(g_cdir, "vr") == 1);
    CHECK(mlxr_crash_offer(g_cdir, "vr") == 0);
    char pending[900];
    mlxr_crash_pending_path(g_cdir, "vr", pending, sizeof pending);
    CHECK(access(pending, F_OK) != 0);

    // offered again after the logs moved on (Steam closed the launcher with the offer up): still the crashed run's log
    char kept[900];
    snprintf(kept, sizeof kept, "%s/launcher-pending.log", g_cdir);
    snprintf(logp, sizeof logp, "%s/moonlight-launcher.log.1", d.log_dir);
    mlxr_crash_pending_path(g_cdir, "launcher", pending, sizeof pending);
    for (int i = 0; i < 3; i++) {
        write_file(d.log_dir, "moonlight-launcher.log.1", "12:00:00.000 I RUN ONE\n");
        run_child(child_launcher_killed, NULL);
        CHECK(mlxr_crash_take(g_cdir, "launcher", logp) == 1);
        write_file(d.log_dir, "moonlight-launcher.log", "12:00:00.000 I RUN TWO, longer than the one before it\n");
        char next[900];
        snprintf(next, sizeof next, "%s/moonlight-launcher.log", d.log_dir);
        CHECK(rename(next, logp) == 0);
        CHECK(mlxr_crash_take(g_cdir, "launcher", logp) == 1);
        MlxrReportRequest lq = { MLXR_REPORT_CRASH, "", "launcher", NULL, NULL, g_cdir };
        CHECK(mlxr_report_build(&lq, &d, &r, err, sizeof err) == 0);
        CHECK(HAS(r.log_txt, "RUN ONE") && !HAS(r.log_txt, "RUN TWO") && !strcmp(r.log_name, "moonlight-launcher.log"));
        mlxr_report_free(&r);
        CHECK(access(kept, F_OK) == 0);
        // and it goes with the report: answered, offered twice, a week old
        if (i == 0) mlxr_crash_pending_done(g_cdir, "launcher");
        else if (i == 1) {
            CHECK(mlxr_crash_offer(g_cdir, "launcher") == 1 && mlxr_crash_offer(g_cdir, "launcher") == 1);
            CHECK(mlxr_crash_offer(g_cdir, "launcher") == 0);
        }
        else {
            struct timespec old[2] = { { time(NULL) - 8 * 24 * 3600, 0 }, { time(NULL) - 8 * 24 * 3600, 0 } };
            CHECK(utimensat(AT_FDCWD, pending, old, 0) == 0);
            CHECK(mlxr_crash_take(g_cdir, "launcher", logp) == 0);
        }
        CHECK(access(pending, F_OK) != 0 && access(kept, F_OK) != 0);
    }

    // muted offers: two Don't Send answers, or Don't Ask Again
    mlxr_state_set(g_cdir, "dont-send", 0);
    mlxr_state_set(g_cdir, "dont-ask", 0);
    CHECK(!mlxr_crash_offers_muted(g_cdir));
    mlxr_state_set(g_cdir, "dont-send", 2);
    CHECK(mlxr_crash_offers_muted(g_cdir));
    mlxr_state_set(g_cdir, "dont-send", 0);
    mlxr_state_set(g_cdir, "dont-ask", 1);
    CHECK(mlxr_crash_offers_muted(g_cdir));
    mlxr_state_set(g_cdir, "dont-ask", 0);

    // the classifier on its own: a stale heartbeat, a fatal ended signal, a kill
    MlxrLastRun lr;
    memset(&lr, 0, sizeof lr);
    char words[160];
    lr.ended_signal = SIGKILL;
    lr.alive = 1000;
    lr.heartbeat = 975;
    mlxr_report_classify(&lr, key, sizeof key, words, sizeof words);
    CHECK(!strcmp(key, "froze"));
    lr.heartbeat = 995;
    mlxr_report_classify(&lr, key, sizeof key, words, sizeof words);
    CHECK(!strcmp(key, "killed"));
    lr.ended_signal = SIGSEGV;
    mlxr_report_classify(&lr, key, sizeof key, words, sizeof words);
    CHECK(!strcmp(key, "crashed"));
    lr.ended_signal = 0;
    snprintf(lr.cause, sizeof lr.cause, "xr-lost");
    mlxr_report_classify(&lr, key, sizeof key, words, sizeof words);
    CHECK(!strcmp(key, "xr-lost") && !strcmp(mlxr_report_title(key), "SteamVR Stopped or Restarted"));
    snprintf(lr.cause, sizeof lr.cause, "device-lost");
    mlxr_report_classify(&lr, key, sizeof key, words, sizeof words);
    CHECK(!strcmp(key, "device-lost") && !strcmp(mlxr_report_title(key), "Graphics Driver Stopped Responding"));
    unsetenv("MLXR_CRASH_DIR");
}

// ---- 5: how a send went, and the outbox (no network: the test answers in its place) -------------------

#ifdef MLXR_REPORT_TEST_HOOKS
static int g_answer_rc;
static long g_answer_http, g_answer_retry;
static int g_answers;
static int answer(const char* body, size_t len, long* http, long* retry) {
    (void)body;
    (void)len;
    g_answers++;
    *http = g_answer_http;
    *retry = g_answer_retry;
    return g_answer_rc;
}
static void answer_with(int rc, long http, long retry) {
    g_answer_rc = rc;
    g_answer_http = http;
    g_answer_retry = retry;
}
#endif

#ifdef MLXR_REPORT_TEST_HOOKS
// A kept report with nothing in it, as old as said: no envelope, or one of 0 bytes
static void keep_unreadable(const MlxrReportDirs* d, int seconds, int empty) {
    char p[900];
    snprintf(p, sizeof p, "%s/outgoing/queue/%032d", d->out_dir, 1);
    mkdirp(p);
    if (empty) write_file(p, "envelope", "");
    struct timespec t[2] = { { time(NULL) + seconds, 0 }, { time(NULL) + seconds, 0 } };
    CHECK(utimensat(AT_FDCWD, p, t, 0) == 0);
}
#endif

static void test_send(void) {
    // the four ways a send fails, from curl's code and the HTTP status
    CHECK(mlxr_send_result(0, 200) == MLXR_SEND_OK);
    CHECK(mlxr_send_result(6, 0) == MLXR_SEND_OFFLINE);    // could not resolve
    CHECK(mlxr_send_result(7, 0) == MLXR_SEND_OFFLINE);    // could not connect
    CHECK(mlxr_send_result(35, 0) == MLXR_SEND_OFFLINE);   // TLS
    CHECK(mlxr_send_result(28, 0) == MLXR_SEND_TIMEOUT);
    CHECK(mlxr_send_result(0, 503) == MLXR_SEND_TIMEOUT);
    CHECK(mlxr_send_result(0, 429) == MLXR_SEND_RATE_LIMITED);
    CHECK(mlxr_send_result(0, 400) == MLXR_SEND_REJECTED);
    CHECK(mlxr_send_result(0, 413) == MLXR_SEND_REJECTED);
#ifdef MLXR_REPORT_TEST_HOOKS
    char base[700], cdir[800];
    snprintf(base, sizeof base, "%s/send", g_tmp);
    MlxrReportDirs d;
    dirs_for(&d, base);
    snprintf(cdir, sizeof cdir, "%s/state", base);
    mkdirp(cdir);
    setenv("MLXR_CRASH_DIR", cdir, 1);
    mlxr_send_test_answer = answer;
    MlxrReport r;
    MlxrSendOutcome o;
    char err[300];
    MlxrReportRequest rq = { MLXR_REPORT_FEATURE, "idea one", "vr", NULL, NULL, NULL };

    answer_with(7, 0, 0);   // offline: kept in the queue
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_OFFLINE && o.saved[0] && mlxr_report_queue_count(&d) == 1);
    mlxr_report_free(&r);
    answer_with(28, 0, 0);  // timeout: kept too
    rq.note = "idea two";
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_TIMEOUT && mlxr_report_queue_count(&d) == 2);
    mlxr_report_free(&r);
    answer_with(0, 400, 0); // rejected: a zip for a GitHub issue, not queued
    rq.note = "idea three";
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_REJECTED && HAS(o.saved, ".zip") && mlxr_report_queue_count(&d) == 2);
    mlxr_report_free(&r);
    // 429 with Retry-After: honoured, and the next send waits without asking the network
    answer_with(0, 429, 120);
    rq.note = "idea four";
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_RATE_LIMITED && o.wait_minutes == 2);
    int asked = g_answers;
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_RATE_LIMITED && g_answers == asked && o.wait_minutes >= 1);
    CHECK(mlxr_send_wait_seconds() > 60);
    mlxr_send_set_wait(0);
    // sent: the reference is the event ID's start, the full ID in sent.log
    answer_with(0, 200, 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_OK && strlen(o.ref) == 8 && !strncmp(o.ref, r.event_id, 8));
    char p[900];
    snprintf(p, sizeof p, "%s/sent.log", d.out_dir);
    FILE* f = fopen(p, "r");
    char log[4096] = "";
    if (f) { log[fread(log, 1, sizeof log - 1, f)] = 0; fclose(f); }
    CHECK(HAS(log, r.event_id));
    // the same report again (a double press): Already sent, nothing asked
    asked = g_answers;
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_ALREADY && !strncmp(o.ref, r.event_id, 8) && g_answers == asked);
    mlxr_report_free(&r);
    // another within 30 s: our own limit, kept for later
    rq.note = "idea five";
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_RATE_LIMITED && o.wait_minutes == 1 && g_answers == asked);
    mlxr_report_free(&r);
    // five kept at most
    for (int i = 0; i < 4; i++) {
        char note[32];
        snprintf(note, sizeof note, "more %d", i);
        rq.note = note;
        CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
        mlxr_report_send(&r, &d, &o);
        mlxr_report_free(&r);
    }
    CHECK(mlxr_report_queue_count(&d) == 5);
    // Send Saved Reports: the last send a minute ago, so one goes, then the 30 s gap stops the rest
    char back[4096];
    long long when = (long long)time(NULL) - 60;
    char* sp = strchr(log, ' ');
    snprintf(back, sizeof back, "%lld%s", when, sp ? sp : "\n");
    f = fopen(p, "w");
    if (f) { fputs(back, f); fclose(f); }
    int sent = 0;
    CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_OK && sent == 1 && mlxr_report_queue_count(&d) == 4);
    CHECK(o.wait_minutes == 0);
    // the reference is the one that went, not the next one's
    f = fopen(p, "r");
    char last[256] = "", id[40] = "";
    while (f && fgets(last, sizeof last, f)) sscanf(last, "%*s %*s %39s", id);
    if (f) fclose(f);
    CHECK(strlen(o.ref) == 8 && !strncmp(o.ref, id, 8) && !strcmp(o.event_id, id));
    // pressed again at once: none can go, and it says so
    CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_RATE_LIMITED && sent == 0 && o.wait_minutes == 1);
    CHECK(mlxr_report_queue_count(&d) == 4);
    // the same words kept twice: one goes, the other is dropped, and the reference is the one that went
    snprintf(base, sizeof base, "%s/send-twice", g_tmp);
    dirs_for(&d, base);
    rq.note = "said twice";
    answer_with(7, 0, 0);
    for (int i = 0; i < 2; i++) {
        CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
        CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_OFFLINE && mlxr_report_queue_count(&d) == i + 1);
        mlxr_report_free(&r);
    }
    answer_with(0, 200, 0);
    CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_OK && sent == 1 && mlxr_report_queue_count(&d) == 0);
    snprintf(p, sizeof p, "%s/sent.log", d.out_dir);
    f = fopen(p, "r");
    CHECK(f && fscanf(f, "%*s %*s %39s", id) == 1);
    if (f) fclose(f);
    CHECK(!strcmp(o.event_id, id) && !strncmp(o.ref, id, 8));
    // kept, then sent as a report of its own: the kept one is dropped, with the reference of the one that went
    unlink(p);
    rq.note = "said again";
    answer_with(7, 0, 0);
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_OFFLINE);
    mlxr_report_free(&r);
    answer_with(0, 200, 0);
    CHECK(mlxr_report_build(&rq, &d, &r, err, sizeof err) == 0);
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_OK && mlxr_report_queue_count(&d) == 1);
    CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_OK && sent == 0 && mlxr_report_queue_count(&d) == 0);
    CHECK(!strcmp(o.event_id, r.event_id) && !strncmp(o.ref, r.event_id, 8));
    // one kept whose envelope can't be read: dropped, nothing asked, and not called sent
    asked = g_answers;
    for (int empty = 0; empty < 2; empty++) {
        keep_unreadable(&d, 0, empty);
        CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_UNREADABLE && o.result == MLXR_SEND_UNREADABLE && sent == 0);
        CHECK(!o.ref[0] && !o.event_id[0] && o.log[0] && g_answers == asked && mlxr_report_queue_count(&d) == 0);
    }
    // after one that had gone already: that one is the answer
    CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_ALREADY);
    answer_with(7, 0, 0);
    snprintf(p, sizeof p, "%s/sent.log", d.out_dir);
    char kept[900];
    snprintf(kept, sizeof kept, "%s/sent.kept", d.out_dir);
    CHECK(rename(p, kept) == 0 && mlxr_report_send(&r, &d, &o) == MLXR_SEND_OFFLINE && rename(kept, p) == 0);
    keep_unreadable(&d, 60, 1);
    CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_OK && sent == 0 && !strcmp(o.event_id, r.event_id));
    // before and after one that goes: that one is the answer
    for (int after = 0; after < 2; after++) {
        unlink(p);
        answer_with(7, 0, 0);
        CHECK(mlxr_report_send(&r, &d, &o) == MLXR_SEND_OFFLINE);
        keep_unreadable(&d, after ? 60 : -60, after);
        answer_with(0, 200, 0);
        CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_OK && sent == 1 && !strcmp(o.event_id, r.event_id));
        CHECK(mlxr_report_queue_count(&d) == 0);
    }
    // the disk filled up while it was kept: the part that was written isn't sent as if it were the report
    unlink(p);
    answer_with(7, 0, 0);
    struct rlimit was, full;
    CHECK(getrlimit(RLIMIT_FSIZE, &was) == 0);
    full = was;
    full.rlim_cur = 64;
    signal(SIGXFSZ, SIG_IGN);
    CHECK(setrlimit(RLIMIT_FSIZE, &full) == 0);
    MlxrSendResult cut = mlxr_report_send(&r, &d, &o);
    CHECK(setrlimit(RLIMIT_FSIZE, &was) == 0);
    signal(SIGXFSZ, SIG_DFL);
    CHECK(cut == MLXR_SEND_OFFLINE && !o.saved[0] && mlxr_report_queue_count(&d) == 1);
    asked = g_answers;
    answer_with(0, 400, 0);
    CHECK(mlxr_report_queue_send(&d, &o, &sent) == MLXR_SEND_UNREADABLE && g_answers == asked && mlxr_report_queue_count(&d) == 0);
    mlxr_report_free(&r);
    mlxr_send_test_answer = NULL;
    unsetenv("MLXR_CRASH_DIR");
#endif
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
    unsetenv("XDG_CONFIG_HOME");   // and its launcher's settings
    unsetenv("MLXR_LAUNCHER_PROFILE");
    test_scrubber();
    test_launcher_names();
    test_reports();
    test_crash_round_trip();
    test_crash_review();
    test_send();
    test_dsn();
    char cmd[700];
    snprintf(cmd, sizeof cmd, "/bin/rm -rf '%s'", g_tmp);
    if (system(cmd) != 0) fprintf(stderr, "could not remove %s\n", g_tmp);
    if (g_fail) {
        fprintf(stderr, "%d check(s) failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
