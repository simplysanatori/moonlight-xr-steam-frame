// Moonlight XR Native (1.4.0): the flat window's rules with no window or GPU in them (flat_ui.h). GPLv3.
#include "flat_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "xr_hud.h"
#include "xr_kbfull.h"
#include "xr_shared.h"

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
    m->rows[FLATUI_PCKEYS] = pcKeyRows > 0 ? pcKeyRows : 1;
    m->rows[FLATUI_CLIPBOARD] = FLATUI_CLIP_ROWS;
    m->rows[FLATUI_COMMANDS] = 1;
    m->rows[FLATUI_CONFIRM] = FLATUI_CONFIRM_ROWS;
    m->pressed = -1;
    flatui_menu_set_quick(m, 0, 1);
}

void flatui_menu_set_quick(FlatUiMenu* m, int apollo, int commandRows) {
    int was = m->page == FLATUI_QUICK ? flatui_menu_quick_id(m, m->sel) : -1;
    static const int ORDER[FLATUI_ROW_IDS] = {
        FLATUI_ROW_DISCONNECT, FLATUI_ROW_QUIT, FLATUI_ROW_VR, FLATUI_ROW_KEYBOARD, FLATUI_ROW_PCKEYS,
        FLATUI_ROW_CLIPBOARD, FLATUI_ROW_COMMANDS, FLATUI_ROW_STATS,
    };
    m->quickCount = 0;
    for (int i = 0; i < FLATUI_ROW_IDS; i++) {
        if (!apollo && (ORDER[i] == FLATUI_ROW_CLIPBOARD || ORDER[i] == FLATUI_ROW_COMMANDS)) continue;
        m->quick[m->quickCount++] = ORDER[i];
    }
    m->rows[FLATUI_COMMANDS] = commandRows > 0 ? commandRows : 1;
    if (was >= 0) {
        int at = flatui_menu_quick_row(m, was);
        m->sel = at >= 0 ? at : 0;
    }
    // A page that went away with Apollo (another PC): back to the Quick Menu
    if (!apollo && (m->page == FLATUI_CLIPBOARD || m->page == FLATUI_COMMANDS || m->page == FLATUI_CONFIRM)) {
        m->page = FLATUI_QUICK;
        m->sel = 0;
    }
    int rows = flatui_menu_rows(m);
    if (rows > 0 && m->sel >= rows) m->sel = rows - 1;
}

int flatui_menu_rows(const FlatUiMenu* m) {
    if (m->page == FLATUI_QUICK) return m->quickCount;
    if (m->page <= FLATUI_CLOSED || m->page >= FLATUI_PAGES || m->page == FLATUI_KEYBOARD) return 0;
    return m->rows[m->page];
}

int flatui_menu_quick_id(const FlatUiMenu* m, int i) { return i >= 0 && i < m->quickCount ? m->quick[i] : -1; }

int flatui_menu_quick_row(const FlatUiMenu* m, int id) {
    for (int i = 0; i < m->quickCount; i++)
        if (m->quick[i] == id) return i;
    return -1;
}

void flatui_menu_set_page(FlatUiMenu* m, int page, int sel, unsigned buttons) {
    m->page = page >= FLATUI_CLOSED && page < FLATUI_PAGES ? page : FLATUI_CLOSED;
    int rows = flatui_menu_rows(m);
    int keep = m->page == FLATUI_QUICK || m->page == FLATUI_CONFIRM;
    m->sel = keep && sel >= 0 && sel < rows ? sel : 0;
    m->padWas = buttons;
    m->pressed = -1;
    m->stickDir = m->stickXDir = 0;
    m->dx = m->dy = 0;
}

static FlatUiAct move(FlatUiMenu* m, int d) {
    int rows = flatui_menu_rows(m);
    if (rows <= 0) return FLATUI_ACT_NONE;
    m->sel = (m->sel + d + rows) % rows;
    return FLATUI_ACT_REDRAW;
}

