// Panels: every panel and tab renders inside its buffer (guard bytes, and ASan in the _asan build), hit
// regions are inside the panel and agree with xr_layout, every settings row is present.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "flat_ui.h"
#include "panels.h"
#include "xr_kbfull.h"
#include "xr_layout.h"
#include "xr_padmouse.h"
#include "text.h"

#define GUARD 256

typedef struct {
    uint8_t* base;
    uint8_t* px;
    int w, h;
    size_t size;
} Guarded;

static Guarded guarded(int w, int h) {
    Guarded g;
    g.w = w;
    g.h = h;
    g.size = (size_t)w * h * 4;
    g.base = malloc(g.size + 2 * GUARD);
    memset(g.base, 0xA5, g.size + 2 * GUARD);
    g.px = g.base + GUARD;
    memset(g.px, 0, g.size);
    return g;
}

static int guard_ok(const Guarded* g) {
    for (int i = 0; i < GUARD; i++) {
        if (g->base[i] != 0xA5 || g->px[g->size + i] != 0xA5) return 0;
    }
    return 1;
}

static int ink_pixels(const Guarded* g) {
    int n = 0;
    for (size_t i = 3; i < g->size; i += 4) n += g->px[i] > 0;
    return n;
}

static int premultiplied_ok(const Guarded* g) {
    for (size_t i = 0; i < g->size; i += 4) {
        if (g->px[i] > g->px[i + 3] || g->px[i + 1] > g->px[i + 3] || g->px[i + 2] > g->px[i + 3]) return 0;
    }
    return 1;
}

static UiHits hits;

static void draw(UiPanelId id, const UiView* v, float scale, Guarded* g) {
    int w, h;
    ui_panel_native_size(id, &w, &h);
    *g = guarded((int)(w * scale + 0.5f), (int)(h * scale + 0.5f));
    UiCanvas cv;
    ui_cv_init(&cv, g->px, g->w, g->h);
    ui_draw_panel(id, &cv, v, &hits);
}

static void check_hits_inside(const char* what) {
    (void)what;
    CHECK(hits.count > 0 && hits.count <= UI_MAX_HITS);
    for (int i = 0; i < hits.count; i++) {
        const UiHit* h = &hits.hit[i];
        CHECK(h->u0 >= 0.0f && h->v0 >= 0.0f && h->u1 <= 1.0f && h->v1 <= 1.0f);
        CHECK(h->u1 > h->u0 && h->v1 > h->v0);
        CHECK(h->kind != UI_HIT_NONE);
    }
}

// Native (lane a11y-2): the Accessibility tab. The footer says what the row under the pointer does
// (the dot's row, a cell's row through the hover, or a hint while nothing is pointed at), Eyes is
// always on the pointer row and dimmed alone where the runtime offers no eye gaze, and Dot size is
// a track with its readout
#define ACCESS_TEXTS 96
static char access_texts[ACCESS_TEXTS][160];
static int access_ntexts;

static void access_on_text(const UiTextTraceEvent* e, void* user) {
    (void)user;
    if (e->kind != UI_TEXT_TRACE_DRAW || access_ntexts >= ACCESS_TEXTS) return;
    int n = e->len < 159 ? e->len : 159;
    memcpy(access_texts[access_ntexts], e->text, (size_t)n);
    access_texts[access_ntexts][n] = 0;
    access_ntexts++;
}

static int drawn_on(UiPanelId panel, const UiView* v, const char* text) {
    Guarded g;
    access_ntexts = 0;
    ui_text_set_trace(access_on_text, NULL);
    draw(panel, v, 1.0f, &g);
    ui_text_set_trace(NULL, NULL);
    CHECK(guard_ok(&g));
    free(g.base);
    for (int i = 0; i < access_ntexts; i++) {
        if (strcmp(access_texts[i], text) == 0) return 1;
    }
    // a sentence wrapped onto two lines (or three, lane a11y-final): the lines one after the other,
    // joined where they broke
    for (int i = 0; i + 1 < access_ntexts; i++) {
        char two[330], three[500];
        snprintf(two, sizeof two, "%s %s", access_texts[i], access_texts[i + 1]);
        if (strcmp(two, text) == 0) return 1;
        if (i + 2 < access_ntexts) {
            snprintf(three, sizeof three, "%s %s", two, access_texts[i + 2]);
            if (strcmp(three, text) == 0) return 1;
        }
    }
    return 0;
}

static int access_drawn(const UiView* v, const char* text) { return drawn_on(UI_PANEL_COG, v, text); }

static const UiHit* access_hit(int kind, int a, int b) {
    for (int i = 0; i < hits.count; i++) {
        if (hits.hit[i].kind == kind && hits.hit[i].a == a && hits.hit[i].b == b) return &hits.hit[i];
    }
    return NULL;
}

static void test_access_tab(void) {
    Settings s;
    settings_defaults(&s);
    s.pointer_source = POINTER_SOURCE_HEAD;
    s.assist_dot_size = 175;
    UiView v;
    ui_view_init(&v, &s);
    v.cog_tab = COG_TAB_ACCESS;
    v.access_eyes = ACCESS_EYES_WAITING;
    static const UiStr DESC[COG_ACCESS_ROW_COUNT] = { UIS_ACCESS_DESC_POINTER, UIS_ACCESS_DESC_DWELL,
                                                      UIS_ACCESS_DESC_DWELL_STYLE, UIS_ACCESS_DESC_DOT,
                                                      UIS_ACCESS_DESC_EYE_CAL };
    // nothing pointed at: the hint, and no row's sentence
    CHECK(access_drawn(&v, ui_str(UIS_ACCESS_DESC_NONE)));
    for (int row = 0; row < COG_ACCESS_ROW_COUNT; row++) CHECK(!access_drawn(&v, ui_str(DESC[row])));
    // the footer follows the row under the pointer
    for (int row = 0; row < COG_ACCESS_ROW_COUNT; row++) {
        v.access_row = row;
        CHECK(access_drawn(&v, ui_str(DESC[row])));
        CHECK(!access_drawn(&v, ui_str(UIS_ACCESS_DESC_NONE)));
        CHECK(!access_drawn(&v, ui_str(DESC[(row + 1) % COG_ACCESS_ROW_COUNT])));
    }
    // or the cell under it, when the view has only the hover
    v.access_row = -1;
    v.hover.kind = UI_HIT_CELL;
    v.hover.a = COG_ACCESS_ROW_DWELL;
    v.hover.b = 2;
    CHECK(access_drawn(&v, ui_str(UIS_ACCESS_DESC_DWELL)));
    v.hover.kind = UI_HIT_NONE;
    // the instructions stay, the readout says the dot's percent
    CHECK(access_drawn(&v, "175%"));
    CHECK(access_drawn(&v, ui_str(UIS_EYES_WAITING)));
    // Eyes is there and takes a press where eye gaze is offered, before any has arrived
    const UiHit* eyes = access_hit(UI_HIT_CELL, COG_ACCESS_ROW_POINTER, 2);
    CHECK(eyes != NULL && eyes->enabled);
    CHECK(access_drawn(&v, ui_str(UIS_CELL_EYES)));
    // lane a11y-final: marked experimental, in the cell and in the pointer row's sentence, which also
    // says how to get the controllers back; the instructions say it too
    CHECK(access_drawn(&v, ui_str(UIS_CELL_EYES_EXPERIMENTAL)));
    CHECK(strstr(ui_str(UIS_ACCESS_DESC_POINTER), "experimental") != NULL);
    CHECK(strstr(ui_str(UIS_ACCESS_DESC_POINTER), "jitters") != NULL);
    CHECK(strstr(ui_str(UIS_ACCESS_DESC_POINTER), "Hold right Menu and right grip") != NULL);
    CHECK(strstr(ui_str(UIS_ACCESS_HELP), "hold right Menu and right grip") != NULL);
    CHECK(access_drawn(&v, ui_str(UIS_ACCESS_HELP)) || access_drawn(&v, "Head: The dot follows the middle of your view, and either trigger clicks."));
    // lane a11y-final: no headset button row (a future feature); lane eye-calibration: five rows, the
    // calibration's last, nothing under it
    CHECK(COG_ACCESS_ROW_COUNT == 5 && access_hit(UI_HIT_CELL, COG_ACCESS_ROW_COUNT, 0) == NULL);
    // the Dot size track: step buttons and run, live with the head pointing
    const UiHit* run = access_hit(UI_HIT_TRACK_RUN, COG_ACCESS_ROW_DOT, 0);
    CHECK(run != NULL && run->enabled && access_hit(UI_HIT_TRACK_UP, COG_ACCESS_ROW_DOT, 0) != NULL);
    // no eye gaze offered: Eyes is drawn, dimmed and dead, and the line says why
    v.access_eyes = ACCESS_EYES_UNAVAILABLE;
    CHECK(access_drawn(&v, ui_str(UIS_CELL_EYES)));
    CHECK(access_drawn(&v, ui_str(UIS_EYES_UNAVAILABLE)));
    eyes = access_hit(UI_HIT_CELL, COG_ACCESS_ROW_POINTER, 2);
    CHECK(eyes != NULL && !eyes->enabled);
    CHECK(access_hit(UI_HIT_CELL, COG_ACCESS_ROW_POINTER, 1)->enabled);
    // ... unless Eyes is the setting already
    s.pointer_source = POINTER_SOURCE_GAZE;
    access_drawn(&v, "");
    CHECK(access_hit(UI_HIT_CELL, COG_ACCESS_ROW_POINTER, 2)->enabled);
    // the controllers pointing: the dwell and the dot are greyed, with no readout
    s.pointer_source = POINTER_SOURCE_CONTROLLER;
    CHECK(!access_drawn(&v, "175%"));
    run = access_hit(UI_HIT_TRACK_RUN, COG_ACCESS_ROW_DOT, 0);
    CHECK(run != NULL && !run->enabled);
    v.access_row = COG_ACCESS_ROW_DOT;
    CHECK(access_drawn(&v, ui_str(UIS_ACCESS_DESC_DOT)));
    // lane radial-dwell: the dwell's style, Simple and Radial menu, live with the head pointing and
    // greyed with the controllers
    s.pointer_source = POINTER_SOURCE_HEAD;
    v.access_row = COG_ACCESS_ROW_STYLE;
    CHECK(access_drawn(&v, ui_str(UIS_ROW_DWELL_STYLE)) && access_drawn(&v, ui_str(UIS_CELL_DWELL_SIMPLE)));
    CHECK(access_drawn(&v, ui_str(UIS_CELL_DWELL_RADIAL)));
    CHECK(access_hit(UI_HIT_CELL, COG_ACCESS_ROW_STYLE, 1) != NULL && access_hit(UI_HIT_CELL, COG_ACCESS_ROW_STYLE, 1)->enabled);
    s.pointer_source = POINTER_SOURCE_CONTROLLER;
    CHECK(access_drawn(&v, ui_str(UIS_ACCESS_DESC_DWELL_STYLE)) && access_drawn(&v, ui_str(UIS_NEEDS_HEAD_POINTER)));
    CHECK(!access_hit(UI_HIT_CELL, COG_ACCESS_ROW_STYLE, 1)->enabled);
}

// Native (lane eye-calibration): the Eye calibration row. Without eye gaze it says why in place of its
// cells, which take no press, and the eye line under the rows is not said twice; with it, Start, and
// Reset only with a calibration stored; under the row's name what config.ini holds or how the last
// run failed; and while a run is up, the panel is the run's label alone
static void test_eyecal_row(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    v.cog_tab = COG_TAB_ACCESS;
    v.access_eyes = ACCESS_EYES_WAITING;
    CHECK(access_drawn(&v, ui_str(UIS_ROW_EYE_CAL)));
    CHECK(access_drawn(&v, ui_str(UIS_EYES_WAITING)));
    int said = 0;
    for (int i = 0; i < access_ntexts; i++) said += strcmp(access_texts[i], ui_str(UIS_EYES_WAITING)) == 0;
    CHECK(said == 1);
    CHECK(!access_drawn(&v, ui_str(UIS_CELL_EYE_CAL_START)));
    const UiHit* start = access_hit(UI_HIT_CELL, COG_ACCESS_ROW_EYECAL, COG_ACCESS_EYECAL_START);
    CHECK(start != NULL && !start->enabled);
    // the eyes reach the app
    v.access_eyes = ACCESS_EYES_READY;
    CHECK(access_drawn(&v, ui_str(UIS_EYES_READY)) && access_drawn(&v, ui_str(UIS_EYE_CAL_NONE)));
    CHECK(access_drawn(&v, ui_str(UIS_CELL_EYE_CAL_START)) && access_drawn(&v, ui_str(UIS_RESET)));
    start = access_hit(UI_HIT_CELL, COG_ACCESS_ROW_EYECAL, COG_ACCESS_EYECAL_START);
    const UiHit* reset = access_hit(UI_HIT_CELL, COG_ACCESS_ROW_EYECAL, COG_ACCESS_EYECAL_RESET);
    CHECK(start != NULL && start->enabled && reset != NULL && !reset->enabled);
    // with the pointer on the controllers too
    CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER);
    // stored
    snprintf(s.eye_calibration, sizeof s.eye_calibration, "1 a 1.200 0.300 -0.100 -0.800 0.000 0.200 0.94 2.61 1.70 4.90");
    CHECK(access_drawn(&v, "Calibrated: 0.9\u00b0 average"));
    reset = access_hit(UI_HIT_CELL, COG_ACCESS_ROW_EYECAL, COG_ACCESS_EYECAL_RESET);
    CHECK(reset != NULL && reset->enabled);
    // a run that failed says why, the old one still stored
    v.access_cal = EYECAL_FAIL_GAIN;
    CHECK(access_drawn(&v, ui_str(UIS_EYE_CAL_FAIL_GAIN)) && !access_drawn(&v, "Calibrated: 0.9\u00b0 average"));
    v.access_cal = EYECAL_FAIL_FEW;
    CHECK(access_drawn(&v, ui_str(UIS_EYE_CAL_FAIL_FEW)));
    v.access_cal = EYECAL_FAIL_EXTREME;
    CHECK(access_drawn(&v, ui_str(UIS_EYE_CAL_FAIL_EXTREME)));
    v.access_cal = EYECAL_OK;
    CHECK(access_drawn(&v, "Calibrated: 0.9\u00b0 average"));
    // the footer
    v.access_row = COG_ACCESS_ROW_EYECAL;
    CHECK(access_drawn(&v, ui_str(UIS_ACCESS_DESC_EYE_CAL)));
    v.access_row = -1;
    // a run up: its label, nothing of the tab and nothing to press
    v.eyecal_step = 3;
    CHECK(access_drawn(&v, ui_str(UIS_EYE_CAL_LOOK)) && access_drawn(&v, "3 / 12") && access_drawn(&v, ui_str(UIS_EYE_CAL_CANCEL)));
    CHECK(!access_drawn(&v, ui_str(UIS_TAB_ACCESS)) && !access_drawn(&v, ui_str(UIS_ROW_EYE_CAL)));
    CHECK(hits.count == 0);
}

