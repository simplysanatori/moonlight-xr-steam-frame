// Moonlight XR Native (1.4.0, lane flat-click): the on-screen keyboard from the Frame's controllers in SteamVR's laser
// mode (flat_padkb.h). GPLv3.
#include "flat_padkb.h"

int flatpadkb_button(FlatPadKb* s, int button, int down, int kbButton, int64_t nowMs, const FlatPadKbLaser* laser,
                     int* why) {
    int w = FLATPADKB_WHY_OTHER, r = FLATPADKB_PC;
    if (kbButton >= 0 && button == kbButton) {
        if (!down) {
            if (s->held) r = FLATPADKB_KEEP, w = FLATPADKB_WHY_KEYBOARD;
            s->held = 0;
        }
        else if (!s->held) {
            int64_t hover = laser ? laser->hoverAgoMs : -1;
            int64_t pointer = laser ? laser->pointerAgoMs : -1;
            int64_t grip = laser ? laser->gripAgoMs : -1;
            if (hover < 0) w = FLATPADKB_WHY_NO_LASER;
            else if (hover > FLATPADKB_HOVER_MS) w = FLATPADKB_WHY_OFF_WINDOW;
            else if (s->haveOther && nowMs - s->otherMs <= FLATPADKB_GAMEPAD_MS) w = FLATPADKB_WHY_GAMEPAD;
            else if (pointer < 0 || pointer > FLATPADKB_POINTER_MS) w = FLATPADKB_WHY_POINTER_STILL;
            else if (grip >= 0 && grip <= pointer + FLATPADKB_GRIP_SETTLE_MS) w = FLATPADKB_WHY_GRIP;
            else w = FLATPADKB_WHY_KEYBOARD, r = FLATPADKB_TOGGLE, s->held = 1;
        }
    }
    else if (down && button != FLATPADKB_START) {
        s->otherMs = nowMs;
        s->haveOther = 1;
    }
    if (why) *why = w;
    return r;
}

const char* flatpadkb_why(int why) {
    switch (why) {
    case FLATPADKB_WHY_KEYBOARD: return "laser mode: SteamVR's laser is over the window and moves gamescope's pointer";
    case FLATPADKB_WHY_OTHER: return "not the keyboard's button";
    case FLATPADKB_WHY_NO_LASER: return "SteamVR's laser isn't known (not joined or no panel)";
    case FLATPADKB_WHY_OFF_WINDOW: return "SteamVR's laser isn't over the window";
    case FLATPADKB_WHY_GAMEPAD: return "gamepad mode: the pad sent a button other than Y or Start in the last 5 s";
    case FLATPADKB_WHY_POINTER_STILL: return "gamepad mode: gamescope's pointer hasn't moved in the last 3 s";
    case FLATPADKB_WHY_GRIP: return "gamepad mode: a grip press since gamescope's pointer last moved";
    default: return "?";
    }
}
