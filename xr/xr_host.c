// Moonlight XR Native: the Host sheet's input and layer side. See xr_host.h.
// GPLv3.
#include "xr_host.h"

#include <stdio.h>
#include <stdlib.h>

#include "ui_strings.h"
#include "xr_keyboard.h"
#include "xr_macroedit.h"
#include "xr_native.h"

// macros.ini as it is now, on a page there still is
static int readMacros(XrCtx* ctx) {
    int got = xrMacrosLoadFile(&ctx->macros, NULL);
    int pages = xrHostMacroPages(ctx->macros.count);
    if (ctx->hostMacroPage < 0 || ctx->hostMacroPage >= pages) {
        ctx->hostMacroPage = ctx->hostMacroPage < 0 ? 0 : pages - 1;
    }
    ctx->hostChosen = -1;
    return got;
}

void xrHostLoadMacros(XrCtx* ctx) {
    int got = readMacros(ctx);
    if (got < 0) {
        LOGI("macros.ini could not be read");
    }
    else if (ctx->macros.errors > 0) {
        LOGI("macros.ini: %d lines left out, the first %s", ctx->macros.errors, ctx->macros.error);
    }
    LOGI("macros.ini: %d macros", ctx->macros.count);
}

XrPosef hostSheetPose(XrCtx* ctx, float* outWidth, float* outHeight) {
    float width = furnitureWidth(ctx) * HOST_WIDTH_FRAC;
    float height = width * (float)XR_HOST_TEX_H / (float)XR_HOST_TEX_W;
    *outWidth = width;
    *outHeight = height;

    Vec3 local = { 0.0f, 0.0f, 0.06f };
    local = curvePanelLocal(ctx, local, width);   // native (owner's request): in front of a curve
    XrPosef pose = furniturePose(ctx);
    Vec3 offset = quatRotate(pose.orientation, local);
    pose.position.x += offset.x;
    pose.position.y += offset.y;
    pose.position.z += offset.z;
    return pose;
}

void xrHostOpen(XrCtx* ctx) {
    xrHostLoadMacros(ctx);
    ctx->hostPage = XR_HOST_PAGE_MAIN;
    ctx->hostOpen = 1;
    ctx->hostReady = 1;
    ctx->hostConfirm = -1;
    ctx->hostHoverZone = XR_HOST_ZONE_NONE;
    ctx->hostPose = hostSheetPose(ctx, &ctx->hostW, &ctx->hostH);
    LOGEV("host sheet open");
}

void xrHostClose(XrCtx* ctx) {
    ctx->hostOpen = 0;
    ctx->hostConfirm = -1;
    ctx->hostHoverZone = XR_HOST_ZONE_NONE;
}

int xrHostZone(XrCtx* ctx, float u, float v) {
    XrHostSheet s = { ctx->hostPage, ctx->macros.count, ctx->hostMacroPage, ctx->hostChosen, ctx->hostInfo.cmdCount,
                      ctx->hostConfirm >= 0, 0 };
    return xrHostSheetZone(&s, u, v);
}

// Starts the sequence of a cell
static void play(XrCtx* ctx, const XrHostSeq* seq, const char* label) {
    if (xrHostRunStart(&ctx->hostRun, seq)) {
        LOGEV("host sends %s", label);
    }
}

// The keyboard up for one combo, or for text of our own (compose), and what a macro has of it (XR_HOSTEDIT_)
static void typing(XrCtx* ctx, int compose, int step) {
    xrHostChordStop(&ctx->hostChord);
    xrHostComposeStop(&ctx->hostCompose);
    if (compose) {
        xrHostComposeStart(&ctx->hostCompose);
    }
    else {
        xrHostChordStart(&ctx->hostChord);
    }
    ctx->hostEditStep = step;
    if (!ctx->kbOpen) {
        ctx->kbOpen = 1;
        ctx->kbState = KB_STATE_LOWER;
        ctx->kbMods = 0;
        kbPlace(ctx);
    }
}

// ---- the macros edited (lane pckeys-160) -------------------------------------------------------------------

