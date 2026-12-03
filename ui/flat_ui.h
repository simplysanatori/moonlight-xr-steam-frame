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
