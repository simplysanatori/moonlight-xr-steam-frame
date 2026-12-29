// Moonlight XR Native: the headset keyboard's two layouts on the input side.
// Compact is Moonlight XR's laser keyboard as ported (xr_input.c's pressKey);
// Full is the tenkeyless one (xr_kbfull.h). This is what flips between them,
// fills the hit tables the ray tests against (kbKeyRects, kbCodes), turns a
// press on a Full key into key events in the IN_KEY slot, and lets go of
// everything held when the keyboard goes away. GPLv3.
#ifndef XR_KEYBOARD_H
#define XR_KEYBOARD_H

#include "xr_renderer.h"

// The Full keyboard hangs a little larger than Compact: more, smaller keys
#define KB_FULL_SCALE 1.2f

// The layout showing: the choice, but Compact while the report sheet is up
// (its fields take characters, not key codes)
int xrKeyboardLayout(XrCtx* ctx);
// The key map showing (KB_MAP_*): the choice (config.ini keyboard_keymap),
// but QWERTY while the report sheet is up, whose note field takes the code of
// a key as the character it types
int xrKeyboardMap(XrCtx* ctx);
// Whether the Compact keyboard is the Japanese one (xr_kana.h): the choice, with its
// font there. The text fields of our own have it too, a combo (Send keys) has not
int xrKeyboardKana(XrCtx* ctx);
// How much larger than Compact the keyboard showing hangs
float xrKeyboardScale(XrCtx* ctx);
// What the Japanese keyboard committed (ctx->kana.out), into the field of our own that is
// open. Returns 0 with none open: then it is the PC's
int xrKeyboardKanaField(XrCtx* ctx);
// The end of the session: the conversion's thread
void xrKeyboardStop(XrCtx* ctx);
// Fills kbKeyCount, kbKeyRects and kbCodes for the layout showing
void xrKeyboardFillTables(XrCtx* ctx);
// The start of an input pass, and again at its end: when the layout showing
// changed, lets go of what the other one held, refills the tables and puts
// the panel at its size
void xrKeyboardSync(XrCtx* ctx, float* out);
// A press on key (an index into the tables) by the trigger of hand. Returns 1
// if it was taken here (a Full key, the layout key, or a Compact key that waits
// or repeats), 0 for a Compact key that pressKey handles.
// Native (1.6.0): whether a press by hand has to wait for the next frame: the
// key slot is taken, the hand's last key is not up yet, or the modifiers the
// last key had come up first (they are let go here), or a letter that waited for
// its accented forms (xr_kbhold.h) is typed first. Asked before xrKeyboardPress.
int xrKeyboardBusy(XrCtx* ctx, float* out, int key, int hand);
int xrKeyboardPress(XrCtx* ctx, float* out, int key, int hand, int64_t now);
// A Compact key's code into the key slot, or with [vr] type_text the character it says (KBF_FLAG_TEXT)
void xrKeyboardType(XrCtx* ctx, float* out, int code, int mods);
// Once an input pass, last: each hand's held Full key repeats or comes up with
// its trigger, a held modifier locks, and everything is let go when the keyboard
// is away or nothing is read (live == 0). Sets kbMods to the modifiers down.
void xrKeyboardFrame(XrCtx* ctx, float* out, int64_t now, int live);
// Sets the choice (a tap on the layout key, or config.ini) and asks for it to
// be stored
void xrKeyboardSetLayout(XrCtx* ctx, float* out, int layout);

#endif
