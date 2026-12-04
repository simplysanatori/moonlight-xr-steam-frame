// Moonlight XR Native (1.4.0): the flat window's overlays, drawn at the window's own pixel size: the Quick Menu's
// card (the headset's sheet colour, its rows lit as the headset's menus light theirs, the bar's button faces where a
// row has one), the keyboard (the headset's Full keyboard, panel_keyboard.c) and the stats box. GPLv3.
#include <math.h>
#include <string.h>

#include "panels_int.h"
#include "xr_kbfull.h"

#define INK 0xEEFFFFFFu
#define INK_DIM 0x50FFFFFFu
#define SHEET 0xF0141416u

// ---- faces the bar has no button for, in its 128 px cells (icons.c's style) -----------------------------------

typedef struct { Dc* dc; float ox, oy, s; uint32_t ink; } Face;

static void f_line(Face* f, float x0, float y0, float x1, float y1, float w) {
    dc_line(f->dc, f->ox + x0 * f->s, f->oy + y0 * f->s, f->ox + x1 * f->s, f->oy + y1 * f->s, w * f->s, f->ink);
}
static void f_rr(Face* f, float x0, float y0, float x1, float y1, float r) {
    dc_fill_rrect(f->dc, f->ox + x0 * f->s, f->oy + y0 * f->s, f->ox + x1 * f->s, f->oy + y1 * f->s, r * f->s, f->ink);
}
static void f_srr(Face* f, float x0, float y0, float x1, float y1, float r, float w) {
    dc_stroke_rrect(f->dc, f->ox + x0 * f->s, f->oy + y0 * f->s, f->ox + x1 * f->s, f->oy + y1 * f->s, r * f->s,
                    w * f->s, f->ink);
}
static void f_fc(Face* f, float cx, float cy, float r) {
    dc_fill_circle(f->dc, f->ox + cx * f->s, f->oy + cy * f->s, r * f->s, f->ink);
}

// The headset: its visor and two lenses
static void face_vr(Face* f) {
    f_srr(f, 14, 36, 114, 92, 24, 7);
    f_fc(f, 44, 64, 11);
    f_fc(f, 84, 64, 11);
    f_line(f, 56, 92, 64, 80, 6);
    f_line(f, 72, 92, 64, 80, 6);
}

// A plug out of its socket
static void face_disconnect(Face* f) {
    f_rr(f, 10, 48, 44, 80, 7);
    f_line(f, 44, 56, 58, 56, 6);
    f_line(f, 44, 72, 58, 72, 6);
    f_srr(f, 76, 44, 116, 84, 8, 6);
    f_line(f, 84, 56, 96, 56, 5);
    f_line(f, 84, 72, 96, 72, 5);
    f_line(f, 62, 30, 68, 42, 5);
    f_line(f, 62, 98, 68, 86, 5);
}

// A clipboard
static void face_clipboard(Face* f) {
    f_srr(f, 26, 22, 102, 116, 10, 6);
    f_rr(f, 46, 12, 82, 32, 6);
    f_line(f, 42, 58, 86, 58, 6);
    f_line(f, 42, 76, 86, 76, 6);
    f_line(f, 42, 94, 70, 94, 6);
}

// A command line
static void face_commands(Face* f) {
    f_srr(f, 12, 22, 116, 106, 12, 6);
    f_line(f, 32, 48, 52, 64, 7);
    f_line(f, 52, 64, 32, 80, 7);
    f_line(f, 62, 84, 92, 84, 7);
}

// Three bars
static void face_stats(Face* f) {
    f_rr(f, 20, 72, 42, 108, 4);
    f_rr(f, 53, 46, 75, 108, 4);
    f_rr(f, 86, 20, 108, 108, 4);
}

static void face_back(Face* f) {
    f_line(f, 100, 64, 30, 64, 8);
    f_line(f, 30, 64, 58, 36, 8);
    f_line(f, 30, 64, 58, 92, 8);
}

