// Moonlight XR Native (1.4.0): the flat window's rules with no window or GPU in them, so they can be tested: which
// keys of the window go to the PC as keys (the rest arrive as text), its pacing, and its Quick Menu. GPLv3.
#pragma once

#include <stddef.h>
#include <stdint.h>

// ---- keys and text -------------------------------------------------------------------------------------------
// SteamVR's keyboard types into the focused X window through gamescope's input method, with keycodes gamescope makes
// up for the characters: a character comes as SDL text, and only the keys that type nothing go as keys. A key is
// one of those or nothing, so no press reaches the PC twice.
//
// The Windows virtual key for an SDL keycode (SDL_Keycode values, SDL_keycode.h) that types nothing: Enter (and the
// keypad's), Backspace, Tab, Esc, the arrows, Home, End, Page Up, Page Down, Delete and F1 to F24. 0 for every other
// key, printing ones included.
int flatui_key_vk(int32_t sdlKeycode);
// SDL's KMOD_ bits as Moonlight's MODIFIER_ bits (1 Shift, 2 Ctrl, 4 Alt, 8 Win)
int flatui_key_mods(int sdlMods);
// SDL text with the control characters taken out (Enter, Tab and Backspace come as keys); returns the length left
// (0: nothing to send). out holds cap bytes at most, always terminated.
size_t flatui_text_clean(const char* in, char* out, size_t cap);
// The window's keys and text go to the PC unless a physical keyboard is forwarded without its grab (its keys then
// reach the window as well as the PC through evdev: the window's would be sent twice)
int flatui_window_keys_wanted(int ungrabbedKeyboards);

// Native (1.4.0, lane fullkb): Ctrl, Alt, Win and the shortcuts. A keyboard that types through libei (Full Keyboard)
// sends Ctrl, Alt and Super as keys of their own and a shortcut as a real chord (Ctrl down, C, Ctrl up): no text comes
// for it (SDL makes none for a control character), so a printing key goes to the PC as a key while Ctrl, Alt or Win is
// held, by its place on a US keyboard (its SDL scancode). Shift is never a key of its own here: gamescope's input
// method presses it for every capital it types, and the text path presses its own; a key that types nothing (an
// arrow, Tab) takes it along with it (flatui_key_plan).
// The Windows virtual key for an SDL scancode (SDL_Scancode values, SDL_scancode.h; the US place), 0 for none
int flatui_scancode_vk(int sdlScancode);
// How a window key goes to the PC
enum {
    FLATUI_KEY_TEXT = 0,   // a printing key with no Ctrl, Alt or Win: its text event carries it (nothing from the key)
    FLATUI_KEY_SEND,       // a key that types nothing (Enter, Esc, Tab, the arrows, Insert, Menu, F1-F24...)
    FLATUI_KEY_SHORTCUT,   // a printing key with Ctrl, Alt or Win held: as a key (the text SDL may add is dropped)
    FLATUI_KEY_MODIFIER,   // Ctrl, Alt or Win (left or right): a key of its own
    FLATUI_KEY_SHIFT,      // Shift: not sent alone; rides on the keys it is held with
    FLATUI_KEY_NONE,       // Caps Lock, Num Lock, a key with no Windows key: nothing
};
// The route of a key event (scancode and keycode as SDL gave them, SDL's KMOD_ bits) and its virtual key (*vk; 0 for
// TEXT and NONE)
int flatui_key_route(int sdlScancode, int32_t sdlKeycode, int sdlMods, int* vk);
// A short English name of a virtual key for the log ("Left Ctrl", "C", "F5", "Left"); "0x.." for the rest. buf of 16.
const char* flatui_vk_name(int vk, char* buf, size_t cap);

