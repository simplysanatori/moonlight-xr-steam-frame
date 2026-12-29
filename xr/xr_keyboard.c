// Moonlight XR Native: the headset keyboard's two layouts. See xr_keyboard.h.
// GPLv3.
#include "xr_keyboard.h"

#include "mlxr_log.h"
#include "panels.h"
#include "text.h"
#include "xr_host.h"
#include "xr_native.h"

_Static_assert(KB_SOURCES == SRC_COUNT, "a hold for each source");
_Static_assert(KANA_KEYS <= KB_KEY_LAYOUT, "the Japanese keys fit the tables");

// The keyboard types characters into a field of ours (the report sheet's note, or the Host sheet's
// "Send text to PC"): Compact, QWERTY, and nothing of it goes to the host as keys
static int textEntry(XrCtx* ctx) {
    return ctx->reportOpen || ctx->hostCompose.active;
}

int xrKeyboardLayout(XrCtx* ctx) {
    return textEntry(ctx) ? KB_LAYOUT_COMPACT : ctx->kbLayout;
}

int xrKeyboardMap(XrCtx* ctx) {
    if (ctx->kbMap == KB_MAP_JAPANESE) {
        // It makes text of its own, so our fields take it too; Send keys wants a key
        return kanaFont() && !ctx->hostChord.active ? KB_MAP_JAPANESE : KB_MAP_QWERTY;
    }
    return textEntry(ctx) || ctx->kbMap < 0 || ctx->kbMap >= KB_MAP_COUNT ? KB_MAP_QWERTY : ctx->kbMap;
}

int xrKeyboardKana(XrCtx* ctx) {
    return xrKeyboardLayout(ctx) == KB_LAYOUT_COMPACT && xrKeyboardMap(ctx) == KB_MAP_JAPANESE;
}

float xrKeyboardScale(XrCtx* ctx) {
    // The Japanese keys are smaller too: 13 across and two rows more
    return xrKeyboardLayout(ctx) == KB_LAYOUT_FULL || xrKeyboardKana(ctx) ? KB_FULL_SCALE : 1.0f;
}

static void fillKana(XrCtx* ctx) {
    kanaView(&ctx->kana, &ctx->kanaShown);
    ctx->kanaRev = ctx->kana.rev;
    ctx->kbKeyCount = KANA_KEYS;
    for (int k = 0; k < KANA_KEYS; k++) {
        kanaKeyRect(&ctx->kanaShown, k, &ctx->kbKeyRects[k * 4]);
        for (int sheet = 0; sheet < KB_STATE_COUNT; sheet++) {
            ctx->kbCodes[sheet][k] = kanaKeyCode(&ctx->kanaShown, k);
        }
    }
    if (!textEntry(ctx)) {
        kanaChipRect(&ctx->kbKeyRects[KB_KEY_LAYOUT * 4]);
        for (int sheet = 0; sheet < KB_STATE_COUNT; sheet++) {
            ctx->kbCodes[sheet][KB_KEY_LAYOUT] = KB_CODE_LAYOUT;
        }
    }
}

void xrKeyboardFillTables(XrCtx* ctx) {
    memset(ctx->kbKeyRects, 0, sizeof(ctx->kbKeyRects));
    memset(ctx->kbCodes, 0, sizeof(ctx->kbCodes));
    int layout = xrKeyboardLayout(ctx);
    int map = xrKeyboardMap(ctx);
    if (layout == KB_LAYOUT_FULL) {
        int keys = kbfKeyCountFor(map);
        ctx->kbKeyCount = keys;
        for (int k = 0; k < keys; k++) {
            float* r = &ctx->kbKeyRects[k * 4];
            kbfKeyRectFor(map, k, r);
            for (int sheet = 0; sheet < KB_STATE_COUNT; sheet++) {
                ctx->kbCodes[sheet][k] = r[2] > r[0] ? kbfKeyCode(k) : 0;
            }
        }
    }
    else if (xrKeyboardKana(ctx)) {
        fillKana(ctx);
    }
    else {
        ctx->kbKeyCount = ui_kb_key_count();
        if (ctx->kbKeyCount > KB_KEY_LAYOUT) {
            ctx->kbKeyCount = KB_KEY_LAYOUT;
        }
        for (int k = 0; k < ctx->kbKeyCount; k++) {
            ui_kb_key_rect(k, &ctx->kbKeyRects[k * 4]);
            for (int sheet = 0; sheet < KB_STATE_COUNT; sheet++) {
                ctx->kbCodes[sheet][k] = ui_kb_map_key_code(map, sheet, k);
            }
        }
        // The chip beside the home row is hit-tested past the keys (kbKeyAt);
        // the report sheet has no use for it
        if (!textEntry(ctx)) {
            ui_kb_layout_chip_rect(&ctx->kbKeyRects[KB_KEY_LAYOUT * 4]);
            for (int sheet = 0; sheet < KB_STATE_COUNT; sheet++) {
                ctx->kbCodes[sheet][KB_KEY_LAYOUT] = KB_CODE_LAYOUT;
            }
        }
    }
    ctx->kbLayoutShown = layout | (textEntry(ctx) ? 2 : 0) | (map << 2);
}