// Every pixel of a panel is within its buffer at every scale, and the output is sane
static void test_all_panels_scales(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    v.version = "1.2.3";
    v.commit = "abcdef0";
    v.log_path = "/tmp/moonlight.log";
    static const float SCALES[] = { 0.5f, 0.75f, 1.0f, 1.5f, 0.31f };
    for (int id = 0; id < UI_PANEL_COUNT; id++) {
        if (id == UI_PANEL_REPORT || id == UI_PANEL_TOAST || id == UI_PANEL_CLOCK || id == UI_PANEL_PC_LIST ||
            id == UI_PANEL_APP_LIST) continue;
        for (size_t k = 0; k < sizeof SCALES / sizeof SCALES[0]; k++) {
            Guarded g;
            draw((UiPanelId)id, &v, SCALES[k], &g);
            CHECK(guard_ok(&g));
            CHECK(ink_pixels(&g) > g.w * g.h / 40);
            CHECK(premultiplied_ok(&g));
            free(g.base);
        }
    }
    // the corners of a sheet are transparent (a rounded sheet), the middle is not
    Guarded g;
    draw(UI_PANEL_COG, &v, 1.0f, &g);
    CHECK(g.px[3] == 0);
    CHECK(g.px[(((size_t)g.h / 2) * g.w + 5) * 4 + 3] > 200);
    free(g.base);
    // tiny canvases do not crash
    for (int id = 0; id < UI_PANEL_COUNT; id++) {
        if (id == UI_PANEL_REPORT || id == UI_PANEL_TOAST || id == UI_PANEL_CLOCK || id == UI_PANEL_PC_LIST || id == UI_PANEL_APP_LIST) continue;
        Guarded t = guarded(7, 5);
        UiCanvas cv;
        ui_cv_init(&cv, t.px, 7, 5);
        ui_draw_panel((UiPanelId)id, &cv, &v, &hits);
        CHECK(guard_ok(&t));
        free(t.base);
    }
}

static void test_cog_rows_present(void) {
    Settings s;
    settings_defaults(&s);
    s.head_locked = 1;
    UiView v;
    ui_view_init(&v, &s);
    // Screen tab
    v.cog_tab = COG_TAB_SCREEN;
    Guarded g;
    draw(UI_PANEL_COG, &v, 1.0f, &g);
    check_hits_inside("screen");
    // The four rows of cells under the tracks: Desk, Couch, Cinema and Bring
    // here; Off, On and Follow; Off, On and Forget; Off and On
    for (int row = COG_SCREEN_TRACK_ROWS; row < COG_SCREEN_ROW_COUNT; row++) {
        int cells = cogRowCells(COG_TAB_SCREEN, row);
        CHECK(!cogRowIsTrack(COG_TAB_SCREEN, row));
        CHECK(cells == (row == COG_SCREEN_ROW_PRESET ? 4 : row == COG_SCREEN_ROW_LOCK || row == COG_SCREEN_ROW_VR_RATE || row == COG_SCREEN_ROW_PER_APP_LOOK ? 2 : 3));
        for (int cell = 0; cell < cells; cell++) {
            int i = ui_hits_find(&hits, UI_HIT_CELL, row, cell);
            CHECK(i >= 0 && hits.hit[i].enabled);
            CHECK(ui_hits_find(&hits, UI_HIT_TRACK_RUN, row, -1) < 0);
        }
        CHECK(ui_hits_find(&hits, UI_HIT_CELL, row, cells) < 0);
    }
    for (int row = 0; row < COG_SCREEN_TRACK_ROWS; row++) {
        CHECK(ui_hits_find(&hits, UI_HIT_TRACK_DOWN, row, -1) >= 0);
        CHECK(ui_hits_find(&hits, UI_HIT_TRACK_RUN, row, -1) >= 0);
        CHECK(ui_hits_find(&hits, UI_HIT_TRACK_UP, row, -1) >= 0);
        // the row's band is where xr_layout says it is
        int i = ui_hits_find(&hits, UI_HIT_TRACK_RUN, row, -1);
        CHECK_NEAR((hits.hit[i].v0 + hits.hit[i].v1) * 0.5f, cogRowV(COG_TAB_SCREEN, row), 1e-5);
        CHECK_NEAR((hits.hit[i].v1 - hits.hit[i].v0) * 0.5f, cogRowHalf(COG_TAB_SCREEN), 1e-5);
    }
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_RESET, -1) >= 0);
    for (int tab = 0; tab < COG_TAB_COUNT; tab++) CHECK(ui_hits_find(&hits, UI_HIT_TAB, tab, -1) >= 0);
    free(g.base);

    // The Room, Display and Controls tabs: every track its three parts, every
    // row of cells its cells, all live but the Room tab's last three (only in a
    // room); Stats has four cells (Off and the three styles)
    static const int TABS[3] = { COG_TAB_ROOM, COG_TAB_PICTURE, COG_TAB_CONTROLS };
    for (int t = 0; t < 3; t++) {
        int tab = TABS[t];
        v.cog_tab = tab;
        draw(UI_PANEL_COG, &v, 1.0f, &g);
        check_hits_inside("room, display, controls");
        for (int row = 0; row < cogTabRowCount(tab); row++) {
            int live = (tab != COG_TAB_ROOM || row < COG_ROOM_ROW_BRIGHTNESS || row == COG_ROOM_ROW_PASSWIN)
                    // native (lane hdr10): HDR's tracks only with HDR on (off here)
                    && (tab != COG_TAB_PICTURE || row < COG_PICTURE_ROW_HDR_WHITE || row > COG_PICTURE_ROW_HDR_SATURATION)
                    // native (lane screens-160): the split only with the head lock off (on here)
                    && (tab != COG_TAB_PICTURE || row != COG_PICTURE_ROW_SPLIT);
            CHECK(ui_cog_row_live(&v, tab, row) == live);
            if (cogRowIsTrack(tab, row)) {
                int i = ui_hits_find(&hits, UI_HIT_TRACK_RUN, row, -1);
                CHECK(i >= 0 && hits.hit[i].enabled == live);
                if (i >= 0) CHECK_NEAR((hits.hit[i].v0 + hits.hit[i].v1) * 0.5f, cogRowV(tab, row), 1e-5);
                CHECK(ui_hits_find(&hits, UI_HIT_TRACK_DOWN, row, -1) >= 0 && ui_hits_find(&hits, UI_HIT_TRACK_UP, row, -1) >= 0);
                CHECK(ui_hits_find(&hits, UI_HIT_CELL, row, -1) < 0);
                continue;
            }
            int cells = cogRowCells(tab, row);
            CHECK(cells >= 2);
            for (int c = 0; c < cells; c++) {
                int i = ui_hits_find(&hits, UI_HIT_CELL, row, c);
                CHECK(i >= 0 && hits.hit[i].enabled == live);
            }
            CHECK(ui_hits_find(&hits, UI_HIT_CELL, row, cells) < 0);
        }
        int reset = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_RESET, -1);
        CHECK(tab == COG_TAB_CONTROLS ? reset < 0 : reset >= 0 && hits.hit[reset].enabled);
        for (int x = 0; x < COG_TAB_COUNT; x++) CHECK(ui_hits_find(&hits, UI_HIT_TAB, x, -1) >= 0);
        free(g.base);
    }
    CHECK(cogRowCells(COG_TAB_PICTURE, COG_PICTURE_ROW_STATS) == 5);
    // Native (lane screens-160): Split screen's cells are live with nothing in its way, and while it shows the Screen
    // tab's Preset is not (lane splitcurve-160: Curve is, the selected screen's)
    s.head_locked = 0;
    v.session.stereo_on = 0;
    for (int split = 0; split < COG_SPLIT_CELLS; split++) {
        s.screen_split = split;
        v.cog_tab = COG_TAB_PICTURE;
        draw(UI_PANEL_COG, &v, 1.0f, &g);
        for (int c = 0; c < COG_SPLIT_CELLS; c++) {
            int i = ui_hits_find(&hits, UI_HIT_CELL, COG_PICTURE_ROW_SPLIT, c);
            CHECK(i >= 0 && hits.hit[i].enabled);
        }
        CHECK(ui_cog_option_cell(&v, COG_OPTION_SPLIT) == split);
        free(g.base);
        CHECK(ui_cog_row_live(&v, COG_TAB_SCREEN, COG_SCREEN_ROW_PRESET) == !split);
        CHECK(ui_cog_row_live(&v, COG_TAB_SCREEN, COG_SLIDER_CURVE) == v.curve_ok);
        CHECK(ui_cog_row_live(&v, COG_TAB_SCREEN, COG_SLIDER_SIZE));
    }
    CHECK(strcmp(ui_str(UIS_ROW_SPLIT), "Split screen") == 0);
    s.screen_split = 0;
    s.head_locked = 1;
    CHECK(cogRowCells(COG_TAB_PICTURE, COG_PICTURE_ROW_STATS_POS) == 4);
    CHECK(cogRowCells(COG_TAB_PICTURE, COG_PICTURE_ROW_FOVEATED) == 2);
    CHECK(strcmp(ui_str(UIS_ROW_FOVEATED), "Foveated rendering") == 0);
    CHECK(strcmp(ui_str(UIS_STATS_FULL), "Full") == 0 && strcmp(ui_str(UIS_STATS_COMPACT), "Compact") == 0
          && strcmp(ui_str(UIS_STATS_MINIMAL), "Minimal") == 0 && strcmp(ui_str(UIS_STATS_GRAPHS), "Graphs") == 0);
    CHECK(strcmp(ui_str(UIS_ROW_BACKGROUND), "Background dim") == 0 && strcmp(ui_str(UIS_ROW_ROOM_BRIGHTNESS), "Room brightness") == 0);
    CHECK(strcmp(ui_str(UIS_REPORT_TITLE), "Report a Problem") == 0 && strcmp(ui_str(UIS_HOST_TITLE), "PC Keys") == 0);
    {
        // native (1.3.4): in passthrough before its sheet's I Understand, Show controllers is greyed with
        // "off in passthrough" and still takes a press (it asks); the glow's row shows Off
        UiView vp = v;
        Settings sp = *v.settings;
        sp.glow = 1;
        vp.settings = &sp;
        for (int t = 0; t < 2; t++) {
            vp.cog_tab = t ? COG_TAB_CONTROLS : COG_TAB_ROOM;
            vp.pt_hides = 0;
            Guarded gp0, gp;
            draw(UI_PANEL_COG, &vp, 1.0f, &gp0);
            vp.pt_hides = UI_PT_HIDES_CONTROLLERS | UI_PT_HIDES_GLOW;
            draw(UI_PANEL_COG, &vp, 1.0f, &gp);
            check_hits_inside("passthrough");
            CHECK(memcmp(gp0.px, gp.px, gp.size) != 0);
            for (int c = 0; t && c < COG_CONTROLLERS_CELLS; c++) {
                int i = ui_hits_find(&hits, UI_HIT_CELL, COG_CONTROLS_ROW_MODELS, c);
                CHECK(i >= 0 && hits.hit[i].enabled);
            }
            free(gp0.base);
            free(gp.base);
        }
        CHECK(ui_cog_option_cell(&vp, COG_OPTION_AMBILIGHT) == 0);
        vp.pt_hides = 0;
        CHECK(ui_cog_option_cell(&vp, COG_OPTION_AMBILIGHT) == 1);
        CHECK(strcmp(ui_str(UIS_OFF_IN_PASSTHROUGH), "off in passthrough") == 0);
    }
    {
        // native (1.3.4): the light gun sets the pointer's two rows: greyed with why, no press
        UiView vg = v;
        vg.cog_tab = COG_TAB_CONTROLS;
        vg.gun = 1;
        draw(UI_PANEL_COG, &vg, 1.0f, &g);
        for (int row = 0; row < COG_CONTROLS_ROW_COUNT; row++) {
            if (cogRowIsTrack(COG_TAB_CONTROLS, row)) continue;
            int i = ui_hits_find(&hits, UI_HIT_CELL, row, 0);
            CHECK(i >= 0 && hits.hit[i].enabled == (row != COG_CONTROLS_ROW_SLEEP && row != COG_CONTROLS_ROW_STEADY));
        }
        free(g.base);
        // and head aim's three without the head lock, or in a room
        Settings sw = *v.settings;
        sw.head_locked = 0;
        vg.settings = &sw;
        vg.gun = 0;
        for (int room = 0; room < 2; room++) {
            sw.head_locked = room;
            vg.room_env = room ? ENV_ID_HOME_THEATER : -1;
            draw(UI_PANEL_COG, &vg, 1.0f, &g);
            for (int c = 0; c < 2; c++) {
                int i = ui_hits_find(&hits, UI_HIT_CELL, COG_CONTROLS_ROW_HEAD_AIM, c);
                CHECK(i >= 0 && !hits.hit[i].enabled);
            }
            for (int row = COG_CONTROLS_ROW_AIM_SENSITIVITY; row <= COG_CONTROLS_ROW_AIM_DEADZONE; row++) {
                int i = ui_hits_find(&hits, UI_HIT_TRACK_RUN, row, -1);
                CHECK(i >= 0 && !hits.hit[i].enabled);
            }
            free(g.base);
        }
    }

    // 3D tab
    v.cog_tab = COG_TAB_3D;
    draw(UI_PANEL_COG, &v, 1.0f, &g);
    check_hits_inside("3d");
    for (int c = 0; c < COG_PRESET_CELLS; c++) CHECK(ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_PRESET, c) >= 0);
    CHECK(ui_hits_find(&hits, UI_HIT_TRACK_RUN, COG_ROW3D_SEPARATION, -1) >= 0);
    CHECK(ui_hits_find(&hits, UI_HIT_TRACK_RUN, COG_ROW3D_CONVERGENCE, -1) >= 0);
    for (int c = 0; c < COG_STEREO_CELLS; c++) CHECK(ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SWITCH, c) >= 0);
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_RESET, -1) >= 0);
    // native (PLAN 4.3): the 3D source row, Depth model, SBS and Top-bottom, live
    CHECK(cogRowCells(COG_TAB_3D, COG_ROW3D_SOURCE) == COG_SOURCE_CELLS);
    CHECK(!cogRowIsTrack(COG_TAB_3D, COG_ROW3D_SOURCE));
    for (int c = 0; c < COG_SOURCE_CELLS; c++) {
        int i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SOURCE, c);
        CHECK(i >= 0 && hits.hit[i].enabled);
    }
    CHECK(ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SOURCE, COG_SOURCE_CELLS) < 0);
    // native (lane wave3-tidy): the depth model's five tracks (Edge, Depth
    // detail, Depth shape, Motion reset, Eye balance), live with the depth
    // model as the source
    CHECK(COG_ROW3D_COUNT == 13 && COG_ROW3D_BALANCE == 10);
    for (int row = COG_ROW3D_EDGE; row <= COG_ROW3D_BALANCE; row++) {
        CHECK(cogRowIsTrack(COG_TAB_3D, row));
        CHECK(ui_cog_row_live(&v, COG_TAB_3D, row));
        int i = ui_hits_find(&hits, UI_HIT_TRACK_RUN, row, -1);
        CHECK(i >= 0 && hits.hit[i].enabled);
        CHECK(ui_hits_find(&hits, UI_HIT_TRACK_DOWN, row, 0) >= 0);
        CHECK(ui_hits_find(&hits, UI_HIT_TRACK_UP, row, 0) >= 0);
        if (i >= 0) CHECK_NEAR((hits.hit[i].v0 + hits.hit[i].v1) * 0.5f, cogRowV(COG_TAB_3D, row), 1e-5);
    }
    // native (1.3.3, issue #6): the depth model, three cells (ZipDepth
    // Light, ZipDepth Full, EdgePad), live with the depth model, Full ringed by default
    CHECK(cogRowCells(COG_TAB_3D, COG_ROW3D_MODEL) == COG_MODEL_CELLS && COG_MODEL_CELLS == 3);
    CHECK(!cogRowIsTrack(COG_TAB_3D, COG_ROW3D_MODEL));
    CHECK(ui_cog_row_live(&v, COG_TAB_3D, COG_ROW3D_MODEL));
    for (int c = 0; c < COG_MODEL_CELLS; c++) {
        int i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_MODEL, c);
        CHECK(i >= 0 && hits.hit[i].enabled);
        if (i >= 0) {
            CHECK_NEAR((hits.hit[i].v0 + hits.hit[i].v1) * 0.5f, cogRowV(COG_TAB_3D, COG_ROW3D_MODEL), 1e-5);
            // each cell a third of the track, Light on the left (the pointer's cogCellAt splits it the same way)
            CHECK_NEAR(hits.hit[i].u0, COG_TRACK_L + (COG_TRACK_R - COG_TRACK_L) * c / 3.0f, 1e-5);
            CHECK_NEAR(hits.hit[i].u1, COG_TRACK_L + (COG_TRACK_R - COG_TRACK_L) * (c + 1) / 3.0f, 1e-5);
        }
    }
    CHECK(ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_MODEL, COG_MODEL_CELLS) < 0);
    CHECK(cogRowV(COG_TAB_3D, COG_ROW3D_COUNT - 1) + cogRowHalf(COG_TAB_3D) < COG_RESET_T);
    {
        // Light in the file rings the other cell: the art differs
        Settings sl = *v.settings;
        sl.depth_source = DEPTH_SOURCE_LIGHT;
        UiView vl = v;
        vl.settings = &sl;
        Guarded gl;
        draw(UI_PANEL_COG, &vl, 1.0f, &gl);
        check_hits_inside("3d light");
        CHECK(memcmp(g.px, gl.px, g.size) != 0);
        // and EdgePad the third
        Settings se = *v.settings;
        se.depth_source = DEPTH_SOURCE_EDGEPAD;
        UiView ve = v;
        ve.settings = &se;
        Guarded ge;
        draw(UI_PANEL_COG, &ve, 1.0f, &ge);
        check_hits_inside("3d edgepad");
        CHECK(memcmp(g.px, ge.px, g.size) != 0 && memcmp(gl.px, ge.px, g.size) != 0);
        free(ge.base);
        free(gl.base);
        draw(UI_PANEL_COG, &v, 1.0f, &gl);   // the hits back as they were
        free(gl.base);
    }
    {
        // the PC's pair: the preset and depth rows greyed, convergence, the
        // switch and the source live, and the panel not the Depth one
        UiView vs = v;
        vs.stereo_source = STEREO_SOURCE_SBS;
        Guarded gs;
        draw(UI_PANEL_COG, &vs, 1.0f, &gs);
        check_hits_inside("3d sbs");
        CHECK(memcmp(g.px, gs.px, g.size) != 0);
        for (int c = 0; c < COG_PRESET_CELLS; c++) {
            int i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_PRESET, c);
            CHECK(i >= 0 && !hits.hit[i].enabled);
        }
        int i = ui_hits_find(&hits, UI_HIT_TRACK_RUN, COG_ROW3D_SEPARATION, -1);
        CHECK(i >= 0 && !hits.hit[i].enabled);
        i = ui_hits_find(&hits, UI_HIT_TRACK_RUN, COG_ROW3D_CONVERGENCE, -1);
        CHECK(i >= 0 && hits.hit[i].enabled);
        for (int c = 0; c < COG_STEREO_CELLS; c++) {
            i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SWITCH, c);
            CHECK(i >= 0 && hits.hit[i].enabled);
        }
        for (int c = 0; c < COG_SOURCE_CELLS; c++) {
            i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SOURCE, c);
            CHECK(i >= 0 && hits.hit[i].enabled);
        }
        for (int row = 0; row < COG_ROW3D_COUNT; row++) {
            // the preset, the depth track and the six depth-model rows have nothing to set
            CHECK(ui_cog_row_live(&vs, COG_TAB_3D, row) == (row == COG_ROW3D_CONVERGENCE || row == COG_ROW3D_SWITCH || row == COG_ROW3D_SOURCE
                                                            || row == COG_ROW3D_SWAP));
        }
        // native (lane depth3d-160): Swap eyes to press, Steady depth not
        for (int c = 0; c < COG_SWAP_EYES_CELLS; c++) {
            i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SWAP, c);
            CHECK(i >= 0 && hits.hit[i].enabled);
            if (i >= 0) CHECK_NEAR((hits.hit[i].v0 + hits.hit[i].v1) * 0.5f, cogRowV(COG_TAB_3D, COG_ROW3D_SWAP), 1e-5);
            i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_STEADY, c);
            CHECK(i >= 0 && !hits.hit[i].enabled);
        }
        for (int row = COG_ROW3D_EDGE; row <= COG_ROW3D_BALANCE; row++) {
            i = ui_hits_find(&hits, UI_HIT_TRACK_RUN, row, -1);
            CHECK(i >= 0 && !hits.hit[i].enabled);
        }
        // and the depth model, which the PC's pair does not use
        for (int c = 0; c < COG_MODEL_CELLS; c++) {
            i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_MODEL, c);
            CHECK(i >= 0 && !hits.hit[i].enabled);
        }
        free(gs.base);
        // the model off and Depth chosen: only the source row is live
        vs.stereo_ok = 0;
        vs.stereo_source = STEREO_SOURCE_DEPTH;
        draw(UI_PANEL_COG, &vs, 1.0f, &gs);
        i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SWITCH, 1);
        CHECK(i >= 0 && !hits.hit[i].enabled);
        i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SOURCE, STEREO_SOURCE_SBS);
        CHECK(i >= 0 && hits.hit[i].enabled);
        for (int row = 0; row < COG_ROW3D_COUNT; row++) {
            CHECK(ui_cog_row_live(&vs, COG_TAB_3D, row) == (row == COG_ROW3D_SOURCE));
        }
        // the depth model's place says why the 3D is off, and takes no press
        CHECK(ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_MODEL, COG_MODEL_FULL) < 0);
        free(gs.base);
    }
    free(g.base);

    // About
    v.cog_tab = COG_TAB_ABOUT;
    draw(UI_PANEL_COG, &v, 1.0f, &g);
    check_hits_inside("about");
    int k = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_KOFI, -1);
    int r = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_REPORT, -1);
    CHECK(k >= 0 && r >= 0);
    CHECK(cogKofiButtonAt((hits.hit[k].u0 + hits.hit[k].u1) / 2, (hits.hit[k].v0 + hits.hit[k].v1) / 2));
    CHECK(cogReportButtonAt((hits.hit[r].u0 + hits.hit[r].u1) / 2, (hits.hit[r].v0 + hits.hit[r].v1) / 2));
    int fe = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_FEATURE, -1);
    CHECK(fe >= 0 && cogFeatureButtonAt((hits.hit[fe].u0 + hits.hit[fe].u1) / 2, (hits.hit[fe].v0 + hits.hit[fe].v1) / 2));
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_REPORT_QUEUE, -1) < 0);
    free(g.base);
    // reports waiting in a build that can send: Send Saved Reports (lane sentry-reports, 1.4.0)
    v.report_can_send = 1;
    v.report_queued = 2;
    v.report_badge = 1;
    draw(UI_PANEL_COG, &v, 1.0f, &g);
    check_hits_inside("about queue");
    int qb = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_REPORT_QUEUE, -1);
    CHECK(qb >= 0 && cogQueueButtonAt((hits.hit[qb].u0 + hits.hit[qb].u1) / 2, (hits.hit[qb].v0 + hits.hit[qb].v1) / 2));
    v.report_can_send = 0;
    v.report_queued = 0;
    v.report_badge = 0;
    free(g.base);

    // In a room: the Room tab whole, and on the Screen tab Size (where the room can be sized) and
    // Remember per app, the rest greyed, the reset with Size
    static const struct { int env, resizable; } ROOMS[] = { { ENV_ID_HOME_THEATER, 1 }, { ENV_ID_GRAND_CINEMA, 0 } };
    for (int n = 0; n < 2; n++) {
        v.room_env = ROOMS[n].env;
        CHECK(settings_room_resizable(ROOMS[n].env) == ROOMS[n].resizable);
        v.cog_tab = COG_TAB_ROOM;
        draw(UI_PANEL_COG, &v, 1.0f, &g);
        check_hits_inside("room");
        // native (lane seat-rows): both rooms have seats to choose
        int seats = 0;   // Left, Middle, Right on the sofa; Front, Back in the cinema
        for (int i = 0; i < hits.count; i++) {
            int seat = hits.hit[i].kind == UI_HIT_CELL && hits.hit[i].a == COG_ROOM_ROW_SEAT;
            CHECK(hits.hit[i].enabled == 1);
            seats += seat;
        }
        CHECK(seats == (ROOMS[n].env == ENV_ID_HOME_THEATER ? 3 : 2));
        free(g.base);
        v.cog_tab = COG_TAB_SCREEN;
        draw(UI_PANEL_COG, &v, 1.0f, &g);
        check_hits_inside("screen in a room");
        for (int row = 0; row < COG_SCREEN_ROW_COUNT; row++) {
            int live = row == COG_SCREEN_ROW_PER_APP || row == COG_SCREEN_ROW_PER_APP_LOOK || row == COG_SCREEN_ROW_VR_RATE || (row == COG_SLIDER_SIZE && ROOMS[n].resizable);
            int i = ui_hits_find(&hits, cogRowIsTrack(COG_TAB_SCREEN, row) ? UI_HIT_TRACK_RUN : UI_HIT_CELL, row, -1);
            CHECK(i >= 0 && hits.hit[i].enabled == live);
        }
        int i = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_RESET, -1);
        CHECK(i >= 0 && hits.hit[i].enabled == ROOMS[n].resizable);
        free(g.base);
    }
}

