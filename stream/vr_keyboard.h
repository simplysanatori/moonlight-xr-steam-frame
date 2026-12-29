// Moonlight XR Native: the in-world keyboard's presses as host key events,
// ported from Moonlight XR's VrKeyboard.java (Gilleece, GPLv3). Letters,
// digits, the control keys and the keys that type nothing go as virtual key
// codes, capitals inside a held shift, other characters as text. Ctrl, Alt and
// Win are held down on the host for as long as they are lit on the keyboard.
#pragma once
#include <stddef.h>

typedef struct VrKeyboardSink {
    void* user;
    // keyCode: Windows VK; action: KEY_ACTION_DOWN / UP; modifiers: MODIFIER_*
    void (*key)(void* user, short keyCode, char action, char modifiers);
    void (*text)(void* user, const char* utf8);
} VrKeyboardSink;

#define VRKB_UNDER 7
typedef struct VrKeyboard {
    VrKeyboardSink sink;
    int held;   // KBF_* modifiers (xr_kbfull.h) the host has been told are down
    int heldKey; // the last Full keyboard key sent down and not yet up (its VK), or 0
    // Native (1.6.0): the keys still down from before it, since each hand holds its own, and a macro held on the
    // PC Keys sheet up to four
    int under[VRKB_UNDER];
    // Native (lane hosttext-160): a character vrkb_type would send as text goes as keys: those of a US
    // keyboard, the accented letters with the Compose key ([vr] accent_keys). 0 after vrkb_init
    int compose;
    // Native (1.6.0): vrkb_type_text sends a text that is not long a character at a time, a short one with compose as its keys. 0 after vrkb_init
    int single;
    // Native (1.6.0): the accent that waits for its letter (KBF_FLAG_DEAD), and whether keys have gone as text, whose
    // ups are then nothing to the PC
    int dead;
    int texts;
} VrKeyboard;

void vrkb_init(VrKeyboard* k, VrKeyboardSink sink);
// A key typed on the keyboard (Unicode, or KB_CODE_VK + vk) with the
// modifiers lit as it was pressed
void vrkb_type(VrKeyboard* k, int code, int mods);
// A code of KB_CODE_VK + vk with KBF_FLAG_DOWN or KBF_FLAG_UP in mods (the Full
// keyboard) is that one event, so a key can be held and repeat like a real one.
// mods then are the KBF_* modifiers down with it.
// KBF_FLAG_CHORD taps the key with mods held round it and lets the ones it
// brought go after it; KBF_FLAG_HOLD and KBF_FLAG_LET (no key of their own)
// put the mods down on the host and take them up (the Host sheet's macros).
// With KBF_FLAG_TEXT the code is a character and goes as text; KBF_FLAG_DEAD with it is an accent, which goes on the
// letter after it. Space after it is the accent alone, and Backspace takes it back.
// Shift, Ctrl, Alt and Win, either side, as lit on the keyboard now (KBF_* bits,
// which for the left Ctrl, Alt and Win are the old KB_MOD_* bits)
void vrkb_hold(VrKeyboard* k, int mods);
void vrkb_release_all(VrKeyboard* k);
// Native (lane wave4-apollo): types a whole text as the host's keyboard would take it, the text path a
// character from the keyboard's symbol sheets goes by (sink.text, in pieces of at most
// VRKB_TEXT_CHUNK bytes cut between characters), except that a line end is the Enter key and a tab
// the Tab key, since text events do not carry them. Other control characters and bytes that are not
// UTF-8 are left out. Stops before the character that would pass maxBytes of the text; returns the
// bytes of utf8 used (all of it when it fits), which the caller compares with strlen to say it was cut.
#define VRKB_TEXT_CHUNK 64
// The longest text sent a character at a time, and the longest as the keys (common-c queues 150 events, a letter is up to 12)
#define VRKB_SINGLE_MAX 100
#define VRKB_KEYS_MAX 10
size_t vrkb_type_text(VrKeyboard* k, const char* utf8, size_t maxBytes);
// The US layout's virtual key for punctuation with a key of its own, or 0
short vrkb_punctuation_key(int code);
// Native (lane hosttext-160): the two characters typed after the Compose key for an accented letter
// (xr_kbhold.h), as a string. Returns 0 for a character that is not one
int vrkb_compose_keys(int code, char out[3]);
// The US layout's virtual key for a printable ASCII character but the space, and whether it needs Shift; or 0
short vrkb_us_key(int code, int* shift);
