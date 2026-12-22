// The exit prompt, the hand lock hint, the Ko-fi sheet. All on the dark sheet
// with white strokes, from XrPanels.buildExitPrompt / buildHandHint /
// buildKofiSheet (native: the Ko-fi sheet has no QR code). GPLv3.
#include <stdio.h>
#include <string.h>

#include "panels_int.h"

void panel_exit(Dc* dc) {
    dc_sheet(dc, 32.0f, 0xF0141416u);
    // Native: during a stream the prompt has a third choice, Disconnect, which
    // leaves the stream and keeps the app running on the PC; the question
    // moves up for the line that says so
    // Native (lane streaming-160): the lower bitrate offer takes the sheet, Try and Close in Exit's and Cancel's places
    int lower = dc->v->lower_mbps;
    int three = lower > 0 ? 0 : dc->v->exit_disconnect;
    const char* question = lower > 0 ? ui_str(UIS_NATIVE_LOWER_TITLE)
                         : dc->v->exit_question ? dc->v->exit_question : ui_str(UIS_EXIT_QUESTION);
    if (lower > 0) {
        char body[160];
        snprintf(body, sizeof(body), ui_str(UIS_NATIVE_LOWER_BODY), lower);
        dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 22.0f, dc->nw * 0.5f, dc->nh * 0.46f, dc->nw * 0.92f, 0xCCFFFFFFu,
                           body);
    }
    float qy = dc->nh * (three == 2 ? EXIT4_QUESTION_V : three ? 0.22f : 0.30f);
    if (lower > 0) dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 34.0f, dc->nw * 0.5f, qy, dc->nw * 0.92f, 0xFFFFFFFFu, question);
    else dc_text_center(dc, UI_WEIGHT_REGULAR, 34.0f, dc->nw * 0.5f, qy, 0xFFFFFFFFu, question);
    typedef struct { float l, r; UiStr label; uint32_t colour; int btn; float t, b; } ExitBtn;
    ExitBtn B[4];
    int n = 0;
    if (three == 2) {
        // Native (lane flatvr-140): Switch to Flat third, the stream going on in the flat window
        B[n++] = (ExitBtn){ EXIT4_QUIT_L, EXIT4_QUIT_R, UIS_EXIT_QUIT_APP, 0xFFE05A5Au, UI_BTN_EXIT_CONFIRM, EXIT4_QUIT_T, EXIT4_QUIT_B };
        B[n++] = (ExitBtn){ EXIT4_DISC_L, EXIT4_DISC_R, UIS_EXIT_DISCONNECT, 0xFFF0B040u, UI_BTN_EXIT_DISCONNECT, EXIT4_DISC_T, EXIT4_DISC_B };
        B[n++] = (ExitBtn){ EXIT4_FLAT_L, EXIT4_FLAT_R, UIS_NATIVE_EXIT_SWITCH_FLAT, 0xFF5AA0E0u, UI_BTN_EXIT_FLAT, EXIT4_FLAT_T, EXIT4_FLAT_B };
        B[n++] = (ExitBtn){ EXIT4_CANCEL_L, EXIT4_CANCEL_R, UIS_CANCEL, 0xEEFFFFFFu, UI_BTN_EXIT_CANCEL, EXIT4_CANCEL_T, EXIT4_CANCEL_B };
        dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 20.0f, dc->nw * 0.5f, dc->nh * EXIT4_HINT_V, dc->nw * 0.92f,
                           0x99FFFFFFu, ui_str(UIS_EXIT_DISCONNECT_HINT));
    } else if (three) {
        B[n++] = (ExitBtn){ EXIT3_QUIT_L, EXIT3_QUIT_R, UIS_EXIT_QUIT_APP, 0xFFE05A5Au, UI_BTN_EXIT_CONFIRM };
        B[n++] = (ExitBtn){ EXIT3_DISC_L, EXIT3_DISC_R, UIS_EXIT_DISCONNECT, 0xFFF0B040u, UI_BTN_EXIT_DISCONNECT };
        B[n++] = (ExitBtn){ EXIT3_CANCEL_L, EXIT3_CANCEL_R, UIS_CANCEL, 0xEEFFFFFFu, UI_BTN_EXIT_CANCEL };
        dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 20.0f, dc->nw * 0.5f, dc->nh * 0.40f, dc->nw * 0.92f,
                           0x99FFFFFFu, ui_str(UIS_EXIT_DISCONNECT_HINT));
    } else if (lower > 0) {
        B[n++] = (ExitBtn){ EXIT_EXIT_L, EXIT_EXIT_R, UIS_NATIVE_LOWER_TRY, 0xEEFFFFFFu, UI_BTN_EXIT_CONFIRM };
        B[n++] = (ExitBtn){ EXIT_CANCEL_L, EXIT_CANCEL_R, UIS_NATIVE_LOWER_CLOSE, 0xEEFFFFFFu, UI_BTN_EXIT_CANCEL };
    } else {
        B[n++] = (ExitBtn){ EXIT_EXIT_L, EXIT_EXIT_R, UIS_EXIT, 0xFFE05A5Au, UI_BTN_EXIT_CONFIRM };
        B[n++] = (ExitBtn){ EXIT_CANCEL_L, EXIT_CANCEL_R, UIS_CANCEL, 0xEEFFFFFFu, UI_BTN_EXIT_CANCEL };
    }
    for (int i = 0; i < n; i++) {
        float t = B[i].b > 0.0f ? B[i].t : EXIT_BTN_T, b = B[i].b > 0.0f ? B[i].b : EXIT_BTN_B;
        float x0 = B[i].l * dc->nw, x1 = B[i].r * dc->nw, y0 = t * dc->nh, y1 = b * dc->nh;
        int hot = dc_hover(dc, UI_HIT_BUTTON, B[i].btn, -1);
        // hovering fills it, which says which of them a press would land on
        dc_button(dc, x0, y0, x1, y1, 16.0f, 3.0f, B[i].colour, ui_str(B[i].label), three ? 24.0f : 30.0f, hot);
        dc_hit_uv(dc, UI_HIT_BUTTON, B[i].btn, 0, B[i].l, t, B[i].r, b, 1);
    }
}

