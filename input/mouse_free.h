// Moonlight XR Native: the physical mouse's free pointer mode, between evmouse.c's thread (which reads
// the mouse) and the frame loop (which points with it, xr/xr_mouse.c). Without linux/input.h, whose
// names clash with the renderer's.
//
// Pinned (the mode a stream starts in): evmouse sends everything straight to the host, as it always has;
// the frame loop gets nothing. Free: the motion, the buttons and the wheels wait here for the frame loop,
// which knows what the pointer is on: what belongs to the host it sends back through
// evmouse_free_button and _scroll, so one list of what the host was told is down (evmouse.c) holds for
// both modes, and whatever ends a mode lets go of all of it: the switch, the mouse unplugged, the stream
// ending, the focus lost, the headset taken off. GPLv3.
#ifndef MLXR_MOUSE_FREE_H
#define MLXR_MOUSE_FREE_H

#include <stdint.h>

typedef struct {
    int free;        // the free pointer mode is on
    int mice;        // mice connected
    int active;      // the stream has the input
    unsigned epoch;  // moves on whenever everything held was let go
    int dx, dy;      // motion since the last take, up to the button below
    int hasButton;   // one button event at most: the next one waits for the next take
    int button, down; // BUTTON_*
    int wheel, hwheel; // 120 per notch
} EvMouseFree;

// Frame loop. Whether the mode can be switched at all (the setting, and the pointer is on): while not,
// the mouse is pinned, letting go of what free mode had down, and the hold is nothing. Off until said.
void evmouse_free_allow(int allow);
void evmouse_free_take(EvMouseFree* out);
// To the host: a press only in free mode with the stream having the input; a release whenever the host
// has the press. Returns whether it went.
int evmouse_free_button(int button, int down);
void evmouse_free_scroll(int wheel, int hwheel);
// What waits is dropped and what is held is let go (nothing reads the pointer)
void evmouse_free_drop(void);
// The free pointer is what points now: its positions are not parked by evmouse_abs_filter
void evmouse_free_points(int on);

// Native (lane mouse-160), any thread, from the next event on: the wheels the other way round
// ([vr] reverse_scroll_mouse), in both modes
void evmouse_set_reverse_scroll(int on);
// Native (lane mouse-160), any thread, from the next press on: the left button is the right one and the
// right one the left ([vr] swap_mouse_buttons), in both modes. What is down comes up as it went down.
void evmouse_set_swap_buttons(int on);

// Any thread: back to pinned (a stream starts)
void evmouse_pin(void);
// Any thread: whether the free pointer mode is on now
int evmouse_is_free(void);
// Any thread: on, the mouse is pinned at once (what free mode had down let go) and stays pinned, the hold
// an ordinary middle button, whatever evmouse_free_allow says, until it is turned off again. For a part
// of the app with no free pointer to show (the flat window); the mode is not switched back by itself.
void evmouse_pin_hold(int on);
// How far the ring of the hold that switches modes is, 0..1; -1 while there is none
float evmouse_switch_fraction(void);

#endif
