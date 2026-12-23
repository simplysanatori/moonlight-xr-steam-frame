// Moonlight XR Native, tests/xrcore: the text of Steam's keyboard put back together (xr/core/xr_kbtext.h). GPLv3.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "xr_kbtext.h"

static char g_got[4096];

static void take(void* user, int vk, const char* text) {
    (void)user;
    size_t n = strlen(g_got);
    if (vk) snprintf(g_got + n, sizeof(g_got) - n, "<%02x>", vk);
    else snprintf(g_got + n, sizeof(g_got) - n, "{%s}", text);
}

// Each part an event; all of them come together, then a time with nothing
static int types(const char* want, int parts, ...) {
    KbText t;
    kbTextReset(&t);
    g_got[0] = 0;
    va_list ap;
    va_start(ap, parts);
    for (int i = 0; i < parts; i++) {
        const char* p = va_arg(ap, const char*);
        kbTextFeed(&t, p, (int)strlen(p), take, NULL);
    }
    va_end(ap);
    kbTextEnd(&t, 0, take, NULL);
    kbTextEnd(&t, 1, take, NULL);
    if (strcmp(g_got, want) != 0) printf("got %s, not %s\n", g_got, want);
    return strcmp(g_got, want) == 0;
}

int main(void) {
    CHECK(types("{abc}", 3, "a", "b", "c"));
    CHECK(types("{Hello, world!}", 2, "Hello, ", "world!"));
    // The keys
    CHECK(types("{a}<08><0d><09>", 4, "a", "\b", "\n", "\t"));
    CHECK(types("<08><0d><0d><0d>", 4, "\x7f", "\r", "\r\n", "\n"));
    CHECK(types("<0d>", 2, "\r", "\n"));   // one Enter, cut in two
    CHECK(types("<25><26><27><28>", 4, "\x1b[D", "\x1b[A", "\x1b[C", "\x1b[B"));
    CHECK(types("<24><23><2e>", 1, "\x1b[H\x1b[F\x1b[3~"));
    CHECK(types("{x}<25>{y}", 5, "x", "\x1b", "[", "D", "y"));
    CHECK(types("<1b>", 1, "\x1b"));
    CHECK(types("<1b>{q}<1b><25>", 3, "\x1b", "q\x1b", "\x1b[D"));
    CHECK(types("{ab}", 1, "a\x1b[5;2~\x01\x02" "b"));   // keys nobody has
    // Characters of every length, whole and cut anywhere
    const char* s = "\xC3\xA9\xE3\x81\x82\xED\x95\x9C\xF0\x9F\x98\x80";   // e acute, a hiragana, a hangul, an emoji
    char want[64];
    snprintf(want, sizeof want, "{%s}", s);
    CHECK(types(want, 1, s));
    for (size_t cut = 1; cut < strlen(s); cut++) {
        char a[32], b[32];
        snprintf(a, sizeof a, "%.*s", (int)cut, s);
        snprintf(b, sizeof b, "%s", s + cut);
        CHECK(types(want, 2, a, b));
    }
    // A family joined of three people, 7 bytes an event as OpenVR cuts it
    CHECK(types("{\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7}", 3,
                "\xF0\x9F\x91\xA8\xE2\x80\x8D", "\xF0\x9F\x91\xA9\xE2\x80\x8D", "\xF0\x9F\x91\xA7"));
    // Half a character is kept, never sent
    KbText t;
    kbTextReset(&t);
    g_got[0] = 0;
    kbTextFeed(&t, "a\xE3\x81", 3, take, NULL);
    kbTextEnd(&t, 0, take, NULL);
    kbTextEnd(&t, 1, take, NULL);
    CHECK(strcmp(g_got, "{a}") == 0 && t.heldLen == 2);
    kbTextFeed(&t, "\x82", 1, take, NULL);
    kbTextEnd(&t, 0, take, NULL);
    CHECK(strcmp(g_got, "{a}{\xE3\x81\x82}") == 0 && t.dropped == 0);
    // What is no UTF-8 is left out, and what follows is not
    CHECK(types("{ab}", 1, "a\xE3\x81" "b"));
    CHECK(types("{ab}", 1, "a\xED\xA0\x80\xC0\x80\xFF\x80" "b"));
    // Longer than a run: cut between characters
    kbTextReset(&t);
    g_got[0] = 0;
    for (int i = 0; i < 200; i++) kbTextFeed(&t, "\xE3\x81\x82", 3, take, NULL);
    kbTextEnd(&t, 0, take, NULL);
    int chars = 0, bad = 0;
    for (const char* p = g_got; *p;) {
        if (*p == '{' || *p == '}') p++;
        else if (strncmp(p, "\xE3\x81\x82", 3) == 0) { chars++; p += 3; }
        else { bad++; p++; }
    }
    CHECK(chars == 200 && bad == 0);
    return checksDone("kbtext");
}
