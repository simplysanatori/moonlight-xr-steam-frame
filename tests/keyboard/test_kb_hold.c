// Moonlight XR Native, tests/keyboard: what holding a key does on the Compact keyboard (xr_kbhold.h):
// which letters have accented forms and their capitals, that a letter is typed once whichever way it
// ends, the forms on the number row and how one is picked, and the keys that repeat. Every form has a
// glyph in the bundled font. GPLv3.
#include <string.h>

#include "check.h"
#include "text.h"
#include "xr_kbfull.h"
#include "xr_kbhold.h"

#define MS 1000000LL
#define E_KEY 12   // Q W E: the third key of the row under the number row

static void utf8(int letter, char* out) {
    int f[KB_ACCENT_MAX], n = kbAccents(letter, f);
    out[0] = 0;
    for (int i = 0; i < n; i++) {
        char c[5] = "";
        c[ui_utf8_encode((uint32_t)f[i], c)] = 0;
        strcat(out, c);
    }
}

static void testForms(void) {
    static const struct { char letter; const char *low, *up; } WANT[] = {
        { 'a', "aáàâäãåæąă", "AÁÀÂÄÃÅÆĄĂ" }, { 'c', "cçćč", "CÇĆČ" }, { 'd', "dďđð", "DĎĐÐ" },
        { 'e', "eéèêëęěē", "EÉÈÊËĘĚĒ" }, { 'g', "gğ", "GĞ" }, { 'i', "iíìîïıī", "IÍÌÎÏİĪ" },
        { 'l', "lłľ", "LŁĽ" }, { 'n', "nñńň", "NÑŃŇ" }, { 'o', "oóòôöõøœő", "OÓÒÔÖÕØŒŐ" },
        { 'r', "rřŕ", "RŘŔ" }, { 's', "sßśšşș", "SẞŚŠŞȘ" }, { 't', "tťţțþ", "TŤŢȚÞ" },
        { 'u', "uúùûüůűū", "UÚÙÛÜŮŰŪ" }, { 'y', "yýÿ", "YÝŸ" }, { 'z', "zźżž", "ZŹŻŽ" },
    };
    UiFont* font = ui_font_open(MLXR_ASSETS_DIR "/fonts/NotoSans-Regular.ttf", NULL);
    CHECK(font != NULL);
    int with = 0, f[KB_ACCENT_MAX];
    for (int c = 0; c < 0x500; c++) with += kbAccents(c, f) > 0;
    CHECK(with == 2 * (int)(sizeof WANT / sizeof WANT[0]));   // no digit, sign or other letter waits
    for (size_t i = 0; i < sizeof WANT / sizeof WANT[0]; i++) {
        char got[64];
        utf8(WANT[i].letter, got);
        CHECK(strcmp(got, WANT[i].low) == 0);
        utf8(WANT[i].letter - 32, got);
        CHECK(strcmp(got, WANT[i].up) == 0);
        if (strcmp(got, WANT[i].up)) fprintf(stderr, "%s, not %s\n", got, WANT[i].up);
        CHECK(ui_font_covers(font, UI_WEIGHT_REGULAR, WANT[i].low, NULL)
              && ui_font_covers(font, UI_WEIGHT_REGULAR, WANT[i].up, NULL));
    }
    ui_font_close(font);
    // Above the letter, and all on the row
    CHECK(kbAccentFirst(E_KEY, 8) == 2 && kbAccentFirst(18, 9) == 1 && kbAccentFirst(20, 10) == 0);
    CHECK(kbAccentFirst(28, 3) == 7);
    for (int key = 10; key < 37; key++)
        for (int n = 1; n <= KB_ACCENT_MAX; n++) CHECK(kbAccentFirst(key, n) >= 0 && kbAccentFirst(key, n) + n <= KB_ACCENT_MAX);
}

// Typed once: at the trigger's release, or with the next press, never by the clock
static void testLetter(void) {
    KbHold k;
    kbHoldInit(&k);
    CHECK(!kbHoldLetter(&k, 0, 11, 'w', 'w', 0) && kbHoldFlush(&k) == 0);
    CHECK(kbHoldLetter(&k, 0, E_KEY, 'e', 'e', 0));
    CHECK(kbHoldTick(&k, 0, 1, E_KEY, 100 * MS) == 0 && kbHoldTick(&k, 1, 0, -1, 100 * MS) == 0);
    CHECK(kbHoldTick(&k, 0, 0, E_KEY, 110 * MS) == 'e');
    CHECK(kbHoldTick(&k, 0, 0, E_KEY, 120 * MS) == 0 && k.row == 0);
    CHECK(kbHoldLetter(&k, 0, E_KEY, 'e', 'e', 0));
    CHECK(kbHoldFlush(&k) == 'e' && kbHoldFlush(&k) == 0);
    CHECK(kbHoldTick(&k, 0, 1, E_KEY, 900 * MS) == 0 && k.row == 0);   // typed already: still held, no forms
    CHECK(kbHoldTick(&k, 0, 0, E_KEY, 950 * MS) == 0);
}

