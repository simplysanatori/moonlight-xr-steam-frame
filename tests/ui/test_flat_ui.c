// Native (1.4.0): the flat window's rules with no window or GPU (ui/flat_ui.h): which keys go to the PC as keys and
// which as text, the text's cleaning, the guard against a physical keyboard's keys sent twice. GPLv3.
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "flat_ui.h"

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
    CHECK(flatui_menu_pad(&m, B(A), 0, 0, 0, &row) == FLATUI_ACT_NONE && m.page == FLATUI_CLOSED);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    // The chord built up a button at a time: only all four, exactly, open it, with Disconnect chosen
    CHECK(flatui_menu_pad(&m, B(START), 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(START) | B(BACK) | B(LB), 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD | B(A), 0, 0, 0, &row) == FLATUI_ACT_NONE); // an extra button: not the chord
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, &row) == FLATUI_ACT_OPENED);
    CHECK(m.page == FLATUI_QUICK && m.sel == FLATUI_ROW_DISCONNECT);
    // Still held, or partly let go: nothing more
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(START) | B(LB), 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, &row) == FLATUI_ACT_NONE); // not let go of all four yet
    // All let go, then the chord again: disconnect at once
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, &row) == FLATUI_ACT_DISCONNECT_NOW);
    // An A held across the chord is not a choice
    flatui_menu_init(&m, 10);
    flatui_menu_pad(&m, FLATUI_CHORD, 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, B(A), 0, 0, 0, &row) == FLATUI_ACT_NONE); // A goes down in the menu...
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_CHOOSE && row == FLATUI_ROW_DISCONNECT); // ...acts coming up
}

