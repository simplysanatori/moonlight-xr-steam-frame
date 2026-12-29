// Moonlight XR Native, tests/m4 (lane wave4-apollo, PLAN 4.6, 4b.4, 4b.5): the Host sheet's PC page on
// the input side. The header button flips between the pages; "Paste from PC" asks the app for the host's
// clipboard; a host command asks first and then asks the app to run it by number; "Send text to PC"
// puts the keyboard up as a field of its own (Compact, nothing to the host as keys) and Enter hands the
// text to the app; and a host that is not Apollo has no commands to press. GPLv3.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "scene.h"
#include "xr_host.h"
#include "xr_keyboard.h"

// A press at the middle of a rectangle (u0, v0, u1, v1) of the sheet
static int pressRect(XrCtx* c, const float r[4], int* tick) {
    return xrHostPress(c, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, tick);
}

static int pressCell(XrCtx* c, int cell, int* tick) {
    float r[4];
    xrHostCellRect(cell, r);
    return pressRect(c, r, tick);
}

static void toPcPage(XrCtx* c) {
    float r[4];
    int tick = 0;
    xrHostPageRect(r);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_PAGE && tick == 1);
}

static void apollo(XrCtx* c, int commands) {
    memset(&c->hostInfo, 0, sizeof(c->hostInfo));
    c->hostInfo.apollo = 1;
    c->hostInfo.clipRead = c->hostInfo.clipSet = 1;
    c->hostInfo.cmdCount = commands;
    c->hostInfo.cmdWhy = commands ? XR_HOSTINFO_OK : XR_HOSTINFO_NONE_SET;
    static const char* const NAMES[3] = { "Bubbles", "Sleep PC", "Lock PC" };
    for (int i = 0; i < commands && i < 3; i++) snprintf(c->hostInfo.cmd[i], XR_HOST_CMD_NAME, "%s", NAMES[i]);
}

static void testPages(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    apollo(c, 3);
    xrHostOpen(c);
    CHECK(c->hostOpen && c->hostPage == XR_HOST_PAGE_MAIN && c->hostActKind == XR_HOSTACT_NONE);

    // the main page's Send keys cell is not on the PC page
    float send[4];
    xrHostCellRect(XR_HOST_CELL_SEND_KEYS, send);
    float u = (send[0] + send[2]) * 0.5f, v = (send[1] + send[3]) * 0.5f;
    CHECK(xrHostZone(c, u, v) == XR_HOST_CELL_SEND_KEYS);
    toPcPage(c);
    CHECK(c->hostPage == XR_HOST_PAGE_PC && c->hostOpen);
    CHECK(xrHostZone(c, u, v) == XR_HOST_ZONE_NONE);
    // and back
    toPcPage(c);
    CHECK(c->hostPage == XR_HOST_PAGE_MAIN);
    CHECK(xrHostZone(c, u, v) == XR_HOST_CELL_SEND_KEYS);

    // opening again starts on the main page
    toPcPage(c);
    xrHostClose(c);
    xrHostOpen(c);
    CHECK(c->hostPage == XR_HOST_PAGE_MAIN);
}

static void testPaste(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    apollo(c, 3);
    xrHostOpen(c);
    toPcPage(c);
    int tick = 0;
    CHECK(pressCell(c, XR_HOST_PC_PASTE, &tick) == XR_HOST_PC_PASTE && tick == 1);
    CHECK(c->hostActKind == XR_HOSTACT_PASTE && !c->hostOpen);
    CHECK(!c->hostCompose.active);
}

