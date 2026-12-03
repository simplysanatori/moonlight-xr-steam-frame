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

int main(void) {
    testKeys();
    testText();
    testPhysicalKeyboardGuard();
    testCursor();
    testPace();
    return checksDone("ui_flat_ui");
}