// Which cell of a row of cells carries the ring the one in force has (its white edge, at the left end
// of the cell's hit, halfway down), -1 for none, -2 for more than one
static int ringed_cell(const Guarded* g, int row) {
    int found = -1;
    for (int i = 0; i < hits.count; i++) {
        const UiHit* h = &hits.hit[i];
        if (h->kind != UI_HIT_CELL || h->a != row) continue;
        int y = (int)((h->v0 + h->v1) * 0.5f * (float)g->h);
        int x0 = (int)(h->u0 * (float)g->w), x1 = x0 + (int)((h->u1 - h->u0) * (float)g->w * 0.1f);
        int peak = 0;
        for (int x = x0; x <= x1 && x < g->w; x++) {
            int r = g->px[((size_t)y * (size_t)g->w + (size_t)x) * 4];
            if (r > peak) peak = r;
        }
        if (peak >= 0xE0) found = found == -1 ? h->b : -2;
    }
    return found;
}

// Native (owner's request, 1.3.3): the Room tab's Glow row: in a room the room's own switch, whatever the
// app wide glow says, and outside one the app wide one; live with both cells taking a press everywhere
static void test_glow_row(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    v.cog_tab = COG_TAB_ROOM;
    Guarded g;
    static const int ENVS[] = { -1, ENV_ID_HOME_THEATER, ENV_ID_GRAND_CINEMA, ENV_ID_SYNTHWAVE };
    for (size_t k = 0; k < sizeof ENVS / sizeof ENVS[0]; k++) {
        int r = settings_room_index(ENVS[k]);
        v.room_env = ENVS[k];
        for (int on = 0; on < 2; on++) {
            for (int app = 0; app < 2; app++) {
                s.glow = app;
                // the other rooms' own glow says the opposite, so the right room's is the one read
                for (int o = 0; o < 3; o++) s.room[o].glow = o == r ? on : !on;
                int want = r < 0 ? app : on;
                CHECK(ui_cog_row_live(&v, COG_TAB_ROOM, COG_ROOM_ROW_GLOW));
                CHECK(ui_cog_option_cell(&v, COG_OPTION_AMBILIGHT) == want);
                draw(UI_PANEL_COG, &v, 1.0f, &g);
                CHECK(guard_ok(&g));
                int ring = ringed_cell(&g, COG_ROOM_ROW_GLOW);
                CHECK(ring == want);
                if (ring != want) fprintf(stderr, "  room %d glow %d app %d: the row rings %d\n", ENVS[k], on, app, ring);
                for (int c = 0; c < cogRowCells(COG_TAB_ROOM, COG_ROOM_ROW_GLOW); c++) {
                    int i = ui_hits_find(&hits, UI_HIT_CELL, COG_ROOM_ROW_GLOW, c);
                    CHECK(i >= 0 && hits.hit[i].enabled);
                    int at = ui_hits_at(&hits, (hits.hit[i].u0 + hits.hit[i].u1) * 0.5f, (hits.hit[i].v0 + hits.hit[i].v1) * 0.5f);
                    CHECK(at == i);
                }
                // the glow level stays live: it reaches the room's glow too
                int level = ui_hits_find(&hits, UI_HIT_TRACK_RUN, COG_ROOM_ROW_GLOW_LEVEL, -1);
                CHECK(level >= 0 && hits.hit[level].enabled);
                free(g.base);
            }
        }
    }
}

// Native (1.3.4): the Stats row rings the style while stats are on and Off while they are off, whatever
// the style kept for the next time
static void test_stats_row(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    v.cog_tab = COG_TAB_PICTURE;
    Guarded g;
    for (int on = 0; on < 2; on++) {
        for (int style = 0; style < 4; style++) {
            s.stats = on;
            s.stats_style = style;
            s.stats_position = style;
            draw(UI_PANEL_COG, &v, 1.0f, &g);
            CHECK(ringed_cell(&g, COG_PICTURE_ROW_STATS) == (on ? 1 + style : 0));
            CHECK(ringed_cell(&g, COG_PICTURE_ROW_STATS_POS) == style);
            free(g.base);
        }
    }
}

static void test_cog_hits_agree_with_xr_layout(void) {
    Settings s;
    settings_defaults(&s);
    s.head_locked = 1;
    UiView v;
    ui_view_init(&v, &s);
    static const int TABS[] = { COG_TAB_SCREEN, COG_TAB_ROOM, COG_TAB_PICTURE, COG_TAB_3D, COG_TAB_CONTROLS };
    for (size_t ti = 0; ti < sizeof TABS / sizeof TABS[0]; ti++) {
        v.cog_tab = TABS[ti];
        Guarded g;
        draw(UI_PANEL_COG, &v, 1.0f, &g);
        free(g.base);
        int face = v.cog_tab;
        for (int i = 0; i < hits.count; i++) {
            const UiHit* h = &hits.hit[i];
            float mu = (h->u0 + h->u1) * 0.5f;
            if (h->kind == UI_HIT_TRACK_DOWN) CHECK(cogTrackPart(mu) == TRACK_PART_DOWN);
            if (h->kind == UI_HIT_TRACK_RUN) CHECK(cogTrackPart(mu) == TRACK_PART_RUN);
            if (h->kind == UI_HIT_TRACK_UP) CHECK(cogTrackPart(mu) == TRACK_PART_UP);
            if (h->kind == UI_HIT_TRACK_DOWN || h->kind == UI_HIT_TRACK_RUN || h->kind == UI_HIT_TRACK_UP ||
                h->kind == UI_HIT_CELL) {
                float mv = (h->v0 + h->v1) * 0.5f;
                CHECK_NEAR(mv, cogRowV(face, h->a), 1e-5);
                CHECK(fabsf(mv - cogRowV(face, h->a)) < cogRowHalf(face));
            }
            if (h->kind == UI_HIT_TAB) CHECK_NEAR(h->v1, COG_TAB_BAR_B, 1e-6);
        }
        // pressing the middle of every enabled hit lands on that hit; tracks are one of the three parts
        for (int i = 0; i < hits.count; i++) {
            const UiHit* h = &hits.hit[i];
            if (!h->enabled) continue;
            float mu = (h->u0 + h->u1) * 0.5f, mv = (h->v0 + h->v1) * 0.5f;
            int at = ui_hits_at(&hits, mu, mv);
            CHECK(at >= 0);
            if (at >= 0) {
                CHECK(hits.hit[at].kind == h->kind && hits.hit[at].a == h->a);
                if (h->kind == UI_HIT_CELL) CHECK(hits.hit[at].b == h->b);
            }
        }
        // cells of a row are disjoint and tile the track's width
        for (int row = 0; row < cogTabRowCount(face); row++) {
            if (cogRowIsTrack(face, row)) continue;
            int cells = cogRowCells(face, row);
            float prev = COG_TRACK_L;
            for (int c = 0; c < cells; c++) {
                int i = ui_hits_find(&hits, UI_HIT_CELL, row, c);
                CHECK(i >= 0);
                if (i >= 0) {
                    CHECK_NEAR(hits.hit[i].u0, prev, 1e-5);
                    prev = hits.hit[i].u1;
                }
            }
            CHECK_NEAR(prev, COG_TRACK_R, 1e-5);
        }
    }
}

