// The report sheet, the toast, the clock strip and the native launcher's
// lists. Report, toast and clock follow XrPanels.ReportSheet / Toast /
// ClockStrip; the PC and app lists have no upstream counterpart (Moonlight's
// Android UI is a Leanback activity) and are written to match the sheet style. GPLv3.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "panels_int.h"
#include "xr_layout.h"

// ---- helpers -------------------------------------------------------------------------------

static void draw_wrapped(Dc* dc, float size, float x, float first_baseline, float step, float room,
                         uint32_t c, const char* text, int max_lines) {
    UiTextLine lines[16];
    int n = ui_text_wrap(dc->font, UI_WEIGHT_REGULAR, size * dc->k, text, room * dc->k, lines, 16);
    if (n > 16) n = 16;
    for (int i = 0; i < n && i < max_lines; i++) {
        char buf[512];
        int len = lines[i].len < 511 ? lines[i].len : 511;
        memcpy(buf, text + lines[i].start, (size_t)len);
        buf[len] = 0;
        dc_text(dc, UI_WEIGHT_REGULAR, size, x, first_baseline + (float)i * step, UI_ALIGN_LEFT, c, buf);
    }
}

// ---- report sheet -------------------------------------------------------------------------------

#define REPORT_PAD 14.0f

static void field_box(Dc* dc, float x0, float y0, float x1, float y1, int focused, int hot) {
    dc_fill_rrect(dc, x0, y0, x1, y1, 12.0f, focused ? 0x1EFFFFFFu : 0x12FFFFFFu);
    dc_stroke_rrect(dc, x0, y0, x1, y1, 12.0f, focused ? 3.0f : 2.0f,
                    focused ? 0xEEFFFFFFu : hot ? 0x99FFFFFFu : 0x50FFFFFFu);
}

static void caret(Dc* dc, float x, float top, float height) {
    dc_fill_rrect(dc, x, top + height * 0.12f, x + 2.5f, top + height * 0.92f, 0.0f, 0xEEFFFFFFu);
}

static void report_button(Dc* dc, float l, float r, const char* text, int live, int primary, int hot) {
    float x0 = l * dc->nw, x1 = r * dc->nw, y0 = REPORT_BTN_T * dc->nh, y1 = REPORT_BTN_B * dc->nh;
    uint32_t ink = live ? 0xEEFFFFFFu : 0x40FFFFFFu;
    if (live && (hot || primary)) dc_fill_rrect(dc, x0, y0, x1, y1, 16.0f, hot ? 0x38FFFFFFu : 0x18FFFFFFu);
    dc_stroke_rrect(dc, x0, y0, x1, y1, 16.0f, live && hot ? 5.0f : 3.0f, ink);
    dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 28.0f, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (x1 - x0) - 24.0f,
                       live ? 0xFFFFFFFFu : 0x50FFFFFFu, text);
}

// Native (lane sentry-reports): a pill on the sheet (the tabs, See What's Sent), lit when chosen
static void report_pill(Dc* dc, float l, float t, float r, float b, const char* text, int chosen, int hot, float size) {
    float x0 = l * dc->nw, x1 = r * dc->nw, y0 = t * dc->nh, y1 = b * dc->nh;
    if (chosen || hot) dc_fill_rrect(dc, x0, y0, x1, y1, (y1 - y0) * 0.5f, chosen ? 0x30FFFFFFu : 0x1CFFFFFFu);
    dc_stroke_rrect(dc, x0, y0, x1, y1, (y1 - y0) * 0.5f, hot ? 4.0f : 2.0f, chosen || hot ? 0xEEFFFFFFu : 0x60FFFFFFu);
    dc_text_fit_center(dc, UI_WEIGHT_REGULAR, size, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (x1 - x0) - 28.0f,
                       chosen || hot ? 0xFFFFFFFFu : 0xB0FFFFFFu, text);
}

static const char* report_button_text(const UiReport* r, int zone) {
    switch (zone) {
    case REPORT_ZONE_CANCEL:
        if (r->face == REPORT_FACE_CONSENT) return ui_str(UIS_CANCEL);
        if (r->kind == REPORT_KIND_CRASH) return ui_str(r->remote ? UIS_REPORT_DONT_SEND : UIS_REPORT_CLOSE);
        return ui_str(UIS_CANCEL);
    case REPORT_ZONE_SEND: return ui_str(UIS_REPORT_SEND);
    case REPORT_ZONE_ZIP:
        // a Crash's Save, and the one Save of a build that cannot send: the zip
        return ui_str(r->kind == REPORT_KIND_CRASH || !r->remote ? UIS_REPORT_SAVE_CRASH : UIS_NATIVE_REPORT_ZIP);
    case REPORT_ZONE_UPLOAD: return ui_str(UIS_REPORT_UPLOAD);
    default: return "";
    }
}

// Native (lane sentry-reports, 1.4.0): the chips' words, in reportChips order
static const UiStr AREA_CHIPS[REPORT_AREA_CHIPS] = { UIS_REPORT_AREA_STREAMING, UIS_REPORT_AREA_DISPLAY, UIS_REPORT_AREA_CONTROLS,
                                                     UIS_REPORT_AREA_AUDIO, UIS_REPORT_AREA_LAUNCHER, UIS_REPORT_AREA_OTHER };