// Native (1.6.0, [vr] type_text): whether a character goes to the PC as text. Ctrl, Alt and Win need the key, and so do
// the PC's input method (Korean, Japanese on the Full keyboard) and a game, which has the mouse when only its motion goes
static int asText(const XrCtx* ctx, int mods) {
    return ctx->typeText && ctx->kbMap < KB_MAP_KOREAN && !ctx->reportOpen && !ctx->hostCompose.active && !ctx->hostChord.active && !ctx->padMode
            && ((mods | xrHostHoldMods(&ctx->hostHold)) & ~KBF_SHIFTS) == 0
            && !ctx->motion.on && !pointerAsMotion(ctx->headAimActive, ctx->mouseMode);
}

// A key event into the key slot, if it is free. Returns 1 if it went. key: the Full keyboard's, of a down; a down may go
// as text, and then its up is nothing to the PC (vrkb_type)
static int emit(XrCtx* ctx, float* out, int key, const KbfEvent* ev) {
    if (ev->kind != KBF_EV_DOWN && ev->kind != KBF_EV_UP) {
        return 1;
    }
    if (out == NULL || out[IN_KEY] >= 0.0f) {
        return 0;
    }
    int dead = 0;
    int c = ev->kind == KBF_EV_DOWN && asText(ctx, ev->mods)
            ? kbfCharFor(xrKeyboardMap(ctx), key, ev->mods, ctx->kbFull.caps, &dead) : 0;
    if (c != 0) {
        out[IN_KEY] = (float)c;
        out[IN_KEY_MODS] = (float)(KBF_FLAG_TEXT | (dead ? KBF_FLAG_DEAD : 0));
        return 1;
    }
    out[IN_KEY] = (float)(KB_CODE_VK + ev->vk);
    out[IN_KEY_MODS] = (float)(ev->mods | (ev->kind == KBF_EV_DOWN ? KBF_FLAG_DOWN : KBF_FLAG_UP));
    return 1;
}

// A key a frame, since they share the slot: what is left goes in the frames
// after (xrKeyboardFrame)
static void letGoOfAll(XrCtx* ctx, float* out) {
    KbFull* k = &ctx->kbFull;
    KbfEvent ev;
    int down = kbfKeysDown(k);
    int any = down || k->oneshot || k->locked;
    for (int h = 0; h < SRC_COUNT; h++) {
        ctx->kbWait[h] = 0;
        any |= kbfHeld(k, h) >= 0;
    }
    if (!any || (down && (out == NULL || out[IN_KEY] >= 0.0f))) {
        return;   // with the slot taken this frame, the next one lets go
    }
    int more = kbfReleaseAll(k, &ev);
    emit(ctx, out, -1, &ev);
    if (!more) {
        LOGI("full keyboard let go of everything");
    }
}

void xrKeyboardSync(XrCtx* ctx, float* out) {
    int layout = xrKeyboardLayout(ctx) | (textEntry(ctx) ? 2 : 0) | (xrKeyboardMap(ctx) << 2);
    if (layout == ctx->kbLayoutShown) {
        return;
    }
    if ((ctx->kbLayoutShown & 1) == KB_LAYOUT_FULL) {
        letGoOfAll(ctx, out);
        ctx->kbMods = 0;
    }
    ctx->kbState = KB_STATE_LOWER;
    ctx->kbHoverKey = -1;
    ctx->kbKeyDown = 0;
    kbHoldInit(&ctx->kbHold);
    kanaReset(&ctx->kana);   // meant for where the keyboard typed until now
    xrKeyboardFillTables(ctx);
    if (ctx->kbOpen) {
        kbPlace(ctx);
    }
}

