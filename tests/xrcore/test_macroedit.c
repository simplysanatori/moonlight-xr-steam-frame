// macros.ini changed from the headset (xr_macroedit.h): only the macro's own line is touched, whatever else the
// file has; names the file can hold; the file written in place. GPLv3.
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "xr_kbfull.h"
#include "xr_macroedit.h"

static XrMacros g_m;

static int is(char* got, const char* want) {
    int ok = got != NULL && strcmp(got, want) == 0;
    if (!ok) fprintf(stderr, "got:\n%s\nwanted:\n%s\n", got != NULL ? got : "(nothing)", want);
    free(got);
    return ok;
}

static void combos(void) {
    char s[64];
    xrMacroSteps(0x74, 0, s, sizeof(s));
    CHECK(strcmp(s, "F5") == 0);
    xrMacroSteps(0x1B, KBF_RCTRL | KBF_LSHIFT, s, sizeof(s));
    CHECK(strcmp(s, "ctrl+shift+esc") == 0);
    xrMacroStepsName(0x1B, KBF_LCTRL | KBF_RSHIFT | KBF_LALT | KBF_LWIN, s, sizeof(s));
    CHECK(strcmp(s, "Ctrl+Shift+Alt+Win+Esc") == 0);
    // Every key a combo can be reads back as itself
    for (int vk = 1; vk < 0xFF; vk++) {
        for (int mods = 0; mods < 16; mods++) {
            int m = (mods & 1 ? KBF_LCTRL : 0) | (mods & 2 ? KBF_LSHIFT : 0) | (mods & 4 ? KBF_LALT : 0) | (mods & 8 ? KBF_LWIN : 0);
            char line[96];
            xrMacroSteps(vk, m, s, sizeof(s));
            snprintf(line, sizeof(line), "a = %s\n", s);
            if (xrMacrosParse(&g_m, line) != 1 || g_m.macro[0].seq.step[0].vk != vk || g_m.macro[0].seq.step[0].mods != m
                || g_m.macro[0].seq.count != 1) {
                fprintf(stderr, "vk 0x%02x mods 0x%02x: %s\n", vk, m, s);
                CHECK(0);
            }
        }
    }
    CHECK(1);
}

static void names(void) {
    char n[XR_MACRO_NAME];
    xrMacrosParse(&g_m, "Save = F5\nsave 2 = F6\n");
    CHECK(xrMacroNameClean(&g_m, "Load", -1, n) && strcmp(n, "Load") == 0);
    CHECK(xrMacroNameClean(&g_m, "  #;[a = b]  ", -1, n) && strcmp(n, "a  b]") == 0);
    CHECK(xrMacroNameClean(&g_m, "SAVE", -1, n) && strcmp(n, "SAVE 3") == 0);
    CHECK(xrMacroNameClean(&g_m, "SAVE", 0, n) && strcmp(n, "SAVE") == 0);   // its own, in capitals
    CHECK(!xrMacroNameClean(&g_m, "", -1, n) && !xrMacroNameClean(&g_m, " == ", -1, n));
    CHECK(xrMacroNameClean(&g_m, "a name with more to it than there is room for", -1, n) && strlen(n) <= XR_MACRO_NAME - 1);
    // cut between characters
    CHECK(xrMacroNameClean(&g_m, "abcdefghijklmnopqrstuvwxyz\xC3\xA9", -1, n) && strcmp(n, "abcdefghijklmnopqrstuvwxyz") == 0);
    // a long one taken: the number still fits
    xrMacrosParse(&g_m, "abcdefghijklmnopqrstuvwxyz1 = F5\n");
    CHECK(xrMacroNameClean(&g_m, "abcdefghijklmnopqrstuvwxyz1", -1, n) && strcmp(n, "abcdefghijklmnopqrstuvwxy 2") == 0);
}

static const char* const FILE_TEXT =
    "\xEF\xBB\xBF# mine\r\n"
    "  Quick save  =  F5   ; the usual\r\n"
    "not right\r\n"
    "\r\n"
    "Twice = down:alt, tab, tab, up:alt\r\n"
    "[other]\r\n"
    "x = y";

