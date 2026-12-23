// Moonlight XR Native (lane hosttext-160): [vr] accent_keys = compose (stream/vr_keyboard.c): every accented letter
// of the Compact keyboard and every ASCII symbol as the keys of a US keyboard. With libxkbcommon and the X.Org
// Compose file here (MLXR_TEST_XKB) the keys also go through a real keymap and that file, the way a Linux host's
// keyboard does, and have to come out as the character. GPLv3.
#include <Limelight.h>
#include <stdio.h>
#include <string.h>

#include "../../stream/vr_keyboard.h"
#include "../xrcore/check.h"
#include "xr_kbfull.h"
#include "xr_kbhold.h"

static char g_log[1024];
static struct { short vk; int down; } g_keys[64];
static int g_count, g_texts;

static void key(void* user, short code, char action, char mods) {
    (void)user;
    char b[48];
    snprintf(b, sizeof(b), "%s%x/%d ", action == KEY_ACTION_DOWN ? "+" : "-", (unsigned short)code, mods);
    strncat(g_log, b, sizeof(g_log) - strlen(g_log) - 1);
    if (g_count < 64) {
        g_keys[g_count].vk = code;
        g_keys[g_count++].down = action == KEY_ACTION_DOWN;
    }
}

static void text(void* user, const char* s) {
    (void)user;
    g_texts++;
    strncat(g_log, "t:", sizeof(g_log) - strlen(g_log) - 1);
    strncat(g_log, s, sizeof(g_log) - strlen(g_log) - 1);
}

static VrKeyboard g_kb;

static const char* type(int code, int mods) {
    g_log[0] = '\0';
    g_count = g_texts = 0;
    vrkb_type(&g_kb, code, mods);
    return g_log;
}

#ifdef MLXR_TEST_XKB
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

// The hosts' table (inputtino's keyboard.hpp), as far as these keys go
static int evdevKey(int vk) {
    static const char ROWS[3][11] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
    static const int FIRST[3] = { KEY_Q, KEY_A, KEY_Z };
    for (int r = 0; r < 3; r++) {
        const char* at = vk >= 'A' && vk <= 'Z' ? strchr(ROWS[r], vk) : NULL;
        if (at != NULL) return FIRST[r] + (int)(at - ROWS[r]);
    }
    if (vk >= '1' && vk <= '9') return KEY_1 + vk - '1';
    switch (vk) {
        case '0': return KEY_0;
        case 0x10: return KEY_LEFTSHIFT;
        case 0x14: return KEY_CAPSLOCK;
        case 0xBA: return KEY_SEMICOLON;
        case 0xBB: return KEY_EQUAL;
        case 0xBC: return KEY_COMMA;
        case 0xBD: return KEY_MINUS;
        case 0xBE: return KEY_DOT;
        case 0xBF: return KEY_SLASH;
        case 0xC0: return KEY_GRAVE;
        case 0xDB: return KEY_LEFTBRACE;
        case 0xDC: return KEY_BACKSLASH;
        case 0xDD: return KEY_RIGHTBRACE;
        case 0xDE: return KEY_APOSTROPHE;
        default: return 0;
    }
}

static struct xkb_state* g_state;
static struct xkb_compose_state* g_compose;

// What an app has after the keys in g_keys
static void typed(char* out, size_t size) {
    out[0] = '\0';
    for (int i = 0; i < g_count; i++) {
        int ev = evdevKey((unsigned short)g_keys[i].vk);
        CHECK(ev != 0);
        if (g_keys[i].down) {
            char one[16] = "";
            xkb_keysym_t sym = xkb_state_key_get_one_sym(g_state, (xkb_keycode_t)ev + 8);
            // Shift is not part of a sequence, and leaves the last status standing
            enum xkb_compose_feed_result fed = xkb_compose_state_feed(g_compose, sym);
            enum xkb_compose_status st = fed == XKB_COMPOSE_FEED_ACCEPTED ? xkb_compose_state_get_status(g_compose)
                                                                          : XKB_COMPOSE_COMPOSING;
            if (st == XKB_COMPOSE_COMPOSED) {
                xkb_compose_state_get_utf8(g_compose, one, sizeof(one));
            }
            else if (st == XKB_COMPOSE_CANCELLED) {
                snprintf(one, sizeof(one), "(cancelled)");
            }
            else if (st == XKB_COMPOSE_NOTHING) {
                xkb_state_key_get_utf8(g_state, (xkb_keycode_t)ev + 8, one, sizeof(one));
            }
            strncat(out, one, size - strlen(out) - 1);
        }
        xkb_state_update_key(g_state, (xkb_keycode_t)ev + 8, g_keys[i].down ? XKB_KEY_DOWN : XKB_KEY_UP);
    }
}

static int g_through;

static void comesOut(int code) {
    char want[8] = "", got[64];
    xkb_keysym_to_utf8(xkb_utf32_to_keysym((uint32_t)code), want, sizeof(want));
    type(code, 0);
    typed(got, sizeof(got));
    if (strcmp(got, want) != 0) {
        printf("U+%04X: want %s, got %s\n", (unsigned)code, want, got);
    }
    CHECK(strcmp(got, want) == 0);
    g_through++;
}

