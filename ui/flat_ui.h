// Moonlight XR Native (1.4.0): the flat window's rules with no window or GPU in them, so they can be tested: which
// keys of the window go to the PC as keys (the rest arrive as text), its pacing, and its Quick Menu. GPLv3.
#pragma once

#include <stddef.h>
#include <stdint.h>

// ---- keys and text -------------------------------------------------------------------------------------------
// SteamVR's keyboard types into the focused X window through gamescope's input method, with keycodes gamescope makes
// up for the characters: a character comes as SDL text, and only the keys that type nothing go as keys. A key is
// one of those or nothing, so no press reaches the PC twice.
//
// The Windows virtual key for an SDL keycode (SDL_Keycode values, SDL_keycode.h) that types nothing: Enter (and the
// keypad's), Backspace, Tab, Esc, the arrows, Home, End, Page Up, Page Down, Delete and F1 to F24. 0 for every other
// key, printing ones included.
int flatui_key_vk(int32_t sdlKeycode);
// SDL's KMOD_ bits as Moonlight's MODIFIER_ bits (1 Shift, 2 Ctrl, 4 Alt, 8 Win)
int flatui_key_mods(int sdlMods);
// SDL text with the control characters taken out (Enter, Tab and Backspace come as keys); returns the length left
// (0: nothing to send). out holds cap bytes at most, always terminated.
size_t flatui_text_clean(const char* in, char* out, size_t cap);
// The window's keys and text go to the PC unless a physical keyboard is forwarded without its grab (its keys then
// reach the window as well as the PC through evdev: the window's would be sent twice)
int flatui_window_keys_wanted(int ungrabbedKeyboards);

// ---- the pointer ----------------------------------------------------------------------------------------------
// Whether the window shows its own pointer at window pixel (x, y) (-1: not over the window): never over the picture
// (fx, fy, fw, fh), where the PC draws its own, unless the Quick Menu is open; over the letterbox bars and the menu it
// shows
int flatui_cursor_shown(int menuOpen, int x, int y, int fx, int fy, int fw, int fh);

// ---- pacing ---------------------------------------------------------------------------------------------------
// The flat loop draws once per refresh of the window's display (gamescope's WSI overrides FIFO, so a present doesn't
// wait for one): the deadline of the next frame, absolute (CLOCK_MONOTONIC ns), from the last one's. The first frame
// and one late by a whole refresh or more start the cadence again at now; one late by less goes at once and keeps it.
int64_t flatui_pace_next(int64_t lastDeadlineNs, int64_t nowNs, int hz);

// ---- the Quick Menu -----------------------------------------------------------------------------------------------
// A card over the dimmed picture: Switch to VR, PC Keys, Disconnect, Quit App, Cancel; PC Keys has its own page. The
// controller opens it with Moonlight's own Start+Select+L1+R1 (Disconnect chosen), and the chord again while it is
// open disconnects at once; in it the D-pad or the left stick moves, A chooses and B goes back (each on its release,
// so the PC never gets the press); the keys Up, Down, Enter and Esc and the mouse do the same.
enum { FLATUI_ROW_VR = 0, FLATUI_ROW_PCKEYS, FLATUI_ROW_DISCONNECT, FLATUI_ROW_QUIT, FLATUI_ROW_CANCEL, FLATUI_ROWS };
enum { FLATUI_CLOSED = 0, FLATUI_QUICK = 1, FLATUI_PCKEYS = 2 };
// SDL_GameControllerButton's numbers (flat_window.c checks them against SDL's), as bits of the pad's buttons
enum {
    FLATUI_BTN_A = 0, FLATUI_BTN_B = 1, FLATUI_BTN_BACK = 4, FLATUI_BTN_START = 6, FLATUI_BTN_LB = 9, FLATUI_BTN_RB = 10,
    FLATUI_BTN_UP = 11, FLATUI_BTN_DOWN = 12,
};
#define FLATUI_CHORD ((1u << FLATUI_BTN_START) | (1u << FLATUI_BTN_BACK) | (1u << FLATUI_BTN_LB) | (1u << FLATUI_BTN_RB))

typedef struct FlatUiMenu {
    int page;            // FLATUI_CLOSED, _QUICK or _PCKEYS
    int sel;             // the highlighted row of the page
    int pcKeyRows;       // rows on the PC Keys page (its last one is Back)
    unsigned padWas;     // the pad's buttons last seen
    int chordHeld;       // the chord is held since it last acted (let go of all four to arm it again)
    int pressed;         // A or B went down in the menu (FLATUI_BTN_), acted on as it comes up; -1 none
    int stickDir;        // the left stick held up (-1) or down (1), 0 neither
    int64_t stickNextMs; // when a held stick moves again
} FlatUiMenu;

