// Moonlight XR Native (1.4.0): the flat window's rules with no window or GPU in them (flat_ui.h). GPLv3.
#include "flat_ui.h"

#include <string.h>

// SDL2's keycodes (SDL_keycode.h): a key that types a character is that character, the rest its scancode | 1 << 30.
// flat_window.c checks these against SDL's own at build time.
#define SK(sc) ((int32_t)((sc) | (1 << 30)))

int flatui_key_vk(int32_t k) {
    switch (k) {
    case '\r': return 0x0D;           // SDLK_RETURN
    case SK(88): return 0x0D;         // SDLK_KP_ENTER
    case '\b': return 0x08;           // SDLK_BACKSPACE
    case '\t': return 0x09;           // SDLK_TAB
    case 27: return 0x1B;             // SDLK_ESCAPE
    case 127: return 0x2E;            // SDLK_DELETE
    case SK(74): return 0x24;         // SDLK_HOME
    case SK(75): return 0x21;         // SDLK_PAGEUP
    case SK(77): return 0x23;         // SDLK_END
    case SK(78): return 0x22;         // SDLK_PAGEDOWN
    case SK(79): return 0x27;         // SDLK_RIGHT
    case SK(80): return 0x25;         // SDLK_LEFT
    case SK(81): return 0x28;         // SDLK_DOWN
    case SK(82): return 0x26;         // SDLK_UP
    default:
        break;
    }
    if (k >= SK(58) && k <= SK(69)) return 0x70 + (k - SK(58));    // F1..F12
    if (k >= SK(104) && k <= SK(115)) return 0x7C + (k - SK(104)); // F13..F24
    return 0;
}

int flatui_key_mods(int m) {
    int r = 0;
    if (m & 0x0003) r |= 0x01; // KMOD_SHIFT
    if (m & 0x00C0) r |= 0x02; // KMOD_CTRL
    if (m & 0x0300) r |= 0x04; // KMOD_ALT
    if (m & 0x0C00) r |= 0x08; // KMOD_GUI
    return r;
}

size_t flatui_text_clean(const char* in, char* out, size_t cap) {
    size_t n = 0;
    if (!out || cap == 0) return 0;
    const unsigned char* p = (const unsigned char*)(in ? in : "");
    while (*p) {
        if (*p < 0x20 || *p == 0x7F) {
            p++;
            continue;
        }
        // whole characters only: one that does not fit in cap is left out with the rest
        size_t len = *p >= 0xF0 ? 4 : *p >= 0xE0 ? 3 : *p >= 0xC0 ? 2 : 1;
        size_t have = 1;
        while (have < len && p[have] && (p[have] & 0xC0) == 0x80) have++;
        if (have < len || (*p & 0xC0) == 0x80) { // a broken sequence: its bytes skipped
            p += have;
            continue;
        }
        if (n + len + 1 > cap) break;
        memcpy(out + n, p, len);
        n += len;
        p += len;
    }
    out[n] = 0;
    return n;
}

int flatui_window_keys_wanted(int ungrabbedKeyboards) { return ungrabbedKeyboards <= 0; }

int flatui_cursor_shown(int menuOpen, int x, int y, int fx, int fy, int fw, int fh) {
    if (menuOpen) return 1;
    if (x < 0 || y < 0) return 1;
    int over = x >= fx && y >= fy && x < fx + fw && y < fy + fh;
    return !over;
}

int64_t flatui_pace_next(int64_t last, int64_t now, int hz) {
    if (hz <= 0) hz = 60;
    int64_t period = 1000000000LL / hz;
    if (last <= 0) return now;
    int64_t next = last + period;
    if (now - next >= period) return now; // a whole refresh or more behind: the missed ones are skipped
    return next;
}