static void throughXkb(void) {
    struct xkb_context* x = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_rule_names names = { .rules = "evdev", .model = "pc105", .layout = "us", .options = "compose:caps" };
    struct xkb_keymap* map = x ? xkb_keymap_new_from_names(x, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
    struct xkb_compose_table* table = x ? xkb_compose_table_new_from_locale(x, "en_US.UTF-8", XKB_COMPOSE_COMPILE_NO_FLAGS) : NULL;
    if (map == NULL || table == NULL) {
        printf("no XKB data or Compose file here: the keymap part is skipped\n");
    }
    else {
        g_state = xkb_state_new(map);
        g_compose = xkb_compose_state_new(table, XKB_COMPOSE_STATE_NO_FLAGS);
        for (int l = 'a'; l <= 'z'; l++) {
            for (int up = 0; up < 2; up++) {
                int forms[KB_ACCENT_MAX];
                int n = kbAccents(up ? l - 32 : l, forms);
                for (int i = 1; i < n; i++) comesOut(forms[i]);
            }
        }
        for (int c = '!'; c <= '~'; c++) comesOut(c);
        CHECK(g_through == 2 * 65 + 94);
        CHECK(xkb_state_serialize_mods(g_state, XKB_STATE_MODS_EFFECTIVE) == 0);   // no lock left on
        xkb_compose_state_unref(g_compose);
        xkb_state_unref(g_state);
    }
    xkb_compose_table_unref(table);
    xkb_keymap_unref(map);
    xkb_context_unref(x);
}
#endif

int main(void) {
    VrKeyboardSink sink = { NULL, key, text };
    vrkb_init(&g_kb, sink);

    // text, the default: as ever
    CHECK(g_kb.compose == 0);
    CHECK(strcmp(type(0xE9, 0), "t:\xC3\xA9") == 0);
    CHECK(strcmp(type('.', 0), "t:.") == 0);

    // compose: Shift+Caps Lock, then the two keys
    g_kb.compose = 1;
    CHECK(strcmp(type(0xE9, 0), "+10/0 +14/1 -14/1 -10/0 +de/0 -de/0 +45/0 -45/0 ") == 0);
    CHECK(strcmp(type(0xDC, 0), "+10/0 +14/1 -14/1 -10/0 +10/0 +de/1 -de/1 -10/0 +10/0 +55/1 -55/1 -10/0 ") == 0);
    CHECK(strcmp(type('.', 0), "+be/0 -be/0 ") == 0);
    CHECK(strcmp(type('?', 0), "+10/0 +bf/1 -bf/1 -10/0 ") == 0);
    // letters, digits and keys go as they did
    CHECK(strcmp(type('a', 0), "+41/0 -41/0 ") == 0 && strcmp(type('7', 0), "+37/0 -37/0 ") == 0);
    CHECK(strcmp(type(KB_CODE_VK + 0xAD, 0), "+ad/0 -ad/0 ") == 0);
    // a character with no keys is still text, and so is one with a modifier held
    CHECK(strcmp(type(0x20AC, 0), "t:\xE2\x82\xAC") == 0);
    CHECK(strstr(type(0xE9, KBF_LCTRL), "t:\xC3\xA9") != NULL && g_texts == 1);
    vrkb_release_all(&g_kb);
    CHECK(strcmp(type(0xE9, 0), "+10/0 +14/1 -14/1 -10/0 +de/0 -de/0 +45/0 -45/0 ") == 0);
    // a pasted text stays text: a long one as keys would overflow common-c's input queue
    g_log[0] = '\0';
    CHECK(vrkb_type_text(&g_kb, "caf\xC3\xA9", 4096) == 5 && strcmp(g_log, "t:caf\xC3\xA9") == 0);

    // as with the setting on: a short one goes as keys, and one that is not in them a character at a time
    g_kb.single = 1;
    g_log[0] = '\0';
    vrkb_type_text(&g_kb, "a \xC3\xA9", 4096);
    CHECK(strcmp(g_log, "+41/0 -41/0 +20/0 -20/0 +10/0 +14/1 -14/1 -10/0 +de/0 -de/0 +45/0 -45/0 ") == 0);
    g_log[0] = '\0';
    vrkb_type_text(&g_kb, "\xE6\xBC\xA2\xE5\xAD\x97", 4096);
    CHECK(strcmp(g_log, "t:\xE6\xBC\xA2t:\xE5\xAD\x97") == 0);
    g_log[0] = '\0';
    vrkb_type_text(&g_kb, "eleven char", 4096);
    CHECK(strncmp(g_log, "t:e", 3) == 0 && strchr(g_log, '+') == strstr(g_log, "+20/0"));
    static char longText[VRKB_SINGLE_MAX + 2];
    memset(longText, 'x', VRKB_SINGLE_MAX + 1);
    g_log[0] = '\0';
    vrkb_type_text(&g_kb, longText, 4096);
    CHECK(strncmp(g_log, "t:xx", 4) == 0 && strchr(g_log, '+') == NULL);
    g_kb.single = 0;

    // every accented letter the keyboard offers has its keys, no two the same
    int seen = 0;
    char all[256][3];
    for (int l = 'A'; l <= 'z'; l++) {
        int forms[KB_ACCENT_MAX];
        int n = kbAccents(l, forms);
        for (int i = 1; i < n && seen < 256; i++) {
            CHECK(vrkb_compose_keys(forms[i], all[seen]) == 1 && strlen(all[seen]) == 2);
            for (int p = 0; p < seen; p++) CHECK(strcmp(all[p], all[seen]) != 0);
            seen++;
            type(forms[i], 0);
            CHECK(g_texts == 0 && g_count >= 8);
        }
    }
    CHECK(seen == 2 * 65);
    char none[3];
    CHECK(vrkb_compose_keys('e', none) == 0 && vrkb_compose_keys(0x20AC, none) == 0);
    int shift = 1;
    CHECK(vrkb_us_key(' ', &shift) == 0 && vrkb_us_key(0xE9, &shift) == 0 && shift == 0);

#ifdef MLXR_TEST_XKB
    throughXkb();
#endif
    return checksDone("vrkb_compose");
}