static const UiStr DURING_CHIPS[REPORT_DURING_CHIPS] = { UIS_REPORT_DURING_STREAM, UIS_REPORT_DURING_MENU, UIS_REPORT_DURING_START };

static int utf8_count(const char* s) {
    int n = 0;
    for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

#define PREVIEW_LINES 10
#define NOTE_ROWS 6

void ui_draw_report(UiCanvas* cv, const UiReport* r, UiHits* hits) {
    UiView view;
    memset(&view, 0, sizeof view);
    Dc dc;
    dc_init(&dc, cv, hits, &view, REPORT_TEX_W, REPORT_TEX_H);
    if (!dc.font) return;
    const char* note = r->note ? r->note : "";
    const float left = REPORT_FIELD_L * dc.nw, right = REPORT_FIELD_R * dc.nw;
    const int crash = r->kind == REPORT_KIND_CRASH, feature = r->kind == REPORT_KIND_FEATURE;
    const int consent = r->face == REPORT_FACE_CONSENT;
    const int preview = r->face == REPORT_FACE_PREVIEW && r->preview, busy = r->face == REPORT_FACE_BUSY;

    dc_sheet(&dc, 32.0f, 0xF0141416u);
    if (crash) {
        // what happened and what to do now, where the tabs are for the others
        char cut[200];
        const char* head = r->headline && *r->headline ? r->headline : ui_str(UIS_REPORT_CRASH_UNEXPECTED);
        ui_text_ellipsize(dc.font, UI_WEIGHT_REGULAR, 30.0f * dc.k, head, (right - left) * dc.k, UI_ELLIPSIZE_END, cut, sizeof cut, NULL);
        dc_text(&dc, UI_WEIGHT_REGULAR, 30.0f, dc.nw * 0.5f, 0.07f * dc.nh, UI_ALIGN_CENTER, 0xFFFFFFFFu, cut);
        if (r->hint && *r->hint) {
            ui_text_ellipsize(dc.font, UI_WEIGHT_REGULAR, 19.0f * dc.k, r->hint, (right - left) * dc.k, UI_ELLIPSIZE_END, cut, sizeof cut, NULL);
            dc_text(&dc, UI_WEIGHT_REGULAR, 19.0f, dc.nw * 0.5f, 0.118f * dc.nh, UI_ALIGN_CENTER, 0xB0FFFFFFu, cut);
        }
    } else {
        // Report a Problem and Suggest a Feature: the note stays when the tab changes
        const float gap = 0.01f;
        const int live = !busy && !consent;
        report_pill(&dc, REPORT_FIELD_L, REPORT_TAB_T, REPORT_TAB_MID - gap, REPORT_TAB_B, ui_str(UIS_REPORT_TAB_PROBLEM), !feature,
                    live && r->hover == REPORT_ZONE_TAB_PROBLEM, 26.0f);
        report_pill(&dc, REPORT_TAB_MID + gap, REPORT_TAB_T, REPORT_FIELD_R, REPORT_TAB_B, ui_str(UIS_REPORT_TAB_FEATURE), feature,
                    live && r->hover == REPORT_ZONE_TAB_FEATURE, 26.0f);
        if (live) {
            dc_hit_uv(&dc, UI_HIT_FIELD, REPORT_ZONE_TAB_PROBLEM, 0, REPORT_FIELD_L, REPORT_TAB_T, REPORT_TAB_MID - gap, REPORT_TAB_B, 1);
            dc_hit_uv(&dc, UI_HIT_FIELD, REPORT_ZONE_TAB_FEATURE, 0, REPORT_TAB_MID + gap, REPORT_TAB_T, REPORT_FIELD_R, REPORT_TAB_B, 1);
        }
    }

    // the field: the note, or what is sent, or a word while the report is made or sent, or the first Send's screen
    float nt = REPORT_NOTE_T * dc.nh, nb = REPORT_NOTE_B * dc.nh, pb = REPORT_PREVIEW_B * dc.nh;
    float line_h = ((nb - nt) - 2.0f * REPORT_PAD) / NOTE_ROWS;
    float text_w = (right - left) - 2.0f * REPORT_PAD;
    const float hint_in = 8.0f;
    if (consent) {
        field_box(&dc, left, nt, right, pb, 0, 0);
        draw_wrapped(&dc, 25.0f, left + 2.0f * REPORT_PAD, nt + 3.0f * REPORT_PAD + 20.0f, 36.0f, text_w - 2.0f * REPORT_PAD,
                     0xF0FFFFFFu, ui_str(UIS_REPORT_CONSENT), 6);
    } else if (busy) {
        field_box(&dc, left, nt, right, pb, 0, 0);
        dc_text_fit_center(&dc, UI_WEIGHT_REGULAR, 28.0f, dc.nw * 0.5f, (nt + pb) * 0.5f, text_w, 0xC0FFFFFFu,
                           r->preview ? r->preview : ui_str(UIS_REPORT_PREPARING));
    } else if (preview) {
        UiTextLine lines[256];
        int n = ui_text_wrap(dc.font, UI_WEIGHT_REGULAR, 20.0f * dc.k, r->preview, text_w * dc.k, lines, 256);
        if (n > 256) n = 256;
        int pages = n > 0 ? (n + PREVIEW_LINES - 1) / PREVIEW_LINES : 1;
        int page = r->page < 0 ? 0 : r->page % pages;
        char label[160];
        snprintf(label, sizeof label, ui_str(UIS_REPORT_PREVIEW_LABEL), page + 1, pages);
        dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, 21.0f, left, nt - 12.0f, right - left, 0xB0FFFFFFu, label);
        field_box(&dc, left, nt, right, pb, 0, r->hover == REPORT_ZONE_NOTE);
        float step = ((pb - nt) - 2.0f * REPORT_PAD) / PREVIEW_LINES;
        for (int i = page * PREVIEW_LINES; i < n && i < (page + 1) * PREVIEW_LINES; i++) {
            char buf[512];
            int len = lines[i].len < 511 ? lines[i].len : 511;
            memcpy(buf, r->preview + lines[i].start, (size_t)len);
            buf[len] = 0;
            dc_text(&dc, UI_WEIGHT_REGULAR, 20.0f, left + REPORT_PAD, nt + REPORT_PAD + (float)(i - page * PREVIEW_LINES) * step + step * 0.8f,
                    UI_ALIGN_LEFT, 0xE0FFFFFFu, buf);
        }
        dc_hit_uv(&dc, UI_HIT_FIELD, REPORT_ZONE_NOTE, 0, REPORT_FIELD_L, REPORT_NOTE_T, REPORT_FIELD_R, REPORT_PREVIEW_B, 1);
    } else {
        UiStr label = crash ? UIS_REPORT_CRASH_LABEL : feature ? UIS_REPORT_FEATURE_LABEL : UIS_REPORT_NOTE_LABEL;
        dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, 21.0f, left, nt - 12.0f, right - left, 0xB0FFFFFFu, ui_str(label));
        field_box(&dc, left, nt, right, nb, r->focus == REPORT_ZONE_NOTE, r->hover == REPORT_ZONE_NOTE);
        if (!note[0]) {
            if (!crash)
                dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, 25.0f, left + REPORT_PAD + hint_in, nt + REPORT_PAD + line_h * 0.78f,
                                 text_w - hint_in, 0x60FFFFFFu, ui_str(feature ? UIS_REPORT_FEATURE_HINT : UIS_REPORT_NOTE_HINT));
            if (r->focus == REPORT_ZONE_NOTE) caret(&dc, left + REPORT_PAD, nt + REPORT_PAD, line_h);
        } else {
            UiTextLine lines[64];
            int n = ui_text_wrap(dc.font, UI_WEIGHT_REGULAR, 25.0f * dc.k, note, text_w * dc.k, lines, 64);
            int have = n > 64 ? 64 : n;
            int first = have > NOTE_ROWS ? have - NOTE_ROWS : 0;
            for (int i = first; i < have; i++) {
                char buf[512];
                int len = lines[i].len < 511 ? lines[i].len : 511;
                memcpy(buf, note + lines[i].start, (size_t)len);
                buf[len] = 0;
                dc_text(&dc, UI_WEIGHT_REGULAR, 25.0f, left + REPORT_PAD, nt + REPORT_PAD + (float)(i - first) * line_h + line_h * 0.78f,
                        UI_ALIGN_LEFT, 0xFFFFFFFFu, buf);
            }
            if (r->focus == REPORT_ZONE_NOTE && have > 0) {
                float w = lines[have - 1].width / dc.k;
                caret(&dc, left + REPORT_PAD + w + 2.0f, nt + REPORT_PAD + (float)(have - 1 - first) * line_h, line_h);
            }
        }
        dc_hit_uv(&dc, UI_HIT_FIELD, REPORT_ZONE_NOTE, 0, REPORT_FIELD_L, REPORT_NOTE_T, REPORT_FIELD_R, REPORT_NOTE_B, 1);

        // under the field: the warning, and a suggestion's count
        const float gy = REPORT_GUARD_Y * dc.nh;
        dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, 18.0f, left + 4.0f, gy, (right - left) * 0.7f, 0x90FFFFFFu, ui_str(UIS_REPORT_NO_NAMES));
        if (r->note_max > 0) {
            char count[32];
            int used = utf8_count(note);
            snprintf(count, sizeof count, "%d / %d", used, r->note_max);
            dc_text(&dc, UI_WEIGHT_REGULAR, 18.0f, right - 4.0f, gy, UI_ALIGN_RIGHT, used > r->note_max ? 0xFFFF8070u : 0x90FFFFFFu, count);
        }
        // the kind's chips: Area, Happened During (optional; a press on the chosen one clears it)
        int nchips = reportChips(r->kind);
        if (nchips > 0) {
            const float ct = REPORT_CHIP_T * dc.nh, cb = REPORT_CHIP_B * dc.nh;
            dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, 20.0f, left + 4.0f, (ct + cb) * 0.5f + 7.0f,
                             (reportChipStart(r->kind) - REPORT_FIELD_L) * dc.nw - 12.0f, 0xB0FFFFFFu,
                             ui_str(feature ? UIS_REPORT_AREA : UIS_REPORT_DURING));
            for (int i = 0; i < nchips && i < REPORT_CHIPS_MAX; i++) {
                float l, rr;
                reportChipSpan(r->kind, i, &l, &rr);
                report_pill(&dc, l, REPORT_CHIP_T, rr, REPORT_CHIP_B, ui_str(feature ? AREA_CHIPS[i] : DURING_CHIPS[i]), r->chip == i + 1,
                            r->hover == REPORT_ZONE_CHIP + i, 19.0f);
                dc_hit_uv(&dc, UI_HIT_FIELD, REPORT_ZONE_CHIP + i, 0, l, REPORT_CHIP_T, rr, REPORT_CHIP_B, 1);
            }
        }
    }

    // what goes, and where; See What's Sent (and Back from it) beside it when the build can send
    const int see = r->remote && !busy && !consent;
    const float words_r = see ? REPORT_SEE_L * dc.nw - 16.0f : right;
    char goes[400];
    goes[0] = 0;
    if (consent || busy) {
        // the screen says it all
    } else if (preview) {
        if (r->log_lines > 0 && r->log_name)
            snprintf(goes, sizeof goes, ui_str(UIS_REPORT_PREVIEW_LOGS), r->log_lines, r->log_name, r->vrtiming_lines);
        else snprintf(goes, sizeof goes, "%s", ui_str(UIS_REPORT_PREVIEW_NOTHING));
    } else if (!r->remote) {
        snprintf(goes, sizeof goes, "%s", ui_str(UIS_REPORT_NO_DSN));
    } else {
        UiStr w = crash ? UIS_REPORT_GOES_CRASH_SEND : feature ? UIS_REPORT_GOES_FEATURE_SEND : UIS_REPORT_GOES_SEND;
        snprintf(goes, sizeof goes, "%s", ui_str(w));
    }
    if (goes[0]) draw_wrapped(&dc, 18.0f, left, 0.695f * dc.nh, 22.0f, words_r - left, 0x99FFFFFFu, goes, 3);
    if (see) {
        report_pill(&dc, REPORT_SEE_L, REPORT_SEE_T, REPORT_SEE_R, REPORT_SEE_B, ui_str(preview ? UIS_REPORT_BACK : UIS_REPORT_SEE), 0,
                    r->hover == REPORT_ZONE_SEE, 24.0f);
        dc_hit_uv(&dc, UI_HIT_FIELD, REPORT_ZONE_SEE, 0, REPORT_SEE_L, REPORT_SEE_T, REPORT_SEE_R, REPORT_SEE_B, 1);
    }

    int zones[REPORT_BUTTONS_MAX];
    int nbtn = reportButtons(r->kind, r->face, r->remote, zones);
    for (int i = 0; i < nbtn; i++) {
        float l, rr;
        reportButtonSpan(nbtn, i, &l, &rr);
        int live = 1, primary = 0;
        if (zones[i] == REPORT_ZONE_SEND) { live = r->can_send; primary = !r->remote; }
        if (zones[i] == REPORT_ZONE_ZIP && !r->remote && !crash) { live = 1; primary = 1; }
        if (zones[i] == REPORT_ZONE_UPLOAD) { live = consent || r->can_upload; primary = 1; }
        report_button(&dc, l, rr, report_button_text(r, zones[i]), live, primary, r->hover == zones[i]);
        dc_hit_uv(&dc, UI_HIT_FIELD, zones[i], 0, l, REPORT_BTN_T, rr, REPORT_BTN_B, live);
    }
}

