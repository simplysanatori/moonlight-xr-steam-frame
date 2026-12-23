// Accented letters and repeating keys on the Compact keyboard. See xr_kbhold.h.
// GPLv3.
#include "xr_kbhold.h"

#include <string.h>

#include "xr_kbfull.h"

// Moonlight XR's list (KeyboardLayout.variants), in both cases
typedef struct {
    int letter;
    int forms[KB_ACCENT_MAX - 1];
} Accents;

static const Accents ACCENTS[] = {
    { 'a', { 0xE1, 0xE0, 0xE2, 0xE4, 0xE3, 0xE5, 0xE6, 0x105, 0x103 } },     // á à â ä ã å æ ą ă
    { 'c', { 0xE7, 0x107, 0x10D } },                                         // ç ć č
    { 'd', { 0x10F, 0x111, 0xF0 } },                                         // ď đ ð
    { 'e', { 0xE9, 0xE8, 0xEA, 0xEB, 0x119, 0x11B, 0x113 } },                // é è ê ë ę ě ē
    { 'g', { 0x11F } },                                                      // ğ
    { 'i', { 0xED, 0xEC, 0xEE, 0xEF, 0x131, 0x12B } },                       // í ì î ï ı ī
    { 'l', { 0x142, 0x13E } },                                               // ł ľ
    { 'n', { 0xF1, 0x144, 0x148 } },                                         // ñ ń ň
    { 'o', { 0xF3, 0xF2, 0xF4, 0xF6, 0xF5, 0xF8, 0x153, 0x151 } },           // ó ò ô ö õ ø œ ő
    { 'r', { 0x159, 0x155 } },                                               // ř ŕ
    { 's', { 0xDF, 0x15B, 0x161, 0x15F, 0x219 } },                           // ß ś š ş ș
    { 't', { 0x165, 0x163, 0x21B, 0xFE } },                                  // ť ţ ț þ
    { 'u', { 0xFA, 0xF9, 0xFB, 0xFC, 0x16F, 0x171, 0x16B } },                // ú ù û ü ů ű ū
    { 'y', { 0xFD, 0xFF } },                                                 // ý ÿ
    { 'z', { 0x17A, 0x17C, 0x17E } },                                        // ź ż ž
};

// The capital of one of the forms above
static int capital(int c) {
    switch (c) {
        case 0xDF: return 0x1E9E;    // ß
        case 0xFF: return 0x178;     // ÿ
        case 0x131: return 0x130;    // ı: the capital a Turkish i has, which I is not
        default: break;
    }
    if (c < 0x100) {
        return c - 0x20;
    }
    // Latin Extended pairs them: the small letter is the odd one, but for the
    // two runs (Ĺ to Ň, Ź to Ž) where it is the even one
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) {
        return c % 2 == 0 ? c - 1 : c;
    }
    return c % 2 != 0 ? c - 1 : c;
}

int kbAccents(int letter, int out[KB_ACCENT_MAX]) {
    int upper = letter >= 'A' && letter <= 'Z';
    int small = upper ? letter + 32 : letter;
    for (size_t i = 0; i < sizeof(ACCENTS) / sizeof(ACCENTS[0]); i++) {
        if (ACCENTS[i].letter != small) {
            continue;
        }
        int n = 0;
        out[n++] = letter;
        for (int f = 0; f < KB_ACCENT_MAX - 1 && ACCENTS[i].forms[f] != 0; f++) {
            out[n++] = upper ? capital(ACCENTS[i].forms[f]) : ACCENTS[i].forms[f];
        }
        return n;
    }
    return 0;
}

int kbAccentFirst(int key, int count) {
    // The letter rows under the number row: 10 keys, 9, then Shift and 7 letters
    int column = key < 20 ? key - 10 : key < 29 ? key - 20 : key - 28;
    if (column > KB_ACCENT_MAX - count) {
        column = KB_ACCENT_MAX - count;
    }
    return column < 0 ? 0 : column;
}