// One change to macros.ini as it is now, whoever wrote it last; the macros read again. Says so if it cannot be.
static int editFile(XrCtx* ctx, int action, const char* name, const char* with) {
    char path[1024];
    char* was = xrMacroFileRead(xrMacrosDefaultPath(path, sizeof(path)));
    char* text = was == NULL ? NULL
               : action == XR_HOST_EDIT_ADD ? xrMacroTextAdd(was, name, with)
               : action == XR_HOST_EDIT_RENAME ? xrMacroTextRename(was, name, with)
               : action == XR_HOST_EDIT_REMOVE ? xrMacroTextRemove(was, name) : xrMacroTextSwap(was, name, with);
    int ok = text != NULL && xrMacroFileWrite(path, text);
    free(was);
    free(text);
    readMacros(ctx);
    if (!ok) {
        xrPanelsNotice(ctx, ui_str(UIS_HOST_EDIT_FAILED));
    }
    LOGEV("macros.ini: %s, %d macros", ok ? "saved" : "not saved", ctx->macros.count);
    return ok;
}

// The macro of that name picked, and its page showing
static void choose(XrCtx* ctx, const char* name) {
    ctx->hostChosen = -1;
    for (int i = 0; i < ctx->macros.count; i++) {
        if (strcmp(ctx->macros.macro[i].name, name) == 0) {
            ctx->hostChosen = i;
            ctx->hostMacroPage = i / XR_HOST_MACRO_SLOTS;
        }
    }
}

// Back to the page that edits them, once the keyboard is done with
static void editShow(XrCtx* ctx) {
    ctx->hostEditStep = XR_HOSTEDIT_NONE;
    if (ctx->pcKeysPosition == PC_KEYS_PANEL && !ctx->hostOpen) {
        xrHostOpen(ctx);
    }
    ctx->hostPage = XR_HOST_PAGE_EDIT;
    ctx->hostConfirm = -1;
}

int xrHostEditChord(XrCtx* ctx, int vk, int mods) {
    if (ctx->hostEditStep != XR_HOSTEDIT_KEYS) {
        return 0;
    }
    char own[64];
    xrMacroSteps(vk, mods, ctx->hostEditSteps, sizeof(ctx->hostEditSteps));
    xrMacroStepsName(vk, mods, own, sizeof(own));
    snprintf(ctx->hostEditName, sizeof(ctx->hostEditName), "%.*s", XR_MACRO_NAME - 1, own);
    typing(ctx, 1, XR_HOSTEDIT_NAME);
    ctx->hostCompose.most = XR_MACRO_NAME - 1;
    return 1;
}

// Enter: the macro added, by its keys if no name was typed, or renamed
static void editNamed(XrCtx* ctx) {
    int step = ctx->hostEditStep;
    char typed[XR_COMPOSE_MAX], name[XR_MACRO_NAME];
    snprintf(typed, sizeof(typed), "%s", ctx->hostCompose.text);
    editShow(ctx);
    readMacros(ctx);
    if (step == XR_HOSTEDIT_NAME) {
        if (!xrMacroNameClean(&ctx->macros, typed, -1, name)
                && !xrMacroNameClean(&ctx->macros, ctx->hostEditName, -1, name)) {
            return;
        }
        editFile(ctx, XR_HOST_EDIT_ADD, name, ctx->hostEditSteps);
    }
    else {
        choose(ctx, ctx->hostEditName);
        if (!xrMacroNameClean(&ctx->macros, typed, ctx->hostChosen, name) || strcmp(name, ctx->hostEditName) == 0) {
            return;   // nothing typed, or no change: it keeps its name
        }
        editFile(ctx, XR_HOST_EDIT_RENAME, ctx->hostEditName, name);
    }
    choose(ctx, name);
}