// The key events one window key makes on the PC, in order. Ctrl, Alt and Win go as the keys they are and are held
// until their own release; a key whose modifier bits (Moonlight's) name one that is not held (Shift always; Ctrl,
// Alt or Win after a lost focus let go of it) has the left one pressed before it and let go after its release, also
// when that release comes from a release of everything (mods 0). Shift keys make nothing.
#define FLATUI_KEY_OUT 8
typedef struct FlatUiKeyOut { int vk, down, mods; } FlatUiKeyOut;
typedef struct FlatUiKeys {
    uint8_t wrap[256];     // per virtual key: the modifier bits pressed for it, let go with its release
    uint8_t held[256];     // the modifier keys (Ctrl, Alt, Win) down on the PC
} FlatUiKeys;
void flatui_keys_init(FlatUiKeys* k);
int flatui_key_plan(FlatUiKeys* k, int vk, int down, int mods, FlatUiKeyOut out[FLATUI_KEY_OUT]);

// Native (lane mouse-160): Y on a gamepad that is the PC's mouse: the page it goes to from this one (the keyboard shown, or
// hidden again), -1 for none (a menu has the pads, and a mouse no more)
int flatui_kb_toggle(int page);

// ---- the pointer ----------------------------------------------------------------------------------------------
// Whether the window shows its own pointer at window pixel (x, y) (-1: not over the window): never over the picture
// (fx, fy, fw, fh), where the PC draws its own, unless the Quick Menu is open; over the letterbox bars and the menu it
// shows
int flatui_cursor_shown(int menuOpen, int x, int y, int fx, int fy, int fw, int fh);
// The buttons the PC has down (*held, bit 1 << button for 1..3) that came up over the menu or the keyboard, which take
// the pointer: the PC gets these ups all the same. Returns them, and takes them out of *held.
unsigned flatui_buttons_up(unsigned* held, const int up[4]);
// Native (lane mouse-160): the window's wheel, notches up positive, in the wheel's 120 a notch. It is the thumbstick of
// the controller SteamVR's laser comes from (a mouse is read and grabbed by input/evmouse.c and never gets here), so
// reversed is [vr] reverse_scroll_sticks. A touchpad the kernel gives as positions isn't a mouse to evmouse: where
// gamescope scrolls the window with one, it follows the thumbstick's setting too
int flatui_wheel(int notches, int reversed);

// Whether the window's image (ww x wh) must be cleared before the picture is drawn at (x, y, w, h): none yet (have 0),
// or some of the window is left beside it
int flatui_clear_due(int have, int ww, int wh, int x, int y, int w, int h);

// ---- pacing ---------------------------------------------------------------------------------------------------
// The flat loop draws once per refresh of the window's display (gamescope's WSI overrides FIFO, so a present doesn't
// wait for one): the deadline of the next frame, absolute (CLOCK_MONOTONIC ns), from the last one's. The first frame
// and one late by a whole refresh or more start the cadence again at now; one late by less goes at once and keeps it.
int64_t flatui_pace_next(int64_t lastDeadlineNs, int64_t nowNs, int hz);

