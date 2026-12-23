// Holding a key on the Compact keyboard: a letter opens its accented forms, and
// Backspace, Space, Delete, the arrows and the navigation keys repeat. After
// Moonlight XR's XrTyping and KeyboardLayout. Plain arithmetic over times and
// codes handed in, no context, so the host tests reach all of it. GPLv3.
//
// A letter that has accented forms is typed when its trigger lets go, since
// before that nobody knows which one is wanted, or sooner: any other press types
// it first. A letter with none, and any key with Ctrl, Alt or Win, is typed as it
// is pressed. Held for KBF_REPEAT_DELAY_NS, the letter is not typed: its forms
// take the number row, the letter itself first and above its key. Letting go on
// one of them picks it; letting go anywhere else leaves the row up for a press.
// The Full keyboard has none of this: its keys are held on the PC like real ones.

#ifndef XR_KBHOLD_H
#define XR_KBHOLD_H

#include <stdint.h>

#include "xr_keys.h"

// The keys of the number row, which the accented forms take
#define KB_ACCENT_MAX 10

// The accented forms of a letter (Unicode), itself first. Returns how many, or 0
int kbAccents(int letter, int out[KB_ACCENT_MAX]);
// The number row key the first of count forms goes on, for a letter on this key
// of the Compact keyboard: the one above it, or as near as they all fit
int kbAccentFirst(int key, int count);
// Whether the key with this code repeats while it is held
int kbRepeats(int code);

typedef struct {
    // The letter that waits for its trigger: its key code (0 none) and character,
    // its key, who holds it, and since when
    int code, letter, key, src;
    int64_t sinceNs;
    // The letter whose forms the number row shows (0 none), its key code, the key
    // the first is on, and the source still holding the letter, or -1
    int row, rowCode, rowFirst, rowSrc;
    // The key each source repeats (its code, 0 none), and the one-shot modifiers
    // that go with it
    struct { int code, spent; int64_t nextNs; } rep[KB_SOURCES];
} KbHold;

void kbHoldInit(KbHold* k);
// A press by src on a key that types code and says letter. Returns 1 if it waits
int kbHoldLetter(KbHold* k, int src, int key, int code, int letter, int64_t now);
// The code of the letter that waits, which is typed now, or 0
int kbHoldFlush(KbHold* k);
// Once a frame for each source; down is whether its trigger still is, at the key
// under its ray or -1. Returns the code to type, or 0
int kbHoldTick(KbHold* k, int src, int down, int at, int64_t now);
// Whether the forms are up and this key of the number row has none on it
int kbHoldBlank(const KbHold* k, int key);
// A press with the forms up, which puts them away. Returns 1 if that was all it
// was for: *type is the code of the form picked, or 0 (Backspace)
int kbHoldPick(KbHold* k, int key, int code, int* type);

// The key src has just typed repeats from here, until its trigger lets go.
// Returns 1 if it is one that does
int kbRepeatStart(KbHold* k, int src, int code, int spent, int64_t now);
// Once a frame for each source. Returns the code to type again, or 0
int kbRepeatTick(KbHold* k, int src, int64_t now);
// src let go. Returns the one-shot modifiers that were for its key
int kbRepeatStop(KbHold* k, int src);
// The one-shot modifiers that have gone with a key still held, for the caller to
// put out before the next key
int kbRepeatDropSpent(KbHold* k);

#endif