int kbRepeats(int code) {
    if (code == 8 || code == 32) {
        return 1;
    }
    int vk = code - KB_CODE_VK;
    // PgUp PgDn End Home Left Up Right Down, Delete
    return (vk >= 0x21 && vk <= 0x28) || vk == 0x2E;
}

void kbHoldInit(KbHold* k) {
    memset(k, 0, sizeof(*k));
    k->rowSrc = -1;
}

int kbHoldLetter(KbHold* k, int src, int key, int code, int letter, int64_t now) {
    int forms[KB_ACCENT_MAX];
    if (kbAccents(letter, forms) == 0) {
        return 0;
    }
    k->code = code;
    k->letter = letter;
    k->key = key;
    k->src = src;
    k->sinceNs = now;
    return 1;
}

int kbHoldFlush(KbHold* k) {
    int code = k->code;
    k->code = 0;
    return code;
}

// The code of the form on a key of the number row, or 0
static int formAt(const KbHold* k, int key) {
    int forms[KB_ACCENT_MAX];
    int at = key - k->rowFirst;
    if (k->row == 0 || key < 0 || key >= KB_ACCENT_MAX || at < 0 || at >= kbAccents(k->row, forms)) {
        return 0;
    }
    // The letter itself is its key, so a game or a shortcut has it as ever
    return at == 0 ? k->rowCode : forms[at];
}

int kbHoldTick(KbHold* k, int src, int down, int at, int64_t now) {
    if (k->code != 0 && k->src == src) {
        if (!down) {
            return kbHoldFlush(k);
        }
        if (now - k->sinceNs >= KBF_REPEAT_DELAY_NS) {
            int forms[KB_ACCENT_MAX];
            k->row = k->letter;
            k->rowCode = kbHoldFlush(k);
            k->rowFirst = kbAccentFirst(k->key, kbAccents(k->letter, forms));
            k->rowSrc = src;
        }
        return 0;
    }
    if (k->row != 0 && k->rowSrc == src && !down) {
        int code = formAt(k, at);
        k->rowSrc = -1;
        if (code != 0) {
            k->row = 0;
        }
        return code;
    }
    return 0;
}

int kbHoldBlank(const KbHold* k, int key) {
    return k->row != 0 && key >= 0 && key < KB_ACCENT_MAX && formAt(k, key) == 0;
}

int kbHoldPick(KbHold* k, int key, int code, int* type) {
    *type = 0;
    if (k->row == 0) {
        return 0;
    }
    *type = formAt(k, key);
    k->row = 0;
    k->rowSrc = -1;
    return *type != 0 || code == 8 || (key >= 0 && key < KB_ACCENT_MAX);
}

int kbRepeatStart(KbHold* k, int src, int code, int spent, int64_t now) {
    if (src < 0 || src >= KB_SOURCES || !kbRepeats(code)) {
        return 0;
    }
    k->rep[src].code = code;
    k->rep[src].spent = spent;
    k->rep[src].nextNs = now + KBF_REPEAT_DELAY_NS;
    return 1;
}

int kbRepeatTick(KbHold* k, int src, int64_t now) {
    if (k->rep[src].code == 0 || now < k->rep[src].nextNs) {
        return 0;
    }
    k->rep[src].nextNs = now - k->rep[src].nextNs > KBF_REPEAT_INTERVAL_NS
            ? now + KBF_REPEAT_INTERVAL_NS : k->rep[src].nextNs + KBF_REPEAT_INTERVAL_NS;
    return k->rep[src].code;
}

int kbRepeatStop(KbHold* k, int src) {
    int spent = k->rep[src].spent;
    k->rep[src].code = 0;
    k->rep[src].spent = 0;
    return spent;
}

int kbRepeatDropSpent(KbHold* k) {
    int spent = 0;
    for (int s = 0; s < KB_SOURCES; s++) {
        spent |= k->rep[s].spent;
        k->rep[s].spent = 0;
    }
    return spent;
}