// The 3D button's menu: the 3D tab's sources in its words and its cells' look, and Off, with the one
// in force ringed
void panel_stereo_pick(Dc* dc) {
    static const UiStr NAMES[STEREO_PICK_ROWS] = {
        [STEREO_SOURCE_DEPTH] = UIS_ROW_DEPTH_MODEL, [STEREO_SOURCE_SBS] = UIS_SOURCE_SBS,
        [STEREO_SOURCE_TB] = UIS_SOURCE_TB, [STEREO_PICK_OFF] = UIS_OFF,
    };
    dc_sheet(dc, 32.0f, 0xF0141416u);
    int mark = dc->v->session.stereo_on ? dc->v->stereo_source : STEREO_PICK_OFF;
    for (int i = 0; i < STEREO_PICK_ROWS; i++) {
        float top = STEREO_PICK_PAD + (float)(i * STEREO_PICK_ROW_H);
        float x0 = STEREO_PICK_PAD + 4.0f, x1 = dc->nw - x0, y0 = top + 4.0f, y1 = top + STEREO_PICK_ROW_H - 4.0f;
        int hot = dc_hover(dc, UI_HIT_CELL, COG_ROW3D_SOURCE, i);
        dc_fill_rrect(dc, x0, y0, x1, y1, 16.0f, hot ? 0x40FFFFFFu : 0x28FFFFFFu);
        dc_stroke_rrect(dc, x0, y0, x1, y1, 16.0f, hot ? 2.5f : 2.0f, hot ? 0xB0FFFFFFu : 0x50FFFFFFu);
        if (i == mark) {
            dc_stroke_rrect(dc, x0 + 1.5f, y0 + 1.5f, x1 - 1.5f, y1 - 1.5f, 16.0f, 3.0f, 0xFFFFFFFFu);
        }
        dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 26.0f, dc->nw * 0.5f, (y0 + y1) * 0.5f, x1 - x0 - 24.0f,
                           0xFFFFFFFFu, ui_str(NAMES[i]));
        dc_hit(dc, UI_HIT_CELL, COG_ROW3D_SOURCE, i, STEREO_PICK_PAD, top, dc->nw - STEREO_PICK_PAD,
               top + STEREO_PICK_ROW_H, 1);
    }
}

// Wraps text to width (native px), shrinking the size from size to min until
// lines * size * 1.3 fits room. Returns the size; *n lines in lines[].
static float fit_lines(Dc* dc, const char* text, float width, float room, float size, float min,
                       UiTextLine* lines, int* n) {
    float s = size;
    for (;;) {
        *n = ui_text_wrap(dc->font, UI_WEIGHT_REGULAR, s * dc->k, text, width * dc->k, lines, 12);
        if (*n > 12) *n = 12;
        if ((float)*n * s * 1.3f <= room || s <= min) break;
        s -= 2.0f;
    }
    return s;
}

static void draw_line(Dc* dc, float size, float x, float baseline, uint32_t c, const char* text,
                      const UiTextLine* ln) {
    char buf[512];
    int len = ln->len < 511 ? ln->len : 511;
    memcpy(buf, text + ln->start, (size_t)len);
    buf[len] = 0;
    dc_text(dc, UI_WEIGHT_REGULAR, size, x, baseline, UI_ALIGN_LEFT, c, buf);
}