// Text going to the PC: an arrow out of a box
static void face_send(Face* f) {
    f_srr(f, 18, 52, 110, 112, 10, 6);
    f_line(f, 64, 92, 64, 14, 7);
    f_line(f, 64, 14, 44, 34, 7);
    f_line(f, 64, 14, 84, 34, 7);
}

// Native (lane qmpic): the picture: a sun's disc half filled (the contrast mark)
static void face_picture(Face* f) {
    float cx = f->ox + 64.0f * f->s, cy = f->oy + 64.0f * f->s, r = 40.0f * f->s;
    dc_stroke_circle(f->dc, cx, cy, r, 7.0f * f->s, f->ink);
    float half[2 * 25];
    for (int i = 0; i < 25; i++) {
        float a = -1.5707963f + 3.1415927f * (float)i / 24.0f;
        half[2 * i] = cx + r * cosf(a);
        half[2 * i + 1] = cy + r * sinf(a);
    }
    dc_fill_poly(f->dc, half, 25, f->ink);
}

static void icon(Dc* dc, int which, float x, float y, float size, uint32_t ink) {
    Face f = { dc, x, y, size / (float)BUTTON_TEX, ink };
    switch (which) {
    case UI_FLAT_ICON_QUIT: dc_button_face(dc, BTN_CELL_EXIT, x, y, size); break;
    case UI_FLAT_ICON_KEYBOARD: dc_button_face(dc, BTN_CELL_KB, x, y, size); break;
    case UI_FLAT_ICON_KEYS: dc_button_face(dc, BTN_CELL_HOST, x, y, size); break;
    case UI_FLAT_ICON_VR: face_vr(&f); break;
    case UI_FLAT_ICON_DISCONNECT: face_disconnect(&f); break;
    case UI_FLAT_ICON_CLIPBOARD: face_clipboard(&f); break;
    case UI_FLAT_ICON_COMMANDS: face_commands(&f); break;
    case UI_FLAT_ICON_STATS: face_stats(&f); break;
    case UI_FLAT_ICON_BACK: face_back(&f); break;
    case UI_FLAT_ICON_SEND: face_send(&f); break;
    case UI_FLAT_ICON_PICTURE: face_picture(&f); break;
    default: break;
    }
}

// ---- the card -------------------------------------------------------------------------------------------------------