// ---- toast and clock -----------------------------------------------------------------------------

// Draws the toast and returns 1 when any of its text had to be cut (an ellipsis)
static int toast_draw(UiCanvas* cv, const char* text, const char* more, int more_is_path) {
    UiView view;
    memset(&view, 0, sizeof view);
    Dc dc;
    dc_init(&dc, cv, NULL, &view, TOAST_TEX_W, TOAST_TEX_H);
    if (!dc.font || !text) return 0;
    dc_sheet(&dc, 40.0f, 0xF0141416u);
    const float room = TOAST_TEX_W - 80.0f, mid = TOAST_TEX_W * 0.5f;
    char cut[512];
    int was_cut = 0, t = 0;
    // Native (1.3.3): a long notice (the refresh rate ones) gets a little smaller, then
    // takes two lines, before anything is cut
    float size = 44.0f;
    while (size > 38.0f && dc_text_width(&dc, UI_WEIGHT_REGULAR, size, text) > room) size -= 1.0f;
    if (!more || !*more) {
        UiTextLine lines[8];
        int n = dc_text_width(&dc, UI_WEIGHT_REGULAR, size, text) > room
                    ? ui_text_wrap(dc.font, UI_WEIGHT_REGULAR, size * dc.k, text, room * dc.k, lines, 8)
                    : 1;
        if (n <= 1) {
            ui_text_ellipsize(dc.font, UI_WEIGHT_REGULAR, size * dc.k, text, room * dc.k, UI_ELLIPSIZE_END, cut, sizeof cut, &t);
            was_cut |= t;
            dc_text_center(&dc, UI_WEIGHT_REGULAR, size, mid, TOAST_TEX_H * 0.5f, 0xFFFFFFFFu, cut);
            return was_cut;
        }
        // a break after a full stop, colon or comma reads better than one wherever the width
        // runs out: the one nearest the middle with both halves fitting
        {
            int len = (int)strlen(text), best = -1;
            for (int i = 1; i + 1 < len; i++) {
                if (text[i + 1] != ' ' || (text[i] != '.' && text[i] != ':' && text[i] != ',')) continue;
                if (ui_text_width(dc.font, UI_WEIGHT_REGULAR, size * dc.k, text, i + 1) > room * dc.k) continue;
                if (ui_text_width(dc.font, UI_WEIGHT_REGULAR, size * dc.k, text + i + 2, -1) > room * dc.k) continue;
                if (best < 0 || abs(2 * i - len) < abs(2 * best - len)) best = i;
            }
            if (best > 0) {
                lines[0].start = 0;
                lines[0].len = best + 1;
                lines[1].start = best + 2;
            }
        }
        for (int i = 0; i < 2; i++) {
            // the second line carries the rest, cut only if a third would be needed
            const char* from = text + lines[i].start;
            size_t len = i == 1 ? strlen(from) : (size_t)lines[i].len;
            char line[512];
            if (len > sizeof line - 1) len = sizeof line - 1;
            memcpy(line, from, len);
            line[len] = 0;
            while (len > 0 && line[len - 1] == ' ') line[--len] = 0;
            ui_text_ellipsize(dc.font, UI_WEIGHT_REGULAR, size * dc.k, line, room * dc.k, UI_ELLIPSIZE_END, cut, sizeof cut, &t);
            was_cut |= t;
            dc_text_center(&dc, UI_WEIGHT_REGULAR, size, mid, TOAST_TEX_H * (i == 0 ? 0.33f : 0.67f), 0xFFFFFFFFu, cut);
        }
        return was_cut;
    }
    ui_text_ellipsize(dc.font, UI_WEIGHT_REGULAR, size * dc.k, text, room * dc.k, UI_ELLIPSIZE_END, cut, sizeof cut, &t);
    was_cut |= t;
    dc_text(&dc, UI_WEIGHT_REGULAR, size, mid, TOAST_TEX_H * 0.44f, UI_ALIGN_CENTER, 0xFFFFFFFFu, cut);
    // a path is what the second line most often carries, and its end is the
    // part that matters, so it gets smaller before it gets cut
    float more_size = 32.0f;
    while (more_size > 22.0f && dc_text_width(&dc, UI_WEIGHT_REGULAR, more_size, more) > room) more_size -= 1.0f;
    ui_text_ellipsize(dc.font, UI_WEIGHT_REGULAR, more_size * dc.k, more, room * dc.k,
                      more_is_path ? UI_ELLIPSIZE_MIDDLE : UI_ELLIPSIZE_END, cut, sizeof cut, &t);
    was_cut |= t;
    dc_text(&dc, UI_WEIGHT_REGULAR, more_size, mid, TOAST_TEX_H * 0.78f, UI_ALIGN_CENTER, 0xB0FFFFFFu, cut);
    return was_cut;
}

