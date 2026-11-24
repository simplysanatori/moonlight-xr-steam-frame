// Moonlight XR Native: the hold that switches the mouse's mode, see mouse_switch.h. GPLv3.
#include "mouse_switch.h"

#include <stdlib.h>
#include <string.h>

#include "Limelight.h"

void mouseSwitchReset(MouseSwitch* s) { memset(s, 0, sizeof(*s)); }

void mouseSwitchButton(MouseSwitch* s, int button, int down, int64_t now) {
    s->counting = 0; // any change of the buttons ends a count; only the middle one's press starts one
    if (button != BUTTON_MIDDLE) {
        unsigned bit = 1u << button;
        s->others = down ? s->others | bit : s->others & ~bit;
    } else if (down && s->others == 0) {
        s->counting = 1;
        s->since = now;
        s->netX = s->netY = s->path = 0;
    }
}

void mouseSwitchMotion(MouseSwitch* s, int dx, int dy) {
    if (!s->counting) return;
    s->netX += dx;
    s->netY += dy;
    s->path += abs(dx) + abs(dy);
    if (abs(s->netX) + abs(s->netY) > MOUSE_SWITCH_NET || s->path > MOUSE_SWITCH_PATH) s->counting = 0;
}

void mouseSwitchWheel(MouseSwitch* s) { s->counting = 0; }

float mouseSwitchFraction(const MouseSwitch* s, int64_t now) {
    if (!s->counting || now - s->since < MOUSE_SWITCH_RING_NS) return -1.0f;
    float f = (float)(now - s->since - MOUSE_SWITCH_RING_NS) / (float)(MOUSE_SWITCH_HOLD_NS - MOUSE_SWITCH_RING_NS);
    return f > 1.0f ? 1.0f : f;
}

int mouseSwitchDue(MouseSwitch* s, int64_t now) {
    if (!s->counting || now - s->since < MOUSE_SWITCH_HOLD_NS) return 0;
    s->counting = 0;
    return 1;
}