void ui_draw_flat_menu(UiCanvas* cv, const UiFlatMenu* m) {
    Dc dc;
    UiView v;
    memset(&v, 0, sizeof(v));
    dc_init(&dc, cv, NULL, &v, cv->w, cv->h);   // native is the canvas: every size below is window pixels
    float s = m->scale > 0.0f ? m->scale : 1.0f, w = (float)cv->w, h = (float)cv->h;
    // Native (lane qmpic): the Picture page is blended over the picture it changes, at the stats box's sheet
    dc_fill_rrect(&dc, 0.0f, 0.0f, w, h, 22.0f * s, m->seeThrough ? UI_FLAT_STATS_SHEET : SHEET);
    dc_stroke_rrect(&dc, 0.5f, 0.5f, w - 0.5f, h - 0.5f, 22.0f * s, s < 1.0f ? 1.0f : 1.5f * s, 0x30FFFFFFu);
    if (!dc.font) return;
    dc_text_fit_left(&dc, UI_WEIGHT_MEDIUM, 32.0f * s, 30.0f * s,
                     ui_text_baseline_centered(dc.font, UI_WEIGHT_MEDIUM, 32.0f * s, (float)m->titleH * 0.55f),
                     w - 60.0f * s, 0xFFFFFFFFu, m->title ? m->title : "");
    int rows = m->rows < UI_FLAT_MENU_ROWS ? m->rows : UI_FLAT_MENU_ROWS;
    for (int i = 0; i < rows; i++) {
        float y0 = (float)(m->titleH + m->rowH * i), y1 = y0 + (float)m->rowH;
        float x0 = 14.0f * s, x1 = w - 14.0f * s;
        float ry0 = y0 + 4.0f * s, ry1 = y1 - 4.0f * s, r = 14.0f * s;
        int lit = i == m->sel, hot = i == m->hover;
        // The headset's menus: the chosen row washed and ringed, the one under the pointer washed lighter
        if (lit) {
            dc_fill_rrect(&dc, x0, ry0, x1, ry1, r, 0x30FFFFFFu);
            dc_stroke_rrect(&dc, x0, ry0, x1, ry1, r, s < 1.0f ? 1.5f : 2.5f * s, 0xEEFFFFFFu);
        }
        else if (hot) {
            dc_fill_rrect(&dc, x0, ry0, x1, ry1, r, 0x1CFFFFFFu);
        }
        uint32_t ink = m->dim[i] ? INK_DIM : 0xFFFFFFFFu;
        float tx = 32.0f * s;
        if (m->icon[i] != UI_FLAT_ICON_NONE) {
            float isz = (float)m->rowH * 0.56f;
            icon(&dc, m->icon[i], tx - 4.0f * s, (y0 + y1) * 0.5f - isz * 0.5f, isz, m->dim[i] ? INK_DIM : INK);
            tx += isz + 14.0f * s;
        }
        float fs = 27.0f * s, valueW = 0.0f;
        if (m->hasTrack[i] && m->trackX1 > m->trackX0) {
            // Native (lane qmpic): a track as the headset's Picture tab draws it: the line, a tick at the picture as
            // streamed (taller) and the notches, the thumb, the value right of it; the label in the room left of it
            float cy = (y0 + y1) * 0.5f, tx0 = m->trackX0, tx1 = m->trackX1, lw = s < 1.0f ? 2.0f : 3.0f * s;
            uint32_t line = m->dim[i] ? 0x33FFFFFFu : 0x66FFFFFFu;
            dc_line(&dc, tx0, cy, tx1, cy, lw, line);
            int nn = m->notches[i] < UI_FLAT_MENU_NOTCHES ? m->notches[i] : UI_FLAT_MENU_NOTCHES;
            for (int k = 0; k < nn; k++) {
                float nx = tx0 + (tx1 - tx0) * m->notch[i][k];
                dc_line(&dc, nx, cy - 7.0f * s, nx, cy + 7.0f * s, lw * 0.7f, 0x99FFFFFFu);
            }
            if (m->mark[i] >= 0.0f) {
                float mx = tx0 + (tx1 - tx0) * m->mark[i];
                dc_line(&dc, mx, cy - 12.0f * s, mx, cy + 12.0f * s, lw, 0xCCFFFFFFu);
            }
            float t = m->track[i] > 1.0f ? 1.0f : m->track[i] < 0.0f ? 0.0f : m->track[i];
            float kx = tx0 + (tx1 - tx0) * t;
            dc_fill_rrect(&dc, tx0, cy - lw * 0.5f, kx, cy + lw * 0.5f, lw * 0.5f, m->dim[i] ? 0x66FFFFFFu : 0xEEFFFFFFu);
            dc_fill_circle(&dc, kx, cy, 11.0f * s, m->dim[i] ? INK_DIM : 0xFFFFFFFFu);
            if (m->value[i]) {
                float vs = 24.0f * s;
                dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, vs, tx1 + 20.0f * s,
                                 ui_text_baseline_centered(dc.font, UI_WEIGHT_REGULAR, vs, cy), x1 - tx1 - 28.0f * s,
                                 ink, m->value[i]);
            }
            dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, fs, tx, ui_text_baseline_centered(dc.font, UI_WEIGHT_REGULAR, fs, cy),
                             tx0 - tx - 20.0f * s, ink, m->label[i] ? m->label[i] : "");
            continue;
        }
        if (m->value[i]) {
            float vs = 24.0f * s;
            valueW = dc_text_width(&dc, UI_WEIGHT_REGULAR, vs, m->value[i]);
            // the choice in a pill at the right end, as the headset's settings show theirs
            float px1 = x1 - 14.0f * s, px0 = px1 - valueW - 32.0f * s;
            float py0 = ry0 + 9.0f * s, py1 = ry1 - 9.0f * s;
            dc_stroke_rrect(&dc, px0, py0, px1, py1, (py1 - py0) * 0.5f, s < 1.0f ? 1.0f : 2.0f * s, 0x90FFFFFFu);
            dc_text_center(&dc, UI_WEIGHT_REGULAR, vs, (px0 + px1) * 0.5f, (py0 + py1) * 0.5f, 0xFFFFFFFFu,
                           m->value[i]);
            valueW += 46.0f * s;
        }
        dc_text_fit_left(&dc, UI_WEIGHT_REGULAR, fs, tx,
                         ui_text_baseline_centered(dc.font, UI_WEIGHT_REGULAR, fs, (y0 + y1) * 0.5f),
                         x1 - tx - valueW - 12.0f * s, ink, m->label[i] ? m->label[i] : "");
    }
}