static void testCommands(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    apollo(c, 3);
    xrHostOpen(c);
    toPcPage(c);
    int tick = 0;
    // a command asks first, naming nothing yet to the app
    CHECK(pressCell(c, XR_HOST_PC_CMD_FIRST + 1, &tick) == XR_HOST_PC_CMD_FIRST + 1);
    CHECK(c->hostConfirm == XR_HOST_PC_CMD_FIRST + 1 && c->hostActKind == XR_HOSTACT_NONE && c->hostOpen);
    // with the question up, the page button is not a zone
    float r[4];
    xrHostPageRect(r);
    CHECK(xrHostZone(c, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f) == XR_HOST_ZONE_NONE);
    // Cancel changes nothing
    xrHostConfirmCancelRect(r);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_CONFIRM_CANCEL);
    CHECK(c->hostConfirm == -1 && c->hostActKind == XR_HOSTACT_NONE && c->hostOpen);
    // Run: the second command, by its number, and the sheet goes away
    CHECK(pressCell(c, XR_HOST_PC_CMD_FIRST + 1, &tick) == XR_HOST_PC_CMD_FIRST + 1);
    xrHostConfirmSendRect(r);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_CONFIRM_SEND);
    CHECK(c->hostActKind == XR_HOSTACT_CMD && c->hostActArg == 1 && strcmp(c->hostActText, "Sleep PC") == 0);
    CHECK(c->hostConfirm == -1 && !c->hostOpen);

    // only the commands the host listed are cells
    scene_reset(s);
    c->hostActKind = XR_HOSTACT_NONE;
    apollo(c, 1);
    xrHostOpen(c);
    toPcPage(c);
    xrHostCellRect(XR_HOST_PC_CMD_FIRST + 1, r);
    CHECK(xrHostZone(c, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f) == XR_HOST_ZONE_NONE);
    CHECK(pressCell(c, XR_HOST_PC_CMD_FIRST + 1, &tick) == XR_HOST_ZONE_NONE && c->hostConfirm == -1);

    // a host that is not Apollo has none; the clipboard entries are still there to say why not
    memset(&c->hostInfo, 0, sizeof(c->hostInfo));
    c->hostInfo.cmdWhy = XR_HOSTINFO_NOT_APOLLO;
    CHECK(pressCell(c, XR_HOST_PC_CMD_FIRST, &tick) == XR_HOST_ZONE_NONE && c->hostConfirm == -1);
    CHECK(pressCell(c, XR_HOST_PC_PASTE, &tick) == XR_HOST_PC_PASTE && c->hostActKind == XR_HOSTACT_PASTE);
    c->hostActKind = XR_HOSTACT_NONE;
}

static void testCompose(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    apollo(c, 3);
    xrKeyboardSetLayout(c, NULL, KB_LAYOUT_FULL);
    CHECK(xrKeyboardLayout(c) == KB_LAYOUT_FULL);
    xrHostOpen(c);
    toPcPage(c);
    int tick = 0;
    CHECK(pressCell(c, XR_HOST_PC_COPY, &tick) == XR_HOST_PC_COPY);
    CHECK(!c->hostOpen && c->hostCompose.active && c->kbOpen && c->hostActKind == XR_HOSTACT_NONE);
    // the keyboard is the Compact one, QWERTY, for as long as it takes the text
    xrKeyboardSync(c, NULL);
    CHECK(xrKeyboardLayout(c) == KB_LAYOUT_COMPACT && xrKeyboardMap(c) == KB_MAP_QWERTY);

    CHECK(xrHostComposeFeed(c, 'h') == 1 && xrHostComposeFeed(c, 'i') == 1 && xrHostComposeFeed(c, 'x') == 1);
    CHECK(strcmp(c->hostCompose.text, "hix") == 0);
    CHECK(xrHostComposeFeed(c, 8) == 1 && strcmp(c->hostCompose.text, "hi") == 0);
    // keys that are not characters are the field's too, so they never reach the host
    CHECK(xrHostComposeFeed(c, KB_CODE_VK + 0x41) == 1 && strcmp(c->hostCompose.text, "hi") == 0);
    CHECK(xrHostComposeFeed(c, 0xE9) == 1 && strcmp(c->hostCompose.text, "hi\xC3\xA9") == 0);
    // Enter hands the text to the app and puts the keyboard away
    CHECK(xrHostComposeFeed(c, 13) == 1);
    CHECK(c->hostActKind == XR_HOSTACT_COPY && strcmp(c->hostActText, "hi\xC3\xA9") == 0);
    CHECK(!c->hostCompose.active && !c->kbOpen);
    xrKeyboardSync(c, NULL);
    CHECK(xrKeyboardLayout(c) == KB_LAYOUT_FULL);   // the choice comes back
    // nothing composing: the key is the keyboard's
    CHECK(xrHostComposeFeed(c, 'a') == 0);
    c->hostActKind = XR_HOSTACT_NONE;

    // Enter with nothing typed sends nothing
    xrHostOpen(c);
    toPcPage(c);
    pressCell(c, XR_HOST_PC_COPY, &tick);
    CHECK(xrHostComposeFeed(c, 13) == 1 && c->hostActKind == XR_HOSTACT_NONE && !c->hostCompose.active);

    // Hide (the keyboard put away) or nothing reaching the host ends it with nothing sent
    xrHostOpen(c);
    toPcPage(c);
    pressCell(c, XR_HOST_PC_COPY, &tick);
    xrHostComposeFeed(c, 'a');
    c->kbOpen = 0;
    float out[IN_SLOTS];
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    xrHostFrame(c, out, 1000, 1);
    CHECK(!c->hostCompose.active && c->hostActKind == XR_HOSTACT_NONE);
    xrHostOpen(c);
    toPcPage(c);
    pressCell(c, XR_HOST_PC_COPY, &tick);
    xrHostComposeFeed(c, 'a');
    xrHostFrame(c, NULL, 2000, 0);
    CHECK(!c->hostCompose.active);
    xrKeyboardSync(c, NULL);
}

