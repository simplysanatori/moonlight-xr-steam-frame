// Native (lane flatvr-140): VR and the flat window, the parts with no GPU: flatvr.ini, where a stream starts,
// what runs after a presenter ends (switches both ways, failures and their fallbacks), the confirm hold. GPLv3.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "flatvr_mode.h"
#include "settings.h"

static void testPrefs(void) {
    MlxrFlatVrPrefs p;
    flatvr_prefs_defaults(&p);
    CHECK(p.start == MLXR_START_LAST && p.lastFlat == 0 && p.flatWindow == 1);
    CHECK(flatvr_prefs_parse("start_mode = flat\nlast_mode=flat\n flat_window = 0 \n", &p) == 3);
    CHECK(p.start == MLXR_START_FLAT && p.lastFlat == 1 && p.flatWindow == 0);
    // Bad values and unknown keys are skipped, the rest kept
    flatvr_prefs_defaults(&p);
    CHECK(flatvr_prefs_parse("# c\n[x]\nstart_mode = sideways\nnew_key = 3\nlast_mode = flat\nflat_window=2\n", &p) == 1);
    CHECK(p.start == MLXR_START_LAST && p.lastFlat == 1 && p.flatWindow == 1);
    // The text it writes reads back the same
    char buf[1024];
    MlxrFlatVrPrefs q, r;
    for (int s = 0; s < 3; s++)
        for (int l = 0; l < 2; l++)
            for (int w = 0; w < 2; w++) {
                q.start = (MlxrStartMode)s;
                q.lastFlat = l;
                q.flatWindow = w;
                CHECK(flatvr_prefs_format(&q, buf, sizeof(buf)) < (int)sizeof(buf));
                flatvr_prefs_defaults(&r);
                CHECK(flatvr_prefs_parse(buf, &r) == 3);
                CHECK(r.start == q.start && r.lastFlat == q.lastFlat && r.flatWindow == q.flatWindow);
            }
    // On disk, in MLXR_CONFIG_DIR, beside config.ini
    char dir[] = "/tmp/mlxr-flatvr-test-XXXXXX";
    if (!mkdtemp(dir)) {
        CHECK(0);
        return;
    }
    setenv("MLXR_CONFIG_DIR", dir, 1);
    char path[1024], marker[1024];
    flatvr_prefs_path(path, sizeof(path));
    flatvr_marker_path(marker, sizeof(marker));
    CHECK(strstr(path, dir) == path && strstr(path, "/flatvr.ini"));
    CHECK(strstr(marker, "/flat-running") != NULL);
    CHECK(flatvr_prefs_load(path, &r) == 1 && r.start == MLXR_START_LAST && r.flatWindow == 1);
    q.start = MLXR_START_VR;
    q.lastFlat = 1;
    q.flatWindow = 1;
    CHECK(flatvr_prefs_save(path, &q) == 0);
    CHECK(flatvr_prefs_load(path, &r) == 0 && r.start == MLXR_START_VR && r.lastFlat == 1);
    // Rollback: config.ini saved by any version (which drops keys it doesn't know) leaves flatvr.ini alone
    Settings st;
    settings_defaults(&st);
    char cfg[1100];
    snprintf(cfg, sizeof(cfg), "%s/config.ini", dir);
    CHECK(settings_save(&st, cfg) == 0);
    CHECK(flatvr_prefs_load(path, &r) == 0 && r.start == MLXR_START_VR && r.lastFlat == 1);
    unlink(cfg);
    unlink(path);
    rmdir(dir);
}

static void testResolve(void) {
    MlxrFlatVrPrefs p;
    flatvr_prefs_defaults(&p);
    const char* why = NULL;
    // Last Used, by default; a first run (nothing saved) is VR, as 1.3.4
    CHECK(flatvr_resolve_start(&p, -1, -1, 0, &why) == 0 && why);
    p.lastFlat = 1;
    CHECK(flatvr_resolve_start(&p, -1, -1, 0, &why) == 1);
    // A Flat run that didn't close properly: VR once
    CHECK(flatvr_resolve_start(&p, -1, -1, 1, &why) == 0);
    // Chosen modes win over Last Used; Flat chosen stays Flat even after a crash (the choice is the player's)
    p.start = MLXR_START_VR;
    CHECK(flatvr_resolve_start(&p, -1, -1, 0, &why) == 0);
    p.start = MLXR_START_FLAT;
    p.lastFlat = 0;
    CHECK(flatvr_resolve_start(&p, -1, -1, 0, &why) == 1);
    CHECK(flatvr_resolve_start(&p, -1, -1, 1, &why) == 1);
    // --start for this stream wins over the setting
    CHECK(flatvr_resolve_start(&p, 0, -1, 0, &why) == 0);
    p.start = MLXR_START_VR;
    CHECK(flatvr_resolve_start(&p, 1, -1, 0, &why) == 1);
    // The flat window off: always VR, whatever else says
    p.flatWindow = 0;
    p.start = MLXR_START_FLAT;
    p.lastFlat = 1;
    CHECK(flatvr_resolve_start(&p, 1, -1, 0, &why) == 0);
}

