// Moonlight XR Native: the Host sheet on the input and layer side (PLAN 4b.1,
// 4b.2): where it hangs, what a point on it is, what a press does, the macros
// read from macros.ini, and the one key event a frame that plays a chosen
// sequence out through the keyboard's own path. The sheet's art is
// ui/panel_host.c, its cells and zones xr/core/xr_hostkeys.c. GPLv3.
#ifndef XR_HOST_H
#define XR_HOST_H

#include "xr_renderer.h"

// Reads macros.ini again (a missing file is no macros)
void xrHostLoadMacros(XrCtx* ctx);
// Native (1.6.0): another app is streamed, ctx->bindApp: its macros, shown first if it has some
void xrHostSetApp(XrCtx* ctx);
// The sheet where it hangs now, and its size
XrPosef hostSheetPose(XrCtx* ctx, float* outWidth, float* outHeight);
// Opens the sheet (reading macros.ini first) or puts it away
void xrHostOpen(XrCtx* ctx);
void xrHostClose(XrCtx* ctx);
// What a point (u, v of the sheet) is on, an XR_HOST_ZONE_ or a cell
int xrHostZone(XrCtx* ctx, float u, float v);
// A press at (u, v). Returns the zone it landed on (XR_HOST_ZONE_NONE for
// none), having done what it asks: a cell plays its keys or asks first, Send
// keys puts the keyboard up in chord mode, Close puts the sheet away. 1 in
// *tick if the press is one to click for.
int xrHostPress(XrCtx* ctx, float u, float v, int* tick);
// Native (1.6.0): a trigger going down on a zone: 1 if it is a macro of hold: steps, which is then down for as long
// as hostHeld is asked for every frame (xr_input.c holdHostKeys, keepHostKeys). No other press plays one.
int xrHostHoldPress(XrCtx* ctx, int zone, int src);
// Whether it still has a key or a modifier down on the PC, for a session that ended with no input pass after it
int xrHostHolding(const XrCtx* ctx);
// Native (lane deck-160): the sheet on a wrist, [vr] pc_keys_position. Its page, question, hover and
// atlas slot are the sheet's own: only one of the two is ever up. wristKeysMay: nothing is in its way (a
// panel, the launcher, the head pointing); wristKeysUp: it is up, drawn and pressable; wristKeysDrawn:
// worth keeping its drawing current, as it nears the eyes.
int wristKeysMay(const XrCtx* ctx);
int wristKeysUp(const XrCtx* ctx);
int wristKeysDrawn(const XrCtx* ctx);
float wristKeysHeight(void);
// It is about to come up: macros.ini read again, and the first page
void xrHostWristNear(XrCtx* ctx);
int xrHostWristZone(XrCtx* ctx, float u, float v);
// A press on a zone of it: what it does on the sheet, but it stays up. Send keys and Send text to PC need the
// keyboard, which the controllers cannot reach in gamepad mode, so they go to pointer mode first.
void xrHostWristPress(XrCtx* ctx, int zone, int* tick);
// Native (lane wave4-apollo, PC page): a key the keyboard typed, by its table code, while "Send text to
// PC" has it. Returns 1 if the field took it (so it does not go to the host), 0 when nothing is
// composing. Enter sends what was typed (hostActKind XR_HOSTACT_COPY) and puts the keyboard away.
int xrHostComposeFeed(XrCtx* ctx, int code);
// Native (lane pckeys-160): the sheet left open beside the picture (PC_KEYS_FLOAT). xrHostOpen opens it, Close or
// xrHostToggle (app:host, the bar's button) shuts it. keysFloatShown: its drawing is wanted; keysFloatUp: it is
// up, drawn and pressable (not under a panel, the launcher or the splash). xrHostPosition sets pc_keys_position.
void xrHostToggle(XrCtx* ctx);
void xrHostPosition(XrCtx* ctx, int position);
int keysFloatShown(const XrCtx* ctx);
int keysFloatUp(const XrCtx* ctx);
// Where it is now and its size: beside the picture, or where it was left
void keysFloatPlace(XrCtx* ctx);
// The wrist's or the floating one
int keysSheetUp(const XrCtx* ctx);
// Native (lane pckeys-160): the macros edited from the sheet. xrHostEditChord: the combo pressed on the keyboard
// is a new macro's (1), or it is to be sent (0). XR_HOSTEDIT_ is hostEditStep.
#define XR_HOSTEDIT_NONE 0
#define XR_HOSTEDIT_KEYS 1
#define XR_HOSTEDIT_NAME 2
#define XR_HOSTEDIT_RENAME 3
int xrHostEditChord(XrCtx* ctx, int vk, int mods);
// Once an input pass: lets the sequence playing put its next event in the key
// slot of out. live is 0 when nothing is being read, which lets go of it.
void xrHostFrame(XrCtx* ctx, float* out, int64_t now, int live);
// Whether the key slot has a Full keyboard key's down or up, or a macro's key (the mods of the slot): it is
// the PC's whatever text field is open. A key typed on the Compact keyboard is neither.
int xrHostKeyHeld(int mods);

#endif
