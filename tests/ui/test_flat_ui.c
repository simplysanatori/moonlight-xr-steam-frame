// Native (1.4.0): the flat window's rules with no window or GPU (ui/flat_ui.h): which keys go to the PC as keys and
// which as text, the text's cleaning, the guard against a physical keyboard's keys sent twice. GPLv3.
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "flat_ui.h"
#include "settings.h"
#include "xr_grade.h"
#include "xr_hud.h"
#include "xr_kbfull.h"

#define SK(sc) ((int32_t)((sc) | (1 << 30)))

static void testKeys(void) {
    // The keys that type nothing, as Windows virtual keys
    CHECK(flatui_key_vk('\r') == 0x0D && flatui_key_vk(SK(88)) == 0x0D);
    CHECK(flatui_key_vk('\b') == 0x08 && flatui_key_vk('\t') == 0x09 && flatui_key_vk(27) == 0x1B);
    CHECK(flatui_key_vk(127) == 0x2E);
    CHECK(flatui_key_vk(SK(80)) == 0x25 && flatui_key_vk(SK(82)) == 0x26 && flatui_key_vk(SK(79)) == 0x27
          && flatui_key_vk(SK(81)) == 0x28);
    CHECK(flatui_key_vk(SK(74)) == 0x24 && flatui_key_vk(SK(77)) == 0x23);
    CHECK(flatui_key_vk(SK(75)) == 0x21 && flatui_key_vk(SK(78)) == 0x22);
    CHECK(flatui_key_vk(SK(58)) == 0x70 && flatui_key_vk(SK(69)) == 0x7B);   // F1, F12
    CHECK(flatui_key_vk(SK(104)) == 0x7C && flatui_key_vk(SK(115)) == 0x87); // F13, F24
    // Everything that types: text only, never a key as well
    for (int c = ' '; c < 127; c++) CHECK(flatui_key_vk(c) == 0);
    CHECK(flatui_key_vk(0) == 0);                // SDLK_UNKNOWN: a keycode gamescope made up
    CHECK(flatui_key_vk(0xE9) == 0);             // é as a keycode
    CHECK(flatui_key_vk(SK(57)) == 0);           // Caps Lock
    CHECK(flatui_key_vk(SK(73)) == 0);           // Insert: not on the list
    CHECK(flatui_key_vk(SK(225)) == 0);          // Left Shift: modifiers ride on the keys
    CHECK(flatui_key_vk(SK(70)) == 0);           // Print Screen
    CHECK(flatui_key_vk(SK(89)) == 0);           // keypad 1 types
    // Modifiers: either side
    CHECK(flatui_key_mods(0) == 0);
    CHECK(flatui_key_mods(0x0001) == 1 && flatui_key_mods(0x0002) == 1);
    CHECK(flatui_key_mods(0x0040) == 2 && flatui_key_mods(0x0080) == 2);
    CHECK(flatui_key_mods(0x0100) == 4 && flatui_key_mods(0x0200) == 4);
    CHECK(flatui_key_mods(0x0400) == 8 && flatui_key_mods(0x0800) == 8);
    CHECK(flatui_key_mods(0x0003 | 0x00C0 | 0x0300 | 0x0C00 | 0x1000 | 0x2000) == 15); // Num and Caps Lock ignored
}

static void testText(void) {
    char out[16];
    CHECK(flatui_text_clean("a", out, sizeof(out)) == 1 && !strcmp(out, "a"));
    CHECK(flatui_text_clean("\r", out, sizeof(out)) == 0 && out[0] == 0);   // Enter is a key, never text too
    CHECK(flatui_text_clean("\t\b\x1b\x7f", out, sizeof(out)) == 0);
    CHECK(flatui_text_clean("a\rb\n", out, sizeof(out)) == 2 && !strcmp(out, "ab"));
    CHECK(flatui_text_clean(" ", out, sizeof(out)) == 1);                   // space types
    CHECK(flatui_text_clean("\xc3\xa9\xe2\x82\xac", out, sizeof(out)) == 5 && !strcmp(out, "\xc3\xa9\xe2\x82\xac"));
    CHECK(flatui_text_clean("\xf0\x9f\x98\x80", out, sizeof(out)) == 4);     // an emoji, whole
    // Whole characters only when it doesn't fit, and broken sequences dropped
    char small[4];
    CHECK(flatui_text_clean("ab\xe2\x82\xac", small, sizeof(small)) == 2 && !strcmp(small, "ab"));
    CHECK(flatui_text_clean("a\x82" "b", out, sizeof(out)) == 2 && !strcmp(out, "ab"));
    CHECK(flatui_text_clean("a\xc3", out, sizeof(out)) == 1 && !strcmp(out, "a"));
    CHECK(flatui_text_clean(NULL, out, sizeof(out)) == 0 && out[0] == 0);
    CHECK(flatui_text_clean("abc", out, 0) == 0);
}

static void testPhysicalKeyboardGuard(void) {
    // A physical keyboard grabbed for the PC never reaches the window; one that could not be grabbed does, and its
    // keys already go through evdev: the window's keys and text are then not sent
    CHECK(flatui_window_keys_wanted(0) == 1);
    CHECK(flatui_window_keys_wanted(1) == 0 && flatui_window_keys_wanted(2) == 0);
}

static void testCursor(void) {
    // A 1920x1080 window, a 21:9 picture letterboxed in it (0,138 1920x804)
    CHECK(flatui_cursor_shown(0, 960, 540, 0, 138, 1920, 804) == 0);   // over the picture: the PC draws its own
    CHECK(flatui_cursor_shown(0, 0, 138, 0, 138, 1920, 804) == 0);     // its first pixel
    CHECK(flatui_cursor_shown(0, 1919, 941, 0, 138, 1920, 804) == 0);  // its last
    CHECK(flatui_cursor_shown(0, 960, 137, 0, 138, 1920, 804) == 1);   // the bar above
    CHECK(flatui_cursor_shown(0, 960, 942, 0, 138, 1920, 804) == 1);   // the bar below
    CHECK(flatui_cursor_shown(1, 960, 540, 0, 138, 1920, 804) == 1);   // the Quick Menu open: shown
    CHECK(flatui_cursor_shown(0, -1, -1, 0, 138, 1920, 804) == 1);     // not over the window yet
}

static void testButtonsUp(void) {
    // Left and right went down over the picture, the Quick Menu opened, left comes up on the card: the PC's up, once
    unsigned held = 1u << 1 | 1u << 3;
    int up[4] = { 0, 1, 0, 0 };
    CHECK(flatui_buttons_up(&held, up) == 1u << 1 && held == 1u << 3);
    CHECK(flatui_buttons_up(&held, up) == 0 && held == 1u << 3);
    // The menu's own click (never the PC's), and nothing up
    int all[4] = { 1, 1, 1, 1 }, none[4] = { 0 };
    CHECK(flatui_buttons_up(&held, none) == 0);
    CHECK(flatui_buttons_up(&held, all) == 1u << 3 && held == 0);
    CHECK(flatui_buttons_up(&held, all) == 0);
    // Y on a gamepad that is the mouse: the keyboard and back, and nothing over a menu
    CHECK(flatui_kb_toggle(FLATUI_CLOSED) == FLATUI_KEYBOARD && flatui_kb_toggle(FLATUI_KEYBOARD) == FLATUI_CLOSED);
    CHECK(flatui_kb_toggle(FLATUI_QUICK) == -1 && flatui_kb_toggle(FLATUI_PICTURE) == -1);
    // The laser's thumbstick wheel, and reversed
    CHECK(flatui_wheel(2, 0) == 240 && flatui_wheel(-1, 0) == -120 && flatui_wheel(2, 1) == -240 && flatui_wheel(-1, 1) == 120);
}

static void testClear(void) {
    CHECK(!flatui_clear_due(1, 1920, 804, 0, 0, 1920, 804));       // the stream's shape: the picture is all of it
    CHECK(flatui_clear_due(1, 1920, 1080, 0, 138, 1920, 804));     // bars above and below
    CHECK(flatui_clear_due(1, 1920, 1080, 240, 0, 1440, 1080));    // left and right
    CHECK(flatui_clear_due(1, 1920, 1080, 0, 0, 1920, 1079));      // one row (rounding down leaves no offset)
    CHECK(flatui_clear_due(1, 1921, 1080, 0, 0, 1920, 1080));
    CHECK(flatui_clear_due(0, 1920, 804, 0, 0, 1920, 804));        // no picture yet
}

static void testDrawDue(void) {
    FlatUiDrawn last, now;
    memset(&last, 0, sizeof(last));
    last.planes[0] = 0x1234;
    last.picture = 2;
    last.w = 1920;
    last.h = 1080;
    last.dim = 1.0f;
    memcpy(&now, &last, sizeof(now));
    CHECK(!flatui_draw_due(&last, &now, 0, 0));
    CHECK(!flatui_draw_due(&last, &now, 0, FLATUI_KEEP_MS - 1));
    CHECK(flatui_draw_due(&last, &now, 1, 0));                    // a new picture, an overlay's drawing, the window
    CHECK(flatui_draw_due(&last, &now, 0, FLATUI_KEEP_MS));       // once a second whatever happens
    CHECK(flatui_draw_due(&last, &now, 0, -1));
    // Anything of what is shown: every byte counts, but for HDR's two measured numbers
    int missed = 0;
    for (size_t i = 0; i < offsetof(FlatUiDrawn, peak); i++) {
        ((unsigned char*)&now)[i] ^= 1;
        if (!flatui_draw_due(&last, &now, 0, 0)) missed++;
        ((unsigned char*)&now)[i] ^= 1;
    }
    CHECK(missed == 0 && !flatui_draw_due(&last, &now, 0, 0));
    now.box[3].shown = 1;                                         // the toast comes
    CHECK(flatui_draw_due(&last, &now, 0, 0));
    memcpy(&last, &now, sizeof(last));
    CHECK(!flatui_draw_due(&last, &now, 0, 0));
    now.box[3].shown = 0;                                         // and goes, with no drawing of its own
    CHECK(flatui_draw_due(&last, &now, 0, 0));
    // HDR: the peak and the PC's white as each picture's measurement moves them, no second drawing of the same picture;
    // a scene cut, the first measurement and a slow drift that adds up are drawn
    last.peak = now.peak = 1000.0f;
    last.white = now.white = 400.0f;
    memcpy(&last, &now, sizeof(last));
    now.peak = 1004.0f;
    CHECK(!flatui_draw_due(&last, &now, 0, 0));
    now.peak = 940.0f;
    now.white = 405.0f;
    CHECK(!flatui_draw_due(&last, &now, 0, 0) && flatui_draw_due(&last, &now, 1, 0));
    CHECK(flatui_draw_due(&last, &now, 0, FLATUI_KEEP_MS));
    now.white = 340.0f;
    CHECK(flatui_draw_due(&last, &now, 0, 0));
    now.white = 400.0f;
    now.peak = 200.0f;
    CHECK(flatui_draw_due(&last, &now, 0, 0));
    last.peak = 0.0f;
    CHECK(flatui_draw_due(&last, &now, 0, 0));
    for (last.peak = now.peak = 1000.0f; now.peak < 1200.0f && !flatui_draw_due(&last, &now, 0, 0);) now.peak += 5.0f;
    CHECK(now.peak > 1050.0f && now.peak < 1150.0f);
    // The HDR rows of the Picture page draw at once, however small the step
    memcpy(&last, &now, sizeof(last));
    now.look.hdrWhite += 5;
    now.white *= 1.02f;
    CHECK(flatui_draw_due(&last, &now, 0, 0));
}

