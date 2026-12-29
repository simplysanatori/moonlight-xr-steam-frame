// Moonlight XR Native, tests/m4: the launcher's state machine (app/launcher.c).
// GPLv3.
#include <string.h>

#include "check.h"
#include "launcher.h"

static int take(Launcher* l, LaunchCmdKind kind, LaunchCmd* out) {
    LaunchCmd c;
    while (launcher_take_cmd(l, &c)) {
        if (c.kind == kind) {
            if (out) *out = c;
            return 1;
        }
    }
    return 0;
}

static void hosts(Launcher* l) {
    LaunchPc pcs[3];
    memset(pcs, 0, sizeof(pcs));
    strcpy(pcs[0].name, "gaming-pc");
    pcs[0].paired = 1;
    pcs[0].canWake = 1;
    strcpy(pcs[1].name, "laptop");
    pcs[1].paired = 0;
    strcpy(pcs[2].name, "offline-pc");
    pcs[2].paired = 1;
    launcher_hosts(l, pcs, 3);
    launcher_pc_status(l, 0, UI_PC_ONLINE, 1, 0);
    launcher_pc_status(l, 1, UI_PC_ONLINE, 0, 0);
    launcher_pc_status(l, 2, UI_PC_OFFLINE, 1, 0);
}

static void apps(Launcher* l, int pc) {
    LaunchApp a[7];
    for (int i = 0; i < 7; i++) {
        snprintf(a[i].name, sizeof(a[i].name), "App %d", i);
        a[i].id = 100 + i;
    }
    launcher_apps(l, pc, a, 7, 1);
}

