/* XML parsing of recorded serverinfo / applist / pair / launch responses, plus request building. GPLv3. */
#include "backend.h"
#include "check.h"

static char *fx(const char *name)
{
    char p[600];
    snprintf(p, sizeof p, "%s/%s", FIXTURE_DIR, name);
    char *s = slurp(p);
    if (!s) { fprintf(stderr, "missing fixture %s\n", p); exit(2); }
    return s;
}

static void test_xml(void)
{
    const char *d = "<?xml version=\"1.0\"?><root status_code=\"200\"><a>1</a><b><a>2</a><c>x &amp; y</c></b><e/></root>";
    mlxr_xml *x = mlxr_xml_parse(d, strlen(d));
    CHECK(x != NULL);
    char *a = mlxr_xml_get(x, "a");
    CHECK_EQ_STR(a, "1");                       /* first in document order */
    free(a);
    char *c = mlxr_xml_get(x, "c");
    CHECK_EQ_STR(c, "x & y");                   /* entities decoded */
    free(c);
    char *e = mlxr_xml_get(x, "e");
    CHECK_EQ_STR(e, "");                        /* empty element != missing */
    free(e);
    CHECK(mlxr_xml_get(x, "nope") == NULL);
    CHECK_EQ_INT(mlxr_xml_count(x, "a"), 2);
    int code; char msg[32];
    CHECK(mlxr_xml_status(x, &code, msg, sizeof msg));
    CHECK_EQ_INT(code, 200);
    mlxr_xml_free(x);
    CHECK(mlxr_xml_parse("", 0) == NULL);
    CHECK(mlxr_xml_parse("not xml at all", 14) == NULL);

    /* external entities are never fetched or expanded */
    const char *xxe = "<?xml version=\"1.0\"?><!DOCTYPE r [<!ENTITY x SYSTEM \"file:///etc/passwd\">]><root status_code=\"200\"><v>&x;</v></root>";
    x = mlxr_xml_parse(xxe, strlen(xxe));
    char *v = x ? mlxr_xml_get(x, "v") : NULL;
    CHECK(!v || strstr(v, "root:") == NULL);
    free(v);
    mlxr_xml_free(x);
}

