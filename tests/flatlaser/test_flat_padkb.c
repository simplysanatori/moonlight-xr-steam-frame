// Native (1.4.0, lane flat-click): the Frame's pad's keyboard button in SteamVR's laser mode (xr/flat_padkb.h): Y
// toggles the keyboard only with SteamVR's laser over the window and no other face button lately; its release is kept
// from the PC with it; everything else is the PC's. Native (lane flatbtn): the table (X the stats' by default, the
// env's choices, a clash), and the right controller's A as the left button (flatpadkb_aclick). GPLv3.
#include <string.h>

#include "check.h"
#include "flat_padkb.h"

static FlatPadKb S;
static int why, act;
static int MAP[FLATPADKB_FACES];

static int press(int button, int down, int64_t t, int64_t hoverAgo) {
    return flatpadkb_button(&S, button, down, MAP, t, hoverAgo, &why, &act);
}

static void testKeyboard(void) {
    memset(&S, 0, sizeof(S));
    flatpadkb_table(MAP, FLATPADKB_Y, -1); // the keyboard's Y alone, as before
    // laser mode, the laser on the window: Y toggles, its release kept from the PC
    CHECK(press(FLATPADKB_Y, 1, 1000, 30) == FLATPADKB_TOGGLE && why == FLATPADKB_WHY_KEYBOARD && act == FLATPADKB_ACT_KEYBOARD);
    CHECK(press(FLATPADKB_Y, 1, 1010, 30) == FLATPADKB_PC);   // a repeat down while held: nothing new
    CHECK(press(FLATPADKB_Y, 0, 1100, 30) == FLATPADKB_KEEP);
    CHECK(press(FLATPADKB_Y, 0, 1110, 30) == FLATPADKB_PC);   // a stray up: the PC's
    // and again (hide)
    CHECK(press(FLATPADKB_Y, 1, 1500, FLATPADKB_HOVER_MS) == FLATPADKB_TOGGLE);
    CHECK(press(FLATPADKB_Y, 0, 1600, 5000) == FLATPADKB_KEEP); // its release kept even with the laser gone since
    // the laser off the window, or unknown: the PC's, both ways
    CHECK(press(FLATPADKB_Y, 1, 2000, FLATPADKB_HOVER_MS + 1) == FLATPADKB_PC && why == FLATPADKB_WHY_OFF_WINDOW);
    CHECK(press(FLATPADKB_Y, 0, 2100, 0) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 2200, -1) == FLATPADKB_PC && why == FLATPADKB_WHY_NO_LASER);
    CHECK(press(FLATPADKB_Y, 0, 2300, -1) == FLATPADKB_PC);
    // gamepad mode: A, B or X lately from the pad: Y is the PC's for 5 s after the last of them
    CHECK(flatpadkb_gamepad_ago(&S, 2900) == -1);
    CHECK(press(FLATPADKB_A, 1, 3000, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_OTHER);
    CHECK(flatpadkb_gamepad_ago(&S, 3050) == 50);
    CHECK(press(FLATPADKB_A, 0, 3100, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 3200, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(press(FLATPADKB_Y, 0, 3300, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_X, 1, 4000, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 4000 + FLATPADKB_GAMEPAD_MS, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(press(FLATPADKB_Y, 0, 4000 + FLATPADKB_GAMEPAD_MS + 50, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 4000 + FLATPADKB_GAMEPAD_MS + 1, 10) == FLATPADKB_TOGGLE);
    CHECK(press(FLATPADKB_Y, 0, 9100, 10) == FLATPADKB_KEEP);
    // other buttons (the stick's click, the shoulders, the d-pad) are the PC's and say nothing of gamepad mode
    CHECK(press(8, 1, 9200, 10) == FLATPADKB_PC);
    CHECK(press(9, 1, 9200, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 9300, 10) == FLATPADKB_TOGGLE);
    CHECK(press(FLATPADKB_Y, 0, 9400, 10) == FLATPADKB_KEEP);
    // no table (both off): everything the PC's
    memset(&S, 0, sizeof(S));
    flatpadkb_table(MAP, -1, -1);
    CHECK(press(FLATPADKB_Y, 1, 100, 0) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 0, 200, 0) == FLATPADKB_PC);
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 1, NULL, 250, 0, &why, &act) == FLATPADKB_PC && act == FLATPADKB_ACT_NONE);
    // another button as the keyboard's (MLXR_FLAT_KB_BUTTON=x, stats off): Y then counts as a face button for gamepad mode
    memset(&S, 0, sizeof(S));
    flatpadkb_table(MAP, FLATPADKB_X, -1);
    CHECK(press(FLATPADKB_X, 1, 300, 0) == FLATPADKB_TOGGLE);
    CHECK(press(FLATPADKB_X, 0, 400, 0) == FLATPADKB_KEEP);
    CHECK(press(FLATPADKB_Y, 1, 500, 0) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_X, 1, 600, 0) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(flatpadkb_why(FLATPADKB_WHY_GAMEPAD)[0] != '?');
}

static void testTable(void) {
    // the defaults: Y the keyboard's, X the stats'
    flatpadkb_defaults(MAP);
    CHECK(MAP[FLATPADKB_Y] == FLATPADKB_ACT_KEYBOARD && MAP[FLATPADKB_X] == FLATPADKB_ACT_STATS);
    CHECK(MAP[FLATPADKB_A] == FLATPADKB_ACT_NONE && MAP[FLATPADKB_B] == FLATPADKB_ACT_NONE);
    CHECK(flatpadkb_button_of(MAP, FLATPADKB_ACT_STATS) == FLATPADKB_X);
    CHECK(flatpadkb_button_of(MAP, FLATPADKB_ACT_KEYBOARD) == FLATPADKB_Y);
    // the env's words
    CHECK(flatpadkb_parse(NULL, FLATPADKB_X) == FLATPADKB_X && flatpadkb_parse("", FLATPADKB_X) == FLATPADKB_X);
    CHECK(flatpadkb_parse("a", 9) == FLATPADKB_A && flatpadkb_parse("B", 9) == FLATPADKB_B);
    CHECK(flatpadkb_parse("x", 9) == FLATPADKB_X && flatpadkb_parse("Y", 9) == FLATPADKB_Y);
    CHECK(flatpadkb_parse("off", 9) == -1 && flatpadkb_parse("OFF", 9) == -1 && flatpadkb_parse("0", 9) == -1);
    CHECK(flatpadkb_parse("z", FLATPADKB_X) == FLATPADKB_X && flatpadkb_parse("xy", FLATPADKB_X) == FLATPADKB_X);
    // a clash: the keyboard keeps the button, no stats button
    CHECK(flatpadkb_table(MAP, FLATPADKB_Y, FLATPADKB_Y) == 1);
    CHECK(MAP[FLATPADKB_Y] == FLATPADKB_ACT_KEYBOARD && flatpadkb_button_of(MAP, FLATPADKB_ACT_STATS) == -1);
    // stats on A, the keyboard off
    CHECK(flatpadkb_table(MAP, -1, FLATPADKB_A) == 0 && MAP[FLATPADKB_A] == FLATPADKB_ACT_STATS);
    CHECK(flatpadkb_button_of(MAP, FLATPADKB_ACT_KEYBOARD) == -1);
    CHECK(!strcmp(flatpadkb_button_name(FLATPADKB_X), "X") && !strcmp(flatpadkb_button_name(-1), "none"));
    CHECK(!strcmp(flatpadkb_action_name(FLATPADKB_ACT_STATS), "the stats"));
}

static void testStats(void) {
    // the defaults: X toggles the stats under the same rule, Y the keyboard; each keeps its own release
    memset(&S, 0, sizeof(S));
    flatpadkb_defaults(MAP);
    CHECK(press(FLATPADKB_X, 1, 1000, 20) == FLATPADKB_TOGGLE && act == FLATPADKB_ACT_STATS);
    CHECK(press(FLATPADKB_Y, 1, 1050, 20) == FLATPADKB_TOGGLE && act == FLATPADKB_ACT_KEYBOARD); // X isn't a gamepad sign
    CHECK(press(FLATPADKB_X, 0, 1100, 20) == FLATPADKB_KEEP && act == FLATPADKB_ACT_STATS);
    CHECK(press(FLATPADKB_Y, 0, 1150, 20) == FLATPADKB_KEEP);
    // the laser off the window: X is the PC's both ways
    CHECK(press(FLATPADKB_X, 1, 2000, FLATPADKB_HOVER_MS + 1) == FLATPADKB_PC && why == FLATPADKB_WHY_OFF_WINDOW);
    CHECK(press(FLATPADKB_X, 0, 2100, 20) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_X, 1, 2200, -1) == FLATPADKB_PC && why == FLATPADKB_WHY_NO_LASER);
    CHECK(press(FLATPADKB_X, 0, 2300, -1) == FLATPADKB_PC);
    // gamepad mode (A or B from the pad lately): X is the PC's
    CHECK(press(FLATPADKB_B, 1, 3000, 20) == FLATPADKB_PC && why == FLATPADKB_WHY_OTHER);
    CHECK(press(FLATPADKB_X, 1, 3100, 20) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(press(FLATPADKB_X, 0, 3200, 20) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_X, 1, 3000 + FLATPADKB_GAMEPAD_MS + 1, 20) == FLATPADKB_TOGGLE);
    CHECK(press(FLATPADKB_X, 0, 9000, 20) == FLATPADKB_KEEP);
}

