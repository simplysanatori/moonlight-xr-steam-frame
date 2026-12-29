// Moonlight XR Native: the Host sheet's input and layer side. See xr_host.h.
// GPLv3.
#include "xr_host.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "ui_strings.h"
#include "xr_keyboard.h"
#include "xr_macroedit.h"
#include "xr_native.h"

// macros.ini as it is now, on a page there still is
static int readMacros(XrCtx* ctx) {
    int got = xrMacrosLoadFile(&ctx->macros, NULL, ctx->bindApp);
    int pages = xrHostMacroPages(ctx->macros.count);
    if (ctx->hostMacroPage == XR_HOST_MACRO_PAGE_APP) {
        // empty it is still where the app's first is added
        if (ctx->macros.appCount == 0 && (ctx->hostPage != XR_HOST_PAGE_EDIT || !xrMacroAppOk(ctx->bindApp))) {
            ctx->hostMacroPage = 0;
        }
    }
    else if (ctx->hostMacroPage < 0 || ctx->hostMacroPage >= pages) {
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
    LOGI("macros.ini: %d macros, %d of the app's own", ctx->macros.count, ctx->macros.appCount);
}

void xrHostSetApp(XrCtx* ctx) {
    readMacros(ctx);
    if (ctx->macros.appCount > 0) {
        ctx->hostMacroPage = XR_HOST_MACRO_PAGE_APP;
    }
    ctx->hostConfirm = -1;   // it could be about another app's
    ctx->hostHeld.src = 0;
    xrHostHoldEnd(&ctx->hostHold, 1);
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
    ctx->hostPage = XR_HOST_PAGE_MAIN;
    xrHostLoadMacros(ctx);
    if (ctx->pcKeysPosition == PC_KEYS_FLOAT) {
        ctx->keysFloat = 1;   // native (lane pckeys-160)
        memset(ctx->keysHomeFor, 0, sizeof(ctx->keysHomeFor));
        ctx->hostReady = 1;
        xrHostClose(ctx);
        LOGEV("host sheet open beside the picture");
        return;
    }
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

// ---- the sheet left open beside the picture (lane pckeys-160) ----------------------------------------------

void xrHostToggle(XrCtx* ctx) {
    if (ctx->hostOpen || (ctx->pcKeysPosition == PC_KEYS_FLOAT && ctx->keysFloat)) {
        ctx->keysFloat = 0;
        xrHostClose(ctx);
    }
    else {
        xrHostOpen(ctx);
    }
}

void xrHostPosition(XrCtx* ctx, int position) {
    position = position == PC_KEYS_WRIST || position == PC_KEYS_FLOAT ? position : PC_KEYS_PANEL;
    if (position == ctx->pcKeysPosition) {
        return;
    }
    ctx->pcKeysPosition = position;
    memset(ctx->keysPress, 0, sizeof(ctx->keysPress));
    ctx->keysFloat = 0;
    if (ctx->grabMode == GRAB_KEYSMOVE) {
        ctx->grabMode = GRAB_NONE;
    }
}

// Nothing that takes every ray, and a picture to be beside
static int nothingOver(const XrCtx* ctx) {
    return ctx->launcher == LAUNCHER_NONE && ctx->splash.phase == SPLASH_GONE && !ctx->pickerOpen && !ctx->cogOpen
            && !ctx->exitConfirmOpen && !ctx->reportOpen && !ctx->hintOpen && !ctx->kofiOpen && !ctx->hostOpen
            && !ctx->stereoPickOpen && ctx->panelFades[FADE_HOST].level <= 0.0f
            && !xrSteamKbUp(ctx);   // its ray would press the sheet behind it
}

int keysFloatShown(const XrCtx* ctx) {
    return ctx->pcKeysPosition == PC_KEYS_FLOAT && ctx->keysFloat && nothingOver(ctx);
}

int keysFloatUp(const XrCtx* ctx) {
    return keysFloatShown(ctx) && !ctx->hostDrawnWrist;
}

int keysSheetUp(const XrCtx* ctx) {
    return wristKeysUp(ctx) || keysFloatUp(ctx);
}

#define FLOAT_NEAR 0.85f       // of the way to the picture, and of the panel's size: it looks as large
#define FLOAT_GAP 0.05f        // radians between the picture's edge and the sheet
#define FLOAT_FURTHEST 1.05f   // and the furthest from the middle of what is up, so the head need not turn round

static float wrapped(float a) {
    return atan2f(sinf(a), cosf(a));
}

// What the sheet stands beside: the picture, or the last of the split's screens, which is the picture's right end. It
// is sized by the widest of them. Neither goes by which one is selected.
static SplitPlace besideScreen(XrCtx* ctx) {
    SplitPlace at = { furniturePose(ctx), furnitureWidth(ctx), 0.0f, furnitureCurved(ctx) ? ctx->screenRadius : 0.0f };
    if (ctx->split.live) {
        float widest = 0.0f;
        for (int i = 0; i < splitCount(ctx->split.live); i++) {
            xrSplitPlace(ctx, i, &at);
            widest = fmaxf(widest, fmaxf(at.width, at.height * 16.0f / 9.0f));
        }
        at.width = widest;
    }
    return at;
}

static void placeKey(float key[9], const SplitPlace* at) {
    memcpy(key, &at->pose, 7 * sizeof(float));
    key[7] = at->width;
    key[8] = at->radius;
}

// Right of the picture, or of the rightmost of the split's screens, turned to the head. Read off the head once and
// kept while the picture stays as it is, so it does not sway with the head.
static void floatHome(XrCtx* ctx, const SplitPlace* beside) {
    XrPosef pose = beside->pose;
    float width = beside->width;
    int screens = ctx->split.live ? splitCount(ctx->split.live) : 1;
    SplitPlace places[SPLIT_MAX] = { *beside };
    float key[12 + 9 * SPLIT_MAX] = { 0.0f };
    placeKey(key, beside);
    key[9] = (float)ctx->split.live;
    key[10] = (float)(ctx->headLockedPref && roomEffective(ctx) <= 0);
    key[11] = 1.0f;
    for (int i = 0; i < screens && ctx->split.live; i++) {
        xrSplitPlace(ctx, i, &places[i]);
        placeKey(key + 12 + 9 * i, &places[i]);
    }
    // (another screen selected gives the same place to the last bit or so)
    int same = 1;
    for (size_t i = 0; i < sizeof(key) / sizeof(key[0]); i++) {
        same &= fabsf(key[i] - ctx->keysHomeFor[i]) < 1e-4f;
    }
    if (same) {
        return;
    }
    memcpy(ctx->keysHomeFor, key, sizeof(key));
    Vec3 eye = { ctx->headPos.x, ctx->headPos.y, ctx->headPos.z };
    Vec3 to = { pose.position.x - eye.x, pose.position.y - eye.y, pose.position.z - eye.z };
    float dist = sqrtf(vecDot(to, to));
    float yaw = atan2f(to.x, -to.z), pitch = atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z));
    float lo = 0.0f, hi = 0.0f;   // how far left and right of its middle the picture goes
    for (int i = 0; i < screens; i++) {
        SplitPlace at = places[i];
        for (int side = -1; side <= 1; side += 2) {
            Vec3 edge = { at.width * 0.5f * (float)side, 0.0f, 0.0f };
            if (at.radius > 0.0f) {
                edge.x = curveArcX(at.radius, edge.x);
                edge.z = curveSpanDepth(at.radius, edge.x, edge.x);
            }
            Vec3 p = quatRotate(at.pose.orientation, edge);
            float a = wrapped(atan2f(at.pose.position.x + p.x - eye.x, -(at.pose.position.z + p.z - eye.z)) - yaw);
            lo = fminf(lo, a);
            hi = fmaxf(hi, a);
        }
    }
    dist = fmaxf(dist, 0.3f) * FLOAT_NEAR;
    float half = atanf(width * HOST_WIDTH_FRAC * FLOAT_NEAR * 0.5f / dist);
    yaw += fminf(hi + FLOAT_GAP + half, (lo + hi) * 0.5f + FLOAT_FURTHEST);
    Vec3 z = { -sinf(yaw) * cosf(pitch), -sinf(pitch), cosf(yaw) * cosf(pitch) }, up = { 0.0f, 1.0f, 0.0f };
    Vec3 x = vecNorm(vecCross(up, z));
    ctx->keysPose.position = (XrVector3f){ eye.x - z.x * dist, eye.y - z.y * dist, eye.z - z.z * dist };
    ctx->keysPose.orientation = quatFromBasis(x, vecCross(z, x), z);
}