// ---- the Quick Menu -----------------------------------------------------------------------------------------------
// A card over the dimmed picture, modelled on Artemis's (only what makes sense for the Frame): Disconnect, Quit App,
// Switch to VR, Keyboard, PC Keys, Clipboard and Server Commands (both Apollo only, as the headset's Host sheet has
// them), Picture (native, lane qmpic: the headset's Picture tab's tracks, left and right move them), Stats (cycles
// in place). PC Keys, Clipboard and Server Commands have pages of their own (each ending in
// Back), and a server command asks before it runs. The controller opens it with Moonlight's own Start+Select+L1+R1
// (Disconnect chosen), and the chord again while it is open disconnects at once; in it the D-pad or the left stick
// moves, A chooses and B goes back (each on its release, so the PC never gets the press); the keys Up, Down, Enter
// and Esc and the mouse do the same. The keyboard is a page of its own too (FLATUI_KEYBOARD): the D-pad and the
// left stick move between its keys, A presses one (down and up with the button), B hides it, and the chord opens
// the Quick Menu.
// The Quick Menu's rows, by what they are (the rows shown are a list of these, flatui_menu_set_quick)
// (Picture, lane qmpic, is shown before Stats)
enum {
    FLATUI_ROW_DISCONNECT = 0, FLATUI_ROW_QUIT, FLATUI_ROW_VR, FLATUI_ROW_KEYBOARD, FLATUI_ROW_PCKEYS,
    FLATUI_ROW_CLIPBOARD, FLATUI_ROW_COMMANDS, FLATUI_ROW_STATS, FLATUI_ROW_PICTURE, FLATUI_ROW_IDS
};
// The pages
enum {
    FLATUI_CLOSED = 0, FLATUI_QUICK, FLATUI_PCKEYS, FLATUI_CLIPBOARD, FLATUI_COMMANDS, FLATUI_CONFIRM,
    FLATUI_KEYBOARD, FLATUI_PICTURE, FLATUI_PAGES
};
// Native (lane qmpic): the Picture page's rows, by what they are: the headset's Picture tab's grade (PICTURE_ order),
// Sharpen, HDR's three tracks (only while the picture shown is HDR), the tab's Reset (the grade's four) and Back. The
// rows shown are a list of these (flatui_menu_set_picture).
enum {
    FLATUI_PIC_BRIGHTNESS = 0, FLATUI_PIC_CONTRAST, FLATUI_PIC_GAMMA, FLATUI_PIC_SATURATION, FLATUI_PIC_SHARPEN,
    FLATUI_PIC_HDR_WHITE, FLATUI_PIC_HDR_BLACK, FLATUI_PIC_HDR_SATURATION, FLATUI_PIC_RESET, FLATUI_PIC_BACK,
    FLATUI_PIC_IDS
};
// The Clipboard page's rows (Back last)
enum { FLATUI_CLIP_PASTE = 0, FLATUI_CLIP_SEND, FLATUI_CLIP_BACK, FLATUI_CLIP_ROWS };
// The confirmation's rows (a server command: its name is the title)
enum { FLATUI_CONFIRM_RUN = 0, FLATUI_CONFIRM_BACK, FLATUI_CONFIRM_ROWS };
// SDL_GameControllerButton's numbers (flat_window.c checks them against SDL's), as bits of the pad's buttons
enum {
    FLATUI_BTN_A = 0, FLATUI_BTN_B = 1, FLATUI_BTN_BACK = 4, FLATUI_BTN_START = 6, FLATUI_BTN_LB = 9, FLATUI_BTN_RB = 10,
    FLATUI_BTN_UP = 11, FLATUI_BTN_DOWN = 12, FLATUI_BTN_LEFT = 13, FLATUI_BTN_RIGHT = 14,
};
#define FLATUI_CHORD ((1u << FLATUI_BTN_START) | (1u << FLATUI_BTN_BACK) | (1u << FLATUI_BTN_LB) | (1u << FLATUI_BTN_RB))

typedef struct FlatUiMenu {
    int page;            // FLATUI_CLOSED, _QUICK, ...
    int sel;             // the highlighted row of the page (on the keyboard: unused, the caller keeps the key)
    int rows[FLATUI_PAGES]; // rows of each list page but the Quick Menu's (Back included where there is one)
    int quick[FLATUI_ROW_IDS]; // the Quick Menu's rows, FLATUI_ROW_ ids in order
    int quickCount;
    int pic[FLATUI_PIC_IDS]; // the Picture page's rows, FLATUI_PIC_ ids in order
    int picCount;
    int holdXDir;        // the D-pad held left (-1) or right (1) on a Picture track, 0 neither
    int64_t holdNextMs;  // when it steps again
    int confirmFrom;     // the Server Commands row the confirmation came from
    unsigned padWas;     // the pad's buttons last seen
    int chordHeld;       // the chord is held since it last acted (let go of all four to arm it again)
    int pressed;         // A or B went down in the menu (FLATUI_BTN_), acted on as it comes up; -1 none
    int stickDir;        // the left stick held up (-1) or down (1), 0 neither
    int stickXDir;       // and left (-1) or right (1)
    int64_t stickNextMs; // when a held stick moves again
    int dx, dy;          // FLATUI_ACT_MOVE's step (the keyboard) or FLATUI_ACT_CYCLE's (dx: -1 or 1)
} FlatUiMenu;

