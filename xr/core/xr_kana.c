// The Japanese layout's keys and composition. See xr_kana.h. GPLv3.
#include "xr_kana.h"

#include <stdio.h>
#include <string.h>

// ---- the sheets --------------------------------------------------------------------------------

#define VK(c) (KB_CODE_VK + (c))

// The ten columns of each sheet, a character a key; a space is no key
static const char* const GRID[KANA_SYMBOLS + 1][KANA_ROWS] = {
    { "わらやまはなたさかあ", "をり「みひにちしきい", "んるゆむふぬつすくう", "、れ」めへねてせけえ", "。ろよもほのとそこお" },
    { NULL },   // katakana: the same, shifted
    { "qwertyuiop", "asdfghjkl-", "zxcvbnm,./", "@#&*()_:;'", "!?\"+=%$~[]" },
    { "「」『』【】（）〈〉", "！？・…〜ー：；／￥", "＠＃＆＊＋－＝％→←", "○×△□☆★♪※々〒", "\\|{}<>^`↑↓" },
};

typedef struct { const char* label; int code; } FnKey;
static const FnKey FN[3][10] = {
    { {"F1",VK(0x70)},{"F2",VK(0x71)},{"F3",VK(0x72)},{"F4",VK(0x73)},{"F5",VK(0x74)},
      {"F6",VK(0x75)},{"F7",VK(0x76)},{"F8",VK(0x77)},{"F9",VK(0x78)},{"F10",VK(0x79)} },
    { {"Tab",9},{"F11",VK(0x7A)},{"F12",VK(0x7B)},{"Ins",VK(0x2D)},{"Del",VK(0x2E)},
      {"Home",VK(0x24)},{"End",VK(0x23)},{"PgUp",VK(0x21)},{"PgDn",VK(0x22)},{"@up",VK(0x26)} },
    { {"@ctrl",KB_CODE_CTRL},{"@win",KB_CODE_WIN},{"@alt",KB_CODE_ALT},{NULL,0},{NULL,0},
      {NULL,0},{NULL,0},{"@left",VK(0x25)},{"@down",VK(0x28)},{"@right",VK(0x27)} },
};

// The first column, the same on every sheet
static const FnKey SHEET_KEYS[KANA_ROWS] = {
    {"あ",KANA_CODE_HIRA},{"ア",KANA_CODE_KATA},{"ABC",KANA_CODE_LATIN},{"記号",KANA_CODE_SYMBOLS},{"Fn",KANA_CODE_FN}
};
static const FnKey MARK_KEYS[4] = {
    {"゛",KANA_CODE_DAKUTEN},{"゜",KANA_CODE_HANDAKUTEN},{"小",KANA_CODE_SMALL},{"ー",0x30FC}
};
static const FnKey RIGHT_KEYS[KANA_ROWS] = {
    {"Del",8},{"変換",KANA_CODE_CONVERT},{"@space",32},{"？",0xFF1F},{"@enter",13}
};

// ---- characters -----------------------------------------------------------------------------------

// The character at a byte of well formed UTF-8, and how many bytes it has
static int decode(const char* s, int* cp) {
    const unsigned char* c = (const unsigned char*)s;
    if (c[0] < 0x80) {
        *cp = c[0];
        return c[0] != 0;
    }
    if (c[0] < 0xE0 && c[1] != 0) {
        *cp = (c[0] & 0x1F) << 6 | (c[1] & 0x3F);
        return 2;
    }
    if (c[0] < 0xF0 && c[1] != 0 && c[2] != 0) {
        *cp = (c[0] & 0x0F) << 12 | (c[1] & 0x3F) << 6 | (c[2] & 0x3F);
        return 3;
    }
    if (c[1] != 0 && c[2] != 0 && c[3] != 0) {
        *cp = (c[0] & 0x07) << 18 | (c[1] & 0x3F) << 12 | (c[2] & 0x3F) << 6 | (c[3] & 0x3F);
        return 4;
    }
    *cp = 0;
    return 0;
}

