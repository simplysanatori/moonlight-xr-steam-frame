// Moonlight XR Native: VrKeyboard.java in C (see vr_keyboard.h). GPLv3.
#include "vr_keyboard.h"

#include <Limelight.h>
#include <stdio.h>
#include <string.h>

#include "xr_kbfull.h"
#include "xr_shared.h"

#define VK_SHIFT 0x10
#define VK_CAPITAL 0x14

// In the order they go down, and come back up the other way
#define MOD_COUNT 8
static const int MOD_BITS[MOD_COUNT] = { KBF_LSHIFT, KBF_LCTRL, KBF_LALT, KBF_LWIN,
                                         KBF_RSHIFT, KBF_RCTRL, KBF_RALT, KBF_RWIN };
static const short MOD_KEYS[MOD_COUNT] = { 0xA0, 0xA2, 0xA4, 0x5B, 0xA1, 0xA3, 0xA5, 0x5C };

// The KBF_ bits as moonlight-common-c's modifier byte
static char modifierByte(int mods) {
    char m = 0;
    int b = kbfModifierByte(mods);
    if (b & 0x01) m |= MODIFIER_SHIFT;
    if (b & 0x02) m |= MODIFIER_CTRL;
    if (b & 0x04) m |= MODIFIER_ALT;
    if (b & 0x08) m |= MODIFIER_META;
    return m;
}

void vrkb_init(VrKeyboard* k, VrKeyboardSink sink) {
    k->sink = sink;
    k->held = 0;
    k->heldKey = 0;
    memset(k->under, 0, sizeof(k->under));
    k->compose = k->single = 0;
    k->dead = k->texts = 0;
}

// A key is up: the last one before it still down, under[0], is the held one again
static void letKey(VrKeyboard* k, int vk) {
    int all[VRKB_UNDER + 1] = { k->heldKey };
    int out[VRKB_UNDER + 1] = { 0 };
    memcpy(all + 1, k->under, sizeof(k->under));
    for (int i = 0, n = 0; i <= VRKB_UNDER; i++) {
        if (all[i] != 0 && all[i] != vk) out[n++] = all[i];
    }
    k->heldKey = out[0];
    memcpy(k->under, out + 1, sizeof(k->under));
}

// A key goes down over the ones that are. More than there are sources to hold
// means an up was lost, so the oldest is let go
static void holdKey(VrKeyboard* k, int vk, char modifiers) {
    letKey(k, vk);
    int oldest = k->under[VRKB_UNDER - 1];
    if (oldest != 0) {
        k->sink.key(k->sink.user, (short)oldest, KEY_ACTION_UP, modifiers);
    }
    memmove(k->under + 1, k->under, sizeof(k->under) - sizeof(k->under[0]));
    k->under[0] = k->heldKey;
    k->heldKey = vk;
}

static void press(VrKeyboard* k, short keyCode, char modifiers) {
    k->sink.key(k->sink.user, keyCode, KEY_ACTION_DOWN, modifiers);
    k->sink.key(k->sink.user, keyCode, KEY_ACTION_UP, modifiers);
}

short vrkb_punctuation_key(int code) {
    switch (code) {
        case ';': return 0xBA;
        case '=': return 0xBB;
        case ',': return 0xBC;
        case '-': return 0xBD;
        case '.': return 0xBE;
        case '/': return 0xBF;
        case '`': return 0xC0;
        case '[': return 0xDB;
        case '\\': return 0xDC;
        case ']': return 0xDD;
        case '\'': return 0xDE;
        default: return 0;
    }
}

void vrkb_hold(VrKeyboard* k, int mods) {
    mods &= KBF_MOD_MASK;
    for (int i = 0; i < MOD_COUNT; i++) {
        int bit = MOD_BITS[i];
        if ((mods & bit) && !(k->held & bit)) {
            k->held |= bit;
            k->sink.key(k->sink.user, MOD_KEYS[i], KEY_ACTION_DOWN, modifierByte(k->held));
        }
    }
    for (int i = MOD_COUNT - 1; i >= 0; i--) {
        int bit = MOD_BITS[i];
        if (!(mods & bit) && (k->held & bit)) {
            k->held &= ~bit;
            k->sink.key(k->sink.user, MOD_KEYS[i], KEY_ACTION_UP, modifierByte(k->held));
        }
    }
}