static void testPace(void) {
    const int64_t P90 = 1000000000LL / 90;
    CHECK(flatui_pace_next(0, 5000, 90) == 5000);                   // the first frame: at once
    CHECK(flatui_pace_next(1000, 1000, 90) == 1000 + P90);          // then one refresh later
    CHECK(flatui_pace_next(1000, 1000 + P90 / 2, 90) == 1000 + P90); // early: wait for it
    int64_t late = 1000 + P90 + P90 / 2;                            // half a refresh late: at once, on the cadence
    CHECK(flatui_pace_next(1000, late, 90) == 1000 + P90);
    int64_t behind = 1000 + 3 * P90;                                // two refreshes behind: start again at now
    CHECK(flatui_pace_next(1000, behind, 90) == behind);
    CHECK(flatui_pace_next(1000, 1000, 0) == 1000 + 1000000000LL / 60); // no rate known: 60 Hz
    // A loop whose own work takes 1/135 s (the 135 presents a second on a 90 Hz panel of 2026-12-03) draws 90 a second
    int64_t t = 0, dl = 0;
    int frames = 0;
    while (t < 1000000000LL) {
        int64_t next = flatui_pace_next(dl, t, 90);
        if (next > t) t = next; // the sleep to the deadline
        dl = next;
        frames++;
        t += 1000000000LL / 135;
    }
    CHECK(frames >= 89 && frames <= 91);
}

#define B(x) (1u << FLATUI_BTN_##x)

static void testMenuChord(void) {
    FlatUiMenu m;
    flatui_menu_init(&m, 10);
    int row = -1;
    // Closed: the pad's buttons are the PC's, nothing here
    CHECK(flatui_menu_pad(&m, B(A), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE && m.page == FLATUI_CLOSED);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    // The chord built up a button at a time: only all four, exactly, open it, with Disconnect chosen
    CHECK(flatui_menu_pad(&m, B(START), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(START) | B(BACK) | B(LB), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD | B(A), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE); // an extra button: not the chord
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row) == FLATUI_ACT_OPENED);
    CHECK(m.page == FLATUI_QUICK && m.sel == FLATUI_ROW_DISCONNECT);
    // Still held, or partly let go: nothing more
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(START) | B(LB), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE); // not let go of all four yet
    // All let go, then the chord again: disconnect at once
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row) == FLATUI_ACT_DISCONNECT_NOW);
    // An A held across the chord is not a choice
    flatui_menu_init(&m, 10);
    flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, B(A), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE); // A goes down in the menu...
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_CHOOSE && row == FLATUI_ROW_DISCONNECT); // ...acts coming up
}

static void testMenuNavigation(void) {
    FlatUiMenu m;
    flatui_menu_init(&m, 10);
    int row = -1;
    // Not Apollo: seven rows (Picture before Stats, lane qmpic)
    CHECK(m.quickCount == 7);
    flatui_menu_set_page(&m, FLATUI_QUICK, 2, B(A)); // opened with A held: not a press
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_VR);
    // The D-pad moves and wraps
    flatui_menu_set_page(&m, FLATUI_QUICK, 0, 0);
    CHECK(flatui_menu_pad(&m, B(UP), 0, 0, 0, 0, &row) == FLATUI_ACT_REDRAW && flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_STATS);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(DOWN), 0, 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.sel == 0);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    // The left stick: a step as it leaves the middle, again after 400 ms, then every 150 ms
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 30000, 1000, &row) == FLATUI_ACT_REDRAW && m.sel == 1);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 30000, 1300, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 30000, 1400, &row) == FLATUI_ACT_REDRAW && m.sel == 2);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 30000, 1500, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 30000, 1550, &row) == FLATUI_ACT_REDRAW && m.sel == 3);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 12000, 1600, &row) == FLATUI_ACT_NONE);  // between: still held
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 1700, &row) == FLATUI_ACT_NONE);      // back in the middle
    CHECK(flatui_menu_pad(&m, 0, 0, 0, -30000, 1710, &row) == FLATUI_ACT_REDRAW && m.sel == 2);
    flatui_menu_pad(&m, 0, 0, 0, 0, 1800, &row);
    // Sideways does nothing on a plain row
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    // B on the Quick Menu closes it, as it comes up
    CHECK(flatui_menu_pad(&m, B(B), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_CLOSE);
    // PC Keys: its own rows, from the first; B goes back to the Quick Menu on PC Keys
    flatui_menu_set_page(&m, FLATUI_PCKEYS, 5, 0);
    CHECK(flatui_menu_rows(&m) == 10 && m.sel == 0);
    CHECK(flatui_menu_pad(&m, B(UP), 0, 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.sel == 9);
    flatui_menu_pad(&m, B(B), 0, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.page == FLATUI_QUICK
          && flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_PCKEYS);
    // The keys
    int pck = m.sel;
    CHECK(flatui_menu_key(&m, 0x28, &row) == FLATUI_ACT_REDRAW && m.sel == pck + 1);
    CHECK(flatui_menu_key(&m, 0x26, &row) == FLATUI_ACT_REDRAW && m.sel == pck);
    CHECK(flatui_menu_key(&m, 0x0D, &row) == FLATUI_ACT_CHOOSE && row == pck);
    CHECK(flatui_menu_key(&m, 0x1B, &row) == FLATUI_ACT_CLOSE);
    CHECK(flatui_menu_key(&m, 0x70, &row) == FLATUI_ACT_NONE); // F1 does nothing here
    // Taps that came and went between two frames (a slow frame): still a move, and still a choice
    flatui_menu_set_page(&m, FLATUI_QUICK, 0, 0);
    CHECK(flatui_menu_pad(&m, 0, B(DOWN), 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.sel == 1);
    CHECK(flatui_menu_pad(&m, 0, B(A), 0, 0, 0, &row) == FLATUI_ACT_CHOOSE && row == 1);
    CHECK(flatui_menu_pad(&m, B(A), B(A), 0, 0, 0, &row) == FLATUI_ACT_NONE); // held: waits for its release
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_CHOOSE);
    flatui_menu_set_page(&m, FLATUI_CLOSED, 0, 0);
    CHECK(flatui_menu_key(&m, 0x0D, &row) == FLATUI_ACT_NONE);
}

static void testMenuRowsPerHost(void) {
    FlatUiMenu m;
    flatui_menu_init(&m, 14);
    // Not Apollo (Sunshine, or no stream): no Clipboard, no Server Commands; Disconnect first, Picture, Stats last
    static const int PLAIN[] = { FLATUI_ROW_DISCONNECT, FLATUI_ROW_QUIT, FLATUI_ROW_VR, FLATUI_ROW_KEYBOARD,
                                 FLATUI_ROW_PCKEYS, FLATUI_ROW_PICTURE, FLATUI_ROW_STATS };
    CHECK(m.quickCount == 7);
    for (int i = 0; i < 7; i++) CHECK(flatui_menu_quick_id(&m, i) == PLAIN[i]);
    CHECK(flatui_menu_quick_row(&m, FLATUI_ROW_CLIPBOARD) == -1 && flatui_menu_quick_row(&m, FLATUI_ROW_COMMANDS) == -1);
    CHECK(flatui_menu_quick_id(&m, 7) == -1 && flatui_menu_quick_id(&m, -1) == -1);
    // Apollo: all nine, in order (Picture before Stats)
    flatui_menu_set_quick(&m, 1, 4);
    CHECK(m.quickCount == 9);
    static const int ALL[] = { FLATUI_ROW_DISCONNECT, FLATUI_ROW_QUIT, FLATUI_ROW_VR, FLATUI_ROW_KEYBOARD,
                               FLATUI_ROW_PCKEYS, FLATUI_ROW_CLIPBOARD, FLATUI_ROW_COMMANDS, FLATUI_ROW_PICTURE,
                               FLATUI_ROW_STATS };
    for (int i = 0; i < 9; i++) CHECK(flatui_menu_quick_id(&m, i) == ALL[i]);
    // The chord opens it on Disconnect whatever the host
    int row = -1;
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row) == FLATUI_ACT_OPENED && m.sel == 0);
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    // An open Quick Menu keeps its row when the PC changes (Stats: row 8 with Apollo, 6 without)
    flatui_menu_set_page(&m, FLATUI_QUICK, 8, 0);
    flatui_menu_set_quick(&m, 0, 1);
    CHECK(m.quickCount == 7 && flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_STATS);
    // Its row gone (Clipboard chosen, then not Apollo): the first
    flatui_menu_set_quick(&m, 1, 4);
    flatui_menu_set_page(&m, FLATUI_QUICK, 5, 0);
    CHECK(flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_CLIPBOARD);
    flatui_menu_set_quick(&m, 0, 1);
    CHECK(m.sel == 0);
    // A page that needs Apollo, shown when the PC changes: the Quick Menu
    flatui_menu_set_quick(&m, 1, 4);
    flatui_menu_set_page(&m, FLATUI_COMMANDS, 0, 0);
    flatui_menu_set_quick(&m, 0, 1);
    CHECK(m.page == FLATUI_QUICK);
}

