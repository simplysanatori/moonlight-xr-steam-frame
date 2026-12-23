// Moonlight XR Native, tests/keyboard: the Japanese layout (xr_kana.h) by itself: its
// keys, the marks, and the composition with conversions made up here. GPLv3.
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "panels.h"
#include "xr_kana.h"

#define ESC (KB_CODE_VK + 0x1B)

static XrKana k;

static void type(const char* utf8) {
    const char* end = utf8 + strlen(utf8);
    uint32_t cp;
    while (utf8 < end) {
        utf8 += ui_utf8_decode(utf8, end, &cp);
        CHECK(kanaPress(&k, (int)cp, 0) == KANA_TOOK);
    }
}

static const char* shown(void) {
    static char out[512];
    KanaView v;
    kanaView(&k, &v);
    if (!v.converted) {
        snprintf(out, sizeof(out), "%s", v.text);
        return out;
    }
    out[0] = '\0';
    for (int i = 0; i < v.segs; i++) {
        strcat(out, i == v.segOn ? "[" : "");
        strcat(out, v.segText[i]);
        strcat(out, i == v.segOn ? "]" : "|");
    }
    return out;
}

static int said(const char* want) {
    int same = strcmp(k.out, want) == 0;
    if (!same) fprintf(stderr, "said \"%s\", not \"%s\"\n", k.out, want);
    kanaTook(&k);
    return same;
}

static int shows(const char* want) {
    int same = strcmp(shown(), want) == 0;
    if (!same) fprintf(stderr, "shows \"%s\", not \"%s\"\n", shown(), want);
    return same;
}

// An answer from "3:今日は,京は 2:いい,良い": the length of each segment and its candidates
static int answer(const char* spec) {
    static KanaResult r;
    char text[1024];
    snprintf(text, sizeof(text), "%s", spec);
    kanaResultInit(&r, k.asked);
    char* at = NULL;
    for (char* seg = strtok_r(text, " ", &at); seg != NULL; seg = strtok_r(NULL, " ", &at)) {
        char* in = NULL;
        kanaResultSeg(&r, atoi(seg));
        for (char* c = strtok_r(strchr(seg, ':') + 1, ",", &in); c != NULL; c = strtok_r(NULL, ",", &in)) {
            CHECK(kanaResultAdd(&r, c));
        }
    }
    return kanaAnswer(&k, &r);
}

static void begin(void) {
    kanaReset(&k);
    kanaSetConvert(&k, 1);
}

static void marks(void) {
    static const struct { const char *from, *to; int mark; } M[] = {
        { "かきくけこさしすせそたちつてとはひふへほう", "がぎぐげござじずぜぞだぢづでどばびぶべぼゔ", KANA_CODE_DAKUTEN },
        { "はひふへほばびぶべぼ", "ぱぴぷぺぽぱぴぷぺぽ", KANA_CODE_HANDAKUTEN },
        { "ぱぴぷぺぽ", "ばびぶべぼ", KANA_CODE_DAKUTEN },
        { "あいうえおやゆよつわ", "ぁぃぅぇぉゃゅょっゎ", KANA_CODE_SMALL },
        { "カハウワ", "ガバヴヷ", 0 },   // ワ has no key for its mark: below
        { "アツカケ", "ァッヵヶ", KANA_CODE_SMALL },
        { "ハ", "パ", KANA_CODE_HANDAKUTEN },
    };
    for (size_t i = 0; i < sizeof(M) / sizeof(M[0]); i++) {
        const char *f = M[i].from, *t = M[i].to;
        uint32_t a, b;
        while (M[i].mark != 0 && *f) {
            f += ui_utf8_decode(f, f + strlen(f), &a);
            t += ui_utf8_decode(t, t + strlen(t), &b);
            CHECK(kanaMarked((int)a, M[i].mark) == (int)b);
            if (i != 1 && i != 2) CHECK(kanaMarked((int)b, M[i].mark) == (int)a);   // and off again
        }
    }
    // One that takes none stays: ん, the long vowel mark, a letter, hiragana ka made small
    CHECK(kanaMarked(0x3093, KANA_CODE_DAKUTEN) == 0x3093 && kanaMarked(0x30FC, KANA_CODE_SMALL) == 0x30FC
          && kanaMarked('a', KANA_CODE_DAKUTEN) == 'a' && kanaMarked(0x304B, KANA_CODE_SMALL) == 0x304B
          && kanaMarked(0x30EF, KANA_CODE_DAKUTEN) == 0x30EF);
}