void ui_draw_toast(UiCanvas* cv, const char* text, const char* more, int more_is_path) {
    toast_draw(cv, text, more, more_is_path);
}

int ui_toast_cut(UiCanvas* cv, const char* text, const char* more) {
    return toast_draw(cv, text, more, 0);
}

// native (lane wave3-hud): the headset's battery at the left of the time (a cell filled to the
// percentage, a bolt on it while it charges, the number), and at the right a "Slow connection"
// pill while the stream is poor. Either is left out when there is nothing to say.
static void clock_battery(Dc* dc, int percent, int charging) {
    const float cy = COG_CLOCK_TEX_H * 0.5f, x0 = 16.0f, w = 30.0f, h = 16.0f;
    uint32_t fill = percent <= 10 ? 0xFFF87171u : percent <= 20 ? 0xFFFFB74Du : 0xFFFFFFFFu;
    dc_stroke_rrect(dc, x0, cy - h * 0.5f, x0 + w, cy + h * 0.5f, 3.5f, 2.0f, 0xB0FFFFFFu);
    dc_fill_rrect(dc, x0 + w + 1.5f, cy - 3.0f, x0 + w + 4.0f, cy + 3.0f, 1.0f, 0xB0FFFFFFu);
    float run = (w - 6.0f) * (float)(percent < 0 ? 0 : percent > 100 ? 100 : percent) / 100.0f;
    if (run > 1.0f) dc_fill_rrect(dc, x0 + 3.0f, cy - h * 0.5f + 3.0f, x0 + 3.0f + run, cy + h * 0.5f - 3.0f, 1.5f, fill);
    if (charging) {
        // a bolt over the cell, dark on the fill and edged light so it reads on either
        const float bx = x0 + w * 0.5f - 4.5f, by = cy - 7.0f;
        const float bolt[12] = { bx + 5.5f, by, bx, by + 8.0f, bx + 4.0f, by + 8.0f, bx + 3.0f, by + 14.0f,
                                 bx + 9.0f, by + 5.5f, bx + 5.0f, by + 5.5f };
        dc_fill_poly(dc, bolt, 6, 0xFF141416u);
        dc_polyline(dc, bolt, 6, 1.2f, 0xFFFFFFFFu, 1);
    }
    char text[16];
    snprintf(text, sizeof text, "%d%%", percent);
    dc_text_left_mid(dc, UI_WEIGHT_REGULAR, 20.0f, x0 + w + 12.0f, cy, 0xD0FFFFFFu, text);
}

