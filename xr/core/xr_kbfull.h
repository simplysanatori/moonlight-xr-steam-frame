// The Full keyboard: a tenkeyless layout (87 keys) and the rules for its
// modifiers, auto-repeat and Caps Lock, like Hacker's Keyboard on a phone.
// Plain arithmetic over times handed in, no context, so the host tests reach
// all of it. GPLv3.
//
// Modifiers (Shift, Ctrl, Alt, Win, left and right): a tap lights one for the
// next key that is not a modifier (one-shot: it goes down on the host at the
// tap and up after that key); holding it for kbfHoldNs locks it down until it
// is tapped again; tapping a lit one-shot cancels it. Any other key goes down
// when pressed, repeats while held (after kbfRepeatDelayNs, then 30 a second)
// and goes up when let go, like a physical key.
//
// Native (1.6.0): each source that points (a hand, the eyes, the mouse) holds a
// key of its own, so two hands type over each other. A one-shot modifier goes
// with the first key after it and is up again before the next one goes down. A
// modifier one hand holds while the other types is held like a real one: it
// stays down for every key and comes up when it is let go, neither lit nor
// locked after.

#ifndef XR_KBFULL_H
#define XR_KBFULL_H

#include <stdint.h>

#include "xr_keys.h"
#include "xr_shared.h"

// The two layouts, as keyboard_layout in config.ini
#define KB_LAYOUT_COMPACT 0
#define KB_LAYOUT_FULL 1

// The key that flips between the layouts, in the key code tables
#define KB_CODE_LAYOUT -9
// The id the input pass hands back (IN_SETTING) to store keyboard_layout
#define SETTING_KEYBOARD_LAYOUT 61

// Modifier bits. The low three of the left side are the KB_MOD_ values the
// Compact keyboard already used; Shift (bit 0) is new, and so are the right
// hand keys.
#define KBF_LSHIFT 0x01
#define KBF_LCTRL 0x02  /* == KB_MOD_CTRL */
#define KBF_LALT 0x04   /* == KB_MOD_ALT */
#define KBF_LWIN 0x08   /* == KB_MOD_WIN */
#define KBF_RSHIFT 0x10
#define KBF_RCTRL 0x20
#define KBF_RALT 0x40
#define KBF_RWIN 0x80
#define KBF_SHIFTS (KBF_LSHIFT | KBF_RSHIFT)
#define KBF_MOD_MASK 0xFF

// Flags the Full keyboard adds to the modifiers it hands the key slot
// (IN_KEY_MODS): the key goes down only, or up only. Without either the key
// is typed whole, as the Compact keyboard does.
#define KBF_FLAG_DOWN 0x10000
#define KBF_FLAG_UP 0x20000
// Native (the Host sheet and macros, xr_hostkeys.h): the key is tapped whole
// with these modifiers held round it, and the modifiers it brought go up
// after it. HOLD puts the KBF_ modifier bits in the mods down on the host and
// LET takes them up; both carry no key of their own.
#define KBF_FLAG_CHORD 0x40000
#define KBF_FLAG_HOLD 0x80000
#define KBF_FLAG_LET 0x100000
// Native (1.6.0, [vr] type_text): the code is a character, for the PC as text whatever its layout. DEAD: one that waits
// for the letter it goes on, as the accent keys of the French and German boards do.
#define KBF_FLAG_TEXT 0x200000
#define KBF_FLAG_DEAD 0x400000

#define KBF_KEY_COUNT 88  /* 87 keys and the layout key */

// The key maps (config.ini keyboard_keymap): what the keys say, and so which
// Windows layout the PC has to be on. Every key keeps the virtual key of the
// US keyboard's key in that place; the host's layout turns it into the
// character (Sunshine and Apollo send each as the US scan code), so only the
// labels change. The French and German boards also have a key beside the left
// Shift (VK_OEM_102, "<" and ">"): the Full keyboard grows it, at index
// KBF_ISO_KEY, and the left Shift is the shorter for it.
#define KB_MAP_QWERTY 0
#define KB_MAP_AZERTY 1
#define KB_MAP_QWERTZ 2
// Native (1.6.0): Windows' "Russian", "Ukrainian (Enhanced)" and "Korean". On a
// Korean PC the letters are the US ones and the PC's input method makes Hangul of
// them, so these keys only say which jamo each is; the keyboard grows a key for
// VK_HANGUL, which switches the input method between Hangul and English.
#define KB_MAP_RUSSIAN 3
#define KB_MAP_UKRAINIAN 4
#define KB_MAP_KOREAN 5
// "japanese": the Compact keyboard is a kana one with its own conversion (xr_kana.h),
// and types text. The Full one has the US keys.
#define KB_MAP_JAPANESE 6
#define KB_MAP_COUNT 7
#define KBF_VK_HANGUL 0x15
// Native (PLAN 3.11): the media keys row follows the 88, on every map: previous
// track, play/pause, next track, mute, volume down, volume up (xr_keys.h
// kbMedia*). Under them the ISO key, where a map has one, and the Hangul key
// (between Esc and F1) on Korean, where the ISO key's index has no key.
#define KBF_MEDIA_FIRST KBF_KEY_COUNT
#define KBF_MEDIA_COUNT 6
#define KBF_KEY_COUNT_ALL (KBF_KEY_COUNT + KBF_MEDIA_COUNT)
#define KBF_ISO_KEY KBF_KEY_COUNT_ALL
#define KBF_HANGUL_KEY (KBF_ISO_KEY + 1)
#define KBF_KEY_COUNT_MAX (KBF_KEY_COUNT_ALL + 2)