typedef enum FlatUiAct {
    FLATUI_ACT_NONE = 0,
    FLATUI_ACT_OPENED,         // the chord opened the Quick Menu (Disconnect chosen)
    FLATUI_ACT_REDRAW,         // the selection or the page changed
    FLATUI_ACT_CLOSE,          // B or Esc on the Quick Menu: closed with nothing chosen
    FLATUI_ACT_CHOOSE,         // the row (*row) chosen: the caller acts on it (and closes or changes the page)
    FLATUI_ACT_DISCONNECT_NOW, // the chord again while the menu is open
} FlatUiAct;

void flatui_menu_init(FlatUiMenu* m, int pcKeyRows);
int flatui_menu_rows(const FlatUiMenu* m);
// Opens a page (the Quick Menu with sel as its row, or PC Keys at its first row), or closes it (FLATUI_CLOSED).
// buttons: the pad's buttons now, which do nothing until they change
void flatui_menu_set_page(FlatUiMenu* m, int page, int sel, unsigned buttons);
// The pad, every frame (buttons: SDL_CONTROLLER_BUTTON_ bits held now; presses: those that went down since the last
// frame, a tap already let go included; leftY: SDL's left stick y, down positive). *row gets the row of
// FLATUI_ACT_CHOOSE.
FlatUiAct flatui_menu_pad(FlatUiMenu* m, unsigned buttons, unsigned presses, int leftY, int64_t nowMs, int* row);
// A key that types nothing (Windows virtual key) going down while the menu is open
FlatUiAct flatui_menu_key(FlatUiMenu* m, int vk, int* row);

// Where the card and its rows are in a window of w x h: drawn at the window's own pixel size (crisp at any size),
// scaled with its height (720 px is 1), smaller when the window is too small for it
typedef struct FlatUiMenuLayout {
    float scale;
    int x, y, w, h;       // the card, window pixels
    int titleH, rowH, pad;
    int rows;
} FlatUiMenuLayout;
void flatui_menu_layout(int winW, int winH, int rows, FlatUiMenuLayout* out);
// The row at a window point, -1 none (outside the card or on its title)
int flatui_menu_row_at(const FlatUiMenuLayout* l, int x, int y);
int flatui_menu_inside(const FlatUiMenuLayout* l, int x, int y);

// ---- gamescope's mode for the flat window -------------------------------------------------------------------
// gamescope runs Steam's Xwayland (server 0, its display :0) and the games' (this app's, server 1): the games' X
// screen, which the fullscreen flat window fills, is the app's Steam Game Resolution unless the root property
// GAMESCOPE_XWAYLAND_MODE_CONTROL on server 0's root says otherwise: CARDINAL[4] = { server id, width, height, 1 }.
// The headset (2026-12-03): set on :0, server 1 took the size within 3 s, live; { 1, 1920, 1080, 0 } restored it.
// The value for the stream's size; 0 when the size can't be a mode (each side 320..16384, the server id >= 0)
int flatui_mode_value(long out[4], int serverId, int width, int height);
// The value that puts it back: what was there before (havePrev), else { server id, 1920, 1080, 0 }
void flatui_mode_restore_value(long out[4], int serverId, int havePrev, const long prev[4]);
// Of the X displays tried, the one that is gamescope's server 0 (ids[i] its GAMESCOPE_XWAYLAND_SERVER_ID, -1 none):
// its index, -1 when none is
int flatui_mode_control_display(const int* ids, int n);
// Native (1.4.0): the game screen for a stream of sw x sh inside gamescope's output ow x oh: the stream's shape at the
// largest size that fits the output unscaled (never larger than the stream), even sizes. A window that fills such a
// screen is shown by gamescope at scale 1, so SteamVR's panel takes its shape (no 16:9 backing). 0 for bad sizes.
int flatui_mode_fit(int sw, int sh, int ow, int oh, int* w, int* h);
// Native (1.4.0): gamescope's OpenVR backend turns the laser into a pointer as if the panel were its whole output
// (ow x oh): for a window of ww x wh shown at scale 1 inside it (the fitted screen above), the pointer lands
// (oh - wh) / 2 too low and (ow - ww) / 2 too far left. The window's pointer (x, y) moved back under the laser,
// clamped to the window. Nothing changes when the window fills the output.
void flatui_pointer_fix(int ww, int wh, int ow, int oh, int* x, int* y);
// 1 when a stream of sw x sh has the output's shape (within 1 %), so it keeps its own size (full detail) rather than
// being fitted
int flatui_mode_same_shape(int sw, int sh, int ow, int oh);

// Native (1.4.0): a typed character as the key a US keyboard presses for it. SteamVR's keyboard reaches the flat
// window as text; sent as text, Windows' sign-in screen and many games ignore it, so plain characters go as key
// presses (as a physical keyboard's do). 1 with *vk (Windows virtual key) and *shift (1 to hold Shift); 0 for a
// character with no key (send it as text). '\n' and '\r' are Enter, '\t' Tab, '\b' Backspace.
int flatui_char_key(unsigned char c, int* vk, int* shift);