static void test_other_panels_hits(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    Guarded g;
    // picker: five tiles, ENV_CELL_ numbering, the cell's own rectangle
    draw(UI_PANEL_PICKER, &v, 1.0f, &g);
    check_hits_inside("picker");
    CHECK(hits.count == ENV_CELL_COUNT);
    for (int c = 0; c < ENV_CELL_COUNT; c++) {
        int i = ui_hits_find(&hits, UI_HIT_ENV_TILE, c, -1);
        CHECK(i >= 0);
        if (i >= 0) {
            CHECK_NEAR(hits.hit[i].u0, (float)c / PICKER_COLS, 1e-5);
            CHECK_NEAR(hits.hit[i].u1, (float)(c + 1) / PICKER_COLS, 1e-5);
            CHECK_NEAR(hits.hit[i].v0, (float)PICKER_HEADER_PX / PICKER_TEX_H, 1e-5);
        }
    }
    free(g.base);

    // keyboard: 44 keys, blanks have no hit, codes per sheet, held modifiers lit
    for (int sheet = 0; sheet < KB_STATE_COUNT; sheet++) {
        v.kb_sheet = sheet;
        draw(UI_PANEL_KEYBOARD, &v, 1.0f, &g);
        check_hits_inside("keyboard");
        int expect = 0;
        for (int i = 0; i < ui_kb_key_count(); i++) expect += ui_kb_key_label(sheet, i) != NULL;
        CHECK(hits.count == expect);
        CHECK(sheet == KB_STATE_FN ? expect == 35 + KB_MEDIA_KEYS : expect == 44 + KB_MEDIA_KEYS);
        for (int i = 0; i < hits.count; i++) {
            float r[4];
            ui_kb_key_rect(hits.hit[i].a, r);
            CHECK(hits.hit[i].b == ui_kb_key_code(sheet, hits.hit[i].a));
            CHECK(hits.hit[i].u0 == r[0] && hits.hit[i].v1 == r[3]);
            CHECK(hits.hit[i].b != 0);
        }
        // keys never overlap
        for (int i = 0; i < hits.count; i++)
            for (int j = i + 1; j < hits.count; j++) {
                const UiHit *a = &hits.hit[i], *b = &hits.hit[j];
                CHECK(a->u1 <= b->u0 || b->u1 <= a->u0 || a->v1 <= b->v0 || b->v1 <= a->v0);
            }
        free(g.base);
    }
    // the same sheet with Ctrl and Win lit differs from the plain one (lit caps are drawn white)
    v.kb_sheet = KB_STATE_FN;
    v.kb_mods = 0;
    Guarded a, b;
    draw(UI_PANEL_KEYBOARD, &v, 1.0f, &a);
    v.kb_mods = KB_MOD_CTRL | KB_MOD_WIN;
    draw(UI_PANEL_KEYBOARD, &v, 1.0f, &b);
    CHECK(memcmp(a.px, b.px, a.size) != 0);
    int ci = -1;
    for (int i = 0; i < ui_kb_key_count(); i++) if (ui_kb_key_code(KB_STATE_FN, i) == KB_CODE_CTRL) ci = i;
    CHECK(ci >= 0);
    float r[4];
    ui_kb_key_rect(ci, r);
    int cx = (int)((r[0] + r[2]) * 0.5f * b.w), cy = (int)((r[1] + r[3]) * 0.5f * b.h);
    // a lit cap is nearly white, an unlit one dark grey, at the same corner inside the key
    int px = (int)(r[0] * b.w) + 6, py = (int)(r[1] * b.h) + 6;
    CHECK(b.px[((size_t)py * b.w + px) * 4] > 200 && a.px[((size_t)py * a.w + px) * 4] < 120);
    (void)cx; (void)cy;
    free(a.base);
    free(b.base);
    // the held tag on a letter sheet's space bar
    v.kb_sheet = KB_STATE_LOWER;
    v.kb_mods = 0;
    draw(UI_PANEL_KEYBOARD, &v, 1.0f, &a);
    v.kb_mods = KB_MOD_ALT;
    draw(UI_PANEL_KEYBOARD, &v, 1.0f, &b);
    CHECK(memcmp(a.px, b.px, a.size) != 0);
    free(a.base);
    free(b.base);
    v.kb_mods = 0;

    // bar: every slot has a hit that stays inside its neighbours' pitch, move pill in the middle.
    // Native (lane bar-glare): Bring here shares head aim's place and never shows with it, so
    // the row is drawn once with head aim and once with Bring here.
    for (int here = 0; here < 2; here++) {
        v.bar_show_aim = !here;
        v.bar_show_here = here;
        v.bar_show_stereo = 1;
        draw(UI_PANEL_BAR, &v, 1.0f, &g);
        check_hits_inside("bar");
        CHECK(hits.count == BAR_SLOTS);
        CHECK(ui_hits_find(&hits, UI_HIT_BAR_BUTTON, here ? BAR_SLOT_AIM : BAR_SLOT_HERE, -1) < 0);
        int pill = ui_hits_find(&hits, UI_HIT_BAR_MOVE, 0, -1);
        CHECK(pill >= 0 && fabsf((hits.hit[pill].u0 + hits.hit[pill].u1) * 0.5f - 0.5f) < 1e-4);
        for (int slot = 0; slot < BAR_SLOTS; slot++) {
            if (slot == (here ? BAR_SLOT_AIM : BAR_SLOT_HERE)) continue;
            int i = ui_hits_find(&hits, UI_HIT_BAR_BUTTON, slot, -1);
            CHECK(i >= 0);
            if (i < 0) continue;
            // the centre agrees with xr_layout's placement of that slot (strip is 0.86 of the frame wide)
            Vec3 local;
            float side;
            barSlotPlacement(slot, 1.0f, 1.0f, &local, &side);
            CHECK_NEAR((hits.hit[i].u0 + hits.hit[i].u1) * 0.5f, 0.5f + local.x / 0.86f, 1e-3);
            // and xr_layout's barSlotHit accepts the hit's middle (in the frame coordinates)
            float fu = 0.5f + local.x, fv = 0.5f - local.y / 1.0f;
            (void)fu; (void)fv;
            CHECK(barSlotHit(slot, 0.5f + local.x, 0.5f - local.y, 1.0f, 1.0f));
        }
        for (int i = 0; i < hits.count; i++)
            for (int j = i + 1; j < hits.count; j++) {
                if (hits.hit[i].kind == UI_HIT_BAR_MOVE || hits.hit[j].kind == UI_HIT_BAR_MOVE) continue;
                CHECK(hits.hit[i].u1 <= hits.hit[j].u0 + 1e-6 || hits.hit[j].u1 <= hits.hit[i].u0 + 1e-6);
            }
        free(g.base);
    }
    // absent buttons are not drawn and have no hit
    v.bar_show_aim = 0;
    v.bar_show_stereo = 0;
    v.bar_show_here = 0;
    draw(UI_PANEL_BAR, &v, 1.0f, &g);
    CHECK(hits.count == BAR_SLOTS - 2);
    CHECK(ui_hits_find(&hits, UI_HIT_BAR_BUTTON, BAR_SLOT_AIM, -1) < 0 && ui_hits_find(&hits, UI_HIT_BAR_BUTTON, BAR_SLOT_STEREO, -1) < 0);
    CHECK(ui_hits_find(&hits, UI_HIT_BAR_BUTTON, BAR_SLOT_HERE, -1) < 0);
    free(g.base);

    // native (PLAN 4.3): the 3D button says SBS or TB with the PC's pair on
    {
        Guarded g3d, gsbs;
        v.bar_show_stereo = 1;
        v.session.stereo_on = 1;
        v.stereo_source = STEREO_SOURCE_DEPTH;
        draw(UI_PANEL_BAR, &v, 1.0f, &g3d);
        v.stereo_source = STEREO_SOURCE_SBS;
        draw(UI_PANEL_BAR, &v, 1.0f, &gsbs);
        CHECK(memcmp(g3d.px, gsbs.px, g3d.size) != 0);
        free(gsbs.base);
        // switched off, the same struck 3D whatever the source
        v.session.stereo_on = 0;
        draw(UI_PANEL_BAR, &v, 1.0f, &gsbs);
        free(g3d.base);
        v.stereo_source = STEREO_SOURCE_DEPTH;
        draw(UI_PANEL_BAR, &v, 1.0f, &g3d);
        CHECK(memcmp(g3d.px, gsbs.px, g3d.size) == 0);
        free(g3d.base);
        free(gsbs.base);
        CHECK(barStereoCell(STEREO_SOURCE_DEPTH, 1) == BTN_CELL_STEREO + 1);
        CHECK(barStereoCell(STEREO_SOURCE_SBS, 1) == BTN_CELL_STEREO_SBS);
        CHECK(barStereoCell(STEREO_SOURCE_TB, 1) == BTN_CELL_STEREO_TB);
        CHECK(barStereoCell(STEREO_SOURCE_TB, 0) == BTN_CELL_STEREO);
    }

    // button atlas: the cells of xr_layout, each with something in it
    draw(UI_PANEL_BUTTON_ATLAS, &v, 1.0f, &g);
    for (int cell = 0; cell < BTN_CELLS; cell++) {
        int x, y, n = 0;
        CHECK(buttonCellOrigin(cell, &x, &y));
        for (int yy = 0; yy < BUTTON_TEX; yy++)
            for (int xx = 0; xx < BUTTON_TEX; xx++) n += g.px[((size_t)(y + yy) * g.w + x + xx) * 4 + 3] > 0;
        CHECK(n > 300);
    }
    free(g.base);

    // the 3D button's menu: a row for each source and Off, each hit the row the input reads there
    draw(UI_PANEL_STEREO_PICK, &v, 1.0f, &g);
    check_hits_inside("3D menu");
    CHECK(hits.count == STEREO_PICK_ROWS);
    for (int i = 0; i < STEREO_PICK_ROWS; i++) {
        int k = ui_hits_find(&hits, UI_HIT_CELL, COG_ROW3D_SOURCE, i);
        CHECK(k >= 0);
        if (k >= 0) {
            const UiHit* t = &hits.hit[k];
            CHECK(stereoPickRowAt((t->u0 + t->u1) * 0.5f, t->v0 + 0.002f) == i);
            CHECK(stereoPickRowAt((t->u0 + t->u1) * 0.5f, t->v1 - 0.002f) == i);
        }
    }
    CHECK(stereoPickRowAt(0.5f, 0.01f) == -1 && stereoPickRowAt(0.5f, 0.99f) == -1 && stereoPickRowAt(0.01f, 0.5f) == -1);
    free(g.base);

    // exit prompt / hint / kofi: the zones xr_layout has, and the buttons' hits match them
    draw(UI_PANEL_EXIT, &v, 1.0f, &g);
    check_hits_inside("exit");
    CHECK(hits.count == 2);
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_EXIT_CONFIRM, -1) >= 0 && ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_EXIT_CANCEL, -1) >= 0);
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_EXIT_DISCONNECT, -1) < 0);
    free(g.base);
    // a stream's prompt: Quit App, Disconnect, Cancel, side by side inside the sheet
    v.exit_disconnect = 1;
    draw(UI_PANEL_EXIT, &v, 1.0f, &g);
    check_hits_inside("exit with disconnect");
    CHECK(hits.count == 3);
    int hq = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_EXIT_CONFIRM, -1);
    int hd = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_EXIT_DISCONNECT, -1);
    int hc = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_EXIT_CANCEL, -1);
    CHECK(hq >= 0 && hd >= 0 && hc >= 0);
    if (hq >= 0 && hd >= 0 && hc >= 0) {
        CHECK(hits.hit[hq].u1 <= hits.hit[hd].u0 && hits.hit[hd].u1 <= hits.hit[hc].u0);
        CHECK(hits.hit[hq].v0 == hits.hit[hd].v0 && hits.hit[hd].v0 == hits.hit[hc].v0);
    }
    // the labels and the line about what Disconnect does are on the sheet
    CHECK(strstr(ui_str(UIS_EXIT_DISCONNECT_HINT), "running") != NULL);
    CHECK(strcmp(ui_str(UIS_EXIT_QUIT_APP), "Quit App") == 0 && strcmp(ui_str(UIS_EXIT_DISCONNECT), "Disconnect") == 0);
    free(g.base);
    v.exit_disconnect = 0;
    draw(UI_PANEL_HINT, &v, 1.0f, &g);
    check_hits_inside("hint");
    int ok = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HINT_OK, -1);
    CHECK(ok >= 0 && handHintZone((hits.hit[ok].u0 + hits.hit[ok].u1) / 2, (hits.hit[ok].v0 + hits.hit[ok].v1) / 2) == HINT_ZONE_OK);
    int nv = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HINT_NEVER, -1);
    CHECK(nv >= 0 && handHintZone((hits.hit[nv].u0 + hits.hit[nv].u1) / 2, (hits.hit[nv].v0 + hits.hit[nv].v1) / 2) == HINT_ZONE_NEVER);
    {
        // native (1.3.4): the two passthrough questions, each its own words, the same buttons
        UiView vd = v;
        Guarded gd;
        vd.hint_kind = HINT_KIND_HANDS;
        draw(UI_PANEL_HINT, &vd, 1.0f, &gd);
        CHECK(memcmp(g.px, gd.px, g.size) == 0);   // the same sheet, the same words
        static const int KINDS[2] = { HINT_KIND_PT_CONTROLLERS, HINT_KIND_PT_GLOW };
        Guarded gk[2];
        for (int k = 0; k < 2; k++) {
            vd.hint_kind = KINDS[k];
            draw(UI_PANEL_HINT, &vd, 1.0f, &gk[k]);
            check_hits_inside("passthrough sheet");
            CHECK(memcmp(gd.px, gk[k].px, gd.size) != 0);
            ok = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HINT_OK, -1);
            CHECK(ok >= 0 && handHintZone((hits.hit[ok].u0 + hits.hit[ok].u1) / 2, (hits.hit[ok].v0 + hits.hit[ok].v1) / 2) == HINT_ZONE_OK);
            nv = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HINT_NEVER, -1);
            CHECK(nv >= 0 && handHintZone((hits.hit[nv].u0 + hits.hit[nv].u1) / 2, (hits.hit[nv].v0 + hits.hit[nv].v1) / 2) == HINT_ZONE_NEVER);
        }
        CHECK(strcmp(ui_str(UIS_PT_CONTROLLERS_TITLE), "Controllers in Passthrough?") == 0);
        CHECK(strcmp(ui_str(UIS_PT_CONTROLLERS_BODY), "You can already see your controllers. Drawing them too adds GPU load and can cause stutter or glitches.") == 0);
        CHECK(strcmp(ui_str(UIS_PT_GLOW_TITLE), "Glow in Passthrough?") == 0);
        CHECK(strcmp(ui_str(UIS_PT_GLOW_BODY), "Glow with passthrough adds GPU load and can cause ghosting, stutter or glitches.") == 0);
        CHECK(memcmp(gk[0].px, gk[1].px, gd.size) != 0);
        free(gk[0].base);
        free(gk[1].base);
        free(gd.base);
    }
    free(g.base);
    draw(UI_PANEL_KOFI, &v, 1.0f, &g);
    check_hits_inside("kofi");
    int cl = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_KOFI_CLOSE, -1);
    CHECK(cl >= 0 && kofiSheetZone((hits.hit[cl].u0 + hits.hit[cl].u1) / 2, (hits.hit[cl].v0 + hits.hit[cl].v1) / 2) == KOFI_ZONE_CLOSE);
    int op = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_KOFI_OPEN, -1);
    CHECK(op >= 0 && kofiSheetZone((hits.hit[op].u0 + hits.hit[op].u1) / 2, (hits.hit[op].v0 + hits.hit[op].v1) / 2) == KOFI_ZONE_OPEN);
    CHECK(strcmp(ui_str(UIS_KOFI_OPEN), "Open page") == 0 && strcmp(ui_str(UIS_KOFI_CLOSE), "Not now") == 0);
    // lane fix-polish: the title names this port's author's page, and the sheet has nothing else
    CHECK(strcmp(ui_str(UIS_KOFI_TITLE), "Support simplysanatori on Ko-fi") == 0);
    CHECK(hits.count == 2);
    free(g.base);
}