int main(void) {
    Launcher l;
    LaunchCmd c;
    LaunchView v;

    // The PC list first, refreshed
    launcher_init(&l);
    CHECK(l.state == LAUNCH_PCS);
    CHECK(take(&l, LCMD_REFRESH_PCS, NULL));
    hosts(&l);
    launcher_view(&l, &v);
    CHECK(v.mode == 1 && v.pcCount == 3 && v.pcs[0].state == UI_PC_ONLINE && !v.pcs[1].paired);

    // Not paired: a toast, nothing else
    launcher_press(&l, UI_HIT_LIST_ITEM, 1, 0);
    CHECK(l.state == LAUNCH_PCS && l.notice[0] != '\0' && l.ncmd == 0);
    l.notice[0] = '\0';
    // Offline without a MAC: refresh; Add PC: a toast (pairing comes later)
    launcher_press(&l, UI_HIT_LIST_ITEM, 2, 0);
    CHECK(take(&l, LCMD_REFRESH_PCS, NULL) && l.state == LAUNCH_PCS);
    launcher_press(&l, UI_HIT_BUTTON, UI_BTN_LIST_ADD, 0);
    CHECK(l.notice[0] != '\0');
    l.notice[0] = '\0';

    // Online and paired: its apps
    launcher_press(&l, UI_HIT_LIST_ITEM, 0, 0);
    CHECK(l.state == LAUNCH_APPS && l.pc == 0 && take(&l, LCMD_FETCH_APPS, &c) && c.pc == 0);
    launcher_view(&l, &v);
    CHECK(v.mode == 2 && v.loading);
    // A press while the list loads does nothing
    launcher_press(&l, UI_HIT_LIST_ITEM, 0, 0);
    CHECK(l.state == LAUNCH_APPS);
    apps(&l, 0);
    launcher_view(&l, &v);
    // the host's seven and nothing else (the VR entry that stood first was taken out)
    CHECK(v.mode == 2 && !v.loading && v.appCount == 7 && strcmp(v.pcName, "gaming-pc") == 0);
    CHECK(l.apps[0].id == 100 && strcmp(v.apps[0].name, "App 0") == 0);
    // Pages
    launcher_press(&l, UI_HIT_BUTTON, UI_BTN_LIST_PAGE_DOWN, 0);
    CHECK(l.appPage == 1);
    launcher_press(&l, UI_HIT_BUTTON, UI_BTN_LIST_PAGE_DOWN, 0);
    CHECK(l.appPage == 1);
    launcher_press(&l, UI_HIT_BUTTON, UI_BTN_LIST_PAGE_UP, 0);
    CHECK(l.appPage == 0);

    // Launch, stream, exit: the stream stops with the host's session ended,
    // and the app list comes back
    launcher_press(&l, UI_HIT_LIST_ITEM, 3, 0);
    CHECK(l.state == LAUNCH_STARTING && take(&l, LCMD_LAUNCH, &c) && c.pc == 0 && c.appId == 103 && !c.quitFirst);
    launcher_view(&l, &v);
    CHECK(v.mode == 2 && v.loading);
    launcher_stream_started(&l);
    CHECK(l.state == LAUNCH_STREAMING);
    launcher_view(&l, &v);
    CHECK(v.mode == 0);
    launcher_exit(&l);
    CHECK(l.state == LAUNCH_STOPPING && take(&l, LCMD_STOP, &c) && c.quitHost == 1);
    launcher_stream_ended(&l, 0);
    CHECK(l.state == LAUNCH_APPS && take(&l, LCMD_FETCH_APPS, NULL));
    apps(&l, 0);

    // The exit prompt's Disconnect: the stream stops but the host's session
    // stays (quitHost 0), with its own notice, and the app list comes back
    launcher_press(&l, UI_HIT_LIST_ITEM, 3, 0);
    CHECK(take(&l, LCMD_LAUNCH, &c));
    launcher_stream_started(&l);
    launcher_disconnect_bar(&l);
    CHECK(l.state == LAUNCH_STOPPING && take(&l, LCMD_STOP, &c) && c.quitHost == 0);
    CHECK(strcmp(l.notice, ui_str(UIS_NATIVE_DISCONNECTED_BAR)) == 0);
    l.notice[0] = '\0';
    launcher_stream_ended(&l, 0);
    CHECK(l.state == LAUNCH_APPS && take(&l, LCMD_FETCH_APPS, NULL));
    apps(&l, 0);
    // outside a stream it does nothing
    launcher_disconnect_bar(&l);
    CHECK(l.state == LAUNCH_APPS && l.ncmd == 0);

    // Native (lane wave3-session): the headset-off and idle disconnects leave the host's session as well,
    // each with its own notice, and do nothing outside a stream
    launcher_disconnect_doff(&l);
    launcher_disconnect_idle(&l);
    CHECK(l.state == LAUNCH_APPS && l.ncmd == 0);
    launcher_press(&l, UI_HIT_LIST_ITEM, 3, 0);
    CHECK(take(&l, LCMD_LAUNCH, &c));
    launcher_stream_started(&l);
    launcher_disconnect_doff(&l);
    CHECK(l.state == LAUNCH_STOPPING && take(&l, LCMD_STOP, &c) && c.quitHost == 0);
    CHECK(strcmp(l.notice, ui_str(UIS_NATIVE_DISCONNECTED_DOFF)) == 0);
    launcher_stream_ended(&l, 0);
    CHECK(l.state == LAUNCH_APPS && take(&l, LCMD_FETCH_APPS, NULL));
    apps(&l, 0);
    launcher_press(&l, UI_HIT_LIST_ITEM, 3, 0);
    CHECK(take(&l, LCMD_LAUNCH, &c));
    launcher_stream_started(&l);
    launcher_disconnect_idle(&l);
    CHECK(l.state == LAUNCH_STOPPING && take(&l, LCMD_STOP, &c) && c.quitHost == 0);
    CHECK(strcmp(l.notice, ui_str(UIS_NATIVE_DISCONNECTED_IDLE)) == 0);
    l.notice[0] = '\0';
    launcher_stream_ended(&l, 0);
    CHECK(l.state == LAUNCH_APPS && take(&l, LCMD_FETCH_APPS, NULL));
    apps(&l, 0);
    // the reconnecting notice takes the try and the total
    char said[160];
    snprintf(said, sizeof(said), ui_str(UIS_NATIVE_RECONNECTING), 1, 2);
    CHECK(strstr(said, "(1/2)") != NULL && strstr(said, "reconnecting") != NULL);

    // Another app running on the host is ended before a different one starts
    l.pcs[0].currentGame = 101;
    launcher_view(&l, &v);
    CHECK(v.apps[1].running && !v.apps[2].running);
    launcher_press(&l, UI_HIT_LIST_ITEM, 2, 0);
    CHECK(take(&l, LCMD_LAUNCH, &c) && c.appId == 102 && c.quitFirst == 1);
    // A launch that fails goes back to the apps, with a word why
    launcher_stream_failed(&l, NULL);
    CHECK(l.state == LAUNCH_APPS && l.notice[0] != '\0');
    l.notice[0] = '\0';
    apps(&l, 0);
    // Resuming the running one does not end it first
    launcher_press(&l, UI_HIT_LIST_ITEM, 1, 0);
    CHECK(take(&l, LCMD_LAUNCH, &c) && c.appId == 101 && c.quitFirst == 0);
    launcher_stream_started(&l);
    // The host ends the stream: back to the apps, said on the toast
    launcher_stream_ended(&l, 1);
    CHECK(l.state == LAUNCH_APPS && l.notice[0] != '\0');
    apps(&l, 0);

    // Back to the PCs, and exit from the lists quits the app
    launcher_press(&l, UI_HIT_BUTTON, UI_BTN_LIST_BACK, 0);
    CHECK(l.state == LAUNCH_PCS && l.pc == -1 && take(&l, LCMD_REFRESH_PCS, NULL));
    launcher_exit(&l);
    CHECK(l.state == LAUNCH_QUIT && take(&l, LCMD_EXIT, NULL));

    // --host/--app: straight to the app, and back to its list after
    launcher_init(&l);
    hosts(&l);
    l.state = LAUNCH_STARTING; // as main sets it before the worker looks for the PC
    CHECK(launcher_autostart(&l, 0, 105));
    CHECK(l.state == LAUNCH_STARTING && take(&l, LCMD_LAUNCH, &c) && c.appId == 105);
    launcher_stream_started(&l);
    launcher_exit(&l);
    CHECK(take(&l, LCMD_STOP, &c) && c.quitHost);
    launcher_stream_ended(&l, 0);
    CHECK(l.state == LAUNCH_APPS && l.pc == 0);

    // Native (1.6.0): Disconnect or Exit while the PC is still being looked for: no launch goes in behind the stop
    // (it started the app all the same, and an --exit-to-caller run then quit it on the PC)
    for (int quit = 0; quit < 2; quit++) {
        launcher_init(&l);
        hosts(&l);
        l.state = LAUNCH_STARTING;
        l.ncmd = 0;
        if (quit) launcher_exit(&l);
        else launcher_disconnect_bar(&l);
        CHECK(!launcher_autostart(&l, 0, 105));
        CHECK(l.state == LAUNCH_STOPPING && l.ncmd == 1);
        CHECK(launcher_take_cmd(&l, &c) && c.kind == LCMD_STOP && c.quitHost == quit);
        CHECK(!launcher_take_cmd(&l, &c));
    }

    // Native (1.6.0): the same once the app is known, before the PC is asked for it: Exit quits it on the PC where it was
    // running already, Disconnect leaves it, and neither touches another app
    for (int quit = 0; quit < 2; quit++) {
        launcher_init(&l);
        hosts(&l);
        l.state = LAUNCH_STARTING;
        l.ncmd = 0;
        CHECK(launcher_autostart(&l, 0, 105) && take(&l, LCMD_LAUNCH, &c));
        if (quit) launcher_exit(&l);
        else launcher_disconnect_bar(&l);
        CHECK(launcher_take_cmd(&l, &c) && c.kind == LCMD_STOP);
        CHECK(launcher_start_given_up(&l, 0));
        CHECK(launcher_stop_quits_unstarted(&c, 0, 105, 105) == quit);
        CHECK(!launcher_stop_quits_unstarted(&c, 0, 105, 0));    // it wasn't running
        CHECK(!launcher_stop_quits_unstarted(&c, 0, 105, 101));  // another app is
        CHECK(!launcher_stop_quits_unstarted(&c, 0, 0, 0));      // no start was given up: the stream's own stop
        CHECK(!launcher_stop_quits_unstarted(&c, 1, 105, 105));  // on another PC
    }

    // Native (1.6.0): a stream that reconnects after a drop is still LAUNCH_STREAMING: a try goes on until the user
    // leaves, by the bar, the chord, the keys or the timers
    for (int how = 0; how < 5; how++) {
        launcher_init(&l);
        hosts(&l);
        l.state = LAUNCH_STARTING;
        CHECK(launcher_autostart(&l, 0, 105) && !launcher_start_given_up(&l, 0));
        launcher_stream_started(&l);
        CHECK(l.state == LAUNCH_STREAMING && !launcher_start_given_up(&l, 1));
        if (how == 0) launcher_exit(&l);
        else if (how == 1) launcher_disconnect(&l);
        else if (how == 2) launcher_disconnect_keys(&l);
        else if (how == 3) launcher_disconnect_bar(&l);
        else launcher_disconnect_doff(&l);
        CHECK(launcher_start_given_up(&l, 1));
        CHECK(take(&l, LCMD_STOP, &c) && c.quitHost == (how == 0));
    }

    // Offline with a MAC: Wake-on-LAN
    launcher_init(&l);
    hosts(&l);
    launcher_pc_status(&l, 0, UI_PC_OFFLINE, 1, 0);
    launcher_press(&l, UI_HIT_LIST_ITEM, 0, 0);
    CHECK(take(&l, LCMD_WAKE, &c) && c.pc == 0 && l.state == LAUNCH_PCS);

    // --file: exit quits, and so does the clip ending
    launcher_init_file(&l);
    CHECK(l.state == LAUNCH_STREAMING);
    launcher_view(&l, &v);
    CHECK(v.mode == 0);
    launcher_exit(&l);
    CHECK(l.state == LAUNCH_QUIT && take(&l, LCMD_EXIT, NULL));
    // and Disconnect in file mode has nothing to keep running: it quits too
    launcher_init_file(&l);
    launcher_disconnect_bar(&l);
    CHECK(l.state == LAUNCH_QUIT && take(&l, LCMD_EXIT, NULL));

    // A full queue keeps the newest
    launcher_init(&l);
    for (int i = 0; i < 20; i++) launcher_press(&l, UI_HIT_BUTTON, UI_BTN_LIST_ADD, 0);
    CHECK(l.ncmd <= 8);

    // Native (1.3.4): Foveated rendering changed since this process made its OpenXR instance: the next stream
    // from the headset's lists starts in a fresh process; not when it is as applied, not before the instance,
    // never for the flat window (--exit-to-caller) or a file
    CHECK(launcher_wants_fresh_process(0, 1, 0, 0) && launcher_wants_fresh_process(1, 0, 0, 0));
    CHECK(!launcher_wants_fresh_process(0, 0, 0, 0) && !launcher_wants_fresh_process(1, 1, 0, 0));
    CHECK(!launcher_wants_fresh_process(-1, 1, 0, 0));
    CHECK(!launcher_wants_fresh_process(0, 1, 1, 0) && !launcher_wants_fresh_process(1, 0, 0, 1));
    {
        // its arguments: this process's, its --host and --app replaced
        char* const argv[] = { "/opt/mlxr/moonlight-xr", "--host", "gaming-pc", "--bitrate", "98000", "--app", "Desktop",
                               "--network", "auto", NULL };
        char* out[16];
        int n = launcher_fresh_argv(9, argv, "6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B", "881448767", out, 16);
        CHECK(n == 9 && out[n] == NULL);
        static const char* const WANT[] = { "/opt/mlxr/moonlight-xr", "--bitrate", "98000", "--network", "auto", "--host",
                                            "6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B", "--app", "881448767" };
        for (int i = 0; i < 9 && n == 9; i++) CHECK(strcmp(out[i], WANT[i]) == 0);
        // started from the lists with no arguments at all
        char* const bare[] = { "moonlight-xr", NULL };
        n = launcher_fresh_argv(1, bare, "PC", "7", out, 16);
        CHECK(n == 5 && !strcmp(out[1], "--host") && !strcmp(out[2], "PC") && !strcmp(out[3], "--app") && !strcmp(out[4], "7"));
        // too many for the room given
        CHECK(launcher_fresh_argv(9, argv, "PC", "7", out, 8) == -1);
        // the clipboard sync and its key on stdin stay with this process
        char* const clip[] = { "moonlight-xr", "--clipboard-sync", "--clipboard-key-stdin", "--bitrate", "50000", NULL };
        n = launcher_fresh_argv(5, clip, "PC", "7", out, 16);
        CHECK(n == 7 && !strcmp(out[1], "--bitrate") && !strcmp(out[2], "50000") && !strcmp(out[3], "--host"));
        for (int i = 0; i < n; i++) CHECK(strncmp(out[i], "--clipboard", 11) != 0);
        // 1.4.0: --start was for this process's stream; the fresh one opens in VR, where its app was picked
        char* const once[] = { "moonlight-xr", "--flat-vr", "--start", "flat", "--bitrate", "50000", NULL };
        n = launcher_fresh_argv(6, once, "PC", "7", out, 16);
        CHECK(n == 10 && !strcmp(out[1], "--flat-vr") && !strcmp(out[2], "--bitrate") && !strcmp(out[4], "--start") &&
              !strcmp(out[5], "vr") && !strcmp(out[6], "--host"));
        int starts = 0;
        for (int i = 0; i < n; i++) starts += !strcmp(out[i], "--start") || !strcmp(out[i], "flat");
        CHECK(starts == 1);
        // a run that can switch with no --start: VR too, not Start streams in (it may say Flat)
        char* const fv[] = { "moonlight-xr", "--flat-vr", NULL };
        n = launcher_fresh_argv(2, fv, "PC", "7", out, 16);
        CHECK(n == 8 && !strcmp(out[2], "--start") && !strcmp(out[3], "vr"));
        // a 1.3.4 run gets no --start
        n = launcher_fresh_argv(1, bare, "PC", "7", out, 16);
        for (int i = 0; i < n; i++) CHECK(strcmp(out[i], "--start") != 0);
    }
    return checksDone("m4 launcher");
}