void xrKeyboardSetLayout(XrCtx* ctx, float* out, int layout) {
    layout = layout == KB_LAYOUT_FULL ? KB_LAYOUT_FULL : KB_LAYOUT_COMPACT;
    if (ctx->kbLayout != layout) {
        LOGI("keyboard layout %s", layout == KB_LAYOUT_FULL ? "full" : "compact");
        ctx->kbLayout = layout;
        if (out != NULL && out[IN_SETTING] < 0.0f) {
            out[IN_SETTING] = (float)SETTING_KEYBOARD_LAYOUT;
            out[IN_SETTING_VALUE] = (float)layout;
        }
    }
    xrKeyboardSync(ctx, out);
}

// "Send keys" is waiting for a combo (xr_hostkeys.h): a modifier lights, any
// other key completes it and the whole chord goes once, through the same path
// as a Host sheet cell. Returns 1 if the press was the chord's.
static int chordPress(XrCtx* ctx, int code) {
    int vk = 0, mods = 0;
    int r = xrHostChordKey(&ctx->hostChord, code, &vk, &mods);
    if (r == XR_CHORD_IGNORE && code > 0) {
        // A symbol: Shift and a key on the US layout. Where the PC's has it is not known on the other
        // maps, nor on Japanese (which shows QWERTY's keys here), and typed it would reach the PC while
        // the combo waits
        int us = xrKeyboardMap(ctx) == KB_MAP_QWERTY && ctx->kbMap != KB_MAP_JAPANESE ? xrHostShiftedVk(code) : 0;
        if (us == 0) {
            return 1;
        }
        r = xrHostChordKey(&ctx->hostChord, KB_CODE_SVK + us, &vk, &mods);
    }
    if (r == XR_CHORD_MOD) {
        LOGI("send keys: modifiers 0x%02x", ctx->hostChord.mods);
        return 1;
    }
    if (r == XR_CHORD_SEND && xrHostEditChord(ctx, vk, mods)) {
        return 1;   // native (lane pckeys-160): a new macro's keys
    }
    if (r == XR_CHORD_SEND) {
        XrHostSeq seq;
        memset(&seq, 0, sizeof(seq));
        seq.count = 1;
        seq.step[0].kind = XR_HOST_STEP_TAP;
        seq.step[0].vk = vk;
        seq.step[0].mods = mods;
        xrHostRunStart(&ctx->hostRun, &seq);
        LOGEV("send keys: vk 0x%02x with modifiers 0x%02x", vk, mods);
        return 1;
    }
    return 0;
}

void xrKeyboardType(XrCtx* ctx, float* out, int code, int mods) {
    int c = asText(ctx, mods) ? ui_kb_map_code_char(xrKeyboardMap(ctx), code) : 0;
    out[IN_KEY] = (float)(c != 0 ? c : code);
    out[IN_KEY_MODS] = (float)(c != 0 ? KBF_FLAG_TEXT : mods);
}

int xrKeyboardBusy(XrCtx* ctx, float* out, int key, int hand) {
    if (out[IN_KEY] >= 0.0f) {
        return 1;
    }
    if ((ctx->kbLayoutShown & 1) != KB_LAYOUT_FULL) {
        // The letter that waits for its accented forms is typed before any other
        // press, and the modifiers of a key that repeats come up before it
        int code = kbHoldFlush(&ctx->kbHold);
        if (code != 0) {
            xrKeyboardType(ctx, out, code, 0);
            return 1;
        }
        int spent = ctx->kbMods & kbRepeatDropSpent(&ctx->kbHold);
        ctx->kbMods &= ~spent;
        return spent != 0;
    }
    KbFull* k = &ctx->kbFull;
    if (kbfHeld(k, hand) >= 0) {
        return 1;
    }
    const KbfKey* kk = kbfKey(key);
    if (kk != NULL && (kk->kind == KBF_NORMAL || kk->kind == KBF_CAPS) && kbfDropSpent(k)) {
        // The slot goes to the host ahead of the modifiers, so they come up a
        // frame before the key that goes without them
        ctx->kbMods = kbfDownMods(k);
        return 1;
    }
    return 0;
}

