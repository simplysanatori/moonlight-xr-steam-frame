// Moonlight XR Native: the hold that switches a physical mouse between its two modes (pinned to the
// picture, free pointer): the middle button alone, held for MOUSE_SWITCH_HOLD_NS. Pure: the caller has
// the clock and the events (evmouse.c).
//
// Nothing is held back while it counts: the press has already gone where it goes. It counts only with no
// other button down, and stops until the next press of the middle button on it being let go, on another
// button, the wheel, or the mouse moving more than a hand resting on it does, so a middle drag (panning)
// never ends in a switch. GPLv3.
#ifndef MLXR_MOUSE_SWITCH_H
#define MLXR_MOUSE_SWITCH_H

#include <stdint.h>

#define MOUSE_SWITCH_HOLD_NS 3000000000LL
// The ring comes up this far into it, so a middle click or the start of a drag shows none
#define MOUSE_SWITCH_RING_NS 500000000LL
// How far the mouse may go while it counts, in its own counts (800 to 3200 an inch, mostly): from where
// it was at the press (2.5 mm at 800), and over the whole way it went (a trembling hand goes to and fro)
#define MOUSE_SWITCH_NET 80
#define MOUSE_SWITCH_PATH 1000

typedef struct {
    unsigned others;   // the other buttons down, a bit per BUTTON_*
    int counting;
    int64_t since;     // the press
    int netX, netY;
    int path;
} MouseSwitch;

void mouseSwitchReset(MouseSwitch* s);
// A button of Limelight.h's (BUTTON_LEFT ..) went down or up
void mouseSwitchButton(MouseSwitch* s, int button, int down, int64_t nowNs);
void mouseSwitchMotion(MouseSwitch* s, int dx, int dy);
void mouseSwitchWheel(MouseSwitch* s);
// How far the ring is, 0..1 from MOUSE_SWITCH_RING_NS on; -1 before, and while nothing counts
float mouseSwitchFraction(const MouseSwitch* s, int64_t nowNs);
// 1 once, when the hold is done
int mouseSwitchDue(MouseSwitch* s, int64_t nowNs);

#endif
