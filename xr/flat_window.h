// Moonlight XR Native (lane flatvr-140): the flat window. One SDL window (X11) for the whole run, made the first
// time the flat window shows, on the device of the run (xr_vk.c with the window extensions). It is never
// destroyed mid-run (gamescope asserted when a window went away under it, 2026-10-27): in VR it stays mapped at
// opacity 0 and its swapchain goes; in flat it is opaque. Destroyed at the end of the run (faded to 0 first).
// SDL events: the pad thread (input/gamepads_sdl.c) pumps them while there is no window; once the window is
// made, the flat loop pumps them and the pad thread only takes the controller events. GPLv3.
#pragma once

#include <stdint.h>

#include "xr_vk.h"

#define FLATWIN_IMAGES 8

// The window's keys that type nothing and its text, in the order they came (SteamVR's keyboard through gamescope's
// input method: characters arrive as text, ui/flat_ui.h)
#define FLATWIN_INPUTS 64
typedef struct FlatWinInput {
    int vk;                  // a key: its Windows virtual key (flatui_key_vk); 0: text
    int down;                // 1 down, 0 up
    int mods;                // Moonlight's MODIFIER_ bits held with it
    char text[48];           // text: UTF-8, control characters out
} FlatWinInput;

typedef struct FlatWinEvents {
    int closeAsked;          // the window's close button, or SDL_QUIT
    int resized;
    int focus;               // -1 no change, 0 lost, 1 gained
    int mouseMoved;          // the pointer moved over the window (x, y below)
    int x, y;                // the pointer's last position, window pixels, moves and buttons alike (laser or corrected)
    int buttonDown[4];       // left, middle, right (1..3) went down this frame
    int buttonUp[4];
    int wheel;               // notches, positive up
    int nInputs;
    FlatWinInput inputs[FLATWIN_INPUTS];
} FlatWinEvents;

typedef struct FlatWin {
    VkSwapchainKHR swapchain;
    VkFormat format;
    VkExtent2D extent;
    uint32_t count;
    VkImage images[FLATWIN_IMAGES];
    VkImageView views[FLATWIN_IMAGES];
    VkSemaphore drawn[FLATWIN_IMAGES];
    int stale;
    uint64_t made;
    int refreshHz;           // the display's, for the pacer (60 when SDL can't say)
} FlatWin;

// The window (made once, hidden at opacity 0) and its surface. 0 ok. Fullscreen on the desktop (gamescope's X
// screen) unless MLXR_FLAT_FULLSCREEN=0, which makes a plain window at the stream's size (streamW x streamH).
int flatwin_open(const XrVk* vk, int streamW, int streamH);
// The size the window is made at: the desktop's when fullscreen (or when there's no stream size), the stream's for a
// plain window, 1280x720 when nothing is known
void flatwin_start_size(int fullscreen, int desktopW, int desktopH, int streamW, int streamH, int* w, int* h);
int flatwin_is_open(void);
// The swapchain at the window's size (again after a resize). 0 ok, 1 not now (minimised), -1 failed.
int flatwin_swapchain(const XrVk* vk, FlatWin* w);
// Waits for the GPU and drops the swapchain (leaving flat, or before making it again)
void flatwin_drop_swapchain(const XrVk* vk, FlatWin* w);
// Shows it (the first time) and sets its opacity: 1 opaque (flat), 0 see-through (VR, still mapped)
void flatwin_fade(int opaque);
// Tests and the headset probe (MLXR_TEST_FLAT_RESIZE): the window to this size, as a theater or desktop resize does
// (a fullscreen window leaves fullscreen first)
void flatwin_test_resize(int width, int height);
// This frame's events (the window's, the mouse's, the keys' and text's); controller events stay for the pad thread.
// MLXR_FLAT_KEYLOG=1 logs every key and text event as SDL gives it (the headset's keyboard test)
void flatwin_pump(FlatWinEvents* ev);
// Native (lane flatbtn): a left button the window makes itself (the right controller's A in SteamVR's laser mode):
// asked once a pump, before the laser, with whether gamescope's left button is held; returns 1 down, 2 up, 3 both (a
// quick press), 0 nothing. It goes out as gamescope's would (buttonDown[1] / buttonUp[1] at the laser's place), held
// like one for the laser. NULL: none. The presenter's thread.
typedef int (*FlatWinButtonSource)(void* user, int gamescopeLeftHeld);
void flatwin_set_button_source(FlatWinButtonSource fn, void* user);
// Outside the flat presenter (VR, the switch between): SDL's events pumped on this thread while the window exists,
// so the pad thread gets the controllers' events; the window's own are dropped (logged). Nothing without a window.
void flatwin_pump_idle(void);
// Native (1.4.0, lane fullkb): where flatwin_pump_idle's key and text events go (the window's inputs, as
// flatwin_pump makes them), NULL: dropped. Changing it first lets go, through the old sink, of every key that one holds
// down; so does the window losing the focus.
typedef void (*FlatWinInputSink)(void* user, const FlatWinInput* in);
void flatwin_set_idle_input(FlatWinInputSink sink, void* user);
int flatwin_has_focus(void);
// Key and text events since the last call (counts only; the stats line says them), cleared by the call
void flatwin_take_input_counts(unsigned* keys, unsigned* texts);
// The window's own pointer shown or hidden (SDL_ShowCursor, only when it changes)
void flatwin_cursor(int shown);
// The end of the run: faded to 0, the surface and the window destroyed. The device must still be there.
void flatwin_destroy(const XrVk* vk);
