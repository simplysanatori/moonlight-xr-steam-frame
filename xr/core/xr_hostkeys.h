// The Host sheet's keys (PLAN 4b.1, 4b.2): the quick actions it offers, the
// user's macros from macros.ini, the runner that plays a key sequence out one
// event a frame, and the "Send keys" chord capture. Plain parsing and
// arithmetic, no context and no OpenXR, so the host tests reach all of it.
// docs/dev/host.md has the file format. GPLv3.
//
// Every key goes out through the keyboard's own path (IN_KEY / IN_KEY_MODS to
// vrkb_type), so a quick action, a macro step and a typed key are the same
// thing to the host. KBF_ modifier bits (xr_kbfull.h) are the Moonlight
// MODIFIER_ bits and xr_bind's XR_BIND_MOD_ bits, so key specs parse with
// xr_bind's.

#ifndef XR_HOSTKEYS_H
#define XR_HOSTKEYS_H

#include <stddef.h>

// ---- the sheet's grid -----------------------------------------------------------------------
// 20 cells in 5 columns by 4 rows: the 11 quick actions, "Send keys", then up
// to 8 of the user's macros. Native pixels of the panel (UI_PANEL_HOST), and
// the same numbers give the hit zones, so the drawing and the ray agree.
#define XR_HOST_TEX_W 1024
#define XR_HOST_TEX_H 448
#define XR_HOST_COLS 5
#define XR_HOST_ROWS 4
#define XR_HOST_QUICK_COUNT 11
#define XR_HOST_CELL_SEND_KEYS XR_HOST_QUICK_COUNT
#define XR_HOST_MACRO_FIRST (XR_HOST_QUICK_COUNT + 1)
#define XR_HOST_MACRO_SLOTS 8
#define XR_HOST_CELLS (XR_HOST_MACRO_FIRST + XR_HOST_MACRO_SLOTS)

// Zones a point on the sheet can be in besides a cell (0 .. XR_HOST_CELLS - 1)
#define XR_HOST_ZONE_NONE (-1)
#define XR_HOST_ZONE_CLOSE 100
#define XR_HOST_ZONE_CONFIRM_SEND 101
#define XR_HOST_ZONE_CONFIRM_CANCEL 102

// What a cell is
#define XR_HOST_CELL_NONE (-1)
#define XR_HOST_CELL_QUICK 0
#define XR_HOST_CELL_KEYS 1
#define XR_HOST_CELL_MACRO 2

// Cell rectangle in panel UV (x0, y0, x1, y1), whether or not the cell is
// used; zeros out of range
void xrHostCellRect(int cell, float r[4]);
void xrHostCloseRect(float r[4]);
// The confirmation box, and its two buttons
void xrHostConfirmBox(float r[4]);
void xrHostConfirmSendRect(float r[4]);
void xrHostConfirmCancelRect(float r[4]);
// What a cell is, given how many macros there are: a quick action, Send keys,
// a macro, or XR_HOST_CELL_NONE for an empty slot
int xrHostCellKind(int cell, int macros);
// What a point on the sheet is on. While a confirmation is up (confirm) only
// its two buttons count. A cell with nothing in it is no zone.
int xrHostZoneAt(float u, float v, int macros, int confirm);

// ---- key sequences --------------------------------------------------------------------------
enum {
    // Tap the key with the modifiers round it (a chord): they go down, the key
    // goes down and up, they come up
    XR_HOST_STEP_TAP = 0,
    // Put a key down and leave it; a modifier key joins the ones held
    XR_HOST_STEP_DOWN,
    // Let a key go
    XR_HOST_STEP_UP,
    // Wait ms before the next step
    XR_HOST_STEP_WAIT,
    // Native (1.6.0): the key, and the modifiers with it, down for as long as the press on the macro's cell
    // lasts. A macro of these has nothing else in it (xrHostSeqHolds).
    XR_HOST_STEP_HOLD
};

typedef struct {
    int kind;   // XR_HOST_STEP_
    int vk;     // Windows virtual key, for TAP, DOWN, UP and HOLD
    int mods;   // KBF_ bits, for TAP and HOLD
    int ms;     // for WAIT
} XrHostStep;

#define XR_HOST_STEPS 32
#define XR_HOST_WAIT_MAX_MS 5000

typedef struct {
    int count;
    XrHostStep step[XR_HOST_STEPS];
} XrHostSeq;

// ---- quick actions --------------------------------------------------------------------------
typedef struct {
    const char* label;   // the keys as the cell says them: "Ctrl+Alt+Tab"
    int mods;            // KBF_ bits
    int vk;
    int confirm;         // asks first: the effect is hard to take back
} XrHostQuick;