// Native (lane wave3-hud): the clock strip beside the time. Pixels that differ between two drawings, in columns [x0, x1)
static int strip_diff(const Guarded* a, const Guarded* b, int x0, int x1) {
    int n = 0;
    for (int y = 0; y < a->h; y++) {
        for (int x = x0; x < x1 && x < a->w; x++) {
            const uint8_t* p = a->px + ((size_t)y * (size_t)a->w + (size_t)x) * 4;
            const uint8_t* q = b->px + ((size_t)y * (size_t)b->w + (size_t)x) * 4;
            n += memcmp(p, q, 4) != 0;
        }
    }
    return n;
}

static void strip_draw(Guarded* g, const char* time, int battery, int charging, int slow) {
    int w, h;
    ui_panel_native_size(UI_PANEL_CLOCK, &w, &h);
    *g = guarded(w, h);
    UiCanvas cv;
    ui_cv_init(&cv, g->px, w, h);
    UiClock c = { time, battery, charging, slow };
    ui_draw_clock_strip(&cv, &c);
    CHECK(guard_ok(g) && premultiplied_ok(g));
}

static void test_clock_strip(void) {
    Guarded plain, bat, chg, low, slow, both, old;
    strip_draw(&plain, "10:42", -1, 0, 0);
    strip_draw(&bat, "10:42", 87, 0, 0);
    strip_draw(&chg, "10:42", 87, 1, 0);
    strip_draw(&low, "10:42", 8, 0, 0);
    strip_draw(&slow, "10:42", -1, 0, 1);
    strip_draw(&both, "10:42", 87, 1, 1);
    int w, h;
    ui_panel_native_size(UI_PANEL_CLOCK, &w, &h);
    old = guarded(w, h);
    UiCanvas cv;
    ui_cv_init(&cv, old.px, w, h);
    ui_draw_clock(&cv, "10:42");
    // the old call is the strip with nothing beside the time
    CHECK(strip_diff(&plain, &old, 0, w) == 0);
    // the battery is at the left only: the time in the middle and the right are as they were
    CHECK(strip_diff(&plain, &bat, 0, 150) > 200);
    CHECK(strip_diff(&plain, &bat, 150, w) == 0);
    // charging adds the bolt to the same place; a low cell fills less, in another colour
    CHECK(strip_diff(&bat, &chg, 0, 150) > 20);
    CHECK(strip_diff(&bat, &chg, 150, w) == 0);
    CHECK(strip_diff(&bat, &low, 0, 150) > 50);
    // the slow connection pill is at the right only, and with the battery they do not touch
    CHECK(strip_diff(&plain, &slow, 232, w) > 1000);
    CHECK(strip_diff(&plain, &slow, 0, 232) == 0);
    CHECK(strip_diff(&chg, &both, 0, 232) == 0);
    CHECK(strip_diff(&chg, &both, 232, w) > 1000);
    // a bare time and a missing one
    UiCanvas cv2;
    ui_cv_init(&cv2, plain.px, w, h);
    ui_draw_clock_strip(&cv2, NULL);
    UiClock none = { NULL, 50, 1, 1 };
    ui_draw_clock_strip(&cv2, &none);
    CHECK(guard_ok(&plain));
    // a percentage out of range is clamped, not drawn outside the cell
    free(low.base);
    strip_draw(&low, "10:42", 100, 0, 0);
    free(low.base);
    strip_draw(&low, "10:42", 0, 1, 0);
    free(low.base);
    strip_draw(&low, "10:42", 150, 1, 0);
    Guarded* all[] = { &plain, &bat, &chg, &low, &slow, &both, &old };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) free(all[i]->base);
}

static void test_report_toast_lists(void) {
    Guarded g;
    int w, h;
    ui_panel_native_size(UI_PANEL_REPORT, &w, &h);
    g = guarded(w, h);
    UiCanvas cv;
    ui_cv_init(&cv, g.px, w, h);
    UiReport r = { "Something went wrong with the stream when I pressed the cog button and then the keyboard", 
                   REPORT_ZONE_NOTE, REPORT_ZONE_NONE, 1 };
    ui_draw_report(&cv, &r, &hits);
    CHECK(guard_ok(&g) && ink_pixels(&g) > 1000);
    check_hits_inside("report");
    // a build that cannot send (1.4.0): the note, Cancel and one Save (the zip), and the three chips
    static const int ZONES[] = { REPORT_ZONE_NOTE, REPORT_ZONE_CANCEL, REPORT_ZONE_ZIP, REPORT_ZONE_CHIP, REPORT_ZONE_CHIP + 2 };
    for (size_t i = 0; i < sizeof ZONES / sizeof ZONES[0]; i++) {
        int k = ui_hits_find(&hits, UI_HIT_FIELD, ZONES[i], -1);
        CHECK(k >= 0);
        if (k >= 0)
            CHECK(reportZoneFor((hits.hit[k].u0 + hits.hit[k].u1) / 2, (hits.hit[k].v0 + hits.hit[k].v1) / 2, REPORT_KIND_PROBLEM,
                                REPORT_FACE_COMPOSE, 0) == ZONES[i]);
    }
    CHECK(ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_SEND, -1) < 0);
    // the first Send's screen: Cancel and Send, nothing else takes a press
    UiReport rc = r;
    rc.remote = 1;
    rc.can_upload = 1;
    rc.face = REPORT_FACE_CONSENT;
    ui_cv_clear(&cv);
    ui_draw_report(&cv, &rc, &hits);
    CHECK(guard_ok(&g) && ink_pixels(&g) > 1000);
    CHECK(ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_UPLOAD, -1) >= 0 && ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_CANCEL, -1) >= 0);
    CHECK(ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_NOTE, -1) < 0 && ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_SEE, -1) < 0 &&
          ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_TAB_FEATURE, -1) < 0);
    // Suggest a Feature: six Area chips and the count; a Crash with its hint and no chips
    UiReport rf = r;
    rf.kind = REPORT_KIND_FEATURE;
    rf.chip = 2;
    rf.note_max = 500;
    ui_cv_clear(&cv);
    ui_draw_report(&cv, &rf, &hits);
    CHECK(ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_CHIP + 5, -1) >= 0 && guard_ok(&g));
    UiReport rk = r;
    rk.kind = REPORT_KIND_CRASH;
    rk.headline = "Moonlight XR Crashed";
    rk.hint = "Something went wrong in Moonlight XR. Crashed 3 times since Nov 12, 14:02.";
    ui_cv_clear(&cv);
    ui_draw_report(&cv, &rk, &hits);
    CHECK(ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_CHIP, -1) < 0 && guard_ok(&g));
    // a huge note, no note, no pointers: nothing breaks
    char* big = malloc(20000);
    memset(big, 'w', 19999);
    big[19999] = 0;
    for (int i = 100; i < 19999; i += 37) big[i] = ' ';
    UiReport rb = { big, REPORT_ZONE_NOTE, REPORT_ZONE_SEND, 0 };
    ui_cv_clear(&cv);
    ui_draw_report(&cv, &rb, NULL);
    UiReport rn = { NULL, 0, 0, 0 };
    ui_draw_report(&cv, &rn, NULL);
    CHECK(guard_ok(&g));
    free(big);

    // The kinds (lane sentry-reports): a build without a DSN has no Send and no See What's Sent; with
    // one, both; a Crash has no tabs; every button is where the press goes (reportZoneFor)
    for (int remote = 0; remote <= 1; remote++)
        for (int kind = REPORT_KIND_PROBLEM; kind <= REPORT_KIND_CRASH; kind++) {
            UiReport rk = { kind == REPORT_KIND_CRASH ? "" : "a few words", REPORT_ZONE_NOTE, REPORT_ZONE_NONE, 1 };
            rk.kind = kind;
            rk.remote = remote;
            rk.can_upload = 1;
            rk.headline = kind == REPORT_KIND_CRASH ? "Moonlight XR Crashed" : NULL;
            ui_cv_clear(&cv);
            ui_draw_report(&cv, &rk, &hits);
            CHECK(guard_ok(&g));
            check_hits_inside("report kind");
            CHECK((ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_UPLOAD, -1) >= 0) == remote);
            CHECK((ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_SEE, -1) >= 0) == remote);
            CHECK((ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_TAB_FEATURE, -1) >= 0) == (kind != REPORT_KIND_CRASH));
            int zones[REPORT_BUTTONS_MAX];
            int n = reportButtons(kind, REPORT_FACE_COMPOSE, remote, zones);
            CHECK(n >= 2 && n <= REPORT_BUTTONS_MAX);
            for (int i = 0; i < n; i++) {
                int k = ui_hits_find(&hits, UI_HIT_FIELD, zones[i], -1);
                CHECK(k >= 0);
                if (k >= 0)
                    CHECK(reportZoneFor((hits.hit[k].u0 + hits.hit[k].u1) / 2, (hits.hit[k].v0 + hits.hit[k].v1) / 2, kind,
                                        REPORT_FACE_COMPOSE, remote) == zones[i]);
            }
            // what is sent, a page at a time; busy: no buttons
            rk.face = REPORT_FACE_PREVIEW;
            rk.preview = "Moonlight XR 1.3.1\nReport: Report a Problem\nSettings\n  Resolution: 2560x1440\n";
            rk.log_lines = 2000;
            rk.vrtiming_lines = 600;
            rk.log_name = "moonlight.log";
            for (rk.page = 0; rk.page < 3; rk.page++) {
                ui_cv_clear(&cv);
                ui_draw_report(&cv, &rk, &hits);
            }
            rk.face = REPORT_FACE_BUSY;
            ui_cv_clear(&cv);
            ui_draw_report(&cv, &rk, &hits);
            CHECK(ui_hits_find(&hits, UI_HIT_FIELD, REPORT_ZONE_UPLOAD, -1) < 0 && guard_ok(&g));
        }
    free(g.base);

    ui_panel_native_size(UI_PANEL_TOAST, &w, &h);
    g = guarded(w, h);
    ui_cv_init(&cv, g.px, w, h);
    ui_draw_toast(&cv, "3D on", NULL, 0);
    CHECK(ink_pixels(&g) > 1000 && guard_ok(&g));
    ui_draw_toast(&cv, "A rather long first line that cannot possibly fit on a single toast sheet however small the type goes", "/home/steamos/Games/MoonlightXRNative/a/very/long/path/that/also/needs/cutting/from/the/middle/file.txt", 1);
    ui_draw_toast(&cv, "x", "", 0);
    ui_draw_toast(&cv, "", "second", 0);
    ui_draw_toast(&cv, NULL, NULL, 0);
    CHECK(guard_ok(&g));
    free(g.base);
    ui_panel_native_size(UI_PANEL_CLOCK, &w, &h);
    g = guarded(w, h);
    ui_cv_init(&cv, g.px, w, h);
    ui_draw_clock(&cv, "10:42   Battery 87%");
    CHECK(ink_pixels(&g) > 500 && guard_ok(&g));
    ui_draw_clock(&cv, NULL);
    free(g.base);
    test_clock_strip();

    // lists
    static UiPcItem pcs[12];
    for (int i = 0; i < 12; i++) {
        snprintf(pcs[i].name, sizeof pcs[i].name, "PC %d with a name", i);
        pcs[i].state = i % 3;
        pcs[i].paired = i & 1;
        pcs[i].game_running = i == 3;
    }
    ui_panel_native_size(UI_PANEL_PC_LIST, &w, &h);
    g = guarded(w, h);
    ui_cv_init(&cv, g.px, w, h);
    for (int page = 0; page < 3; page++) {
        ui_cv_clear(&cv);
        UiPcList l = { pcs, 12, page, 0, { UI_HIT_NONE, 0, 0 } };
        ui_draw_pc_list(&cv, &l, &hits);
        check_hits_inside("pc list");
        int rows = page < 2 ? UI_LIST_ROWS : 2;
        int items = 0;
        for (int i = 0; i < hits.count; i++) items += hits.hit[i].kind == UI_HIT_LIST_ITEM;
        CHECK(items == rows);
        CHECK(ui_hits_find(&hits, UI_HIT_LIST_ITEM, page * UI_LIST_ROWS, -1) >= 0);
        int up = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_LIST_PAGE_UP, -1);
        int down = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_LIST_PAGE_DOWN, -1);
        CHECK(up >= 0 && down >= 0 && ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_LIST_ADD, -1) >= 0);
        CHECK(hits.hit[up].enabled == (page > 0) && hits.hit[down].enabled == (page < 2));
    }
    UiPcList empty = { NULL, 0, 0, -1, { UI_HIT_NONE, 0, 0 } };
    ui_cv_clear(&cv);
    ui_draw_pc_list(&cv, &empty, &hits);
    CHECK(ink_pixels(&g) > 1000 && guard_ok(&g));
    UiPcList beyond = { pcs, 12, 99, -1, { UI_HIT_NONE, 0, 0 } };   // a page past the end draws no rows
    ui_draw_pc_list(&cv, &beyond, &hits);
    CHECK(guard_ok(&g));
    static UiAppItem apps[7];
    for (int i = 0; i < 7; i++) {
        if (i == 2) apps[i].name[0] = 0;
        else snprintf(apps[i].name, sizeof apps[i].name, "\xC3\x89pic App Number %d", i);
        apps[i].running = i == 1;
    }
    ui_cv_clear(&cv);
    UiAppList al = { "A PC", apps, 7, 1, 5, 0, 0, { UI_HIT_NONE, 0, 0 } };
    ui_draw_app_list(&cv, &al, &hits);
    check_hits_inside("app list");
    CHECK(ui_hits_find(&hits, UI_HIT_LIST_ITEM, 5, -1) >= 0 && ui_hits_find(&hits, UI_HIT_LIST_ITEM, 4, -1) < 0);
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_LIST_BACK, -1) >= 0);
    UiAppList loading = { NULL, apps, 7, 0, -1, 1, 0, { UI_HIT_NONE, 0, 0 } };
    ui_draw_app_list(&cv, &loading, &hits);
    UiAppList failed = { "x", NULL, 0, 0, -1, 0, 1, { UI_HIT_NONE, 0, 0 } };
    ui_draw_app_list(&cv, &failed, &hits);
    CHECK(guard_ok(&g));
    free(g.base);
}