typedef enum FlatUiAct {
    FLATUI_ACT_NONE = 0,
    FLATUI_ACT_OPENED,         // the chord opened the Quick Menu (Disconnect chosen)
    FLATUI_ACT_REDRAW,         // the selection or the page changed
    FLATUI_ACT_CLOSE,          // B or Esc on the Quick Menu or the keyboard: closed with nothing chosen
    FLATUI_ACT_CHOOSE,         // the row (*row) of the page chosen: the caller acts on it (and closes or changes the page)
    FLATUI_ACT_DISCONNECT_NOW, // the chord again while a menu page is open
    FLATUI_ACT_CYCLE,          // left or right on the Stats row or a Picture row (*row): its value steps by dx
    FLATUI_ACT_MOVE,           // the keyboard: the D-pad or the stick moved by dx, dy
    FLATUI_ACT_KEY_DOWN,       // the keyboard: A went down (the key with the focus goes down)
    FLATUI_ACT_KEY_UP,         // and came up
} FlatUiAct;

// pcKeyRows: rows on the PC Keys page (its last one is Back). The Quick Menu starts without the Apollo rows.
void flatui_menu_init(FlatUiMenu* m, int pcKeyRows);
// The Quick Menu's rows for the PC streaming: Clipboard and Server Commands only with Apollo. An open Quick Menu
// keeps the row it has chosen. commandRows: the Server Commands page's rows (the commands, or one line saying why
// there are none, and Back).
void flatui_menu_set_quick(FlatUiMenu* m, int apollo, int commandRows);
// Native (lane qmpic): the Picture page's rows: HDR's three only while the picture shown is HDR (hdr). An open Picture
// page keeps the row it has chosen (the first when it went away).
void flatui_menu_set_picture(FlatUiMenu* m, int hdr);
// The Picture page's row i as a FLATUI_PIC_ id (-1 none); and the row an id is at (-1 not shown)
int flatui_menu_pic_id(const FlatUiMenu* m, int i);
int flatui_menu_pic_row(const FlatUiMenu* m, int id);
// The rows the page now shown has (0 for the keyboard and closed)
int flatui_menu_rows(const FlatUiMenu* m);
// The Quick Menu's row i as a FLATUI_ROW_ id (-1 none); and the row an id is at (-1 not shown)
int flatui_menu_quick_id(const FlatUiMenu* m, int i);
int flatui_menu_quick_row(const FlatUiMenu* m, int id);
// Opens a page with sel as its row (the Quick Menu and the confirmation keep it, the other pages start at their
// first), or closes it (FLATUI_CLOSED). buttons: the pad's buttons now, which do nothing until they change
void flatui_menu_set_page(FlatUiMenu* m, int page, int sel, unsigned buttons);
// Back from the page shown: a page to the Quick Menu on its own row, the confirmation to Server Commands,
// the Quick Menu and the keyboard closed. FLATUI_ACT_REDRAW or FLATUI_ACT_CLOSE.
FlatUiAct flatui_menu_back(FlatUiMenu* m);
// The pad, every frame (buttons: SDL_CONTROLLER_BUTTON_ bits held now; presses: those that went down since the last
// frame, a tap already let go included; leftX, leftY: SDL's left stick, right and down positive). *row gets the row
// of FLATUI_ACT_CHOOSE and _CYCLE.
FlatUiAct flatui_menu_pad(FlatUiMenu* m, unsigned buttons, unsigned presses, int leftX, int leftY, int64_t nowMs,
                          int* row);
// A key that types nothing (Windows virtual key) going down while a list page is open (not the keyboard's: its
// window keys go to the PC)
FlatUiAct flatui_menu_key(FlatUiMenu* m, int vk, int* row);

