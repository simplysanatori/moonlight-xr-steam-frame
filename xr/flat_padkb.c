// Moonlight XR Native (1.4.0, lane flat-click): the on-screen keyboard from the Frame's controllers in SteamVR's laser
// mode (flat_padkb.h). GPLv3.
#include "flat_padkb.h"

int flatpadkb_button(FlatPadKb* s, int button, int down, int kbButton, int64_t nowMs, int64_t hoverAgoMs, int* why) {
    int w = FLATPADKB_WHY_OTHER, r = FLATPADKB_PC;
    if (kbButton >= 0 && button == kbButton) {
        if (!down) {
            if (s->held) r = FLATPADKB_KEEP, w = FLATPADKB_WHY_KEYBOARD;
            s->held = 0;
        }
        else if (!s->held) {
            if (hoverAgoMs < 0) w = FLATPADKB_WHY_NO_LASER;
            else if (hoverAgoMs > FLATPADKB_HOVER_MS) w = FLATPADKB_WHY_OFF_WINDOW;
            else if (s->haveOther && nowMs - s->otherMs <= FLATPADKB_GAMEPAD_MS) w = FLATPADKB_WHY_GAMEPAD;
            else w = FLATPADKB_WHY_KEYBOARD, r = FLATPADKB_TOGGLE, s->held = 1;
        }
    }
    else if (down && button >= FLATPADKB_A && button <= FLATPADKB_Y) {
        s->otherMs = nowMs;
        s->haveOther = 1;
    }
    if (why) *why = w;
    return r;
}

const char* flatpadkb_why(int why) {
    switch (why) {
    case FLATPADKB_WHY_KEYBOARD: return "SteamVR's laser is over the window";
    case FLATPADKB_WHY_OTHER: return "not the keyboard's button";
    case FLATPADKB_WHY_NO_LASER: return "SteamVR's laser isn't known (not joined or no panel)";
    case FLATPADKB_WHY_OFF_WINDOW: return "SteamVR's laser isn't over the window";
    case FLATPADKB_WHY_GAMEPAD: return "another face button came from the pad in the last 5 s: gamepad mode";
    default: return "?";
    }
}