static void testMenuSubPages(void) {
    FlatUiMenu m;
    flatui_menu_init(&m, 14);
    flatui_menu_set_quick(&m, 1, 3); // two commands and Back
    int row = -1;
    // Clipboard: Paste from PC, Send to PC, Back; Back (and B, Esc) to the Quick Menu on Clipboard
    flatui_menu_set_page(&m, FLATUI_CLIPBOARD, 2, 0);
    CHECK(flatui_menu_rows(&m) == FLATUI_CLIP_ROWS && m.sel == 0);
    CHECK(flatui_menu_key(&m, 0x1B, &row) == FLATUI_ACT_REDRAW && m.page == FLATUI_QUICK
          && flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_CLIPBOARD);
    // Server Commands: its rows; a command's confirmation (Run, Back) and back to that command
    flatui_menu_set_page(&m, FLATUI_COMMANDS, 0, 0);
    CHECK(flatui_menu_rows(&m) == 3);
    m.sel = 1;
    m.confirmFrom = 1;
    flatui_menu_set_page(&m, FLATUI_CONFIRM, FLATUI_CONFIRM_BACK, 0);
    CHECK(flatui_menu_rows(&m) == FLATUI_CONFIRM_ROWS && m.sel == FLATUI_CONFIRM_BACK);
    CHECK(flatui_menu_back(&m) == FLATUI_ACT_REDRAW && m.page == FLATUI_COMMANDS && m.sel == 1);
    CHECK(flatui_menu_back(&m) == FLATUI_ACT_REDRAW && m.page == FLATUI_QUICK
          && flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_COMMANDS);
    CHECK(flatui_menu_back(&m) == FLATUI_ACT_CLOSE);
    // The chord on a sub-page disconnects, as on the Quick Menu
    flatui_menu_set_page(&m, FLATUI_PCKEYS, 0, 0);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row) == FLATUI_ACT_DISCONNECT_NOW);
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    // Stats: left and right step its choice in place; A chooses it (the caller steps it on)
    flatui_menu_set_page(&m, FLATUI_QUICK, flatui_menu_quick_row(&m, FLATUI_ROW_STATS), 0);
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 0, &row) == FLATUI_ACT_CYCLE && m.dx == 1 && row == m.sel);
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, B(LEFT), 0, 0, 0, 0, &row) == FLATUI_ACT_CYCLE && m.dx == -1);
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, 0, 0, -30000, 0, 0, &row) == FLATUI_ACT_CYCLE && m.dx == -1); // the stick too
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    CHECK(flatui_menu_key(&m, 0x27, &row) == FLATUI_ACT_CYCLE && m.dx == 1);
    CHECK(flatui_menu_key(&m, 0x25, &row) == FLATUI_ACT_CYCLE && m.dx == -1);
    // The choices: Off, Full, Compact, Minimal round; Off keeps the style
    CHECK(flatui_stats_choice(0, STATS_STYLE_LITE) == 0 && flatui_stats_choice(1, STATS_STYLE_FULL) == 1);
    CHECK(flatui_stats_choice(1, STATS_STYLE_HUD) == 2 && flatui_stats_choice(1, STATS_STYLE_LITE) == 3);
    CHECK(flatui_stats_choice(1, 9) == 1);
    CHECK(flatui_stats_choice(1, STATS_STYLE_GRAPHS) == 1);   // the headset's alone: Full here
    CHECK(flatui_stats_step(3, 1) == 0 && flatui_stats_step(0, -1) == 3 && flatui_stats_step(1, 1) == 2);
    int on = 1, style = STATS_STYLE_HUD;
    flatui_stats_set(0, &on, &style);
    CHECK(on == 0 && style == STATS_STYLE_HUD);
    flatui_stats_set(3, &on, &style);
    CHECK(on == 1 && style == STATS_STYLE_LITE);
}

// Native (lane qmpic): the Picture page: its rows (HDR's only while the picture is HDR, the chosen row kept), the
// pad's and the keys' left and right on its tracks and Sharpen (held: repeated), A, B and Esc back to Picture
static void testPicturePage(void) {
    FlatUiMenu m;
    flatui_menu_init(&m, 14);
    int row = -1;
    static const int SDR[] = { FLATUI_PIC_BRIGHTNESS, FLATUI_PIC_CONTRAST, FLATUI_PIC_GAMMA, FLATUI_PIC_SATURATION,
                               FLATUI_PIC_SHARPEN, FLATUI_PIC_RESET, FLATUI_PIC_BACK };
    CHECK(m.picCount == 7);
    for (int i = 0; i < 7; i++) CHECK(flatui_menu_pic_id(&m, i) == SDR[i]);
    CHECK(flatui_menu_pic_row(&m, FLATUI_PIC_HDR_WHITE) == -1 && flatui_menu_pic_id(&m, 7) == -1);
    flatui_menu_set_picture(&m, 1);
    CHECK(m.picCount == FLATUI_PIC_IDS);
    for (int i = 0; i < FLATUI_PIC_IDS; i++) CHECK(flatui_menu_pic_id(&m, i) == i);
    // Opened from the Quick Menu's Picture row: its first row; the rows the page has
    flatui_menu_set_page(&m, FLATUI_PICTURE, 5, 0);
    CHECK(m.sel == 0 && flatui_menu_rows(&m) == FLATUI_PIC_IDS);
    // HDR's rows go while one of them is chosen: the first; a row that stays keeps its place by what it is
    m.sel = flatui_menu_pic_row(&m, FLATUI_PIC_HDR_BLACK);
    flatui_menu_set_picture(&m, 0);
    CHECK(m.sel == 0 && flatui_menu_rows(&m) == 7);
    m.sel = flatui_menu_pic_row(&m, FLATUI_PIC_RESET);
    flatui_menu_set_picture(&m, 1);
    CHECK(flatui_menu_pic_id(&m, m.sel) == FLATUI_PIC_RESET);
    flatui_menu_set_picture(&m, 0);
    CHECK(flatui_menu_pic_id(&m, m.sel) == FLATUI_PIC_RESET);
    // Left and right on a track: its value steps (CYCLE with dx), the D-pad, the stick and the arrow keys
    m.sel = 0;
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 1000, &row) == FLATUI_ACT_CYCLE && m.dx == 1 && row == 0);
    // held: again after 400 ms, then every 80 ms
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 1300, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 1400, &row) == FLATUI_ACT_CYCLE && m.dx == 1);
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 1450, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 1480, &row) == FLATUI_ACT_CYCLE);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 1500, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 2500, &row) == FLATUI_ACT_NONE); // let go: no more
    CHECK(flatui_menu_pad(&m, 0, 0, -30000, 0, 3000, &row) == FLATUI_ACT_CYCLE && m.dx == -1);
    CHECK(flatui_menu_pad(&m, 0, 0, -30000, 0, 3400, &row) == FLATUI_ACT_CYCLE);
    CHECK(flatui_menu_pad(&m, 0, 0, -30000, 0, 3480, &row) == FLATUI_ACT_CYCLE); // the stick's repeat is faster too
    flatui_menu_pad(&m, 0, 0, 0, 0, 3500, &row);
    CHECK(flatui_menu_key(&m, 0x27, &row) == FLATUI_ACT_CYCLE && m.dx == 1);
    CHECK(flatui_menu_key(&m, 0x25, &row) == FLATUI_ACT_CYCLE && m.dx == -1);
    // Sharpen: left and right step it, held it does not repeat (three choices)
    m.sel = flatui_menu_pic_row(&m, FLATUI_PIC_SHARPEN);
    CHECK(flatui_menu_pad(&m, B(LEFT), 0, 0, 0, 5000, &row) == FLATUI_ACT_CYCLE && m.dx == -1);
    CHECK(flatui_menu_pad(&m, B(LEFT), 0, 0, 0, 6000, &row) == FLATUI_ACT_NONE);
    flatui_menu_pad(&m, 0, 0, 0, 0, 6100, &row);
    // Reset and Back: sideways is nothing, A chooses
    m.sel = flatui_menu_pic_row(&m, FLATUI_PIC_RESET);
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 7000, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_key(&m, 0x27, &row) == FLATUI_ACT_NONE);
    flatui_menu_pad(&m, 0, 0, 0, 0, 7100, &row);
    flatui_menu_pad(&m, B(A), 0, 0, 0, 7200, &row);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 7300, &row) == FLATUI_ACT_CHOOSE && flatui_menu_pic_id(&m, row) == FLATUI_PIC_RESET);
    // The D-pad down wraps through the rows; B back to the Quick Menu on Picture; Esc too
    CHECK(flatui_menu_pad(&m, B(DOWN), 0, 0, 0, 7400, &row) == FLATUI_ACT_REDRAW && flatui_menu_pic_id(&m, m.sel) == FLATUI_PIC_BACK);
    flatui_menu_pad(&m, 0, 0, 0, 0, 7500, &row);
    flatui_menu_pad(&m, B(B), 0, 0, 0, 7600, &row);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 7700, &row) == FLATUI_ACT_REDRAW && m.page == FLATUI_QUICK
          && flatui_menu_quick_id(&m, m.sel) == FLATUI_ROW_PICTURE);
    flatui_menu_set_page(&m, FLATUI_PICTURE, 0, 0);
    CHECK(flatui_menu_key(&m, 0x1B, &row) == FLATUI_ACT_REDRAW && m.page == FLATUI_QUICK);
    // The chord on it disconnects, as on every page
    flatui_menu_set_page(&m, FLATUI_PICTURE, 0, 0);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 8000, &row) == FLATUI_ACT_DISCONNECT_NOW);
}