static void edits(void) {
    CHECK(is(xrMacroTextRename(FILE_TEXT, "quick SAVE", "Save"),
             "\xEF\xBB\xBF# mine\r\n  Save  =  F5   ; the usual\r\nnot right\r\n\r\nTwice = down:alt, tab, tab, up:alt\r\n"
             "[other]\r\nx = y"));
    CHECK(is(xrMacroTextRemove(FILE_TEXT, "Quick save"),
             "\xEF\xBB\xBF# mine\r\nnot right\r\n\r\nTwice = down:alt, tab, tab, up:alt\r\n[other]\r\nx = y"));
    CHECK(is(xrMacroTextSwap(FILE_TEXT, "Twice", "Quick save"),
             "\xEF\xBB\xBF# mine\r\nTwice = down:alt, tab, tab, up:alt\r\nnot right\r\n\r\n  Quick save  =  F5   ; the usual\r\n"
             "[other]\r\nx = y"));
    // under the last macro, not in the section after it
    CHECK(is(xrMacroTextAdd(FILE_TEXT, "Mute", "ctrl+M"),
             "\xEF\xBB\xBF# mine\r\n  Quick save  =  F5   ; the usual\r\nnot right\r\n\r\nTwice = down:alt, tab, tab, up:alt\r\n"
             "Mute = ctrl+M\r\n[other]\r\nx = y"));
    // no file, one of comments, one with the heading, one that ends elsewhere
    CHECK(is(xrMacroTextAdd(NULL, "A", "F5"), "[macros]\nA = F5\n"));
    CHECK(is(xrMacroTextAdd("# none yet", "A", "F5"), "# none yet\n[macros]\nA = F5\n"));
    CHECK(is(xrMacroTextAdd("[Macros]\n", "A", "F5"), "[Macros]\nA = F5\n"));
    CHECK(is(xrMacroTextAdd("[macros]\n[other]\n", "A", "F5"), "[macros]\n[other]\n[macros]\nA = F5\n"));
    // the first line, and a last one without its end
    CHECK(is(xrMacroTextRemove("A = F5\nB = F6", "A"), "B = F6"));
    CHECK(is(xrMacroTextRemove("A = F5\nB = F6", "B"), "A = F5\n"));
    CHECK(is(xrMacroTextSwap("A = F5\nB = F6", "A", "B"), "B = F6\nA = F5"));
    CHECK(is(xrMacroTextAdd("A = F5", "B", "F6"), "A = F5\nB = F6"));
    // a second line of the name comes in when the first goes
    CHECK(is(xrMacroTextRemove("A = F5\na = F6\n", "A"), "a = F6\n"));
    CHECK(is(xrMacroTextRename("A = F5\na = F6\n", "A", "B"), "B = F5\na = F6\n"));
    // what cannot be: no such macro, a name taken, names and steps that would not read back
    CHECK(xrMacroTextRemove(FILE_TEXT, "Nope") == NULL && xrMacroTextRename(FILE_TEXT, "Nope", "A") == NULL);
    CHECK(xrMacroTextAdd(FILE_TEXT, "twice", "F5") == NULL && xrMacroTextRename(FILE_TEXT, "Quick save", "twice") == NULL);
    CHECK(xrMacroTextAdd(FILE_TEXT, "A", "frobnicate") == NULL && xrMacroTextAdd(FILE_TEXT, "#A", "F5") == NULL);
    CHECK(xrMacroTextSwap(FILE_TEXT, "Twice", "Twice") == NULL);
    // full: 32 and no more; one out of 33 lets the last in
    char big[1024], n[16];
    int len = 0;
    for (int i = 0; i < XR_MACRO_MAX + 1; i++) len += snprintf(big + len, sizeof(big) - (size_t)len, "M%d = F5\n", i);
    CHECK(xrMacroTextAdd(big, "More", "F5") == NULL);
    char* less = xrMacroTextRemove(big, "M3");
    CHECK(less != NULL && xrMacrosParse(&g_m, less) == XR_MACRO_MAX && g_m.errors == 0);
    snprintf(n, sizeof(n), "M%d", XR_MACRO_MAX);
    CHECK(strcmp(g_m.macro[XR_MACRO_MAX - 1].name, n) == 0);
    free(less);
}