// Native (1.6.0): the stream's profile says where it opens (--start-profile)
static void testProfileStart(void) {
    MlxrFlatVrPrefs p;
    const char* why = NULL;
    for (int start = MLXR_START_LAST; start <= MLXR_START_FLAT; start++) {
        for (int last = 0; last < 2; last++) {
            flatvr_prefs_defaults(&p);
            p.start = (MlxrStartMode)start;
            p.lastFlat = last;
            // over the setting, whatever it says; under the app menu's Launch in VR and Launch in Flat
            CHECK(flatvr_resolve_start(&p, -1, 0, 0, &why) == 0 && flatvr_resolve_start(&p, -1, 1, 0, &why) == 1);
            CHECK(flatvr_resolve_start(&p, 0, 1, 0, &why) == 0 && flatvr_resolve_start(&p, 1, 0, 0, &why) == 1);
            CHECK(flatvr_resolve_start(&p, 1, 1, 1, &why) == 1);
            // after a Flat run that didn't close properly: VR once, and it says so, with a profile on Flat only
            CHECK(flatvr_resolve_start(&p, -1, 1, 1, &why) == 0 && flatvr_crash_start(&p, -1, 1, 1));
            CHECK(flatvr_resolve_start(&p, -1, 0, 1, &why) == 0 && !flatvr_crash_start(&p, -1, 0, 1));
            CHECK(!flatvr_crash_start(&p, -1, 1, 0));
            // with no profile it's said as it was: Last Used was Flat, and this start is in VR
            CHECK(flatvr_crash_start(&p, -1, -1, 1) == (last && start != MLXR_START_FLAT));
            CHECK(flatvr_crash_start(&p, 0, -1, 1) == last && !flatvr_crash_start(&p, 1, -1, 1));
            p.flatWindow = 0;
            CHECK(flatvr_resolve_start(&p, -1, 1, 0, &why) == 0);
        }
    }
}

static void testLastUsed(void) {
    MlxrFlatVrRun r;
    MlxrFlatVrNotice n;
    for (int flat = 0; flat < 2; flat++) {
        flatvr_run_init(&r, flat);
        // no profile: Last Used is what was shown; a profile's own start leaves it
        for (int last = 0; last < 2; last++) CHECK(flatvr_last_used(last, flat, 0, &r) == flat && flatvr_last_used(last, flat, 1, &r) == last);
        // a switch by hand in that stream counts
        CHECK(flatvr_run_ended(&r, flat ? 3 : 2, &n) == (flat ? MLXR_NEXT_VR : MLXR_NEXT_FLAT));
        CHECK(flatvr_last_used(flat, !flat, 1, &r) == !flat);
        // one that could not be made does not: back where the profile put it
        CHECK(flatvr_run_ended(&r, 1, &n) == (flat ? MLXR_NEXT_FLAT : MLXR_NEXT_VR) && r.fellBack);
        CHECK(flatvr_last_used(!flat, flat, 1, &r) == !flat && flatvr_last_used(!flat, flat, 0, &r) == flat);
    }
    // a profile on Flat whose window cannot open at all
    flatvr_run_init(&r, 1);
    CHECK(flatvr_run_ended(&r, 1, &n) == MLXR_NEXT_VR && flatvr_last_used(1, 0, 1, &r) == 1);
}

