// Moonlight XR Native, tests/keyboard: the Japanese layout on the input side
// (xr_keyboard.c) through a headset-free context: its keys are reached by the hit
// tables, nothing is typed before Enter, what is composed is dropped by every way
// out, and our own text fields take it. The library is fake_anthy.c's. GPLv3.
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "scene.h"
#include "xr_host.h"
#include "xr_keyboard.h"

#define MS 1000000LL
#define FRAME 11111111LL

static float out[IN_SLOTS];
static int64_t now = 1000 * MS;

static void fresh(void) {
    for (int i = 0; i < IN_SLOTS; i++) out[i] = 0.0f;
    out[IN_KEY] = -1.0f;
    out[IN_SETTING] = -1.0f;
}

static void frame(XrCtx* c, int live) {
    now += FRAME;
    fresh();
    xrKeyboardFrame(c, out, now, live);
}

// The key with that code, through the middle of it on the panel
static int keyAt(XrCtx* c, int code) {
    for (int i = 0; i < KANA_KEYS; i++) {
        const float* r = &c->kbKeyRects[i * 4];
        if (c->kbCodes[c->kbState][i] == code) {
            CHECK(kbKeyAt(c, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f) == i);
            return i;
        }
    }
    return -1;
}

// A press and a release. Returns what xrKeyboardPress did: 0 leaves the key to pressKey
static int press(XrCtx* c, int code) {
    int key = keyAt(c, code);
    if (key < 0) {
        fprintf(stderr, "no key for %d\n", code);
        CHECK(key >= 0);
        return -1;
    }
    fresh();
    c->triggerDown[0] = 1;
    int r = xrKeyboardPress(c, out, key, 0, now);
    float typed = out[IN_KEY];
    c->triggerDown[0] = 0;
    frame(c, 1);
    out[IN_KEY] = typed;
    return r;
}

static void settle(XrCtx* c) {
    for (int i = 0; i < 3000 && (c->kana.askNew || c->kana.asked || kanaConvState(c->kanaConv) == KANACONV_LOADING); i++) {
        frame(c, 1);
        usleep(1000);
    }
    frame(c, 1);
}

static void openKeyboard(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    c->kbOpen = 1;
    xrKeyboardSync(c, NULL);
    c->kbPose = kbPanelPose(c, &c->kbW, &c->kbH);
    frame(c, 1);
}