// Hold: hold: in front of each of its keys, and off again; the rest of the line as it was
static void holds(void) {
    CHECK(is(xrMacroTextHold(FILE_TEXT, "quick save", 1),
             "\xEF\xBB\xBF# mine\r\n  Quick save  =  hold:F5   ; the usual\r\nnot right\r\n\r\nTwice = down:alt, tab, tab, up:alt\r\n"
             "[other]\r\nx = y"));
    CHECK(is(xrMacroTextHold("A = ctrl+m,e\tkey:w # a key, or two\nB = F5", "A", 1), "A = hold:ctrl+m,hold:e\thold:w # a key, or two\nB = F5"));
    CHECK(is(xrMacroTextHold("A = hold:ctrl+m,HOLD:e\thold:w # a key, or two\nB = F5", "A", 0), "A = ctrl+m,e\tw # a key, or two\nB = F5"));
    CHECK(is(xrMacroTextHold("A=v", "A", 1), "A=hold:v") && is(xrMacroTextHold("A=hold:v", "A", 0), "A=v"));
    CHECK(is(xrMacroTextHold("A = v", "A", 0), "A = v") && is(xrMacroTextHold("A = hold:v", "A", 1), "A = hold:v"));
    // not one with other steps, a question or five keys
    CHECK(xrMacroTextHold(FILE_TEXT, "Twice", 1) == NULL && xrMacroTextHold("A = !v", "A", 1) == NULL
          && xrMacroTextHold("A = a b c d e", "A", 1) == NULL && xrMacroTextHold(FILE_TEXT, "Nope", 1) == NULL);
    // the longest line there can be
    char big[600], *got;
    int len = snprintf(big, sizeof(big), "A = ");
    for (int i = 0; i < 32; i++) len += snprintf(big + len, sizeof(big) - (size_t)len, "%s ", i & 1 ? "ctrl+shift+alt+win+esc" : "b");
    got = xrMacroTextHold(big, "A", 1);
    CHECK(got == NULL);   // its line would be longer than the parser reads
    free(got);
    memset(big, ' ', 500);
    memcpy(big, "A = b", 5);
    snprintf(big + 498, sizeof(big) - 498, "c");
    got = xrMacroTextHold(big, "A", 1);
    CHECK(got != NULL && strlen(got) == strlen(big) + 10 && xrMacrosParse(&g_m, got) == 1 && xrHostSeqHolds(&g_m.macro[0].seq));
    free(got);
}

static void files(void) {
    char dir[] = "/tmp/mlxr-macroedit-XXXXXX", path[64], link[64];
    CHECK(mkdtemp(dir) != NULL);
    snprintf(path, sizeof(path), "%s/new/macros.ini", dir);   // with no folder for it yet
    snprintf(link, sizeof(link), "%s/link.ini", dir);
    CHECK(is(xrMacroFileRead(path), ""));   // none is an empty one
    CHECK(xrMacroFileWrite(path, "A = F5\n") && is(xrMacroFileRead(path), "A = F5\n"));
    CHECK(chmod(path, 0600) == 0 && symlink(path, link) == 0);
    CHECK(xrMacroFileWrite(link, "B = F6\n") && is(xrMacroFileRead(path), "B = F6\n"));
    struct stat st;
    CHECK(lstat(link, &st) == 0 && S_ISLNK(st.st_mode) && stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    // longer than is read: left alone
    FILE* f = fopen(path, "wb");
    for (int i = 0; i < 70000; i++) fputc('#', f);
    fclose(f);
    CHECK(xrMacroFileRead(path) == NULL);
    CHECK(!xrMacroFileWrite("/proc/none/macros.ini", "A = F5\n"));
    unlink(link);
    unlink(path);
    char sub[64];
    snprintf(sub, sizeof(sub), "%s/new", dir);
    CHECK(rmdir(sub) == 0 && rmdir(dir) == 0);   // no .tmp left
}

int main(void) {
    combos();
    names();
    edits();
    holds();
    files();
    return checksDone("macroedit");
}