void ui_draw_clock_strip(UiCanvas* cv, const UiClock* c) {
    UiView view;
    memset(&view, 0, sizeof view);
    Dc dc;
    dc_init(&dc, cv, NULL, &view, COG_CLOCK_TEX_W, COG_CLOCK_TEX_H);
    if (!dc.font || !c || !c->time) return;
    dc_fill_rrect(&dc, 1.0f, 1.0f, COG_CLOCK_TEX_W - 1.0f, COG_CLOCK_TEX_H - 1.0f, 20.0f, 0xF0141416u);
    dc_text_center(&dc, UI_WEIGHT_REGULAR, 26.0f, COG_CLOCK_TEX_W * 0.5f, COG_CLOCK_TEX_H * 0.5f, 0xD0FFFFFFu, c->time);
    if (c->battery >= 0) clock_battery(&dc, c->battery, c->charging);
    if (c->played && c->played[0]) {   // native (lane wristglance-160): where the slow connection pill goes
        dc_text_fit_center(&dc, UI_WEIGHT_REGULAR, 20.0f, 304.0f, COG_CLOCK_TEX_H * 0.5f, 128.0f, 0xD0FFFFFFu,
                           c->played);
    }
    if (c->slow) {
        const float x0 = 234.0f, x1 = COG_CLOCK_TEX_W - 10.0f, y0 = 9.0f, y1 = COG_CLOCK_TEX_H - 9.0f;
        dc_fill_rrect(&dc, x0, y0, x1, y1, (y1 - y0) * 0.5f, 0xFFFFB74Du);
        dc_text_fit_center(&dc, UI_WEIGHT_REGULAR, 15.0f, (x0 + x1) * 0.5f, COG_CLOCK_TEX_H * 0.5f, (x1 - x0) - 12.0f,
                           0xFF141416u, ui_str(UIS_NATIVE_SLOW_CONN));
    }
}