static void aiu(XrCtx* c) {
    CHECK(press(c, 0x3042) == 1 && out[IN_KEY] < 0.0f);
    CHECK(press(c, 0x3044) == 1 && out[IN_KEY] < 0.0f);
    CHECK(press(c, 0x3046) == 1 && out[IN_KEY] < 0.0f);
    CHECK(c->kana.len == 3 && c->kana.outLen == 0);
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    setenv("HOME", KB_TMP_DIR, 1);
    Scene* s = scene_new();
    XrCtx* c = s->ctx;
    char msg[640];
    ui_kb_japanese_start(msg, sizeof(msg));

    // Without its font it is the QWERTY keyboard, and nothing is loaded
    setenv("MLXR_ANTHY_LIB", "/nonexistent/libanthy.so.0", 1);
    kanaSetFont(0);
    s->settings.keyboard_keymap = KB_MAP_JAPANESE;
    xrApplySettings(c, &s->settings);
    CHECK(c->kbMap == KB_MAP_JAPANESE);
    kanaSetFont(0);
    openKeyboard(s);
    CHECK(xrKeyboardMap(c) == KB_MAP_QWERTY && !xrKeyboardKana(c) && c->kbCodes[0][11] == 'w' && c->kanaConv == NULL);
    float compactW = c->kbW;

    // Without the library it types kana, and says so once
    kanaSetFont(1);
    openKeyboard(s);
    CHECK(xrKeyboardKana(c) && c->kbKeyCount == KANA_KEYS && c->kbW > compactW * 1.1f);
    settle(c);
    CHECK(c->kanaTold && !c->kana.canConvert && kanaConvState(c->kanaConv) == KANACONV_NONE);
    int notices = c->notices.count;
    CHECK(notices >= 1);
    for (int i = 0; i < KANA_KEYS; i++) CHECK(c->kbCodes[0][i] != KANA_CODE_CONVERT);
    aiu(c);
    press(c, 13);
    CHECK(strcmp(c->kana.out, "あいう") == 0 && !xrKeyboardKanaField(c));
    kanaTook(&c->kana);
    c->kbOpen = 0;
    frame(c, 1);
    openKeyboard(s);
    CHECK(c->notices.count <= notices);
    xrKeyboardStop(c);

    // With it
    setenv("MLXR_ANTHY_LIB", argv[1], 1);
    openKeyboard(s);
    settle(c);
    CHECK(c->kana.canConvert && keyAt(c, KANA_CODE_CONVERT) >= 0);
    CHECK(kbKeyAt(c, 0.001f, 0.5f) == -1);
    aiu(c);
    press(c, 0x304B);
    press(c, KANA_CODE_DAKUTEN);
    press(c, KANA_CODE_CONVERT);
    settle(c);
    CHECK(c->kana.converted && c->kanaShown.converted && c->kanaRev == c->kana.rev);
    press(c, KANA_CODE_CAND - 1);
    press(c, 13);
    CHECK(strcmp(c->kana.out, "[あいう]<が>") == 0 && out[IN_KEY] < 0.0f && c->kana.len == 0);
    kanaTook(&c->kana);
    // The panel draws in each of its states
    scene_frame(s, NULL);

    // With nothing composed Enter, Backspace, Space and Esc are the PC's; with Ctrl lit a letter is
    // (one that repeats is typed by the keyboard's own rules, the others by pressKey)
    static const int PCS[] = { 13, 32, 8, KB_CODE_VK + 0x1B };
    for (size_t i = 0; i < sizeof(PCS) / sizeof(PCS[0]); i++) {
        int r = press(c, PCS[i]);
        CHECK((r == 0 || (int)out[IN_KEY] == PCS[i]) && c->kana.len == 0 && c->kana.outLen == 0);
    }
    press(c, KANA_CODE_LATIN);
    CHECK(press(c, 'c') == 1 && c->kana.len == 1);
    c->kbMods = KB_MOD_CTRL;
    CHECK(press(c, 'c') == 0 && c->kana.len == 1);
    c->kbMods = 0;
    kanaReset(&c->kana);
    frame(c, 1);

    // Backspace held empties the composition and stops there
    aiu(c);
    fresh();
    c->triggerDown[0] = 1;
    CHECK(xrKeyboardPress(c, out, keyAt(c, 8), 0, now) == 1 && c->kana.len == 2 && out[IN_KEY] < 0.0f);
    for (int i = 0; i < 200; i++) {
        frame(c, 1);
        CHECK(out[IN_KEY] < 0.0f);
    }
    CHECK(c->kana.len == 0);
    c->triggerDown[0] = 0;
    frame(c, 1);

    // Every way out drops it, before and after a conversion, and types nothing
    for (int way = 0; way < 6; way++) {
        for (int converted = 0; converted < 2; converted++) {
            openKeyboard(s);
            aiu(c);
            if (converted) {
                press(c, KANA_CODE_CONVERT);
                settle(c);
                CHECK(c->kana.converted);
            }
            int live = way != 1;
            if (way == 0) c->kbOpen = 0;
            if (way == 2) c->launcher = 1;
            if (way == 3) c->kbLayout = KB_LAYOUT_FULL;
            if (way == 4) c->reportOpen = 1;
            if (way == 5) c->hostChord.active = 1;
            frame(c, live);
            CHECK(c->kana.len == 0 && !c->kana.converted && c->kana.outLen == 0 && out[IN_KEY] < 0.0f);
            CHECK(xrKeyboardKana(c) == (way != 3 && way != 5));
            c->launcher = LAUNCHER_NONE;
            c->kbLayout = KB_LAYOUT_COMPACT;
            c->reportOpen = 0;
            c->hostChord.active = 0;
            frame(c, 1);
        }
    }
    // An answer that comes after that is nobody's
    openKeyboard(s);
    aiu(c);
    press(c, KANA_CODE_CONVERT);
    c->kbOpen = 0;
    frame(c, 1);
    usleep(50000);
    openKeyboard(s);
    for (int i = 0; i < 20; i++) frame(c, 1);
    CHECK(c->kana.len == 0 && !c->kana.converted);

    // Send text to PC and the report's note take it
    c->hostCompose.active = 1;
    frame(c, 1);
    CHECK(xrKeyboardKana(c) && c->kbCodes[0][KB_KEY_LAYOUT] == 0);
    aiu(c);
    press(c, 13);
    CHECK(xrKeyboardKanaField(c) && strcmp(c->hostCompose.text, "あいう") == 0);
    kanaTook(&c->kana);
    CHECK(press(c, 8) == 1 && (int)out[IN_KEY] == 8);   // and then its Backspace, as ever
    xrHostComposeStop(&c->hostCompose);
    frame(c, 1);
    c->reportOpen = 1;
    frame(c, 1);
    aiu(c);
    press(c, 13);
    CHECK(xrKeyboardKanaField(c));
    kanaTook(&c->kana);
    c->reportOpen = 0;
    frame(c, 1);

    // The Full keyboard with it is the US one
    c->kbLayout = KB_LAYOUT_FULL;
    openKeyboard(s);
    CHECK(!xrKeyboardKana(c) && c->kbKeyCount == KBF_KEY_COUNT_ALL);
    scene_free(s);
    return checksDone("kb kana input");
}