// The header has two buttons, the same on both pages (PC VR was taken out): Close shuts the sheet from
// either page, and a press between the page button and Close does nothing
static void testHeader(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    apollo(c, 3);
    xrHostOpen(c);
    float r[4], page[4];
    int tick = 0;
    xrHostCloseRect(r);
    xrHostPageRect(page);
    float gap[4] = { page[2], r[1], r[0], r[3] };
    CHECK(pressRect(c, gap, &tick) == XR_HOST_ZONE_NONE && c->hostOpen && c->hostConfirm == -1);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_CLOSE && !c->hostOpen);
    xrHostOpen(c);
    toPcPage(c);
    CHECK(c->hostPage == XR_HOST_PAGE_PC && c->hostConfirm == -1);
    CHECK(pressRect(c, gap, &tick) == XR_HOST_ZONE_NONE && c->hostOpen && c->hostActKind == XR_HOSTACT_NONE);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_CLOSE && !c->hostOpen && c->hostActKind == XR_HOSTACT_NONE);
}

// The macros, their pages and the page that edits them (lane pckeys-160), macros.ini in a folder of the test's own
static char macrosPath[128];

static void macrosAre(const char* text) {
    FILE* f = fopen(macrosPath, "w");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static int fileIs(const char* want) {
    char got[4096] = "";
    FILE* f = fopen(macrosPath, "r");
    size_t n = f != NULL ? fread(got, 1, sizeof(got) - 1, f) : 0;
    if (f != NULL) fclose(f);
    got[n] = '\0';
    if (strcmp(got, want) != 0) fprintf(stderr, "macros.ini is:\n%s\n", got);
    return strcmp(got, want) == 0;
}

static void type(XrCtx* c, const char* text) {
    for (const char* p = text; *p != '\0'; p++) CHECK(xrHostComposeFeed(c, *p) == 1);
}

// A key of the keyboard by its code, through the press the input code makes
static void pressKey(XrCtx* c, int code) {
    float out[IN_SLOTS];
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    xrKeyboardSync(c, out);
    int key = -1;
    // on whichever of the keyboard's pages it is (Ctrl is behind ?123)
    for (int page = 0; page < (int)(sizeof(c->kbCodes) / sizeof(c->kbCodes[0])) && key < 0; page++) {
        for (int i = 0; i < KB_MAX_KEYS && key < 0; i++) {
            if (c->kbCodes[page][i] == code) {
                key = i;
                c->kbState = page;
            }
        }
    }
    CHECK(key >= 0);
    CHECK(xrKeyboardPress(c, out, key, HAND_RIGHT, 1000) == 1);
    CHECK(out[IN_KEY] < 0.0f && !xrHostRunBusy(&c->hostRun));   // nothing of it to the PC
}

static void toEditPage(XrCtx* c) {
    int tick = 0;
    toPcPage(c);
    CHECK(pressCell(c, XR_HOST_PC_EDIT, &tick) == XR_HOST_PC_EDIT && c->hostPage == XR_HOST_PAGE_EDIT && c->hostOpen);
    CHECK(c->hostChosen == -1);
}

static void testMacroPages(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    char text[1024];
    int len = 0, tick = 0;
    float r[4];
    for (int i = 1; i <= 19; i++) len += snprintf(text + len, sizeof(text) - (size_t)len, "M%d = F%d\n", i, i);
    macrosAre(text);
    xrHostOpen(c);
    CHECK(c->macros.count == 19 && c->hostMacroPage == 0);
    xrHostMacroPageRect(2, 3, 0, r);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_MACROS + 2 && tick == 1 && c->hostMacroPage == 2 && c->hostOpen);
    // the nineteenth: F19
    CHECK(pressCell(c, XR_HOST_MACRO_FIRST + 2, &tick) == XR_HOST_MACRO_FIRST + 2 && !c->hostOpen);
    CHECK(xrHostRunBusy(&c->hostRun) && c->hostRun.seq.step[0].vk == 0x82);
    xrHostRunInit(&c->hostRun);
    // the page is kept while there is one, and then the last there is
    xrHostOpen(c);
    CHECK(c->hostMacroPage == 2);
    CHECK(pressCell(c, XR_HOST_MACRO_FIRST + 3, &tick) == XR_HOST_ZONE_NONE);
    macrosAre("A = F5\n");
    xrHostClose(c);
    xrHostOpen(c);
    CHECK(c->hostMacroPage == 0);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_NONE);
    xrHostClose(c);
}