void vrkb_release_all(VrKeyboard* k) {
    k->dead = 0;
    while (k->heldKey != 0) {
        int vk = k->heldKey;
        k->sink.key(k->sink.user, (short)vk, KEY_ACTION_UP, modifierByte(k->held));
        letKey(k, vk);
    }
    vrkb_hold(k, 0);
}

static int encodeUtf8(int cp, char out[5]) {
    int n = 0;
    if (cp < 0x80) {
        out[n++] = (char)cp;
    }
    else if (cp < 0x800) {
        out[n++] = (char)(0xC0 | (cp >> 6));
        out[n++] = (char)(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000) {
        out[n++] = (char)(0xE0 | (cp >> 12));
        out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[n++] = (char)(0x80 | (cp & 0x3F));
    }
    else {
        out[n++] = (char)(0xF0 | (cp >> 18));
        out[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[n++] = (char)(0x80 | (cp & 0x3F));
    }
    out[n] = '\0';
    return n;
}

// A key with Shift held round it, as the host's layout reads the capital
// from the Shift and the key. Shift is named in the modifier as well, so
// hosts that read either one see it.
static void pressShifted(VrKeyboard* k, short vk, char modifiers) {
    k->sink.key(k->sink.user, VK_SHIFT, KEY_ACTION_DOWN, modifiers);
    press(k, vk, (char)(modifiers | MODIFIER_SHIFT));
    k->sink.key(k->sink.user, VK_SHIFT, KEY_ACTION_UP, modifiers);
}

// ---- native (lane hosttext-160): [vr] accent_keys = compose ----
//
// A Linux host turns a text event into Ctrl+Shift+U and hex digits, which most apps there do not take. The Compose
// key does work in them, so every accented letter xr_kbhold.c offers has its two keys here, from the X.Org Compose
// file. They are typed after Shift+Caps Lock, which is Compose on Omarchy and with the XKB option compose:caps.

// The two keys are the small letter's; the capital has its letters as capitals
typedef struct {
    int small, capital;
    char keys[3];
} ComposeKeys;

static const ComposeKeys COMPOSE[] = {
    { 0xE1, 0xC1, "'a" }, { 0xE0, 0xC0, "`a" }, { 0xE2, 0xC2, "^a" }, { 0xE4, 0xC4, "\"a" },
    { 0xE3, 0xC3, "~a" }, { 0xE5, 0xC5, "*a" }, { 0xE6, 0xC6, "ae" }, { 0x105, 0x104, ";a" },
    { 0x103, 0x102, "a(" }, { 0xE7, 0xC7, ",c" }, { 0x107, 0x106, "'c" }, { 0x10D, 0x10C, "<c" },
    { 0x10F, 0x10E, "<d" }, { 0x111, 0x110, "/d" }, { 0xF0, 0xD0, "dh" }, { 0xE9, 0xC9, "'e" },
    { 0xE8, 0xC8, "`e" }, { 0xEA, 0xCA, "^e" }, { 0xEB, 0xCB, "\"e" }, { 0x119, 0x118, ";e" },
    { 0x11B, 0x11A, "<e" }, { 0x113, 0x112, "-e" }, { 0x11F, 0x11E, "g(" }, { 0xED, 0xCD, "'i" },
    { 0xEC, 0xCC, "`i" }, { 0xEE, 0xCE, "^i" }, { 0xEF, 0xCF, "\"i" }, { 0x131, 0x130, ".i" },
    { 0x12B, 0x12A, "-i" }, { 0x142, 0x141, "/l" }, { 0x13E, 0x13D, "<l" }, { 0xF1, 0xD1, "~n" },
    { 0x144, 0x143, "'n" }, { 0x148, 0x147, "<n" }, { 0xF3, 0xD3, "'o" }, { 0xF2, 0xD2, "`o" },
    { 0xF4, 0xD4, "^o" }, { 0xF6, 0xD6, "\"o" }, { 0xF5, 0xD5, "~o" }, { 0xF8, 0xD8, "/o" },
    { 0x153, 0x152, "oe" }, { 0x151, 0x150, "=o" }, { 0x159, 0x158, "<r" }, { 0x155, 0x154, "'r" },
    { 0xDF, 0x1E9E, "ss" }, { 0x15B, 0x15A, "'s" }, { 0x161, 0x160, "<s" }, { 0x15F, 0x15E, ",s" },
    { 0x219, 0x218, ";s" }, { 0x165, 0x164, "<t" }, { 0x163, 0x162, ",t" }, { 0x21B, 0x21A, ";t" },
    { 0xFE, 0xDE, "th" }, { 0xFA, 0xDA, "'u" }, { 0xF9, 0xD9, "`u" }, { 0xFB, 0xDB, "^u" },
    { 0xFC, 0xDC, "\"u" }, { 0x16F, 0x16E, "*u" }, { 0x171, 0x170, "=u" }, { 0x16B, 0x16A, "-u" },
    { 0xFD, 0xDD, "'y" }, { 0xFF, 0x178, "\"y" }, { 0x17A, 0x179, "'z" }, { 0x17C, 0x17B, ".z" },
    { 0x17E, 0x17D, "<z" },
};

int vrkb_compose_keys(int code, char out[3]) {
    for (size_t i = 0; i < sizeof(COMPOSE) / sizeof(COMPOSE[0]); i++) {
        if (COMPOSE[i].small != code && COMPOSE[i].capital != code) {
            continue;
        }
        for (int c = 0; c < 3; c++) {
            char key = COMPOSE[i].keys[c];
            out[c] = COMPOSE[i].capital == code && key >= 'a' && key <= 'z' ? (char)(key - 32) : key;
        }
        return 1;
    }
    return 0;
}

short vrkb_us_key(int code, int* shift) {
    static const char SHIFTED[] = "!@#$%^&*()_+{}|:\"~<>?";
    static const char PLAIN[] = "1234567890-=[]\\;'`,./";
    const char* at = code > ' ' && code < 0x7F ? strchr(SHIFTED, code) : NULL;
    *shift = at != NULL || (code >= 'A' && code <= 'Z');
    if (at != NULL) {
        code = PLAIN[at - SHIFTED];
    }
    if ((code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z')) {
        return (short)code;
    }
    return code >= 'a' && code <= 'z' ? (short)(code - 32) : vrkb_punctuation_key(code);
}

static int pressUs(VrKeyboard* k, int code) {
    int shift = 0;
    short vk = vrkb_us_key(code, &shift);
    if (vk == 0) {
        return 0;
    }
    if (shift) {
        pressShifted(k, vk, 0);
    }
    else {
        press(k, vk, 0);
    }
    return 1;
}

// Types the character as the keys of a US keyboard. Returns 0, with nothing sent, if it has none
static int typeKeys(VrKeyboard* k, int code) {
    char keys[3];
    if (!vrkb_compose_keys(code, keys)) {
        return pressUs(k, code);
    }
    pressShifted(k, VK_CAPITAL, 0);
    pressUs(k, keys[0]);
    pressUs(k, keys[1]);
    return 1;
}

// The bytes of the UTF-8 character at s (1 to 4) if all of it is there and well formed, else 0
static size_t utf8Length(const unsigned char* s, size_t left) {
    size_t n = s[0] < 0x80 ? 1 : (s[0] >> 5) == 0x6 ? 2 : (s[0] >> 4) == 0xE ? 3 : (s[0] >> 3) == 0x1E ? 4 : 0;
    if (n == 0 || n > left) {
        return 0;
    }
    for (size_t i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            return 0;
        }
    }
    return n;
}

static int codePoint(const unsigned char* c, size_t n) {
    int cp = n == 1 ? c[0] : c[0] & (0xFF >> (n + 1));
    for (size_t i = 1; i < n; i++) {
        cp = cp << 6 | (c[i] & 0x3F);
    }
    return cp;
}

size_t vrkb_type_text(VrKeyboard* k, const char* utf8, size_t maxBytes) {
    char chunk[VRKB_TEXT_CHUNK + 1];
    size_t have = 0, used = 0;
    if (utf8 == NULL) {
        return 0;
    }
    size_t total = strlen(utf8);
    // Native (1.6.0): Apollo and Vibepollo on Linux type the characters of one event as one code, so it is one
    // each, or its keys; of a long text neither, which common-c's input queue has no room for
    size_t count = 0;
    for (size_t i = 0; i < total && i < maxBytes; i++) {
        count += ((unsigned char)utf8[i] & 0xC0) != 0x80;
    }
    int single = k->single && count <= VRKB_SINGLE_MAX;
    int keys = single && k->compose && count <= VRKB_KEYS_MAX;
    while (used < total && used < maxBytes) {
        const unsigned char* c = (const unsigned char*)utf8 + used;
        size_t left = total - used;
        size_t n = utf8Length(c, left);
        if (n == 0) {
            used++;      // not UTF-8: left out
            continue;
        }
        if (used + n > maxBytes) {
            break;       // the next character does not fit
        }
        if (n == 1 && (c[0] == '\n' || c[0] == '\r' || c[0] == '\t')) {
            if (have > 0) {
                chunk[have] = '\0';
                k->sink.text(k->sink.user, chunk);
                have = 0;
            }
            used++;
            // CR LF is one line end: the LF is the Enter key
            if (c[0] == '\r' && left > 1 && c[1] == '\n') {
                continue;
            }
            press(k, c[0] == '\t' ? 0x09 : 0x0D, 0);
            continue;
        }
        if (n == 1 && c[0] < 0x20) {
            used++;      // another control character
            continue;
        }
        if (single) {
            memcpy(chunk, c, n);
            chunk[n] = '\0';
            used += n;
            if (n == 1 && c[0] == ' ') {
                press(k, 0x20, 0);
            }
            else if (!keys || k->held != 0 || !typeKeys(k, codePoint(c, n))) {
                k->sink.text(k->sink.user, chunk);
            }
            continue;
        }
        if (have + n > VRKB_TEXT_CHUNK) {
            chunk[have] = '\0';
            k->sink.text(k->sink.user, chunk);
            have = 0;
        }
        memcpy(chunk + have, c, n);
        have += n;
        used += n;
    }
    if (have > 0) {
        chunk[have] = '\0';
        k->sink.text(k->sink.user, chunk);
    }
    return used;
}

// ---- native (1.6.0): [vr] type_text, the keyboards' own characters as text ----

static void sendChar(VrKeyboard* k, int code) {
    char utf8[5];
    encodeUtf8(code, utf8);
    k->sink.text(k->sink.user, utf8);
}

// The letter with a dead key's accent on it, or 0 with none
static int accented(int dead, int letter) {
    char accent = dead == 0xA8 ? '"' : dead == 0xB4 ? '\'' : (char)dead;   // as COMPOSE has it
    int upper = letter >= 'A' && letter <= 'Z';
    for (size_t i = 0; i < sizeof(COMPOSE) / sizeof(COMPOSE[0]); i++) {
        if (COMPOSE[i].keys[0] == accent && COMPOSE[i].keys[1] == (upper ? letter + 32 : letter)) {
            return upper ? COMPOSE[i].capital : COMPOSE[i].small;
        }
    }
    return 0;
}

static void typeText(VrKeyboard* k, int code, int dead) {
    int waits = k->dead;
    k->texts = 1;
    k->dead = 0;
    if (waits == 0 && dead) {
        k->dead = code;
        return;
    }
    int one = waits != 0 && !dead ? accented(waits, code) : 0;
    if (waits != 0 && one == 0) {
        sendChar(k, waits);   // no letter for it: both, as Windows has them
    }
    sendChar(k, one != 0 ? one : code);
}

static int isDown(const VrKeyboard* k, int vk) {
    int down = k->heldKey == vk;
    for (int i = 0; i < VRKB_UNDER; i++) {
        down |= k->under[i] == vk;
    }
    return down;
}

void vrkb_type(VrKeyboard* k, int code, int mods) {
    int flags = mods & (KBF_FLAG_DOWN | KBF_FLAG_UP | KBF_FLAG_CHORD | KBF_FLAG_HOLD | KBF_FLAG_LET);
    if (mods & KBF_FLAG_TEXT) {
        typeText(k, code, (mods & KBF_FLAG_DEAD) != 0);
        return;
    }
    mods &= KBF_MOD_MASK;
    if (k->dead != 0 && !(flags & (KBF_FLAG_UP | KBF_FLAG_HOLD | KBF_FLAG_LET))) {
        int waits = k->dead, back = code == 8 || code == KB_CODE_VK + 8;
        k->dead = 0;
        if (!back) {
            sendChar(k, waits);
        }
        if (back || code == 32 || code == KB_CODE_VK + 32) {
            return;
        }
    }
    // Native (the Host sheet and macros): HOLD and LET change the modifiers
    // down on the host and nothing else; CHORD taps a key with modifiers round
    // it and lets go of the ones it brought, so nothing is left held
    if (flags & KBF_FLAG_HOLD) {
        vrkb_hold(k, k->held | mods);
        return;
    }
    if (flags & KBF_FLAG_LET) {
        vrkb_hold(k, k->held & ~mods);
        return;
    }
    if ((flags & KBF_FLAG_CHORD) && code >= KB_CODE_VK) {
        int before = k->held;
        vrkb_hold(k, before | mods);
        press(k, (short)(code - KB_CODE_VK), modifierByte(k->held));
        vrkb_hold(k, before);
        return;
    }
    if (flags != 0 && code >= KB_CODE_VK) {
        // The Full keyboard: one event of a key held like a real one
        short vk = (short)(code - KB_CODE_VK);
        if (flags & KBF_FLAG_UP) {
            if (k->texts && !isDown(k, vk)) {
                return;   // it went down as text
            }
            k->sink.key(k->sink.user, vk, KEY_ACTION_UP, modifierByte(mods));
            letKey(k, vk);
        } else {
            vrkb_hold(k, k->held | mods);
            // A key repeating is another down
            holdKey(k, vk, modifierByte(mods));
            k->sink.key(k->sink.user, vk, KEY_ACTION_DOWN, modifierByte(mods));
        }
        return;
    }
    vrkb_hold(k, k->held | mods);
    char modifiers = modifierByte(mods);
    if (code >= KB_CODE_SVKL) {
        pressShifted(k, (short)(code - KB_CODE_SVKL), modifiers);
    }
    else if (code >= KB_CODE_SVK) {
        pressShifted(k, (short)(code - KB_CODE_SVK), modifiers);
    }
    else if (code >= KB_CODE_VK) {
        press(k, (short)(code - KB_CODE_VK), modifiers);
    }
    else if (code == 8 || code == 9 || code == 13 || code == 32 || (code >= '0' && code <= '9')) {
        press(k, (short)code, modifiers);
    }
    else if (code >= 'a' && code <= 'z') {
        press(k, (short)(code - 32), modifiers);
    }
    else if (code >= 'A' && code <= 'Z') {
        pressShifted(k, (short)code, modifiers);
    }
    else if (mods != 0 && vrkb_punctuation_key(code) != 0) {
        // Text cannot carry a modifier, so Ctrl and the minus key go as the
        // key itself
        press(k, vrkb_punctuation_key(code), modifiers);
    }
    else if (code > 0) {
        // A modifier held on the host would change the keys
        if (k->compose && k->held == 0 && typeKeys(k, code)) {
            return;
        }
        char utf8[5];
        encodeUtf8(code, utf8);
        k->sink.text(k->sink.user, utf8);
    }
}