FlatUiAct flatui_menu_back(FlatUiMenu* m) {
    int to = -1, id = -1;
    switch (m->page) {
    case FLATUI_PCKEYS: to = FLATUI_QUICK; id = FLATUI_ROW_PCKEYS; break;
    case FLATUI_CLIPBOARD: to = FLATUI_QUICK; id = FLATUI_ROW_CLIPBOARD; break;
    case FLATUI_COMMANDS: to = FLATUI_QUICK; id = FLATUI_ROW_COMMANDS; break;
    case FLATUI_CONFIRM: {
        int from = m->confirmFrom;
        flatui_menu_set_page(m, FLATUI_COMMANDS, 0, m->padWas);
        m->sel = from >= 0 && from < m->rows[FLATUI_COMMANDS] ? from : 0;
        return FLATUI_ACT_REDRAW;
    }
    default: return FLATUI_ACT_CLOSE;
    }
    int at = flatui_menu_quick_row(m, id);
    flatui_menu_set_page(m, to, at >= 0 ? at : 0, m->padWas);
    return FLATUI_ACT_REDRAW;
}

// The stick as steps: one as it leaves the middle, then again while it is held. dir: the axis's state, -1, 0, 1
static int stickStep(FlatUiMenu* m, int value, int* dir, int64_t nowMs) {
    int d = value <= -STICK_ON ? -1 : value >= STICK_ON ? 1 : 0;
    if (d == 0 && *dir != 0 && value > -STICK_OFF && value < STICK_OFF) *dir = 0;
    if (d != 0 && d != *dir) {
        *dir = d;
        m->stickNextMs = nowMs + STICK_FIRST_MS;
        return d;
    }
    if (d != 0 && d == *dir && nowMs >= m->stickNextMs) {
        m->stickNextMs = nowMs + STICK_REPEAT_MS;
        return d;
    }
    return 0;
}

FlatUiAct flatui_menu_pad(FlatUiMenu* m, unsigned b, unsigned presses, int leftX, int leftY, int64_t nowMs, int* row) {
    // A tap between two frames went down and came up already: both
    unsigned tapped = presses & ~b & ~m->padWas;
    unsigned down = (b & ~m->padWas) | tapped, up = (m->padWas & ~b) | tapped;
    m->padWas = b;
    // Moonlight's chord: exactly the four (an extra button is not it), armed again once all four are let go
    if (m->chordHeld && !(b & FLATUI_CHORD)) m->chordHeld = 0;
    if (!m->chordHeld && b == FLATUI_CHORD) {
        m->chordHeld = 1;
        if (m->page == FLATUI_CLOSED || m->page == FLATUI_KEYBOARD) {
            // From the keyboard too: the Quick Menu (an A held on a key comes up with the page's change)
            int at = flatui_menu_quick_row(m, FLATUI_ROW_DISCONNECT);
            flatui_menu_set_page(m, FLATUI_QUICK, at >= 0 ? at : 0, b);
            return FLATUI_ACT_OPENED;
        }
        m->pressed = -1;
        return FLATUI_ACT_DISCONNECT_NOW;
    }
    if (m->page == FLATUI_CLOSED) return FLATUI_ACT_NONE;
    int kb = m->page == FLATUI_KEYBOARD;
    // A and B act as they come up (the press began in the menu); on the keyboard A goes down with the button
    if (down & (1u << FLATUI_BTN_A)) {
        m->pressed = FLATUI_BTN_A;
        if (kb) {
            if (up & (1u << FLATUI_BTN_A)) m->pressed = -2; // a tap: down now, up on the next frame
            return FLATUI_ACT_KEY_DOWN;
        }
    }
    else if (down & (1u << FLATUI_BTN_B)) {
        m->pressed = FLATUI_BTN_B;
    }
    if (kb && m->pressed == -2) {
        m->pressed = -1;
        return FLATUI_ACT_KEY_UP;
    }
    if (m->pressed >= 0 && (up & (1u << m->pressed))) {
        int which = m->pressed;
        m->pressed = -1;
        if (kb) return which == FLATUI_BTN_A ? FLATUI_ACT_KEY_UP : FLATUI_ACT_CLOSE;
        if (which == FLATUI_BTN_B) return flatui_menu_back(m);
        *row = m->sel;
        return FLATUI_ACT_CHOOSE;
    }
    int dx = (down & (1u << FLATUI_BTN_LEFT)) ? -1 : (down & (1u << FLATUI_BTN_RIGHT)) ? 1 : 0;
    int dy = (down & (1u << FLATUI_BTN_UP)) ? -1 : (down & (1u << FLATUI_BTN_DOWN)) ? 1 : 0;
    if (!dx && !dy) {
        dy = stickStep(m, leftY, &m->stickDir, nowMs);
        if (!dy) dx = stickStep(m, leftX, &m->stickXDir, nowMs);
    }
    if (kb) {
        if (!dx && !dy) return FLATUI_ACT_NONE;
        m->dx = dx;
        m->dy = dy;
        return FLATUI_ACT_MOVE;
    }
    if (dy) return move(m, dy);
    if (dx && m->page == FLATUI_QUICK && flatui_menu_quick_id(m, m->sel) == FLATUI_ROW_STATS) {
        m->dx = dx;
        *row = m->sel;
        return FLATUI_ACT_CYCLE;
    }
    return FLATUI_ACT_NONE;
}

