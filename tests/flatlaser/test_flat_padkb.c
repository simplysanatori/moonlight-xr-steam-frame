// Native (1.4.0, lane flat-click; lane flatfix2): the Frame's pad's keyboard button in SteamVR's laser mode
// (xr/flat_padkb.h): Y toggles the keyboard only with SteamVR's laser over the window, gamescope's pointer moving
// lately and since the last grip press, and nothing but Y or Start from the pad lately; its release is kept from the
// PC with it; everything else is the PC's. The cases follow the Dev 17 headset log (gamepad mode: Y right after the
// grip, Y alone while staying in gamepad mode). GPLv3.
#include <string.h>

#include "check.h"
#include "flat_padkb.h"

static FlatPadKb S;
static int why;

// hoverAgo, pointerAgo, gripAgo: -1 unknown or never
static int pressL(int button, int down, int64_t t, int64_t hoverAgo, int64_t pointerAgo, int64_t gripAgo) {
    FlatPadKbLaser l = { hoverAgo, pointerAgo, gripAgo };
    return flatpadkb_button(&S, button, down, FLATPADKB_Y, t, &l, &why);
}
// laser mode as in the log: the laser on the window, gamescope's pointer moving, no grip since
static int press(int button, int down, int64_t t, int64_t hoverAgo) {
    return pressL(button, down, t, hoverAgo, 20, -1);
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

    // gamepad mode, staying in it (the log's 12:47:40-12:47:51: Y alone, SteamVR still saying its laser is over the
    // window): gamescope's pointer hasn't moved since the switch: the PC's
    CHECK(pressL(FLATPADKB_Y, 1, 2400, 10, FLATPADKB_POINTER_MS + 1, 3500) == FLATPADKB_PC
          && why == FLATPADKB_WHY_POINTER_STILL);
    CHECK(pressL(FLATPADKB_Y, 0, 2500, 10, FLATPADKB_POINTER_MS + 1, 3600) == FLATPADKB_PC);
    CHECK(pressL(FLATPADKB_Y, 1, 2600, 10, -1, -1) == FLATPADKB_PC && why == FLATPADKB_WHY_POINTER_STILL);
    CHECK(pressL(FLATPADKB_Y, 0, 2700, 10, -1, -1) == FLATPADKB_PC);
    // right after the switch (the grip pressed 300 ms ago, the pointer last moved 500 ms ago): the PC's
    CHECK(pressL(FLATPADKB_Y, 1, 2800, 10, 500, 300) == FLATPADKB_PC && why == FLATPADKB_WHY_GRIP);
    CHECK(pressL(FLATPADKB_Y, 0, 2900, 10, 500, 400) == FLATPADKB_PC);
    // a pointer event the switch itself made (within FLATPADKB_GRIP_SETTLE_MS of the grip): still gamepad mode
    CHECK(pressL(FLATPADKB_Y, 1, 2950, 10, 250, 250 + FLATPADKB_GRIP_SETTLE_MS) == FLATPADKB_PC
          && why == FLATPADKB_WHY_GRIP);
    CHECK(pressL(FLATPADKB_Y, 0, 2960, 10, 250, 260 + FLATPADKB_GRIP_SETTLE_MS) == FLATPADKB_PC);
    // back to laser mode: the grip, then the pointer moving after it: Y the keyboard's again
    CHECK(pressL(FLATPADKB_Y, 1, 2970, 10, 30, 31 + FLATPADKB_GRIP_SETTLE_MS) == FLATPADKB_TOGGLE);
    CHECK(pressL(FLATPADKB_Y, 0, 2980, 10, 30, 40 + FLATPADKB_GRIP_SETTLE_MS) == FLATPADKB_KEEP);

    // gamepad mode: A lately from the pad: Y is the PC's for 5 s after the last of them
    CHECK(press(FLATPADKB_A, 1, 3000, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_OTHER);
    CHECK(press(FLATPADKB_A, 0, 3100, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 3200, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(press(FLATPADKB_Y, 0, 3300, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_X, 1, 4000, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 4000 + FLATPADKB_GAMEPAD_MS, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(press(FLATPADKB_Y, 0, 4000 + FLATPADKB_GAMEPAD_MS + 50, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 4000 + FLATPADKB_GAMEPAD_MS + 1, 10) == FLATPADKB_TOGGLE);
    CHECK(press(FLATPADKB_Y, 0, 9100, 10) == FLATPADKB_KEEP);
    // the d-pad, a shoulder, a stick's click, Back and a trigger are gamepad mode's too (laser mode sends none)
    CHECK(press(13, 1, 9200, 10) == FLATPADKB_PC);  // d-pad
    CHECK(press(FLATPADKB_Y, 1, 9300, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(press(FLATPADKB_Y, 0, 9400, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_TRIGGER, 1, 20000, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 20100, 10) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    CHECK(press(FLATPADKB_Y, 0, 20200, 10) == FLATPADKB_PC);
    // Start comes in laser mode too: it says nothing
    memset(&S, 0, sizeof(S));
    CHECK(press(FLATPADKB_START, 1, 30000, 10) == FLATPADKB_PC);
    CHECK(press(FLATPADKB_Y, 1, 30100, 10) == FLATPADKB_TOGGLE);
    CHECK(press(FLATPADKB_Y, 0, 30200, 10) == FLATPADKB_KEEP);
    // no laser state at all (NULL): the PC's
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 1, FLATPADKB_Y, 30300, NULL, &why) == FLATPADKB_PC
          && why == FLATPADKB_WHY_NO_LASER);
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 0, FLATPADKB_Y, 30400, NULL, &why) == FLATPADKB_PC);

    // no keyboard button (MLXR_FLAT_KB_BUTTON=off): everything the PC's
    FlatPadKbLaser on = { 0, 0, -1 };
    memset(&S, 0, sizeof(S));
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 1, -1, 100, &on, &why) == FLATPADKB_PC);
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 0, -1, 200, &on, &why) == FLATPADKB_PC);
    // another button as the keyboard's (MLXR_FLAT_KB_BUTTON=x): Y then counts for gamepad mode
    memset(&S, 0, sizeof(S));
    CHECK(flatpadkb_button(&S, FLATPADKB_X, 1, FLATPADKB_X, 300, &on, &why) == FLATPADKB_TOGGLE);
    CHECK(flatpadkb_button(&S, FLATPADKB_X, 0, FLATPADKB_X, 400, &on, &why) == FLATPADKB_KEEP);
    CHECK(flatpadkb_button(&S, FLATPADKB_Y, 1, FLATPADKB_X, 500, &on, &why) == FLATPADKB_PC);
    CHECK(flatpadkb_button(&S, FLATPADKB_X, 1, FLATPADKB_X, 600, &on, &why) == FLATPADKB_PC && why == FLATPADKB_WHY_GAMEPAD);
    for (int w = FLATPADKB_WHY_KEYBOARD; w <= FLATPADKB_WHY_GRIP; w++) CHECK(flatpadkb_why(w)[0] != '?');
    return checksDone("flatpadkb");
}