const XrHostQuick* xrHostQuick(int i);

// ---- macros ------------------------------------------------------------------------------------
// Native (lane pckeys-160): four pages of the sheet's eight. Upstream's deck has three pages of nine, of which
// the sheet's quick actions cover most.
#define XR_MACRO_MAX 32
#define XR_MACRO_NAME 28

typedef struct {
    char name[XR_MACRO_NAME];
    int confirm;
    XrHostSeq seq;
    int line;   // native (lane pckeys-160): its line of the file, from 1
} XrMacro;

// Native (1.6.0): the macros of one app, from its [app "Name"] sections: a page of their own, numbered after the
// others in macro[]
#define XR_MACRO_APP XR_MACRO_MAX
#define XR_MACRO_APP_MAX XR_HOST_MACRO_SLOTS

typedef struct {
    int count;
    int appCount;   // at macro[XR_MACRO_APP] and up
    int appLine;    // the first of the app's sections' own line, 0 with none
    XrMacro macro[XR_MACRO_MAX + XR_MACRO_APP_MAX];
    // Lines left out, and the first of them as "line N: why"
    int errors;
    char error[200];
} XrMacros;

void xrMacrosClear(XrMacros* m);
// Parses the text of macros.ini over nothing (m is cleared first). A bad line
// is left out with an error and every other line still counts. Returns the
// number of macros kept.
int xrMacrosParse(XrMacros* m, const char* text);
// Native (1.6.0): with the macros of the app of this name (no matter its case) too; those of other apps are passed
// over. NULL or "": no app's
int xrMacrosParseApp(XrMacros* m, const char* text, const char* app);
// Whether a section can have this app's name: there is one, and it has no quote or control character in it
int xrMacroAppOk(const char* app);
// Macro i, of the app's or the others, or NULL
const XrMacro* xrMacroAt(const XrMacros* m, int i);
// Reads a file. 1 if it was there (errors, if any, are in m), 0 if there is no
// such file (m is left empty) and -1 for another read error.
int xrMacrosLoadFile(XrMacros* m, const char* path, const char* app);
// $MLXR_CONFIG_DIR/macros.ini, else ~/.config/moonlight-xr/macros.ini
const char* xrMacrosDefaultPath(char* buf, size_t cap);

// The sequence a cell plays, with the macros' page (0 to 3, or the app's) showing, whether it asks first, and what to call
// it (label, cap bytes). Returns the cell's kind; XR_HOST_CELL_KEYS has no
// sequence of its own (it opens the keyboard in chord mode).
int xrHostCellSeq(int cell, int macroPage, const XrMacros* macros, XrHostSeq* seq, int* confirm, char* label,
                  size_t cap);

// Native (1.6.0): whether its keys can be held: taps alone, or held already, and not asked about first
int xrMacroCanHold(const XrMacro* m);

// The KBF_ bit of a modifier key's virtual key (Shift, Ctrl, Alt, Win, either
// side), or 0
int xrHostModBit(int vk);

// ---- playing a sequence --------------------------------------------------------------------------
enum {
    XR_HOST_EMIT_CHORD = 0,   // vk tapped with mods round it
    XR_HOST_EMIT_DOWN,        // vk down, mods held with it
    XR_HOST_EMIT_UP,          // vk up
    XR_HOST_EMIT_HOLD,        // the modifiers in mods go down and stay
    XR_HOST_EMIT_LET          // the modifiers in mods come up
};

typedef struct {
    int kind;   // XR_HOST_EMIT_
    int vk;
    int mods;   // KBF_ bits
} XrHostEmit;

typedef struct {
    XrHostSeq seq;
    int active;
    int pos;
    int waiting;
    long long waitUntilNs;
    // The modifiers this run holds down, and the other keys it put down and
    // has not let go
    int heldMods;
    int downKeys[XR_HOST_STEPS];
    int downCount;
    int aborting;
    // a run started over one that still held keys: they come up first
    int flush;
} XrHostRun;

void xrHostRunInit(XrHostRun* r);
// Starts playing seq. A run in progress is let go of first (its keys come up
// before the new one's first step); returns 0 if the sequence is empty.
int xrHostRunStart(XrHostRun* r, const XrHostSeq* seq);
int xrHostRunBusy(const XrHostRun* r);
// Skips what is left, but lets go of every key and modifier it holds
void xrHostRunAbort(XrHostRun* r);
// Once a frame, with the time. Returns 1 and the event to send this frame,
// or 0 for nothing to send (waiting, or finished). One event a frame, which is
// as fast as the key slot goes.
int xrHostRunStep(XrHostRun* r, long long nowNs, XrHostEmit* e);