// Native (lane qmpic): the Picture page's values: the headset's settings in its units, steps, a track's place, Reset,
// and what the flat presenter draws with
static void testPictureValues(void) {
    Settings s;
    settings_defaults(&s);
    CHECK(flatui_pic_is_track(FLATUI_PIC_BRIGHTNESS) && flatui_pic_is_track(FLATUI_PIC_HDR_SATURATION));
    CHECK(!flatui_pic_is_track(FLATUI_PIC_SHARPEN) && flatui_pic_adjusts(FLATUI_PIC_SHARPEN));
    CHECK(!flatui_pic_adjusts(FLATUI_PIC_RESET) && !flatui_pic_adjusts(FLATUI_PIC_BACK) && !flatui_pic_adjusts(-1));
    // The grade by 5s, held to its lane, to the next 5 from a value in between
    CHECK(flatui_pic_step(&s, FLATUI_PIC_BRIGHTNESS, 1) && s.picture_brightness == 5);
    s.picture_brightness = 48;
    CHECK(flatui_pic_step(&s, FLATUI_PIC_BRIGHTNESS, 1) && s.picture_brightness == 50);
    CHECK(!flatui_pic_step(&s, FLATUI_PIC_BRIGHTNESS, 1) && s.picture_brightness == 50);
    s.picture_brightness = -3;
    CHECK(flatui_pic_step(&s, FLATUI_PIC_BRIGHTNESS, -1) && s.picture_brightness == -5);
    s.picture_brightness = -3;
    CHECK(flatui_pic_step(&s, FLATUI_PIC_BRIGHTNESS, 1) && s.picture_brightness == 0);
    s.picture_contrast = 52;
    CHECK(flatui_pic_step(&s, FLATUI_PIC_CONTRAST, -1) && s.picture_contrast == 50);
    CHECK(!flatui_pic_step(&s, FLATUI_PIC_CONTRAST, -1));
    CHECK(flatui_pic_step(&s, FLATUI_PIC_GAMMA, 1) && s.picture_gamma == 105);
    s.picture_saturation = 200;
    CHECK(!flatui_pic_step(&s, FLATUI_PIC_SATURATION, 1) && flatui_pic_step(&s, FLATUI_PIC_SATURATION, -1)
          && s.picture_saturation == 195);
    // Sharpen round Off, Normal, Quality
    s.sharpening = 2;
    CHECK(flatui_pic_step(&s, FLATUI_PIC_SHARPEN, 1) && s.sharpening == 0);
    CHECK(flatui_pic_step(&s, FLATUI_PIC_SHARPEN, -1) && s.sharpening == 2);
    // HDR brightness: Auto below 80, then 10 nits a step to 480, across a notch both ways (none of them catches it)
    s.hdr_white = HDR_WHITE_AUTO;
    CHECK(!flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, -1) && s.hdr_white == HDR_WHITE_AUTO);
    CHECK(flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, 1) && s.hdr_white == 80);
    CHECK(flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, -1) && s.hdr_white == HDR_WHITE_AUTO);
    s.hdr_white = 200;
    CHECK(flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, 1) && s.hdr_white == 210);
    CHECK(flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, -1) && s.hdr_white == 200);
    CHECK(flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, -1) && s.hdr_white == 190);
    s.hdr_white = 205; // the laser's 5s land on the tens
    CHECK(flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, 1) && s.hdr_white == 210);
    s.hdr_white = 205;
    CHECK(flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, -1) && s.hdr_white == 200);
    s.hdr_white = 480;
    CHECK(!flatui_pic_step(&s, FLATUI_PIC_HDR_WHITE, 1));
    // Black level and HDR saturation by 5s in their lanes
    s.hdr_black = 50;
    CHECK(!flatui_pic_step(&s, FLATUI_PIC_HDR_BLACK, 1) && flatui_pic_step(&s, FLATUI_PIC_HDR_BLACK, -1) && s.hdr_black == 45);
    s.hdr_saturation = 0;
    CHECK(!flatui_pic_step(&s, FLATUI_PIC_HDR_SATURATION, -1) && flatui_pic_step(&s, FLATUI_PIC_HDR_SATURATION, 1)
          && s.hdr_saturation == 5);
    // The laser on a track: the headset's drag (whole units; HDR brightness Auto at the start, notches catching)
    CHECK(flatui_pic_set_at(&s, FLATUI_PIC_CONTRAST, 1.0f) && s.picture_contrast == PICTURE_CONTRAST_MAX);
    flatui_pic_set_at(&s, FLATUI_PIC_BRIGHTNESS, 0.5f);
    CHECK(s.picture_brightness == 0);
    flatui_pic_set_at(&s, FLATUI_PIC_GAMMA, 0.0f);
    CHECK(s.picture_gamma == PICTURE_GAMMA_MIN);
    flatui_pic_set_at(&s, FLATUI_PIC_HDR_WHITE, 0.0f);
    CHECK(s.hdr_white == HDR_WHITE_AUTO);
    flatui_pic_set_at(&s, FLATUI_PIC_HDR_WHITE, 1.0f);
    CHECK(s.hdr_white == 480);
    flatui_pic_set_at(&s, FLATUI_PIC_HDR_WHITE, (41.0f - 15.0f) / 81.0f); // unit 41: 205 nits
    CHECK(s.hdr_white == 200); // 205 caught by the 200 notch
    flatui_pic_set_at(&s, FLATUI_PIC_HDR_BLACK, 0.0f);
    CHECK(s.hdr_black == HDR_BLACK_MIN);
    flatui_pic_set_at(&s, FLATUI_PIC_HDR_SATURATION, 1.0f);
    CHECK(s.hdr_saturation == 150);
    CHECK(!flatui_pic_set_at(&s, FLATUI_PIC_SHARPEN, 0.5f));
    // Places as the headset's panel draws them, the tick at the picture as streamed
    s.picture_brightness = 0;
    CHECK(fabsf(flatui_pic_place(&s, FLATUI_PIC_BRIGHTNESS) - 0.5f) < 1e-4f);
    CHECK(fabsf(flatui_pic_mark(FLATUI_PIC_BRIGHTNESS) - 0.5f) < 1e-4f);
    CHECK(fabsf(flatui_pic_mark(FLATUI_PIC_GAMMA) - (100.0f - 50.0f) / 150.0f) < 1e-4f);
    CHECK(flatui_pic_mark(FLATUI_PIC_HDR_WHITE) < 0.0f && flatui_pic_mark(FLATUI_PIC_SHARPEN) < 0.0f);
    s.hdr_white = HDR_WHITE_AUTO;
    CHECK(flatui_pic_place(&s, FLATUI_PIC_HDR_WHITE) == 0.0f);
    float at[12];
    CHECK(flatui_pic_notches(FLATUI_PIC_HDR_WHITE, at, 12) == 7 && at[0] > 0.0f && at[6] < 1.0f);
    CHECK(flatui_pic_notches(FLATUI_PIC_HDR_BLACK, at, 12) == 11 && fabsf(at[0]) < 1e-4f
          && fabsf(at[5] - 0.5f) < 1e-4f && fabsf(at[10] - 1.0f) < 1e-4f);
    CHECK(flatui_pic_notches(FLATUI_PIC_HDR_SATURATION, at, 12) == 7 && fabsf(at[0]) < 1e-4f
          && fabsf(at[6] - 1.0f) < 1e-4f);
    CHECK(flatui_pic_notches(FLATUI_PIC_BRIGHTNESS, at, 12) == 0);
    // Reset: the grade's four, nothing else
    s.picture_brightness = 10;
    s.picture_saturation = 150;
    s.sharpening = 2;
    s.hdr_black = 20;
    CHECK(flatui_pic_reset(&s) && s.picture_brightness == 0 && s.picture_saturation == 100 && s.sharpening == 2
          && s.hdr_black == 20);
    CHECK(!flatui_pic_reset(&s));
    // What the presenter draws with: the grade off as streamed, on with any row moved, its numbers pictureGradeFor's
    FlatUiPicture p;
    flatui_picture_of(&s, &p);
    CHECK(!p.gradeOn && p.sharpen == 2 && p.hdrBlack == 20);
    s.picture_brightness = 20;
    s.picture_gamma = 150;
    s.hdr_white = 250;
    s.hdr_saturation = 90;
    flatui_picture_of(&s, &p);
    int units[PICTURE_VALUES] = { 20, 100, 150, 100 };
    PictureGrade g = pictureGradeFor(units);
    CHECK(p.gradeOn && p.grade[0] == g.offset && p.grade[1] == g.contrast && p.grade[2] == g.exponent
          && p.grade[3] == g.saturation);
    CHECK(fabsf(p.grade[0] - 0.2f) < 1e-5f && p.hdrWhite == 250 && p.hdrSaturation == 90);
    flatui_picture_of(NULL, &p);
    CHECK(!p.gradeOn && p.hdrSaturation == HDR_SATURATION_DEFAULT && p.hdrWhite == HDR_WHITE_AUTO);
}

static void testKeyboardPad(void) {
    FlatUiMenu m;
    flatui_menu_init(&m, 14);
    int row = -1;
    flatui_menu_set_page(&m, FLATUI_KEYBOARD, 0, 0);
    CHECK(flatui_menu_rows(&m) == 0);
    // A down: the key goes down; A up: up
    CHECK(flatui_menu_pad(&m, B(A), 0, 0, 0, 0, &row) == FLATUI_ACT_KEY_DOWN);
    CHECK(flatui_menu_pad(&m, B(A), 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_KEY_UP);
    // A tap between two frames: down now, up on the next
    CHECK(flatui_menu_pad(&m, 0, B(A), 0, 0, 0, &row) == FLATUI_ACT_KEY_DOWN);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_KEY_UP);
    // The D-pad and the stick move both ways
    CHECK(flatui_menu_pad(&m, B(RIGHT), 0, 0, 0, 0, &row) == FLATUI_ACT_MOVE && m.dx == 1 && m.dy == 0);
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, B(UP), 0, 0, 0, 0, &row) == FLATUI_ACT_MOVE && m.dx == 0 && m.dy == -1);
    flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, 0, 0, -30000, 0, 100, &row) == FLATUI_ACT_MOVE && m.dx == -1);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 200, &row) == FLATUI_ACT_NONE);
    // The keys of the window are the PC's, not the page's
    CHECK(flatui_menu_key(&m, 0x1B, &row) == FLATUI_ACT_NONE);
    // B hides it
    flatui_menu_pad(&m, B(B), 0, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, 0, &row) == FLATUI_ACT_CLOSE);
    // The chord on the keyboard opens the Quick Menu (Disconnect chosen), not a disconnect
    flatui_menu_set_page(&m, FLATUI_KEYBOARD, 0, 0);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, 0, &row) == FLATUI_ACT_OPENED && m.page == FLATUI_QUICK
          && m.sel == 0);
}