// A press on the page that edits them, or its question. Returns 1 if the zone was one of its own.
static int editPress(XrCtx* ctx, int zone) {
    int n = ctx->hostChosen;
    char name[XR_MACRO_NAME] = "";
    if (n >= 0 && n < ctx->macros.count) {
        snprintf(name, sizeof(name), "%s", ctx->macros.macro[n].name);
    }
    if (zone == XR_HOST_ZONE_CONFIRM_SEND) {
        ctx->hostConfirm = -1;
        if (name[0] != '\0') {
            editFile(ctx, XR_HOST_EDIT_REMOVE, name, NULL);
        }
        return 1;
    }
    int kind = xrHostEditCellKind(zone, ctx->macros.count, ctx->hostMacroPage, n);
    if (kind == XR_HOST_CELL_MACRO) {
        int hit = ctx->hostMacroPage * XR_HOST_MACRO_SLOTS + zone - XR_HOST_MACRO_FIRST;
        ctx->hostChosen = hit == n ? -1 : hit;
        return 1;
    }
    if (kind != XR_HOST_CELL_ACTION) {
        return 0;
    }
    switch (zone) {
        case XR_HOST_EDIT_ADD:
            xrHostClose(ctx);
            typing(ctx, 0, XR_HOSTEDIT_KEYS);
            LOGEV("macros: a new one, waiting for its keys");
            break;
        case XR_HOST_EDIT_RENAME:
            xrHostClose(ctx);
            snprintf(ctx->hostEditName, sizeof(ctx->hostEditName), "%s", name);
            typing(ctx, 1, XR_HOSTEDIT_RENAME);
            ctx->hostCompose.most = XR_MACRO_NAME - 1;
            ctx->hostCompose.len = snprintf(ctx->hostCompose.text, sizeof(ctx->hostCompose.text), "%s", name);
            break;
        case XR_HOST_EDIT_REMOVE:
            ctx->hostConfirm = zone;
            break;
        default: {
            char other[XR_MACRO_NAME];
            snprintf(other, sizeof(other), "%s", ctx->macros.macro[zone == XR_HOST_EDIT_LEFT ? n - 1 : n + 1].name);
            editFile(ctx, zone, name, other);
            choose(ctx, name);
        }
    }
    return 1;
}

// ---- the PC page (lane wave4-apollo) --------------------------------------------------------------

// Asks the app for something at the end of this frame's input pass (xr_session.c dispatchInput)
static void act(XrCtx* ctx, int kind, int arg, const char* text) {
    ctx->hostActKind = kind;
    ctx->hostActArg = arg;
    snprintf(ctx->hostActText, sizeof(ctx->hostActText), "%s", text != NULL ? text : "");
}

// A press on the PC page's cell or its confirmation. Returns 1 if the zone was one of its own.
static int pcPress(XrCtx* ctx, int zone) {
    if (zone == XR_HOST_ZONE_CONFIRM_SEND) {
        int n = ctx->hostConfirm - XR_HOST_PC_CMD_FIRST;
        ctx->hostConfirm = -1;
        if (n >= 0 && n < ctx->hostInfo.cmdCount) {
            act(ctx, XR_HOSTACT_CMD, n, ctx->hostInfo.cmd[n]);
            LOGEV("host: server command %d", n);
        }
        xrHostClose(ctx);
        return 1;
    }
    switch (xrHostPcCellKind(zone, ctx->hostInfo.cmdCount)) {
        case XR_HOST_CELL_PASTE:
            act(ctx, XR_HOSTACT_PASTE, 0, NULL);
            LOGEV("host: paste from PC");
            xrHostClose(ctx);
            return 1;
        case XR_HOST_CELL_COPY:
            // The keyboard takes text for a field of its own; Enter sends it (xrHostComposeFeed)
            xrHostClose(ctx);
            typing(ctx, 1, XR_HOSTEDIT_NONE);
            LOGEV("host: send text to the PC clipboard, waiting for text");
            return 1;
        case XR_HOST_CELL_CMD:
            ctx->hostConfirm = zone;   // a command always asks first
            return 1;
        case XR_HOST_CELL_EDIT:
            ctx->hostPage = XR_HOST_PAGE_EDIT;
            ctx->hostChosen = -1;
            return 1;
        default:
            return 0;
    }
}