// ---- a macro held down (hold: steps, for push to talk) ---------------------------------------------------
// Apart from the run above, so other cells still work during it. After Moonlight XR's deck, one at a time.
#define XR_HOST_HOLD_KEYS 4   // keys besides the modifiers

typedef struct {
    int on;      // the press lasts
    int mods;    // KBF_ bits, down until the last key is up
    int count;
    int keys[XR_HOST_HOLD_KEYS];
    int down;    // how many of keys the PC has down
} XrHostHold;

// Whether it is a macro of hold: steps, which xrHostRunStart takes none of
int xrHostSeqHolds(const XrHostSeq* seq);
// 0 if it is no such macro, or one is still down
int xrHostHoldStart(XrHostHold* h, const XrHostSeq* seq);
// The press is over. cut: nothing more goes down; else a short press still has all its keys
void xrHostHoldEnd(XrHostHold* h, int cut);
// Once a frame: the next key down or up, 1 if there is one
int xrHostHoldStep(XrHostHold* h, XrHostEmit* e);
// The modifiers to be down now (KBF_ bits)
int xrHostHoldMods(const XrHostHold* h);

// ---- "Send keys": type a combo, send it once ---------------------------------------------------------
typedef struct {
    int active;
    // KBF_ bits lit so far
    int mods;
} XrHostChord;

enum {
    XR_CHORD_IGNORE = 0,   // not for the chord: the keyboard does its own thing with it
    XR_CHORD_MOD,          // a modifier lit or put out
    XR_CHORD_SEND,         // the combo is complete: *vk and *mods are it, and the chord is over
    XR_CHORD_CANCEL        // Hide: the chord is over, nothing sent
};

void xrHostChordStart(XrHostChord* c);
void xrHostChordStop(XrHostChord* c);
// A press on a key of either keyboard, by its table code (a character, a
// KB_CODE_, or KB_CODE_VK + vk). A modifier lights or puts out its own bit;
// any key that has a virtual key completes the combo with the bits lit and
// whatever Shift the key carries (an upper case letter, KB_CODE_SVK); the
// sheet keys (?123, Fn, Shift, the layout key) are left to the keyboard.
int xrHostChordKey(XrHostChord* c, int code, int* vk, int* mods);
// The virtual key a US keyboard types this symbol with, Shift held ('!' is the 1 key), or 0
int xrHostShiftedVk(int code);

// ---- the PC page (lane wave4-apollo, PLAN 4.6, 4b.4, 4b.5) -----------------------------------------
// A second page of the sheet, reached by a button in its header: "Paste from PC", "Send text to PC"
// and the host's own commands (Apollo's server commands). Its cells sit on the same grid. This block is
// kept apart from the main page's entries above.
#define XR_HOST_PAGE_MAIN 0
#define XR_HOST_PAGE_PC 1
// The header button that flips between the pages (a point on it is this zone)
#define XR_HOST_ZONE_PAGE 104

// PC page cells: the two clipboard entries on the first row, the commands from the second
#define XR_HOST_PC_PASTE 0
#define XR_HOST_PC_COPY 1
#define XR_HOST_PC_CMD_FIRST XR_HOST_COLS
#define XR_HOST_CMD_SLOTS 8
#define XR_HOST_CMD_NAME 64
// What a PC page cell is
#define XR_HOST_CELL_PASTE 3
#define XR_HOST_CELL_COPY 4
#define XR_HOST_CELL_CMD 5

void xrHostPageRect(float r[4]);
// What a PC page cell is, given how many commands the host listed: XR_HOST_CELL_PASTE, _COPY, _CMD
// (cell - XR_HOST_PC_CMD_FIRST is its number) or XR_HOST_CELL_NONE
int xrHostPcCellKind(int cell, int commands);
// xrHostZoneAt for either page; page XR_HOST_PAGE_MAIN is xrHostZoneAt's answer. The header (Close and
// the page button) counts on both, and a confirmation hides it.
int xrHostZoneAtPage(float u, float v, int page, int macros, int commands, int confirm);
// Native (lane deck-160): the sheet on the wrist: no Close (the wrist turned away is that), and the button
// between the pages in its corner. Everything else is where it is on the sheet.
void xrHostWristPageRect(float r[4]);
int xrHostWristZoneAt(float u, float v, int page, int macros, int commands, int confirm);