// Every combination of settings and view the panels branch on, drawn with guards
static void test_state_sweep(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    int count = 0;
    for (unsigned seed = 0; seed < 40; seed++) {
        srand(seed);
        int n;
        const SettingDesc* t = settings_table(&n);
        for (int i = 0; i < n; i++) {
            if (t[i].type == SET_STR) continue;
            settings_set(&s, &t[i], t[i].min + rand() % (t[i].max - t[i].min + 1));
        }
        settings_clamp(&s);
        ui_view_init(&v, &s);
        v.session.head_aim = rand() & 1;
        v.session.pad_mode = rand() & 1;
        v.session.ray = rand() & 1;
        v.session.stereo_on = rand() & 1;
        v.curve_ok = rand() & 1;
        v.stereo_ok = rand() & 1;
        v.bar_show_aim = rand() & 1;
        v.bar_show_stereo = rand() & 1;
        static const int ROOMS[] = { -1, ENV_ID_HOME_THEATER, ENV_ID_GRAND_CINEMA, ENV_ID_SYNTHWAVE, ENV_ID_VOID };
        v.room_env = ROOMS[rand() % 5];
        v.env_selected = rand() % 6 - 1;
        v.kb_sheet = rand() % KB_STATE_COUNT;
        v.kb_mods = (rand() % 8) << 1;
        v.hover.kind = rand() % 12;
        v.hover.a = rand() % 12;
        v.hover.b = rand() % 3;
        v.version = seed & 1 ? NULL : "9.9.9-a-very-long-version-string-that-must-be-cut-somewhere";
        v.commit = seed & 2 ? NULL : "0123456789abcdef0123456789abcdef";
        v.log_path = seed & 4 ? NULL : "/home/steamos/a/really/quite/long/path/to/a/log/file/that/goes/on/and/on/moonlight.log";
        for (int tab = 0; tab < COG_TAB_COUNT; tab++) {
            v.cog_tab = tab;
            Guarded g;
            draw(UI_PANEL_COG, &v, 0.8f, &g);
            CHECK(guard_ok(&g));
            check_hits_inside("sweep");
            free(g.base);
            count++;
        }
        for (int id = UI_PANEL_PICKER; id <= UI_PANEL_KOFI; id++) {
            Guarded g;
            draw((UiPanelId)id, &v, 1.0f, &g);
            CHECK(guard_ok(&g));
            free(g.base);
            count++;
        }
    }
    CHECK(count > 300);
}

// A change in a setting changes the pixels where the row is, so every row reads from the struct
static void test_rows_read_settings(void) {
    Settings a, b;
    settings_defaults(&a);
    a.head_locked = 1;
    b = a;
    UiView va, vb;
    ui_view_init(&va, &a);
    ui_view_init(&vb, &b);
    struct { int tab; const char* key; int value; } CASES[] = {
        { COG_TAB_PICTURE, "sharpening", 2 }, { COG_TAB_PICTURE, "supersampling", 0 }, { COG_TAB_PICTURE, "stats", 1 },
        { COG_TAB_PICTURE, "foveated", 1 }, { COG_TAB_PICTURE, "notices", 1 },
        { COG_TAB_SCREEN, "head_locked", 0 }, { COG_TAB_CONTROLS, "pointer_sleep", 0 }, { COG_TAB_CONTROLS, "controller_model", 1 },
        { COG_TAB_CONTROLS, "controller_model", 2 }, { COG_TAB_CONTROLS, "controller_model", 3 },
        { COG_TAB_CONTROLS, "click_sound", 0 }, { COG_TAB_ROOM, "glow", 1 },
        { COG_TAB_ROOM, "glow_level", 10 }, { COG_TAB_ROOM, "glow_spread", 70 }, { COG_TAB_ROOM, "background_dim", 30 },
        { COG_TAB_CONTROLS, "gamepad_toggle", 1 }, { COG_TAB_CONTROLS, "mouse_mode", 1 }, { COG_TAB_CONTROLS, "scroll_speed", 150 },
        { COG_TAB_SCREEN, "distance_cm", 100 }, { COG_TAB_SCREEN, "height_cm", 100 }, { COG_TAB_SCREEN, "tilt_deg", 20 },
        { COG_TAB_SCREEN, "rotate_deg", 30 }, { COG_TAB_SCREEN, "curve", 40 }, { COG_TAB_SCREEN, "width_cm", 600 },
        { COG_TAB_CONTROLS, "head_aim_sensitivity", 20 }, { COG_TAB_CONTROLS, "head_aim_deadzone", 12 },
        { COG_TAB_SCREEN, "per_app", 0 }, { COG_TAB_SCREEN, "per_app_look", 1 }, { COG_TAB_SCREEN, "angular_lock", 0 },
        { COG_TAB_3D, "separation", 12 }, { COG_TAB_3D, "convergence", 20 },
        { COG_TAB_3D, "edge_sharpness", 50 }, { COG_TAB_3D, "depth_scale", 150 }, { COG_TAB_3D, "depth_global", 60 },
        { COG_TAB_3D, "motion_reset", 10 }, { COG_TAB_3D, "eye_balance", -40 },
        { COG_TAB_PICTURE, "picture_brightness", 20 }, { COG_TAB_PICTURE, "picture_contrast", 80 },
        { COG_TAB_PICTURE, "picture_gamma", 150 }, { COG_TAB_PICTURE, "picture_saturation", 20 },
    };
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
        b = a;
        const SettingDesc* d = settings_find(CASES[i].key);
        CHECK(d != NULL);
        if (!d) continue;
        settings_set(&b, d, CASES[i].value);
        CHECK(!settings_equal(&a, &b));
        va.cog_tab = vb.cog_tab = CASES[i].tab;
        va.curve_ok = vb.curve_ok = 1;
        Guarded ga, gb;
        draw(UI_PANEL_COG, &va, 1.0f, &ga);
        draw(UI_PANEL_COG, &vb, 1.0f, &gb);
        if (memcmp(ga.px, gb.px, ga.size) == 0) fprintf(stderr, "setting %s does not change the panel\n", CASES[i].key);
        CHECK(memcmp(ga.px, gb.px, ga.size) != 0);
        free(ga.base);
        free(gb.base);
    }
    // Follow is the Head locked row's third cell: its ring moves off Off
    {
        Settings f0 = a, f1 = a;
        f0.head_locked = f1.head_locked = 0;
        f1.head_follow = 1;
        UiView v0, v1;
        ui_view_init(&v0, &f0);
        ui_view_init(&v1, &f1);
        v0.cog_tab = v1.cog_tab = COG_TAB_SCREEN;
        Guarded g0, g1;
        draw(UI_PANEL_COG, &v0, 1.0f, &g0);
        draw(UI_PANEL_COG, &v1, 1.0f, &g1);
        CHECK(memcmp(g0.px, g1.px, g0.size) != 0);
        free(g0.base);
        free(g1.base);
    }
    // room values on the Room tab, and the room's size on the Screen tab
    static const char* const ROOMKEYS[] = { "room_4_brightness", "room_4_glow", "room_4_light", "room_4_screen" };
    static const int ROOMVALS[] = { 100, 1, 20, 40 };
    for (int i = 0; i < 4; i++) {
        b = a;
        settings_set(&b, settings_find(ROOMKEYS[i]), ROOMVALS[i]);
        va.cog_tab = vb.cog_tab = i == 3 ? COG_TAB_SCREEN : COG_TAB_ROOM;
        va.room_env = vb.room_env = ENV_ID_HOME_THEATER;
        Guarded ga, gb;
        draw(UI_PANEL_COG, &va, 1.0f, &ga);
        draw(UI_PANEL_COG, &vb, 1.0f, &gb);
        CHECK(memcmp(ga.px, gb.px, ga.size) != 0);
        free(ga.base);
        free(gb.base);
    }
}

// The atlas: every panel has a slot of its native size, inside the atlas, none overlapping,
// and drawing into a slot through a sub canvas is pixel-identical to drawing alone and
// leaves every other pixel of the atlas alone
static void test_atlas(void) {
    for (int a = 0; a < UI_PANEL_COUNT; a++) {
        UiRectPx ra = ui_atlas_rect((UiPanelId)a);
        int w, h;
        ui_panel_native_size((UiPanelId)a, &w, &h);
        CHECK(ra.w == w && ra.h == h);
        CHECK(ra.x >= 0 && ra.y >= 0 && ra.x + ra.w <= UI_ATLAS_W && ra.y + ra.h <= UI_ATLAS_H);
        for (int b = a + 1; b < UI_PANEL_COUNT; b++) {
            UiRectPx rb = ui_atlas_rect((UiPanelId)b);
            CHECK(ra.x + ra.w <= rb.x || rb.x + rb.w <= ra.x || ra.y + ra.h <= rb.y || rb.y + rb.h <= ra.y);
        }
    }
    CHECK(ui_atlas_rect(UI_PANEL_COUNT).w == 0);
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    v.version = "1";
    size_t bytes = (size_t)UI_ATLAS_W * UI_ATLAS_H * 4;
    uint8_t* atlas = malloc(bytes + 2 * GUARD);
    memset(atlas, 0xA5, bytes + 2 * GUARD);
    uint8_t* px = atlas + GUARD;
    memset(px, 0, bytes);
    for (int id = 0; id < UI_PANEL_COUNT; id++) {
        if (id == UI_PANEL_REPORT || id == UI_PANEL_TOAST || id == UI_PANEL_CLOCK || id == UI_PANEL_PC_LIST || id == UI_PANEL_APP_LIST) continue;
        UiRectPx r = ui_atlas_rect((UiPanelId)id);
        UiCanvas sub;
        ui_cv_sub(&sub, px, UI_ATLAS_W, r.x, r.y, r.w, r.h);
        static UiHits h2;
        ui_draw_panel((UiPanelId)id, &sub, &v, &h2);
        Guarded g;
        draw((UiPanelId)id, &v, 1.0f, &g);
        int same = 1;
        for (int y = 0; y < r.h && same; y++) {
            same = memcmp(px + ((size_t)(r.y + y) * UI_ATLAS_W + r.x) * 4, g.px + (size_t)y * r.w * 4, (size_t)r.w * 4) == 0;
        }
        CHECK(same);
        CHECK(h2.count == hits.count);   // the same regions whether drawn alone or in the atlas
        free(g.base);
    }
    // nothing outside the slots was touched
    int stray = 0;
    for (int y = 0; y < UI_ATLAS_H; y++) {
        for (int x = 0; x < UI_ATLAS_W; x++) {
            int inside = 0;
            for (int id = 0; id < UI_PANEL_COUNT; id++) {
                UiRectPx r = ui_atlas_rect((UiPanelId)id);
                if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) { inside = 1; break; }
            }
            if (!inside && px[((size_t)y * UI_ATLAS_W + x) * 4 + 3] != 0) stray++;
        }
    }
    CHECK(stray == 0);
    for (int i = 0; i < GUARD; i++) CHECK(atlas[i] == 0xA5 && atlas[GUARD + bytes + i] == 0xA5);
    free(atlas);
}

// The Host sheet (PLAN 4b.1): what is drawn is what xr_hostkeys.c says the ray hits
static void test_host_sheet(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    CHECK(v.host_confirm == -1);
    Guarded g;
    // no macros: Close, the button to the PC page, the 11 quick actions and Send keys (no PC VR: it was
    // taken out, the header has only these two buttons)
    draw(UI_PANEL_HOST, &v, 1.0f, &g);
    check_hits_inside("host");
    CHECK(hits.count == 2 + XR_HOST_MACRO_FIRST);
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HOST_CLOSE, -1) >= 0);
    CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HOST_PAGE, -1) >= 0);
    free(g.base);
    // with macros (and more than the sheet has room for)
    for (int n = 1; n <= XR_HOST_MACRO_SLOTS + 3; n++) {
        v.host_macros = n;
        for (int i = 0; i < XR_HOST_MACRO_SLOTS; i++) snprintf(v.host_macro[i], sizeof v.host_macro[i], "Macro %d", i + 1);
        draw(UI_PANEL_HOST, &v, 1.0f, &g);
        check_hits_inside("host macros");
        int shown = n < XR_HOST_MACRO_SLOTS ? n : XR_HOST_MACRO_SLOTS;
        CHECK(hits.count == 2 + XR_HOST_MACRO_FIRST + shown);
        for (int i = 0; i < hits.count; i++) {
            const UiHit* h = &hits.hit[i];
            float u = (h->u0 + h->u1) * 0.5f, w = (h->v0 + h->v1) * 0.5f;
            int zone = xrHostZoneAtPage(u, w, XR_HOST_PAGE_MAIN, shown, 0, 0);
            if (h->kind == UI_HIT_HOST_CELL) {
                CHECK(zone == h->a && h->b == xrHostCellKind(h->a, shown));
            } else if (h->kind == UI_HIT_BUTTON && h->a == UI_BTN_HOST_PAGE) {
                CHECK(zone == XR_HOST_ZONE_PAGE);
            } else {
                CHECK(h->kind == UI_HIT_BUTTON && h->a == UI_BTN_HOST_CLOSE && zone == XR_HOST_ZONE_CLOSE);
            }
        }
        free(g.base);
    }
    // asking first: only its two buttons, where the zones say
    v.host_macros = 2;
    v.host_confirm = 10;
    snprintf(v.host_confirm_label, sizeof v.host_confirm_label, "Alt+F4");
    draw(UI_PANEL_HOST, &v, 1.0f, &g);
    CHECK(hits.count == 2);
    int send = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HOST_CONFIRM, -1);
    int cancel = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HOST_CANCEL, -1);
    CHECK(send >= 0 && cancel >= 0);
    if (send >= 0 && cancel >= 0) {
        CHECK(xrHostZoneAt((hits.hit[send].u0 + hits.hit[send].u1) * 0.5f, (hits.hit[send].v0 + hits.hit[send].v1) * 0.5f, 2, 1)
              == XR_HOST_ZONE_CONFIRM_SEND);
        CHECK(xrHostZoneAt((hits.hit[cancel].u0 + hits.hit[cancel].u1) * 0.5f, (hits.hit[cancel].v0 + hits.hit[cancel].v1) * 0.5f, 2, 1)
              == XR_HOST_ZONE_CONFIRM_CANCEL);
    }
    free(g.base);
    // a lit cell changes the drawing
    v.host_confirm = -1;
    draw(UI_PANEL_HOST, &v, 1.0f, &g);
    int plain = ink_pixels(&g);
    long sumPlain = 0;
    for (size_t i = 0; i < g.size; i++) sumPlain += g.px[i];
    free(g.base);
    v.hover = (UiHover){ UI_HIT_HOST_CELL, 3, 0 };
    draw(UI_PANEL_HOST, &v, 1.0f, &g);
    long sumHot = 0;
    for (size_t i = 0; i < g.size; i++) sumHot += g.px[i];
    CHECK(plain == ink_pixels(&g) && sumHot != sumPlain);
    free(g.base);
}

