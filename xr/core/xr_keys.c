// The keyboard's sheets and its held modifiers. See xr_keys.h.
#include "xr_keys.h"

#include <string.h>

#include "xr_kbfull.h"

int kbModifierBit(int code) {
    switch (code) {
        case KB_CODE_CTRL:
            return KB_MOD_CTRL;
        case KB_CODE_ALT:
            return KB_MOD_ALT;
        case KB_CODE_WIN:
            return KB_MOD_WIN;
        default:
            return 0;
    }
}

// ---- the media keys row ----------------------------------------------------------------

static const int MEDIA_VK[KB_MEDIA_KEYS] = { 0xB1, 0xB3, 0xB0, 0xAD, 0xAE, 0xAF };

// Where the row sits, in rows of the panel: under the main block, with the
// gap the main block's rows have and the bottom margin they have
#define MEDIA_TOP_PX 438.0f
#define MEDIA_H_PX 60.0f
#define MEDIA_PAD_U 0.012f
#define MEDIA_GAP_U 0.005f

int kbMediaVk(int i) {
    return i >= 0 && i < KB_MEDIA_KEYS ? MEDIA_VK[i] : 0;
}

int kbMediaCode(int i) {
    return i >= 0 && i < KB_MEDIA_KEYS ? KB_CODE_VK + MEDIA_VK[i] : 0;
}

int kbMediaIndex(int code) {
    for (int i = 0; i < KB_MEDIA_KEYS; i++) {
        if (code == KB_CODE_VK + MEDIA_VK[i]) {
            return i;
        }
    }
    return -1;
}

void kbMediaRect(int i, float r[4]) {
    if (i < 0 || i >= KB_MEDIA_KEYS) {
        r[0] = r[1] = r[2] = r[3] = 0.0f;
        return;
    }
    float w = (1.0f - 2.0f * MEDIA_PAD_U) / (float)KB_MEDIA_KEYS;
    r[0] = MEDIA_PAD_U + (float)i * w + MEDIA_GAP_U * 0.5f;
    r[1] = MEDIA_TOP_PX / (float)KB_TEX_H;
    r[2] = MEDIA_PAD_U + (float)(i + 1) * w - MEDIA_GAP_U * 0.5f;
    r[3] = (MEDIA_TOP_PX + MEDIA_H_PX) / (float)KB_TEX_H;
}

float kbMainV(float v) {
    return v * (float)KB_MAIN_TEX_H / (float)KB_TEX_H;
}

// ---- sticky modifiers ------------------------------------------------------------------------

void kbStickyInit(KbSticky* s) {
    memset(s, 0, sizeof(*s));
}

int kbStickyBit(int code) {
    switch (code) {
        case KB_CODE_CTRL:
            return KB_MOD_CTRL;
        case KB_CODE_ALT:
            return KB_MOD_ALT;
        case KB_CODE_WIN:
            return KB_MOD_WIN;
        case KB_CODE_SHIFT:
            return KB_STICKY_SHIFT;
        default:
            return 0;
    }
}

static void unlockHold(KbSticky* s, KbStickyHold* h) {
    if (h->locked) {
        s->locked &= ~h->bit;
        h->locked = 0;
    }
}

int kbStickyPress(KbSticky* s, int src, int code, long long nowNs) {
    static const KbStickyHold none;
    int bit = kbStickyBit(code);
    if (src < 0 || src >= KB_SOURCES) {
        return 0;
    }
    s->hold[src] = none;
    for (int i = 0; i < KB_SOURCES; i++) {
        KbStickyHold* h = &s->hold[i];
        if (bit == 0 && code > 0 && h->bit != 0) {
            // Typed with it held: held like a real one, whether or not the
            // hold had got as far as the lock
            h->chorded = 1;
            unlockHold(s, h);
        }
        else if (bit != 0 && h->bit == bit) {
            *h = none;   // the same key again, which this press has
        }
    }
    if (bit == 0) {
        return 0;
    }
    if (s->locked & bit) {
        s->locked &= ~bit;
        return 1;
    }
    s->hold[src].bit = bit;
    s->hold[src].startNs = nowNs;
    return 0;
}