// The character a key of the Compact keyboard says, or 0 for a word (or where the
// letters are not Latin, whatever font they are in)
static int keyLetter(XrCtx* ctx, int key) {
    if (xrKeyboardMap(ctx) >= KB_MAP_RUSSIAN) {
        return 0;
    }
    const char* label = ui_kb_map_key_label(xrKeyboardMap(ctx), ctx->kbState, key);
    uint32_t cp = 0;
    return label != NULL && ui_utf8_count(label, -1) == 1
            && ui_utf8_decode(label, label + strlen(label), &cp) > 0 ? (int)cp : 0;
}

// Native (1.6.0): the Compact presses the keyboard's own rules do not type at
// once as they stand (xr_kbhold.h). Returns 1 if it was one
static int compactPress(XrCtx* ctx, float* out, int key, int code, int hand, int64_t now) {
    KbHold* k = &ctx->kbHold;
    int type = 0;
    if (xrKeyboardKana(ctx) && kanaPress(&ctx->kana, code, ctx->reportOpen ? 0 : kbStickyMods(&ctx->kbSticky, ctx->kbMods))
            == KANA_TOOK) {
        if (code == 8 && ctx->kana.len > 0) {
            kbRepeatStart(k, hand, code, 0, now);
        }
        return 1;
    }
    if (kbHoldPick(k, key, code, &type)) {
        if (type != 0) {
            xrKeyboardType(ctx, out, type, 0);
        }
        return 1;
    }
    // A modifier pressed starts its hold clock for the lock (PLAN 4b.13,
    // xrKeyboardFrame), and a tap on a locked one lets it go
    if (!ctx->reportOpen) {
        int unlocked = kbStickyPress(&ctx->kbSticky, hand, code, now);
        // A modifier the other hand holds is this key's too
        ctx->kbMods = kbStickyMods(&ctx->kbSticky, ctx->kbMods);
        ctx->kbState = kbStickySheet(&ctx->kbSticky, ctx->kbState);
        if (kbStickyDouble(&ctx->kbSticky, hand, code, unlocked, now)) {
            ctx->kbState = KB_STATE_UPPER;
            LOGI("keyboard capitals locked");
            return 1;
        }
    }
    code = ctx->kbCodes[ctx->kbState][key];
    if (kbRepeats(code)) {
        // The modifiers lit for it stay down on the host until it is let go
        xrKeyboardType(ctx, out, code, ctx->kbMods);
        kbRepeatStart(k, hand, code, ctx->kbMods & ~kbStickyMods(&ctx->kbSticky, 0), now);
        return 1;
    }
    if (ctx->kbMods == 0 && code > 0 && kbHoldLetter(k, hand, key, code, keyLetter(ctx, key), now)) {
        ctx->kbState = kbPress(ctx->kbState, 0, code).sheet;
        return 1;
    }
    return 0;
}

int xrKeyboardPress(XrCtx* ctx, float* out, int key, int hand, int64_t now) {
    if (key < 0 || key >= KB_MAX_KEYS) {
        return 0;
    }
    int code = ctx->kbCodes[ctx->kbState][key];
    if (code == KB_CODE_LAYOUT) {
        xrKeyboardSetLayout(ctx, out, ctx->kbLayout == KB_LAYOUT_FULL ? KB_LAYOUT_COMPACT
                                                                       : KB_LAYOUT_FULL);
        return 1;
    }
    if (ctx->hostChord.active && !ctx->reportOpen) {
        ctx->kbHold.row = 0;   // Send keys takes a key, not a character
        if (chordPress(ctx, code)) {
            return 1;
        }
    }
    if ((ctx->kbLayoutShown & 1) != KB_LAYOUT_FULL) {
        return compactPress(ctx, out, key, code, hand, now);
    }
    KbFull* k = &ctx->kbFull;
    KbfEvent ev;
    int before = kbfDownMods(k);
    kbfPress(k, key, hand, now, &ev);
    emit(ctx, out, key, &ev);
    ctx->kbMods = kbfDownMods(k);
    if (ctx->kbMods != before) {
        LOGI("full keyboard modifiers 0x%02x -> 0x%02x", before, ctx->kbMods);
    }
    return 1;
}

