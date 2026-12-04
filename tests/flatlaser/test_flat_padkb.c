// Native (1.4.0, lane flat-click): the Frame's pad's keyboard button in SteamVR's laser mode (xr/flat_padkb.h): Y
// toggles the keyboard only with SteamVR's laser over the window and no other face button lately; its release is kept
// from the PC with it; everything else is the PC's. GPLv3.
#include <string.h>

#include "check.h"
#include "flat_padkb.h"

static FlatPadKb S;
static int why;

static int press(int button, int down, int64_t t, int64_t hoverAgo) {
    return flatpadkb_button(&S, button, down, FLATPADKB_Y, t, hoverAgo, &why);
}

int main(void) {
    memset(&S, 0, sizeof(S));
    // laser mode, the laser on the window: Y toggles, its release kept from the PC
    CHECK(press(FLATPADKB_Y, 1, 1000, 30) == FLATPADKB_TOGGLE && why == FLATPADKB_WHY_KEYBOARD);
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
    CHECK(press(FLATPADKB_A, 1, 3000, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_OTHER);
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
    // no keyboard button (MLXR_FLAT_KB_BUTTON=off): everything the PC's
    memset(&S, 0, sizeof(S));
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 1, -1, 100, 0, &why) == FLATPADKB_PC);
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 0, -1, 200, 0, &why) == FLATPADKB_PC);
    // another button as the keyboard's (MLXR_FLAT_KB_BUTTON=x): Y then counts as a face button for gamepad mode
    memset(&S, 0, sizeof(S));
    CHECK(flatpadkb_button(&S, FLATPADKB_X, 1, FLATPADKB_X, 300, 0, &why) == FLATPADKB_TOGGLE);
    CHECK(flatpadkb_button(&S, FLATPADKB_X, 0, FLATPADKB_X, 400, 0, &why) == FLATPADKB_KEEP);
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 1, FLATPADKB_X, 500, 0, &why) == FLATPADKB_PC);
    CHECK(flatpadkb_button(&S, FLATPADKB_X, 1, FLATPADKB_X, 600, 0, &why) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(flatpadkb_why(FLATPADKB_WHY_GAMEPAD)[0] != '?');
    return checksDone("flatpadkb");
}