static void testEditing(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    c->pcKeysPosition = PC_KEYS_PANEL;
    xrKeyboardSetLayout(c, NULL, KB_LAYOUT_COMPACT);
    float r[4], out[IN_SLOTS];
    int tick = 0;
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    // The first one ever: Add, its keys on the keyboard, its name
    unlink(macrosPath);
    xrHostOpen(c);
    memset(&c->hostInfo, 0, sizeof(c->hostInfo));   // a Sunshine PC, nothing on the clipboard page to use
    toEditPage(c);
    CHECK(pressCell(c, XR_HOST_EDIT_RENAME, &tick) == XR_HOST_ZONE_NONE);   // nothing to rename
    CHECK(pressCell(c, XR_HOST_EDIT_ADD, &tick) == XR_HOST_EDIT_ADD);
    CHECK(!c->hostOpen && c->kbOpen && c->hostChord.active && c->hostEditStep == XR_HOSTEDIT_KEYS);
    pressKey(c, KB_CODE_CTRL);
    CHECK(c->hostEditStep == XR_HOSTEDIT_KEYS);
    pressKey(c, 'm');
    CHECK(c->hostEditStep == XR_HOSTEDIT_NAME && c->hostCompose.active && !c->hostChord.active && c->kbOpen);
    type(c, "Mute = mic");
    CHECK(xrHostComposeFeed(c, 13) == 1);
    CHECK(fileIs("[macros]\nMute  mic = ctrl+M\n") && c->hostActKind == XR_HOSTACT_NONE);
    CHECK(c->hostOpen && c->hostPage == XR_HOST_PAGE_EDIT && !c->kbOpen && c->hostChosen == 0 && c->hostEditStep == 0);
    // No name typed: called by its keys
    pressCell(c, XR_HOST_EDIT_ADD, &tick);
    pressKey(c, 'x');
    CHECK(xrHostComposeFeed(c, 13) == 1);
    CHECK(fileIs("[macros]\nMute  mic = ctrl+M\nX = X\n") && c->hostChosen == 1);
    // Moved, renamed (from the name it has), and picked still
    CHECK(pressCell(c, XR_HOST_EDIT_RIGHT, &tick) == XR_HOST_ZONE_NONE);
    CHECK(pressCell(c, XR_HOST_EDIT_LEFT, &tick) == XR_HOST_EDIT_LEFT);
    CHECK(fileIs("[macros]\nX = X\nMute  mic = ctrl+M\n") && c->hostChosen == 0 && c->hostOpen);
    CHECK(pressCell(c, XR_HOST_EDIT_RENAME, &tick) == XR_HOST_EDIT_RENAME);
    CHECK(c->kbOpen && c->hostCompose.active && strcmp(c->hostCompose.text, "X") == 0);
    type(c, "ray");
    CHECK(xrHostComposeFeed(c, 13) == 1);
    CHECK(fileIs("[macros]\nXray = X\nMute  mic = ctrl+M\n") && c->hostChosen == 0 && c->hostOpen);
    // Held for as long as it is pressed, and tapped again; a press of it on the main page is no tap then
    CHECK(pressCell(c, XR_HOST_EDIT_HOLD, &tick) == XR_HOST_EDIT_HOLD);
    CHECK(fileIs("[macros]\nXray = hold:X\nMute  mic = ctrl+M\n") && c->hostChosen == 0 && c->hostOpen);
    c->hostPage = XR_HOST_PAGE_MAIN;
    CHECK(pressCell(c, XR_HOST_MACRO_FIRST, &tick) == XR_HOST_MACRO_FIRST && !xrHostRunBusy(&c->hostRun) && c->hostOpen);
    CHECK(xrHostHoldPress(c, XR_HOST_MACRO_FIRST, HAND_RIGHT) && !xrHostHoldPress(c, XR_HOST_MACRO_FIRST + 1, HAND_RIGHT)
          && !xrHostHoldPress(c, 0, HAND_RIGHT) && !xrHostHoldPress(c, XR_HOST_ZONE_CLOSE, HAND_RIGHT));
    CHECK(c->hostHeld.src == HAND_RIGHT + 1 && c->hostHeld.cell == XR_HOST_MACRO_FIRST && xrHostHolding(c));
    for (int i = 0; i < 3; i++) {
        out[IN_KEY] = -1.0f;
        xrHostFrame(c, out, 1000, 0);   // the session gone, as xr_session.c lets go of it then
    }
    CHECK(!xrHostHolding(c));
    out[IN_KEY] = -1.0f;
    c->hostPage = XR_HOST_PAGE_EDIT;
    CHECK(!xrHostHoldPress(c, XR_HOST_MACRO_FIRST, HAND_RIGHT));   // there it is picked
    CHECK(pressCell(c, XR_HOST_EDIT_HOLD, &tick) == XR_HOST_EDIT_HOLD);
    CHECK(fileIs("[macros]\nXray = X\nMute  mic = ctrl+M\n") && c->hostChosen == 0);
    // Removed, once the question is answered; Cancel first
    CHECK(pressCell(c, XR_HOST_MACRO_FIRST + 1, &tick) == XR_HOST_MACRO_FIRST + 1 && c->hostChosen == 1);
    CHECK(!xrHostRunBusy(&c->hostRun));   // here a macro is picked, not sent
    CHECK(pressCell(c, XR_HOST_EDIT_REMOVE, &tick) == XR_HOST_EDIT_REMOVE && c->hostConfirm >= 0);
    xrHostConfirmCancelRect(r);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_CONFIRM_CANCEL && c->macros.count == 2 && c->hostChosen == 1);
    pressCell(c, XR_HOST_EDIT_REMOVE, &tick);
    xrHostConfirmSendRect(r);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_CONFIRM_SEND);
    CHECK(fileIs("[macros]\nXray = X\n") && c->macros.count == 1 && c->hostChosen == -1 && c->hostOpen);
    CHECK(c->hostConfirm == -1);
    // Hide on the way: nothing saved, and the page is back
    for (int k = 0; k < 2; k++) {
        CHECK(pressCell(c, XR_HOST_EDIT_ADD, &tick) == XR_HOST_EDIT_ADD);
        if (k) pressKey(c, 'z');
        c->kbOpen = 0;
        xrHostFrame(c, out, 1000, 1);
        CHECK(c->hostEditStep == 0 && !c->hostChord.active && !c->hostCompose.active && c->hostOpen
              && c->hostPage == XR_HOST_PAGE_EDIT);
    }
    // Gamepad mode on the way: every panel goes, and the page does not come back for the keyboard that went
    c->inputReady = 1;
    c->sessionState = XR_SESSION_STATE_FOCUSED;
    for (int k = 0; k < 3; k++) {
        if (k == 2) c->hostChosen = 0;
        CHECK(pressCell(c, k == 2 ? XR_HOST_EDIT_RENAME : XR_HOST_EDIT_ADD, &tick) != XR_HOST_ZONE_NONE);
        if (k == 1) pressKey(c, 'z');
        c->padMode = c->padPutAway = 1;
        xrPointerFrameStep(c, 1000 + k, 0, out);
        xrPointerFrameStep(c, 1001 + k, 0, out);
        CHECK(!c->hostOpen && c->hostEditStep == 0 && !c->hostChord.active && !c->hostCompose.active && !panelUp(c));
        c->padMode = 0;
        xrHostOpen(c);
        toEditPage(c);
    }
    c->inputReady = 0;
    c->sessionState = XR_SESSION_STATE_UNKNOWN;
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
    // Send keys after an Add left off is Send keys
    pressCell(c, XR_HOST_EDIT_ADD, &tick);
    c->hostOpen = 1;
    c->hostPage = XR_HOST_PAGE_MAIN;
    CHECK(pressCell(c, XR_HOST_CELL_SEND_KEYS, &tick) == XR_HOST_CELL_SEND_KEYS && c->hostEditStep == 0 && c->hostChord.active);
    c->kbOpen = 0;
    xrHostFrame(c, out, 1000, 1);
    CHECK(!c->hostOpen && fileIs("[macros]\nXray = X\n"));
    // Changed by hand meanwhile: the file as it is now is what is changed
    xrHostOpen(c);
    toEditPage(c);
    macrosAre("# by hand\nXray = Y\nNew = Z\n");
    pressCell(c, XR_HOST_MACRO_FIRST, &tick);
    CHECK(pressCell(c, XR_HOST_EDIT_RENAME, &tick) == XR_HOST_EDIT_RENAME);
    type(c, "s");
    xrHostComposeFeed(c, 13);
    CHECK(fileIs("# by hand\nXrays = Y\nNew = Z\n") && c->macros.count == 2);
    xrHostClose(c);
    unlink(macrosPath);
}

