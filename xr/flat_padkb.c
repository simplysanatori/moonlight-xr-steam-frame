// Moonlight XR Native (1.4.0, lane flat-click): the on-screen keyboard from the Frame's controllers in SteamVR's laser
// mode (flat_padkb.h); lane flatbtn: the table of face buttons, the stats' button, A's click. GPLv3.
#include "flat_padkb.h"

#include <stddef.h>

void flatpadkb_defaults(int map[FLATPADKB_FACES]) { flatpadkb_table(map, FLATPADKB_Y, FLATPADKB_X); }

int flatpadkb_parse(const char* e, int dflt) {
    if (!e || !*e) return dflt;
    if (e[1] == 0) {
        int c = e[0] | 0x20;
        if (c == 'a') return FLATPADKB_A;
        if (c == 'b') return FLATPADKB_B;
        if (c == 'x') return FLATPADKB_X;
        if (c == 'y') return FLATPADKB_Y;
        if (e[0] == '0') return -1;
    }
    if ((e[0] | 0x20) == 'o' && (e[1] | 0x20) == 'f' && (e[2] | 0x20) == 'f' && e[3] == 0) return -1;
    return dflt;
}

int flatpadkb_table(int map[FLATPADKB_FACES], int kbButton, int statsButton) {
    for (int i = 0; i < FLATPADKB_FACES; i++) map[i] = FLATPADKB_ACT_NONE;
    if (kbButton >= 0 && kbButton < FLATPADKB_FACES) map[kbButton] = FLATPADKB_ACT_KEYBOARD;
    if (statsButton >= 0 && statsButton < FLATPADKB_FACES) {
        if (map[statsButton] != FLATPADKB_ACT_NONE) return 1;
        map[statsButton] = FLATPADKB_ACT_STATS;
    }
    return 0;
}

int flatpadkb_button_of(const int map[FLATPADKB_FACES], int action) {
    for (int i = 0; map && i < FLATPADKB_FACES; i++)
        if (map[i] == action) return i;
    return -1;
}

const char* flatpadkb_button_name(int b) {
    return b == FLATPADKB_A ? "A" : b == FLATPADKB_B ? "B" : b == FLATPADKB_X ? "X" : b == FLATPADKB_Y ? "Y" : "none";
}

const char* flatpadkb_action_name(int act) {
    return act == FLATPADKB_ACT_KEYBOARD ? "the keyboard" : act == FLATPADKB_ACT_STATS ? "the stats" : "nothing";
}

int flatpadkb_button(FlatPadKb* s, int button, int down, const int* map, int64_t nowMs, int64_t hoverAgoMs, int* why,
                     int* action) {
    int w = FLATPADKB_WHY_OTHER, r = FLATPADKB_PC;
    int face = button >= 0 && button < FLATPADKB_FACES;
    int act = face && map ? map[button] : FLATPADKB_ACT_NONE;
    if (act != FLATPADKB_ACT_NONE) {
        unsigned bit = 1u << button;
        if (!down) {
            if (s->heldMask & bit) r = FLATPADKB_KEEP, w = FLATPADKB_WHY_KEYBOARD;
            s->heldMask &= ~bit;
        }
        else if (!(s->heldMask & bit)) {
            if (hoverAgoMs < 0) w = FLATPADKB_WHY_NO_LASER;
            else if (hoverAgoMs > FLATPADKB_HOVER_MS) w = FLATPADKB_WHY_OFF_WINDOW;
            else if (s->haveOther && nowMs - s->otherMs <= FLATPADKB_GAMEPAD_MS) w = FLATPADKB_WHY_GAMEPAD;
            else w = FLATPADKB_WHY_KEYBOARD, r = FLATPADKB_TOGGLE, s->heldMask |= bit;
        }
    }
    else if (down && face) {
        s->otherMs = nowMs;
        s->haveOther = 1;
    }
    if (why) *why = w;
    if (action) *action = act;
    return r;
}

int64_t flatpadkb_gamepad_ago(const FlatPadKb* s, int64_t nowMs) {
    if (!s->haveOther) return -1;
    int64_t ago = nowMs - s->otherMs;
    return ago < 0 ? 0 : ago;
}

const char* flatpadkb_why(int why) {
    switch (why) {
    case FLATPADKB_WHY_KEYBOARD: return "SteamVR's laser is over the window";
    case FLATPADKB_WHY_OTHER: return "not a button with an action";
    case FLATPADKB_WHY_NO_LASER: return "SteamVR's laser isn't known (not joined or no panel)";
    case FLATPADKB_WHY_OFF_WINDOW: return "SteamVR's laser isn't over the window";
    case FLATPADKB_WHY_GAMEPAD: return "another face button came from the pad in the last 5 s: gamepad mode";
    case FLATPADKB_WHY_TRIGGER: return "the trigger already clicks";
    case FLATPADKB_WHY_BOUNCE: return "too soon after its release: a bounce";
    case FLATPADKB_WHY_RELEASED: return "let go";
    default: return "?";
    }
}

int flatpadkb_aclick(FlatPadA* a, int aDown, int triggerHeld, int64_t nowMs, int64_t hoverAgoMs, int64_t gamepadAgoMs,
                     int* why) {
    int w = FLATPADKB_WHY_OTHER, r = FLATPADA_NONE;
    aDown = aDown != 0;
    if (aDown == a->down) {
        if (why) *why = w;
        return r;
    }
    a->down = aDown;
    if (!aDown) {
        a->upMs = nowMs;
        if (a->clicking) r = FLATPADA_UP, w = FLATPADKB_WHY_RELEASED;
        a->clicking = 0;
    }
    else if (hoverAgoMs < 0) w = FLATPADKB_WHY_NO_LASER;
    else if (hoverAgoMs > FLATPADKB_HOVER_MS) w = FLATPADKB_WHY_OFF_WINDOW;
    else if (triggerHeld) w = FLATPADKB_WHY_TRIGGER;
    else if (gamepadAgoMs >= 0 && gamepadAgoMs <= FLATPADKB_GAMEPAD_MS) w = FLATPADKB_WHY_GAMEPAD;
    else if (a->upMs && nowMs - a->upMs < FLATPADKB_A_DEBOUNCE_MS) w = FLATPADKB_WHY_BOUNCE;
    else r = FLATPADA_DOWN, w = FLATPADKB_WHY_KEYBOARD, a->clicking = 1;
    if (why) *why = w;
    return r;
}