static int onSheet(int sheet, int caps, int code) {
    KanaView v;
    memset(&v, 0, sizeof(v));
    v.sheet = sheet;
    v.caps = caps;
    v.canConvert = 1;
    int n = 0;
    for (int i = 0; i < KANA_KEYS; i++) n += kanaKeyCode(&v, i) == code;
    return n;
}

// No key lies over another one, nor off the panel, and what is drawn is what is there
static void geometry(const char* when) {
    static uint8_t px[KB_TEX_W * KB_TEX_H * 4];
    Settings st;
    settings_defaults(&st);
    UiView view;
    ui_view_init(&view, &st);
    kanaView(&k, &view.kana);
    view.kb_chip = 1;
    UiCanvas cv;
    UiHits hits;
    ui_cv_init(&cv, px, KB_TEX_W, KB_TEX_H);
    ui_cv_clear(&cv);
    ui_hits_clear(&hits);
    ui_draw_panel(UI_PANEL_KEYBOARD, &cv, &view, &hits);
    int keys = 0;
    float r[KANA_KEYS + 1][4];
    int live[KANA_KEYS + 1];
    for (int i = 0; i <= KANA_KEYS; i++) {
        live[i] = i == KANA_KEYS || kanaKeyCode(&view.kana, i) != 0;
        if (i == KANA_KEYS) kanaChipRect(r[i]);
        else kanaKeyRect(&view.kana, i, r[i]);
        if (!live[i]) continue;
        keys++;
        CHECK(r[i][0] > 0.0f && r[i][1] > 0.0f && r[i][2] < 1.0f && r[i][3] < 1.0f);
        CHECK((r[i][2] - r[i][0]) * KB_TEX_W > 40.0f && (r[i][3] - r[i][1]) * KB_TEX_H > 40.0f);
        int hi = ui_hits_at(&hits, (r[i][0] + r[i][2]) * 0.5f, (r[i][1] + r[i][3]) * 0.5f);
        CHECK(hi >= 0 && (i == KANA_KEYS ? hits.hit[hi].kind == UI_HIT_BUTTON
                                         : hits.hit[hi].a == i && hits.hit[hi].b == kanaKeyCode(&view.kana, i)));
        for (int j = 0; j < i; j++) {
            int over = live[j] && r[i][0] < r[j][2] && r[j][0] < r[i][2] && r[i][1] < r[j][3] && r[j][1] < r[i][3];
            CHECK(!over);
            if (over) fprintf(stderr, "%s: key %d over key %d\n", when, i, j);
        }
    }
    CHECK(hits.count == keys);
}

