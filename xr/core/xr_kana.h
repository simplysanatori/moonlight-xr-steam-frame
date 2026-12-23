// The Japanese layout of the Compact keyboard: the 50-sound grid with a line that
// shows what is being composed and a row of candidates over it, and the rules of
// the composition (kana, marks, convert, segments, commit). Plain state over codes
// handed in, no context and no library, so the host tests reach all of it; the
// conversion itself is xr_kanaconv.h. GPLv3.
//
// Why the grid: every kana is one press on a key that can be seen, with a ray, the
// eyes or the head. The 12 key flick layout needs a drag while a trigger is held,
// and pulling a trigger moves the ray; the JIS kana layout has the same number of
// keys in an order few people know. The columns run right to left from あ, as on
// Gboard's.
//
// Nothing here reaches the PC before it is committed (out). Only keys that have
// nothing to do with a composition are passed on (KANA_PASS).

#ifndef XR_KANA_H
#define XR_KANA_H

#include "xr_keys.h"
#include "xr_shared.h"

// ---- the keys ------------------------------------------------------------------------------
// The grid is 5 rows of 13 (two at the left, the ten columns, one at the right).
// The keys after it move with what is shown: KanaView says where they are.
#define KANA_COLS 13
#define KANA_ROWS 5
#define KANA_GRID_KEYS (KANA_COLS * KANA_ROWS)
#define KANA_KEY_SHORTER KANA_GRID_KEYS
#define KANA_KEY_LONGER (KANA_GRID_KEYS + 1)
#define KANA_KEY_ESC (KANA_GRID_KEYS + 2)
#define KANA_KEY_BACK (KANA_GRID_KEYS + 3)
#define KANA_KEY_ON (KANA_GRID_KEYS + 4)
#define KANA_CAND_KEYS 10
#define KANA_KEY_CAND (KANA_GRID_KEYS + 5)
#define KANA_SEG_KEYS 10
#define KANA_KEY_SEG (KANA_KEY_CAND + KANA_CAND_KEYS)
#define KANA_KEY_MEDIA (KANA_KEY_SEG + KANA_SEG_KEYS)
#define KANA_KEYS (KANA_KEY_MEDIA + KB_MEDIA_KEYS)

// The codes of the keys that type nothing, under the keyboard's own (KB_CODE_*)
#define KANA_CODE_HIRA -20
#define KANA_CODE_KATA -21
#define KANA_CODE_LATIN -22
#define KANA_CODE_SYMBOLS -23
#define KANA_CODE_FN -24
#define KANA_CODE_SHIFT -25
#define KANA_CODE_DAKUTEN -26
#define KANA_CODE_HANDAKUTEN -27
#define KANA_CODE_SMALL -28
#define KANA_CODE_CONVERT -29
#define KANA_CODE_SHORTER -30
#define KANA_CODE_LONGER -31
#define KANA_CODE_BACK -32
#define KANA_CODE_ON -33
#define KANA_CODE_CAND -40   /* down to -49 */
#define KANA_CODE_SEG -60    /* down to -69 */

enum { KANA_HIRA = 0, KANA_KATA, KANA_LATIN, KANA_SYMBOLS, KANA_FN, KANA_SHEETS };

// ---- a conversion ------------------------------------------------------------------------------
// The most characters composed at once; what is typed past them is not taken
#define KANA_MAX 40
#define KANA_CANDS_PER_SEG 32
#define KANA_CANDS 800
#define KANA_POOL 24576
#define KANA_OUT 4096

typedef struct {
    int id;                   // the request it answers
    int segs;                 // 0: it could not be converted
    struct {
        int len;              // characters of the reading
        int first, count;     // its candidates, in cand
    } seg[KANA_MAX];
    int cands;
    int cand[KANA_CANDS];     // where each one's UTF-8 starts in pool
    int used;
    char pool[KANA_POOL];
} KanaResult;

