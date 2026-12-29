// Moonlight XR Native, tests/m4: the on-screen keyboard's keys as host events
// (stream/vr_keyboard.c, VrKeyboard.java in C). GPLv3.
#include <Limelight.h>
#include <string.h>

#include "check.h"
#include "../../stream/vr_keyboard.h"
#include "xr_hostkeys.h"
#include "xr_kbfull.h"
#include "xr_keys.h"
#include "xr_shared.h"

static char g_log[2048];
static int g_down[256];   // the PC's keys

static void key(void* user, short code, char action, char mods) {
    (void)user;
    g_down[code & 0xFF] = action == KEY_ACTION_DOWN;
    char b[64];
    snprintf(b, sizeof(b), "%s%x/%d ", action == KEY_ACTION_DOWN ? "+" : "-", (unsigned short)code, mods);
    strncat(g_log, b, sizeof(g_log) - strlen(g_log) - 1);
}

static void text(void* user, const char* s) {
    (void)user;
    strncat(g_log, "t:", sizeof(g_log) - strlen(g_log) - 1);
    strncat(g_log, s, sizeof(g_log) - strlen(g_log) - 1);
    strncat(g_log, " ", sizeof(g_log) - strlen(g_log) - 1);
}

static const char* run(VrKeyboard* k, int code, int mods) {
    g_log[0] = '\0';
    vrkb_type(k, code, mods);
    return g_log;
}