// Where the card and its rows are in a window of w x h: drawn at the window's own pixel size (crisp at any size),
// scaled with its height (720 px is 1), smaller when the window is too small for it
typedef struct FlatUiMenuLayout {
    float scale;
    int x, y, w, h;       // the card, window pixels
    int titleH, rowH, pad;
    int rows;
} FlatUiMenuLayout;
void flatui_menu_layout(int winW, int winH, int rows, FlatUiMenuLayout* out);
// Native (lane qmpic): the Picture page's card: wider (its rows are tracks), at the window's right so the picture's
// middle stays in sight
void flatui_menu_layout_picture(int winW, int winH, int rows, FlatUiMenuLayout* out);
// A track row's track, in card pixels from the card's left (the drawing and the pointer share it)
void flatui_menu_track_span(const FlatUiMenuLayout* l, float* x0, float* x1);
// The place along the track (0..1, held to its ends) of window x, for row `row` at window y; -1 when (x, y) is not
// on that row's track (a little either side of it counts)
float flatui_menu_track_at(const FlatUiMenuLayout* l, int row, int x, int y);
// The row at a window point, -1 none (outside the card or on its title)
int flatui_menu_row_at(const FlatUiMenuLayout* l, int x, int y);
int flatui_menu_inside(const FlatUiMenuLayout* l, int x, int y);

// The Stats row: the headset's setting (Settings.stats on or off, stats_style) as its four choices, Off, Full,
// Compact, Minimal (0..3, the settings panel's cells), and back. Off keeps the style for the next time.
int flatui_stats_choice(int on, int style);
void flatui_stats_set(int choice, int* on, int* style);
// The choice dir steps from it, round the four
int flatui_stats_step(int choice, int dir);

// ---- Native (lane qmpic): the Picture page's values ----------------------------------------------------------------
// The headset's Picture tab's settings ([display] picture_*, sharpening; [stream] hdr_white, hdr_black,
// hdr_saturation), in the units the headset keeps them, changed the way its rows change them.
struct Settings;
// 1 when the row has a track (the grade's four and HDR's three)
int flatui_pic_is_track(int id);
// 1 when left and right change it (the tracks and Sharpen)
int flatui_pic_adjusts(int id);
// One step of the pad or the arrow keys: the grade's four and HDR's black level and saturation by 5 of their units,
// HDR brightness by 10 nits from 80 to 480 with Auto below 80, Sharpen round Off, Normal, Quality. Returns 1 when the
// value changed.
int flatui_pic_step(struct Settings* s, int id, int dir);
// A track set at place t (0..1) as the headset's drag sets it: the grade in whole units, HDR brightness in 5 nits
// (Auto at the track's start, the notches catching within 10), black level and saturation in 5s. 1 when it changed.
int flatui_pic_set_at(struct Settings* s, int id, float t);
// The thumb's place (0..1) of a track row, the tick at the picture as streamed (-1: none, as HDR's tracks), and
// HDR brightness's notches (up to max of them; returns how many)
float flatui_pic_place(const struct Settings* s, int id);
float flatui_pic_mark(int id);
int flatui_pic_notches(int id, float* at, int max);
// The Picture tab's Reset: the grade's four as streamed. 1 when anything changed.
int flatui_pic_reset(struct Settings* s);
// What the flat presenter draws the picture with, from the settings: the grade (on, and its four numbers in
// PictureGrade order: offset, contrast, exponent, saturation), the sharpen mode (0 off, 1 normal, 2 quality) and
// HDR's three (paper white nits, 0 Auto; black level; saturation percent)
typedef struct FlatUiPicture {
    int gradeOn;
    float grade[4];
    int sharpen;
    int hdrWhite, hdrBlack, hdrSaturation;
} FlatUiPicture;
void flatui_picture_of(const struct Settings* s, FlatUiPicture* out);