// Pixels that differ between two drawings of one panel, and the box they lie in
static long diff_box(const Guarded* a, const Guarded* b, int box[4]) {
    long n = 0;
    box[0] = a->w;
    box[1] = a->h;
    box[2] = -1;
    box[3] = -1;
    for (int y = 0; y < a->h; y++) {
        for (int x = 0; x < a->w; x++) {
            const uint8_t* p = a->px + ((size_t)y * a->w + x) * 4;
            const uint8_t* q = b->px + ((size_t)y * a->w + x) * 4;
            if (memcmp(p, q, 4) != 0) {
                n++;
                if (x < box[0]) box[0] = x;
                if (y < box[1]) box[1] = y;
                if (x > box[2]) box[2] = x;
                if (y > box[3]) box[3] = y;
            }
        }
    }
    return n;
}

// One drawing of the pad card with the pad as given, compared with another
static long pad_diff(const PadLive* base, const PadLive* other, int box[4]) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    Guarded a, b;
    v.pad = *base;
    draw(UI_PANEL_PADCARD, &v, 1.0f, &a);
    v.pad = *other;
    draw(UI_PANEL_PADCARD, &v, 1.0f, &b);
    CHECK(guard_ok(&a) && guard_ok(&b));
    long n = diff_box(&a, &b, box);
    free(a.base);
    free(b.base);
    return n;
}

static int box_within(const int box[4], float cx, float cy, float rx, float ry) {
    return box[2] >= box[0] && box[0] >= (int)(cx - rx) && box[2] <= (int)(cx + rx) && box[1] >= (int)(cy - ry) &&
           box[3] <= (int)(cy + ry);
}

// The first-run card (PLAN 3.9) and the pad card (PLAN 2b.6)
static void test_cards(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    CHECK(UI_PANEL_FIRSTRUN < UI_PANEL_COUNT && UI_PANEL_PADCARD < UI_PANEL_COUNT);
    int w, h;
    ui_panel_native_size(UI_PANEL_FIRSTRUN, &w, &h);
    CHECK(w == FIRSTRUN_TEX_W && h == FIRSTRUN_TEX_H);
    ui_panel_native_size(UI_PANEL_PADCARD, &w, &h);
    CHECK(w == PADCARD_TEX_W && h == PADCARD_TEX_H);
    CHECK(strcmp(ui_panel_name(UI_PANEL_FIRSTRUN), "firstrun") == 0 && strcmp(ui_panel_name(UI_PANEL_PADCARD), "padcard") == 0);

    // the first-run card has nothing to press, and words the shortcut and the pad's Start button
    Guarded a, b;
    int box[4];
    draw(UI_PANEL_FIRSTRUN, &v, 1.0f, &a);
    CHECK(guard_ok(&a) && hits.count == 0 && ink_pixels(&a) > a.w * a.h / 3 && premultiplied_ok(&a));
    CHECK(a.px[3] == 0);   // a rounded sheet
    Settings sticks = s;
    sticks.gamepad_toggle = PAD_SHORTCUT_STICKS;
    UiView vs;
    ui_view_init(&vs, &sticks);
    draw(UI_PANEL_FIRSTRUN, &vs, 1.0f, &b);
    long n = diff_box(&a, &b, box);
    float rowTop = 112.0f + 3 * 56.0f;   // the Gamepad row, the fourth
    CHECK(n > 0 && box[1] >= (int)rowTop && box[3] <= (int)(rowTop + 56.0f));
    free(b.base);
    sticks.gamepad_toggle = PAD_SHORTCUT_TRIGGERS_GRIPS;
    ui_view_init(&vs, &sticks);
    draw(UI_PANEL_FIRSTRUN, &vs, 1.0f, &b);
    CHECK(diff_box(&a, &b, box) > 0);
    free(b.base);
    ui_view_init(&vs, &s);
    vs.pad.style = PADSTYLE_PLAYSTATION;
    draw(UI_PANEL_FIRSTRUN, &vs, 1.0f, &b);
    n = diff_box(&a, &b, box);
    float lastTop = 112.0f + 6 * 56.0f;   // the pad-as-mouse row, the last
    CHECK(n > 0 && box[1] >= (int)lastTop && box[3] <= (int)(lastTop + 56.0f));
    free(b.base);
    // the gamepad-as-mouse row follows pad_mouse_chord: Start and Back held, or off
    for (int chord = PAD_MOUSE_CHORD_START_BACK; chord <= PAD_MOUSE_CHORD_OFF; chord++) {
        Settings ch = s;
        ch.pad_mouse_chord = chord;
        ui_view_init(&vs, &ch);
        draw(UI_PANEL_FIRSTRUN, &vs, 1.0f, &b);
        n = diff_box(&a, &b, box);
        CHECK(n > 0 && box[1] >= (int)lastTop && box[3] <= (int)(lastTop + 56.0f));
        free(b.base);
    }
    free(a.base);
    CHECK(strcmp(ui_pad_back_name(PADSTYLE_XBOX), "View") == 0 && strcmp(ui_pad_back_name(PADSTYLE_PLAYSTATION), "Create") == 0 &&
          strcmp(ui_pad_back_name(PADSTYLE_NINTENDO), "-") == 0 && strcmp(ui_pad_back_name(PADSTYLE_GENERIC), "Back") == 0);
    CHECK(strcmp(ui_pad_start_name(PADSTYLE_XBOX), "Menu") == 0 && strcmp(ui_pad_start_name(PADSTYLE_PLAYSTATION), "Options") == 0 &&
          strcmp(ui_pad_start_name(PADSTYLE_NINTENDO), "+") == 0 && strcmp(ui_pad_start_name(PADSTYLE_GENERIC), "Start") == 0);

    // the pad card: every style draws inside its buffer at every scale, with nothing to press
    for (int st = 0; st < PADSTYLE_COUNT; st++) {
        v.pad.style = st;
        static const float SC[] = { 0.5f, 1.0f, 1.7f };
        for (size_t k = 0; k < sizeof SC / sizeof SC[0]; k++) {
            draw(UI_PANEL_PADCARD, &v, SC[k], &a);
            CHECK(guard_ok(&a) && hits.count == 0 && ink_pixels(&a) > a.w * a.h / 3 && premultiplied_ok(&a));
            free(a.base);
        }
    }
    // each style differs from the others
    for (int st = 0; st < PADSTYLE_COUNT; st++) {
        PadLive p1, p2;
        memset(&p1, 0, sizeof p1);
        p2 = p1;
        p1.style = st;
        p2.style = (st + 1) % PADSTYLE_COUNT;
        CHECK(pad_diff(&p1, &p2, box) > 100);
    }
    // a button lit: only that button changes (compared with another button already lit, so the idle
    // hint line is gone from both)
    static const struct { int style; float ax, ay, sx, sy; } AT[PADSTYLE_COUNT] = {
        { PADSTYLE_XBOX, 546.0f, 232.0f, 222.0f, 196.0f },
        { PADSTYLE_PLAYSTATION, 546.0f, 232.0f, 306.0f, 282.0f },
        { PADSTYLE_NINTENDO, 546.0f, 232.0f, 222.0f, 196.0f },
        { PADSTYLE_STEAM, 546.0f, 222.0f, 222.0f, 188.0f },
        { PADSTYLE_GENERIC, 546.0f, 232.0f, 222.0f, 196.0f },
    };
    for (int st = 0; st < PADSTYLE_COUNT; st++) {
        PadLive off, on;
        memset(&off, 0, sizeof off);
        off.style = st;
        off.buttons = PAD_START;
        on = off;
        on.buttons = PAD_START | PAD_A;
        CHECK(pad_diff(&off, &on, box) > 50);
        CHECK(box_within(box, AT[st].ax, AT[st].ay, 26.0f, 26.0f));
        // a stick pulled left moves its cap and lights its ring
        on = off;
        on.lx = -30000;
        CHECK(pad_diff(&off, &on, box) > 50);
        CHECK(box_within(box, AT[st].sx, AT[st].sy, 46.0f, 46.0f));
        // a trigger pulled fills its bar; the bumper lights its own
        on = off;
        on.lt = 255;
        CHECK(pad_diff(&off, &on, box) > 50);
        CHECK(box_within(box, 201.0f, 93.0f, 54.0f, 14.0f));
        on = off;
        on.buttons |= PAD_RB;
        CHECK(pad_diff(&off, &on, box) > 50);
        CHECK(box_within(box, 567.0f, 119.0f, 64.0f, 12.0f));
        // gyro lights its mark in the header
        on = off;
        on.gyro = 1;
        CHECK(pad_diff(&off, &on, box) > 20);
        CHECK(box[3] < 70);
    }
    // a finger on the touchpad: a dot on the PlayStation pad's pad and on the Steam pad's right trackpad,
    // and the Touchpad word under the pad lights with it
    for (int st = PADSTYLE_PLAYSTATION; st <= PADSTYLE_STEAM; st += 2) {
        float px = st == PADSTYLE_PLAYSTATION ? 384.0f : 506.0f, py = st == PADSTYLE_PLAYSTATION ? 186.0f : 286.0f;
        float hx = st == PADSTYLE_PLAYSTATION ? 80.0f : 54.0f, hy = st == PADSTYLE_PLAYSTATION ? 44.0f : 54.0f;
        PadLive off, on;
        memset(&off, 0, sizeof off);
        off.style = st;
        off.buttons = PAD_START;
        on = off;
        on.touching = 1;
        on.touchX = 0.5f;
        on.touchY = 0.5f;
        CHECK(pad_diff(&off, &on, box) > 50);
        // from the pad's top down to the word's line (baseline 418), and from the word's left edge
        CHECK(box[1] >= (int)(py - hy) && box[3] >= 400 && box[3] <= 428 && box[0] >= 30 && box[2] <= (int)(px + hx));
        // the finger moves: only the dot moves, inside the pad
        PadLive moved = on;
        on.touchX = 0.2f;
        moved.touchX = 0.8f;
        CHECK(pad_diff(&on, &moved, box) > 50);
        CHECK(box_within(box, px, py, hx, hy));
    }
    // the same pad, drawn twice, is the same bytes
    {
        PadLive p;
        memset(&p, 0, sizeof p);
        p.style = PADSTYLE_STEAM;
        p.buttons = PAD_X | PAD_DOWN;
        p.rx = 12345;
        CHECK(pad_diff(&p, &p, box) == 0);
    }
}

// The Host sheet's PC page (lane wave4-apollo): the clipboard entries and one cell per command the host
// listed, where xr_hostkeys.c says the ray hits, a question that names the command, and the page button
static void test_host_pc_page(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    v.host_page = XR_HOST_PAGE_PC;
    Guarded g;
    for (int n = 0; n <= XR_HOST_CMD_SLOTS + 2; n++) {
        v.host_info.apollo = 1;
        v.host_info.clipRead = v.host_info.clipSet = 1;
        v.host_info.cmdCount = n;
        v.host_info.cmdWhy = n ? XR_HOSTINFO_OK : XR_HOSTINFO_NONE_SET;
        for (int i = 0; i < XR_HOST_CMD_SLOTS; i++) snprintf(v.host_info.cmd[i], sizeof v.host_info.cmd[i], "Command %d", i + 1);
        draw(UI_PANEL_HOST, &v, 1.0f, &g);
        check_hits_inside("host pc");
        int shown = n < XR_HOST_CMD_SLOTS ? n : XR_HOST_CMD_SLOTS;
        // Close, the page button, Paste, Send text, Edit macros and the commands
        CHECK(hits.count == 2 + 3 + shown);
        CHECK(ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HOST_PAGE, -1) >= 0);
        for (int i = 0; i < hits.count; i++) {
            const UiHit* h = &hits.hit[i];
            float u = (h->u0 + h->u1) * 0.5f, w = (h->v0 + h->v1) * 0.5f;
            int zone = xrHostZoneAtPage(u, w, XR_HOST_PAGE_PC, 0, shown, 0);
            if (h->kind == UI_HIT_HOST_CELL) {
                CHECK(zone == h->a && h->b == xrHostPcCellKind(h->a, shown));
            } else if (h->a == UI_BTN_HOST_PAGE) {
                CHECK(h->kind == UI_HIT_BUTTON && zone == XR_HOST_ZONE_PAGE);
            } else {
                CHECK(h->kind == UI_HIT_BUTTON && h->a == UI_BTN_HOST_CLOSE && zone == XR_HOST_ZONE_CLOSE);
            }
        }
        free(g.base);
    }
    // a host that is not Apollo, or that has not allowed commands, draws differently from one with none
    // set up: each says its own reason where the commands would be
    long sums[3];
    for (int why = 0; why < 3; why++) {
        memset(&v.host_info, 0, sizeof v.host_info);
        v.host_info.apollo = why != 0;
        v.host_info.cmdWhy = why == 0 ? XR_HOSTINFO_NOT_APOLLO : why == 1 ? XR_HOSTINFO_NO_PERMISSION : XR_HOSTINFO_NONE_SET;
        draw(UI_PANEL_HOST, &v, 1.0f, &g);
        sums[why] = 0;
        for (size_t i = 0; i < g.size; i++) sums[why] += g.px[i];
        free(g.base);
    }
    CHECK(sums[0] != sums[1] && sums[1] != sums[2] && sums[0] != sums[2]);
    // the page's own words are whole: the header button's at its 24 px, the clipboard cells' at the
    // smallest size a cell label shrinks to before it is cut short (panel_host.c)
    UiFont* font = ui_font_default();
    CHECK(font != NULL);
    if (font != NULL) {
        float r[4];
        xrHostPageRect(r);
        CHECK(ui_text_width(font, UI_WEIGHT_REGULAR, 24.0f, ui_str(UIS_HOST_PAGE_PC), -1)
              <= (r[2] - r[0]) * XR_HOST_TEX_W - 24.0f);
        // and the PC page's title (30 px from x 34, panel_host.c) ends before it
        CHECK(34.0f + ui_text_width(font, UI_WEIGHT_REGULAR, 30.0f, ui_str(UIS_HOST_PC_TITLE), -1)
              < r[0] * XR_HOST_TEX_W - 8.0f);
        xrHostCellRect(XR_HOST_PC_PASTE, r);
        float room = (r[2] - r[0]) * XR_HOST_TEX_W - 20.0f;
        CHECK(ui_text_width(font, UI_WEIGHT_REGULAR, 19.0f, ui_str(UIS_HOST_PASTE), -1) <= room);
        CHECK(ui_text_width(font, UI_WEIGHT_REGULAR, 19.0f, ui_str(UIS_HOST_COPY), -1) <= room);
    }
    // asking about a command: the question names it, and the buttons are where the zones say
    v.host_info.apollo = 1;
    v.host_info.cmdCount = 2;
    snprintf(v.host_info.cmd[1], sizeof v.host_info.cmd[1], "Sleep PC");
    v.host_confirm = XR_HOST_PC_CMD_FIRST + 1;
    v.host_confirm_cmd = 1;
    snprintf(v.host_confirm_label, sizeof v.host_confirm_label, "Sleep PC");
    draw(UI_PANEL_HOST, &v, 1.0f, &g);
    CHECK(hits.count == 2);
    int send = ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HOST_CONFIRM, -1);
    CHECK(send >= 0);
    if (send >= 0) {
        CHECK(xrHostZoneAtPage((hits.hit[send].u0 + hits.hit[send].u1) * 0.5f, (hits.hit[send].v0 + hits.hit[send].v1) * 0.5f,
                               XR_HOST_PAGE_PC, 0, 2, 1) == XR_HOST_ZONE_CONFIRM_SEND);
    }
    free(g.base);
}