static int keyOf(int map, int vk) {
    for (int i = 0; i < kbfKeyCountFor(map); i++)
        if (kbfKey(i)->vk == vk && kbfKey(i)->kind != KBF_LAYOUT) return i;
    return -1;
}

// The middle of a key in the window
static void keyMid(const FlatUiKbLayout* l, int map, int key, int* x, int* y) {
    float r[4];
    kbfKeyRectFor(map, key, r);
    *x = l->x + (int)((r[0] + r[2]) * 0.5f * (float)l->w);
    *y = l->y + (int)((r[1] + r[3]) * 0.5f * (float)l->h);
}

static void testKeyboardLayout(void) {
    FlatUiKbLayout l;
    // 1920x1080: the whole width, 46 % of the height, at the bottom
    flatui_kb_layout(1920, 1080, &l);
    CHECK(l.w == 1920 && l.h == 497 && l.x == 0 && l.y + l.h == 1080);
    // An ultrawide window: no wider than 4:1, centred
    flatui_kb_layout(3440, 1080, &l);
    CHECK(l.w == (int)(4.0f * 497 + 0.5f) && l.x == (3440 - l.w) / 2);
    flatui_kb_layout(0, 1080, &l);
    CHECK(l.w == 0 && !flatui_kb_inside(&l, 0, 0));
    // Every key of every map is found at its own middle, and the window above the keyboard is no key
    flatui_kb_layout(1920, 1080, &l);
    for (int map = 0; map < KB_MAP_COUNT; map++) {
        for (int i = 0; i < kbfKeyCountFor(map); i++) {
            int x, y;
            if (map == KB_MAP_KOREAN && i == KBF_ISO_KEY) continue;   // no key there on Korean
            keyMid(&l, map, i, &x, &y);
            CHECK(flatui_kb_key_at(&l, map, x, y) == i);
        }
    }
    CHECK(flatui_kb_key_at(&l, KB_MAP_QWERTY, 960, l.y - 1) == -1);
    CHECK(flatui_kb_key_at(&l, KB_MAP_QWERTY, 1, l.y + 1) == -1);   // the sheet's edge, between keys
    // The keys the brief lists are all there
    static const int WANT[] = { 0x1B, 0x70, 0x7B, 0x2D, 0x2E, 0xC0, 0x31, 0x30, 0xBD, 0xBB, 0x08, 0x09, 0x51,
                                0x50, 0xDB, 0xDD, 0xDC, 0x14, 0x41, 0x4C, 0xBA, 0xDE, 0x0D, 0xA0, 0x5A, 0xBF,
                                0x26, 0xA2, 0x5B, 0xA4, 0x20, 0x24, 0x23, 0x21, 0x22, 0x25, 0x28, 0x27 };
    for (size_t i = 0; i < sizeof(WANT) / sizeof(WANT[0]); i++) CHECK(keyOf(KB_MAP_QWERTY, WANT[i]) >= 0);
    // Hide is the layout key
    int hide = -1;
    for (int i = 0; i < kbfKeyCountFor(0); i++)
        if (flatui_kb_is_hide(i)) hide = i;
    CHECK(hide >= 0 && !flatui_kb_is_hide(keyOf(0, 0x20)));
    // The ISO key only where the map has one
    CHECK(kbfKeyCountFor(KB_MAP_AZERTY) == kbfKeyCountFor(KB_MAP_QWERTY) + 1);
    // The D-pad: Q right is W, W left is Q, Q up is 1 (or 2), A down is Z (or the ISO key on AZERTY's own map)
    int q = flatui_kb_first(0), w = keyOf(0, 0x57), a = keyOf(0, 0x41), z = keyOf(0, 0x5A);
    CHECK(q == keyOf(0, 0x51));
    CHECK(flatui_kb_move(0, q, 1, 0) == w && flatui_kb_move(0, w, -1, 0) == q);
    int up = flatui_kb_move(0, q, 0, -1);
    CHECK(up == keyOf(0, 0x31) || up == keyOf(0, 0x32));
    CHECK(flatui_kb_move(0, a, 0, 1) == z || flatui_kb_move(0, a, 0, 1) == keyOf(0, 0xA0));
    // At an edge: stays
    int esc = keyOf(0, 0x1B);
    CHECK(flatui_kb_move(0, esc, -1, 0) == esc && flatui_kb_move(0, esc, 0, -1) == esc);
    CHECK(flatui_kb_move(0, q, 0, 0) == q && flatui_kb_move(0, -1, 1, 0) == -1);
    // The focus kept over a change of the map ("Send to PC" on Korean is QWERTY): not on a key the map hasn't
    CHECK(flatui_kb_focus(KB_MAP_KOREAN, KBF_HANGUL_KEY) == KBF_HANGUL_KEY);
    int from = flatui_kb_focus(KB_MAP_QWERTY, KBF_HANGUL_KEY);
    CHECK(from == q && flatui_kb_move(KB_MAP_QWERTY, from, 1, 0) == w);
    CHECK(flatui_kb_move(KB_MAP_QWERTY, KBF_HANGUL_KEY, 1, 0) == KBF_HANGUL_KEY);   // what it was stuck on
    CHECK(flatui_kb_focus(KB_MAP_KOREAN, KBF_ISO_KEY) == q && flatui_kb_focus(KB_MAP_AZERTY, KBF_ISO_KEY) == KBF_ISO_KEY);
    CHECK(flatui_kb_focus(0, -1) == q && flatui_kb_focus(0, esc) == esc);
    // Every key is reached from Q by the D-pad (no key the pad can't get to)
    for (int map = 0; map < KB_MAP_COUNT; map++) {
        int n = kbfKeyCountFor(map), seen[KBF_KEY_COUNT_MAX] = { 0 }, queue[KBF_KEY_COUNT_MAX], qh = 0, qt = 0;
        queue[qt++] = flatui_kb_first(map);
        seen[queue[0]] = 1;
        while (qh < qt) {
            int k = queue[qh++];
            static const int D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int d = 0; d < 4; d++) {
                int to = flatui_kb_move(map, k, D[d][0], D[d][1]);
                if (to >= 0 && !seen[to]) {
                    seen[to] = 1;
                    queue[qt++] = to;
                }
            }
        }
        // (the ISO key's index has no key on Korean)
        CHECK(qt == n - (map == KB_MAP_KOREAN) && !(map == KB_MAP_KOREAN && seen[KBF_ISO_KEY]));
    }
}

static void testKeyboardLatching(void) {
    // The headset's Full keyboard rules, through the flat keyboard's keys (a click is a press and a release)
    FlatUiKbLayout l;
    flatui_kb_layout(1920, 1080, &l);
    KbFull k;
    kbfInit(&k);
    KbfEvent ev;
    int x, y;
    int shift = keyOf(0, 0xA0), ctrl = keyOf(0, 0xA2), alt = keyOf(0, 0xA4), win = keyOf(0, 0x5B);
    int a = keyOf(0, 0x41), caps = keyOf(0, 0x14);
    // Shift tapped: lit for the next key only
    keyMid(&l, 0, shift, &x, &y);
    kbfPress(&k, flatui_kb_key_at(&l, 0, x, y), 0, 0, &ev);
    CHECK(ev.kind == KBF_EV_NONE);
    kbfRelease(&k, 0, 100000000LL, &ev);
    CHECK(kbfDownMods(&k) == KBF_LSHIFT);
    CHECK(!strcmp(kbfLabelFor(0, a, kbfDownMods(&k), k.caps), "A"));
    kbfPress(&k, a, 0, 200000000LL, &ev);
    CHECK(ev.kind == KBF_EV_DOWN && ev.vk == 0x41 && (ev.mods & KBF_LSHIFT));
    kbfRelease(&k, 0, 300000000LL, &ev);
    CHECK(ev.kind == KBF_EV_UP && kbfDownMods(&k) == 0);
    kbfPress(&k, a, 0, 400000000LL, &ev);
    CHECK(ev.kind == KBF_EV_DOWN && ev.mods == 0);
    kbfRelease(&k, 0, 500000000LL, &ev);
    // Ctrl, Alt and Win together for one key (Ctrl+Alt+Del's way), then all down again
    kbfPress(&k, ctrl, 0, 0, &ev);
    kbfRelease(&k, 0, 1, &ev);
    kbfPress(&k, alt, 0, 2, &ev);
    kbfRelease(&k, 0, 3, &ev);
    kbfPress(&k, win, 0, 4, &ev);
    kbfRelease(&k, 0, 5, &ev);
    CHECK(kbfModifierByte(kbfDownMods(&k)) == (0x02 | 0x04 | 0x08));
    kbfPress(&k, a, 0, 6, &ev);
    CHECK(ev.kind == KBF_EV_DOWN && kbfModifierByte(ev.mods) == 0x0E);
    kbfRelease(&k, 0, 7, &ev);
    CHECK(kbfDownMods(&k) == 0);
    // A lit one tapped again: off, nothing sent with the next key
    kbfPress(&k, shift, 0, 0, &ev);
    kbfRelease(&k, 0, 1, &ev);
    kbfPress(&k, shift, 0, 2, &ev);
    kbfRelease(&k, 0, 3, &ev);
    CHECK(kbfDownMods(&k) == 0);
    // Held past the hold time: locked through the keys after it
    kbfPress(&k, shift, 0, 0, &ev);
    kbfTick(&k, 0, KBF_HOLD_NS_DEFAULT + 1, &ev);
    kbfRelease(&k, 0, KBF_HOLD_NS_DEFAULT + 2, &ev);
    for (int i = 0; i < 2; i++) {
        kbfPress(&k, a, 0, 0, &ev);
        kbfRelease(&k, 0, 1, &ev);
        CHECK(kbfDownMods(&k) == KBF_LSHIFT);
    }
    // Caps toggles: the key goes to the PC, and the letters' labels follow
    kbfReleaseAll(&k, &ev);
    kbfPress(&k, caps, 0, 0, &ev);
    CHECK(ev.kind == KBF_EV_DOWN && ev.vk == 0x14 && k.caps == 1);
    kbfRelease(&k, 0, 1, &ev);
    CHECK(ev.kind == KBF_EV_UP && !strcmp(kbfLabelFor(0, a, 0, k.caps), "A"));
    kbfPress(&k, caps, 0, 2, &ev);
    kbfRelease(&k, 0, 3, &ev);
    CHECK(k.caps == 0 && !strcmp(kbfLabelFor(0, a, 0, k.caps), "a"));
    // AZERTY's labels on the same keys (the PC's layout makes the character)
    CHECK(!strcmp(kbfLabelFor(KB_MAP_AZERTY, keyOf(KB_MAP_AZERTY, 0x51), 0, 0), "a"));
    CHECK(!strcmp(kbfLabelFor(KB_MAP_QWERTZ, keyOf(KB_MAP_QWERTZ, 0x59), 0, 0), "z"));
}

