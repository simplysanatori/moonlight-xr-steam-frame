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

// ---- the Quick Menu ---------------------------------------------------------------------------------------------

#define STICK_ON 16000
#define STICK_OFF 8000
#define STICK_FIRST_MS 400
#define STICK_REPEAT_MS 150

void flatui_menu_init(FlatUiMenu* m, int pcKeyRows) {
    memset(m, 0, sizeof(*m));
    m->pcKeyRows = pcKeyRows > 0 ? pcKeyRows : 1;
    m->pressed = -1;
}

int flatui_menu_rows(const FlatUiMenu* m) { return m->page == FLATUI_PCKEYS ? m->pcKeyRows : FLATUI_ROWS; }

void flatui_menu_set_page(FlatUiMenu* m, int page, int sel, unsigned buttons) {
    m->page = page;
    int rows = flatui_menu_rows(m);
    m->sel = page == FLATUI_QUICK && sel >= 0 && sel < rows ? sel : 0;
    m->padWas = buttons;
    m->pressed = -1;
    m->stickDir = 0;
}

static FlatUiAct move(FlatUiMenu* m, int d) {
    int rows = flatui_menu_rows(m);
    m->sel = (m->sel + d + rows) % rows;
    return FLATUI_ACT_REDRAW;
}

static FlatUiAct back(FlatUiMenu* m) {
    if (m->page == FLATUI_PCKEYS) {
        flatui_menu_set_page(m, FLATUI_QUICK, FLATUI_ROW_PCKEYS, m->padWas);
        return FLATUI_ACT_REDRAW;
    }
    return FLATUI_ACT_CLOSE;
}

FlatUiAct flatui_menu_pad(FlatUiMenu* m, unsigned b, unsigned presses, int leftY, int64_t nowMs, int* row) {
    // A tap between two frames went down and came up already: both
    unsigned tapped = presses & ~b & ~m->padWas;
    unsigned down = (b & ~m->padWas) | tapped, up = (m->padWas & ~b) | tapped;
    m->padWas = b;
    // Moonlight's chord: exactly the four (an extra button is not it), armed again once all four are let go
    if (m->chordHeld && !(b & FLATUI_CHORD)) m->chordHeld = 0;
    if (!m->chordHeld && b == FLATUI_CHORD) {
        m->chordHeld = 1;
        m->pressed = -1;
        if (m->page == FLATUI_CLOSED) {
            flatui_menu_set_page(m, FLATUI_QUICK, FLATUI_ROW_DISCONNECT, b);
            return FLATUI_ACT_OPENED;
        }
        return FLATUI_ACT_DISCONNECT_NOW;
    }
    if (m->page == FLATUI_CLOSED) return FLATUI_ACT_NONE;
    // A and B act as they come up (the press began in the menu)
    if (down & (1u << FLATUI_BTN_A)) m->pressed = FLATUI_BTN_A;
    else if (down & (1u << FLATUI_BTN_B)) m->pressed = FLATUI_BTN_B;
    if (m->pressed >= 0 && (up & (1u << m->pressed))) {
        int which = m->pressed;
        m->pressed = -1;
        if (which == FLATUI_BTN_B) return back(m);
        *row = m->sel;
        return FLATUI_ACT_CHOOSE;
    }
    if (down & (1u << FLATUI_BTN_UP)) return move(m, -1);
    if (down & (1u << FLATUI_BTN_DOWN)) return move(m, 1);
    // The left stick: a step as it leaves the middle, then again while held
    int dir = leftY <= -STICK_ON ? -1 : leftY >= STICK_ON ? 1 : 0;
    if (dir == 0 && m->stickDir != 0 && (leftY > -STICK_OFF && leftY < STICK_OFF)) m->stickDir = 0;
    if (dir != 0 && dir != m->stickDir) {
        m->stickDir = dir;
        m->stickNextMs = nowMs + STICK_FIRST_MS;
        return move(m, dir);
    }
    if (dir != 0 && dir == m->stickDir && nowMs >= m->stickNextMs) {
        m->stickNextMs = nowMs + STICK_REPEAT_MS;
        return move(m, dir);
    }
    return FLATUI_ACT_NONE;
}

FlatUiAct flatui_menu_key(FlatUiMenu* m, int vk, int* row) {
    if (m->page == FLATUI_CLOSED) return FLATUI_ACT_NONE;
    switch (vk) {
    case 0x26: return move(m, -1);   // Up
    case 0x28: return move(m, 1);    // Down
    case 0x09: return move(m, 1);    // Tab
    case 0x1B: return back(m);       // Esc
    case 0x08: return back(m);       // Backspace
    case 0x0D:                       // Enter
        *row = m->sel;
        return FLATUI_ACT_CHOOSE;
    default:
        return FLATUI_ACT_NONE;
    }
}