// ---- what the window shows ------------------------------------------------------------------------------------
// All that goes into the window's image but the picture's and the overlays' own pixels. Compared as bytes: zeroed
// (memset) before it is filled.
#define FLATUI_BOXES 4
#define FLATUI_KEEP_MS 1000
#define FLATUI_NITS_SAME 0.10f
typedef struct FlatUiDrawn {
    uint64_t planes[3];                  // the picture's images
    int picture;                         // 0 none, else its kind + 1
    int videoW, videoH, texW, texH;
    unsigned colour;
    float hdr[2];                        // black level, saturation
    int x, y, w, h;                      // the picture in the window
    float dim;                           // under the Quick Menu's card
    FlatUiPicture look;
    struct {
        int shown, blend, x, y, w, h;
    } box[FLATUI_BOXES];                 // the overlays
    // HDR: the scene's peak and the PC's white in nits, 0 none. Last, compared on their own: each new picture's
    // measurement moves them a little just after it is drawn, and that alone would draw every picture twice. Less than
    // FLATUI_NITS_SAME waits for the next picture; a scene cut's jump doesn't.
    float peak, white;
} FlatUiDrawn;
// Whether this refresh is drawn and presented; if not the window keeps its last image. `must`: a new picture, an
// overlay's new drawing, or anything of the window's own. Else when `now` isn't what the last present had (`last`), and
// FLATUI_KEEP_MS after it (sinceMs) all the same.
int flatui_draw_due(const FlatUiDrawn* last, const FlatUiDrawn* now, int must, int64_t sinceMs);

// ---- the keyboard -------------------------------------------------------------------------------------------------
// The headset's Full keyboard (xr/core/xr_kbfull.h: its keys, its key maps, its modifier rules) over the lower part
// of the flat window, the picture above it as it was. Its layout key is Hide here. Keys are the Full keyboard's
// indexes (kbfKey), on the key map the headset's Keyboard layout setting chose.
typedef struct FlatUiKbLayout {
    int x, y, w, h;       // the keyboard, window pixels
} FlatUiKbLayout;
// As wide as the window (to a shape no wider than 4:1), 46 % of its height, at its bottom
void flatui_kb_layout(int winW, int winH, FlatUiKbLayout* out);
int flatui_kb_inside(const FlatUiKbLayout* l, int x, int y);
// The key at a window point, -1 none (off the keyboard, or between keys)
int flatui_kb_key_at(const FlatUiKbLayout* l, int map, int x, int y);
// The key the D-pad goes to from key `from` by dx, dy (-1, 0, 1): the nearest whose middle is that way, `from`
// when none is
int flatui_kb_move(int map, int from, int dx, int dy);
// Where the D-pad starts: Q's key
int flatui_kb_first(int map);
// The key the focus is on as this map has it: `key` itself, or Q's where the map has no such key
int flatui_kb_focus(int map, int key);
// The Hide key (the Full keyboard's layout key)
int flatui_kb_is_hide(int key);

// Native (lane flat-perf): a key's rectangle in the keyboard's own pixels (w x h, its top left 0,0), grown by pad
// pixels for its outline and the label's shadow and kept inside the keyboard; 0 for no key
typedef struct FlatUiRect {
    int x, y, w, h;
} FlatUiRect;
int flatui_kb_key_rect(int map, int key, int w, int h, int pad, FlatUiRect* out);
// A list of rectangles to draw again: r added (rectangles that overlap or touch it merged with it). Returns the
// count; -1 when it would pass max (the caller draws the whole thing). An empty r changes nothing.
int flatui_rects_add(FlatUiRect* list, int n, int max, FlatUiRect r);

// ---- the flat presenter's timings ---------------------------------------------------------------------------------
// Native (lane flat-perf): where a frame's time goes, summed over the 5 s stats line: average and worst of each part
// in ms, and the loop's longest turn with how it was split
enum {
    FLATUI_T_EVENTS = 0,  // the window's events (the laser's newest rays read)
    FLATUI_T_REFRESH,     // the wait for the next refresh (the pacer's sleep)
    FLATUI_T_FENCE,       // the last frame's GPU work
    FLATUI_T_ACQUIRE,     // a swapchain image
    FLATUI_T_VIDEO,       // the newest picture taken and imported (or a software one uploaded)
    FLATUI_T_UI,          // the overlays: the worker's drawings landed, jobs handed over
    FLATUI_T_SUBMIT,      // recording and vkQueueSubmit
    FLATUI_T_PRESENT,     // vkQueuePresentKHR
    FLATUI_T_LOOP,        // the whole turn, top to top
    FLATUI_T_PARTS
};
typedef struct FlatUiTiming {
    double sum[FLATUI_T_PARTS], max[FLATUI_T_PARTS];
    unsigned n;                         // turns summed
    double worstLoop;                   // the longest turn, ms
    double worstParts[FLATUI_T_PARTS];  // ... and its parts
    int64_t worstAtMs;                  // ... when it ended (the caller's clock)
} FlatUiTiming;
// One turn's parts (ms) added; ended at nowMs
void flatui_timing_add(FlatUiTiming* t, const double parts[FLATUI_T_PARTS], int64_t nowMs);
// "events 0.10/0.52, refresh 6.21/11.03, ...; longest turn 25.3 ms (acquire 14.0, ...)", the parts named; empty with
// no turns. Clears t.
void flatui_timing_text(FlatUiTiming* t, char* out, size_t cap);