static void testSpans(void) {
    // A 6x5 picture: a rounded card (the corners' pixels not drawn), one empty row
    enum { W = 6, H = 5 };
    uint8_t px[W * H * 4];
    memset(px, 0, sizeof(px));
    static const char* ROWS[H] = { ".####.", "######", "######", "......", "..##.." };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (ROWS[y][x] == '#') px[(y * W + x) * 4 + 3] = 255;
    FlatUiSpan s[8];
    int n = flatui_spans(px, W, H, s, 8);
    CHECK(n == 3);
    CHECK(s[0].x == 1 && s[0].y == 0 && s[0].w == 4 && s[0].h == 1);
    CHECK(s[1].x == 0 && s[1].y == 1 && s[1].w == 6 && s[1].h == 2);
    CHECK(s[2].x == 2 && s[2].y == 4 && s[2].w == 2 && s[2].h == 1);
    // No room: the last one grows over the rest (rows 1..4, the widest run)
    n = flatui_spans(px, W, H, s, 2);
    CHECK(n == 2 && s[1].x == 0 && s[1].y == 1 && s[1].w == 6 && s[1].h == 4);
    CHECK(flatui_spans(NULL, W, H, s, 8) == 0 && flatui_spans(px, W, H, s, 0) == 0);
}

static void testMenuLayout(void) {
    FlatUiMenuLayout l;
    // 720 tall: scale 1
    flatui_menu_layout(1280, 720, 8, &l);
    CHECK(l.scale > 0.99f && l.scale < 1.01f && l.w == 560 && l.h == 88 + 64 * 8 + 16);
    CHECK(l.x == (1280 - 560) / 2 && l.y == (720 - l.h) / 2);
    // 3440x1440: twice the size, still the window's own pixels
    flatui_menu_layout(3440, 1440, 8, &l);
    CHECK(l.scale > 1.99f && l.scale < 2.01f && l.w == 1120 && l.h <= 1440);
    // PC Keys' ten rows fit a 1440 tall window, and a 1080 one
    flatui_menu_layout(3440, 1440, 10, &l);
    CHECK(l.h <= (int)(0.93f * 1440) && l.y >= 0);
    flatui_menu_layout(1920, 1080, 10, &l);
    CHECK(l.h <= (int)(0.93f * 1080) && l.y >= 0 && l.x >= 0);
    // A 4K window: no bigger than 2.5
    flatui_menu_layout(3840, 2160, 8, &l);
    CHECK(l.scale <= 2.5f && l.w == 1400);
    // A narrow window: it fits the width
    flatui_menu_layout(400, 1080, 8, &l);
    CHECK(l.w <= 360 && l.x >= 0);
    // Rows by point: the title is none, each row its own, outside none
    flatui_menu_layout(1280, 720, 8, &l);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + 10) == -1);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + l.titleH) == 0);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + l.titleH + l.rowH * 2 + 1) == 2);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + l.titleH + l.rowH * 8 + 1) == -1); // the bottom pad
    CHECK(flatui_menu_row_at(&l, l.x - 1, l.y + l.titleH) == -1);
    CHECK(flatui_menu_inside(&l, l.x, l.y) && !flatui_menu_inside(&l, l.x + l.w, l.y));
}

// Native (lane qmpic): the Picture page's card: wider, at the window's right; its tracks by point
static void testPictureLayout(void) {
    FlatUiMenuLayout l;
    flatui_menu_layout_picture(1280, 720, 7, &l);
    CHECK(l.w == 760 && l.x + l.w == 1280 - 16 && l.y >= 0);
    flatui_menu_layout_picture(1920, 1080, FLATUI_PIC_IDS, &l);
    CHECK(l.h <= (int)(0.93f * 1080) && l.x + l.w <= 1920 && l.x > 1920 / 2 - l.w / 2);
    flatui_menu_layout_picture(400, 1080, 7, &l); // narrow: it fits, from the left
    CHECK(l.x >= 0 && l.x + l.w <= 400);
    flatui_menu_layout_picture(1280, 720, 7, &l);
    float x0, x1;
    flatui_menu_track_span(&l, &x0, &x1);
    CHECK(x0 > 250.0f && x1 > x0 && x1 < (float)l.w - 100.0f);
    int y2 = l.y + l.titleH + l.rowH * 2 + l.rowH / 2;
    CHECK(fabsf(flatui_menu_track_at(&l, 2, l.x + (int)x0, y2)) < 0.01f);
    CHECK(fabsf(flatui_menu_track_at(&l, 2, l.x + (int)((x0 + x1) / 2), y2) - 0.5f) < 0.01f);
    CHECK(flatui_menu_track_at(&l, 2, l.x + (int)x1 + 5, y2) == 1.0f);   // just past the end: its end
    CHECK(flatui_menu_track_at(&l, 2, l.x + 40, y2) < 0.0f);            // the label
    CHECK(flatui_menu_track_at(&l, 3, l.x + (int)x0 + 10, y2) < 0.0f);  // another row
    CHECK(flatui_menu_track_at(&l, 2, l.x + (int)x0 + 10, l.y + 5) < 0.0f);
}

static void testModeControl(void) {
    long v[4] = { 9, 9, 9, 9 };
    // The stream's size on the games' server, with the flag the headset test set
    CHECK(flatui_mode_value(v, 1, 3440, 1440) == 1 && v[0] == 1 && v[1] == 3440 && v[2] == 1440 && v[3] == 1);
    CHECK(flatui_mode_value(v, 1, 2560, 1440) == 1 && v[1] == 2560 && v[2] == 1440);
    // Sizes that can't be a mode, a server not known: nothing set
    CHECK(flatui_mode_value(v, 1, 0, 1440) == 0 && flatui_mode_value(v, 1, 3440, 100) == 0);
    CHECK(flatui_mode_value(v, 1, 20000, 1440) == 0 && flatui_mode_value(v, -1, 1920, 1080) == 0);
    // Back: what was there, else 1920x1080 without the flag (the headset's "1,1920,1080,0")
    long prev[4] = { 1, 2560, 1600, 1 };
    flatui_mode_restore_value(v, 1, 1, prev);
    CHECK(v[0] == 1 && v[1] == 2560 && v[2] == 1600 && v[3] == 1);
    flatui_mode_restore_value(v, 1, 0, NULL);
    CHECK(v[0] == 1 && v[1] == 1920 && v[2] == 1080 && v[3] == 0);
    flatui_mode_restore_value(v, -1, 0, NULL);
    CHECK(v[0] == 0);
    // Server 0's display among those tried
    int ids[3] = { 1, 0, -1 };
    CHECK(flatui_mode_control_display(ids, 3) == 1);
    int none[2] = { 1, -1 };
    CHECK(flatui_mode_control_display(none, 2) == -1 && flatui_mode_control_display(ids, 0) == -1);
}


static void testCharKey(void) {
    int vk, sh;
    CHECK(flatui_char_key('a', &vk, &sh) && vk == 0x41 && !sh);
    CHECK(flatui_char_key('Z', &vk, &sh) && vk == 0x5A && sh);
    CHECK(flatui_char_key('7', &vk, &sh) && vk == 0x37 && !sh);
    CHECK(flatui_char_key('!', &vk, &sh) && vk == 0x31 && sh);
    CHECK(flatui_char_key(')', &vk, &sh) && vk == 0x30 && sh);
    CHECK(flatui_char_key('@', &vk, &sh) && vk == 0x32 && sh);
    CHECK(flatui_char_key(' ', &vk, &sh) && vk == 0x20 && !sh);
    CHECK(flatui_char_key('\n', &vk, &sh) && vk == 0x0D && !sh);
    CHECK(flatui_char_key('\r', &vk, &sh) && vk == 0x0D);
    CHECK(flatui_char_key('\t', &vk, &sh) && vk == 0x09);
    CHECK(flatui_char_key('\b', &vk, &sh) && vk == 0x08);
    CHECK(flatui_char_key('.', &vk, &sh) && vk == 0xBE && !sh);
    CHECK(flatui_char_key('?', &vk, &sh) && vk == 0xBF && sh);
    CHECK(flatui_char_key('_', &vk, &sh) && vk == 0xBD && sh);
    CHECK(flatui_char_key('"', &vk, &sh) && vk == 0xDE && sh);
    CHECK(flatui_char_key('\\', &vk, &sh) && vk == 0xDC && !sh);
    CHECK(flatui_char_key('~', &vk, &sh) && vk == 0xC0 && sh);
    CHECK(!flatui_char_key(0xC3, &vk, &sh));   // the first byte of a UTF-8 character: text
    CHECK(!flatui_char_key(0x01, &vk, &sh));
}