void keysFloatPlace(XrCtx* ctx) {
    int head = ctx->headLockedPref && roomEffective(ctx) <= 0;
    if (head != ctx->keysHead) {
        ctx->keysHead = head;
        ctx->keysMoved = 0;   // where it was left was in the other frame
    }
    float scale = ctx->keysMoved && ctx->keysScale > 0.0f ? ctx->keysScale : 1.0f;
    SplitPlace beside = besideScreen(ctx);
    ctx->keysW = beside.width * HOST_WIDTH_FRAC * FLOAT_NEAR * scale;
    ctx->keysH = ctx->keysW * (float)XR_HOST_TEX_H / (float)XR_HOST_TEX_W;
    if (ctx->keysMoved) {
        ctx->keysPose = ctx->keysMovedPose;
        memset(ctx->keysHomeFor, 0, sizeof(ctx->keysHomeFor));   // beside the picture afresh, once it is put back
        return;
    }
    floatHome(ctx, &beside);
}

// The sheet as it is now, for its zones and cells
static XrHostSheet sheetNow(const XrCtx* ctx, int wrist) {
    const XrMacro* chosen = xrMacroAt(&ctx->macros, ctx->hostChosen);
    return (XrHostSheet){ ctx->hostPage, ctx->macros.count, ctx->hostMacroPage, ctx->hostChosen, ctx->hostInfo.cmdCount,
                          ctx->hostConfirm >= 0, wrist, chosen != NULL && xrMacroCanHold(chosen),
                          ctx->macros.appCount, xrMacroAppOk(ctx->bindApp) };
}