void flatui_menu_layout(int winW, int winH, int rows, FlatUiMenuLayout* l) {
    memset(l, 0, sizeof(*l));
    if (rows < 1) rows = 1;
    float s = (float)winH / 720.0f;
    if (s > 2.5f) s = 2.5f;
    if (s < 0.4f) s = 0.4f;
    // Too tall or too wide for the window: smaller
    float h = (88.0f + 64.0f * (float)rows + 16.0f) * s, w = 560.0f * s;
    if (h > 0.92f * (float)winH) s *= 0.92f * (float)winH / h;
    w = 560.0f * s;
    if (w > 0.9f * (float)winW) s *= 0.9f * (float)winW / w;
    l->scale = s;
    l->titleH = (int)(88.0f * s + 0.5f);
    l->rowH = (int)(64.0f * s + 0.5f);
    l->pad = (int)(16.0f * s + 0.5f);
    l->rows = rows;
    l->w = (int)(560.0f * s + 0.5f);
    l->h = l->titleH + l->rowH * rows + l->pad;
    l->x = (winW - l->w) / 2;
    l->y = (winH - l->h) / 2;
    if (l->x < 0) l->x = 0;
    if (l->y < 0) l->y = 0;
}

int flatui_menu_inside(const FlatUiMenuLayout* l, int x, int y) {
    return x >= l->x && y >= l->y && x < l->x + l->w && y < l->y + l->h;
}

int flatui_menu_row_at(const FlatUiMenuLayout* l, int x, int y) {
    if (!flatui_menu_inside(l, x, y) || l->rowH <= 0) return -1;
    int ry = y - l->y - l->titleH;
    if (ry < 0) return -1;
    int r = ry / l->rowH;
    return r < l->rows ? r : -1;
}

int flatui_mode_value(long out[4], int serverId, int width, int height) {
    if (serverId < 0 || width < 320 || height < 320 || width > 16384 || height > 16384) return 0;
    out[0] = serverId;
    out[1] = width;
    out[2] = height;
    out[3] = 1;
    return 1;
}

void flatui_mode_restore_value(long out[4], int serverId, int havePrev, const long prev[4]) {
    if (havePrev && prev) {
        for (int i = 0; i < 4; i++) out[i] = prev[i];
        return;
    }
    out[0] = serverId < 0 ? 0 : serverId;
    out[1] = 1920;
    out[2] = 1080;
    out[3] = 0;
}

int flatui_mode_control_display(const int* ids, int n) {
    for (int i = 0; i < n; i++)
        if (ids[i] == 0) return i;
    return -1;
}

int flatui_char_key(unsigned char c, int* vk, int* shift) {
    static const char shiftedDigits[] = ")!@#$%^&*(";   // Shift+0..9 on a US keyboard
    static const struct { char plain, shifted; int vk; } punct[] = {
        { '-', '_', 0xBD }, { '=', '+', 0xBB }, { '[', '{', 0xDB }, { ']', '}', 0xDD }, { '\\', '|', 0xDC },
        { ';', ':', 0xBA }, { '\'', '"', 0xDE }, { ',', '<', 0xBC }, { '.', '>', 0xBE }, { '/', '?', 0xBF },
        { '`', '~', 0xC0 },
    };
    *vk = 0;
    *shift = 0;
    if (c >= 'a' && c <= 'z') { *vk = 'A' + (c - 'a'); return 1; }
    if (c >= 'A' && c <= 'Z') { *vk = c; *shift = 1; return 1; }
    if (c >= '0' && c <= '9') { *vk = c; return 1; }
    switch (c) {
    case ' ': *vk = 0x20; return 1;
    case '\n': case '\r': *vk = 0x0D; return 1;
    case '\t': *vk = 0x09; return 1;
    case '\b': *vk = 0x08; return 1;
    default: break;
    }
    for (int d = 0; d < 10; d++)
        if (c == (unsigned char)shiftedDigits[d]) { *vk = '0' + d; *shift = 1; return 1; }
    for (size_t i = 0; i < sizeof(punct) / sizeof(punct[0]); i++) {
        if (c == (unsigned char)punct[i].plain) { *vk = punct[i].vk; return 1; }
        if (c == (unsigned char)punct[i].shifted) { *vk = punct[i].vk; *shift = 1; return 1; }
    }
    return 0;
}

int flatui_mode_fit(int sw, int sh, int ow, int oh, int* w, int* h) {
    if (sw <= 0 || sh <= 0 || ow <= 0 || oh <= 0) return 0;
    double k = (double)ow / sw;
    if ((double)oh / sh < k) k = (double)oh / sh;
    if (k > 1.0) k = 1.0;
    int fw = (int)(sw * k + 0.5), fh = (int)(sh * k + 0.5);
    fw &= ~1;
    fh &= ~1;
    if (fw > ow) fw = ow & ~1;
    if (fh > oh) fh = oh & ~1;
    if (fw < 2 || fh < 2) return 0;
    *w = fw;
    *h = fh;
    return 1;
}

void flatui_pointer_fix(int ww, int wh, int ow, int oh, int* x, int* y) {
    if (ww <= 0 || wh <= 0 || ww > ow || wh > oh || (ww == ow && wh == oh)) return;
    int nx = *x + (ow - ww) / 2, ny = *y - (oh - wh) / 2;
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx > ww - 1) nx = ww - 1;
    if (ny > wh - 1) ny = wh - 1;
    *x = nx;
    *y = ny;
}

int flatui_mode_same_shape(int sw, int sh, int ow, int oh) {
    if (sw <= 0 || sh <= 0 || ow <= 0 || oh <= 0) return 0;
    double a = (double)sw / sh, b = (double)ow / oh;
    return a > b * 0.99 && a < b * 1.01;
}