// Native (lane pckeys-160): the macros' pages and the page that edits them, on every place: what is drawn as a hit
// is what the ray hits, and the other way round
static void test_host_macro_pages(void) {
    Settings s;
    settings_defaults(&s);
    UiView v;
    ui_view_init(&v, &s);
    CHECK(v.host_chosen == -1);
    static const int ALL[] = { 0, 1, 8, 9, 20, 32 };
    for (int w = 0; w < 6; w++) {
        // (1.6.0) an app with macros of its own, its page showing; w 4 and 5 one with none yet
        int own = w < 2 ? 0 : w < 4 ? 3 : 0, named = w >= 2;
        v.host_macro_app = own;
        snprintf(v.host_app, sizeof v.host_app, "%s", named ? "Elden Ring" : "");
        for (int page = XR_HOST_PAGE_MAIN; page <= XR_HOST_PAGE_EDIT; page++) {
            for (int a = 0; a < 6; a++) {
                for (int chosen = -1; chosen < ALL[a]; chosen += 7) {
                    int pages = xrHostMacroPages(ALL[a]), mp = own || (named && page == XR_HOST_PAGE_EDIT) ? XR_HOST_MACRO_PAGE_APP : pages - 1;
                    v.host_page = page;
                    v.host_wrist = w & 1;
                    v.host_macro_all = ALL[a];
                    v.host_macro_page = mp;
                    v.host_macros = xrHostMacrosOnPage(ALL[a], own, mp);
                    v.host_chosen = chosen;
                    // (1.6.0) some of them held, one of those down, and the one picked one that can be, or not
                    v.host_holds = w ? 0x15 : 0;
                    v.host_held = w ? XR_HOST_MACRO_FIRST : 0;
                    v.host_can_hold = v.host_is_hold = a & 1;
                    for (int i = 0; i < XR_HOST_MACRO_SLOTS; i++) snprintf(v.host_macro[i], sizeof v.host_macro[i], "Macro %d", i + 1);
                    XrHostSheet sheet = { page, ALL[a], mp, chosen, 0, 0, w & 1, a & 1, own, named };
                    Guarded g;
                    draw(UI_PANEL_HOST, &v, 1.0f, &g);
                    check_hits_inside("host pages");
                    CHECK((ui_hits_find(&hits, UI_HIT_BUTTON, UI_BTN_HOST_MACROS, -1) >= 0) == ((pages > 1 || own || (named && page == XR_HOST_PAGE_EDIT)) && page != XR_HOST_PAGE_PC));
                    if (page == XR_HOST_PAGE_EDIT && chosen < 0 && !w) {
                        CHECK(drawn_on(UI_PANEL_HOST, &v, "Only for Elden Ring") == 0);
                    }
                    if (page == XR_HOST_PAGE_EDIT && chosen < 0 && named) {
                        CHECK(drawn_on(UI_PANEL_HOST, &v, "Only for Elden Ring") && drawn_on(UI_PANEL_HOST, &v, ui_str(UIS_HOST_APP)));
                    }
                    int bad = 0;
                    for (float y = 0.013f; y < 1.0f; y += 0.021f) {
                        for (float x = 0.007f; x < 1.0f; x += 0.013f) {
                            int zone = xrHostSheetZone(&sheet, x, y), drawn = XR_HOST_ZONE_NONE;
                            for (int i = 0; i < hits.count; i++) {
                                const UiHit* h = &hits.hit[i];
                                if (x < h->u0 || x > h->u1 || y < h->v0 || y > h->v1) continue;
                                drawn = h->kind == UI_HIT_HOST_CELL ? h->a
                                      : h->a == UI_BTN_HOST_MACROS ? XR_HOST_ZONE_MACROS + h->b
                                      : h->a == UI_BTN_HOST_PAGE ? XR_HOST_ZONE_PAGE : XR_HOST_ZONE_CLOSE;
                            }
                            bad += zone != drawn;
                        }
                    }
                    CHECK(bad == 0);
                    free(g.base);
                }
            }
        }
    }
}

// What Enter does with an empty field: sends the text, or names a macro, on the Japanese keyboard too
static void test_compose_prompt(void) {
    Settings s;
    settings_defaults(&s);
    for (int kana = 0; kana < 2; kana++) {
        UiView v;
        ui_view_init(&v, &s);
        v.kana.on = kana;
        for (int what = 1; what <= 2; what++) {
            v.kb_compose = what;
            v.kb_compose_text[0] = 0;
            CHECK(drawn_on(UI_PANEL_KEYBOARD, &v, ui_str(UIS_HOST_COMPOSE_PROMPT)) == (what == 1));
            CHECK(drawn_on(UI_PANEL_KEYBOARD, &v, ui_str(UIS_HOST_EDIT_NAME)) == (what == 2));
            snprintf(v.kb_compose_text, sizeof v.kb_compose_text, "my name");
            CHECK(drawn_on(UI_PANEL_KEYBOARD, &v, "my name"));
        }
    }
}

// Native (1.4.0): the flat window's overlays (ui/panel_flat.c) inside their buffers at every window size they get:
// the Quick Menu's card at its layout's sizes, the keyboard as wide as a window, the stats box with long lines
static void test_flat_overlays(void) {
    static const int SIZES[][2] = { { 1920, 1080 }, { 1440, 1080 }, { 1920, 804 }, { 3440, 1440 }, { 3840, 2160 },
                                    { 486, 1080 }, { 640, 360 }, { 200, 120 } };
    for (size_t i = 0; i < sizeof(SIZES) / sizeof(SIZES[0]); i++) {
        int W = SIZES[i][0], H = SIZES[i][1];
        for (int rows = 2; rows <= 15; rows += 13) {
            FlatUiMenuLayout l;
            flatui_menu_layout(W, H, rows, &l);
            UiFlatMenu m;
            memset(&m, 0, sizeof(m));
            m.title = "Quick Menu";
            m.rows = rows;
            for (int r = 0; r < rows; r++) {
                m.label[r] = r % 2 ? "A row with a label long enough to be cut short at the card's edge" : "Stats";
                m.icon[r] = 1 + r % 10;
                m.value[r] = r == 0 ? "Compact" : NULL;
                m.dim[r] = r == 1;
            }
            m.sel = 0;
            m.hover = 1;
            m.scale = l.scale;
            m.titleH = l.titleH;
            m.rowH = l.rowH;
            Guarded g = guarded(l.w, l.h);
            UiCanvas cv;
            ui_cv_init(&cv, g.px, g.w, g.h);
            ui_draw_flat_menu(&cv, &m);
            CHECK(guard_ok(&g) && premultiplied_ok(&g) && ink_pixels(&g) > 0);
            // the corners left undrawn (the copy leaves them out), at any card big enough to round (a 200x120
            // window's fifteen rows are a tenth of the size)
            if (l.scale >= 0.25f) CHECK(g.px[3] == 0 && g.px[(size_t)(g.w - 1) * 4 + 3] == 0);
            free(g.base);
        }
        FlatUiKbLayout kl;
        flatui_kb_layout(W, H, &kl);
        for (int map = 0; map < KB_MAP_COUNT; map++) {
            UiView v;
            memset(&v, 0, sizeof(v));
            v.kb_map = map;
            v.kb_hide_key = 1;
            v.kb_oneshot = 0x01;
            v.kb_locked = 0x02;
            v.kb_caps = 1;
            v.kb_compose = map == 1;
            snprintf(v.kb_compose_text, sizeof(v.kb_compose_text), "%s", "typed for the PC");
            v.hover.kind = UI_HIT_KEY;
            v.hover.a = 40;
            Guarded g = guarded(kl.w, kl.h);
            UiCanvas cv;
            ui_cv_init(&cv, g.px, g.w, g.h);
            ui_draw_flat_keyboard(&cv, &v);
            CHECK(guard_ok(&g) && premultiplied_ok(&g) && ink_pixels(&g) > 0);
            free(g.base);
        }
        Guarded g = guarded((int)(0.6f * W), (int)(0.6f * H));
        UiCanvas cv;
        ui_cv_init(&cv, g.px, g.w, g.h);
        int bw = 0, bh = 0;
        char text[1024];
        snprintf(text, sizeof(text), "Display 90 Hz, 90 fps\nVideo 3440x1440, 60 fps\n%s\n\n%s", "Decoded 1234, dropped 5, decode 3.1 ms and a clause far too long for the box it is in, which is cut",
                 "Audio: 2ch, 40 ms buffered");
        ui_draw_flat_stats(&cv, text, (float)H / 720.0f, &bw, &bh);
        CHECK(guard_ok(&g) && premultiplied_ok(&g) && bw > 0 && bh > 0 && bw <= g.w && bh <= g.h);
        // Native (1.4.0): see-through like the keyboard: the sheet at about half (a pixel in its left margin), the text
        // opaque (some pixel of it), nothing drawn outside the box
        {
            const uint8_t* m = g.px + ((size_t)(bh / 2) * (size_t)g.w + 4) * 4;
            CHECK(m[3] == (UI_FLAT_STATS_SHEET >> 24) && m[3] >= 0x66 && m[3] <= 0x99);
            int opaque = 0;
            for (int yy = 0; yy < bh && !opaque; yy++)
                for (int xx = 0; xx < bw && !opaque; xx++) opaque = g.px[((size_t)yy * (size_t)g.w + (size_t)xx) * 4 + 3] == 0xFF;
            // (type under a few pixels never gets a fully covered pixel; a box as wide as the canvas has nothing beside it)
            if (H >= 720) CHECK(opaque);
            if (bh + 2 < g.h) CHECK(g.px[((size_t)(bh + 2) * (size_t)g.w + 4) * 4 + 3] == 0);
            if (bw + 2 < g.w) CHECK(g.px[((size_t)2 * (size_t)g.w + (size_t)bw + 2) * 4 + 3] == 0);
        }
        ui_draw_flat_stats(&cv, "", 1.0f, &bw, &bh);
        CHECK(bw == 0 && bh == 0);
        free(g.base);
    }
}

// Native (lane qmpic): the flat window's Picture page: see-through (the stats box's sheet), each track row's line, its
// tick at the picture as streamed and its thumb where the value puts it, Sharpen's value in its pill, no track on a
// plain row; HDR's notches. At the sizes the card gets.
static void test_flat_picture_card(void) {
    static const int SIZES[][2] = { { 1920, 1080 }, { 1280, 720 }, { 3840, 2160 }, { 640, 360 } };
    for (size_t i = 0; i < sizeof(SIZES) / sizeof(SIZES[0]); i++) {
        for (int hdr = 0; hdr <= 1; hdr++) {
            int rows = hdr ? FLATUI_PIC_IDS : 7;
            FlatUiMenuLayout l;
            flatui_menu_layout_picture(SIZES[i][0], SIZES[i][1], rows, &l);
            UiFlatMenu m;
            memset(&m, 0, sizeof(m));
            m.title = "Picture";
            m.rows = rows;
            m.sel = 1;
            m.hover = -1;
            m.scale = l.scale;
            m.titleH = l.titleH;
            m.rowH = l.rowH;
            m.seeThrough = 1;
            flatui_menu_track_span(&l, &m.trackX0, &m.trackX1);
            static const char* LABELS[] = { "Brightness", "Contrast", "Gamma", "Saturation", "Sharpen", "HDR brightness",
                                            "Black level", "HDR saturation", "Reset", "Back" };
            for (int r = 0; r < rows; r++) {
                int id = hdr ? r : (r < 5 ? r : r + 3);
                m.label[r] = LABELS[id];
                if (flatui_pic_is_track(id)) {
                    m.hasTrack[r] = 1;
                    m.track[r] = id == 0 ? 0.75f : id == 5 ? 0.0f : 0.25f;   // brightness +25, HDR brightness Auto
                    m.mark[r] = flatui_pic_mark(id);
                    m.notches[r] = flatui_pic_notches(id, m.notch[r], UI_FLAT_MENU_NOTCHES);
                    m.value[r] = id == 5 ? "Auto" : "+25";
                }
                else if (id == 4) m.value[r] = "Normal";
                else if (id == 9) m.icon[r] = UI_FLAT_ICON_BACK;
            }
            Guarded g = guarded(l.w, l.h);
            UiCanvas cv;
            ui_cv_init(&cv, g.px, g.w, g.h);
            ui_draw_flat_menu(&cv, &m);
            CHECK(guard_ok(&g) && premultiplied_ok(&g) && ink_pixels(&g) > 0);
            const uint8_t* px = g.px;
            // the sheet at the stats box's alpha (a pixel left of the first row's label, in its margin)
            const uint8_t* sh = px + ((size_t)(l.titleH / 3) * (size_t)g.w + (size_t)(6 * l.scale + 1)) * 4;
            CHECK(sh[3] == (UI_FLAT_STATS_SHEET >> 24));
            if (l.scale < 0.9f) {
                free(g.base);
                continue;
            }
            for (int r = 0; r < rows; r++) {
                int cy = l.titleH + l.rowH * r + l.rowH / 2;
                // the thumb's middle: opaque white
                int tx = (int)(m.trackX0 + (m.trackX1 - m.trackX0) * m.track[r]);
                const uint8_t* t = px + ((size_t)cy * (size_t)g.w + (size_t)tx) * 4;
                // the track's far end (no thumb there): the line, not the sheet
                const uint8_t* e = px + ((size_t)cy * (size_t)g.w + (size_t)(m.trackX1 - 2)) * 4;
                // a little above the line at the tick (the brightness's middle): the tick's ink, the sheet elsewhere
                if (m.hasTrack[r]) {
                    CHECK(t[3] == 0xFF && t[0] > 0xF0);
                    CHECK(e[3] > sh[3] && e[0] > sh[0]);
                    if (m.mark[r] >= 0.0f) {
                        int mx = (int)(m.trackX0 + (m.trackX1 - m.trackX0) * m.mark[r] + 0.5f);
                        const uint8_t* k = px + ((size_t)(cy - (int)(9 * l.scale)) * (size_t)g.w + (size_t)mx) * 4;
                        const uint8_t* off = px + ((size_t)(cy - (int)(9 * l.scale)) * (size_t)g.w + (size_t)(mx + (int)(30 * l.scale))) * 4;
                        CHECK(k[0] > off[0] + 0x40);
                    }
                    if (hdr && r == FLATUI_PIC_HDR_BLACK) {
                        // All 11 notches (-50..+50 every 10), including +40 at index 9 (well clear of thumb at 0.25)
                        CHECK(m.notches[r] == 11);
                        int nx = (int)(m.trackX0 + (m.trackX1 - m.trackX0) * m.notch[r][9] + 0.5f);
                        const uint8_t* n = px + ((size_t)(cy - (int)(5 * l.scale)) * (size_t)g.w + (size_t)nx) * 4;
                        CHECK(n[0] > sh[0] + 0x20);
                    }
                }
                else if (r != m.sel) {
                    // no line across a row without a track (Sharpen's pill is at the far right, past the track's end)
                    const uint8_t* mid = px + ((size_t)cy * (size_t)g.w + (size_t)((m.trackX0 + m.trackX1) / 2)) * 4;
                    CHECK(mid[3] == sh[3]);
                }
            }
            free(g.base);
        }
    }
}

int main(void) {
    ui_panels_set_assets_dir(MLXR_ASSETS_DIR);
    test_flat_picture_card();
    test_cards();
    test_host_sheet();
    test_host_macro_pages();
    test_host_pc_page();
    test_compose_prompt();
    test_all_panels_scales();
    test_cog_rows_present();
    test_cog_hits_agree_with_xr_layout();
    test_glow_row();
    test_stats_row();
    test_other_panels_hits();
    test_report_toast_lists();
    test_state_sweep();
    test_rows_read_settings();
    test_atlas();
    test_access_tab();
    test_eyecal_row();
    test_flat_overlays();
    ui_panels_shutdown();
    return checksDone(
#ifdef UI_ASAN
        "ui_panels_asan"
#else
        "ui_panels"
#endif
    );
}