static int encode(int cp, char out[3]) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    out[0] = (char)(0xE0 | cp >> 12);
    out[1] = (char)(0x80 | (cp >> 6 & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

int kanaIsHiragana(int cp) { return cp >= 0x3041 && cp <= 0x3096; }

int kanaKatakana(int cp) { return kanaIsHiragana(cp) ? cp + 0x60 : cp; }

// Both syllabaries have the small one just before its kana, and a voiced one just
// after its plain one; ha to ho come in threes
static int dakuten(int c) {
    if (c >= 0x304B && c <= 0x3062) {        // か to ぢ, in pairs
        return ((c - 0x304B) ^ 1) + 0x304B;
    }
    if (c >= 0x3064 && c <= 0x3069) {        // つ to ど
        return ((c - 0x3064) ^ 1) + 0x3064;
    }
    if (c >= 0x306F && c <= 0x307D) {        // は to ぽ
        int at = (c - 0x306F) % 3;
        return at == 1 ? c - 1 : c - at + 1;
    }
    return c == 0x3046 ? 0x3094 : c == 0x3094 ? 0x3046 : c;   // う ゔ
}

static int handakuten(int c) {
    if (c >= 0x306F && c <= 0x307D) {
        int at = (c - 0x306F) % 3;
        return at == 2 ? c - 2 : c - at + 2;
    }
    return c;
}

static int smaller(int c, int katakana) {
    if (c >= 0x3041 && c <= 0x304A) {        // ぁ to お
        return ((c - 0x3041) ^ 1) + 0x3041;
    }
    if (c >= 0x3083 && c <= 0x3088) {        // ゃ to よ
        return ((c - 0x3083) ^ 1) + 0x3083;
    }
    switch (c) {
        case 0x3064: case 0x3065: return 0x3063;             // つ and づ
        case 0x3063: return 0x3064;
        case 0x308F: return 0x308E;                          // わ
        case 0x308E: return 0x308F;
        case 0x304B: return katakana ? 0x3095 : c;           // ヵ and ヶ, which hiragana has no use for
        case 0x3095: return katakana ? 0x304B : c;
        case 0x3051: return katakana ? 0x3096 : c;
        case 0x3096: return katakana ? 0x3051 : c;
        default: return c;
    }
}

int kanaMarked(int cp, int mark) {
    int katakana = cp >= 0x30A1 && cp <= 0x30F6;
    int c = katakana ? cp - 0x60 : cp;
    if (!kanaIsHiragana(c)) {
        return cp;
    }
    c = mark == KANA_CODE_DAKUTEN ? dakuten(c) : mark == KANA_CODE_HANDAKUTEN ? handakuten(c)
      : mark == KANA_CODE_SMALL ? smaller(c, katakana) : c;
    return katakana ? c + 0x60 : c;
}

// ---- a conversion ------------------------------------------------------------------------------------

void kanaResultInit(KanaResult* r, int id) {
    r->id = id;
    r->segs = r->cands = r->used = 0;
}

void kanaResultSeg(KanaResult* r, int len) {
    if (r->segs < KANA_MAX) {
        r->seg[r->segs].len = len;
        r->seg[r->segs].first = r->cands;
        r->seg[r->segs].count = 0;
        r->segs++;
    }
}

int kanaResultAdd(KanaResult* r, const char* utf8) {
    int n = (int)strlen(utf8) + 1;
    int s = r->segs - 1;
    if (s < 0 || n < 2 || r->cands >= KANA_CANDS || r->used + n > KANA_POOL
            || r->seg[s].count >= KANA_CANDS_PER_SEG) {
        return 0;
    }
    for (int i = 0; i < r->seg[s].count; i++) {
        if (strcmp(kanaResultText(r, s, i), utf8) == 0) {
            return 0;
        }
    }
    memcpy(r->pool + r->used, utf8, (size_t)n);
    r->cand[r->cands++] = r->used;
    r->used += n;
    r->seg[s].count++;
    return 1;
}

const char* kanaResultText(const KanaResult* r, int seg, int cand) {
    if (seg < 0 || seg >= r->segs || cand < 0 || cand >= r->seg[seg].count) {
        return "";
    }
    return r->pool + r->cand[r->seg[seg].first + cand];
}

// ---- the composition -------------------------------------------------------------------------------------

void kanaReset(XrKana* k) {
    int can = k->canConvert, id = k->lastId, rev = k->rev;
    memset(k, 0, sizeof(*k));   // the text too
    k->canConvert = can;
    k->lastId = id;
    k->rev = rev + 1;
}

void kanaSetConvert(XrKana* k, int can) {
    if (k->canConvert != can) {
        k->canConvert = can;
        k->rev++;
    }
}

void kanaTook(XrKana* k) {
    memset(k->out, 0, sizeof(k->out));
    k->outLen = 0;
}

static void say(XrKana* k, const char* utf8, int n) {
    if (k->outLen + n < (int)sizeof(k->out)) {
        memcpy(k->out + k->outLen, utf8, (size_t)n);
        k->outLen += n;
        k->out[k->outLen] = '\0';
    }
}

static void commit(XrKana* k) {
    if (k->converted) {
        for (int s = 0; s < k->res.segs; s++) {
            const char* t = kanaResultText(&k->res, s, k->choice[s]);
            say(k, t, (int)strlen(t));
        }
    }
    else {
        for (int i = 0; i < k->len; i++) {
            char c[3];
            say(k, c, encode(k->cp[i], c));
        }
    }
    k->len = 0;
    k->converted = 0;
    k->asked = k->askNew = 0;
}

static void insert(XrKana* k, int cp) {
    if (k->converted) {
        commit(k);   // what follows a conversion begins the next one, as on any keyboard
    }
    k->asked = k->askNew = 0;
    if (k->len < KANA_MAX) {
        k->cp[k->len++] = cp;
    }
}

static void askFor(XrKana* k, int cuts) {
    KanaAsk* a = &k->ask;
    a->id = ++k->lastId;
    a->len = k->len;
    memcpy(a->cp, k->cp, sizeof(a->cp));
    a->cuts = cuts;
    k->asked = a->id;
    k->askNew = 1;
}

// How wide a text is, in key units: a CJK character is as wide as it is high
#define EM_UNITS 0.36f
static float textUnits(const char* s) {
    float w = 0.0f;
    int cp;
    for (int n; (n = decode(s, &cp)) > 0; s += n) {
        w += cp < 0x2000 || (cp >= 0xFF61 && cp <= 0xFF9F) ? 0.62f : 1.0f;
    }
    return w * EM_UNITS;
}

#define CAND_ROOM 11.7f
static float candUnits(const XrKana* k, int cand) {
    float w = textUnits(kanaResultText(&k->res, k->seg, cand)) + 0.5f;
    return w < 1.1f ? 1.1f : w > CAND_ROOM ? CAND_ROOM : w;
}

// How many candidates fit from this one on
static int pageCount(const XrKana* k, int from) {
    int n = 0;
    float x = 0.0f;
    while (n < KANA_CAND_KEYS && from + n < k->res.seg[k->seg].count) {
        x += candUnits(k, from + n);
        if (n > 0 && x > CAND_ROOM + 0.001f) {
            break;
        }
        n++;
    }
    return n;
}

// The page that has a candidate on it, counted from the first one
static int pageOf(const XrKana* k, int cand) {
    int from = 0;
    for (int n; (n = pageCount(k, from)) > 0 && from + n <= cand; from += n) {
    }
    return from;
}

static void choose(XrKana* k, int cand) {
    int count = k->res.seg[k->seg].count;
    if (count > 0) {
        k->choice[k->seg] = (cand % count + count) % count;
        k->page = pageOf(k, k->choice[k->seg]);
    }
}

static void toSegment(XrKana* k, int seg) {
    if (seg >= 0 && seg < k->res.segs) {
        k->seg = seg;
        k->page = pageOf(k, k->choice[seg]);
    }
}

static void resize(XrKana* k, int by) {
    int next = k->seg + 1 < k->res.segs ? k->res.seg[k->seg + 1].len : 0;
    int len = k->res.seg[k->seg].len + by;
    if (k->asked != 0 || len < 1 || (by > 0 && next == 0)) {
        return;
    }
    for (int s = 0; s <= k->seg; s++) {
        k->ask.cut[s] = s == k->seg ? len : k->res.seg[s].len;
    }
    askFor(k, k->seg + 1);
}

// The first of a new segment: the library's, but a segment with no hiragana in it
// was typed as it was meant (Anthy puts ? before ？, and 』 before 」)
static int firstChoice(const XrKana* k, const KanaResult* r, int seg, int at) {
    char typed[3 * KANA_MAX + 1];
    int n = 0;
    for (int i = at; i < at + r->seg[seg].len; i++) {
        if (kanaIsHiragana(k->cp[i])) {
            return 0;
        }
        n += encode(k->cp[i], typed + n);
    }
    typed[n] = '\0';
    for (int c = 0; c < r->seg[seg].count; c++) {
        if (strcmp(kanaResultText(r, seg, c), typed) == 0) {
            return c;
        }
    }
    return 0;
}

int kanaAnswer(XrKana* k, const KanaResult* r) {
    if (r->id != k->asked || k->asked == 0) {
        return 0;
    }
    k->asked = 0;
    int sum = 0;
    for (int s = 0; s < r->segs; s++) {
        sum += r->seg[s].count > 0 ? r->seg[s].len : KANA_MAX + 1;
    }
    if (r->segs == 0 || sum != k->len) {
        return 1;   // nothing came of it: it stays as it was
    }
    int kept[KANA_MAX];
    int keep = k->converted ? k->ask.cuts - 1 : 0;   // the segments before a resized one keep their choice
    for (int s = 0, at = 0; s < r->segs; at += r->seg[s++].len) {
        kept[s] = firstChoice(k, r, s, at);
        for (int c = 0; s < keep && c < r->seg[s].count; c++) {
            if (strcmp(kanaResultText(r, s, c), kanaResultText(&k->res, s, k->choice[s])) == 0) {
                kept[s] = c;
            }
        }
    }
    int seg = k->converted && k->seg < r->segs ? k->seg : 0;
    k->res = *r;
    memcpy(k->choice, kept, sizeof(kept[0]) * (size_t)r->segs);
    k->converted = 1;
    toSegment(k, seg);
    k->rev++;
    return 1;
}

// Backspace and Esc on a conversion bring the kana back
static void unconvert(XrKana* k) {
    k->converted = 0;
    k->asked = k->askNew = 0;
}

static int press(XrKana* k, int code, int mods) {
    int typed = code >= 32 && code < KB_CODE_VK;
    // Ctrl and S is the PC's, whatever is composed
    if (mods != 0 && (code >= KB_CODE_VK || (code > 0 && code < 0x80))) {
        return KANA_PASS;
    }
    switch (code) {
        case KANA_CODE_HIRA: k->sheet = KANA_HIRA; return KANA_TOOK;
        case KANA_CODE_KATA: k->sheet = KANA_KATA; return KANA_TOOK;
        case KANA_CODE_LATIN: k->sheet = KANA_LATIN; k->caps = 0; return KANA_TOOK;
        case KANA_CODE_SYMBOLS: k->sheet = KANA_SYMBOLS; return KANA_TOOK;
        case KANA_CODE_FN: k->sheet = KANA_FN; return KANA_TOOK;
        case KANA_CODE_SHIFT: k->caps = (k->caps + 1) % 3; return KANA_TOOK;
        case KANA_CODE_DAKUTEN: case KANA_CODE_HANDAKUTEN: case KANA_CODE_SMALL:
            if (k->len > 0 && !k->converted) {
                k->cp[k->len - 1] = kanaMarked(k->cp[k->len - 1], code);
                k->asked = k->askNew = 0;
            }
            return KANA_TOOK;
        case KANA_CODE_CONVERT:
            if (k->converted) {
                choose(k, k->choice[k->seg] + 1);
            }
            else if (k->canConvert && k->len > 0 && k->asked == 0) {
                askFor(k, 0);
            }
            return KANA_TOOK;
        case KANA_CODE_SHORTER: case KANA_CODE_LONGER:
            if (k->converted) {
                resize(k, code == KANA_CODE_LONGER ? 1 : -1);
            }
            return KANA_TOOK;
        case KANA_CODE_BACK:
            if (k->converted && k->page > 0) {
                k->page = pageOf(k, k->page - 1);
            }
            return KANA_TOOK;
        case KANA_CODE_ON:
            if (k->converted && k->page + pageCount(k, k->page) < k->res.seg[k->seg].count) {
                k->page += pageCount(k, k->page);
            }
            return KANA_TOOK;
        default: break;
    }
    if (code <= KANA_CODE_CAND && code > KANA_CODE_CAND - KANA_CAND_KEYS) {
        int cand = k->page + KANA_CODE_CAND - code;
        if (k->converted && cand < k->res.seg[k->seg].count) {
            choose(k, cand);
            toSegment(k, k->seg + 1);
        }
        return KANA_TOOK;
    }
    if (code <= KANA_CODE_SEG && code > KANA_CODE_SEG - KANA_SEG_KEYS) {
        KanaView v;
        kanaView(k, &v);
        if (KANA_CODE_SEG - code < v.segs) {
            toSegment(k, v.segFirst + KANA_CODE_SEG - code);
        }
        return KANA_TOOK;
    }
    if (typed && code != 32) {
        insert(k, code);
        if (k->caps == 1 && code >= 'A' && code <= 'Z') {
            k->caps = 0;
        }
        return KANA_TOOK;
    }
    if (k->len == 0) {
        return KANA_PASS;
    }
    switch (code) {
        case 13:
            commit(k);
            return KANA_TOOK;
        case 32:
            if (k->converted) {
                commit(k);
                say(k, " ", 1);
            }
            else {
                insert(k, 32);
            }
            return KANA_TOOK;
        case 8:
            if (k->converted) {
                unconvert(k);
            }
            else {
                k->len--;
                k->asked = k->askNew = 0;
            }
            return KANA_TOOK;
        case VK(0x1B):
            if (k->converted) {
                unconvert(k);
            }
            else {
                k->len = 0;
                k->asked = k->askNew = 0;
            }
            return KANA_TOOK;
        case VK(0x25): case VK(0x27):   // the arrows are the composition's while there is one
            if (k->converted) {
                toSegment(k, k->seg + (code == VK(0x27) ? 1 : -1));
            }
            return KANA_TOOK;
        case VK(0x26): case VK(0x28):
            if (k->converted) {
                choose(k, k->choice[k->seg] + (code == VK(0x28) ? 1 : -1));
            }
            return KANA_TOOK;
        default:
            return KANA_PASS;
    }
}

int kanaPress(XrKana* k, int code, int mods) {
    int took = press(k, code, mods);
    k->rev += took == KANA_TOOK;
    return took;
}

// ---- what is shown -------------------------------------------------------------------------------------------

// The panel in key units: two rows for the line and the candidates, then the grid
#define UNITS_W 13.7f
#define UNITS_H 7.0f
#define PAD_U 0.012f
#define PAD_V 0.030f
#define GAP_U 0.004f
#define GAP_V 0.012f
#define LINE_W 9.2f
#define GRID_X 2.2f   // where the ten columns start

static void rectOf(float x, float y, float w, float h, float r[4]) {
    float uw = (1.0f - 2.0f * PAD_U) / UNITS_W;
    float uh = (1.0f - 2.0f * PAD_V) / UNITS_H;
    r[0] = PAD_U + x * uw + GAP_U * 0.5f;
    r[1] = kbMainV(PAD_V + y * uh + GAP_V * 0.5f);
    r[2] = PAD_U + (x + w) * uw - GAP_U * 0.5f;
    r[3] = kbMainV(PAD_V + (y + h) * uh - GAP_V * 0.5f);
}

void kanaLineRect(float r[4]) { rectOf(0.0f, 0.0f, LINE_W, 1.0f, r); }

void kanaChipRect(float r[4]) { rectOf(LINE_W + 3.0f, 0.0f, 1.5f, 1.0f, r); }

// Whole characters, with a mark where some are left out
static void copyLabel(char out[KANA_LABEL], const char* s) {
    int n = 0, cp;
    for (int c; (c = decode(s + n, &cp)) > 0 && n + c < KANA_LABEL - 4; n += c) {
    }
    snprintf(out, KANA_LABEL, "%.*s%s", n, s, s[n] != '\0' ? "…" : "");
}

static float segUnits(const XrKana* k, int seg) {
    float w = textUnits(kanaResultText(&k->res, seg, k->choice[seg])) + 0.3f;
    return w > LINE_W ? LINE_W : w;
}

// How many segments fit on the line from this one on
static int lineCount(const XrKana* k, int from) {
    int n = 0;
    float x = 0.0f;
    while (n < KANA_SEG_KEYS && from + n < k->res.segs) {
        x += segUnits(k, from + n);
        if (n > 0 && x > LINE_W + 0.001f) {
            break;
        }
        n++;
    }
    return n;
}

void kanaView(const XrKana* k, KanaView* v) {
    memset(v, 0, sizeof(*v));
    v->on = 1;
    v->sheet = k->sheet;
    v->caps = k->caps;
    v->canConvert = k->canConvert;
    v->composing = k->len > 0;
    v->converted = k->converted;
    if (!k->converted) {
        int from = k->len, n = 0;
        float w = 0.9f;   // the mark for what is cut, and the caret
        while (from > 0) {
            w += k->cp[from - 1] < 0x2000 ? 0.62f * EM_UNITS : EM_UNITS;
            if (w > LINE_W) {
                break;
            }
            from--;
        }
        if (from > 0) {
            n = snprintf(v->text, sizeof(v->text), "…");
        }
        for (int i = from; i < k->len; i++) {
            n += encode(k->cp[i], v->text + n);
        }
        v->text[n] = '\0';
        return;
    }
    while (v->segFirst + lineCount(k, v->segFirst) <= k->seg) {
        v->segFirst++;
    }
    v->segs = lineCount(k, v->segFirst);
    v->segOn = k->seg - v->segFirst;
    v->moreBefore = v->segFirst > 0;
    v->moreAfter = v->segFirst + v->segs < k->res.segs;
    float x = 0.0f;
    for (int i = 0; i < v->segs; i++) {
        int s = v->segFirst + i;
        v->seg[i][0] = x;
        x += segUnits(k, s);
        v->seg[i][1] = x;
        copyLabel(v->segText[i], kanaResultText(&k->res, s, k->choice[s]));
    }
    v->cands = pageCount(k, k->page);
    v->candOn = k->choice[k->seg] - k->page;
    v->back = k->page > 0;
    v->more = k->page + v->cands < k->res.seg[k->seg].count;
    x = 1.0f;
    for (int i = 0; i < v->cands; i++) {
        v->cand[i][0] = x;
        x += candUnits(k, k->page + i);
        v->cand[i][1] = x;
        copyLabel(v->candText[i], kanaResultText(&k->res, k->seg, k->page + i));
    }
}

// A character as a label, good until this thread's next one
static const char* charLabel(int cp) {
    static _Thread_local char out[4];
    out[encode(cp, out)] = '\0';
    return out;
}

static int gridChar(const KanaView* v, int row, int col) {
    if (v->sheet > KANA_SYMBOLS) {
        return 0;
    }
    const char* s = GRID[v->sheet == KANA_KATA ? KANA_HIRA : v->sheet][row];
    int cp = 0;
    for (int i = 0; i <= col; i++) {
        s += decode(s, &cp);
    }
    if (v->sheet == KANA_KATA) {
        return kanaKatakana(cp);
    }
    return v->sheet == KANA_LATIN && v->caps && cp >= 'a' && cp <= 'z' ? cp - 32 : cp;
}

static FnKey gridKey(const KanaView* v, int row, int col) {
    static const FnKey none = { NULL, 0 };
    static const FnKey hide = { "@hide", KB_CODE_HIDE }, shift = { "@shift", KANA_CODE_SHIFT };
    if (col == 0) {
        return SHEET_KEYS[row];
    }
    if (col == KANA_COLS - 1) {
        return row == 1 && !v->canConvert ? none : RIGHT_KEYS[row];
    }
    if (col == 1) {
        if (row == KANA_ROWS - 1) {
            return hide;
        }
        return v->sheet <= KANA_KATA ? MARK_KEYS[row] : v->sheet == KANA_LATIN && row == 0 ? shift : none;
    }
    if (v->sheet == KANA_FN) {
        return row < 3 ? FN[row][col - 2] : none;
    }
    int cp = gridChar(v, row, col - 2);
    FnKey k = { charLabel(cp), cp };
    return k;
}

int kanaKeyCode(const KanaView* v, int key) {
    if (key < 0 || key >= KANA_KEYS) {
        return 0;
    }
    if (key < KANA_GRID_KEYS) {
        return gridKey(v, key / KANA_COLS, key % KANA_COLS).code;
    }
    if (key >= KANA_KEY_MEDIA) {
        return kbMediaCode(key - KANA_KEY_MEDIA);
    }
    if (key >= KANA_KEY_SEG) {
        return key - KANA_KEY_SEG < v->segs ? KANA_CODE_SEG - (key - KANA_KEY_SEG) : 0;
    }
    if (key >= KANA_KEY_CAND) {
        int i = key - KANA_KEY_CAND;
        if (!v->converted) {
            return v->sheet == KANA_FN ? 0 : '0' + (i + 1) % 10;
        }
        return i < v->cands ? KANA_CODE_CAND - i : 0;
    }
    switch (key) {
        case KANA_KEY_SHORTER: return v->converted ? KANA_CODE_SHORTER : 0;
        case KANA_KEY_LONGER: return v->converted ? KANA_CODE_LONGER : 0;
        case KANA_KEY_BACK: return v->back ? KANA_CODE_BACK : 0;
        case KANA_KEY_ON: return v->more ? KANA_CODE_ON : 0;
        default: return VK(0x1B);
    }
}

void kanaKeyRect(const KanaView* v, int key, float r[4]) {
    r[0] = r[1] = r[2] = r[3] = 0.0f;
    if (key < 0 || key >= KANA_KEYS) {
        return;
    }
    if (key < KANA_GRID_KEYS) {
        int col = key % KANA_COLS;
        float x = col == 0 ? 0.0f : 0.2f + (float)col;
        rectOf(x, 2.0f + (float)(key / KANA_COLS), col == 0 ? 1.2f : col == KANA_COLS - 1 ? 1.5f : 1.0f, 1.0f, r);
        return;
    }
    if (key >= KANA_KEY_MEDIA) {
        kbMediaRect(key - KANA_KEY_MEDIA, r);
        return;
    }
    if (key >= KANA_KEY_SEG) {
        const float* s = v->seg[key - KANA_KEY_SEG];
        if (key - KANA_KEY_SEG < v->segs) {
            rectOf(s[0], 0.0f, s[1] - s[0], 1.0f, r);
        }
        return;
    }
    if (key >= KANA_KEY_CAND) {
        int i = key - KANA_KEY_CAND;
        if (!v->converted) {
            rectOf(GRID_X + (float)i, 1.0f, 1.0f, 1.0f, r);
        }
        else if (i < v->cands) {
            rectOf(v->cand[i][0], 1.0f, v->cand[i][1] - v->cand[i][0], 1.0f, r);
        }
        return;
    }
    switch (key) {
        case KANA_KEY_BACK: rectOf(0.0f, 1.0f, 1.0f, 1.0f, r); break;
        case KANA_KEY_ON: rectOf(UNITS_W - 1.0f, 1.0f, 1.0f, 1.0f, r); break;
        default: rectOf(LINE_W + (float)(key - KANA_KEY_SHORTER), 0.0f, 1.0f, 1.0f, r); break;
    }
}

const char* kanaKeyLabel(const KanaView* v, int key) {
    if (kanaKeyCode(v, key) == 0) {
        return NULL;
    }
    if (key < KANA_GRID_KEYS) {
        return gridKey(v, key / KANA_COLS, key % KANA_COLS).label;
    }
    if (key >= KANA_KEY_MEDIA) {
        static const char* const MEDIA[KB_MEDIA_KEYS] = { "@prev", "@play", "@next", "@mute", "@voldown", "@volup" };
        return MEDIA[key - KANA_KEY_MEDIA];
    }
    if (key >= KANA_KEY_SEG) {
        return v->segText[key - KANA_KEY_SEG];
    }
    if (key >= KANA_KEY_CAND) {
        return v->converted ? v->candText[key - KANA_KEY_CAND] : charLabel(kanaKeyCode(v, key));
    }
    switch (key) {
        case KANA_KEY_SHORTER: return "短";
        case KANA_KEY_LONGER: return "長";
        case KANA_KEY_BACK: return "@left";
        case KANA_KEY_ON: return "@right";
        default: return "Esc";
    }
}

static int japaneseFont;

void kanaSetFont(int has) { japaneseFont = has != 0; }

int kanaFont(void) { return japaneseFont; }