FlatUiAct flatui_menu_key(FlatUiMenu* m, int vk, int* row) {
    if (m->page == FLATUI_CLOSED || m->page == FLATUI_KEYBOARD) return FLATUI_ACT_NONE;
    switch (vk) {
    case 0x26: return move(m, -1);   // Up
    case 0x28: return move(m, 1);    // Down
    case 0x09: return move(m, 1);    // Tab
    case 0x1B: return flatui_menu_back(m);       // Esc
    case 0x08: return flatui_menu_back(m);       // Backspace
    case 0x25: case 0x27:            // Left, Right: the Stats row's choice
        if (m->page == FLATUI_QUICK && flatui_menu_quick_id(m, m->sel) == FLATUI_ROW_STATS) {
            m->dx = vk == 0x25 ? -1 : 1;
            *row = m->sel;
            return FLATUI_ACT_CYCLE;
        }
        return FLATUI_ACT_NONE;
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

int flatui_stats_choice(int on, int style) {
    if (!on) return 0;
    if (style < STATS_STYLE_FULL || style > STATS_STYLE_LITE) style = STATS_STYLE_FULL;
    return 1 + style - STATS_STYLE_FULL;
}

void flatui_stats_set(int choice, int* on, int* style) {
    *on = choice != 0;
    if (choice > 0 && choice <= 3) *style = STATS_STYLE_FULL + choice - 1;
}

int flatui_stats_step(int choice, int dir) { return ((choice + dir) % 4 + 4) % 4; }

// ---- the keyboard -------------------------------------------------------------------------------------------------

void flatui_kb_layout(int winW, int winH, FlatUiKbLayout* l) {
    memset(l, 0, sizeof(*l));
    if (winW <= 0 || winH <= 0) return;
    int h = (int)(0.46f * (float)winH + 0.5f);
    int w = winW;
    if ((float)w > 4.0f * (float)h) w = (int)(4.0f * (float)h + 0.5f);
    l->w = w;
    l->h = h;
    l->x = (winW - w) / 2;
    l->y = winH - h;
}

int flatui_kb_inside(const FlatUiKbLayout* l, int x, int y) {
    return l->w > 0 && x >= l->x && y >= l->y && x < l->x + l->w && y < l->y + l->h;
}

int flatui_kb_key_at(const FlatUiKbLayout* l, int map, int x, int y) {
    if (!flatui_kb_inside(l, x, y)) return -1;
    float u = ((float)(x - l->x) + 0.5f) / (float)l->w, v = ((float)(y - l->y) + 0.5f) / (float)l->h;
    for (int i = 0; i < kbfKeyCountFor(map); i++) {
        float r[4];
        kbfKeyRectFor(map, i, r);
        if (r[2] <= r[0]) continue;
        if (u >= r[0] && u < r[2] && v >= r[1] && v < r[3]) return i;
    }
    return -1;
}

int flatui_kb_move(int map, int from, int dx, int dy) {
    if (from < 0 || from >= kbfKeyCountFor(map) || (!dx && !dy)) return from;
    float r[4];
    kbfKeyRectFor(map, from, r);
    // In key units of the panel's shape (a key is about as wide as tall), so "nearest" reads as it looks
    const float ax = (float)KB_TEX_W / (float)KB_TEX_H;
    float cx = (r[0] + r[2]) * 0.5f * ax, cy = (r[1] + r[3]) * 0.5f;
    int best = from;
    float bestD = 1e9f;
    for (int i = 0; i < kbfKeyCountFor(map); i++) {
        if (i == from) continue;
        float q[4];
        kbfKeyRectFor(map, i, q);
        if (q[2] <= q[0]) continue;
        float x = (q[0] + q[2]) * 0.5f * ax, y = (q[1] + q[3]) * 0.5f;
        float ex = x - cx, ey = y - cy;
        float along = dx ? ex * (float)dx : ey * (float)dy;  // how far that way
        float across = dx ? ey : ex;                         // and how far off the line
        // that way at all: past the edge of this key (a row below starts under this one's middle)
        if (along <= (dx ? (r[2] - r[0]) * ax * 0.25f : (r[3] - r[1]) * 0.25f)) continue;
        float d = along + 3.0f * (across < 0 ? -across : across);
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return best;
}

int flatui_kb_first(int map) {
    (void)map;
    int k = kbfFindVk(0x51);
    return k >= 0 ? k : 0;
}

int flatui_kb_is_hide(int key) {
    const KbfKey* k = kbfKey(key);
    return k && k->kind == KBF_LAYOUT;
}

// ---- the overlays' copies -----------------------------------------------------------------------------------------

int flatui_spans(const uint8_t* px, int w, int h, FlatUiSpan* out, int max) {
    int n = 0;
    if (!px || w <= 0 || h <= 0 || max <= 0) return 0;
    for (int y = 0; y < h; y++) {
        const uint8_t* row = px + (size_t)y * (size_t)w * 4;
        int first = -1, last = -1;
        for (int x = 0; x < w; x++)
            if (row[x * 4 + 3]) {
                first = x;
                break;
            }
        if (first < 0) continue;
        for (int x = w - 1; x >= first; x--)
            if (row[x * 4 + 3]) {
                last = x;
                break;
            }
        FlatUiSpan* p = n > 0 ? &out[n - 1] : NULL;
        if (p && p->y + p->h == y && p->x == first && p->w == last - first + 1) {
            p->h++;
            continue;
        }
        if (n == max) {
            // No room: the last rectangle grows to take this row too (its widest run)
            int x0 = p->x < first ? p->x : first, x1 = p->x + p->w - 1 > last ? p->x + p->w - 1 : last;
            p->x = x0;
            p->w = x1 - x0 + 1;
            p->h = y - p->y + 1;
            continue;
        }
        out[n].x = first;
        out[n].y = y;
        out[n].w = last - first + 1;
        out[n].h = 1;
        n++;
    }
    return n;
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

// ---- Native (lane flat-perf): the keyboard's dirty rectangles, the presenter's timings ----------------------------

int flatui_kb_key_rect(int map, int key, int w, int h, int pad, FlatUiRect* out) {
    memset(out, 0, sizeof(*out));
    if (key < 0 || key >= kbfKeyCountFor(map) || w <= 0 || h <= 0) return 0;
    float r[4];
    kbfKeyRectFor(map, key, r);
    if (r[2] <= r[0] || r[3] <= r[1]) return 0;
    int x0 = (int)floorf(r[0] * (float)w) - pad, y0 = (int)floorf(r[1] * (float)h) - pad;
    int x1 = (int)ceilf(r[2] * (float)w) + pad, y1 = (int)ceilf(r[3] * (float)h) + pad;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x1 <= x0 || y1 <= y0) return 0;
    out->x = x0;
    out->y = y0;
    out->w = x1 - x0;
    out->h = y1 - y0;
    return 1;
}

static int rectsMeet(FlatUiRect a, FlatUiRect b) {
    return a.x <= b.x + b.w && b.x <= a.x + a.w && a.y <= b.y + b.h && b.y <= a.y + a.h;
}

int flatui_rects_add(FlatUiRect* list, int n, int max, FlatUiRect r) {
    if (n < 0) return -1;
    if (r.w <= 0 || r.h <= 0) return n;
    // merged with every one it meets, again until none does
    for (int i = 0; i < n;) {
        if (!rectsMeet(list[i], r)) {
            i++;
            continue;
        }
        int x0 = list[i].x < r.x ? list[i].x : r.x, y0 = list[i].y < r.y ? list[i].y : r.y;
        int x1 = list[i].x + list[i].w > r.x + r.w ? list[i].x + list[i].w : r.x + r.w;
        int y1 = list[i].y + list[i].h > r.y + r.h ? list[i].y + list[i].h : r.y + r.h;
        r = (FlatUiRect){ x0, y0, x1 - x0, y1 - y0 };
        list[i] = list[--n];
        i = 0;
    }
    if (n >= max) return -1;
    list[n++] = r;
    return n;
}

void flatui_timing_add(FlatUiTiming* t, const double parts[FLATUI_T_PARTS], int64_t nowMs) {
    for (int i = 0; i < FLATUI_T_PARTS; i++) {
        t->sum[i] += parts[i];
        if (parts[i] > t->max[i]) t->max[i] = parts[i];
    }
    t->n++;
    if (parts[FLATUI_T_LOOP] > t->worstLoop) {
        t->worstLoop = parts[FLATUI_T_LOOP];
        memcpy(t->worstParts, parts, sizeof(t->worstParts));
        t->worstAtMs = nowMs;
    }
}

static const char* const T_NAMES[FLATUI_T_PARTS] = { "events", "refresh", "fence", "acquire", "video",
                                                      "overlays", "submit", "present", "turn" };

void flatui_timing_text(FlatUiTiming* t, char* out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    if (t->n == 0) return;
    size_t n = 0;
    for (int i = 0; i < FLATUI_T_PARTS && n < cap; i++) {
        int w = snprintf(out + n, cap - n, "%s%s %.2f/%.2f", i ? ", " : "", T_NAMES[i], t->sum[i] / t->n, t->max[i]);
        if (w < 0) break;
        n += (size_t)w;
    }
    if (n < cap) {
        int w = snprintf(out + n, cap - n, "; longest turn %.1f ms (", t->worstLoop);
        if (w > 0) n += (size_t)w;
        // its parts over 0.5 ms, the largest first
        int used[FLATUI_T_PARTS] = { 0 };
        int said = 0;
        for (int k = 0; k < FLATUI_T_LOOP && n < cap; k++) {
            int best = -1;
            for (int i = 0; i < FLATUI_T_LOOP; i++)
                if (!used[i] && (best < 0 || t->worstParts[i] > t->worstParts[best])) best = i;
            if (best < 0 || t->worstParts[best] < 0.5) break;
            used[best] = 1;
            w = snprintf(out + n, cap - n, "%s%s %.1f", said++ ? ", " : "", T_NAMES[best], t->worstParts[best]);
            if (w > 0) n += (size_t)w;
        }
        if (n < cap) {
            w = snprintf(out + n, cap - n, "%s)", said ? "" : "no part over 0.5 ms");
            if (w > 0) n += (size_t)w;
        }
    }
    if (n >= cap) out[cap - 1] = 0;
    memset(t, 0, sizeof(*t));
}