// The macros of the app being streamed (1.6.0): their page comes first, and is the one its own are written from
static void testApp(Scene* s) {
    XrCtx* c = s->ctx;
    scene_reset(s);
    c->pcKeysPosition = PC_KEYS_PANEL;
    xrKeyboardSetLayout(c, NULL, KB_LAYOUT_COMPACT);
    float r[4], out[IN_SLOTS];
    int tick = 0;
    for (int i = 0; i < IN_SLOTS; i++) out[i] = -1.0f;
#define OTHER "[app \"Other\"]\nMap = m   # another's\n"
    macrosAre("Save = F5\n" OTHER);
    xrBindSetApp(c, "Elden Ring");
    xrHostOpen(c);
    CHECK(c->hostMacroPage == 0 && c->macros.count == 1 && c->macros.appCount == 0);
    float app[4], first[4];
    xrHostMacroPageRect(XR_HOST_MACRO_PAGE_APP, 1, 1, app);
    xrHostMacroPageRect(0, 1, 1, first);
    CHECK(pressRect(c, app, &tick) == XR_HOST_ZONE_NONE);   // none yet, so no page of them
    // its first: from its page where macros are edited, a name the others have too
    toEditPage(c);
    CHECK(pressRect(c, app, &tick) == XR_HOST_ZONE_MACROS + XR_HOST_MACRO_PAGE_APP && c->hostMacroPage == XR_HOST_MACRO_PAGE_APP);
    CHECK(pressCell(c, XR_HOST_MACRO_FIRST, &tick) == XR_HOST_ZONE_NONE);
    pressCell(c, XR_HOST_EDIT_ADD, &tick);
    c->kbOpen = 0;   // Hide: back on that page
    xrHostFrame(c, out, 1000, 1);
    CHECK(c->hostOpen && c->hostPage == XR_HOST_PAGE_EDIT && c->hostMacroPage == XR_HOST_MACRO_PAGE_APP);
    pressCell(c, XR_HOST_EDIT_ADD, &tick);
    pressKey(c, 'g');
    type(c, "Save");
    CHECK(xrHostComposeFeed(c, 13) == 1);
    CHECK(fileIs("Save = F5\n" OTHER "\n[app \"Elden Ring\"]\nSave = G\n"));
    CHECK(c->hostChosen == XR_MACRO_APP && c->hostMacroPage == XR_HOST_MACRO_PAGE_APP && c->macros.appCount == 1);
    pressCell(c, XR_HOST_EDIT_RENAME, &tick);
    CHECK(strcmp(c->hostCompose.text, "Save") == 0);
    type(c, "s");
    CHECK(xrHostComposeFeed(c, 13) == 1);
    CHECK(fileIs("Save = F5\n" OTHER "\n[app \"Elden Ring\"]\nSaves = G\n") && c->hostChosen == XR_MACRO_APP);
    pressCell(c, XR_HOST_EDIT_ADD, &tick);
    pressKey(c, 'x');
    CHECK(xrHostComposeFeed(c, 13) == 1 && c->hostChosen == XR_MACRO_APP + 1);
    CHECK(pressCell(c, XR_HOST_EDIT_LEFT, &tick) == XR_HOST_EDIT_LEFT && c->hostChosen == XR_MACRO_APP);
    CHECK(pressCell(c, XR_HOST_EDIT_HOLD, &tick) == XR_HOST_EDIT_HOLD && c->hostChosen == XR_MACRO_APP);
    CHECK(fileIs("Save = F5\n" OTHER "\n[app \"Elden Ring\"]\nX = hold:X\nSaves = G\n"));
    CHECK(pressCell(c, XR_HOST_EDIT_LEFT, &tick) == XR_HOST_ZONE_NONE);
    // One of the others picked on its page: it is that one that is changed, whatever page shows
    CHECK(pressRect(c, first, &tick) == XR_HOST_ZONE_MACROS && c->hostMacroPage == 0);
    pressCell(c, XR_HOST_MACRO_FIRST, &tick);
    CHECK(c->hostChosen == 0);
    pressRect(c, app, &tick);
    pressCell(c, XR_HOST_EDIT_HOLD, &tick);
    CHECK(fileIs("Save = hold:F5\n" OTHER "\n[app \"Elden Ring\"]\nX = hold:X\nSaves = G\n") && c->hostChosen == 0);
    // The main page has them, and they go to the PC
    c->hostPage = XR_HOST_PAGE_MAIN;
    CHECK(pressRect(c, app, &tick) == XR_HOST_ZONE_MACROS + XR_HOST_MACRO_PAGE_APP);
    CHECK(xrHostHoldPress(c, XR_HOST_MACRO_FIRST, HAND_RIGHT) && c->hostHold.keys[0] == 'X');
    // Another app meanwhile: what the last one's held is let go, and its page is there first
    xrBindSetApp(c, "other");
    CHECK(c->hostHeld.src == 0 && !xrHostHolding(c));
    CHECK(c->hostMacroPage == XR_HOST_MACRO_PAGE_APP && c->macros.appCount == 1);
    CHECK(pressCell(c, XR_HOST_MACRO_FIRST, &tick) == XR_HOST_MACRO_FIRST && xrHostRunBusy(&c->hostRun)
          && c->hostRun.seq.step[0].vk == 'M' && !c->hostOpen);
    xrHostRunInit(&c->hostRun);
    // An app with none: the others' page. One whose name no section can have: no page of its own at all
    xrBindSetApp(c, "Nothing");
    xrHostOpen(c);
    CHECK(c->hostMacroPage == 0 && c->macros.appCount == 0);
    xrBindSetApp(c, "The \"Game\"");
    toEditPage(c);
    CHECK(pressRect(c, app, &tick) == XR_HOST_ZONE_NONE);
    // The last one gone: its page is there to add to, and gone once back
    xrBindSetApp(c, "Other");
    pressCell(c, XR_HOST_MACRO_FIRST, &tick);
    CHECK(c->hostChosen == XR_MACRO_APP);
    pressCell(c, XR_HOST_EDIT_REMOVE, &tick);
    xrHostConfirmSendRect(r);
    pressRect(c, r, &tick);
    CHECK(fileIs("Save = hold:F5\n[app \"Other\"]\n\n[app \"Elden Ring\"]\nX = hold:X\nSaves = G\n"));
    CHECK(c->hostMacroPage == XR_HOST_MACRO_PAGE_APP && c->macros.appCount == 0);
    xrHostPageRect(r);
    CHECK(pressRect(c, r, &tick) == XR_HOST_ZONE_PAGE && c->hostPage == XR_HOST_PAGE_MAIN && c->hostMacroPage == 0);
    // The stream over
    xrBindSetApp(c, "");
    toEditPage(c);
    CHECK(c->hostMacroPage == 0 && pressRect(c, app, &tick) == XR_HOST_ZONE_NONE);
    xrHostClose(c);
    unlink(macrosPath);
#undef OTHER
}

int main(void) {
    char dir[] = "/tmp/mlxr-hostpc-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    snprintf(macrosPath, sizeof(macrosPath), "%s/macros.ini", dir);
    setenv("MLXR_CONFIG_DIR", dir, 1);
    Scene* s = scene_new();
    testMacroPages(s);
    testEditing(s);
    testApp(s);
    rmdir(dir);
    testPages(s);
    testHeader(s);
    testPaste(s);
    testCommands(s);
    testCompose(s);
    scene_free(s);
    return checksDone("m4_hostpc");
}