static void sheets(void) {
    // Every kana of both syllabaries is a key, or a key and a mark, on its sheet
    static const int MARK[4] = { 0, KANA_CODE_DAKUTEN, KANA_CODE_HANDAKUTEN, KANA_CODE_SMALL };
    for (int c = 0x3041; c <= 0x3093; c++) {
        if (c == 0x3090 || c == 0x3091) continue;   // ゐ and ゑ
        for (int kata = 0; kata < 2; kata++) {
            int found = 0;
            for (int from = 0x3041; from <= 0x3093; from++) {
                int at = kata ? kanaKatakana(from) : from;
                for (int m = 0; m < 4 && onSheet(kata, 0, at); m++) {
                    found |= (m == 0 ? at : kanaMarked(at, MARK[m])) == (kata ? kanaKatakana(c) : c);
                }
            }
            CHECK(found);
            if (!found) fprintf(stderr, "U+%04X is not on sheet %d\n", c, kata);
        }
    }
    static const int BOTH[] = { 0x30FC, 0x3001, 0x3002, 0x300C, 0x300D, 0xFF1F, 8, 13, 32, ESC, KB_CODE_HIDE, '0', '9' };
    for (size_t i = 0; i < sizeof(BOTH) / sizeof(BOTH[0]); i++) CHECK(onSheet(KANA_HIRA, 0, BOTH[i]) == 1 && onSheet(KANA_KATA, 0, BOTH[i]) == 1);
    // All of ASCII, over the Latin and the symbols sheets
    for (int c = '!'; c < 127; c++) {
        int n = onSheet(KANA_LATIN, 0, c) + onSheet(KANA_LATIN, 1, c) + onSheet(KANA_SYMBOLS, 0, c);
        CHECK(n >= 1);
        if (n < 1) fprintf(stderr, "no key for %c\n", c);
    }
    CHECK(onSheet(KANA_FN, 0, KB_CODE_VK + 0x7B) == 1 && onSheet(KANA_FN, 0, 9) == 1 && onSheet(KANA_FN, 0, KB_CODE_CTRL) == 1);
    begin();
    for (int s = 0; s < KANA_SHEETS; s++) {
        kanaPress(&k, KANA_CODE_HIRA - s, 0);
        CHECK(k.sheet == s);
        geometry("a sheet");
    }
}

static void typing(void) {
    begin();
    // Nothing composed: what is not text is the PC's
    CHECK(kanaPress(&k, 8, 0) == KANA_PASS && kanaPress(&k, 13, 0) == KANA_PASS && kanaPress(&k, 32, 0) == KANA_PASS
          && kanaPress(&k, ESC, 0) == KANA_PASS && kanaPress(&k, KB_CODE_VK + 0x25, 0) == KANA_PASS && kanaPress(&k, 9, 0) == KANA_PASS
          && kanaPress(&k, KB_CODE_HIDE, 0) == KANA_PASS);
    int rev = k.rev;
    kanaPress(&k, 8, 0);
    CHECK(k.rev == rev);   // and nothing is drawn again for it
    // Kana, a mark and the Latin letters, digits and katakana in one text
    type("Steamてき3カナ");
    CHECK(shows("Steamてき3カナ") && k.outLen == 0);
    kanaPress(&k, KANA_CODE_DAKUTEN, 0);   // ナ takes none
    kanaPress(&k, 8, 0);
    kanaPress(&k, KANA_CODE_DAKUTEN, 0);
    CHECK(shows("Steamてき3ガ"));
    // A chord is the PC's, and leaves it alone
    CHECK(kanaPress(&k, 'c', KB_MOD_CTRL) == KANA_PASS && kanaPress(&k, ESC, KB_MOD_ALT) == KANA_PASS);
    // Its arrows go nowhere, other keys through
    CHECK(kanaPress(&k, KB_CODE_VK + 0x25, 0) == KANA_TOOK && kanaPress(&k, KB_CODE_VK + 0x70, 0) == KANA_PASS);
    CHECK(shows("Steamてき3ガ") && k.outLen == 0);
    kanaPress(&k, 32, 0);
    kanaPress(&k, 13, 0);
    CHECK(said("Steamてき3ガ ") && k.len == 0 && shows(""));
    type("あい");
    kanaPress(&k, ESC, 0);
    CHECK(k.len == 0 && k.outLen == 0);
    // It is full, and the end of it shows
    for (int i = 0; i < KANA_MAX + 5; i++) type("あ");
    CHECK(k.len == KANA_MAX && strncmp(shown(), "…", 3) == 0);
    geometry("full");
    kanaReset(&k);
    CHECK(k.len == 0 && k.cp[0] == 0 && k.sheet == KANA_HIRA && k.canConvert);
    // Shift: a letter, then locked, then off
    kanaPress(&k, KANA_CODE_LATIN, 0);
    kanaPress(&k, KANA_CODE_SHIFT, 0);
    type("A");
    CHECK(k.caps == 0);
    kanaPress(&k, KANA_CODE_SHIFT, 0);
    kanaPress(&k, KANA_CODE_SHIFT, 0);
    type("B");
    CHECK(k.caps == 2);
    kanaPress(&k, KANA_CODE_SHIFT, 0);
    CHECK(k.caps == 0);
}