static void test_serverinfo(void)
{
    mlxr_computer c;
    mlxr_error e;
    char *s = fx("serverinfo_sunshine.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    CHECK_EQ_STR(c.name, "gaming-pc");
    CHECK_EQ_STR(c.uuid, "6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B");
    CHECK(c.has_mac && c.mac[0] == 0x02 && c.mac[1] == 0xf0 && c.mac[5] == 0x10);
    CHECK_EQ_STR(c.local_ip, "192.168.1.10");
    CHECK_EQ_INT(c.http_port, 47989);
    CHECK_EQ_INT(c.https_port, 47984);
    CHECK_EQ_INT(c.external_port, 47989);
    CHECK(!c.is_nvidia);
    CHECK(c.paired);
    CHECK_EQ_INT(c.current_game, 0);
    CHECK_EQ_STR(c.state, "SUNSHINE_SERVER_FREE");
    CHECK_EQ_STR(c.app_version, "7.1.431.-1");
    CHECK_EQ_STR(c.gfe_version, "3.23.0.74");
    CHECK_EQ_INT(c.server_codec_mode_support, 0x10301);
    CHECK_EQ_INT(c.max_luma_pixels_hevc, 1869449984);
    CHECK_EQ_INT(c.n_modes, 3);
    /* sorted ascending by w*h*refresh: 720p60, 720p120, 1080p60 -> 1280*720*120 == 110.6M vs 1920*1080*60 == 124.4M */
    CHECK(c.modes[0].width == 1280 && c.modes[0].refresh_rate == 60);
    CHECK(c.modes[1].width == 1280 && c.modes[1].refresh_rate == 120);
    CHECK(c.modes[2].width == 1920);
    CHECK_EQ_INT(mlxr_parse_major_version(c.app_version), 7);
    /* Native (lane artemis-settings): plain Sunshine has none of Apollo's fields */
    CHECK(!c.vdisplay_capable && !c.vdisplay_ready);
    CHECK_EQ_INT(c.permission, -1);
    CHECK_EQ_INT(c.n_server_cmds, 0);
    CHECK(!mlxr_computer_is_apollo(&c));
    free(s);

    /* Apollo (the owner's host, 2026-10-11, read-only serverinfo; address changed, a second command added) */
    s = fx("serverinfo_apollo.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    CHECK_EQ_STR(c.app_version, "7.1.431.-1");   /* Apollo reports Sunshine's version */
    CHECK(c.vdisplay_capable && c.vdisplay_ready);
    CHECK_EQ_INT(c.permission, 118693632);
    CHECK(c.permission & MLXR_PERM_CLIPBOARD_SET);
    CHECK(c.permission & MLXR_PERM_CLIPBOARD_READ);
    CHECK(c.permission & MLXR_PERM_SERVER_CMD);
    CHECK(c.permission & MLXR_PERM_LAUNCH);
    CHECK_EQ_INT(c.n_server_cmds, 2);
    CHECK_EQ_STR(c.server_cmds[0], "Bubbles");
    CHECK_EQ_STR(c.server_cmds[1], "Sleep PC");
    CHECK(mlxr_computer_is_apollo(&c));
    free(s);

    s = fx("serverinfo_sunshine_busy.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    CHECK_EQ_INT(c.current_game, 881448767);
    CHECK(!c.has_mac);                           /* 00:00:00:00:00:00 */
    CHECK_EQ_STR(c.local_ip, "");                /* loopback dropped */
    CHECK_EQ_INT(c.external_port, 48000);
    CHECK_EQ_STR(c.external_ip, "203.0.113.7");
    CHECK(!c.paired);
    free(s);

    s = fx("serverinfo_gfe.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    CHECK(c.is_nvidia);                          /* MJOLNIR */
    CHECK_EQ_INT(c.current_game, 0);             /* currentgame ignored unless *_SERVER_BUSY */
    CHECK_EQ_INT(c.server_codec_mode_support, 1);/* absent -> H.264 only */
    CHECK_EQ_INT(c.n_modes, 0);
    free(s);

    s = fx("serverinfo_old_gfe.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 0, &c, &e));
    CHECK_EQ_STR(c.name, "UNKNOWN");
    CHECK_EQ_STR(c.gfe_version, "");
    CHECK_EQ_INT(c.current_game, 12);
    CHECK_EQ_INT(c.http_port, 47989);
    CHECK_EQ_INT(c.https_port, 47984);
    CHECK_EQ_INT(mlxr_parse_major_version(c.app_version), 5);
    free(s);

    s = fx("error_401.xml");
    CHECK_EQ_INT(mlxr_computer_parse(s, strlen(s), 47989, &c, &e), MLXR_E_HTTP);
    CHECK_EQ_INT(e.status, 401);
    CHECK(strstr(e.msg, "not authorized") != NULL);
    free(s);

    CHECK_EQ_INT(mlxr_computer_parse("<html>", 6, 47989, &c, &e), MLXR_E_XML);
    CHECK_EQ_INT(mlxr_computer_parse("<x/>", 4, 47989, &c, &e), MLXR_E_XML);   /* no <root> */
}

static void test_applist(void)
{
    mlxr_app *apps;
    size_t n;
    mlxr_error e;
    char *s = fx("applist_sunshine.xml");
    CHECK_OK(mlxr_parse_applist(s, strlen(s), &apps, &n, &e));
    CHECK_EQ_INT(n, 5);
    /* case-insensitive sort: "", Assassin's..., cuphead, Desktop, Steam */
    CHECK_EQ_STR(apps[0].name, "");
    CHECK_EQ_INT(apps[0].id, 5);                 /* <AppTitle/> -> empty, not an error */
    CHECK_EQ_STR(apps[1].name, "Assassin's Creed Origins & DLC");
    CHECK_EQ_INT(apps[1].id, 1439608285);
    CHECK(apps[1].hdr_supported);
    CHECK_EQ_STR(apps[2].name, "cuphead");
    CHECK(apps[2].app_collector_game && !apps[2].hdr_supported);
    CHECK_EQ_STR(apps[3].name, "Desktop");
    CHECK_EQ_INT(apps[3].id, 881448767);
    CHECK_EQ_STR(apps[4].name, "Steam Big Picture");
    mlxr_apps_free(apps, n);
    free(s);

    s = fx("applist_broken.xml");
    CHECK_EQ_INT(mlxr_parse_applist(s, strlen(s), &apps, &n, &e), MLXR_E_XML);
    free(s);
    CHECK_EQ_INT(mlxr_parse_applist("<root status_code=\"200\"></root>", 31, &apps, &n, &e), MLXR_OK);
    CHECK_EQ_INT(n, 0);
    mlxr_apps_free(apps, n);
}

static void test_status_and_pair_fixtures(void)
{
    mlxr_error e;
    char *s = fx("error_gfe_ffffffff.xml");
    extern mlxr_status mlxr_check_response(const char *, mlxr_error *);
    CHECK_EQ_INT(mlxr_check_response(s, &e), MLXR_E_HTTP);
    CHECK_EQ_INT(e.status, 418);                 /* GFE "Invalid" / 0xFFFFFFFF special case */
    free(s);
    s = fx("launch_error.xml");
    CHECK_EQ_INT(mlxr_check_response(s, &e), MLXR_E_HTTP);
    CHECK_EQ_INT(e.status, 400);
    free(s);
    CHECK_EQ_INT(mlxr_check_response("garbage", &e), MLXR_E_XML);

    s = fx("pair_stage1.xml");
    mlxr_xml *x = mlxr_xml_parse(s, strlen(s));
    char *p = mlxr_xml_get(x, "paired");
    CHECK_EQ_STR(p, "1");
    free(p);
    char *pc = mlxr_xml_get(x, "plaincert");
    CHECK(pc && strlen(pc) > 20);
    free(pc);
    mlxr_xml_free(x);
    free(s);

    s = fx("pair_not_paired.xml");
    x = mlxr_xml_parse(s, strlen(s));
    p = mlxr_xml_get(x, "paired");
    CHECK_EQ_STR(p, "0");
    free(p);
    CHECK(mlxr_xml_get(x, "plaincert") == NULL);
    mlxr_xml_free(x);
    free(s);

    s = fx("launch_ok.xml");
    x = mlxr_xml_parse(s, strlen(s));
    char *u = mlxr_xml_get(x, "sessionUrl0");
    CHECK_EQ_STR(u, "rtspenc://192.168.1.10:48010");
    free(u);
    mlxr_xml_free(x);
    free(s);
}

/* The fps a Match headset stream started in Flat asks for when the window says these rates, one a poll (the last one
 * again and again); *polls is how many polls the launch waited */
static int flat_match_fps(const int *hz, int n, int *polls)
{
    MlxrWindowRate w = { 0 };
    int i = 0;
    while (!mlxr_window_rate_step(&w, 1, hz[i < n ? i : n - 1]) && i < 1000) i++;
    *polls = i;
    return mlxr_fps_for_request(120, mlxr_fps_flat_display(0, w.hz, 1), 1);
}

static void test_window_rate(void)
{
    int polls = 0, hz[40] = { 0 };
    /* the usual start on the Frame: the PC found first, the window open 2.2 s later, at 90 and then at 144 */
    hz[22] = 90;
    hz[23] = 144;
    CHECK_EQ_INT(flat_match_fps(hz, 24, &polls), 144);
    CHECK_EQ_INT(polls, 26);
    hz[22] = 120;
    CHECK_EQ_INT(flat_match_fps(hz, 23, &polls), 120);
    /* open already (a reconnect): 0.3 s */
    CHECK_EQ_INT(flat_match_fps((int[]){ 144 }, 1, &polls), 144);
    CHECK_EQ_INT(polls, 3);
    /* a window that never opens: 90 after 5 s; one that can't say: 90 at once */
    CHECK_EQ_INT(flat_match_fps((int[]){ 0 }, 1, &polls), 90);
    CHECK_EQ_INT(polls, MLXR_WINDOW_RATE_OPEN_POLLS - 1);
    CHECK_EQ_INT(flat_match_fps((int[]){ -1 }, 1, &polls), 90);
    CHECK_EQ_INT(polls, 0);
    /* a rate that keeps moving: the last one, 1.5 s after the first */
    for (int i = 0; i < 40; i++) hz[i] = i % 2 ? 90 : 120;
    flat_match_fps(hz, 40, &polls);
    CHECK_EQ_INT(polls, MLXR_WINDOW_RATE_SETTLE_POLLS - 1);
    /* a rate picked: no wait, whatever the window says */
    MlxrWindowRate w = { 0 };
    CHECK_EQ_INT(mlxr_window_rate_step(&w, 0, 0), 1);
    CHECK_EQ_INT(mlxr_fps_for_request(120, mlxr_fps_flat_display(0, w.hz, 0), 0), 120);
}

/* The host is never told about more than the headset shows: the rate SteamVR reports for the
 * display (72, 90, 120 or 144), 144 at most, 90 while it is not known.
 * Native (lane refresh): the ceiling was 90. */
static void test_fps_cap(void)
{
    CHECK_EQ_INT(MLXR_FPS_CAP, 144);
    CHECK_EQ_INT(mlxr_fps_cap_for_display(0), 90);      /* not known yet: install.sh's rate */
    CHECK_EQ_INT(mlxr_fps_cap_for_display(-1), 90);
    CHECK_EQ_INT(mlxr_fps_cap_for_display(72), 72);     /* the cap follows the display */
    CHECK_EQ_INT(mlxr_fps_cap_for_display(90), 90);
    CHECK_EQ_INT(mlxr_fps_cap_for_display(120), 120);
    CHECK_EQ_INT(mlxr_fps_cap_for_display(144), 144);
    CHECK_EQ_INT(mlxr_fps_cap_for_display(165), 144);   /* the 144 ceiling */
    CHECK_EQ_INT(mlxr_fps_cap_for_display(360), 144);
    CHECK_EQ_INT(mlxr_fps_cap_for_display(5), 90);      /* nonsense is not believed */
    /* a stream started in the flat window: the rate picked, or the window's with Match headset (issue 13) */
    CHECK_EQ_INT(mlxr_fps_for_request(120, mlxr_fps_flat_display(0, 0, 0), 0), 120);
    CHECK_EQ_INT(mlxr_fps_for_request(144, mlxr_fps_flat_display(0, 90, 0), 0), 144);
    CHECK_EQ_INT(mlxr_fps_for_request(240, mlxr_fps_flat_display(0, 90, 0), 0), 144);
    CHECK_EQ_INT(mlxr_fps_for_request(60, mlxr_fps_flat_display(0, 120, 0), 0), 60);
    CHECK_EQ_INT(mlxr_fps_for_request(60, mlxr_fps_flat_display(0, 120, 1), 1), 120);
    CHECK_EQ_INT(mlxr_fps_for_request(120, mlxr_fps_flat_display(0, 0, 1), 1), 90); /* the window never said */
    CHECK_EQ_INT(mlxr_fps_for_request(144, mlxr_fps_flat_display(90, 144, 0), 0), 90); /* VR ran first and said 90 */
    CHECK_EQ_INT(mlxr_fps_clamp(360, 90), 90);
    CHECK_EQ_INT(mlxr_fps_clamp(144, 72), 72);
    CHECK_EQ_INT(mlxr_fps_clamp(144, 120), 120);
    CHECK_EQ_INT(mlxr_fps_clamp(144, 144), 144);
    CHECK_EQ_INT(mlxr_fps_clamp(60, 90), 60);           /* below the cap stays */
    CHECK_EQ_INT(mlxr_fps_clamp(360, 0), 144);          /* no cap given: the ceiling */
    CHECK_EQ_INT(mlxr_fps_clamp(360, 1000), 144);       /* a cap cannot lift the ceiling */
    /* Native (lane artemis-settings): Match headset follows the rate SteamVR reports */
    CHECK_EQ_INT(mlxr_fps_for_request(60, 90, 1), 90);   /* the display's rate, whatever --mode said */
    CHECK_EQ_INT(mlxr_fps_for_request(144, 90, 1), 90);  /* SteamVR at 90: still 90 */
    CHECK_EQ_INT(mlxr_fps_for_request(90, 72, 1), 72);   /* a 72 Hz headset */
    CHECK_EQ_INT(mlxr_fps_for_request(90, 120, 1), 120); /* SteamVR runs the app at 120 */
    CHECK_EQ_INT(mlxr_fps_for_request(90, 144, 1), 144);
    CHECK_EQ_INT(mlxr_fps_for_request(144, 0, 1), 90);   /* not known yet: 90 */
    CHECK_EQ_INT(mlxr_fps_for_request(60, 72, 0), 60);   /* a fixed rate stays */
    CHECK_EQ_INT(mlxr_fps_for_request(144, 72, 0), 72);  /* ... under the cap */
    CHECK_EQ_INT(mlxr_fps_for_request(120, 120, 0), 120);
    CHECK_EQ_INT(mlxr_fps_for_request(144, 144, 0), 144);
    CHECK_EQ_INT(mlxr_fps_for_request(144, 90, 0), 90);  /* refused above the display: its rate */
    CHECK_EQ_INT(mlxr_fps_for_request(144, 120, 0), 120);
    CHECK_EQ_INT(mlxr_fps_for_request(120, 0, 0), 90);
    /* Native (lane rate-match): a stream off the rate the headset really runs at is asked for again by the
     * launch's own rule: Match headset at the display's rate, a set rate under the display's */
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 90, 144), 144);   /* 2026-11-14 02:33: SteamVR said 90, the display ran 144 */
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 144, 90), 90);    /* and the other way */
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 90, 120), 120);
    CHECK_EQ_INT(mlxr_fps_rematch(1, 144, 120, 72), 72);
    {
        static const int hz[] = { 72, 90, 120, 144 };
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) {
                CHECK_EQ_INT(mlxr_fps_rematch(1, 90, hz[i], hz[j]), i == j ? 0 : hz[j]);
                /* a set 144 follows the display's cap whichever way it moved */
                CHECK_EQ_INT(mlxr_fps_rematch(0, 144, hz[i], hz[j]), i == j ? 0 : hz[j]);
            }
    }
    CHECK_EQ_INT(mlxr_fps_rematch(0, 144, 90, 144), 144);  /* 02:59: a set 144 capped at a stale 90, lifted */
    CHECK_EQ_INT(mlxr_fps_rematch(0, 120, 90, 144), 120);  /* a set 120 on a 144 display: 120, not more */
    CHECK_EQ_INT(mlxr_fps_rematch(0, 120, 120, 144), 0);   /* already at its own rate */
    CHECK_EQ_INT(mlxr_fps_rematch(0, 60, 60, 144), 0);     /* under the display: never changed */
    CHECK_EQ_INT(mlxr_fps_rematch(0, 60, 60, 72), 0);
    CHECK_EQ_INT(mlxr_fps_rematch(0, 144, 144, 90), 90);   /* the display really at 90: the cap holds */
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 144, 144), 0);    /* already there */
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 144, 165), 0);    /* above the ceiling: 144 is as high as it goes */
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 90, 165), 144);
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 90, 0), 0);       /* still being measured */
    CHECK_EQ_INT(mlxr_fps_rematch(0, 144, 90, 0), 0);
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 90, 5), 0);       /* nonsense is not believed */
    CHECK_EQ_INT(mlxr_fps_rematch(1, 90, 0, 144), 0);      /* no stream */
    CHECK_EQ_INT(mlxr_fps_rematch(0, 0, 90, 144), 0);      /* nothing asked for: the stream's own rate stands */

    /* Native (lane vrrate): the restart at VR's rate after a switch from Flat, once per switch */
    {
        MlxrVrRate v = { 0 };
        int why = -1;
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 144, 90, 144, &why), 0);   /* no switch: nothing */
        CHECK_EQ_INT(why, MLXR_VRRATE_IDLE);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 144, 90, 0, &why), 0);     /* still measuring: kept armed */
        CHECK_EQ_INT(why, MLXR_VRRATE_MEASURING);
        CHECK_EQ_INT(v.armed, 1);
        /* 2026-12-04 12:57:19 (s5.log): 144 picked, Flat streamed 90, VR measured 144 */
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, -1, 0, 144, 90, 144, &why), 144);
        CHECK_EQ_INT(why, MLXR_VRRATE_RESTART);
        CHECK_EQ_INT(v.armed, 0);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 144, 90, 144, &why), 0);   /* once per switch */
        CHECK_EQ_INT(why, MLXR_VRRATE_IDLE);
        mlxr_vrrate_arm(&v);                                                       /* the next switch again */
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, -1, 1, 90, 90, 120, &why), 120); /* Match headset: VR's 120 */
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, -1, 0, 120, 90, 144, &why), 120); /* a set 120: never past it */
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 90, 90, 144, &why), 0);    /* 90 picked: it allows no more */
        CHECK_EQ_INT(why, MLXR_VRRATE_MATCHES);
        CHECK_EQ_INT(v.armed, 0);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 1, 90, 90, 72, &why), 0);     /* VR slower: never down */
        CHECK_EQ_INT(why, MLXR_VRRATE_MATCHES);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 144, 144, 144, &why), 0);  /* already there */
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 0, 0, 0, 0, 144, 90, 144, &why), 0);   /* the setting off */
        CHECK_EQ_INT(why, MLXR_VRRATE_SETTING_OFF);
        CHECK_EQ_INT(v.armed, 0);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 1, 0, 0, 144, 90, 144, &why), 0);   /* custom (Apollo) rate */
        CHECK_EQ_INT(why, MLXR_VRRATE_CUSTOM);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 1, 0, 144, 90, 144, &why), 0);   /* the PC was seen ending the app */
        CHECK_EQ_INT(why, MLXR_VRRATE_HOST_ENDS);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, -1, 0, 144, 90, 144, &why), 144); /* seen keeping it: fine */
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 144, 90, 144, &why), 0);   /* nothing known of it: it may end */
        CHECK_EQ_INT(why, MLXR_VRRATE_HOST_UNKNOWN);
        CHECK_EQ_INT(v.armed, 0);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 144, 144, 144, &why), 0);  /* unknown, already there */
        CHECK_EQ_INT(why, MLXR_VRRATE_MATCHES);
        mlxr_vrrate_arm(&v);
        CHECK_EQ_INT(mlxr_vrrate_step(&v, 1, 0, 0, 0, 144, 90, 144, NULL), 0);  /* why may be NULL */
    }

    mlxr_launch_params p;
    CHECK_OK(mlxr_launch_params_init(&p));
    CHECK_EQ_INT(p.max_fps, 90);                        /* capped by default: no display known */
    char q[1024];
    p.width = 2560; p.height = 1440; p.fps = 360;
    CHECK_EQ_INT(mlxr_launch_fps(&p), 90);
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "mode=2560x1440x90&") != NULL);     /* width x height unchanged */
    p.fps = 144; p.max_fps = mlxr_fps_cap_for_display(72);
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "mode=2560x1440x72&") != NULL);
    p.fps = 144; p.max_fps = mlxr_fps_cap_for_display(120);
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "mode=2560x1440x120&") != NULL);
    p.fps = 144; p.max_fps = mlxr_fps_cap_for_display(144);
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "mode=2560x1440x144&") != NULL);
    p.fps = 60;
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "mode=2560x1440x60&") != NULL);
    p.fps = 360; p.max_fps = 360;                       /* not even a larger cap passes 144 */
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "mode=2560x1440x144&") != NULL);
}