// What a key does
enum { KBF_NORMAL = 0, KBF_MOD, KBF_CAPS, KBF_LAYOUT };

typedef struct {
    const char* label;    // what it says unshifted; "@up" etc are drawn arrows
    const char* shifted;  // with Shift (or Caps, for a letter); NULL = same
    int vk;               // Windows virtual key; 0 for the layout key
    int ext;              // the scan code is extended (E0 prefix)
    int kind;             // KBF_NORMAL / KBF_MOD / KBF_CAPS / KBF_LAYOUT
    int modBit;           // KBF_ bit of a modifier key
    int letter;           // 1 for A..Z, which Caps shifts as well
    float x, y, w, h;     // in key units: 18.25 wide, 6.5 tall
} KbfKey;

#define KBF_UNITS_W 18.25f
#define KBF_UNITS_H 6.5f

const KbfKey* kbfKey(int index);
// The keys the Full keyboard has on a map: KBF_KEY_COUNT_ALL (the 88 and the
// media keys), the ISO key too on AZERTY, QWERTZ and Ukrainian, and on Korean up
// to the Hangul key. Out of range gives QWERTY.
int kbfKeyCountFor(int map);
// Whether the font has the Korean letters (ui_kb_hangul_start says so once at the
// start). Until then the Korean keyboard's keys say the US letters of their
// positions, as a Korean keyboard's do beside the jamo, and type the same.
void kbfSetHangulFont(int has);
int kbfHangulFont(void);
// The key's rectangle on the panel (0..1: x0, y0, x1, y1), or zeros for one the
// map does not have
void kbfKeyRect(int index, float r[4]);
void kbfKeyRectFor(int map, int index, float r[4]);
// The key code the panel's tables carry: KB_CODE_VK + vk, or KB_CODE_LAYOUT
int kbfKeyCode(int index);
// The key whose code is vk (a modifier by its own side), or -1
int kbfFindVk(int vk);
// The label to draw given the modifiers down (KBF_ mask) and Caps Lock
const char* kbfLabel(int index, int mods, int caps);
const char* kbfLabelFor(int map, int index, int mods, int caps);
// Native (1.6.0): the character that key says then, or 0: a key with a word on it, and all of them on the maps an input
// method on the PC reads (Korean, Japanese). *dead: it is a dead key on the board of that map
int kbfCharFor(int map, int index, int mods, int caps, int* dead);
int kbLabelChar(const char* label);
// The Moonlight modifier flags (MODIFIER_*) for a KBF_ mask
int kbfModifierByte(int mods);

typedef enum { KBF_EV_NONE = 0, KBF_EV_DOWN, KBF_EV_UP, KBF_EV_LAYOUT } KbfEventKind;

typedef struct {
    int kind;
    int vk;
    int ext;
    // KBF_ modifiers down at the time
    int mods;
} KbfEvent;

// What one source holds
typedef struct {
    int key;           // the key under its trigger, or -1
    int64_t pressNs;
    int64_t nextRepeatNs;
    int longDone;      // the hold already locked it
    int wasState;      // a modifier's state when it was pressed: 0 off, 1 one-shot, 2 locked
    int chorded;       // a modifier another source typed with while it was held
    int spent;         // the one-shot modifiers that went with this key
} KbfHold;

typedef struct KbFull {
    int oneshot;       // KBF_ bits lit for the next key
    int locked;        // KBF_ bits locked down
    int caps;          // Caps Lock as we believe the host has it
    KbfHold hold[KB_SOURCES];
    int64_t holdNs;
} KbFull;

#define KBF_HOLD_NS_DEFAULT 500000000LL
#define KBF_REPEAT_DELAY_NS 450000000LL
#define KBF_REPEAT_INTERVAL_NS 33333333LL

void kbfInit(KbFull* k);
void kbfSetHoldMs(KbFull* k, int ms);
// The modifiers down on the host: one-shot and locked
int kbfDownMods(const KbFull* k);
// The key a source holds, or -1
int kbfHeld(const KbFull* k, int src);
// Whether any source holds a key that is down on the host (a modifier is not one)
int kbfKeysDown(const KbFull* k);
// The one-shot modifiers that have gone with a key still down come up, so the
// next key goes without them. Returns 1 if there were any, and the caller sends
// the new down mask before that key.
int kbfDropSpent(KbFull* k);
// A press on a key by a source (0 to KB_SOURCES - 1), which has to have let go
// of its last one. Fills ev for a key going down or the layout key.
void kbfPress(KbFull* k, int key, int src, int64_t now, KbfEvent* ev);
// The source's trigger let go of its key. A key two sources hold comes up with
// the last of them.
void kbfRelease(KbFull* k, int src, int64_t now, KbfEvent* ev);
// The source went away with its key held: the key comes up, and a modifier goes
// with it rather than staying lit or locked by a press nobody finished
void kbfAway(KbFull* k, int src, int64_t now, KbfEvent* ev);
// Once a frame while the source holds a key: promotes a held modifier to
// locked, and repeats a held key
void kbfTick(KbFull* k, int src, int64_t now, KbfEvent* ev);
// Lets go of everything, a held key a call (ev): returns 1 while another is
// still down, to be called again. With the last one the one-shot and locked
// modifiers are cleared (the caller sends the new down mask). Caps stays: it is
// the host's.
int kbfReleaseAll(KbFull* k, KbfEvent* ev);

#endif