// ---- the keyboard ---------------------------------------------------------------------------------------------------

void ui_draw_flat_keyboard(UiCanvas* cv, const UiView* v) {
    if (cv->w <= 0 || cv->h <= 0) return;
    UiView kv = *v;
    kv.kb_layout = KB_LAYOUT_FULL;
    // The panel at the canvas's height in its own units, as wide as the canvas: its fractions stretch sideways,
    // its type, strokes and corners follow the height
    int nh = KB_TEX_H;
    int nw = (int)lroundf((float)KB_TEX_H * (float)cv->w / (float)cv->h);
    if (nw < 1) nw = 1;
    Dc dc;
    dc_init(&dc, cv, NULL, &kv, nw, nh);
    if (!dc.font) return;
    panel_keyboard(&dc);
}

// ---- the stats ------------------------------------------------------------------------------------------------------

void ui_draw_flat_stats(UiCanvas* cv, const char* text, float scale, int* outW, int* outH) {
    *outW = *outH = 0;
    UiFont* font = ui_font_default();
    if (!font || !text || !text[0] || cv->w <= 0 || cv->h <= 0) return;
    float size = 18.0f * (scale > 0.0f ? scale : 1.0f), pad = size * 0.8f, lh = size * 1.35f;
    // The lines and the widest
    const char* lines[24];
    int lens[24], n = 0;
    float widest = 0.0f;
    for (const char* p = text; *p && n < 24;) {
        const char* e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        if (len > 0) {
            lines[n] = p;
            lens[n] = len;
            float tw = ui_text_width(font, UI_WEIGHT_REGULAR, size, p, len);
            if (tw > widest) widest = tw;
            n++;
        }
        p += len + (e ? 1 : 0);
    }
    if (n == 0) return;
    int w = (int)ceilf(widest + 2.0f * pad), h = (int)ceilf((float)n * lh + 2.0f * pad - size * 0.35f);
    if (w > cv->w) w = cv->w;
    if (h > cv->h) h = cv->h;
    // Native (1.4.0): blended over the picture like the keyboard: a sheet at about half, the text opaque with the
    // keyboard's label shadow for bright pictures
    float sc = scale > 0.0f ? scale : 1.0f;
    ui_fill_rrect(cv, 0.0f, 0.0f, (float)w, (float)h, 12.0f * sc, UI_FLAT_STATS_SHEET);
    float y = pad + size;
    for (int i = 0; i < n && y < (float)h; i++) {
        ui_text_draw(cv, font, UI_WEIGHT_REGULAR, size, pad + 1.5f * sc, y + 1.5f * sc, UI_ALIGN_LEFT, 0xC0000000u, lines[i],
                     lens[i]);
        ui_text_draw(cv, font, UI_WEIGHT_REGULAR, size, pad, y, UI_ALIGN_LEFT, 0xFFFFFFFFu, lines[i], lens[i]);
        y += lh;
    }
    *outW = w;
    *outH = h;
}