static void testAClick(void) {
    FlatPadA a;
    memset(&a, 0, sizeof(a));
    // the laser over the window, no trigger, no gamepad mode: down, then up
    CHECK(flatpadkb_aclick(&a, 1, 0, 1000, 30, -1, &why) == FLATPADA_DOWN && why == FLATPADKB_WHY_KEYBOARD);
    CHECK(flatpadkb_aclick(&a, 1, 0, 1010, 30, -1, &why) == FLATPADA_NONE);   // still held: nothing new
    CHECK(flatpadkb_aclick(&a, 0, 0, 1100, 9999, -1, &why) == FLATPADA_UP);   // its release, wherever the laser is
    CHECK(flatpadkb_aclick(&a, 0, 0, 1110, 30, -1, &why) == FLATPADA_NONE);
    // a bounce: down again within the debounce: no click, and its release says nothing
    CHECK(flatpadkb_aclick(&a, 1, 0, 1100 + FLATPADKB_A_DEBOUNCE_MS - 1, 30, -1, &why) == FLATPADA_NONE && why == FLATPADKB_WHY_BOUNCE);
    CHECK(flatpadkb_aclick(&a, 0, 0, 1150, 30, -1, &why) == FLATPADA_NONE);
    CHECK(flatpadkb_aclick(&a, 1, 0, 1150 + FLATPADKB_A_DEBOUNCE_MS, 30, -1, &why) == FLATPADA_DOWN);
    CHECK(flatpadkb_aclick(&a, 0, 0, 1300, 30, -1, &why) == FLATPADA_UP);
    // the laser off the window, or unknown: no click
    CHECK(flatpadkb_aclick(&a, 1, 0, 2000, FLATPADKB_HOVER_MS + 1, -1, &why) == FLATPADA_NONE && why == FLATPADKB_WHY_OFF_WINDOW);
    CHECK(flatpadkb_aclick(&a, 0, 0, 2100, 30, -1, &why) == FLATPADA_NONE);
    CHECK(flatpadkb_aclick(&a, 1, 0, 2200, -1, -1, &why) == FLATPADA_NONE && why == FLATPADKB_WHY_NO_LASER);
    CHECK(flatpadkb_aclick(&a, 0, 0, 2300, -1, -1, &why) == FLATPADA_NONE);
    // the trigger already clicks: no second click from A
    CHECK(flatpadkb_aclick(&a, 1, 1, 3000, 30, -1, &why) == FLATPADA_NONE && why == FLATPADKB_WHY_TRIGGER);
    CHECK(flatpadkb_aclick(&a, 0, 0, 3100, 30, -1, &why) == FLATPADA_NONE);
    // gamepad mode lately: A is the pad's
    CHECK(flatpadkb_aclick(&a, 1, 0, 4000, 30, 100, &why) == FLATPADA_NONE && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(flatpadkb_aclick(&a, 0, 0, 4100, 30, 200, &why) == FLATPADA_NONE);
    CHECK(flatpadkb_aclick(&a, 1, 0, 5000, 30, FLATPADKB_GAMEPAD_MS + 1, &why) == FLATPADA_DOWN);
    // the trigger pressed while A holds: A's release still goes
    CHECK(flatpadkb_aclick(&a, 1, 1, 5050, 30, -1, &why) == FLATPADA_NONE);
    CHECK(flatpadkb_aclick(&a, 0, 1, 5100, 30, -1, &why) == FLATPADA_UP);
}

int main(void) {
    testKeyboard();
    testTable();
    testStats();
    testAClick();
    return checksDone("flatpadkb");
}
