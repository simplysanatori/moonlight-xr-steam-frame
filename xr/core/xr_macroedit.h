// Native (lane pckeys-160): macros.ini changed from the PC Keys sheet: a macro added, renamed, moved or taken
// out. Each works on the file's text and touches only the macro's own line, so comments, the order of the rest
// and lines the parser leaves out stay as they are. Plain text work, no context (tests/xrcore/test_macroedit.c).
//
// GPLv3.
#ifndef XR_MACROEDIT_H
#define XR_MACROEDIT_H

#include <stddef.h>

#include "xr_hostkeys.h"

// A combo (a virtual key and KBF_ bits, either side's) as macros.ini has it: "ctrl+shift+F5"
void xrMacroSteps(int vk, int mods, char* out, size_t cap);
// And as a macro without a name of its own is called: "Ctrl+Shift+F5"
void xrMacroStepsName(int vk, int mods, char* out, size_t cap);
// A name typed, as the file can have it: no =, not one that reads as a comment or a section, not too long, and
// not another macro's ("Save 2" if Save is taken) of the app's own (app) or of the others. self is the macro being
// renamed, or -1. Returns 0 with nothing left of it.
int xrMacroNameClean(const XrMacros* m, int app, const char* typed, int self, char out[XR_MACRO_NAME]);

// The text with one change made, to free(), or NULL if it cannot be (no such macro, no room, a name or steps the
// parser would not read back). Macros go by their names, which are the file's only keys: with app (a name
// xrMacroAppOk takes) those of its [app "Name"] sections, made by the first Add, with NULL the others. text may be NULL.
char* xrMacroTextAdd(const char* text, const char* app, const char* name, const char* steps);
char* xrMacroTextRename(const char* text, const char* app, const char* name, const char* to);
char* xrMacroTextRemove(const char* text, const char* app, const char* name);
// Its keys held for as long as its cell is pressed (hold: in front of each), or tapped again
char* xrMacroTextHold(const char* text, const char* app, const char* name, int hold);
// The two macros in each other's place
char* xrMacroTextSwap(const char* text, const char* app, const char* a, const char* b);

// The file's text, to free(): "" for no file, NULL if it cannot be read whole
char* xrMacroFileRead(const char* path);
// Writes it beside the file and puts it in its place (a link's file, not the link). 1 if it is there.
int xrMacroFileWrite(const char* path, const char* text);

#endif