static void test_launch_query(void)
{
    mlxr_launch_params p;
    CHECK_OK(mlxr_launch_params_init(&p));
    for (int i = 0; i < 16; i++) p.ri_key[i] = (uint8_t)(0xA0 + i);
    memset(p.ri_iv, 0, 16);
    p.ri_iv[0] = 0xFF; p.ri_iv[1] = 0x00; p.ri_iv[2] = 0x01; p.ri_iv[3] = 0x02;   /* negative as int32 */
    CHECK_EQ_INT(mlxr_launch_rikeyid(&p), (int32_t)0xFF000102);
    p.width = 2560; p.height = 1440; p.fps = 90;
    p.local_audio = true;
    p.gamepad_mask = 1;
    char q[1024];
    CHECK_OK(mlxr_launch_query(881448767, &p, q, sizeof q));
    CHECK_EQ_STR(q, "appid=881448767&mode=2560x1440x90&additionalStates=1&sops=1"
                    "&rikey=a0a1a2a3a4a5a6a7a8a9aaabacadaeaf&rikeyid=-16776958"
                    "&localAudioPlayMode=1&surroundAudioInfo=196610&remoteControllersBitmap=1&gcmap=1&gcpersist=0&corever=1");
    p.audio_configuration = MLXR_AUDIO_51;
    p.hdr = true;
    p.is_gfe = true;
    p.fps = 120;
    p.max_fps = 144;                                              /* a raised cap, to reach the GFE rule */
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "mode=2560x1440x0&") != NULL);               /* GFE: fps > 60 forced to 0 */
    CHECK(strstr(q, "&hdrMode=1&clientHdrCapVersion=0&clientHdrCapSupportedFlagsInUint32=0&clientHdrCapMetaDataId=NV_STATIC_METADATA_TYPE_1&clientHdrCapDisplayData=0x0x0x0x0x0x0x0x0x0x0&") != NULL);
    CHECK(strstr(q, "surroundAudioInfo=4128774&") != NULL);     /* (0x3F<<16)|6 */
    p.extra_query = "&corever=2";
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "&corever=2") != NULL && strstr(q, "corever=1") == NULL);
    CHECK_EQ_INT(mlxr_launch_query(1, &p, q, 20), MLXR_E_ARG);   /* truncation is an error */

    test_fps_cap();
    test_window_rate();

    /* Native (lane artemis-settings): Apollo's virtual display, scale factor, custom refresh rate */
    p.is_gfe = false;
    p.hdr = false;
    p.fps = 90;
    p.max_fps = 90;
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "scaleFactor") == NULL && strstr(q, "virtualDisplay") == NULL);  /* not asked: not sent */
    p.virtual_display = true;
    p.scale_factor = 150;
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "&mode=2560x1440x90&scaleFactor=150&virtualDisplay=1&additionalStates=1&") != NULL);
    p.virtual_display = false;
    p.scale_factor = 0;
    p.fps = 60;
    p.fps_x1000 = 59940;
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "&mode=2560x1440x59940&additionalStates") != NULL);   /* Artemis: fps*1000 */
    p.fps_x1000 = 60000;                                                    /* a whole rate stays as is */
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "&mode=2560x1440x60&") != NULL);
    p.fps = 72;
    p.max_fps = 72;                                                         /* a 72 Hz headset */
    p.fps_x1000 = 89910;
    CHECK_OK(mlxr_launch_query(1, &p, q, sizeof q));
    CHECK(strstr(q, "&mode=2560x1440x72&") != NULL);                        /* over the cap: the capped rate */
    p.fps_x1000 = 0;

    int w, h, f;
    CHECK_OK(mlxr_parse_mode("2560x1440x90", &w, &h, &f));
    CHECK(w == 2560 && h == 1440 && f == 90);
    CHECK_EQ_INT(mlxr_parse_mode("2560x1440", &w, &h, &f), MLXR_E_ARG);
    CHECK_EQ_INT(mlxr_parse_mode("1920x1080x60x", &w, &h, &f), MLXR_E_ARG);
    CHECK_EQ_INT(mlxr_parse_mode("0x0x0", &w, &h, &f), MLXR_E_ARG);
    CHECK_EQ_INT(mlxr_parse_mode(NULL, &w, &h, &f), MLXR_E_ARG);
}