static void testRuns(void) {
    MlxrFlatVrRun r;
    MlxrFlatVrNotice n;
    // VR start, three round trips, quit from the flat window
    flatvr_run_init(&r, 0);
    for (int i = 0; i < 3; i++) {
        CHECK(flatvr_run_ended(&r, 2, &n) == MLXR_NEXT_FLAT && n == MLXR_FV_NOTICE_NONE && r.flat == 1);
        CHECK(flatvr_run_ended(&r, 3, &n) == MLXR_NEXT_VR && n == MLXR_FV_NOTICE_NONE && r.flat == 0);
    }
    CHECK(flatvr_run_ended(&r, 2, &n) == MLXR_NEXT_FLAT);
    CHECK(flatvr_run_ended(&r, 0, &n) == MLXR_NEXT_QUIT);
    CHECK(r.switches == 7);
    // A VR start that fails: the process fails, as 1.3.4
    flatvr_run_init(&r, 0);
    CHECK(flatvr_run_ended(&r, 1, &n) == MLXR_NEXT_FAILED && n == MLXR_FV_NOTICE_NONE);
    // A flat start that fails: VR, quietly (the player never saw the flat window)
    flatvr_run_init(&r, 1);
    CHECK(flatvr_run_ended(&r, 1, &n) == MLXR_NEXT_VR && n == MLXR_FV_NOTICE_NONE);
    // ...and that VR fails too: no ping-pong
    CHECK(flatvr_run_ended(&r, 1, &n) == MLXR_NEXT_FAILED);
    // A switch to the flat window that fails: back to VR with "Couldn't switch to Flat"
    flatvr_run_init(&r, 0);
    CHECK(flatvr_run_ended(&r, 2, &n) == MLXR_NEXT_FLAT);
    CHECK(flatvr_run_ended(&r, 1, &n) == MLXR_NEXT_VR && n == MLXR_FV_NOTICE_FLAT_FAILED);
    // A later switch that works clears the fallback, so a later failure falls back again
    CHECK(flatvr_run_ended(&r, 2, &n) == MLXR_NEXT_FLAT && r.fellBack == 0);
    CHECK(flatvr_run_ended(&r, 3, &n) == MLXR_NEXT_VR);
    // A switch to VR that fails (SteamVR gone): back to the flat window with "Couldn't switch to VR"
    CHECK(flatvr_run_ended(&r, 1, &n) == MLXR_NEXT_FLAT && n == MLXR_FV_NOTICE_VR_FAILED && r.flat == 1);
    CHECK(flatvr_run_ended(&r, 0, &n) == MLXR_NEXT_QUIT);
    // A switch asked to where it already is runs the same presenter again
    flatvr_run_init(&r, 1);
    CHECK(flatvr_run_ended(&r, 2, &n) == MLXR_NEXT_FLAT && r.switches == 0);
}

static void testHold(void) {
    MlxrHold h;
    flatvr_hold_init(&h);
    CHECK(flatvr_hold_update(&h, 0, 0, 3000) == 0);
    CHECK(flatvr_hold_update(&h, 1, 100, 3000) == 0);
    CHECK(flatvr_hold_update(&h, 1, 3099, 3000) == 0);
    CHECK(flatvr_hold_update(&h, 1, 3100, 3000) == 1); // once at 3 s
    CHECK(flatvr_hold_update(&h, 1, 9000, 3000) == 0); // not again while held
    CHECK(flatvr_hold_update(&h, 0, 9100, 3000) == 0);
    CHECK(flatvr_hold_update(&h, 1, 9200, 3000) == 0); // a short press after it: nothing
    CHECK(flatvr_hold_update(&h, 0, 9300, 3000) == 0);
    CHECK(flatvr_hold_update(&h, 1, 10000, 3000) == 0);
    CHECK(flatvr_hold_update(&h, 1, 13000, 3000) == 1);
}

static void testLeaveAck(void) {
    CHECK(flatvr_leave_ack("MLXR_MODE_OK leave-flat 3", 3) == 3);
    CHECK(flatvr_leave_ack("MLXR_MODE_OK leave-flat 2", 3) == 2); // a late answer to the switch before
    CHECK(flatvr_leave_ack("MLXR_MODE_OK leave-flat", 5) == 5);   // a launcher that doesn't number them
    CHECK(flatvr_leave_ack("MLXR_MODE_OK leave-flatx", 1) == -1);
    CHECK(flatvr_leave_ack("MLXR_MODE_OK leave-flat 0", 1) == -1);
    CHECK(flatvr_leave_ack("MLXR_MODE_OK leave-flat 2x", 2) == -1);
    CHECK(flatvr_leave_ack("MLXR_MODE_OK leave-flat ", 2) == -1);
    CHECK(flatvr_leave_ack("hello", 1) == -1);
    CHECK(flatvr_leave_ack(NULL, 1) == -1);
}

int main(void) {
    testPrefs();
    testLeaveAck();
    testResolve();
    testProfileStart();
    testLastUsed();
    testRuns();
    testHold();
    return checksDone("ui_flatvr");
}