int xrHostZone(XrCtx* ctx, float u, float v) {
    XrHostSheet s = sheetNow(ctx, 0);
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

// One change to macros.ini as it is now, whoever wrote it last, to one of the app's own macros (hostEditApp) or of the
// others; the macros read again. Says so if it cannot be.
static int editFile(XrCtx* ctx, int action, const char* name, const char* with) {
    char path[1024];
    const char* app = ctx->hostEditApp ? ctx->bindApp : NULL;
    char* was = xrMacroFileRead(xrMacrosDefaultPath(path, sizeof(path)));
    char* text = was == NULL ? NULL
               : action == XR_HOST_EDIT_ADD ? xrMacroTextAdd(was, app, name, with)
               : action == XR_HOST_EDIT_RENAME ? xrMacroTextRename(was, app, name, with)
               : action == XR_HOST_EDIT_HOLD ? xrMacroTextHold(was, app, name, with != NULL)
               : action == XR_HOST_EDIT_REMOVE ? xrMacroTextRemove(was, app, name)
               : xrMacroTextSwap(was, app, name, with);
    int ok = text != NULL && xrMacroFileWrite(path, text);
    free(was);
    free(text);
    readMacros(ctx);
    if (!ok) {
        xrPanelsNotice(ctx, ui_str(UIS_HOST_EDIT_FAILED));
    }
    LOGEV("macros.ini: %s, %d macros, %d of the app's own", ok ? "saved" : "not saved", ctx->macros.count, ctx->macros.appCount);
    return ok;
}

// The macro of that name picked, of the app's own or the others as hostEditApp says, and its page showing
static void choose(XrCtx* ctx, const char* name) {
    ctx->hostChosen = -1;
    for (int i = ctx->hostEditApp ? XR_MACRO_APP : 0; xrMacroAt(&ctx->macros, i) != NULL; i++) {
        if (strcmp(ctx->macros.macro[i].name, name) == 0) {
            ctx->hostChosen = i;
            ctx->hostMacroPage = i / XR_HOST_MACRO_SLOTS;
        }
    }
}

// Back to the page that edits them, once the keyboard is done with
static void editShow(XrCtx* ctx) {
    int page = ctx->hostMacroPage;
    ctx->hostEditStep = XR_HOSTEDIT_NONE;
    if (ctx->pcKeysPosition == PC_KEYS_PANEL && !ctx->hostOpen) {
        xrHostOpen(ctx);
    }
    ctx->hostMacroPage = page;   // the app's, with none on it yet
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
        if (!xrMacroNameClean(&ctx->macros, ctx->hostEditApp, typed, -1, name)
                && !xrMacroNameClean(&ctx->macros, ctx->hostEditApp, ctx->hostEditName, -1, name)) {
            return;
        }
        editFile(ctx, XR_HOST_EDIT_ADD, name, ctx->hostEditSteps);
    }
    else {
        choose(ctx, ctx->hostEditName);
        if (!xrMacroNameClean(&ctx->macros, ctx->hostEditApp, typed, ctx->hostChosen, name)
                || strcmp(name, ctx->hostEditName) == 0) {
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
    const XrMacro* chosen = xrMacroAt(&ctx->macros, n);
    if (chosen != NULL) {
        snprintf(name, sizeof(name), "%s", chosen->name);
    }
    ctx->hostEditApp = n >= XR_MACRO_APP;
    if (zone == XR_HOST_ZONE_CONFIRM_SEND) {
        ctx->hostConfirm = -1;
        if (name[0] != '\0') {
            editFile(ctx, XR_HOST_EDIT_REMOVE, name, NULL);
        }
        return 1;
    }
    XrHostSheet sheet = sheetNow(ctx, 0);
    int kind = xrHostEditCellKind(&sheet, zone);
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
            ctx->hostEditApp = ctx->hostMacroPage == XR_HOST_MACRO_PAGE_APP;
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
        case XR_HOST_EDIT_HOLD:
            editFile(ctx, zone, name, xrHostSeqHolds(&chosen->seq) ? NULL : "hold");
            choose(ctx, name);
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

// ---- the sheet on a wrist (lane deck-160) ---------------------------------------------------------

int wristKeysMay(const XrCtx* ctx) {
    return ctx->launcher == LAUNCHER_NONE && ctx->splash.phase == SPLASH_GONE && ctx->grabMode == GRAB_NONE
            && (ctx->pointerSource == POINTER_SOURCE_CONTROLLER || ctx->padMode || ctx->motion.live)
            && !ctx->pickerOpen && !ctx->cogOpen && !ctx->exitConfirmOpen && !ctx->reportOpen && !ctx->hintOpen
            && !ctx->kofiOpen && !ctx->hostOpen && !ctx->stereoPickOpen && !xrSteamKbUp(ctx)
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
    ctx->hostPage = XR_HOST_PAGE_MAIN;
    readMacros(ctx);   // what is wrong with it is said as the sheet opens from the bar
    ctx->hostConfirm = -1;
    ctx->hostHoverZone = XR_HOST_ZONE_NONE;
}

int xrHostWristZone(XrCtx* ctx, float u, float v) {
    XrHostSheet s = sheetNow(ctx, 1);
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
        ctx->keysFloat = 0;
        xrHostClose(ctx);
        return zone;
    }
    if (zone == XR_HOST_ZONE_PAGE) {
        ctx->hostPage = ctx->hostPage != XR_HOST_PAGE_MAIN ? XR_HOST_PAGE_MAIN : XR_HOST_PAGE_PC;
        ctx->hostConfirm = -1;
        if (ctx->hostMacroPage == XR_HOST_MACRO_PAGE_APP && ctx->macros.appCount == 0) {
            ctx->hostMacroPage = 0;   // its button is not there but where they are edited
        }
        return zone;
    }
    if (zone >= XR_HOST_ZONE_MACROS && zone <= XR_HOST_ZONE_MACROS + XR_HOST_MACRO_PAGE_APP) {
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
    if (kind == XR_HOST_CELL_MACRO && xrHostSeqHolds(&seq)) {
        return zone;   // only a trigger that is down on it holds it (xrHostHoldPress)
    }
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

int xrHostKeyHeld(int mods) {
    return (mods & (KBF_FLAG_DOWN | KBF_FLAG_UP | KBF_FLAG_CHORD | KBF_FLAG_HOLD | KBF_FLAG_LET)) != 0;
}

static void putKey(float* out, const XrHostEmit* e) {
    static const int FLAGS[5] = { KBF_FLAG_CHORD, KBF_FLAG_DOWN, KBF_FLAG_UP, KBF_FLAG_HOLD,
                                  KBF_FLAG_LET };
    out[IN_KEY] = (float)(KB_CODE_VK + e->vk);
    out[IN_KEY_MODS] = (float)((e->mods & KBF_MOD_MASK) | FLAGS[e->kind]);
}

// The next key of the sequence into the key slot, if it is free
static void runStep(XrCtx* ctx, float* out, int64_t now) {
    if (!xrHostRunBusy(&ctx->hostRun) || out == NULL || out[IN_KEY] >= 0.0f) {
        return;
    }
    XrHostEmit e;
    if (!xrHostRunStep(&ctx->hostRun, (long long)now, &e)) {
        return;
    }
    if (e.kind == XR_HOST_EMIT_LET) {
        e.mods &= ~xrHostHoldMods(&ctx->hostHold);
    }
    putKey(out, &e);
}

// ---- a macro held down (hold: steps) ----------------------------------------------------------------------

int xrHostHoldPress(XrCtx* ctx, int zone, int src) {
    XrHostSeq seq;
    int confirm = 0;
    char label[XR_MACRO_NAME];
    if (ctx->hostPage != XR_HOST_PAGE_MAIN || ctx->hostConfirm >= 0
            || xrHostCellSeq(zone, ctx->hostMacroPage, &ctx->macros, &seq, &confirm, label, sizeof(label))
                    != XR_HOST_CELL_MACRO || !xrHostSeqHolds(&seq)) {
        return 0;
    }
    if (ctx->hostHeld.src == 0 && xrHostHoldStart(&ctx->hostHold, &seq)) {
        memset(&ctx->hostHeld, 0, sizeof(ctx->hostHeld));
        ctx->hostHeld.src = src + 1;
        ctx->hostHeld.cell = zone;
        ctx->hostHeld.page = ctx->hostMacroPage;
        LOGEV("host holds %s", label);
    }
    return 1;
}

int xrHostHolding(const XrCtx* ctx) {
    return ctx->hostHeld.src != 0 || ctx->hostHold.down > 0 || xrHostHoldMods(&ctx->hostHold) != 0;
}

// Its keys, one event a frame. Not asked for by this frame's pass, it is over: they come up
static void holdStep(XrCtx* ctx, float* out, int live) {
    if (ctx->hostHeld.src != 0 && (!live || !ctx->hostHeld.asked)) {
        ctx->hostHeld.src = 0;
        xrHostHoldEnd(&ctx->hostHold, !live);
        LOGEV("host lets go of what it held%s", live ? "" : ", nothing is read any more");
    }
    ctx->hostHeld.asked = 0;
    XrHostEmit e;
    if (out != NULL && out[IN_KEY] < 0.0f && xrHostHoldStep(&ctx->hostHold, &e)) {
        e.mods |= ctx->kbMods;
        putKey(out, &e);
    }
}

void xrHostFrame(XrCtx* ctx, float* out, int64_t now, int live) {
    live = live && ctx->launcher == LAUNCHER_NONE;
    holdStep(ctx, out, live);
    if (!live) {
        // Nothing more is typed: the chord is dropped, and the sequence but for what it holds,
        // which comes up a key a frame. The stream may well go on (SteamVR's menu)
        xrHostRunAbort(&ctx->hostRun);
        runStep(ctx, out, now);
        // The keyboard goes with what it was up for, or what is typed on it next would go to the PC. The report
        // sheet has it for itself.
        if ((ctx->hostChord.active || ctx->hostCompose.active) && !ctx->reportOpen) {
            ctx->kbOpen = 0;
        }
        xrHostChordStop(&ctx->hostChord);
        xrHostComposeStop(&ctx->hostCompose);
        ctx->hostActKind = XR_HOSTACT_NONE;
        if (ctx->launcher != LAUNCHER_NONE) {
            ctx->hostEditStep = XR_HOSTEDIT_NONE;   // with the focus only gone for now, its page comes back below
        }
        return;
    }
    if (!ctx->kbOpen && ctx->hostChord.active) {
        xrHostChordStop(&ctx->hostChord);
    }
    // Hide, or nothing reaching the host, ends "Send text to PC" with nothing sent
    if (ctx->hostCompose.active && !ctx->kbOpen) {
        xrHostComposeStop(&ctx->hostCompose);
    }
    // and a macro's keys or name, with nothing saved: back to the page it was asked from, once no other panel is up.
    // That one would have the ray with this one drawn over it.
    int other = ctx->pickerOpen || ctx->cogOpen || ctx->exitConfirmOpen || ctx->reportOpen || ctx->hintOpen
            || ctx->kofiOpen || ctx->stereoPickOpen;
    if (ctx->hostEditStep != XR_HOSTEDIT_NONE && !ctx->hostChord.active && !ctx->hostCompose.active && !other) {
        editShow(ctx);
    }
    runStep(ctx, out, now);
}