void ui_draw_clock(UiCanvas* cv, const char* line) {
    UiClock c = { line, -1, 0, 0, NULL };
    ui_draw_clock_strip(cv, &c);
}

// ---- launcher lists ------------------------------------------------------------------------------------

#define L_W 1024.0f
#define L_H 640.0f
#define ROW_X0 40.0f
#define ROW_X1 984.0f
#define ROW_PITCH 92.0f
#define ROW_H 82.0f
#define PC_ROW_Y0 96.0f
#define FOOT_Y0 574.0f
#define FOOT_Y1 618.0f

static uint32_t state_colour(int state) {
    return state == UI_PC_ONLINE ? 0xFF4ADE80u : state == UI_PC_REFRESHING ? 0xFFFFB74Du : 0xFF9CA3AFu;
}

static void footer_button(Dc* dc, int btn, float x0, float x1, const char* label, int enabled, int hot) {
    uint32_t ink = enabled ? 0xEEFFFFFFu : 0x40FFFFFFu;
    if (hot && enabled) dc_fill_rrect(dc, x0, FOOT_Y0, x1, FOOT_Y1, 14.0f, 0x28FFFFFFu);
    dc_stroke_rrect(dc, x0, FOOT_Y0, x1, FOOT_Y1, 14.0f, 3.0f, ink);
    dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 22.0f, (x0 + x1) * 0.5f, (FOOT_Y0 + FOOT_Y1) * 0.5f, (x1 - x0) - 16.0f, enabled ? 0xFFFFFFFFu : 0x50FFFFFFu, label);
    dc_hit(dc, UI_HIT_BUTTON, btn, 0, x0, FOOT_Y0, x1, FOOT_Y1, enabled);
}

static void page_controls(Dc* dc, int page, int count, const UiHover* hover) {
    int pages = (count + UI_LIST_ROWS - 1) / UI_LIST_ROWS;
    if (pages < 1) pages = 1;
    char buf[32];
    snprintf(buf, sizeof buf, ui_str(UIS_NATIVE_PAGE_OF), page + 1, pages);
    UiView hv;
    memset(&hv, 0, sizeof hv);
    hv.hover = *hover;
    Dc d2 = *dc;
    d2.v = &hv;
    // up and down are chevron buttons either side of the page number
    float ux0 = 740.0f, ux1 = 800.0f, dx0 = 924.0f, dx1 = 984.0f;
    int up_on = page > 0, down_on = page + 1 < pages;
    for (int i = 0; i < 2; i++) {
        float x0 = i ? dx0 : ux0, x1 = i ? dx1 : ux1;
        int on = i ? down_on : up_on;
        int btn = i ? UI_BTN_LIST_PAGE_DOWN : UI_BTN_LIST_PAGE_UP;
        uint32_t ink = on ? 0xEEFFFFFFu : 0x40FFFFFFu;
        if (on && dc_hover(&d2, UI_HIT_BUTTON, btn, -1)) dc_fill_rrect(dc, x0, FOOT_Y0, x1, FOOT_Y1, 14.0f, 0x28FFFFFFu);
        dc_stroke_rrect(dc, x0, FOOT_Y0, x1, FOOT_Y1, 14.0f, 3.0f, ink);
        float cx = (x0 + x1) * 0.5f, cy = (FOOT_Y0 + FOOT_Y1) * 0.5f;
        // chevron: up = ^, down = v
        float a = i ? -5.0f : 5.0f;
        float pts[6] = { cx - 11.0f, cy + a, cx, cy - a, cx + 11.0f, cy + a };
        dc_polyline(dc, pts, 3, 4.0f, ink, 0);
        dc_hit(dc, UI_HIT_BUTTON, btn, 0, x0, FOOT_Y0, x1, FOOT_Y1, on);
    }
    dc_text_center(dc, UI_WEIGHT_REGULAR, 22.0f, (ux1 + dx0) * 0.5f, (FOOT_Y0 + FOOT_Y1) * 0.5f, 0xB0FFFFFFu, buf);
}

