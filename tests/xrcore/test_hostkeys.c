// The Host sheet's keys (xr_hostkeys.c): the quick actions, the macros.ini
// parser, the sequence runner, the chord capture and the sheet's zones.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "xr_bind.h"
#include "xr_hostkeys.h"
#include "xr_kbfull.h"
#include "xr_shared.h"

static void testQuick(void) {
    CHECK(XR_HOST_QUICK_COUNT == 11);
    static const struct { const char* label; int mods, vk, confirm; } WANT[XR_HOST_QUICK_COUNT] = {
        { "Esc", 0, 0x1B, 0 },
        { "Win", 0, 0x5B, 0 },
        { "Win+D", KBF_LWIN, 0x44, 0 },
        { "Alt+Enter", KBF_LALT, 0x0D, 0 },
        { "Ctrl+Alt+Tab", KBF_LCTRL | KBF_LALT, 0x09, 0 },
        { "Shift+Tab", KBF_LSHIFT, 0x09, 0 },
        { "Win+G", KBF_LWIN, 0x47, 0 },
        { "Win+Shift+Left", KBF_LWIN | KBF_LSHIFT, 0x25, 0 },
        { "Ctrl+V", KBF_LCTRL, 0x56, 0 },
        { "Ctrl+Shift+Esc", KBF_LCTRL | KBF_LSHIFT, 0x1B, 0 },
        { "Alt+F4", KBF_LALT, 0x73, 1 },
    };
    for (int i = 0; i < XR_HOST_QUICK_COUNT; i++) {
        const XrHostQuick* q = xrHostQuick(i);
        CHECK(q != NULL);
        if (q == NULL) continue;
        CHECK(strcmp(q->label, WANT[i].label) == 0);
        CHECK(q->mods == WANT[i].mods && q->vk == WANT[i].vk && q->confirm == WANT[i].confirm);
        // only the one that closes the window asks first
        CHECK((q->confirm != 0) == (i == XR_HOST_QUICK_COUNT - 1));
        // a cell plays that one tap
        XrHostSeq seq;
        int confirm = -1;
        char label[40];
        CHECK(xrHostCellSeq(i, 0, NULL, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_QUICK);
        CHECK(seq.count == 1 && seq.step[0].kind == XR_HOST_STEP_TAP && seq.step[0].vk == q->vk
              && seq.step[0].mods == q->mods && confirm == q->confirm && strcmp(label, q->label) == 0);
    }
    CHECK(xrHostQuick(-1) == NULL && xrHostQuick(XR_HOST_QUICK_COUNT) == NULL);
    // the names the table uses parse to the same chords as xr_bind's key specs
    CHECK(xrHostModBit(0xA0) == KBF_LSHIFT && xrHostModBit(0x11) == KBF_LCTRL && xrHostModBit(0xA5) == KBF_RALT
          && xrHostModBit(0x5B) == KBF_LWIN && xrHostModBit(0x5C) == KBF_RWIN && xrHostModBit(0x41) == 0);
}

static void testZones(void) {
    // The cells are in a grid inside the sheet and none overlap
    for (int a = 0; a < XR_HOST_CELLS; a++) {
        float ra[4];
        xrHostCellRect(a, ra);
        CHECK(ra[0] >= 0 && ra[1] >= 0 && ra[2] <= 1 && ra[3] <= 1 && ra[2] > ra[0] && ra[3] > ra[1]);
        for (int b = a + 1; b < XR_HOST_CELLS; b++) {
            float rb[4];
            xrHostCellRect(b, rb);
            CHECK(ra[2] <= rb[0] || rb[2] <= ra[0] || ra[3] <= rb[1] || rb[3] <= ra[1]);
        }
        float c[4];
        xrHostCloseRect(c);
        CHECK(ra[2] <= c[0] || c[2] <= ra[0] || ra[3] <= c[1] || c[3] <= ra[1]);
    }
    CHECK(XR_HOST_CELLS == XR_HOST_COLS * XR_HOST_ROWS);
    // kinds
    CHECK(xrHostCellKind(0, 0) == XR_HOST_CELL_QUICK && xrHostCellKind(10, 0) == XR_HOST_CELL_QUICK);
    CHECK(xrHostCellKind(XR_HOST_CELL_SEND_KEYS, 0) == XR_HOST_CELL_KEYS);
    CHECK(xrHostCellKind(XR_HOST_MACRO_FIRST, 0) == XR_HOST_CELL_NONE);
    CHECK(xrHostCellKind(XR_HOST_MACRO_FIRST, 1) == XR_HOST_CELL_MACRO);
    CHECK(xrHostCellKind(XR_HOST_MACRO_FIRST + 1, 1) == XR_HOST_CELL_NONE);
    CHECK(xrHostCellKind(XR_HOST_CELLS, 99) == XR_HOST_CELL_NONE && xrHostCellKind(-1, 99) == XR_HOST_CELL_NONE);
    // the middle of a used cell is that cell; of an empty one, nothing
    for (int i = 0; i < XR_HOST_CELLS; i++) {
        float r[4];
        xrHostCellRect(i, r);
        float u = (r[0] + r[2]) * 0.5f, v = (r[1] + r[3]) * 0.5f;
        CHECK(xrHostZoneAt(u, v, 3, 0) == (xrHostCellKind(i, 3) == XR_HOST_CELL_NONE ? XR_HOST_ZONE_NONE : i));
        // asking first: the cells are out of reach, only the two buttons are zones
        int asking = xrHostZoneAt(u, v, 3, 1);
        CHECK(asking == XR_HOST_ZONE_NONE || asking == XR_HOST_ZONE_CONFIRM_SEND || asking == XR_HOST_ZONE_CONFIRM_CANCEL);
    }
    float r[4];
    xrHostCloseRect(r);
    CHECK(xrHostZoneAt((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, 0, 0) == XR_HOST_ZONE_CLOSE);
    CHECK(xrHostZoneAt((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, 0, 1) == XR_HOST_ZONE_NONE);
    xrHostConfirmSendRect(r);
    CHECK(xrHostZoneAt((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, 0, 1) == XR_HOST_ZONE_CONFIRM_SEND);
    CHECK(xrHostZoneAt((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, 0, 0) != XR_HOST_ZONE_CONFIRM_SEND);
    xrHostConfirmCancelRect(r);
    CHECK(xrHostZoneAt((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, 0, 1) == XR_HOST_ZONE_CONFIRM_CANCEL);
    float box[4], s[4], c[4];
    xrHostConfirmBox(box);
    xrHostConfirmSendRect(s);
    xrHostConfirmCancelRect(c);
    CHECK(s[0] >= box[0] && s[2] <= box[2] && s[1] >= box[1] && s[3] <= box[3]);
    CHECK(c[0] >= box[0] && c[2] <= box[2] && c[1] >= box[1] && c[3] <= box[3] && s[2] <= c[0]);
    CHECK(xrHostZoneAt(0.001f, 0.001f, 3, 0) == XR_HOST_ZONE_NONE);
}

// ---- macros.ini ----------------------------------------------------------------------------------

static XrMacros g_m;

// The hold's events until it has none left, as "+56/2 -56/2 " (a key and its modifiers)
static const char* holdLog(XrHostHold* h) {
    static char log[256];
    XrHostEmit e;
    log[0] = '\0';
    while (xrHostHoldStep(h, &e)) {
        CHECK(e.kind == XR_HOST_EMIT_DOWN || e.kind == XR_HOST_EMIT_UP);
        snprintf(log + strlen(log), sizeof(log) - strlen(log), "%s%X/%d ", e.kind == XR_HOST_EMIT_DOWN ? "+" : "-", e.vk, e.mods);
    }
    return log;
}

// Macros held down (hold: steps, 1.6.0)
static void testHold(void) {
    CHECK(xrMacrosParse(&g_m, "Talk = hold:v\nRadio = hold:ctrl+shift+m ; the raid\nRun = hold:w, HOLD:lshift hold:w\n"
                              "Ctrl = hold:rctrl\nFour = hold:a hold:b hold:c hold:d\nTwice = tab, tab\n") == 6 && g_m.errors == 0);
    for (int i = 0; i < 6; i++) CHECK(xrHostSeqHolds(&g_m.macro[i].seq) == (i < 5) && xrMacroCanHold(&g_m.macro[i]));
    // a version before this one leaves the line out, where a tap instead would be a key nobody asked for
    XrBindAction a;
    char err[120];
    CHECK(!xrBindActionParse("key:hold:v", &a, err, sizeof(err), NULL));
    // what cannot be held: with another step or a question, or more keys than there is room for
    CHECK(xrMacrosParse(&g_m, "A = hold:v, m\nB = m hold:v\nC = !hold:v\nD = hold:v wait:50\nE = hold:a hold:b hold:c hold:d hold:e\n"
                              "F = hold:\nG = hold:nokey\n") == 0 && g_m.errors == 7);
    CHECK(xrMacrosParse(&g_m, "A = !v\nB = v, wait:50\nC = down:v\nD = a b c d e\nE = ctrl+a, b, c, d\n") == 5);
    for (int i = 0; i < 5; i++) CHECK(xrMacroCanHold(&g_m.macro[i]) == (i == 4));

    // Down while it lasts, up when it is over: the keys the other way round, the modifiers until the last is up
    XrHostHold h;
    memset(&h, 0, sizeof(h));
    xrMacrosParse(&g_m, "Talk = hold:ctrl+v\nRun = hold:w, hold:shift, hold:e\nCtrl = hold:rctrl\nTap = v\n");
    const XrHostSeq* talk = &g_m.macro[0].seq;
    const XrHostSeq* run = &g_m.macro[1].seq;
    CHECK(!xrHostHoldStart(&h, &g_m.macro[3].seq) && xrHostHoldMods(&h) == 0);
    CHECK(xrHostHoldStart(&h, talk) && xrHostHoldMods(&h) == KBF_LCTRL);
    CHECK(!xrHostHoldStart(&h, run));   // one at a time
    CHECK(strcmp(holdLog(&h), "+56/2 ") == 0 && strcmp(holdLog(&h), "") == 0 && xrHostHoldMods(&h) == KBF_LCTRL);
    xrHostHoldEnd(&h, 0);
    CHECK(xrHostHoldMods(&h) == KBF_LCTRL && strcmp(holdLog(&h), "-56/2 ") == 0 && xrHostHoldMods(&h) == 0 && h.down == 0);
    CHECK(xrHostHoldStart(&h, run) && strcmp(holdLog(&h), "+57/1 +45/1 ") == 0);
    xrHostHoldEnd(&h, 1);
    CHECK(strcmp(holdLog(&h), "-45/1 -57/1 ") == 0 && xrHostHoldMods(&h) == 0);
    // over before its second key: a short press has them all, a cut one no more than it had
    for (int cut = 0; cut < 2; cut++) {
        XrHostEmit e;
        CHECK(xrHostHoldStart(&h, run) && xrHostHoldStep(&h, &e) && e.vk == 0x57);
        xrHostHoldEnd(&h, cut);
        CHECK(strcmp(holdLog(&h), cut ? "-57/1 " : "+45/1 -45/1 -57/1 ") == 0 && xrHostHoldMods(&h) == 0);
    }
    // modifiers alone
    CHECK(xrHostHoldStart(&h, &g_m.macro[2].seq) && xrHostHoldMods(&h) == KBF_RCTRL && strcmp(holdLog(&h), "") == 0);
    xrHostHoldEnd(&h, 0);
    CHECK(xrHostHoldMods(&h) == 0 && strcmp(holdLog(&h), "") == 0);
    // never by the runner, which taps
    XrHostRun r;
    xrHostRunInit(&r);
    CHECK(!xrHostRunStart(&r, talk) && !xrHostRunBusy(&r));
}

static int stepIs(const XrHostSeq* s, int i, int kind, int vk, int mods, int ms) {
    return i < s->count && s->step[i].kind == kind && s->step[i].vk == vk && s->step[i].mods == mods
           && s->step[i].ms == ms;
}

static void testParse(void) {
    const char* text =
        "\xEF\xBB\xBF# my macros\r\n"
        "[macros]\r\n"
        "Task manager = ctrl+shift+esc\r\n"
        "Alt-Tab twice = down:alt, tab, tab, up:alt   ; hold Alt for both\r\n"
        "  Mute   =  key:mute\n"
        "Paste in chat = enter, wait:200, ctrl+v, wait:50 enter\n"
        "Close it = !alt+f4\n"
        "Hex = 0x41\n";
    CHECK(xrMacrosParse(&g_m, text) == 6);
    CHECK(g_m.count == 6 && g_m.errors == 0);
    CHECK(strcmp(g_m.macro[0].name, "Task manager") == 0 && g_m.macro[0].seq.count == 1 && !g_m.macro[0].confirm);
    CHECK(stepIs(&g_m.macro[0].seq, 0, XR_HOST_STEP_TAP, 0x1B, KBF_LCTRL | KBF_LSHIFT, 0));
    // press and release in the order written
    const XrHostSeq* at = &g_m.macro[1].seq;
    CHECK(strcmp(g_m.macro[1].name, "Alt-Tab twice") == 0 && at->count == 4);
    CHECK(stepIs(at, 0, XR_HOST_STEP_DOWN, 0xA4, 0, 0) && stepIs(at, 1, XR_HOST_STEP_TAP, 0x09, 0, 0)
          && stepIs(at, 2, XR_HOST_STEP_TAP, 0x09, 0, 0) && stepIs(at, 3, XR_HOST_STEP_UP, 0xA4, 0, 0));
    CHECK(strcmp(g_m.macro[2].name, "Mute") == 0 && stepIs(&g_m.macro[2].seq, 0, XR_HOST_STEP_TAP, 0xAD, 0, 0));
    const XrHostSeq* pc = &g_m.macro[3].seq;
    CHECK(pc->count == 5 && stepIs(pc, 0, XR_HOST_STEP_TAP, 0x0D, 0, 0) && stepIs(pc, 1, XR_HOST_STEP_WAIT, 0, 0, 200)
          && stepIs(pc, 2, XR_HOST_STEP_TAP, 0x56, KBF_LCTRL, 0) && stepIs(pc, 3, XR_HOST_STEP_WAIT, 0, 0, 50)
          && stepIs(pc, 4, XR_HOST_STEP_TAP, 0x0D, 0, 0));
    CHECK(strcmp(g_m.macro[4].name, "Close it") == 0 && g_m.macro[4].confirm == 1
          && stepIs(&g_m.macro[4].seq, 0, XR_HOST_STEP_TAP, 0x73, KBF_LALT, 0));
    CHECK(stepIs(&g_m.macro[5].seq, 0, XR_HOST_STEP_TAP, 0x41, 0, 0));

    // a cell plays a macro's steps and carries its confirm
    XrHostSeq seq;
    int confirm;
    char label[40];
    CHECK(xrHostCellSeq(XR_HOST_MACRO_FIRST + 4, 0, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_MACRO);
    CHECK(confirm == 1 && strcmp(label, "Close it") == 0 && seq.count == 1);
    CHECK(xrHostCellSeq(XR_HOST_MACRO_FIRST + 6, 0, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_NONE
          && seq.count == 0 && label[0] == '\0');
    CHECK(xrHostCellSeq(XR_HOST_CELL_SEND_KEYS, 0, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_KEYS
          && seq.count == 0);

    // no section needed; names and key names are case blind; a name twice keeps the first
    CHECK(xrMacrosParse(&g_m, "A = F5\na = F6\nB = SHIFT+tab\n") == 2);
    CHECK(g_m.errors == 1 && strstr(g_m.error, "line 2") != NULL && strstr(g_m.error, "already") != NULL);
    CHECK(stepIs(&g_m.macro[0].seq, 0, XR_HOST_STEP_TAP, 0x74, 0, 0));
    CHECK(stepIs(&g_m.macro[1].seq, 0, XR_HOST_STEP_TAP, 0x09, KBF_LSHIFT, 0));

    // bad lines are left out with where and why, the good ones stay
    const char* bad =
        "Good = esc\n"
        "no equals sign\n"
        "= esc\n"
        "Empty =\n"
        "Unknown key = frobnicate\n"
        "Chord down = down:ctrl+c\n"
        "Wait = wait:0\n"
        "Wait big = wait:99999\n"
        "Wait word = wait:soon\n"
        "[other]\n"
        "x = y\n"
        "[macros]\n"
        "Also good = enter\n";
    CHECK(xrMacrosParse(&g_m, bad) == 2);
    CHECK(strcmp(g_m.macro[0].name, "Good") == 0 && strcmp(g_m.macro[1].name, "Also good") == 0);
    CHECK(g_m.errors == 9);
    CHECK(strstr(g_m.error, "line 2") != NULL);

    // limits: a long name, too many steps, too many macros
    char big[8192];
    int n = 0;
    n += snprintf(big + n, sizeof(big) - (size_t)n, "%s = esc\n", "a very long name indeed, over the limit");
    n += snprintf(big + n, sizeof(big) - (size_t)n, "Steps =");
    for (int i = 0; i < XR_HOST_STEPS + 1; i++) n += snprintf(big + n, sizeof(big) - (size_t)n, " a");
    n += snprintf(big + n, sizeof(big) - (size_t)n, "\n");
    for (int i = 0; i < XR_MACRO_MAX + 2; i++) n += snprintf(big + n, sizeof(big) - (size_t)n, "M%d = esc\n", i);
    CHECK(xrMacrosParse(&g_m, big) == XR_MACRO_MAX);
    CHECK(g_m.errors == 4);
    // exactly the limit of steps is fine
    n = snprintf(big, sizeof(big), "Full =");
    for (int i = 0; i < XR_HOST_STEPS; i++) n += snprintf(big + n, sizeof(big) - (size_t)n, " a");
    CHECK(xrMacrosParse(&g_m, big) == 1 && g_m.macro[0].seq.count == XR_HOST_STEPS && g_m.errors == 0);

    CHECK(xrMacrosParse(&g_m, "") == 0 && g_m.errors == 0);
    CHECK(xrMacrosParse(&g_m, NULL) == 0);
    CHECK(xrMacrosParse(&g_m, "# only a comment\n; and another\n\n") == 0 && g_m.errors == 0);
}

static void testFile(void) {
    char path[256];
    snprintf(path, sizeof(path), "/tmp/mlxr-macros-test-%d.ini", (int)getpid());
    CHECK(xrMacrosLoadFile(&g_m, "/nonexistent-dir/macros.ini", NULL) == 0 && g_m.count == 0);
    FILE* f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL) return;
    fputs("[macros]\nSnip = win+shift+s\n", f);
    fclose(f);
    CHECK(xrMacrosLoadFile(&g_m, path, NULL) == 1 && g_m.count == 1 && strcmp(g_m.macro[0].name, "Snip") == 0);
    remove(path);
    // the default path
    char buf[300];
    setenv("MLXR_CONFIG_DIR", "/cfg", 1);
    CHECK(strcmp(xrMacrosDefaultPath(buf, sizeof(buf)), "/cfg/macros.ini") == 0);
    unsetenv("MLXR_CONFIG_DIR");
    setenv("HOME", "/tmp/hh", 1);
    CHECK(strcmp(xrMacrosDefaultPath(buf, sizeof(buf)), "/tmp/hh/.config/moonlight-xr/macros.ini") == 0);
}

// ---- the runner ---------------------------------------------------------------------------------------

#define MS 1000000LL

static void play(const char* text, XrHostEmit* out, long long* times, int* n, long long stepNs) {
    XrMacros m;
    xrMacrosParse(&m, text);
    XrHostRun r;
    xrHostRunInit(&r);
    CHECK(m.count == 1 && xrHostRunStart(&r, &m.macro[0].seq) == 1);
    *n = 0;
    for (long long now = 0; now < 10000 * MS && xrHostRunBusy(&r); now += stepNs) {
        XrHostEmit e;
        if (xrHostRunStep(&r, now, &e)) {
            out[*n] = e;
            times[*n] = now;
            (*n)++;
        }
    }
    CHECK(!xrHostRunBusy(&r));
}

static void testRun(void) {
    XrHostEmit e[16];
    long long t[16];
    int n;
    // a chord is one event
    play("X = ctrl+shift+esc", e, t, &n, 11 * MS);
    CHECK(n == 1 && e[0].kind == XR_HOST_EMIT_CHORD && e[0].vk == 0x1B && e[0].mods == (KBF_LCTRL | KBF_LSHIFT));

    // down and up keep their order, the modifier is held round the keys between, and a tap inside it carries it
    play("X = down:alt, tab, tab, up:alt", e, t, &n, 11 * MS);
    CHECK(n == 4);
    CHECK(e[0].kind == XR_HOST_EMIT_HOLD && e[0].mods == KBF_LALT);
    CHECK(e[1].kind == XR_HOST_EMIT_CHORD && e[1].vk == 0x09 && e[1].mods == KBF_LALT);
    CHECK(e[2].kind == XR_HOST_EMIT_CHORD && e[2].vk == 0x09 && e[2].mods == KBF_LALT);
    CHECK(e[3].kind == XR_HOST_EMIT_LET && e[3].mods == KBF_LALT);

    // a key held: down with the modifiers held, up, the same order
    play("X = down:ctrl down:a up:a up:ctrl", e, t, &n, 11 * MS);
    CHECK(n == 4 && e[0].kind == XR_HOST_EMIT_HOLD && e[1].kind == XR_HOST_EMIT_DOWN && e[1].vk == 0x41
          && e[1].mods == KBF_LCTRL && e[2].kind == XR_HOST_EMIT_UP && e[2].vk == 0x41 && e[3].kind == XR_HOST_EMIT_LET);

    // one event a frame, and a wait holds the next back by its time
    play("X = a, wait:100, b", e, t, &n, 11 * MS);
    CHECK(n == 2 && e[0].vk == 0x41 && e[1].vk == 0x42);
    CHECK(t[0] == 0 && t[1] >= 100 * MS && t[1] < 100 * MS + 22 * MS);
    play("X = a b c", e, t, &n, 11 * MS);
    CHECK(n == 3 && t[1] - t[0] == 11 * MS && t[2] - t[1] == 11 * MS);

    // left unfinished (keys down with no up), the end lets go: key first, then the modifiers
    play("X = down:win down:shift down:d", e, t, &n, 11 * MS);
    CHECK(n == 6);
    CHECK(e[2].kind == XR_HOST_EMIT_DOWN && e[2].vk == 0x44 && e[2].mods == (KBF_LWIN | KBF_LSHIFT));
    CHECK(e[3].kind == XR_HOST_EMIT_UP && e[3].vk == 0x44);
    CHECK(e[4].kind == XR_HOST_EMIT_LET && e[5].kind == XR_HOST_EMIT_LET && (e[4].mods | e[5].mods) == (KBF_LWIN | KBF_LSHIFT));

    // however many it leaves down
    play("X = down:a down:b down:c down:d down:e down:f", e, t, &n, 11 * MS);
    CHECK(n == 12);
    for (int i = 0; i < 6; i++) CHECK(e[6 + i].kind == XR_HOST_EMIT_UP && e[6 + i].vk == 0x46 - i);

    // aborted half way: everything held comes up and the rest is skipped
    XrMacros m;
    xrMacrosParse(&m, "X = down:ctrl, down:c, wait:5000, v");
    XrHostRun r;
    xrHostRunInit(&r);
    xrHostRunStart(&r, &m.macro[0].seq);
    XrHostEmit ev;
    CHECK(xrHostRunStep(&r, 0, &ev) == 1 && xrHostRunStep(&r, 11 * MS, &ev) == 1);
    CHECK(xrHostRunStep(&r, 22 * MS, &ev) == 0 && xrHostRunBusy(&r));       // waiting
    xrHostRunAbort(&r);
    CHECK(xrHostRunStep(&r, 33 * MS, &ev) == 1 && ev.kind == XR_HOST_EMIT_UP && ev.vk == 0x43);
    CHECK(xrHostRunStep(&r, 44 * MS, &ev) == 1 && ev.kind == XR_HOST_EMIT_LET && ev.mods == KBF_LCTRL);
    CHECK(xrHostRunStep(&r, 55 * MS, &ev) == 0 && !xrHostRunBusy(&r));

    // a new run while one holds something lets it go first
    xrMacrosParse(&m, "X = down:alt\nY = esc");
    xrHostRunInit(&r);
    xrHostRunStart(&r, &m.macro[0].seq);
    CHECK(xrHostRunStep(&r, 0, &ev) == 1 && ev.kind == XR_HOST_EMIT_HOLD);
    xrHostRunStart(&r, &m.macro[1].seq);
    CHECK(xrHostRunStep(&r, 11 * MS, &ev) == 1 && ev.kind == XR_HOST_EMIT_LET && ev.mods == KBF_LALT);   // not the old run's: it goes first
    CHECK(r.heldMods == 0);
    CHECK(xrHostRunStep(&r, 22 * MS, &ev) == 1 && ev.kind == XR_HOST_EMIT_CHORD && ev.vk == 0x1B);

    // nothing to play, nothing started; nothing running, nothing emitted
    XrHostSeq none;
    memset(&none, 0, sizeof(none));
    xrHostRunInit(&r);
    CHECK(xrHostRunStart(&r, &none) == 0 && !xrHostRunBusy(&r) && xrHostRunStep(&r, 0, &ev) == 0);
}

// ---- Send keys ----------------------------------------------------------------------------------------------

static void testChord(void) {
    XrHostChord c;
    xrHostChordStop(&c);
    int vk = 0, mods = 0;
    CHECK(xrHostChordKey(&c, 'a', &vk, &mods) == XR_CHORD_IGNORE);     // not in chord mode
    xrHostChordStart(&c);
    CHECK(c.active && c.mods == 0);
    // Ctrl, Alt, then F4: Ctrl+Alt+F4, once
    CHECK(xrHostChordKey(&c, KB_CODE_CTRL, &vk, &mods) == XR_CHORD_MOD && c.mods == KBF_LCTRL);
    CHECK(xrHostChordKey(&c, KB_CODE_ALT, &vk, &mods) == XR_CHORD_MOD && c.mods == (KBF_LCTRL | KBF_LALT));
    CHECK(xrHostChordKey(&c, KB_CODE_VK + 0x73, &vk, &mods) == XR_CHORD_SEND);
    CHECK(vk == 0x73 && mods == (KBF_LCTRL | KBF_LALT));
    CHECK(!c.active && c.mods == 0);
    CHECK(xrHostChordKey(&c, KB_CODE_VK + 0x73, &vk, &mods) == XR_CHORD_IGNORE);   // once
    // a second tap on a lit modifier puts it out
    xrHostChordStart(&c);
    xrHostChordKey(&c, KB_CODE_WIN, &vk, &mods);
    xrHostChordKey(&c, KB_CODE_WIN, &vk, &mods);
    CHECK(c.mods == 0);
    // letters: lower case is the key, a capital the key with Shift (the Compact keyboard's Shift sheet)
    CHECK(xrHostChordKey(&c, 'd', &vk, &mods) == XR_CHORD_SEND && vk == 0x44 && mods == 0);
    xrHostChordStart(&c);
    xrHostChordKey(&c, KB_CODE_CTRL, &vk, &mods);
    CHECK(xrHostChordKey(&c, 'T', &vk, &mods) == XR_CHORD_SEND && vk == 0x54 && mods == (KBF_LCTRL | KBF_LSHIFT));
    // digits, the named keys, punctuation, a shifted key of another layout
    xrHostChordStart(&c);
    CHECK(xrHostChordKey(&c, '5', &vk, &mods) == XR_CHORD_SEND && vk == '5');
    xrHostChordStart(&c);
    CHECK(xrHostChordKey(&c, 9, &vk, &mods) == XR_CHORD_SEND && vk == 0x09);
    xrHostChordStart(&c);
    CHECK(xrHostChordKey(&c, ';', &vk, &mods) == XR_CHORD_SEND && vk == 0xBA);
    xrHostChordStart(&c);
    CHECK(xrHostChordKey(&c, KB_CODE_SVK + '1', &vk, &mods) == XR_CHORD_SEND && vk == '1' && mods == KBF_LSHIFT);
    // the Full keyboard's modifier keys by their VK, either side
    xrHostChordStart(&c);
    CHECK(xrHostChordKey(&c, KB_CODE_VK + 0xA3, &vk, &mods) == XR_CHORD_MOD && c.mods == KBF_RCTRL);
    CHECK(xrHostChordKey(&c, KB_CODE_VK + 0xA0, &vk, &mods) == XR_CHORD_MOD && c.mods == (KBF_RCTRL | KBF_LSHIFT));
    CHECK(xrHostChordKey(&c, KB_CODE_VK + 0x1B, &vk, &mods) == XR_CHORD_SEND && vk == 0x1B
          && mods == (KBF_RCTRL | KBF_LSHIFT));
    // a media key is a chord of one
    xrHostChordStart(&c);
    CHECK(xrHostChordKey(&c, KB_CODE_VK + 0xAF, &vk, &mods) == XR_CHORD_SEND && vk == 0xAF && mods == 0);
    // the sheet keys are the keyboard's, the chord waits; characters with no key of their own are ignored
    xrHostChordStart(&c);
    CHECK(xrHostChordKey(&c, KB_CODE_SHIFT, &vk, &mods) == XR_CHORD_IGNORE);
    CHECK(xrHostChordKey(&c, KB_CODE_SYMBOLS, &vk, &mods) == XR_CHORD_IGNORE);
    CHECK(xrHostChordKey(&c, KB_CODE_FN, &vk, &mods) == XR_CHORD_IGNORE);
    CHECK(xrHostChordKey(&c, -9, &vk, &mods) == XR_CHORD_IGNORE);
    CHECK(xrHostChordKey(&c, '!', &vk, &mods) == XR_CHORD_IGNORE);
    CHECK(xrHostChordKey(&c, 0, &vk, &mods) == XR_CHORD_IGNORE);
    CHECK(c.active);
    // which key types them on a US keyboard is another question
    CHECK(xrHostShiftedVk('!') == '1' && xrHostShiftedVk(')') == '0' && xrHostShiftedVk('+') == 0xBB && xrHostShiftedVk('?') == 0xBF
          && xrHostShiftedVk('"') == 0xDE && xrHostShiftedVk('|') == 0xDC && xrHostShiftedVk('~') == 0xC0);
    CHECK(xrHostShiftedVk('1') == 0 && xrHostShiftedVk('a') == 0 && xrHostShiftedVk('A') == 0 && xrHostShiftedVk(' ') == 0
          && xrHostShiftedVk(0) == 0 && xrHostShiftedVk(-2) == 0 && xrHostShiftedVk(0xE9) == 0 && xrHostShiftedVk(KB_CODE_VK) == 0);
    // Hide ends it without sending
    xrHostChordKey(&c, KB_CODE_CTRL, &vk, &mods);
    CHECK(xrHostChordKey(&c, KB_CODE_HIDE, &vk, &mods) == XR_CHORD_CANCEL && !c.active && c.mods == 0);
}

// The PC page (lane wave4-apollo): the header button, the clipboard cells and the host's commands
static void testPcPage(void) {
    float page[4], close[4], cell[4];
    xrHostPageRect(page);
    xrHostCloseRect(close);
    CHECK(page[0] >= 0 && page[1] >= 0 && page[2] <= 1 && page[3] <= 1 && page[2] > page[0] && page[3] > page[1]);
    // left of Close on the same line, 14 px apart like the cells (the header has only these two), and
    // clear of every cell
    CHECK(page[2] <= close[0] && page[1] == close[1] && page[3] == close[3]);
    float gapPx = (close[0] - page[2]) * (float)XR_HOST_TEX_W;
    CHECK(gapPx > 13.5f && gapPx < 14.5f);
    CHECK(XR_HOST_ZONE_PAGE != XR_HOST_ZONE_CLOSE
          && XR_HOST_ZONE_PAGE != XR_HOST_ZONE_CONFIRM_SEND && XR_HOST_ZONE_PAGE != XR_HOST_ZONE_CONFIRM_CANCEL);
    // the header is the same on both pages: Close is a zone on each, and hidden by a question; the gap
    // between the two buttons is nothing
    float qu = (close[0] + close[2]) * 0.5f, qv = (close[1] + close[3]) * 0.5f;
    CHECK(xrHostZoneAtPage(qu, qv, XR_HOST_PAGE_MAIN, 0, 3, 0) == XR_HOST_ZONE_CLOSE);
    CHECK(xrHostZoneAtPage(qu, qv, XR_HOST_PAGE_PC, 0, 3, 0) == XR_HOST_ZONE_CLOSE);
    CHECK(xrHostZoneAtPage(qu, qv, XR_HOST_PAGE_PC, 0, 3, 1) == XR_HOST_ZONE_NONE);
    float gu = (page[2] + close[0]) * 0.5f;
    CHECK(xrHostZoneAtPage(gu, qv, XR_HOST_PAGE_MAIN, 0, 3, 0) == XR_HOST_ZONE_NONE);
    CHECK(xrHostZoneAtPage(gu, qv, XR_HOST_PAGE_PC, 0, 3, 0) == XR_HOST_ZONE_NONE);
    for (int i = 0; i < XR_HOST_CELLS; i++) {
        xrHostCellRect(i, cell);
        CHECK(page[2] <= cell[0] || cell[2] <= page[0] || page[3] <= cell[1] || cell[3] <= page[1]);
    }
    float pu = (page[0] + page[2]) * 0.5f, pv = (page[1] + page[3]) * 0.5f;

    // cell kinds: two clipboard entries, then one cell per command, at most 8
    CHECK(xrHostPcCellKind(XR_HOST_PC_PASTE, 0) == XR_HOST_CELL_PASTE);
    CHECK(xrHostPcCellKind(XR_HOST_PC_COPY, 0) == XR_HOST_CELL_COPY);
    CHECK(xrHostPcCellKind(2, 3) == XR_HOST_CELL_NONE && xrHostPcCellKind(3, 3) == XR_HOST_CELL_NONE
          && xrHostPcCellKind(XR_HOST_PC_EDIT, 0) == XR_HOST_CELL_EDIT);
    CHECK(xrHostPcCellKind(XR_HOST_PC_CMD_FIRST, 0) == XR_HOST_CELL_NONE);
    CHECK(xrHostPcCellKind(XR_HOST_PC_CMD_FIRST, 1) == XR_HOST_CELL_CMD);
    CHECK(xrHostPcCellKind(XR_HOST_PC_CMD_FIRST + 1, 1) == XR_HOST_CELL_NONE);
    CHECK(xrHostPcCellKind(XR_HOST_PC_CMD_FIRST + 7, 8) == XR_HOST_CELL_CMD);
    CHECK(xrHostPcCellKind(XR_HOST_PC_CMD_FIRST + 8, 12) == XR_HOST_CELL_NONE);   // 8 slots, however many were listed
    CHECK(xrHostPcCellKind(-1, 3) == XR_HOST_CELL_NONE && xrHostPcCellKind(XR_HOST_CELLS, 3) == XR_HOST_CELL_NONE);
    // the clipboard cells and the command cells do not share a cell, and the main page's cells are untouched
    CHECK(XR_HOST_PC_CMD_FIRST > XR_HOST_PC_COPY && XR_HOST_PC_CMD_FIRST + XR_HOST_CMD_SLOTS <= XR_HOST_CELLS);
    CHECK(xrHostCellKind(XR_HOST_CELL_SEND_KEYS, 0) == XR_HOST_CELL_KEYS);

    // zones: the page button on both pages; each page's own cells; Close; a question hides the rest
    CHECK(xrHostZoneAtPage(pu, pv, XR_HOST_PAGE_MAIN, 0, 3, 0) == XR_HOST_ZONE_PAGE);
    CHECK(xrHostZoneAtPage(pu, pv, XR_HOST_PAGE_PC, 0, 3, 0) == XR_HOST_ZONE_PAGE);
    CHECK(xrHostZoneAtPage(pu, pv, XR_HOST_PAGE_PC, 0, 3, 1) == XR_HOST_ZONE_NONE);
    xrHostCellRect(XR_HOST_PC_CMD_FIRST + 2, cell);
    float cu = (cell[0] + cell[2]) * 0.5f, cv = (cell[1] + cell[3]) * 0.5f;
    CHECK(xrHostZoneAtPage(cu, cv, XR_HOST_PAGE_PC, 0, 3, 0) == XR_HOST_PC_CMD_FIRST + 2);
    CHECK(xrHostZoneAtPage(cu, cv, XR_HOST_PAGE_PC, 0, 2, 0) == XR_HOST_ZONE_NONE);       // only 2 were listed
    CHECK(xrHostZoneAtPage(cu, cv, XR_HOST_PAGE_MAIN, 0, 3, 0) == XR_HOST_PC_CMD_FIRST + 2);   // a quick action there
    xrHostCellRect(XR_HOST_CELL_SEND_KEYS, cell);
    CHECK(xrHostZoneAtPage((cell[0] + cell[2]) * 0.5f, (cell[1] + cell[3]) * 0.5f, XR_HOST_PAGE_PC, 0, 3, 0)
          == XR_HOST_ZONE_NONE);
    CHECK(xrHostZoneAtPage((cell[0] + cell[2]) * 0.5f, (cell[1] + cell[3]) * 0.5f, XR_HOST_PAGE_MAIN, 0, 3, 0)
          == XR_HOST_CELL_SEND_KEYS);
    CHECK(xrHostZoneAtPage((close[0] + close[2]) * 0.5f, (close[1] + close[3]) * 0.5f, XR_HOST_PAGE_PC, 0, 3, 0)
          == XR_HOST_ZONE_CLOSE);
    float send[4];
    xrHostConfirmSendRect(send);
    CHECK(xrHostZoneAtPage((send[0] + send[2]) * 0.5f, (send[1] + send[3]) * 0.5f, XR_HOST_PAGE_PC, 0, 3, 1)
          == XR_HOST_ZONE_CONFIRM_SEND);
    // the main page's answer is xrHostZoneAt's
    for (int cellIx = 0; cellIx < XR_HOST_CELLS; cellIx++) {
        xrHostCellRect(cellIx, cell);
        float u = (cell[0] + cell[2]) * 0.5f, v = (cell[1] + cell[3]) * 0.5f;
        CHECK(xrHostZoneAtPage(u, v, XR_HOST_PAGE_MAIN, 3, 0, 0) == xrHostZoneAt(u, v, 3, 0));
    }
}

static void testCompose(void) {
    XrHostCompose c;
    xrHostComposeStart(&c);
    CHECK(c.active && c.len == 0 && c.text[0] == '\0');
    CHECK(xrHostComposeKey(&c, 'h') == XR_COMPOSE_EDITED && xrHostComposeKey(&c, 'i') == XR_COMPOSE_EDITED);
    CHECK(strcmp(c.text, "hi") == 0 && c.len == 2);
    CHECK(xrHostComposeKey(&c, ' ') == XR_COMPOSE_EDITED && xrHostComposeKey(&c, 0xE9) == XR_COMPOSE_EDITED
          && xrHostComposeKey(&c, 0x20AC) == XR_COMPOSE_EDITED);
    CHECK(strcmp(c.text, "hi \xC3\xA9\xE2\x82\xAC") == 0 && c.len == 8);
    // Backspace takes a whole character, whatever its length
    CHECK(xrHostComposeKey(&c, 8) == XR_COMPOSE_EDITED && strcmp(c.text, "hi \xC3\xA9") == 0);
    CHECK(xrHostComposeKey(&c, 8) == XR_COMPOSE_EDITED && strcmp(c.text, "hi ") == 0);
    CHECK(xrHostComposeKey(&c, 8) == XR_COMPOSE_EDITED && xrHostComposeKey(&c, 8) == XR_COMPOSE_EDITED
          && xrHostComposeKey(&c, 8) == XR_COMPOSE_EDITED && c.len == 0 && c.text[0] == '\0');
    CHECK(xrHostComposeKey(&c, 8) == XR_COMPOSE_EDITED && c.len == 0);   // nothing left to take
    // not text: left to the keyboard
    CHECK(xrHostComposeKey(&c, 9) == XR_COMPOSE_IGNORE && xrHostComposeKey(&c, 27) == XR_COMPOSE_IGNORE
          && xrHostComposeKey(&c, KB_CODE_SHIFT) == XR_COMPOSE_IGNORE && xrHostComposeKey(&c, KB_CODE_HIDE) == XR_COMPOSE_IGNORE
          && xrHostComposeKey(&c, KB_CODE_VK + 0x41) == XR_COMPOSE_IGNORE && xrHostComposeKey(&c, 0xD800) == XR_COMPOSE_IGNORE
          && xrHostComposeKey(&c, 0) == XR_COMPOSE_IGNORE);
    CHECK(c.len == 0);
    // Enter is the end, and leaves the text as it was
    xrHostComposeKey(&c, 'o');
    xrHostComposeKey(&c, 'k');
    CHECK(xrHostComposeKey(&c, 13) == XR_COMPOSE_SEND && strcmp(c.text, "ok") == 0 && c.active);
    // the field has a size: a character that would not fit is dropped, never half written
    for (int i = 0; i < XR_COMPOSE_MAX + 20; i++) xrHostComposeKey(&c, 'a');
    CHECK(c.len == XR_COMPOSE_MAX - 1 && c.text[c.len] == '\0');
    CHECK(xrHostComposeKey(&c, 0x20AC) == XR_COMPOSE_EDITED && c.len == XR_COMPOSE_MAX - 1);
    xrHostComposeStop(&c);
    CHECK(!c.active && c.len == 0);
    // stopped: nothing is the field's
    CHECK(xrHostComposeKey(&c, 'a') == XR_COMPOSE_IGNORE && c.len == 0);

    // the tail the space bar shows
    char out[64];
    xrHostComposeTail("", 5, out, sizeof(out));
    CHECK(strcmp(out, "") == 0);
    xrHostComposeTail("short", 5, out, sizeof(out));
    CHECK(strcmp(out, "short") == 0);
    xrHostComposeTail("a longer line", 6, out, sizeof(out));
    CHECK(strcmp(out, "\xE2\x80\xA6" "r line") == 0);
    xrHostComposeTail("caf\xC3\xA9 \xE2\x82\xAC\xE2\x82\xAC", 4, out, sizeof(out));
    CHECK(strcmp(out, "\xE2\x80\xA6" "\xC3\xA9 \xE2\x82\xAC\xE2\x82\xAC") == 0);
    xrHostComposeTail("exactly", 7, out, sizeof(out));
    CHECK(strcmp(out, "exactly") == 0);
    xrHostComposeTail("a longer line", 6, out, 5);   // a small buffer is cut, and ends
    CHECK(strlen(out) == 4);
}

// The macros' pages and the page that edits them (lane pckeys-160)
static int sheetZone(int page, int macros, int macroPage, int chosen, int wrist, const float r[4]) {
    XrHostSheet s = { page, macros, macroPage, chosen, 0, 0, wrist };
    return xrHostSheetZone(&s, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f);
}

static int editKind(int cell, int macros, int chosen, int canHold) {
    XrHostSheet s = { .page = XR_HOST_PAGE_EDIT, .macros = macros, .chosen = chosen, .canHold = canHold };
    return xrHostEditCellKind(&s, cell);
}

// The macros of one app, in sections as bindings.ini has them
static void testAppMacros(void) {
    static const char* const TEXT =
        "Save = F5\n"
        "[App \"Elden Ring\"] ; at the top of its page\n"
        "Map = g\nsave = F6\nbad\n"
        "[ app  \"Baldur's ]Gate 3\" ]\nMap = m\nalso bad\n"
        "[macros]\nMute = ctrl+m\n"
        "[app \"ELDEN RING\"]\nMap = x\nTalk = hold:v\n";
    CHECK(xrMacrosParse(&g_m, TEXT) == 2 && g_m.appCount == 0 && g_m.errors == 0 && g_m.appLine == 0);
    CHECK(strcmp(g_m.macro[1].name, "Mute") == 0 && xrMacroAt(&g_m, 2) == NULL && xrMacroAt(&g_m, XR_MACRO_APP) == NULL
          && xrMacroAt(&g_m, -1) == NULL && xrMacroAt(&g_m, 1) == &g_m.macro[1]);
    CHECK(xrMacrosParseApp(&g_m, TEXT, "elden ring") == 2 && g_m.appCount == 3 && g_m.appLine == 2);
    CHECK(g_m.errors == 2 && strncmp(g_m.error, "line 5:", 7) == 0);   // that and the second Map
    CHECK(strcmp(g_m.macro[XR_MACRO_APP].name, "Map") == 0 && g_m.macro[XR_MACRO_APP].seq.step[0].vk == 'G'
          && g_m.macro[XR_MACRO_APP].line == 3);
    CHECK(strcmp(g_m.macro[XR_MACRO_APP + 1].name, "save") == 0 && strcmp(g_m.macro[XR_MACRO_APP + 2].name, "Talk") == 0
          && xrHostSeqHolds(&xrMacroAt(&g_m, XR_MACRO_APP + 2)->seq) && xrMacroAt(&g_m, XR_MACRO_APP + 3) == NULL);
    XrHostSeq seq;
    int confirm;
    char label[40];
    CHECK(xrHostCellSeq(XR_HOST_MACRO_FIRST + 1, XR_HOST_MACRO_PAGE_APP, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_MACRO
          && strcmp(label, "save") == 0 && seq.step[0].vk == 0x75);
    CHECK(xrHostCellSeq(XR_HOST_MACRO_FIRST + 3, XR_HOST_MACRO_PAGE_APP, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_NONE);
    CHECK(xrMacrosParseApp(&g_m, TEXT, "Baldur's ]Gate 3") == 2 && g_m.appCount == 1 && g_m.errors == 1);
    CHECK(xrMacrosParseApp(&g_m, TEXT, "Elden") == 2 && g_m.appCount == 0 && g_m.errors == 0);
    // Headings that are not right: what is under them is nobody's
    static const char* const BAD[] = { "[app]", "[app Elden Ring]", "[app \"\"]", "[app \"Elden Ring]", "[app \"Elden Ring\"",
                                       "[app \"Elden Ring\" x]", "[application \"Elden Ring\"]", "[macros", "[]" };
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        char text[96];
        snprintf(text, sizeof(text), "%s\nA = b\n", BAD[i]);
        CHECK(xrMacrosParseApp(&g_m, text, "Elden Ring") == 0 && g_m.appCount == 0 && g_m.errors == 1);
    }
    char name[120];
    memset(name, 'n', sizeof(name));
    name[95] = '\0';
    CHECK(xrMacroAppOk(name) && xrMacroAppOk("\xE3\x82\xBC") && !xrMacroAppOk("") && !xrMacroAppOk(NULL) && !xrMacroAppOk("The \"Game\"")
          && !xrMacroAppOk("a\nb"));
    name[95] = 'n';
    name[96] = '\0';
    CHECK(!xrMacroAppOk(name));
    // Eight of them, beside all 32 others
    char text[1024];
    int len = 0;
    for (int i = 0; i < 32; i++) len += snprintf(text + len, sizeof(text) - (size_t)len, "M%d = a\n", i);
    len += snprintf(text + len, sizeof(text) - (size_t)len, "[app \"X\"]\n");
    for (int i = 0; i < 9; i++) len += snprintf(text + len, sizeof(text) - (size_t)len, "M%d = b\n", i);
    CHECK(xrMacrosParseApp(&g_m, text, "x") == 32 && g_m.appCount == 8 && g_m.errors == 1);
}

static void testMacroPages(void) {
    CHECK(XR_HOST_MACRO_PAGES == 4 && XR_HOST_MACRO_PAGES * XR_HOST_MACRO_SLOTS == XR_MACRO_MAX);
    static const int PAGES[][2] = { { 0, 1 }, { 8, 1 }, { 9, 2 }, { 16, 2 }, { 17, 3 }, { 32, 4 }, { 40, 4 } };
    for (int i = 0; i < 7; i++) CHECK(xrHostMacroPages(PAGES[i][0]) == PAGES[i][1]);
    CHECK(xrHostMacrosOnPage(11, 0, 0) == 8 && xrHostMacrosOnPage(11, 0, 1) == 3 && xrHostMacrosOnPage(11, 0, 2) == 0
          && xrHostMacrosOnPage(11, 0, -1) == 0 && xrHostMacrosOnPage(99, 0, 4) == 0);
    float r[4], o[4];
    for (int wrist = 0; wrist < 2; wrist++) {
        for (int i = 0; i < XR_HOST_MACRO_PAGES; i++) {
            xrHostMacroPageRect(i, XR_HOST_MACRO_PAGES, 0, r);
            // clear of the header's other buttons and of the grid
            if (wrist) xrHostWristPageRect(o); else xrHostPageRect(o);
            CHECK(r[2] < o[0]);
            xrHostCellRect(0, o);
            CHECK(r[3] < o[1]);
            CHECK(sheetZone(XR_HOST_PAGE_MAIN, 32, 0, -1, wrist, r) == XR_HOST_ZONE_MACROS + i);
            CHECK(sheetZone(XR_HOST_PAGE_EDIT, 32, 0, -1, wrist, r) == XR_HOST_ZONE_MACROS + i);
            CHECK(sheetZone(XR_HOST_PAGE_MAIN, 9, 0, -1, wrist, r) == (i < 2 ? XR_HOST_ZONE_MACROS + i : XR_HOST_ZONE_NONE));
            CHECK(sheetZone(XR_HOST_PAGE_MAIN, 8, 0, -1, wrist, r) == XR_HOST_ZONE_NONE);
            CHECK(sheetZone(XR_HOST_PAGE_PC, 32, 0, -1, wrist, r) == XR_HOST_ZONE_NONE);
        }
    }
    // The app's own page (1.6.0): its button in front of the others, all of them apart and clear of the page button,
    // on the main page once it has a macro, on the editing one while there is an app
    for (int n = 0; n <= 32; n += 8) {
        for (int wrist = 0; wrist < 2; wrist++) {
            XrHostSheet s = { .page = XR_HOST_PAGE_MAIN, .macros = n, .chosen = -1, .wrist = wrist, .appNamed = 1 };
            int app, pages = xrHostMacroPages(n);
            CHECK(xrHostHeaderPages(&s, &app) == (pages > 1 ? pages : 0) && !app);
            s.app = 3;
            CHECK(xrHostHeaderPages(&s, &app) == pages && app);
            float right = 249.0f / XR_HOST_TEX_W;
            for (int i = -1; i < pages; i++) {
                int page = i < 0 ? XR_HOST_MACRO_PAGE_APP : i;
                xrHostMacroPageRect(page, pages, 1, r);
                CHECK(r[0] >= right && (r[2] - r[0]) * XR_HOST_TEX_W > 39.0f);
                right = r[2];
                if (wrist) xrHostWristPageRect(o); else xrHostPageRect(o);
                CHECK(right < o[0]);
                float u = (r[0] + r[2]) * 0.5f, v = (r[1] + r[3]) * 0.5f;
                s.page = XR_HOST_PAGE_MAIN;
                CHECK(xrHostSheetZone(&s, u, v) == XR_HOST_ZONE_MACROS + page);
                s.page = XR_HOST_PAGE_EDIT;
                s.app = 0;
                CHECK(xrHostSheetZone(&s, u, v) == XR_HOST_ZONE_MACROS + page);
                s.app = 3;
                s.confirm = 1;
                CHECK(xrHostSheetZone(&s, u, v) == XR_HOST_ZONE_NONE);
                s.confirm = 0;
                s.page = XR_HOST_PAGE_PC;
                CHECK(xrHostSheetZone(&s, u, v) == XR_HOST_ZONE_NONE);
            }
            s.page = XR_HOST_PAGE_EDIT;
            s.app = s.appNamed = 0;
            CHECK(xrHostHeaderPages(&s, &app) == (pages > 1 ? pages : 0) && !app);
        }
    }
    // Its cells, and its macros moved among themselves only
    XrHostSheet a = { .page = XR_HOST_PAGE_MAIN, .macros = 32, .app = 2, .appNamed = 1, .macroPage = XR_HOST_MACRO_PAGE_APP,
                      .chosen = -1 };
    xrHostCellRect(XR_HOST_MACRO_FIRST + 1, r);
    CHECK(xrHostSheetZone(&a, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f) == XR_HOST_MACRO_FIRST + 1);
    xrHostCellRect(XR_HOST_MACRO_FIRST + 2, r);
    CHECK(xrHostSheetZone(&a, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f) == XR_HOST_ZONE_NONE);
    a.page = XR_HOST_PAGE_EDIT;
    CHECK(xrHostEditCellKind(&a, XR_HOST_EDIT_ADD) == XR_HOST_CELL_ACTION && xrHostEditCellKind(&a, XR_HOST_EDIT_RENAME) == XR_HOST_CELL_ACTION_OFF);
    a.chosen = XR_MACRO_APP;
    CHECK(xrHostEditCellKind(&a, XR_HOST_EDIT_LEFT) == XR_HOST_CELL_ACTION_OFF && xrHostEditCellKind(&a, XR_HOST_EDIT_RIGHT) == XR_HOST_CELL_ACTION);
    a.chosen = XR_MACRO_APP + 1;
    CHECK(xrHostEditCellKind(&a, XR_HOST_EDIT_LEFT) == XR_HOST_CELL_ACTION && xrHostEditCellKind(&a, XR_HOST_EDIT_RIGHT) == XR_HOST_CELL_ACTION_OFF
          && xrHostEditCellKind(&a, XR_HOST_EDIT_REMOVE) == XR_HOST_CELL_ACTION);
    a.chosen = 31;   // the last of the others, picked on its page before the app's was shown
    CHECK(xrHostEditCellKind(&a, XR_HOST_EDIT_LEFT) == XR_HOST_CELL_ACTION && xrHostEditCellKind(&a, XR_HOST_EDIT_RIGHT) == XR_HOST_CELL_ACTION_OFF);
    a.app = XR_MACRO_APP_MAX;
    CHECK(xrHostEditCellKind(&a, XR_HOST_EDIT_ADD) == XR_HOST_CELL_ACTION_OFF);
    a.app = 0;
    a.appNamed = 0;
    CHECK(xrHostEditCellKind(&a, XR_HOST_EDIT_ADD) == XR_HOST_CELL_ACTION_OFF);
    // With eight or fewer the main page is what it was
    for (int n = 0; n <= 8; n++) {
        for (float v = 0.01f; v < 1.0f; v += 0.03f) {
            for (float u = 0.01f; u < 1.0f; u += 0.02f) {
                XrHostSheet s = { XR_HOST_PAGE_MAIN, n, 0, -1, 0, 0, 0 };
                CHECK(xrHostSheetZone(&s, u, v) == xrHostZoneAtPage(u, v, XR_HOST_PAGE_MAIN, n, 0, 0));
                s.wrist = 1;
                CHECK(xrHostSheetZone(&s, u, v) == xrHostWristZoneAt(u, v, XR_HOST_PAGE_MAIN, n, 0, 0));
            }
        }
    }
    // Page 2's first cell is the ninth
    char text[2048];
    int len = 0;
    for (int i = 0; i < 20; i++) len += snprintf(text + len, sizeof(text) - (size_t)len, "M%d = F%d\n", i + 1, i + 1);
    CHECK(xrMacrosParse(&g_m, text) == 20 && g_m.macro[8].line == 9);
    XrHostSeq seq;
    int confirm;
    char label[40];
    CHECK(xrHostCellSeq(XR_HOST_MACRO_FIRST, 1, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_MACRO
          && strcmp(label, "M9") == 0 && seq.step[0].vk == 0x78);
    CHECK(xrHostCellSeq(XR_HOST_MACRO_FIRST + 3, 2, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_MACRO
          && strcmp(label, "M20") == 0);
    CHECK(xrHostCellSeq(XR_HOST_MACRO_FIRST + 4, 2, &g_m, &seq, &confirm, label, sizeof(label)) == XR_HOST_CELL_NONE);
    // Editing: nothing to do to a macro until one is chosen, nowhere left of the first or right of the last
    for (int a = XR_HOST_EDIT_RENAME; a <= XR_HOST_EDIT_REMOVE; a++) {
        CHECK(editKind(a, 9, -1, 1) == XR_HOST_CELL_ACTION_OFF);
        CHECK(editKind(a, 9, 4, 1) == XR_HOST_CELL_ACTION);
        CHECK((editKind(a, 9, 0, 1) == XR_HOST_CELL_ACTION) == (a != XR_HOST_EDIT_LEFT));
        CHECK((editKind(a, 9, 8, 1) == XR_HOST_CELL_ACTION) == (a != XR_HOST_EDIT_RIGHT));
        xrHostCellRect(a, r);
        CHECK(sheetZone(XR_HOST_PAGE_EDIT, 9, 0, 4, 0, r) == a && sheetZone(XR_HOST_PAGE_EDIT, 9, 0, -1, 1, r) == XR_HOST_ZONE_NONE);
    }
    // Hold, for one whose keys can be held
    CHECK(editKind(XR_HOST_EDIT_HOLD, 9, 4, 1) == XR_HOST_CELL_ACTION && editKind(XR_HOST_EDIT_HOLD, 9, 4, 0) == XR_HOST_CELL_ACTION_OFF
          && editKind(XR_HOST_EDIT_HOLD, 9, -1, 1) == XR_HOST_CELL_ACTION_OFF);
    CHECK(editKind(XR_HOST_EDIT_ADD, 0, -1, 1) == XR_HOST_CELL_ACTION
          && editKind(XR_HOST_EDIT_ADD, XR_MACRO_MAX, -1, 1) == XR_HOST_CELL_ACTION_OFF);
    xrHostCellRect(7, r);   // a quick action's cell on the main page, nothing here
    CHECK(sheetZone(XR_HOST_PAGE_EDIT, 9, 0, 4, 0, r) == XR_HOST_ZONE_NONE);
    xrHostCellRect(XR_HOST_MACRO_FIRST + 1, r);
    CHECK(sheetZone(XR_HOST_PAGE_EDIT, 9, 0, -1, 0, r) == XR_HOST_MACRO_FIRST + 1
          && sheetZone(XR_HOST_PAGE_EDIT, 9, 1, -1, 0, r) == XR_HOST_ZONE_NONE);
    xrHostPageRect(r);
    CHECK(sheetZone(XR_HOST_PAGE_EDIT, 9, 0, -1, 0, r) == XR_HOST_ZONE_PAGE);
    xrHostCloseRect(r);
    CHECK(sheetZone(XR_HOST_PAGE_EDIT, 9, 0, -1, 0, r) == XR_HOST_ZONE_CLOSE);
    xrHostConfirmSendRect(r);
    XrHostSheet ask = { XR_HOST_PAGE_EDIT, 9, 0, 3, 0, 1, 0 };
    CHECK(xrHostSheetZone(&ask, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f) == XR_HOST_ZONE_CONFIRM_SEND);
    xrHostCellRect(0, r);
    CHECK(xrHostSheetZone(&ask, (r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f) == XR_HOST_ZONE_NONE);
    // a macro's name takes its own bytes and no more
    XrHostCompose c;
    xrHostComposeStart(&c);
    c.most = 3;
    for (int i = 0; i < 5; i++) xrHostComposeKey(&c, 'a' + i);
    CHECK(strcmp(c.text, "abc") == 0);
}

int main(void) {
    testMacroPages();
    testAppMacros();
    testPcPage();
    testCompose();
    testQuick();
    testZones();
    testParse();
    testHold();
    testFile();
    testRun();
    testChord();
    return checksDone("xr_hostkeys");
}