static void converting(void) {
    begin();
    CHECK(kanaPress(&k, KANA_CODE_CONVERT, 0) == KANA_TOOK && !k.askNew);   // nothing to convert
    type("きょうはいいてんき");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    CHECK(k.askNew && k.ask.len == 9 && k.ask.cuts == 0 && k.ask.cp[0] == 0x304D && shows("きょうはいいてんき"));
    CHECK(answer("4:今日は,京は,きょうは 2:いい,良い 3:天気,転機,電気"));
    CHECK(shows("[今日は]いい|天気|"));
    geometry("converted");
    // Convert again is the next candidate, round to the first
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    CHECK(shows("[京は]いい|天気|"));
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    CHECK(shows("[今日は]いい|天気|"));
    // A segment picked, then a candidate, which goes on to the next one
    kanaPress(&k, KANA_CODE_SEG - 1, 0);
    CHECK(shows("今日は|[いい]天気|"));
    kanaPress(&k, KANA_CODE_CAND - 1, 0);
    CHECK(shows("今日は|良い|[天気]"));
    kanaPress(&k, KANA_CODE_CAND - 2, 0);
    CHECK(shows("今日は|良い|[電気]"));
    CHECK(kanaPress(&k, KANA_CODE_CAND - 7, 0) == KANA_TOOK && shows("今日は|良い|[電気]"));   // none there
    kanaPress(&k, KB_CODE_VK + 0x25, 0);
    kanaPress(&k, KB_CODE_VK + 0x26, 0);
    CHECK(shows("今日は|[いい]電気|"));
    // Longer: the ones before it keep what was picked, the ones after are new
    kanaPress(&k, KANA_CODE_SEG - 0, 0);
    kanaPress(&k, KANA_CODE_CAND - 1, 0);
    kanaPress(&k, KANA_CODE_LONGER, 0);
    CHECK(k.askNew && k.ask.cuts == 2 && k.ask.cut[0] == 4 && k.ask.cut[1] == 3 && shows("京は|[いい]電気|"));
    CHECK(answer("4:今日は,京は 3:いいて,良いて 2:ん気,んき"));
    CHECK(shows("京は|[いいて]ん気|"));
    kanaPress(&k, KANA_CODE_SEG - 2, 0);
    k.askNew = 0;
    kanaPress(&k, KANA_CODE_LONGER, 0);
    CHECK(!k.askNew);   // the last one has nothing to take
    CHECK(k.outLen == 0);
    // Backspace brings the kana back, and Esc as well
    kanaPress(&k, 8, 0);
    CHECK(shows("きょうはいいてんき"));
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    CHECK(answer("4:今日は,京は 5:いい天気,良い天気"));
    kanaPress(&k, ESC, 0);
    CHECK(shows("きょうはいいてんき"));
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    answer("4:今日は,京は 5:いい天気,良い天気");
    kanaPress(&k, 13, 0);
    CHECK(said("今日はいい天気") && k.len == 0);
    // Typing on commits it and begins anew; a space goes along with it
    type("かんじ");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    answer("3:漢字,感じ");
    type("を");
    CHECK(said("漢字") && shows("を"));
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    answer("1:を,ヲ");
    kanaPress(&k, 32, 0);
    CHECK(said("を ") && k.len == 0);
}

