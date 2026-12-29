// See xr_macroedit.h. GPLv3.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "xr_macroedit.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "xr_bind.h"
#include "xr_kbfull.h"

// ---- a combo ----------------------------------------------------------------------------------------------

static const struct {
    int bits;
    const char* file;
    const char* name;
} MODS[4] = {
    { KBF_LCTRL | KBF_RCTRL, "ctrl", "Ctrl" }, { KBF_LSHIFT | KBF_RSHIFT, "shift", "Shift" },
    { KBF_LALT | KBF_RALT, "alt", "Alt" }, { KBF_LWIN | KBF_RWIN, "win", "Win" },
};

static void combo(int vk, int mods, int named, char* out, size_t cap) {
    char m[32] = "";
    for (int i = 0; i < 4; i++) {
        if (mods & MODS[i].bits) {
            strcat(m, named ? MODS[i].name : MODS[i].file);
            strcat(m, "+");
        }
    }
    char key[32];
    const char* k = xrBindKeyName(vk);
    if (k != NULL) {
        snprintf(key, sizeof(key), "%s", k);
    }
    else {
        snprintf(key, sizeof(key), "0x%02X", (unsigned)vk & 0xFFu);
    }
    if (named && key[0] >= 'a' && key[0] <= 'z') {
        key[0] = (char)(key[0] - 'a' + 'A');
    }
    snprintf(out, cap, "%s%s", m, key);
}

void xrMacroSteps(int vk, int mods, char* out, size_t cap) {
    combo(vk, mods, 0, out, cap);
}

void xrMacroStepsName(int vk, int mods, char* out, size_t cap) {
    combo(vk, mods, 1, out, cap);
}

// ---- a name -----------------------------------------------------------------------------------------------