int kbStickyDouble(KbSticky* s, int src, int code, int unlocked, long long nowNs) {
    static const KbStickyHold none;
    if (code != KB_CODE_SHIFT || unlocked || src < 0 || src >= KB_SOURCES) {
        s->shiftNs = 0;
        return 0;
    }
    if (s->shiftNs == 0 || nowNs - s->shiftNs >= KB_DOUBLE_TAP_NS) {
        s->shiftNs = nowNs;
        return 0;
    }
    s->shiftNs = 0;
    s->locked |= KB_STICKY_SHIFT;
    s->hold[src] = none;
    return 1;
}

void kbStickyAway(KbSticky* s, int src) {
    if (src >= 0 && src < KB_SOURCES && s->hold[src].bit != 0) {
        s->hold[src].chorded = 1;
        unlockHold(s, &s->hold[src]);
    }
}

int kbStickyTick(KbSticky* s, int src, int down, long long nowNs, long long holdNs, int* up) {
    *up = 0;
    if (src < 0 || src >= KB_SOURCES || s->hold[src].bit == 0) {
        return 0;
    }
    KbStickyHold* h = &s->hold[src];
    if (!down) {
        if (h->chorded) {
            *up = h->bit;
        }
        h->bit = 0;
        h->locked = 0;
        h->chorded = 0;
        return 0;
    }
    if (h->locked || h->chorded || nowNs - h->startNs < holdNs) {
        return 0;
    }
    h->locked = 1;
    s->locked |= h->bit;
    return h->bit;
}

// What stays lit through a key: locked, or held while another source types
static int stickyHeld(const KbSticky* s) {
    int bits = s->locked;
    for (int i = 0; i < KB_SOURCES; i++) {
        bits |= s->hold[i].chorded ? s->hold[i].bit : 0;
    }
    return bits;
}

int kbStickyMods(const KbSticky* s, int mods) {
    return mods | (stickyHeld(s) & ~KB_STICKY_SHIFT);
}

int kbStickySheet(const KbSticky* s, int sheet) {
    if ((stickyHeld(s) & KB_STICKY_SHIFT) && sheet == KB_STATE_LOWER) {
        return KB_STATE_UPPER;
    }
    return sheet;
}

int kbTypesText(int typeText, int accentKeys, int keymap, int gameMouse) {
    return typeText && !gameMouse && !(accentKeys && keymap == KB_MAP_QWERTY);
}

KbPress kbPress(int sheet, int mods, int code) {
    KbPress p;
    p.sheet = sheet;
    p.mods = mods;
    p.code = -1;
    p.codeMods = 0;
    p.hide = 0;

    int bit = kbModifierBit(code);
    if (bit != 0) {
        p.mods = mods ^ bit;
    }
    else if (code == KB_CODE_SHIFT) {
        // Shift off the symbols page goes to the capitals rather than back
        // where it came from
        p.sheet = sheet == KB_STATE_UPPER ? KB_STATE_LOWER : KB_STATE_UPPER;
    }
    else if (code == KB_CODE_SYMBOLS) {
        // The ABC key on the symbols and the Fn sheet, ?123 on the letters
        p.sheet = sheet == KB_STATE_SYMBOLS || sheet == KB_STATE_FN ? KB_STATE_LOWER
                                                                    : KB_STATE_SYMBOLS;
    }
    else if (code == KB_CODE_FN) {
        // Fn on the symbols, and ?123 in the same place on the Fn sheet
        p.sheet = sheet == KB_STATE_FN ? KB_STATE_SYMBOLS : KB_STATE_FN;
    }
    else if (code == KB_CODE_HIDE) {
        p.hide = 1;
        p.mods = 0;
    }
    else if (code > 0) {
        p.code = code;
        p.codeMods = mods;
        p.mods = 0;
        // Shift is one shot over the letters, the way a phone keyboard
        // behaves, and sticky over the punctuation row above them
        if (sheet == KB_STATE_UPPER && ((code >= 'A' && code <= 'Z') || code >= KB_CODE_SVKL)) {
            p.sheet = KB_STATE_LOWER;
        }
    }
    return p;
}