// ---- the overlays' copies -----------------------------------------------------------------------------------------
// The overlays go into the window's image as copies (no blending), so a rounded card's corners are left out: the
// rows of an RGBA picture (w x h) as rectangles of their drawn pixels (alpha above 0), runs of rows that have the
// same first and last drawn pixel in one. Returns how many (at most max; past it the rest are one rectangle each
// spanning the widest run). A row with nothing drawn has none.
typedef struct FlatUiSpan {
    int x, y, w, h;
} FlatUiSpan;
int flatui_spans(const uint8_t* rgba, int w, int h, FlatUiSpan* out, int max);

// ---- gamescope's mode for the flat window -------------------------------------------------------------------
// gamescope runs Steam's Xwayland (server 0, its display :0) and the games' (this app's, server 1): the games' X
// screen, which the fullscreen flat window fills, is the app's Steam Game Resolution unless the root property
// GAMESCOPE_XWAYLAND_MODE_CONTROL on server 0's root says otherwise: CARDINAL[4] = { server id, width, height, 1 }.
// The headset (2026-12-03): set on :0, server 1 took the size within 3 s, live; { 1, 1920, 1080, 0 } restored it.
// The value for the stream's size; 0 when the size can't be a mode (each side 320..16384, the server id >= 0)
int flatui_mode_value(long out[4], int serverId, int width, int height);
// The value that puts it back: what was there before (havePrev), else { server id, 1920, 1080, 0 }
void flatui_mode_restore_value(long out[4], int serverId, int havePrev, const long prev[4]);
// Of the X displays tried, the one that is gamescope's server 0 (ids[i] its GAMESCOPE_XWAYLAND_SERVER_ID, -1 none):
// its index, -1 when none is
int flatui_mode_control_display(const int* ids, int n);
// Native (1.4.0): the game screen for a stream of sw x sh inside gamescope's output ow x oh: the stream's shape at the
// largest size that fits the output unscaled (never larger than the stream), even sizes. A window that fills such a
// screen is shown by gamescope at scale 1, so SteamVR's panel takes its shape (no 16:9 backing). 0 for bad sizes.
int flatui_mode_fit(int sw, int sh, int ow, int oh, int* w, int* h);
// Native (1.4.0): gamescope's OpenVR backend turns the laser into a pointer as if the panel were its whole output
// (ow x oh): for a window of ww x wh shown at scale 1 inside it (the fitted screen above), the pointer lands
// (oh - wh) / 2 too low and (ow - ww) / 2 too far left. The window's pointer (x, y) moved back under the laser,
// clamped to the window. Nothing changes when the window fills the output.
void flatui_pointer_fix(int ww, int wh, int ow, int oh, int* x, int* y);
// 1 when a stream of sw x sh has the output's shape (within 1 %), so it keeps its own size (full detail) rather than
// being fitted
int flatui_mode_same_shape(int sw, int sh, int ow, int oh);

// Native (1.4.0): a typed character as the key a US keyboard presses for it. SteamVR's keyboard reaches the flat
// window as text; sent as text, Windows' sign-in screen and many games ignore it, so plain characters go as key
// presses (as a physical keyboard's do). 1 with *vk (Windows virtual key) and *shift (1 to hold Shift); 0 for a
// character with no key (send it as text). '\n' and '\r' are Enter, '\t' Tab, '\b' Backspace.
int flatui_char_key(unsigned char c, int* vk, int* shift);