static void openE(KbHold* k, int src) {
    kbHoldInit(k);
    kbHoldLetter(k, src, E_KEY, 'e', 'e', 0);
    CHECK(kbHoldTick(k, src, 1, E_KEY, KBF_REPEAT_DELAY_NS - 1) == 0 && k->row == 0);
    CHECK(kbHoldTick(k, src, 1, E_KEY, KBF_REPEAT_DELAY_NS) == 0 && k->row == 'e' && k->rowFirst == 2);
    CHECK(kbHoldTick(k, src, 1, E_KEY, 5000 * MS) == 0);               // no repeat, and nothing typed
}

static void testRow(void) {
    KbHold k;
    int type;
    // Slid to a form and let go
    openE(&k, 1);
    CHECK(kbHoldBlank(&k, 0) && kbHoldBlank(&k, 1) && !kbHoldBlank(&k, 2) && !kbHoldBlank(&k, 9) && !kbHoldBlank(&k, E_KEY));
    CHECK(kbHoldTick(&k, 0, 0, 3, 5000 * MS) == 0);                    // the other hand's ray is nobody's pick
    CHECK(kbHoldTick(&k, 1, 0, 3, 5000 * MS) == 0xE9 && k.row == 0);
    // Let go on the letter: the row stays, and a press picks. The first is the letter's own key
    openE(&k, 0);
    CHECK(kbHoldTick(&k, 0, 0, E_KEY, 600 * MS) == 0 && k.row == 'e');
    CHECK(kbHoldTick(&k, 0, 0, 3, 700 * MS) == 0 && k.row == 'e');     // only a press now
    CHECK(kbHoldPick(&k, 4, '5', &type) && type == 0xE8 && k.row == 0);
    openE(&k, 0);
    k.rowCode = 'q';                                                   // as on AZERTY, where the A is that key
    CHECK(kbHoldPick(&k, 2, '3', &type) && type == 'q');
    // Backspace puts the row away and takes nothing out; any other key goes on to type
    openE(&k, 0);
    CHECK(kbHoldPick(&k, 37, 8, &type) && type == 0 && k.row == 0);
    openE(&k, 0);
    CHECK(!kbHoldPick(&k, 11, 'w', &type) && type == 0 && k.row == 0);
    CHECK(!kbHoldPick(&k, 3, '4', &type));                             // no row: the digit
}

static void testRepeat(void) {
    KbHold k;
    kbHoldInit(&k);
    int n = 0;
    static const int YES[] = { 8, 32, KB_CODE_VK + 0x2E, KB_CODE_VK + 0x21, KB_CODE_VK + 0x22, KB_CODE_VK + 0x23,
                               KB_CODE_VK + 0x24, KB_CODE_VK + 0x25, KB_CODE_VK + 0x26, KB_CODE_VK + 0x27, KB_CODE_VK + 0x28 };
    for (int c = -9; c < KB_CODE_SVKL + 256; c++) n += kbRepeats(c);
    CHECK(n == (int)(sizeof YES / sizeof YES[0]));
    for (size_t i = 0; i < sizeof YES / sizeof YES[0]; i++) CHECK(kbRepeats(YES[i]));
    CHECK(!kbRepeatStart(&k, 0, 'e', 0, 0) && !kbRepeatStart(&k, 0, 13, 0, 0));
    CHECK(kbRepeatStart(&k, 0, 8, KB_MOD_CTRL, 0));
    CHECK(kbRepeatTick(&k, 0, KBF_REPEAT_DELAY_NS - 1) == 0);
    n = 0;
    for (int64_t t = KBF_REPEAT_DELAY_NS; t < KBF_REPEAT_DELAY_NS + 1000 * MS; t += 7 * MS) n += kbRepeatTick(&k, 0, t) == 8;
    CHECK(n >= 29 && n <= 31);
    CHECK(kbRepeatTick(&k, 1, 9000 * MS) == 0);
    CHECK(kbRepeatStop(&k, 0) == KB_MOD_CTRL && kbRepeatStop(&k, 0) == 0 && kbRepeatTick(&k, 0, 9000 * MS) == 0);
    // The modifier drops for the next key, while this one goes on
    kbRepeatStart(&k, 0, 8, KB_MOD_CTRL, 0);
    CHECK(kbRepeatDropSpent(&k) == KB_MOD_CTRL && kbRepeatDropSpent(&k) == 0);
    CHECK(kbRepeatTick(&k, 0, 500 * MS) == 8 && kbRepeatStop(&k, 0) == 0);
}

int main(void) {
    testForms();
    testLetter();
    testRow();
    testRepeat();
    return checksDone("kb hold");
}
