// Moonlight XR Native (lane steamkb-160): see xr_kbtext.h. GPLv3.
#include "xr_kbtext.h"

#include <string.h>

#define ESC 0x1B

void kbTextReset(KbText* t) {
    memset(t, 0, sizeof(*t));
}

static void flushRun(KbText* t, KbTextOut out, void* user) {
    if (t->runLen > 0) {
        t->run[t->runLen] = 0;
        t->runLen = 0;
        out(user, 0, t->run);
    }
}

static void key(KbText* t, int vk, KbTextOut out, void* user) {
    flushRun(t, out, user);
    out(user, vk, NULL);
}

// How long the character this byte starts is, 0 for a byte that starts none
static int charLen(unsigned char c) {
    return c < 0x80 ? 1 : c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
}

// Whether the held bytes, all there, are a character (no surrogate, nothing written longer than it has to be)
static int charOk(const unsigned char* b, int n) {
    if (n == 3) return !(b[0] == 0xE0 && b[1] < 0xA0) && !(b[0] == 0xED && b[1] > 0x9F);
    if (n == 4) return !(b[0] == 0xF0 && b[1] < 0x90) && !(b[0] == 0xF4 && b[1] > 0x8F);
    return 1;
}

static int escapeKey(const unsigned char* e, int n) {
    if (n == 3) {
        switch (e[2]) {
            case 'A': return KBT_VK_UP;
            case 'B': return KBT_VK_DOWN;
            case 'C': return KBT_VK_RIGHT;
            case 'D': return KBT_VK_LEFT;
            case 'F': return KBT_VK_END;
            case 'H': return KBT_VK_HOME;
            default: return 0;
        }
    }
    return n == 4 && e[2] == '3' && e[3] == '~' ? KBT_VK_DELETE : 0;
}

static void feedByte(KbText* t, unsigned char c, KbTextOut out, void* user) {
    if (t->heldLen > 0 && t->held[0] == ESC) {
        if (t->heldLen == 1 && c != '[') {
            t->heldLen = 0;   // an Esc by itself, and c is the next key
            key(t, KBT_VK_ESC, out, user);
        }
        else {
            t->held[t->heldLen++] = c;
            if (t->heldLen > 2 && c >= 0x40 && c <= 0x7E) {
                int vk = escapeKey(t->held, t->heldLen);
                t->heldLen = 0;
                if (vk) key(t, vk, out, user);
            }
            else if (t->heldLen == (int)sizeof(t->held)) {
                t->dropped += t->heldLen;
                t->heldLen = 0;
            }
            return;
        }
    }
    else if (t->heldLen > 0) {
        if ((c & 0xC0) == 0x80) {
            t->held[t->heldLen++] = c;
            int want = charLen(t->held[0]);
            if (t->heldLen < want) return;
            if (charOk(t->held, want)) {
                if (t->runLen + want >= KBT_RUN) flushRun(t, out, user);
                memcpy(t->run + t->runLen, t->held, (size_t)want);
                t->runLen += want;
            }
            else t->dropped += want;
            t->heldLen = 0;
            return;
        }
        t->dropped += t->heldLen;   // its rest never came
        t->heldLen = 0;
    }

    int cr = t->lastCr;
    t->lastCr = c == '\r';
    if (c == '\n' && cr) return;
    if (c == '\r' || c == '\n') key(t, KBT_VK_ENTER, out, user);
    else if (c == '\t') key(t, KBT_VK_TAB, out, user);
    else if (c == '\b' || c == 0x7F) key(t, KBT_VK_BACK, out, user);
    else if (c == ESC || charLen(c) > 1) t->held[t->heldLen++] = c;
    else if (c < 0x20 || charLen(c) == 0) t->dropped++;
    else {
        if (t->runLen + 1 >= KBT_RUN) flushRun(t, out, user);
        t->run[t->runLen++] = (char)c;
    }
}

void kbTextFeed(KbText* t, const char* bytes, int n, KbTextOut out, void* user) {
    for (int i = 0; i < n; i++) feedByte(t, (unsigned char)bytes[i], out, user);
}

void kbTextEnd(KbText* t, int idle, KbTextOut out, void* user) {
    if (idle && t->heldLen == 1 && t->held[0] == ESC) {
        t->heldLen = 0;
        key(t, KBT_VK_ESC, out, user);
    }
    flushRun(t, out, user);
}
