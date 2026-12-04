// What the SDL2 game controller source knows about a pad, kept apart from its thread so the
// pad probe (gamepad_probe.c) describes pads exactly as the app does. GPLv3.
#ifndef MLXR_GAMEPADS_SDL_H
#define MLXR_GAMEPADS_SDL_H

#include <SDL.h>

#include "gamepads.h"

// SDL's controller type, as the fork tells them apart, and SDL's own name for it
GpSdlKind gpSdlKind(SDL_GameControllerType type);
const char* gpSdlTypeName(SDL_GameControllerType type);

// The hints the app starts SDL with (no window, positional face buttons, PS4/PS5 rumble...).
// Before SDL_Init
void gpSdlApplyHints(void);

// Loads the game controller databases the app reads (MLXR_GAMECONTROLLERDB, the flat
// launcher's cached one, the client's own). found is called for each file that loaded, with
// the number of mappings it added. Returns the total
int gpSdlLoadMappings(void (*found)(void* user, const char* path, int count), void* user);

// Fills info from an open controller: name, GUID, serial, mapping, ids, buttons, capability
// bits, and the fork's classification (gpClassify)
void gpSdlDescribe(SDL_GameController* c, GpInfo* info);

// The pad's state as the host would get it (Moonlight's units, y up positive)
void gpSdlReadPacket(SDL_GameController* c, PadOutPacket* pk);
// Native (1.4.0): an SDL button's flag in the host's packet (0 for none)
int gpSdlButtonFlag(int button);

// Native (lane flatvr-140): 1 when the flat window's loop pumps SDL's events from now on (the pad thread then only
// takes the controllers' events off the queue); returns once the pad thread has stopped pumping. 0 gives the pump
// back. A no-op without the pad thread (--file, MLXR_GAMEPADS=0).
void gamepadsSdlWindowPumps(int on);
// The buttons held on the pad that changed last (SDL_CONTROLLER_BUTTON_* bits), for the flat window's own hold
// and its menu; 0 with no pad. Any thread.
unsigned gamepadsSdlButtons(void);
// And its left stick's y, SDL's units (-32768 up .. 32767 down); 0 with no pad. Any thread.
int gamepadsSdlLeftY(void);
// Native (1.4.0): and x (-32768 left .. 32767 right), for the flat keyboard; 0 with no pad. Any thread.
int gamepadsSdlLeftX(void);
// The buttons that went down since the last call (SDL_CONTROLLER_BUTTON_* bits), a tap that came and went between two
// looks at gamepadsSdlButtons included; cleared by the call. Any thread (one reader).
unsigned gamepadsSdlTakePresses(void);
// Native (1.4.0, flat window): 1 while the flat window shows: Steam Input's pad of the Frame's own controllers goes to
// the PC as an Xbox pad (opened now if it is there); 0 (VR): it leaves the PC at rest and is closed. Returns once the
// pad thread has done it (1 s at the most). A no-op without the pad thread.
void gamepadsSdlFlatWindow(int on);
// Native (1.4.0, flat window): SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1 and SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1
// in the environment (what was there is logged). Once; before SDL starts (gamepadsStart and the flat window call it).
void gamepadsSdlEnv(void);
// Native (1.4.0, flat window): a button of the Frame's own pad (SDL_CONTROLLER_BUTTON_*) going down or up while the
// flat window shows, asked on the pad thread before the PC (and the window's own menu) get it: 1 on a down keeps that
// press and its release from both (the window's on-screen keyboard button, xr/flat_padkb.h). NULL: none. Any thread.
// Native (lane flatfix2): a trigger of the Frame's pad going past half comes as button GPSDL_FLAT_TRIGGER, down only
// (its answer is ignored: the trigger stays the PC's).
#define GPSDL_FLAT_TRIGGER 64
typedef int (*GpSdlFlatButtonHook)(void* user, int button, int down);
void gamepadsSdlSetFlatButtonHook(GpSdlFlatButtonHook hook, void* user);


#endif