// Native (PLAN 4b.13): the Compact keyboard's locked modifiers. A modifier held
// for the Full keyboard's hold time locks and stays lit through the keys typed
// after it; a locked Shift keeps the capitals sheet.
static void compactSticky(XrCtx* ctx, int64_t now, int live) {
    KbSticky* s = &ctx->kbSticky;
    if (!ctx->kbOpen || !live || ctx->reportOpen || ctx->launcher != LAUNCHER_NONE) {
        kbStickyInit(s);
        return;
    }
    for (int h = 0; h < SRC_COUNT; h++) {
        int up = 0;
        if (ctx->kbHandGone[h]) {
            kbStickyAway(s, h);
        }
        int down = ctx->triggerDown[h] && !ctx->kbHandGone[h];
        int bit = kbStickyTick(s, h, down, (long long)now, (long long)ctx->kbFull.holdNs, &up);
        if (bit != 0) {
            LOGI("keyboard modifier 0x%02x locked", bit);
        }
        ctx->kbMods &= ~(up & ~KB_STICKY_SHIFT);
        if ((up & KB_STICKY_SHIFT) && ctx->kbState == KB_STATE_UPPER) {
            ctx->kbState = KB_STATE_LOWER;
        }
    }
    ctx->kbMods = kbStickyMods(s, ctx->kbMods);
    ctx->kbState = kbStickySheet(s, ctx->kbState);
}

// Native (1.6.0): the Compact keyboard's held keys, each hand's until it lets go
static void compactHolds(XrCtx* ctx, float* out, int64_t now, int live) {
    KbHold* k = &ctx->kbHold;
    if (!ctx->kbOpen || !live || ctx->launcher != LAUNCHER_NONE) {
        kbHoldInit(k);
        return;
    }
    // What was let go first, so a letter never waits on a repeat
    for (int pass = 0; pass < 2; pass++) {
        for (int h = 0; h < SRC_COUNT; h++) {
            int down = ctx->triggerDown[h] && !ctx->kbHandGone[h];
            if (pass == 0 && !down) {
                ctx->kbMods &= ~(kbRepeatStop(k, h) & ~kbStickyMods(&ctx->kbSticky, 0));
            }
            if (out == NULL || out[IN_KEY] >= 0.0f) {
                continue;
            }
            if (pass == 0) {
                int code = kbHoldTick(k, h, down, ctx->kbHandGone[h] ? -1 : ctx->kbAt[h] - 1, now);
                if (code != 0) {
                    xrKeyboardType(ctx, out, code, 0);
                }
            }
            else {
                int code = kbRepeatTick(k, h, now);
                if (code != 0 && xrKeyboardKana(ctx) && kanaPress(&ctx->kana, code, ctx->kbMods) == KANA_TOOK) {
                    if (ctx->kana.len == 0) {
                        kbRepeatStop(k, h);   // it does not go on into what the PC has
                    }
                }
                else if (code != 0) {
                    xrKeyboardType(ctx, out, code, ctx->kbMods);
                }
            }
        }
    }
    memset(ctx->kbAt, 0, sizeof(ctx->kbAt));
}