static void answersThatDoNotFit(void) {
    begin();
    type("かんじ");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    int late = k.asked;
    type("を");   // typed on before it came
    static KanaResult r;
    kanaResultInit(&r, late);
    kanaResultSeg(&r, 3);
    kanaResultAdd(&r, "漢字");
    CHECK(!kanaAnswer(&k, &r) && shows("かんじを"));
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    CHECK(!kanaAnswer(&k, &r));
    CHECK(answer("3:漢字") && shows("かんじを"));      // not all of it
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    CHECK(k.askNew && answer("") && shows("かんじを"));  // it could not
    // Dropped while one is on its way: what comes back is nobody's
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    r.id = k.asked;
    kanaReset(&k);
    CHECK(!kanaAnswer(&k, &r) && k.len == 0 && k.outLen == 0);
    // Without the library Convert is no key, and does nothing
    kanaSetConvert(&k, 0);
    CHECK(kanaPress(&k, KANA_CODE_CONVERT, 0) == KANA_TOOK && !k.askNew);
    KanaView v;
    kanaView(&k, &v);
    for (int i = 0; i < KANA_KEYS; i++) CHECK(kanaKeyCode(&v, i) != KANA_CODE_CONVERT);
    // What has no hiragana in it was typed as meant
    begin();
    type("ほ？」");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    answer("1:歩,ほ 1:?,？ 1:』,」");
    CHECK(shows("[歩]？|」|"));
}

static void pages(void) {
    begin();
    type("こう");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    static KanaResult r;
    char c[64];
    kanaResultInit(&r, k.asked);
    kanaResultSeg(&r, 2);
    for (int i = 0; i < 40; i++) {
        snprintf(c, sizeof(c), "%s%d", i % 7 == 3 ? "とても長い候補の言葉" : "候", i);
        CHECK(kanaResultAdd(&r, c) == (i < KANA_CANDS_PER_SEG));
    }
    CHECK(!kanaResultAdd(&r, "候0") && kanaAnswer(&k, &r));
    // Forward through every page and back: each candidate is on one, in order
    int seen = 0, turns = 0;
    KanaView v;
    for (;;) {
        kanaView(&k, &v);
        geometry("a page");
        CHECK(v.cands > 0 && k.page == seen && v.back == (seen > 0));
        CHECK(v.cand[v.cands - 1][1] <= 12.71f);
        seen += v.cands;
        if (!v.more) break;
        kanaPress(&k, KANA_CODE_ON, 0);
        turns++;
    }
    CHECK(seen == KANA_CANDS_PER_SEG && turns > 2);
    kanaPress(&k, KANA_CODE_ON, 0);
    CHECK(k.page + v.cands == seen);
    while (turns-- > 0) kanaPress(&k, KANA_CODE_BACK, 0);
    CHECK(k.page == 0);
    // The next candidate turns the page to itself
    for (int i = 1; i < KANA_CANDS_PER_SEG; i++) {
        kanaPress(&k, KANA_CODE_CONVERT, 0);
        kanaView(&k, &v);
        CHECK(k.choice[0] == i && v.candOn >= 0 && v.candOn < v.cands);
    }
    // More segments than the line has room for: the one chosen is always on it
    begin();
    for (int i = 0; i < KANA_MAX; i++) type("か");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    kanaResultInit(&r, k.asked);
    for (int i = 0; i < KANA_MAX; i++) {
        kanaResultSeg(&r, 1);
        kanaResultAdd(&r, "蚊");
    }
    CHECK(kanaAnswer(&k, &r));
    for (int i = 0; i < KANA_MAX; i++) {
        kanaView(&k, &v);
        CHECK(k.seg == i && v.segOn >= 0 && v.segOn < v.segs && v.segFirst + v.segOn == i);
        if (i % 13 == 0) geometry("a long phrase");
        kanaPress(&k, KANA_CODE_CAND, 0);
    }
}

int main(void) {
    char msg[640];
    setenv("MLXR_SYSTEM_FONT_DIR", "/nonexistent", 1);
    CHECK(ui_kb_japanese_start(msg, sizeof(msg)) == 0 && !kanaFont() && strstr(msg, "/nonexistent") != NULL);
    unsetenv("MLXR_SYSTEM_FONT_DIR");
    CHECK(ui_kb_japanese_start(msg, sizeof(msg)) == kanaFont());
    printf("%s\n", msg);
    marks();
    sheets();
    typing();
    converting();
    answersThatDoNotFit();
    pages();
    return checksDone("kb kana");
}