/* Native (lane wave4-apollo): which hosts the Host sheet's commands and clipboard entries work on */
static void test_hostfeat(void)
{
    mlxr_error e;
    mlxr_computer c;
    int idx = -9;
    char *s = fx("serverinfo_apollo.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    free(s);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, -1), MLXR_HOSTFEAT_OK);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, 0), MLXR_HOSTFEAT_OK);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, 1), MLXR_HOSTFEAT_OK);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, 2), MLXR_HOSTFEAT_BAD_INDEX);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, -2), MLXR_HOSTFEAT_BAD_INDEX);
    CHECK_EQ_INT(mlxr_server_cmd_find(&c, "Bubbles"), 0);
    CHECK_EQ_INT(mlxr_server_cmd_find(&c, "sleep pc"), 1);   /* case-insensitive */
    CHECK_EQ_INT(mlxr_server_cmd_find(&c, "Hibernate"), -1);
    CHECK_EQ_INT(mlxr_server_cmd_find(&c, NULL), -1);
    CHECK_EQ_INT(mlxr_server_cmd_resolve(&c, "SLEEP PC", &idx), MLXR_HOSTFEAT_OK);
    CHECK_EQ_INT(idx, 1);
    CHECK_EQ_INT(mlxr_server_cmd_resolve(&c, "Hibernate", &idx), MLXR_HOSTFEAT_BAD_INDEX);
    CHECK_EQ_INT(mlxr_clipboard_gate(&c, false), MLXR_HOSTFEAT_OK);
    CHECK_EQ_INT(mlxr_clipboard_gate(&c, true), MLXR_HOSTFEAT_OK);

    /* the same Apollo with the Server Command and Clipboard Read bits taken away */
    c.permission &= ~(MLXR_PERM_SERVER_CMD | MLXR_PERM_CLIPBOARD_READ);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, -1), MLXR_HOSTFEAT_NO_PERMISSION);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, 0), MLXR_HOSTFEAT_NO_PERMISSION);
    CHECK_EQ_INT(mlxr_server_cmd_resolve(&c, "Bubbles", &idx), MLXR_HOSTFEAT_NO_PERMISSION);
    CHECK_EQ_INT(mlxr_clipboard_gate(&c, false), MLXR_HOSTFEAT_NO_PERMISSION);
    CHECK_EQ_INT(mlxr_clipboard_gate(&c, true), MLXR_HOSTFEAT_OK);

    /* permitted but nothing set up */
    s = fx("serverinfo_apollo.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    free(s);
    c.n_server_cmds = 0;
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, -1), MLXR_HOSTFEAT_NONE_CONFIGURED);

    /* an Apollo older than 0.2.0 sends commands and no <Permission>: they are enough */
    s = fx("serverinfo_apollo.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    free(s);
    c.permission = -1;
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, 0), MLXR_HOSTFEAT_OK);
    CHECK_EQ_INT(mlxr_clipboard_gate(&c, false), MLXR_HOSTFEAT_OK);   /* it has the virtual display fields */

    /* plain Sunshine: neither */
    s = fx("serverinfo_sunshine.xml");
    CHECK_OK(mlxr_computer_parse(s, strlen(s), 47989, &c, &e));
    free(s);
    CHECK_EQ_INT(mlxr_server_cmd_gate(&c, -1), MLXR_HOSTFEAT_NOT_APOLLO);
    CHECK_EQ_INT(mlxr_server_cmd_resolve(&c, "Bubbles", &idx), MLXR_HOSTFEAT_NOT_APOLLO);
    CHECK_EQ_INT(mlxr_clipboard_gate(&c, false), MLXR_HOSTFEAT_NOT_APOLLO);
    CHECK_EQ_INT(mlxr_clipboard_gate(&c, true), MLXR_HOSTFEAT_NOT_APOLLO);
    CHECK_EQ_INT(mlxr_server_cmd_gate(NULL, -1), MLXR_HOSTFEAT_NOT_APOLLO);

    CHECK_EQ_STR(mlxr_hostfeat_text(MLXR_HOSTFEAT_NOT_APOLLO), "Not supported by this host");
    CHECK_EQ_STR(mlxr_hostfeat_text(MLXR_HOSTFEAT_OK), "");
    CHECK(mlxr_hostfeat_text(MLXR_HOSTFEAT_NO_PERMISSION)[0] != 0);
    CHECK(mlxr_hostfeat_text(MLXR_HOSTFEAT_NONE_CONFIGURED)[0] != 0);
    CHECK(mlxr_hostfeat_text(MLXR_HOSTFEAT_BAD_INDEX)[0] != 0);
    CHECK_EQ_STR(mlxr_hostfeat_http_text(404), "Not supported by this host");
    CHECK(mlxr_hostfeat_http_text(401) != NULL && mlxr_hostfeat_http_text(403) != NULL);
    CHECK(mlxr_hostfeat_http_text(500) == NULL);
}

/* whose answer an address gave: the saved PC's, or another one's (with fake hosts in test_netpath.c too) */
static void test_uuid_other_pc(void)
{
    const char *saved = "6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B";
    CHECK(mlxr_uuid_other_pc(saved, "0A7B6C5D-3B4D-4E5F-8A9B-0C1D2E3F4A5B"));
    CHECK(!mlxr_uuid_other_pc(saved, saved));
    CHECK(!mlxr_uuid_other_pc(saved, "6e1f0c2a-3b4d-4e5f-8a9b-0c1d2e3f4a5b"));   /* its own, whatever the case */
    /* no uuid on one side says nothing: taken as the saved PC */
    CHECK(!mlxr_uuid_other_pc("", saved) && !mlxr_uuid_other_pc(NULL, saved));
    CHECK(!mlxr_uuid_other_pc(saved, "") && !mlxr_uuid_other_pc(saved, NULL));
}

int main(void)
{
    test_uuid_other_pc();
    test_hostfeat();
    test_xml();
    test_serverinfo();
    test_applist();
    test_status_and_pair_fixtures();
    test_launch_query();
    TEST_DONE();
}