// Among the app's own (app) or the others
static int findName(const XrMacros* m, int app, const char* name) {
    int first = app ? XR_MACRO_APP : 0;
    for (int i = first; m != NULL && xrMacroAt(m, i) != NULL; i++) {
        if (strcasecmp(m->macro[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

// Cut to `most` bytes, never inside a UTF-8 character, and without spaces at the end
static void cutName(char* s, size_t most) {
    size_t n = strlen(s);
    if (n > most) {
        n = most;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
            n--;
        }
    }
    while (n > 0 && s[n - 1] == ' ') {
        n--;
    }
    s[n] = '\0';
}

int xrMacroNameClean(const XrMacros* m, int app, const char* typed, int self, char out[XR_MACRO_NAME]) {
    char base[XR_MACRO_NAME * 4];
    size_t n = 0;
    for (const char* p = typed; *p != '\0' && n + 1 < sizeof(base); p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 32 || c == 127 || c == '=') {
            continue;
        }
        if (n == 0 && (c == ' ' || c == '#' || c == ';' || c == '[')) {
            continue;
        }
        base[n++] = (char)c;
    }
    base[n] = '\0';
    cutName(base, XR_MACRO_NAME - 1);
    snprintf(out, XR_MACRO_NAME, "%s", base);
    for (int k = 2; out[0] != '\0'; k++) {
        int has = findName(m, app, out);
        if (has < 0 || has == self) {
            return 1;
        }
        char tail[16];
        int t = snprintf(tail, sizeof(tail), " %d", k);
        char head[sizeof(base)];
        memcpy(head, base, sizeof(head));
        cutName(head, (size_t)(XR_MACRO_NAME - 1 - t));
        snprintf(out, XR_MACRO_NAME, "%.*s%s", XR_MACRO_NAME - 1 - t, head, tail);
    }
    return 0;
}

// ---- the text ---------------------------------------------------------------------------------------------

#define TEXT_MAX 65536   // what xrMacrosLoadFile reads

// A line's text, its end of line left out
typedef struct {
    size_t at, len;
} Span;

static Span lineSpan(const char* text, int line) {
    size_t at = 0;
    if (strncmp(text, "\xEF\xBB\xBF", 3) == 0) {
        at = 3;
    }
    for (int i = 1; i < line; i++) {
        const char* nl = strchr(text + at, '\n');
        if (nl == NULL) {
            break;
        }
        at = (size_t)(nl - text) + 1;
    }
    size_t len = strcspn(text + at, "\n");
    if (len > 0 && text[at + len - 1] == '\r') {
        len--;
    }
    return (Span){ at, len };
}

// text with the len bytes at `at` replaced
static char* splice(const char* text, size_t at, size_t len, const char* with, size_t withLen) {
    size_t n = strlen(text);
    char* out = malloc(n - len + withLen + 1);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, text, at);
    memcpy(out + at, with, withLen);
    memcpy(out + at + withLen, text + at + len, n - at - len + 1);
    return out;
}

// The macros of a text, to free()
static XrMacros* parsed(const char* text, const char* app) {
    XrMacros* m = malloc(sizeof(*m));
    if (m != NULL) {
        xrMacrosParseApp(m, text, app);
    }
    return m;
}

static int countOf(const XrMacros* m, const char* app) {
    return app != NULL ? m->appCount : m->count;
}

// What was made, if it reads back as it should: no fewer macros than that (a line left out until now, for its
// name or for the room, may have come in), and this one, if any, among them
static char* checked(char* out, const char* app, int count, const char* name) {
    XrMacros* m = out != NULL && strlen(out) <= TEXT_MAX ? parsed(out, app) : NULL;
    int ok = m != NULL && countOf(m, app) >= count && (name == NULL || findName(m, app != NULL, name) >= 0);
    free(m);
    if (!ok) {
        free(out);
        return NULL;
    }
    return out;
}

char* xrMacroTextAdd(const char* text, const char* app, const char* name, const char* steps) {
    if (text == NULL) {
        text = "";
    }
    XrMacros* m = parsed(text, app);
    if (m == NULL || (app != NULL && !xrMacroAppOk(app))) {
        free(m);
        return NULL;
    }
    int count = countOf(m, app);
    int taken = findName(m, app != NULL, name) >= 0;
    int after = count > 0 ? m->macro[(app != NULL ? XR_MACRO_APP : 0) + count - 1].line : app != NULL ? m->appLine : 0;
    free(m);
    if (taken) {
        return NULL;
    }
    const char* eol = strstr(text, "\r\n") != NULL ? "\r\n" : "\n";
    char line[512];
    size_t at = strlen(text);
    if (after > 0) {
        // under the last one, or the heading with none, so it is in its section whatever comes after
        Span s = lineSpan(text, after);
        at = s.at + s.len;
        snprintf(line, sizeof(line), "%s%s = %s", eol, name, steps);
        return checked(splice(text, at, 0, line, strlen(line)), app, count + 1, name);
    }
    const char* start = at > 0 && text[at - 1] != '\n' ? eol : "";
    if (app != NULL) {
        snprintf(line, sizeof(line), "%s%s[app \"%s\"]%s%s = %s%s", start, at > 0 ? eol : "", app, eol, name, steps, eol);
        return checked(splice(text, at, 0, line, strlen(line)), app, 1, name);
    }
    if (strcasestr(text, "[macros]") != NULL) {
        snprintf(line, sizeof(line), "%s%s = %s%s", start, name, steps, eol);
        char* out = checked(splice(text, at, 0, line, strlen(line)), app, 1, name);
        if (out != NULL) {
            return out;
        }
    }
    snprintf(line, sizeof(line), "%s[macros]%s%s = %s%s", start, eol, name, steps, eol);
    return checked(splice(text, at, 0, line, strlen(line)), app, 1, name);
}

char* xrMacroTextRename(const char* text, const char* app, const char* name, const char* to) {
    XrMacros* m = parsed(text, app);
    int i = findName(m, app != NULL, name);
    if (i < 0) {
        free(m);
        return NULL;
    }
    int count = countOf(m, app);
    Span s = lineSpan(text, m->macro[i].line);
    size_t old = strlen(m->macro[i].name);
    free(m);
    while (text[s.at] == ' ' || text[s.at] == '\t') {
        s.at++;
    }
    return checked(splice(text, s.at, old, to, strlen(to)), app, count, to);
}

char* xrMacroTextHold(const char* text, const char* app, const char* name, int hold) {
    XrMacros* m = parsed(text, app);
    int i = findName(m, app != NULL, name);
    if (i < 0 || !xrMacroCanHold(&m->macro[i])) {
        free(m);
        return NULL;
    }
    int count = countOf(m, app);
    int held = xrHostSeqHolds(&m->macro[i].seq);
    Span s = lineSpan(text, m->macro[i].line);
    free(m);
    const char* end = text + s.at + s.len;
    const char* p = memchr(text + s.at, '=', s.len);
    char line[1024];   // of 511 characters at most
    size_t n = 0;
    int was = '=';
    if (held == (hold != 0) || p == NULL) {
        return held == (hold != 0) ? strdup(text) : NULL;
    }
    size_t at = (size_t)(++p - text);
    for (int comment = 0; p < end && n + 8 < sizeof(line); was = *p++) {
        int first = strchr("= \t,", was) != NULL && strchr(" \t,", *p) == NULL;
        comment |= first && was != ',' && (*p == ';' || *p == '#');
        if (first && !comment) {
            // "key:" before a key means nothing, and hold: does not go with it
            size_t lead = strncasecmp(p, held ? "hold:" : "key:", held ? 5 : 4) == 0 ? (held ? 5 : 4) : 0;
            n += (size_t)snprintf(line + n, sizeof(line) - n, "%s", hold ? "hold:" : "");
            p += lead;
        }
        line[n++] = *p;
    }
    if (p < end) {
        return NULL;
    }
    char* out = checked(splice(text, at, (size_t)(end - text) - at, line, n), app, count, name);
    m = out != NULL ? parsed(out, app) : NULL;
    int ok = m != NULL && xrHostSeqHolds(&m->macro[findName(m, app != NULL, name)].seq) == (hold != 0);
    free(m);
    if (!ok) {
        free(out);
        return NULL;
    }
    return out;
}

char* xrMacroTextRemove(const char* text, const char* app, const char* name) {
    XrMacros* m = parsed(text, app);
    int i = findName(m, app != NULL, name);
    if (i < 0) {
        free(m);
        return NULL;
    }
    int count = countOf(m, app);
    Span s = lineSpan(text, m->macro[i].line);
    free(m);
    size_t len = s.len;
    if (text[s.at + len] == '\r') {
        len++;
    }
    if (text[s.at + len] == '\n') {
        len++;
    }
    return checked(splice(text, s.at, len, "", 0), app, count - 1, NULL);
}

char* xrMacroTextSwap(const char* text, const char* app, const char* a, const char* b) {
    XrMacros* m = parsed(text, app);
    int ia = findName(m, app != NULL, a), ib = findName(m, app != NULL, b);
    if (ia < 0 || ib < 0 || ia == ib) {
        free(m);
        return NULL;
    }
    int count = countOf(m, app);
    Span first = lineSpan(text, m->macro[ia < ib ? ia : ib].line);
    Span second = lineSpan(text, m->macro[ia < ib ? ib : ia].line);
    free(m);
    size_t n = strlen(text);
    char* out = malloc(n + 1);
    if (out == NULL) {
        return NULL;
    }
    size_t between = second.at - (first.at + first.len);
    char* p = out;
    memcpy(p, text, first.at);
    p += first.at;
    memcpy(p, text + second.at, second.len);
    p += second.len;
    memcpy(p, text + first.at + first.len, between);
    p += between;
    memcpy(p, text + first.at, first.len);
    p += first.len;
    memcpy(p, text + second.at + second.len, n - second.at - second.len + 1);
    return checked(out, app, count, a);
}

// ---- the file ---------------------------------------------------------------------------------------------

char* xrMacroFileRead(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return errno == ENOENT ? strdup("") : NULL;
    }
    char* text = malloc(TEXT_MAX + 1);
    size_t got = text != NULL ? fread(text, 1, TEXT_MAX, f) : 0;
    // Longer than is read, or with a zero byte in it: a change would lose what comes after
    if (text != NULL && (ferror(f) || fgetc(f) != EOF || memchr(text, '\0', got) != NULL)) {
        free(text);
        text = NULL;
    }
    fclose(f);
    if (text != NULL) {
        text[got] = '\0';
    }
    return text;
}

int xrMacroFileWrite(const char* path, const char* text) {
    char real[PATH_MAX];
    struct stat st;
    int was = realpath(path, real) != NULL && stat(real, &st) == 0;
    if (!was) {
        snprintf(real, sizeof(real), "%s", path);
    }
    char tmp[PATH_MAX + 8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", real);
    FILE* f = fopen(tmp, "wb");
    char* slash = strrchr(real, '/');
    if (f == NULL && errno == ENOENT && slash != NULL) {
        *slash = '\0';   // the settings' folder, before anything is saved in it
        mkdir(real, 0755);
        *slash = '/';
        f = fopen(tmp, "wb");
    }
    if (f == NULL) {
        return 0;
    }
    size_t n = strlen(text);
    int ok = fwrite(text, 1, n, f) == n;
    if (was) {
        ok = fchmod(fileno(f), st.st_mode & 07777) == 0 && ok;
    }
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(tmp, real) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}