static void monitor_icon(Dc* dc, float x, float cy, uint32_t ink) {
    dc_stroke_rrect(dc, x, cy - 20.0f, x + 50.0f, cy + 12.0f, 5.0f, 3.5f, ink);
    dc_line(dc, x + 25.0f, cy + 14.0f, x + 25.0f, cy + 21.0f, 3.5f, ink);
    dc_line(dc, x + 14.0f, cy + 22.0f, x + 36.0f, cy + 22.0f, 3.5f, ink);
}

static void row_card(Dc* dc, float y0, int selected, int hot) {
    dc_fill_rrect(dc, ROW_X0, y0, ROW_X1, y0 + ROW_H, 16.0f, hot ? 0x38FFFFFFu : 0x20FFFFFFu);
    dc_stroke_rrect(dc, ROW_X0, y0, ROW_X1, y0 + ROW_H, 16.0f, selected ? 3.5f : 2.0f, selected ? 0xFFFFFFFFu : 0x50FFFFFFu);
}

static void chevron_right(Dc* dc, float cx, float cy, uint32_t ink) {
    float pts[6] = { cx - 5.0f, cy - 11.0f, cx + 5.0f, cy, cx - 5.0f, cy + 11.0f };
    dc_polyline(dc, pts, 3, 4.0f, ink, 0);
}

void ui_draw_pc_list(UiCanvas* cv, const UiPcList* l, UiHits* hits) {
    UiView view;
    memset(&view, 0, sizeof view);
    view.hover = l->hover;
    Dc dc;
    dc_init(&dc, cv, hits, &view, 1024, 640);
    if (!dc.font) return;
    dc_sheet(&dc, 32.0f, 0xF0141416u);
    dc_text(&dc, UI_WEIGHT_MEDIUM, 36.0f, ROW_X0 + 8.0f, 62.0f, UI_ALIGN_LEFT, 0xFFFFFFFFu, ui_str(UIS_NATIVE_PC_LIST_TITLE));
    dc_fill_rrect(&dc, 20.0f, 78.0f, L_W - 20.0f, 80.0f, 0.0f, 0x30FFFFFFu);

    if (l->count == 0) {
        UiTextLine lines[4];
        const char* msg = ui_str(UIS_NATIVE_PC_NONE);
        int n = ui_text_wrap(dc.font, UI_WEIGHT_REGULAR, 24.0f * dc.k, msg, 700.0f * dc.k, lines, 4);
        for (int i = 0; i < n && i < 4; i++) {
            char buf[256];
            int len = lines[i].len < 255 ? lines[i].len : 255;
            memcpy(buf, msg + lines[i].start, (size_t)len);
            buf[len] = 0;
            dc_text(&dc, UI_WEIGHT_REGULAR, 24.0f, L_W * 0.5f, 270.0f + (float)i * 34.0f, UI_ALIGN_CENTER, 0xB0FFFFFFu, buf);
        }
    }
    int first = l->page * UI_LIST_ROWS;
    for (int i = 0; i < UI_LIST_ROWS && first + i < l->count; i++) {
        const UiPcItem* it = &l->items[first + i];
        float y0 = PC_ROW_Y0 + (float)i * ROW_PITCH, cy = y0 + ROW_H * 0.5f;
        int idx = first + i;
        row_card(&dc, y0, l->selected == idx, dc_hover(&dc, UI_HIT_LIST_ITEM, idx, -1));
        monitor_icon(&dc, ROW_X0 + 24.0f, cy, it->state == UI_PC_ONLINE ? 0xEEFFFFFFu : 0x90FFFFFFu);
        dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, 28.0f, ROW_X0 + 100.0f, cy - 2.0f, 520.0f, 0xFFFFFFFFu, it->name);
        dc_fill_circle(&dc, ROW_X0 + 107.0f, cy + 22.0f, 6.0f, state_colour(it->state));
        char st[96];
        const char* state = ui_str(it->state == UI_PC_ONLINE ? UIS_PC_ONLINE : it->state == UI_PC_REFRESHING ? UIS_PC_REFRESHING : UIS_PC_OFFLINE);
        snprintf(st, sizeof st, "%s  \xC2\xB7  %s", state, ui_str(it->paired ? UIS_NATIVE_PC_PAIRED : UIS_NATIVE_PC_NOT_PAIRED));
        dc_text(&dc, UI_WEIGHT_REGULAR, 19.0f, ROW_X0 + 122.0f, cy + 29.0f, UI_ALIGN_LEFT, 0xB0FFFFFFu, st);
        if (it->game_running) {
            float tw = dc_text_width(&dc, UI_WEIGHT_REGULAR, 18.0f, ui_str(UIS_NATIVE_PC_RUNNING)) + 28.0f;
            float x1 = ROW_X1 - 70.0f, x0 = x1 - tw;
            dc_stroke_rrect(&dc, x0, cy - 16.0f, x1, cy + 16.0f, 16.0f, 2.0f, 0xFF4ADE80u);
            dc_text_center(&dc, UI_WEIGHT_REGULAR, 18.0f, (x0 + x1) * 0.5f, cy, 0xFF4ADE80u, ui_str(UIS_NATIVE_PC_RUNNING));
        }
        chevron_right(&dc, ROW_X1 - 34.0f, cy, 0xB0FFFFFFu);
        dc_hit(&dc, UI_HIT_LIST_ITEM, idx, 0, ROW_X0, y0, ROW_X1, y0 + ROW_H, 1);
    }
    footer_button(&dc, UI_BTN_LIST_ADD, ROW_X0, 380.0f, ui_str(UIS_PC_ADD), 1, dc_hover(&dc, UI_HIT_BUTTON, UI_BTN_LIST_ADD, -1));
    page_controls(&dc, l->page, l->count, &l->hover);
}