// Native (1.6.0): the Japanese layout. What is composed is dropped when the keyboard
// goes away, the headset comes off or the layout changes (xrKeyboardSync): each can
// happen by accident, and text sent then would land where nobody is looking
static void kanaFrame(XrCtx* ctx, int live) {
    static KanaResult answer;
    XrKana* k = &ctx->kana;
    int kana = xrKeyboardKana(ctx);
    if (!kana || !ctx->kbOpen || !live || ctx->launcher != LAUNCHER_NONE) {
        if (ctx->kanaUp) {
            kanaReset(k);
        }
        ctx->kanaUp = 0;
    }
    else {
        if (!ctx->kanaUp && ctx->kanaConv == NULL && !ctx->kanaTold) {
            ctx->kanaConv = kanaConvStart(getenv("MLXR_ANTHY_LIB"), NULL);
        }
        ctx->kanaUp = 1;
        int state = ctx->kanaConv != NULL ? kanaConvState(ctx->kanaConv) : KANACONV_NONE;
        if (state != KANACONV_LOADING && !ctx->kanaTold) {
            ctx->kanaTold = 1;
            const char* why = ctx->kanaConv != NULL ? kanaConvWhy(ctx->kanaConv) : "no thread";
            if (state == KANACONV_READY) {
                LOGI("Japanese keyboard: converts with %s", why);
            }
            else {
                LOGW("Japanese keyboard: no conversion to kanji (%s)", why);
                xrPanelsNotice(ctx, ui_str(UIS_NATIVE_KANA_NO_CONVERT));
            }
        }
        kanaSetConvert(k, state == KANACONV_READY);
        if (state == KANACONV_READY) {
            if (k->askNew && kanaConvAsk(ctx->kanaConv, &k->ask)) {
                k->askNew = 0;
            }
            if (kanaConvPoll(ctx->kanaConv, &answer)) {
                kanaAnswer(k, &answer);
            }
        }
    }
    if (kana && k->rev != ctx->kanaRev) {
        int moved = ctx->kanaShown.sheet != k->sheet || ctx->kanaShown.converted || k->converted;
        fillKana(ctx);
        if (moved) {
            memset(ctx->kbWait, 0, sizeof(ctx->kbWait));   // a press that waited was on another key
        }
    }
}

int xrKeyboardKanaField(XrCtx* ctx) {
    if (!textEntry(ctx)) {
        return 0;
    }
    const char* at = ctx->kana.out;
    const char* end = at + ctx->kana.outLen;
    uint32_t cp;
    while (at < end) {
        at += ui_utf8_decode(at, end, &cp);
        if (ctx->reportOpen) {
            xrPanelsReportKey(ctx, (int)cp);
        }
        else {
            xrHostComposeFeed(ctx, (int)cp);
        }
    }
    return 1;
}

void xrKeyboardStop(XrCtx* ctx) {
    kanaConvStop(ctx->kanaConv);
    ctx->kanaConv = NULL;
    ctx->kanaTold = 0;
    ctx->kanaUp = 0;
    kanaReset(&ctx->kana);
}

void xrKeyboardFrame(XrCtx* ctx, float* out, int64_t now, int live) {
    xrKeyboardSync(ctx, out);
    xrHostFrame(ctx, out, now, live);
    KbFull* k = &ctx->kbFull;
    if ((ctx->kbLayoutShown & 1) != KB_LAYOUT_FULL) {
        if (kbfKeysDown(k)) {
            letGoOfAll(ctx, out);   // the second hand's key, down as the layout changed
        }
        compactSticky(ctx, now, live);
        compactHolds(ctx, out, now, live);
        kanaFrame(ctx, live);
        return;
    }
    if (!ctx->kbOpen || !live || ctx->launcher != LAUNCHER_NONE) {
        letGoOfAll(ctx, out);
        ctx->kbMods = kbfDownMods(k);
        return;
    }
    int before = kbfDownMods(k);
    // What was let go first, so a hand's next press never waits on a repeat. A
    // key without the slot this frame stays as it is for the next one.
    for (int pass = 0; pass < 2; pass++) {
        for (int h = 0; h < SRC_COUNT; h++) {
            int key = kbfHeld(k, h);
            if (key < 0 || (kbfKey(key)->kind != KBF_MOD && out != NULL && out[IN_KEY] >= 0.0f)) {
                continue;
            }
            KbfEvent ev = { KBF_EV_NONE, 0, 0, 0 };
            int down = ctx->triggerDown[h] && ctx->kbWait[h] == 0;
            if (pass == 0 && ctx->kbHandGone[h]) {
                kbfAway(k, h, now, &ev);
            }
            else if (pass == 0 && !down) {
                kbfRelease(k, h, now, &ev);
            }
            else if (pass == 1 && down && !ctx->kbHandGone[h]) {
                kbfTick(k, h, now, &ev);
            }
            emit(ctx, out, key, &ev);
        }
    }
    ctx->kbMods = kbfDownMods(k);
    if (ctx->kbMods != before) {
        LOGI("full keyboard modifiers 0x%02x -> 0x%02x", before, ctx->kbMods);
    }
}