static void testModeFit(void) {
    int w, h;
    CHECK(flatui_mode_fit(3440, 1440, 1920, 1080, &w, &h) && w == 1920 && h == 804);   // 21:9
    CHECK(flatui_mode_fit(2560, 1440, 1920, 1080, &w, &h) && w == 1920 && h == 1080);  // 16:9 fills it
    CHECK(flatui_mode_fit(5120, 1440, 1920, 1080, &w, &h) && w == 1920 && h == 540);   // 32:9
    CHECK(flatui_mode_fit(1080, 2400, 1920, 1080, &w, &h) && w == 486 && h == 1080);   // a portrait phone
    CHECK(flatui_mode_fit(1600, 1200, 1920, 1080, &w, &h) && w == 1440 && h == 1080);  // 4:3
    CHECK(flatui_mode_fit(1280, 720, 1920, 1080, &w, &h) && w == 1280 && h == 720);    // smaller: as it is
    CHECK(!flatui_mode_fit(0, 1440, 1920, 1080, &w, &h));
}

static void testPointerFix(void) {
    int x = 100, y = 500;
    flatui_pointer_fix(1920, 804, 1920, 1080, &x, &y);   // 21:9 in 1920x1080: 138 px too low
    CHECK(x == 100 && y == 362);
    x = 5; y = 50;
    flatui_pointer_fix(1920, 804, 1920, 1080, &x, &y);   // above the top: clamped
    CHECK(x == 5 && y == 0);
    x = 10; y = 300;
    flatui_pointer_fix(486, 1080, 1920, 1080, &x, &y);   // portrait: 717 px too far left, clamped to the width
    CHECK(x == 485 && y == 300);
    x = 700; y = 700;
    flatui_pointer_fix(1920, 1080, 1920, 1080, &x, &y);  // fills the output: as it is
    CHECK(x == 700 && y == 700);
    x = 700; y = 700;
    flatui_pointer_fix(2560, 1440, 1920, 1080, &x, &y);  // larger (full detail): as it is
    CHECK(x == 700 && y == 700);
    CHECK(flatui_mode_same_shape(2560, 1440, 1920, 1080) && flatui_mode_same_shape(1920, 1080, 1920, 1080));
    CHECK(!flatui_mode_same_shape(3440, 1440, 1920, 1080) && !flatui_mode_same_shape(1920, 1200, 1920, 1080));
}

// Native (lane flat-perf): a key's rectangle in the keyboard's pixels, the list of rectangles drawn again, the timings
static void testKbRects(void) {
    int map = 0;
    FlatUiRect r;
    int q = flatui_kb_first(map);
    CHECK(flatui_kb_key_rect(map, q, 2560, 662, 4, &r) == 1);
    CHECK(r.x >= 0 && r.y >= 0 && r.x + r.w <= 2560 && r.y + r.h <= 662 && r.w > 8 && r.h > 8);
    // every point of the key is inside it: the key found at its middle in the window is the same key
    FlatUiKbLayout l = { 0, 0, 2560, 662 };
    CHECK(flatui_kb_key_at(&l, map, r.x + r.w / 2, r.y + r.h / 2) == q);
    CHECK(flatui_kb_key_rect(map, -1, 2560, 662, 4, &r) == 0);
    CHECK(flatui_kb_key_rect(map, q, 0, 662, 4, &r) == 0);
    FlatUiRect list[4];
    int n = 0;
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 0, 0, 10, 10 });
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 100, 0, 10, 10 });
    CHECK(n == 2);
    // touching the first: merged with it
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 10, 0, 10, 10 });
    CHECK(n == 2);
    // one meeting both: all three one
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 5, 5, 100, 2 });
    CHECK(n == 1 && list[0].x == 0 && list[0].w == 110 && list[0].h == 10);
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 0, 0, 0, 5 }); // empty: nothing
    CHECK(n == 1);
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 200, 200, 1, 1 });
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 300, 200, 1, 1 });
    n = flatui_rects_add(list, n, 4, (FlatUiRect){ 400, 200, 1, 1 });
    CHECK(n == 4);
    CHECK(flatui_rects_add(list, n, 4, (FlatUiRect){ 500, 200, 1, 1 }) == -1);
    CHECK(flatui_rects_add(list, -1, 4, (FlatUiRect){ 500, 200, 1, 1 }) == -1);
}

static void testTiming(void) {
    FlatUiTiming t;
    memset(&t, 0, sizeof(t));
    char text[1024];
    flatui_timing_text(&t, text, sizeof text);
    CHECK(text[0] == 0);
    double a[FLATUI_T_PARTS] = { 0.1, 9.0, 0.2, 0.3, 0.4, 0.0, 0.3, 0.6, 11.0 };
    double b[FLATUI_T_PARTS] = { 0.1, 0.0, 0.2, 1001.0, 0.4, 0.0, 0.3, 0.6, 1003.0 };
    flatui_timing_add(&t, a, 1000);
    flatui_timing_add(&t, b, 2000);
    flatui_timing_add(&t, a, 3000);
    CHECK(t.n == 3 && t.worstAtMs == 2000 && t.worstLoop == 1003.0);
    flatui_timing_text(&t, text, sizeof text);
    CHECK(strstr(text, "events 0.10/0.10, refresh 6.00/9.00, fence 0.20/0.20, acquire 333.87/1001.00") == text);
    CHECK(strstr(text, "turn 341.67/1003.00; longest turn 1003.0 ms (acquire 1001.0, present 0.6)") != NULL);
    CHECK(t.n == 0);
    char small[16];
    flatui_timing_add(&t, a, 1);
    flatui_timing_text(&t, small, sizeof small);
    CHECK(strlen(small) < sizeof small);
}