void ui_draw_app_list(UiCanvas* cv, const UiAppList* l, UiHits* hits) {
    UiView view;
    memset(&view, 0, sizeof view);
    view.hover = l->hover;
    Dc dc;
    dc_init(&dc, cv, hits, &view, 1024, 640);
    if (!dc.font) return;
    dc_sheet(&dc, 32.0f, 0xF0141416u);
    dc_text_fit_left(&dc, UI_WEIGHT_MEDIUM, 34.0f, ROW_X0 + 8.0f, 52.0f, 800.0f, 0xFFFFFFFFu, l->pc_name ? l->pc_name : "");
    dc_text(&dc, UI_WEIGHT_REGULAR, 19.0f, ROW_X0 + 8.0f, 78.0f, UI_ALIGN_LEFT, 0xB0FFFFFFu, ui_str(UIS_APP_LIST_TITLE));
    dc_fill_rrect(&dc, 20.0f, 90.0f, L_W - 20.0f, 92.0f, 0.0f, 0x30FFFFFFu);

    if (l->loading || l->failed || l->count == 0) {
        const char* msg = l->loading ? ui_str(UIS_APP_REFRESHING) : l->failed ? ui_str(UIS_APP_ERROR) : ui_str(UIS_NATIVE_APP_NONE);
        dc_text_fit_center(&dc, UI_WEIGHT_REGULAR, 26.0f, L_W * 0.5f, 320.0f, 800.0f, l->failed ? 0xFFFFB74Du : 0xB0FFFFFFu, msg);
    }
    int first = l->page * UI_LIST_ROWS;
    for (int i = 0; i < UI_LIST_ROWS && !l->loading && !l->failed && first + i < l->count; i++) {
        const UiAppItem* it = &l->items[first + i];
        int idx = first + i;
        float y0 = 100.0f + (float)i * ROW_PITCH, cy = y0 + ROW_H * 0.5f;
        row_card(&dc, y0, l->selected == idx, dc_hover(&dc, UI_HIT_LIST_ITEM, idx, -1));
        // a tile with the app's first letter, since there is no art to fetch here
        dc_fill_rrect(&dc, ROW_X0 + 18.0f, cy - 26.0f, ROW_X0 + 70.0f, cy + 26.0f, 12.0f, 0x30FFFFFFu);
        char init[5] = { 0 };
        uint32_t cp = 0;
        if (it->name[0]) {
            ui_utf8_decode(it->name, it->name + strlen(it->name), &cp);
            if (cp >= 'a' && cp <= 'z') cp -= 32;
            ui_utf8_encode(cp, init);
        }
        dc_text_center(&dc, UI_WEIGHT_MEDIUM, 28.0f, ROW_X0 + 44.0f, cy, 0xFFFFFFFFu, init);
        dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, 28.0f, ROW_X0 + 94.0f, cy + 10.0f, 640.0f, 0xFFFFFFFFu, it->name);
        if (it->running) {
            const char* word = ui_str(UIS_NATIVE_APP_RUNNING);
            float tw = dc_text_width(&dc, UI_WEIGHT_REGULAR, 18.0f, word) + 28.0f;
            float x1 = ROW_X1 - 70.0f, x0 = x1 - tw;
            dc_stroke_rrect(&dc, x0, cy - 16.0f, x1, cy + 16.0f, 16.0f, 2.0f, 0xFF4ADE80u);
            dc_text_center(&dc, UI_WEIGHT_REGULAR, 18.0f, (x0 + x1) * 0.5f, cy, 0xFF4ADE80u, word);
        }
        chevron_right(&dc, ROW_X1 - 34.0f, cy, 0xB0FFFFFFu);
        dc_hit(&dc, UI_HIT_LIST_ITEM, idx, 0, ROW_X0, y0, ROW_X1, y0 + ROW_H, 1);
    }
    footer_button(&dc, UI_BTN_LIST_BACK, ROW_X0, 250.0f, ui_str(UIS_NATIVE_BACK), 1, dc_hover(&dc, UI_HIT_BUTTON, UI_BTN_LIST_BACK, -1));
    page_controls(&dc, l->page, l->loading || l->failed ? 0 : l->count, &l->hover);
}