int xrHostComposeFeed(XrCtx* ctx, int code) {
    if (!ctx->hostCompose.active) {
        return 0;
    }
    if (xrHostComposeKey(&ctx->hostCompose, code) == XR_COMPOSE_SEND) {
        if (ctx->hostEditStep != XR_HOSTEDIT_NONE) {
            editNamed(ctx);
            xrHostComposeStop(&ctx->hostCompose);
            ctx->kbOpen = 0;
            return 1;
        }
        if (ctx->hostCompose.len > 0) {
            act(ctx, XR_HOSTACT_COPY, 0, ctx->hostCompose.text);
            LOGEV("host: %d bytes typed for the PC clipboard", ctx->hostCompose.len);
        }
        xrHostComposeStop(&ctx->hostCompose);
        ctx->kbOpen = 0;
    }
    return 1;
}

static int pressZone(XrCtx* ctx, int zone, int* tick);

int xrHostPress(XrCtx* ctx, float u, float v, int* tick) {
    return pressZone(ctx, xrHostZone(ctx, u, v), tick);
}

// ---- the sheet on the left wrist (lane deck-160) ---------------------------------------------------------

int wristKeysMay(const XrCtx* ctx) {
    return ctx->launcher == LAUNCHER_NONE && ctx->splash.phase == SPLASH_GONE && ctx->grabMode == GRAB_NONE
            && (ctx->pointerSource == POINTER_SOURCE_CONTROLLER || ctx->padMode)
            && !ctx->pickerOpen && !ctx->cogOpen && !ctx->exitConfirmOpen && !ctx->reportOpen && !ctx->hintOpen
            && !ctx->kofiOpen && !ctx->hostOpen && !ctx->stereoPickOpen
            && ctx->panelFades[FADE_HOST].level <= 0.0f;
}

int wristKeysUp(const XrCtx* ctx) {
    return ctx->pcKeysPosition == PC_KEYS_WRIST && ctx->keysWrist.shown && ctx->hostDrawnWrist
            && wristKeysMay(ctx);
}

int wristKeysDrawn(const XrCtx* ctx) {
    return ctx->pcKeysPosition == PC_KEYS_WRIST && ctx->keysWrist.nearly && wristKeysMay(ctx);
}

float wristKeysHeight(void) {
    return WRIST_KEYS_W * (float)XR_HOST_TEX_H / (float)XR_HOST_TEX_W;
}

void xrHostWristNear(XrCtx* ctx) {
    readMacros(ctx);   // what is wrong with it is said as the sheet opens from the bar
    ctx->hostPage = XR_HOST_PAGE_MAIN;
    ctx->hostConfirm = -1;
    ctx->hostHoverZone = XR_HOST_ZONE_NONE;
}

int xrHostWristZone(XrCtx* ctx, float u, float v) {
    XrHostSheet s = { ctx->hostPage, ctx->macros.count, ctx->hostMacroPage, ctx->hostChosen, ctx->hostInfo.cmdCount,
                      ctx->hostConfirm >= 0, 1 };
    return xrHostSheetZone(&s, u, v);
}

void xrHostWristPress(XrCtx* ctx, int zone, int* tick) {
    int types = ctx->hostPage == XR_HOST_PAGE_PC
            ? xrHostPcCellKind(zone, ctx->hostInfo.cmdCount) == XR_HOST_CELL_COPY
            : ctx->hostPage == XR_HOST_PAGE_EDIT ? zone == XR_HOST_EDIT_ADD || zone == XR_HOST_EDIT_RENAME
            : zone == XR_HOST_CELL_SEND_KEYS;
    if (types && ctx->padMode) {
        setPadMode(ctx, 0, "the PC Keys sheet on the wrist, for the keyboard");
    }
    pressZone(ctx, zone, tick);
}