// ---- the macros' pages and the page that edits them (lane pckeys-160) ------------------------------------
// Eight macros to a page, on the main page and on the one that edits them. The header's numbered buttons are
// there with a ninth macro, not before.
#define XR_HOST_MACRO_PAGES (XR_MACRO_MAX / XR_HOST_MACRO_SLOTS)
#define XR_HOST_MACRO_PAGE_APP XR_HOST_MACRO_PAGES   // native (1.6.0): the app's own page, after them
#define XR_HOST_ZONE_MACROS 110   // and up: the macros' page 1, 2... and the app's
int xrHostMacroPages(int macros);
int xrHostMacrosOnPage(int macros, int app, int page);
// pages and app are xrHostHeaderPages': the app's button is in front of the others, closer together with 3 or more
void xrHostMacroPageRect(int page, int pages, int app, float r[4]);

// The page that edits them, reached by the PC page's last cell of the first row. Its first row is what it
// does, to the macro chosen; the macros are in the cells they have on the main page.
#define XR_HOST_PAGE_EDIT 2
#define XR_HOST_PC_EDIT 4
#define XR_HOST_CELL_EDIT 6
#define XR_HOST_EDIT_ADD 0
#define XR_HOST_EDIT_RENAME 1
#define XR_HOST_EDIT_LEFT 2
#define XR_HOST_EDIT_RIGHT 3
#define XR_HOST_EDIT_REMOVE 4
#define XR_HOST_EDIT_HOLD 5   // native (1.6.0): its keys held or tapped, for one that can be (xrMacroCanHold)
#define XR_HOST_CELL_ACTION 7
#define XR_HOST_CELL_ACTION_OFF 8   // drawn dim, no zone: nothing chosen, no room, or nowhere to move to

// The sheet as it shows, and what a point on it is on: every page, the macros' pages, and its three places
// (a wrist has no Close)
typedef struct {
    int page;        // XR_HOST_PAGE_
    int macros;      // all of them
    int macroPage;
    int chosen;      // the macro picked, or -1
    int commands;
    int confirm;
    int wrist;
    int canHold;     // native (1.6.0): the one chosen can be held (xrMacroCanHold)
    int app;         // native (1.6.0): the macros of the app being streamed,
    int appNamed;    // and whether it can have some (xrMacroAppOk)
} XrHostSheet;
// Native (1.6.0): how many numbered buttons the header has, and in *app whether the app's is there: with macros of
// its own, or where they are edited
int xrHostHeaderPages(const XrHostSheet* s, int* app);
// What a cell of the page that edits them is
int xrHostEditCellKind(const XrHostSheet* s, int cell);
int xrHostSheetZone(const XrHostSheet* s, float u, float v);

// What the host offers, which the app learns from serverinfo when a stream starts and the PC page
// shows. cmdWhy is why there are no commands to run (XR_HOSTINFO_*), 0 when there are.
#define XR_HOSTINFO_OK 0
#define XR_HOSTINFO_NOT_APOLLO 1
#define XR_HOSTINFO_NO_PERMISSION 2
#define XR_HOSTINFO_NONE_SET 3

typedef struct {
    int apollo;       // the host speaks Apollo
    int clipRead;     // this client may read its clipboard
    int clipSet;      // and set it
    int cmdWhy;       // XR_HOSTINFO_*
    int cmdCount;
    char cmd[XR_HOST_CMD_SLOTS][XR_HOST_CMD_NAME];
} XrHostInfo;

// What a press on the PC page asks the app to do (XrAppHooks.hostAction)
#define XR_HOSTACT_NONE 0
#define XR_HOSTACT_PASTE 1   // fetch the host's clipboard and type it
#define XR_HOSTACT_COPY 2    // set the host's clipboard to a text
#define XR_HOSTACT_CMD 3     // run server command number arg
#define XR_HOSTACT_TYPE 4    // type a text, as the keyboard's own characters go (the Japanese layout)

// "Send text to PC": the keyboard takes text instead of sending keys, into a field of its own, and
// Enter sends it. Plain editing, so the tests reach all of it.
#define XR_COMPOSE_MAX 1024
typedef struct {
    int active;
    int len;
    int most;   // native (lane pckeys-160): bytes it takes, for a macro's name; 0 for all there is room for
    char text[XR_COMPOSE_MAX];
} XrHostCompose;

enum {
    XR_COMPOSE_IGNORE = 0,   // not the field's: the keyboard does its own thing with it
    XR_COMPOSE_EDITED,       // a character in, one out (Backspace), or nothing room for
    XR_COMPOSE_SEND          // Enter: the text is complete
};

void xrHostComposeStart(XrHostCompose* c);
void xrHostComposeStop(XrHostCompose* c);
// A key by its table code: a character (Unicode below KB_CODE_VK), 8 Backspace, 13 Enter
int xrHostComposeKey(XrHostCompose* c, int code);
// The last `chars` characters of the text, with a leading ellipsis when it was longer (for the space bar)
void xrHostComposeTail(const char* text, int chars, char* out, size_t cap);

#endif
