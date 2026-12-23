// Moonlight XR Native: the headset keyboard's two layouts. See xr_keyboard.h.
// GPLv3.
#include "xr_keyboard.h"

#include "mlxr_log.h"
#include "panels.h"
#include "xr_host.h"

_Static_assert(KB_SOURCES == SRC_COUNT, "a hold for each source");

// The keyboard types characters into a field of ours (the report sheet's note, or the Host sheet's
// "Send text to PC"): Compact, QWERTY, and nothing of it goes to the host as keys
static int textEntry(XrCtx* ctx) {
    return ctx->reportOpen || ctx->hostCompose.active;
}

int xrKeyboardLayout(XrCtx* ctx) {
    return textEntry(ctx) ? KB_LAYOUT_COMPACT : ctx->kbLayout;
}

int xrKeyboardMap(XrCtx* ctx) {
    return textEntry(ctx) || ctx->kbMap < 0 || ctx->kbMap >= KB_MAP_COUNT ? KB_MAP_QWERTY : ctx->kbMap;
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
            kbfKeyRectFor(map, k, &ctx->kbKeyRects[k * 4]);
            for (int sheet = 0; sheet < KB_STATE_COUNT; sheet++) {
                ctx->kbCodes[sheet][k] = kbfKeyCode(k);
            }
        }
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

// A key event into the key slot, if it is free. Returns 1 if it went.
static int emit(float* out, const KbfEvent* ev) {
    if (ev->kind != KBF_EV_DOWN && ev->kind != KBF_EV_UP) {
        return 1;
    }
    if (out == NULL || out[IN_KEY] >= 0.0f) {
        return 0;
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
    emit(out, &ev);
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

int xrKeyboardBusy(XrCtx* ctx, const float* out, int key, int hand) {
    if (out[IN_KEY] >= 0.0f) {
        return 1;
    }
    if ((ctx->kbLayoutShown & 1) != KB_LAYOUT_FULL) {
        return 0;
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
    if (ctx->hostChord.active && !ctx->reportOpen && chordPress(ctx, code)) {
        return 1;
    }
    if ((ctx->kbLayoutShown & 1) != KB_LAYOUT_FULL) {
        // Native (PLAN 4b.13): a modifier pressed starts its hold clock for the
        // lock (xrKeyboardFrame), and a tap on a locked one lets it go
        if (!ctx->reportOpen) {
            kbStickyPress(&ctx->kbSticky, hand, code, now);
            // A modifier the other hand holds is this key's too
            ctx->kbMods = kbStickyMods(&ctx->kbSticky, ctx->kbMods);
            ctx->kbState = kbStickySheet(&ctx->kbSticky, ctx->kbState);
        }
        return 0;
    }
    KbFull* k = &ctx->kbFull;
    KbfEvent ev;
    int before = kbfDownMods(k);
    kbfPress(k, key, hand, now, &ev);
    emit(out, &ev);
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

void xrKeyboardFrame(XrCtx* ctx, float* out, int64_t now, int live) {
    xrKeyboardSync(ctx, out);
    xrHostFrame(ctx, out, now, live);
    KbFull* k = &ctx->kbFull;
    if ((ctx->kbLayoutShown & 1) != KB_LAYOUT_FULL) {
        if (kbfKeysDown(k)) {
            letGoOfAll(ctx, out);   // the second hand's key, down as the layout changed
        }
        compactSticky(ctx, now, live);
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
            emit(out, &ev);
        }
    }
    ctx->kbMods = kbfDownMods(k);
    if (ctx->kbMods != before) {
        LOGI("full keyboard modifiers 0x%02x -> 0x%02x", before, ctx->kbMods);
    }
}