static int pressZone(XrCtx* ctx, int zone, int* tick) {
    *tick = 0;
    if (zone == XR_HOST_ZONE_NONE) {
        return zone;
    }
    *tick = 1;
    if (zone == XR_HOST_ZONE_CLOSE) {
        xrHostClose(ctx);
        return zone;
    }
    if (zone == XR_HOST_ZONE_PAGE) {
        ctx->hostPage = ctx->hostPage != XR_HOST_PAGE_MAIN ? XR_HOST_PAGE_MAIN : XR_HOST_PAGE_PC;
        ctx->hostConfirm = -1;
        return zone;
    }
    if (zone >= XR_HOST_ZONE_MACROS && zone < XR_HOST_ZONE_MACROS + XR_HOST_MACRO_PAGES) {
        ctx->hostMacroPage = zone - XR_HOST_ZONE_MACROS;
        return zone;
    }
    if (zone == XR_HOST_ZONE_CONFIRM_CANCEL) {
        ctx->hostConfirm = -1;
        return zone;
    }
    if (ctx->hostPage == XR_HOST_PAGE_PC) {
        pcPress(ctx, zone);
        return zone;
    }
    if (ctx->hostPage == XR_HOST_PAGE_EDIT) {
        editPress(ctx, zone);
        return zone;
    }
    XrHostSeq seq;
    int confirm = 0;
    char label[XR_MACRO_NAME + 8];
    if (zone == XR_HOST_ZONE_CONFIRM_SEND) {
        int cell = ctx->hostConfirm;
        ctx->hostConfirm = -1;
        if (xrHostCellSeq(cell, ctx->hostMacroPage, &ctx->macros, &seq, &confirm, label, sizeof(label))
                != XR_HOST_CELL_NONE) {
            play(ctx, &seq, label);
        }
        xrHostClose(ctx);
        return zone;
    }
    int kind = xrHostCellSeq(zone, ctx->hostMacroPage, &ctx->macros, &seq, &confirm, label, sizeof(label));
    if (kind == XR_HOST_CELL_KEYS) {
        // Send keys: the keyboard up, one combo, sent whole
        xrHostClose(ctx);
        typing(ctx, 0, XR_HOSTEDIT_NONE);
        LOGEV("host: send keys, waiting for a combo");
    }
    else if (kind != XR_HOST_CELL_NONE) {
        if (confirm) {
            ctx->hostConfirm = zone;
        }
        else {
            play(ctx, &seq, label);
            xrHostClose(ctx);
        }
    }
    return zone;
}

void xrHostFrame(XrCtx* ctx, float* out, int64_t now, int live) {
    if (!live || ctx->launcher != LAUNCHER_NONE) {
        // Nothing reaches the host: drop the sequence (what it holds is let
        // go of when the stream ends) and the chord
        xrHostRunInit(&ctx->hostRun);
        xrHostChordStop(&ctx->hostChord);
        xrHostComposeStop(&ctx->hostCompose);
        ctx->hostActKind = XR_HOSTACT_NONE;
        ctx->hostEditStep = XR_HOSTEDIT_NONE;
        return;
    }
    if (!ctx->kbOpen && ctx->hostChord.active) {
        xrHostChordStop(&ctx->hostChord);
    }
    // Hide, or nothing reaching the host, ends "Send text to PC" with nothing sent
    if (ctx->hostCompose.active && !ctx->kbOpen) {
        xrHostComposeStop(&ctx->hostCompose);
    }
    // and a macro's keys or name, with nothing saved: back to the page it was asked from
    if (ctx->hostEditStep != XR_HOSTEDIT_NONE && !ctx->hostChord.active && !ctx->hostCompose.active) {
        editShow(ctx);
    }
    if (!xrHostRunBusy(&ctx->hostRun) || out == NULL || out[IN_KEY] >= 0.0f) {
        return;
    }
    XrHostEmit e;
    if (!xrHostRunStep(&ctx->hostRun, (long long)now, &e)) {
        return;
    }
    static const int FLAGS[5] = { KBF_FLAG_CHORD, KBF_FLAG_DOWN, KBF_FLAG_UP, KBF_FLAG_HOLD,
                                  KBF_FLAG_LET };
    out[IN_KEY] = (float)(KB_CODE_VK + e.vk);
    out[IN_KEY_MODS] = (float)((e.mods & KBF_MOD_MASK) | FLAGS[e.kind]);
}