static void testMenuNavigation(void) {
    FlatUiMenu m;
    flatui_menu_init(&m, 10);
    int row = -1;
    flatui_menu_set_page(&m, FLATUI_QUICK, FLATUI_ROW_VR, B(A)); // opened by the mouse with A held: not a press
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    // The D-pad moves and wraps
    CHECK(flatui_menu_pad(&m, B(UP), 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_CANCEL);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, B(DOWN), 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_VR);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_NONE);
    // The left stick: a step as it leaves the middle, again after 400 ms, then every 150 ms
    CHECK(flatui_menu_pad(&m, 0, 0, 30000, 1000, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_PCKEYS);
    CHECK(flatui_menu_pad(&m, 0, 0, 30000, 1300, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 30000, 1400, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_DISCONNECT);
    CHECK(flatui_menu_pad(&m, 0, 0, 30000, 1500, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 30000, 1550, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_QUIT);
    CHECK(flatui_menu_pad(&m, 0, 0, 12000, 1600, &row) == FLATUI_ACT_NONE);  // between: still held
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 1700, &row) == FLATUI_ACT_NONE);      // back in the middle
    CHECK(flatui_menu_pad(&m, 0, 0, -30000, 1710, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_DISCONNECT);
    flatui_menu_pad(&m, 0, 0, 0, 1800, &row);
    // B on the Quick Menu closes it, as it comes up
    CHECK(flatui_menu_pad(&m, B(B), 0, 0, 0, &row) == FLATUI_ACT_NONE);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_CLOSE);
    // PC Keys: its own rows, from the first; B goes back to the Quick Menu on PC Keys
    flatui_menu_set_page(&m, FLATUI_PCKEYS, 5, 0);
    CHECK(flatui_menu_rows(&m) == 10 && m.sel == 0);
    CHECK(flatui_menu_pad(&m, B(UP), 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.sel == 9);
    flatui_menu_pad(&m, B(B), 0, 0, 0, &row);
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_REDRAW && m.page == FLATUI_QUICK && m.sel == FLATUI_ROW_PCKEYS);
    // The keys
    CHECK(flatui_menu_key(&m, 0x28, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_DISCONNECT);
    CHECK(flatui_menu_key(&m, 0x26, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_PCKEYS);
    CHECK(flatui_menu_key(&m, 0x0D, &row) == FLATUI_ACT_CHOOSE && row == FLATUI_ROW_PCKEYS);
    CHECK(flatui_menu_key(&m, 0x1B, &row) == FLATUI_ACT_CLOSE);
    CHECK(flatui_menu_key(&m, 0x70, &row) == FLATUI_ACT_NONE); // F1 does nothing here
    // Taps that came and went between two frames (a slow frame): still a move, and still a choice
    flatui_menu_set_page(&m, FLATUI_QUICK, FLATUI_ROW_VR, 0);
    CHECK(flatui_menu_pad(&m, 0, B(DOWN), 0, 0, &row) == FLATUI_ACT_REDRAW && m.sel == FLATUI_ROW_PCKEYS);
    CHECK(flatui_menu_pad(&m, 0, B(A), 0, 0, &row) == FLATUI_ACT_CHOOSE && row == FLATUI_ROW_PCKEYS);
    CHECK(flatui_menu_pad(&m, B(A), B(A), 0, 0, &row) == FLATUI_ACT_NONE); // held: waits for its release
    CHECK(flatui_menu_pad(&m, 0, 0, 0, 0, &row) == FLATUI_ACT_CHOOSE);
    flatui_menu_set_page(&m, FLATUI_CLOSED, 0, 0);
    CHECK(flatui_menu_key(&m, 0x0D, &row) == FLATUI_ACT_NONE);
}

static void testMenuLayout(void) {
    FlatUiMenuLayout l;
    // 720 tall: scale 1
    flatui_menu_layout(1280, 720, FLATUI_ROWS, &l);
    CHECK(l.scale > 0.99f && l.scale < 1.01f && l.w == 560 && l.h == 88 + 64 * FLATUI_ROWS + 16);
    CHECK(l.x == (1280 - 560) / 2 && l.y == (720 - l.h) / 2);
    // 3440x1440: twice the size, still the window's own pixels
    flatui_menu_layout(3440, 1440, FLATUI_ROWS, &l);
    CHECK(l.scale > 1.99f && l.scale < 2.01f && l.w == 1120 && l.h <= 1440);
    // PC Keys' ten rows fit a 1440 tall window, and a 1080 one
    flatui_menu_layout(3440, 1440, 10, &l);
    CHECK(l.h <= (int)(0.93f * 1440) && l.y >= 0);
    flatui_menu_layout(1920, 1080, 10, &l);
    CHECK(l.h <= (int)(0.93f * 1080) && l.y >= 0 && l.x >= 0);
    // A 4K window: no bigger than 2.5
    flatui_menu_layout(3840, 2160, FLATUI_ROWS, &l);
    CHECK(l.scale <= 2.5f && l.w == 1400);
    // A narrow window: it fits the width
    flatui_menu_layout(400, 1080, FLATUI_ROWS, &l);
    CHECK(l.w <= 360 && l.x >= 0);
    // Rows by point: the title is none, each row its own, outside none
    flatui_menu_layout(1280, 720, FLATUI_ROWS, &l);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + 10) == -1);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + l.titleH) == 0);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + l.titleH + l.rowH * 2 + 1) == 2);
    CHECK(flatui_menu_row_at(&l, l.x + 10, l.y + l.titleH + l.rowH * FLATUI_ROWS + 1) == -1); // the bottom pad
    CHECK(flatui_menu_row_at(&l, l.x - 1, l.y + l.titleH) == -1);
    CHECK(flatui_menu_inside(&l, l.x, l.y) && !flatui_menu_inside(&l, l.x + l.w, l.y));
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

int main(void) {
    testKeys();
    testText();
    testPhysicalKeyboardGuard();
    testCursor();
    testPace();
    testMenuChord();
    testMenuNavigation();
    testMenuLayout();
    testModeControl();
    testCharKey();
    testModeFit();
    testPointerFix();
    return checksDone("ui_flat_ui");
}