void panel_hint(Dc* dc) {
    dc_sheet(dc, 32.0f, 0xF0141416u);
    // Native (1.3.4): the two passthrough questions, the same way
    int kind = dc->v->hint_kind;
    int depth = kind == HINT_KIND_PT_CONTROLLERS || kind == HINT_KIND_PT_GLOW;
    UiStr title = kind == HINT_KIND_PT_CONTROLLERS
                ? UIS_PT_CONTROLLERS_TITLE : kind == HINT_KIND_PT_GLOW ? UIS_PT_GLOW_TITLE : UIS_HAND_HINT_TITLE;
    UiStr body = kind == HINT_KIND_PT_CONTROLLERS
               ? UIS_PT_CONTROLLERS_BODY : kind == HINT_KIND_PT_GLOW ? UIS_PT_GLOW_BODY : UIS_HAND_HINT_BODY;
    float left = HINT_OK_L * dc->nw;
    float width = (HINT_NEVER_R - HINT_OK_L) * dc->nw;
    dc_text_fit_left(dc, UI_WEIGHT_REGULAR, 40.0f, left, 0.17f * dc->nh, width, 0xFFFFFFFFu, ui_str(title));
    const char* said = ui_str(body);
    float top = 0.27f * dc->nh;
    float room = (HINT_BTN_T - 0.06f) * dc->nh - top;
    UiTextLine lines[12];
    int n;
    float size = fit_lines(dc, said, width, room, 30.0f, 20.0f, lines, &n);
    for (int i = 0; i < n; i++) {
        draw_line(dc, size, left, top + size + (float)i * size * 1.3f, 0xCCFFFFFFu, said, &lines[i]);
    }
    struct { float l, r; UiStr label; int btn; } B[2] = {
        { HINT_OK_L, HINT_OK_R, depth ? UIS_I_UNDERSTAND : UIS_OK, UI_BTN_HINT_OK },
        { HINT_NEVER_L, HINT_NEVER_R, depth ? UIS_CANCEL : UIS_HAND_HINT_NEVER, UI_BTN_HINT_NEVER },
    };
    for (int i = 0; i < 2; i++) {
        int hot = dc_hover(dc, UI_HIT_BUTTON, B[i].btn, -1);
        dc_button(dc, B[i].l * dc->nw, HINT_BTN_T * dc->nh, B[i].r * dc->nw, HINT_BTN_B * dc->nh, 16.0f,
                  3.0f, 0xEEFFFFFFu, ui_str(B[i].label), 30.0f, hot);
        dc_hit_uv(dc, UI_HIT_BUTTON, B[i].btn, 0, B[i].l, HINT_BTN_T, B[i].r, HINT_BTN_B, 1);
    }
}

void panel_kofi(Dc* dc) {
    dc_sheet(dc, 32.0f, 0xF0141416u);
    // Native (lane fix-polish): the title and the two buttons, nothing else
    dc_text_fit_center(dc, UI_WEIGHT_REGULAR, 40.0f, dc->nw * 0.5f, KOFI_TITLE_V * dc->nh, dc->nw - 96.0f,
                       0xFFFFFFFFu, ui_str(UIS_KOFI_TITLE));
    int hotOpen = dc_hover(dc, UI_HIT_BUTTON, UI_BTN_KOFI_OPEN, -1);
    dc_button(dc, KOFI_OPEN_L * dc->nw, KOFI_BTN_T * dc->nh, KOFI_OPEN_R * dc->nw, KOFI_BTN_B * dc->nh,
              16.0f, 3.0f, 0xEEFFFFFFu, ui_str(UIS_KOFI_OPEN), 30.0f, hotOpen);
    dc_hit_uv(dc, UI_HIT_BUTTON, UI_BTN_KOFI_OPEN, 0, KOFI_OPEN_L, KOFI_BTN_T, KOFI_OPEN_R, KOFI_BTN_B, 1);
    int hot = dc_hover(dc, UI_HIT_BUTTON, UI_BTN_KOFI_CLOSE, -1);
    dc_button(dc, KOFI_CLOSE_L * dc->nw, KOFI_BTN_T * dc->nh, KOFI_CLOSE_R * dc->nw, KOFI_BTN_B * dc->nh,
              16.0f, 3.0f, 0xEEFFFFFFu, ui_str(UIS_KOFI_CLOSE), 30.0f, hot);
    dc_hit_uv(dc, UI_HIT_BUTTON, UI_BTN_KOFI_CLOSE, 0, KOFI_CLOSE_L, KOFI_BTN_T, KOFI_CLOSE_R, KOFI_BTN_B, 1);
}