int main(void) {
    VrKeyboard k;
    VrKeyboardSink sink = { NULL, key, text };
    vrkb_init(&k, sink);
    CHECK(strcmp(run(&k, 'a', 0), "+41/0 -41/0 ") == 0);
    CHECK(strcmp(run(&k, '7', 0), "+37/0 -37/0 ") == 0);
    CHECK(strcmp(run(&k, 'A', 0), "+10/0 +41/1 -41/1 -10/0 ") == 0);
    CHECK(strcmp(run(&k, 8, 0), "+8/0 -8/0 ") == 0);
    CHECK(strcmp(run(&k, KB_CODE_VK + 0x70, 0), "+70/0 -70/0 ") == 0); // F1
    // a key with Shift round it, the digits of a French number row (KB_CODE_SVK) and the like
    CHECK(strcmp(run(&k, KB_CODE_SVK + '1', 0), "+10/0 +31/1 -31/1 -10/0 ") == 0);
    CHECK(strcmp(run(&k, KB_CODE_SVKL + 0xBA, 0), "+10/0 +ba/1 -ba/1 -10/0 ") == 0);
    CHECK(strcmp(run(&k, KB_CODE_VK + 0xBA, 0), "+ba/0 -ba/0 ") == 0);
    CHECK(strcmp(run(&k, '!', 0), "t:! ") == 0);
    CHECK(strcmp(run(&k, 0xE9, 0), "t:\xC3\xA9 ") == 0);              // é as UTF-8
    // Ctrl lit: put down once, the key carries it, and it stays down
    CHECK(strcmp(run(&k, 'c', KB_MOD_CTRL), "+a2/2 +43/2 -43/2 ") == 0);
    CHECK(k.held == KB_MOD_CTRL);
    CHECK(strcmp(run(&k, '-', KB_MOD_CTRL), "+bd/2 -bd/2 ") == 0);     // punctuation as its key with a modifier
    g_log[0] = '\0';
    vrkb_hold(&k, KB_MOD_CTRL | KB_MOD_ALT);
    CHECK(strcmp(g_log, "+a4/6 ") == 0);
    g_log[0] = '\0';
    vrkb_release_all(&k);
    CHECK(strcmp(g_log, "-a4/2 -a2/0 ") == 0 && k.held == 0);

    // The media keys row sends the host's own media keys, whole, with no modifier
    VrKeyboard m;
    vrkb_init(&m, sink);
    for (int i = 0; i < KB_MEDIA_KEYS; i++) {
        char want[32];
        snprintf(want, sizeof(want), "+%x/0 -%x/0 ", kbMediaVk(i), kbMediaVk(i));
        CHECK(strcmp(run(&m, kbMediaCode(i), 0), want) == 0);
    }

    // The Host sheet: a chord taps its key with the modifiers round it and
    // nothing is left held afterwards
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x25, KBF_LWIN | KBF_LSHIFT | KBF_FLAG_CHORD),
                 "+a0/1 +5b/9 +25/9 -25/9 -5b/1 -a0/0 ") == 0);
    CHECK(m.held == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x1B, KBF_FLAG_CHORD), "+1b/0 -1b/0 ") == 0);
    // ...and does not let go of a modifier that was already down
    vrkb_hold(&m, KB_MOD_CTRL);
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x56, KB_MOD_CTRL | KBF_FLAG_CHORD), "+56/2 -56/2 ") == 0);
    CHECK(m.held == KB_MOD_CTRL);
    vrkb_release_all(&m);
    // A macro's holds: the modifier goes down, a key is pressed and let go with it, the modifier comes up
    CHECK(strcmp(run(&m, KB_CODE_VK, KB_MOD_ALT | KBF_FLAG_HOLD), "+a4/4 ") == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x09, KB_MOD_ALT | KBF_FLAG_DOWN), "+9/4 ") == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x09, KB_MOD_ALT | KBF_FLAG_UP), "-9/4 ") == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK, KB_MOD_ALT | KBF_FLAG_LET), "-a4/0 ") == 0);
    CHECK(m.held == 0);

    // A macro with more keys down than the keyboard holds leaves none down on the PC
    static const char* const MANY[] = { "X = down:a down:b down:c down:d down:e", "X = down:a down:a down:a down:a down:b",
                                        "X = down:a down:b down:c down:d down:e down:f up:f up:a" };
    static const int FLAGS[] = { KBF_FLAG_CHORD, KBF_FLAG_DOWN, KBF_FLAG_UP, KBF_FLAG_HOLD, KBF_FLAG_LET };
    for (size_t i = 0; i < sizeof(MANY) / sizeof(MANY[0]); i++) {
        XrMacros macros;
        XrHostRun r;
        XrHostEmit e;
        xrMacrosParse(&macros, MANY[i]);
        CHECK(macros.count == 1);
        xrHostRunInit(&r);
        xrHostRunStart(&r, &macros.macro[0].seq);
        memset(g_down, 0, sizeof(g_down));
        g_log[0] = '\0';
        while (xrHostRunBusy(&r)) {
            if (xrHostRunStep(&r, 0, &e)) vrkb_type(&m, KB_CODE_VK + e.vk, (e.mods & KBF_MOD_MASK) | FLAGS[e.kind]);
        }
        for (int vk = 0; vk < 256; vk++) CHECK(!g_down[vk]);
        CHECK(m.heldKey == 0 && m.held == 0);
    }
    // Native (1.6.0, [vr] type_text): a character as text, whatever is held; the up of a key that went so is nothing
    CHECK(strcmp(run(&m, 'a', KBF_FLAG_TEXT), "t:a ") == 0 && strcmp(run(&m, 0x439, KBF_FLAG_TEXT), "t:\xD0\xB9 ") == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK + 'A', KBF_FLAG_UP), "") == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK + 'A', KBF_FLAG_DOWN), "+41/0 ") == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK + 'A', KBF_FLAG_UP), "-41/0 ") == 0);
    // ... which without it is sent as ever, for a key the PC lost
    VrKeyboard plain;
    vrkb_init(&plain, sink);
    CHECK(strcmp(run(&plain, KB_CODE_VK + 'A', KBF_FLAG_UP), "-41/0 ") == 0);
    // A dead key waits for its letter: on it, or before one that takes none, or alone with Space; twice is two