// Native (1.4.0, lane fullkb): Full Keyboard's Ctrl, Alt, Win and shortcuts through the window
static void testKeyRoute(void) {
    int vk;
    // Ctrl, Alt and Win (left and right) are keys of their own; Shift rides on the keys
    CHECK(flatui_key_route(224, SK(224), 0x0040, &vk) == FLATUI_KEY_MODIFIER && vk == 0xA2);
    CHECK(flatui_key_route(228, SK(228), 0x0080, &vk) == FLATUI_KEY_MODIFIER && vk == 0xA3);
    CHECK(flatui_key_route(226, SK(226), 0x0100, &vk) == FLATUI_KEY_MODIFIER && vk == 0xA4);
    CHECK(flatui_key_route(230, SK(230), 0x0200, &vk) == FLATUI_KEY_MODIFIER && vk == 0xA5);
    CHECK(flatui_key_route(227, SK(227), 0x0400, &vk) == FLATUI_KEY_MODIFIER && vk == 0x5B);
    CHECK(flatui_key_route(231, SK(231), 0x0800, &vk) == FLATUI_KEY_MODIFIER && vk == 0x5C);
    CHECK(flatui_key_route(225, SK(225), 0x0001, &vk) == FLATUI_KEY_SHIFT && vk == 0xA0);
    CHECK(flatui_key_route(229, SK(229), 0x0002, &vk) == FLATUI_KEY_SHIFT && vk == 0xA1);
    // A printing key alone, or with Shift (gamescope's capitals): its text carries it
    CHECK(flatui_key_route(6, 'c', 0, &vk) == FLATUI_KEY_TEXT && vk == 0);
    CHECK(flatui_key_route(6, 'c', 0x0001, &vk) == FLATUI_KEY_TEXT && vk == 0);
    CHECK(flatui_key_route(44, ' ', 0x1000, &vk) == FLATUI_KEY_TEXT);   // Num Lock on changes nothing
    // ... with Ctrl, Alt or Win held: a shortcut key, by its US place
    CHECK(flatui_key_route(6, 'c', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 'C');      // Ctrl+C
    CHECK(flatui_key_route(25, 'v', 0x0080, &vk) == FLATUI_KEY_SHORTCUT && vk == 'V');     // Right Ctrl+V
    CHECK(flatui_key_route(9, 'f', 0x0100, &vk) == FLATUI_KEY_SHORTCUT && vk == 'F');      // Alt+F
    CHECK(flatui_key_route(7, 'd', 0x0400, &vk) == FLATUI_KEY_SHORTCUT && vk == 'D');      // Win+D
    CHECK(flatui_key_route(29, 'z', 0x0041, &vk) == FLATUI_KEY_SHORTCUT && vk == 'Z');     // Ctrl+Shift+Z
    CHECK(flatui_key_route(30, '1', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == '1');
    CHECK(flatui_key_route(39, '0', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == '0');
    CHECK(flatui_key_route(44, ' ', 0x0100, &vk) == FLATUI_KEY_SHORTCUT && vk == 0x20);    // Alt+Space
    CHECK(flatui_key_route(46, '=', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 0xBB);    // Ctrl+=
    CHECK(flatui_key_route(45, '-', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 0xBD);
    CHECK(flatui_key_route(56, '/', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 0xBF);
    CHECK(flatui_key_route(53, '`', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 0xC0);
    CHECK(flatui_key_route(87, SK(87), 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 0x6B); // Ctrl+keypad +
    // The scancode wins over a keycode a temporary keymap of gamescope's input method gave the key
    CHECK(flatui_key_route(6, 0xE9, 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 'C');
    // No scancode: an ASCII keycode still names its US key
    CHECK(flatui_key_route(0, 'c', 0x0040, &vk) == FLATUI_KEY_SHORTCUT && vk == 'C');
    CHECK(flatui_key_route(0, 'c', 0, &vk) == FLATUI_KEY_TEXT);
    CHECK(flatui_key_route(0, 0xE9, 0, &vk) == FLATUI_KEY_TEXT);   // é made up by gamescope
    CHECK(flatui_key_route(0, 0, 0x0040, &vk) == FLATUI_KEY_NONE);
    // The keys that type nothing, by keycode as before, also with modifiers (Alt+Tab, Ctrl+Alt+Del, Shift+arrows)
    CHECK(flatui_key_route(43, '\t', 0x0100, &vk) == FLATUI_KEY_SEND && vk == 0x09);
    CHECK(flatui_key_route(76, 127, 0x0140, &vk) == FLATUI_KEY_SEND && vk == 0x2E);
    CHECK(flatui_key_route(80, SK(80), 0x0001, &vk) == FLATUI_KEY_SEND && vk == 0x25);
    CHECK(flatui_key_route(41, 27, 0x0041, &vk) == FLATUI_KEY_SEND && vk == 0x1B);        // Ctrl+Shift+Esc
    CHECK(flatui_key_route(62, SK(62), 0x0100, &vk) == FLATUI_KEY_SEND && vk == 0x74);    // Alt+F5
    CHECK(flatui_key_route(115, SK(115), 0, &vk) == FLATUI_KEY_SEND && vk == 0x87);       // F24
    // ... and the ones that were missing: Insert, Menu, Print Screen, Pause
    CHECK(flatui_key_route(73, SK(73), 0, &vk) == FLATUI_KEY_SEND && vk == 0x2D);
    CHECK(flatui_key_route(101, SK(101), 0, &vk) == FLATUI_KEY_SEND && vk == 0x5D);
    CHECK(flatui_key_route(70, SK(70), 0, &vk) == FLATUI_KEY_SEND && vk == 0x2C);
    CHECK(flatui_key_route(72, SK(72), 0, &vk) == FLATUI_KEY_SEND && vk == 0x13);
    // ... an arrow whose keycode a temporary keymap changed: by its scancode
    CHECK(flatui_key_route(82, 0x1234, 0, &vk) == FLATUI_KEY_SEND && vk == 0x26);
    // The locks: nothing (the PC's own stay as they are)
    CHECK(flatui_key_route(57, SK(57), 0, &vk) == FLATUI_KEY_NONE && vk == 0);
    CHECK(flatui_key_route(83, SK(83), 0, &vk) == FLATUI_KEY_NONE);
    CHECK(flatui_key_route(71, SK(71), 0, &vk) == FLATUI_KEY_NONE);
    // Every scancode's key
    CHECK(flatui_scancode_vk(4) == 'A' && flatui_scancode_vk(29) == 'Z' && flatui_scancode_vk(38) == '9');
    CHECK(flatui_scancode_vk(58) == 0x70 && flatui_scancode_vk(69) == 0x7B && flatui_scancode_vk(104) == 0x7C);
    CHECK(flatui_scancode_vk(89) == 0x61 && flatui_scancode_vk(97) == 0x69 && flatui_scancode_vk(98) == 0x60);
    CHECK(flatui_scancode_vk(100) == 0xE2 && flatui_scancode_vk(0) == 0 && flatui_scancode_vk(250) == 0);
    char name[16];
    CHECK(!strcmp(flatui_vk_name(0xA2, name, sizeof name), "Left Ctrl"));
    CHECK(!strcmp(flatui_vk_name(0x5C, name, sizeof name), "Right Win"));
    CHECK(!strcmp(flatui_vk_name('C', name, sizeof name), "C"));
    CHECK(!strcmp(flatui_vk_name(0x7B, name, sizeof name), "F12"));
    CHECK(!strcmp(flatui_vk_name(0x87, name, sizeof name), "F24"));
    CHECK(!strcmp(flatui_vk_name(0x63, name, sizeof name), "Num 3"));
    CHECK(!strcmp(flatui_vk_name(0xBD, name, sizeof name), "0xBD"));
}

static int outIs(const FlatUiKeyOut* o, int vk, int down, int mods) {
    return o->vk == vk && o->down == down && o->mods == mods;
}

static void testKeyPlan(void) {
    FlatUiKeys k;
    FlatUiKeyOut o[FLATUI_KEY_OUT];
    flatui_keys_init(&k);
    // Full Keyboard's Ctrl+C: Ctrl down, C, Ctrl up, exactly as they came
    CHECK(flatui_key_plan(&k, 0xA2, 1, 2, o) == 1 && outIs(&o[0], 0xA2, 1, 2));
    CHECK(flatui_key_plan(&k, 'C', 1, 2, o) == 1 && outIs(&o[0], 'C', 1, 2));
    CHECK(flatui_key_plan(&k, 'C', 0, 2, o) == 1 && outIs(&o[0], 'C', 0, 2));
    CHECK(flatui_key_plan(&k, 0xA2, 0, 0, o) == 1 && outIs(&o[0], 0xA2, 0, 0));
    // A held Ctrl alone (a game's crouch) and a lone Win tap go as they are
    CHECK(flatui_key_plan(&k, 0xA3, 1, 2, o) == 1 && outIs(&o[0], 0xA3, 1, 2));
    CHECK(flatui_key_plan(&k, 0xA3, 0, 0, o) == 1 && outIs(&o[0], 0xA3, 0, 0));
    CHECK(flatui_key_plan(&k, 0x5B, 1, 8, o) == 1 && flatui_key_plan(&k, 0x5B, 0, 0, o) == 1);
    // Alt+Tab with Alt held across two Tabs
    CHECK(flatui_key_plan(&k, 0xA4, 1, 4, o) == 1);
    CHECK(flatui_key_plan(&k, 0x09, 1, 4, o) == 1 && outIs(&o[0], 0x09, 1, 4));
    CHECK(flatui_key_plan(&k, 0x09, 0, 4, o) == 1);
    CHECK(flatui_key_plan(&k, 0x09, 1, 4, o) == 1 && flatui_key_plan(&k, 0x09, 0, 4, o) == 1);
    CHECK(flatui_key_plan(&k, 0xA4, 0, 0, o) == 1 && outIs(&o[0], 0xA4, 0, 0));
    // Ctrl+Alt+Del
    flatui_key_plan(&k, 0xA2, 1, 2, o);
    flatui_key_plan(&k, 0xA4, 1, 6, o);
    CHECK(flatui_key_plan(&k, 0x2E, 1, 6, o) == 1 && outIs(&o[0], 0x2E, 1, 6));
    CHECK(flatui_key_plan(&k, 0x2E, 0, 6, o) == 1);
    flatui_key_plan(&k, 0xA4, 0, 2, o);
    flatui_key_plan(&k, 0xA2, 0, 0, o);
    // Shift is never a key of its own: Shift+Right (a selection) presses Left Shift around the arrow
    CHECK(flatui_key_plan(&k, 0xA0, 1, 1, o) == 0);
    CHECK(flatui_key_plan(&k, 0x27, 1, 1, o) == 2 && outIs(&o[0], 0xA0, 1, 1) && outIs(&o[1], 0x27, 1, 1));
    CHECK(flatui_key_plan(&k, 0x27, 0, 1, o) == 2 && outIs(&o[0], 0x27, 0, 1) && outIs(&o[1], 0xA0, 0, 0));
    CHECK(flatui_key_plan(&k, 0xA0, 0, 0, o) == 0);
    // Ctrl+Shift+Esc: Ctrl held as a key, Shift pressed around Esc
    flatui_key_plan(&k, 0xA2, 1, 2, o);
    CHECK(flatui_key_plan(&k, 0x1B, 1, 3, o) == 2 && outIs(&o[0], 0xA0, 1, 3) && outIs(&o[1], 0x1B, 1, 3));
    CHECK(flatui_key_plan(&k, 0x1B, 0, 3, o) == 2 && outIs(&o[0], 0x1B, 0, 3) && outIs(&o[1], 0xA0, 0, 2));
    flatui_key_plan(&k, 0xA2, 0, 0, o);
    // A Ctrl the PC doesn't hold (its press was not sent, or a lost focus let it go): pressed around the key
    CHECK(flatui_key_plan(&k, 'S', 1, 2, o) == 2 && outIs(&o[0], 0xA2, 1, 2) && outIs(&o[1], 'S', 1, 2));
    // ... and let go after its release, also from a release of everything (mods 0)
    CHECK(flatui_key_plan(&k, 'S', 0, 0, o) == 2 && outIs(&o[0], 'S', 0, 2) && outIs(&o[1], 0xA2, 0, 0));
    // Every modifier missing: Ctrl, Shift, Alt, Win down in that order, up in the reverse
    CHECK(flatui_key_plan(&k, 0x70, 1, 15, o) == 5 && outIs(&o[0], 0xA2, 1, 2) && outIs(&o[1], 0xA0, 1, 3)
          && outIs(&o[2], 0xA4, 1, 7) && outIs(&o[3], 0x5B, 1, 15) && outIs(&o[4], 0x70, 1, 15));
    CHECK(flatui_key_plan(&k, 0x70, 0, 15, o) == 5 && outIs(&o[0], 0x70, 0, 15) && outIs(&o[1], 0x5B, 0, 7)
          && outIs(&o[2], 0xA4, 0, 3) && outIs(&o[3], 0xA0, 0, 2) && outIs(&o[4], 0xA2, 0, 0));
    // Nothing is left pressed for a key afterwards
    CHECK(flatui_key_plan(&k, 0x70, 0, 0, o) == 1 && outIs(&o[0], 0x70, 0, 0));
    // Plain keys: as they are
    CHECK(flatui_key_plan(&k, 0x0D, 1, 0, o) == 1 && outIs(&o[0], 0x0D, 1, 0));
    CHECK(flatui_key_plan(&k, 0x0D, 0, 0, o) == 1 && outIs(&o[0], 0x0D, 0, 0));
}

int main(void) {
    testKbRects();
    testTiming();
    testKeys();
    testText();
    testPhysicalKeyboardGuard();
    testCursor();
    testButtonsUp();
    testClear();
    testDrawDue();
    testPace();
    testMenuChord();
    testMenuNavigation();
    testMenuRowsPerHost();
    testMenuSubPages();
    testPicturePage();
    testPictureValues();
    testPictureLayout();
    testKeyboardPad();
    testKeyboardLayout();
    testKeyboardLatching();
    testSpans();
    testMenuLayout();
    testModeControl();
    testCharKey();
    testModeFit();
    testPointerFix();
    testKeyRoute();
    testKeyPlan();
    return checksDone("ui_flat_ui");
}