void kanaResultInit(KanaResult* r, int id);
// Opens the next segment, and adds a candidate to it unless it has the same one or
// there is no room. Returns 1 if it went in
void kanaResultSeg(KanaResult* r, int len);
int kanaResultAdd(KanaResult* r, const char* utf8);
const char* kanaResultText(const KanaResult* r, int seg, int cand);

typedef struct {
    int id;
    int len;
    int cp[KANA_MAX];
    // The lengths the first segments have to have, 0 none: the rest is cut afresh
    int cuts;
    int cut[KANA_MAX];
} KanaAsk;

// ---- the composition ---------------------------------------------------------------------------------
typedef struct {
    int sheet;                // KANA_HIRA..
    int caps;                 // the Latin capitals: 0 off, 1 the next letter, 2 locked
    int canConvert;           // the library is there (kanaSetConvert)
    int len;
    int cp[KANA_MAX];
    int converted;            // res and choice are what is shown
    KanaResult res;
    int choice[KANA_MAX];
    int seg;                  // the segment the candidates are for
    int page;                 // the first candidate shown
    int asked;                // the id of the request on its way, or 0
    int lastId;
    int askNew;               // ask has to go out
    KanaAsk ask;
    // What was committed since kanaTook, for the PC or a field of ours (UTF-8)
    int outLen;
    char out[KANA_OUT];
    int rev;                  // goes up with every change to what is shown
} XrKana;

enum {
    KANA_PASS = 0,            // the key is the PC's: nothing is composed that it could act on
    KANA_TOOK
};

// Everything composed is dropped and the sheet is hiragana again; whether it can
// convert, and the request ids, stay
void kanaReset(XrKana* k);
void kanaSetConvert(XrKana* k, int can);
// A press on a key with this code, with these KB_MOD_ bits lit
int kanaPress(XrKana* k, int code, int mods);
// An answer. Returns 1 if it was for what is composed now
int kanaAnswer(XrKana* k, const KanaResult* r);
// The committed text has been handed on
void kanaTook(XrKana* k);

// The character with the mark (KANA_CODE_DAKUTEN, _HANDAKUTEN or _SMALL) put on it,
// or taken off it where it has it; cp itself when it takes none
int kanaMarked(int cp, int mark);
// Hiragana as katakana; any other character as it is
int kanaKatakana(int cp);
int kanaIsHiragana(int cp);

// ---- what is shown -----------------------------------------------------------------------------------
// The keys that move, and the text, with nothing left to work out: the panel is
// drawn from a copy of it on another thread, and the ray is tested against the same
#define KANA_LABEL 64
typedef struct {
    int on;                   // 1: the Compact keyboard is this one
    int sheet, caps, canConvert, converted;
    int composing;
    // Unconverted: the end of what is typed, cut where it does not fit
    char text[3 * KANA_MAX + 4];
    // Converted: the segments that fit round the chosen one, in units across
    int segs, segOn, segFirst;
    int moreBefore, moreAfter;
    float seg[KANA_SEG_KEYS][2];
    char segText[KANA_SEG_KEYS][KANA_LABEL];
    // and its candidates; with nothing converted the row has the digits
    int cands, candOn;
    int back, more;
    float cand[KANA_CAND_KEYS][2];
    char candText[KANA_CAND_KEYS][KANA_LABEL];
} KanaView;

void kanaView(const XrKana* k, KanaView* v);
// A key's code (0: no key there now), its rectangle on the panel (0..1: x0, y0, x1,
// y1) and what it says: the characters (good until the thread's next label), or
// "@shift" style tokens as the keyboard's other sheets have them. NULL for no key.
int kanaKeyCode(const KanaView* v, int key);
void kanaKeyRect(const KanaView* v, int key, float r[4]);
const char* kanaKeyLabel(const KanaView* v, int key);
// The line what is composed is on, and the chip that flips to the Full keyboard
void kanaLineRect(float r[4]);
void kanaChipRect(float r[4]);

// Whether the font has the characters (ui_kb_japanese_start says so once at the
// start). Without them the keyboard is the QWERTY one
void kanaSetFont(int has);
int kanaFont(void);

#endif