#define DEAD (KBF_FLAG_TEXT | KBF_FLAG_DEAD)
    static const struct { int dead, letter; const char* want; } ACCENTED[] = {
        { '^', 'e', "t:\xC3\xAA " }, { 0xA8, 'I', "t:\xC3\x8F " }, { 0xB4, 'E', "t:\xC3\x89 " }, { '`', 'a', "t:\xC3\xA0 " },
        { '^', 'x', "t:^ t:x " }, { 0xA8, ',', "t:\xC2\xA8 t:, " },
    };
    for (size_t i = 0; i < sizeof(ACCENTED) / sizeof(ACCENTED[0]); i++) {
        CHECK(strcmp(run(&m, ACCENTED[i].dead, DEAD), "") == 0);
        CHECK(strcmp(run(&m, ACCENTED[i].letter, KBF_FLAG_TEXT), ACCENTED[i].want) == 0 && m.dead == 0);
    }
    run(&m, '^', DEAD);
    CHECK(strcmp(run(&m, '^', DEAD), "t:^ t:^ ") == 0 && m.dead == 0);
    run(&m, '^', DEAD);
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x20, KBF_FLAG_DOWN), "t:^ ") == 0);
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x20, KBF_FLAG_UP), "") == 0);
    run(&m, '^', DEAD);
    CHECK(strcmp(run(&m, KB_CODE_VK + 8, KBF_FLAG_DOWN), "") == 0 && strcmp(run(&m, 'e', KBF_FLAG_TEXT), "t:e ") == 0);
    run(&m, '^', DEAD);
    CHECK(strcmp(run(&m, KB_CODE_VK + 0x0D, KBF_FLAG_DOWN), "t:^ +d/0 ") == 0);
    run(&m, KB_CODE_VK + 0x0D, KBF_FLAG_UP);
    // A Shift for the letter, and the up of the last key, leave it waiting; the end of the stream does not
    run(&m, '^', DEAD);
    vrkb_hold(&m, KBF_LSHIFT);
    run(&m, KB_CODE_VK + 0x0D, KBF_FLAG_UP);
    CHECK(strcmp(run(&m, 'E', KBF_FLAG_TEXT), "t:\xC3\x8A ") == 0);
    run(&m, '^', DEAD);
    vrkb_release_all(&m);
    CHECK(strcmp(run(&m, 'e', KBF_FLAG_TEXT), "t:e ") == 0 && m.held == 0);
#undef DEAD
    // Native (1.6.0): a macro held down for push to talk, with more keys tapped and held beside it than the PC has
    // been told of: its own stay down, and everything held is let go at once as the stream or VR ends
    XrMacros macros;
    XrHostHold h;
    XrHostEmit e;
    memset(&h, 0, sizeof(h));
    memset(g_down, 0, sizeof(g_down));
    CHECK(xrMacrosParse(&macros, "Talk = hold:ctrl+v, hold:a, hold:b, hold:c") == 1 && xrHostHoldStart(&h, &macros.macro[0].seq));
    while (xrHostHoldStep(&h, &e)) vrkb_type(&m, KB_CODE_VK + e.vk, e.mods | FLAGS[e.kind]);
    for (int i = 0; i < 4; i++) run(&m, KB_CODE_VK + 'J' + i, KBF_FLAG_DOWN);
    run(&m, 'x', 0);
    run(&m, KB_CODE_VK + 0x25, KBF_LWIN | KBF_LSHIFT | KBF_FLAG_CHORD);
    CHECK(g_down['V'] && g_down['A'] && g_down['B'] && g_down['C'] && g_down[0xA2] && !g_down[0x5B]);
    for (int i = 0; i < 4; i++) run(&m, KB_CODE_VK + 'J' + i, KBF_FLAG_UP);
    CHECK(g_down['V'] && g_down['A'] && g_down['B'] && g_down['C'] && g_down[0xA2] && !g_down['J']);
    g_log[0] = '\0';
    vrkb_release_all(&m);
    CHECK(strcmp(g_log, "-43/2 -42/2 -41/2 -56/2 -a2/0 ") == 0);
    for (int vk = 0; vk < 256; vk++) CHECK(!g_down[vk]);
    return checksDone("m4 vrkb");
}
