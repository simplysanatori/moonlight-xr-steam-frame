// CPU rasterisers for every panel of the headset UI. Each draws into an RGBA8
// premultiplied buffer of the pixel size the caller picked (a UiCanvas over
// it) and, if asked, reports the hit regions input code needs, in panel UV
// (0..1, origin top left, the same u/v xr_layout's tests take). No OpenXR, no
// Vulkan: the orchestrator uploads the buffers into quad swapchains.
//
// Sizes: every panel has a native size (ui_panel_native_size), the texture
// size upstream draws it at. Draw at any size with that aspect ratio: pixel
// quantities (radii, strokes, type sizes) scale with canvas width / native
// width; positions are the fractions from xr_shared.h / xr_layout.h, so hit
// regions do not depend on the size drawn at.
//
// What each panel maps to upstream is in docs/dev/reports/ui.md. GPLv3.
#ifndef UI_PANELS_H
#define UI_PANELS_H

#include <stdint.h>

#include "canvas.h"
#include "settings.h"
#include "text.h"
#include "ui_strings.h"
#include "xr_access.h"
#include "xr_eyecal.h"
#include "xr_radial.h"
#include "xr_cards.h"
#include "xr_hostkeys.h"
#include "xr_kana.h"
#include "xr_keys.h"
#include "xr_layout.h"
#include "xr_shared.h"
#include "xr_statsgraph.h"

typedef enum {
    UI_PANEL_COG = 0,      // settings panel (tab chosen in UiView.cog_tab)
    UI_PANEL_PICKER,       // environment picker
    UI_PANEL_KEYBOARD,     // keyboard, sheet and held modifiers in UiView
    UI_PANEL_BAR,          // the bar row under the picture, all buttons and the move pill
    UI_PANEL_BUTTON_ATLAS, // the 12 face cells of xr_layout's BTN_ cells in one strip
    UI_PANEL_EXIT,         // exit prompt (hover lit from UiView.hover)
    UI_PANEL_HINT,         // hand lock hint
    UI_PANEL_KOFI,         // Ko-fi sheet
    UI_PANEL_REPORT,       // report sheet (see UiReport)
    UI_PANEL_TOAST,        // notice (see ui_draw_toast)
    UI_PANEL_CLOCK,        // time and battery strip over the settings panel
    UI_PANEL_PC_LIST,      // native launcher: computers
    UI_PANEL_APP_LIST,     // native launcher: apps of one computer
    UI_PANEL_HOST,         // the Host sheet: quick actions, macros, Send keys (see UiView.host_*)
    UI_PANEL_FIRSTRUN,     // the first-run controls card (UiView.settings gamepad_toggle, pad.style)
    UI_PANEL_PADCARD,      // the gamepad card: a schematic of the pad in use, lit from UiView.pad
    UI_PANEL_STEREO_PICK,  // the 3D button's menu: the 3D sources and Off (UI_HIT_CELL, a = COG_ROW3D_SOURCE)
    UI_PANEL_COUNT
} UiPanelId;

void ui_panel_native_size(UiPanelId id, int* w, int* h);
const char* ui_panel_name(UiPanelId id);

// One RGBA8 atlas holding every panel at its native size, so the whole UI is
// one swapchain (the SteamVR cap is 16 a session). A quad shows a panel
// through its XrSwapchainSubImage.imageRect. Draw a panel into its slot with
// ui_cv_sub (canvas.h); upload only the rectangles that changed.
#define UI_ATLAS_W 2048
#define UI_ATLAS_H 4096
typedef struct { int x, y, w, h; } UiRectPx;
UiRectPx ui_atlas_rect(UiPanelId id);

// ---- hit regions --------------------------------------------------------------------------
typedef enum {
    UI_HIT_NONE = 0,
    UI_HIT_TAB,         // a = COG_TAB_*; the tab bar slot
    UI_HIT_TRACK_DOWN,  // a = row (face-specific, see docs/dev/reports/ui.md); the step-down button at the track's left end
    UI_HIT_TRACK_RUN,   // a = row; the run between the buttons, a press jumps the thumb (cogRunPlace(u))
    UI_HIT_TRACK_UP,    // a = row
    UI_HIT_CELL,        // a = row, b = cell index within the row
    UI_HIT_BUTTON,      // a = UiButton
    UI_HIT_KEY,         // a = key index (row-major), b = key code (see xr_shared.h KB_CODE_*)
    UI_HIT_ENV_TILE,    // a = ENV_CELL_*
    UI_HIT_BAR_BUTTON,  // a = BAR_SLOT_*
    UI_HIT_BAR_MOVE,    // the move pill
    UI_HIT_LIST_ITEM,   // a = index into the whole list, b = 0
    UI_HIT_FIELD,       // report sheet: a = REPORT_ZONE_*
    UI_HIT_HOST_CELL    // Host sheet: a = cell (xr_hostkeys.h), b = XR_HOST_CELL_ kind
} UiHitKind;

typedef enum {
    UI_BTN_RESET = 1,        // Screen, Room, Display and 3D tabs
    UI_BTN_KOFI,             // About tab
    UI_BTN_REPORT,           // About tab
    UI_BTN_EXIT_CONFIRM,     // exit prompt (EXIT_ZONE_EXIT)
    UI_BTN_EXIT_CANCEL,      // exit prompt (EXIT_ZONE_CANCEL)
    UI_BTN_EXIT_DISCONNECT,  // exit prompt during a stream (EXIT_ZONE_DISCONNECT)
    UI_BTN_EXIT_FLAT,        // native (lane flatvr-140): its Switch to Flat (EXIT_ZONE_FLAT)
    UI_BTN_HINT_OK,          // hint (HINT_ZONE_OK)
    UI_BTN_HINT_NEVER,       // hint (HINT_ZONE_NEVER)
    UI_BTN_KOFI_CLOSE,       // Ko-fi sheet, "Not now" (KOFI_ZONE_CLOSE)
    UI_BTN_REPORT_CANCEL,    // report sheet (REPORT_ZONE_CANCEL)
    UI_BTN_REPORT_SEND,      // report sheet (REPORT_ZONE_SEND)
    UI_BTN_LIST_ADD,         // PC list: add a PC by address
    UI_BTN_LIST_PAGE_UP,
    UI_BTN_LIST_PAGE_DOWN,
    UI_BTN_LIST_BACK,        // app list: back to the PC list
    UI_BTN_KB_LAYOUT,        // Compact keyboard: the chip that flips to the Full one (needs UiView.kb_chip)
    UI_BTN_HOST_CLOSE,       // Host sheet (XR_HOST_ZONE_CLOSE)
    UI_BTN_HOST_CONFIRM,     // Host sheet's confirmation: send (XR_HOST_ZONE_CONFIRM_SEND)
    UI_BTN_HOST_CANCEL,      // Host sheet's confirmation: cancel (XR_HOST_ZONE_CONFIRM_CANCEL)
    UI_BTN_KOFI_OPEN,        // Ko-fi sheet, "Open page" (KOFI_ZONE_OPEN)
    UI_BTN_HOST_PAGE,        // Host sheet: the header button between its pages (XR_HOST_ZONE_PAGE)
    UI_BTN_FEATURE,          // About tab: Suggest a Feature (lane sentry-reports, 1.4.0)
    UI_BTN_REPORT_QUEUE,     // About tab: Send Saved Reports, while reports wait
    UI_BTN_HOST_MACROS       // Host sheet: a page of macros, b which (XR_HOST_ZONE_MACROS and up; lane pckeys-160)
} UiButton;

typedef struct {
    int kind;                 // UiHitKind
    int a, b;
    float u0, v0, u1, v1;     // panel UV, [u0,u1] x [v0,v1]
    int enabled;              // 0 for a greyed row (draw dim; input should ignore it)
} UiHit;

#define UI_MAX_HITS 192
typedef struct {
    UiHit hit[UI_MAX_HITS];
    int count;
} UiHits;

void ui_hits_clear(UiHits* h);
// Index of the last hit containing (u,v), or -1 (later entries sit on top)
int ui_hits_at(const UiHits* h, float u, float v);
// Index of the first hit of this kind/a/b (b<0 matches any b), or -1
int ui_hits_find(const UiHits* h, int kind, int a, int b);

// ---- the view a panel is drawn from -----------------------------------------------------------
typedef struct {
    int kind, a, b;           // UiHit fields; kind UI_HIT_NONE means nothing hovered
} UiHover;

typedef struct {
    const Settings* settings;
    SessionToggles session;      // head aim / pad / ray / 3D for the session (session_from_settings)
    int cog_tab;                 // COG_TAB_*
    int room_env;                // ENV_ID_* of the room up (4, 5, 6), or -1 for no room
    int curve_ok;                // 1 if the curve row can act (a layer or mesh that curves)
    int stereo_ok;               // 1 if the 3D rows are live (a depth source is on)
    int env_selected;            // ENV_CELL_* ringed on the picker, or -1
    int bar_show_aim;            // head aim button on the bar (screen head locked, outside a room)
    int bar_show_stereo;         // 3D button on the bar (3D mode not off)
    int bar_show_here;           // native (lane bar-glare): Bring here on the bar (screen in the world, outside a room)
    int stereo_source;           // native (PLAN 4.3): the 3D source in force, STEREO_SOURCE_*
    UiHover hover;
    int kb_sheet;                // KB_STATE_*
    int kb_mods;                 // KB_MOD_* lit
    // Native: the Full keyboard (xr_kbfull.h). kb_layout is KB_LAYOUT_*; the
    // KBF_ masks are the modifiers lit for the next key and those locked;
    // kb_caps is Caps Lock. kb_chip draws and hit-tests the Compact
    // keyboard's "Full" chip (off by default so the Compact panel is
    // exactly the upstream one).
    int kb_layout;
    int kb_map;                  // KB_MAP_*: what the keys say (xr_kbfull.h)
    int kb_oneshot, kb_locked;
    int kb_caps;
    int kb_chip;
    // Native: "Send keys" is waiting for a combo (kb_chord), with the KBF_
    // modifiers lit so far, which the space bar says
    int kb_chord;
    int kb_chord_mods;
    // Native (1.6.0): the letter whose accented forms the Compact keyboard's number
    // row shows (0 none), and the key the first of them is on (xr_kbhold.h)
    int kb_accent, kb_accent_first;
    // Native: the Host sheet (UI_PANEL_HOST). host_macros is how many of the
    // user's macros there are (names in host_macro, at most XR_HOST_MACRO_SLOTS
    // shown); host_confirm is the cell waiting for a yes, or -1 for none
    int host_macros;
    char host_macro[XR_HOST_MACRO_SLOTS][XR_MACRO_NAME];
    int host_confirm;
    char host_confirm_label[XR_HOST_CMD_NAME];
    // Native (lane wave4-apollo): the Host sheet's PC page. host_page is XR_HOST_PAGE_*; host_info what
    // the host offers (the commands' names are its cells); host_confirm_cmd says the question is about
    // a command (Run) and not keys (Send). kb_compose: "Send text to PC" has the keyboard, and
    // kb_compose_text is the end of what is typed, for the space bar
    int host_page;
    XrHostInfo host_info;
    int host_confirm_cmd;
    int host_wrist;   // native (lane deck-160): drawn for a wrist: no Close, and what the keys do larger
    // Native (lane pckeys-160): host_macros are those of the page showing (host_macro_page), host_macro_all all
    // there are; host_chosen is the macro picked on the page that edits them (of all of them), or -1. There
    // host_confirm_cmd is 2 (Remove). kb_compose 2 and kb_chord 2 say it is for a macro's name and keys
    int host_macro_all, host_macro_page;
    int host_chosen;
    // Native (1.6.0): of the macros showing, a bit for each one that is held for as long as its cell is pressed;
    // the cell of the one held now (0 none); and of the one picked, whether it can be held and whether it is
    unsigned host_holds;
    int host_held;
    int host_can_hold, host_is_hold;
    // Native (1.6.0): the app being streamed ("": none that can have macros of its own) and how many it has, on the page
    // XR_HOST_MACRO_PAGE_APP
    char host_app[96];
    int host_macro_app;
    int kb_compose;
    char kb_compose_text[64];
    KanaView kana;               // native (1.6.0): the Japanese layout (kana.on), as its keys are (xr_kana.h)
    const char* version;         // About tab ("0.1.0"), NULL for none
    const char* commit;          // may be NULL
    const char* log_path;        // shown shortened; NULL means the log is off
    int gun;                     // native (1.3.4): the light gun sets the pointer's rows (xr_lightgun.h)
    int steam_kb_why;            // native (lane steamkb-160): COG_LIVE, or why the Keyboard row is greyed (COG_DEAD_)
    int passwin_why;             // native (lane pass-160): the same for the Passthrough window row
    int cpu_all_already;         // native (1.4.0): the session gave every CPU, Use all CPU cores is hidden
    // Native (M4): the 3D tab's reason when stereo_ok is 0 (NULL: upstream's "3D is off in
    // settings"); picker tiles at or past env_live_cells drawn dimmed, "Later".
    const char* stereo_reason;
    int env_live_cells;
    // The exit prompt's question (NULL: upstream's "Exit the stream?"); the
    // native launcher asks "Quit Moonlight XR for Frame?" while no stream is up
    const char* exit_question;
    // Native: 1 draws the prompt as Quit app / Disconnect / Cancel (a stream is
    // up), 0 as Exit / Cancel
    int exit_disconnect;
    // Native (lane streaming-160): above 0 the prompt is the lower bitrate offer at this many Mb/s: Try / Close
    int lower_mbps;
    // Native (1.3.3): what the hint sheet says, HINT_KIND_HANDS (1.3.4: or a
    // passthrough question, HINT_KIND_PT_CONTROLLERS or HINT_KIND_PT_GLOW)
    int hint_kind;
    // Native (1.3.4): what passthrough holds back now, before its sheet's I Understand: UI_PT_HIDES_*.
    // Show controllers is drawn greyed ("off in passthrough") and still takes a press (it opens the
    // sheet); the glow's row shows Off.
    unsigned pt_hides;
#define UI_PT_HIDES_CONTROLLERS 1u
#define UI_PT_HIDES_GLOW 2u
    // Native (lane wave3-cards): the pad in use as the pad card draws it, and what the first-run
    // card words its gamepad lines for (pad.style; Xbox until a pad has been used)
    PadLive pad;
    // Native (lane a11y-tab): what the Accessibility tab's eye tracking line says (ACCESS_EYES_*,
    // xr_access.h), which also decides whether its pointer row has the Eyes cell
    int access_eyes;
    // Native (lane a11y-2): the Accessibility tab's row under the pointer (COG_ACCESS_ROW_*), whose
    // one-line description the tab's footer shows, or -1
    int access_row;
    // Native (lane eye-calibration): how this session's last eye calibration ended (EYECAL_OK or
    // EYECAL_FAIL_*, xr_eyecal.h), -1 for none (the row then says what config.ini holds); and the
    // calibration's own face, which the cog's panel shows while a run is up: the dot's number in
    // the run (1 to EYECAL_DOTS), 0 for the tabs
    int access_cal;
    int eyecal_step;
    // Native (lane sentry-reports): the build can send reports (the About tab says so under its button);
    // 1.4.0: reports kept for Send Saved Reports, and a crash report waits with its offer muted (a badge)
    int report_can_send;
    int report_queued;
    int report_badge;
    // Native (1.4.0): the flat window's keyboard (ui_draw_flat_keyboard): the Full keyboard's layout key reads Hide
    int kb_hide_key;
    // and it is drawn see-through, to be blended over the stream
    int kb_see_through;
} UiView;

// Fills the view's defaults from settings (session toggles included)
void ui_view_init(UiView* v, const Settings* s);

// Draws a panel that needs only the view. hits may be NULL. The canvas should
// be cleared (ui_cv_clear) first; the panels paint onto transparent.
void ui_draw_panel(UiPanelId id, UiCanvas* cv, const UiView* v, UiHits* hits);

// ---- panels with their own data -------------------------------------------------------------------
typedef struct {
    const char* note;
    int focus;                   // REPORT_ZONE_NOTE / 0
    int hover;                   // REPORT_ZONE_*
    int can_send;
    // Native (lane sentry-reports). Zero for all of them is the sheet as it was: Report a Problem with
    // Cancel, Save and Save and zip (and the two tabs over it).
    int kind;                    // REPORT_KIND_*
    int face;                    // REPORT_FACE_*
    int remote;                  // the build can send: Send and See What's Sent
    int can_upload;              // Send takes a press (a note, or a Crash)
    const char* headline;        // a Crash: what happened ("Moonlight XR Crashed")
    const char* preview;         // REPORT_FACE_PREVIEW: what is sent, wrapped and shown a page at a time
    int page;                    // which page (wraps)
    int log_lines, vrtiming_lines;   // the preview's line saying what else goes (0, 0: nothing)
    const char* log_name;
    // Native (lane sentry-reports, 1.4.0)
    const char* hint;            // a Crash: what to do now, under the headline ("Crashed 3 times since ..." after it)
    int chip;                    // the chip chosen in the kind's row (1 and up), 0 for none (reportChips)
    int note_max;                // Suggest a Feature: the most characters (the count shows under the field), 0: none
} UiReport;
void ui_draw_report(UiCanvas* cv, const UiReport* r, UiHits* hits);

// A line, and a quieter one under it when more is not empty; a path is cut
// from the middle when it does not fit, anything else from the end.
void ui_draw_toast(UiCanvas* cv, const char* text, const char* more, int more_is_path);
// Native (1.3.3): draws the toast as ui_draw_toast does and returns 1 when any of its text had to
// be cut with an ellipsis (tests/ui/test_toasts.c checks every notice against it)
int ui_toast_cut(UiCanvas* cv, const char* text, const char* more);
void ui_draw_clock(UiCanvas* cv, const char* line);
// Native (lane wave3-hud): the clock strip with the headset battery (percent 0..100, -1 for none; charging draws
// a bolt on it) and the slow connection pill
typedef struct {
    const char* time;
    int battery;
    int charging;
    int slow;
    const char* played;   // native (lane wristglance-160): on the wrist glance, how long the stream has been played
} UiClock;
void ui_draw_clock_strip(UiCanvas* cv, const UiClock* c);

typedef enum { UI_PC_OFFLINE = 0, UI_PC_ONLINE = 1, UI_PC_REFRESHING = 2 } UiPcState;
typedef struct {
    char name[64];
    int state;                   // UiPcState
    int paired;
    int game_running;            // a session is running on it
} UiPcItem;
#define UI_LIST_ROWS 5
typedef struct {
    const UiPcItem* items;
    int count;
    int page;                    // 0-based page of UI_LIST_ROWS
    int selected;                // item index with the focus ring, or -1
    UiHover hover;
} UiPcList;
void ui_draw_pc_list(UiCanvas* cv, const UiPcList* l, UiHits* hits);

typedef struct {
    char name[96];
    int running;                 // this app is the running session
} UiAppItem;
typedef struct {
    const char* pc_name;         // title
    const UiAppItem* items;
    int count;
    int page;
    int selected;
    int loading;                 // show "Refreshing apps…"
    int failed;                  // show "Failed to get app list"
    UiHover hover;
} UiAppList;
void ui_draw_app_list(UiCanvas* cv, const UiAppList* l, UiHits* hits);

// What a pad of this style (PADSTYLE_*) calls its Start button: Menu, Options, + or Start
const char* ui_pad_start_name(int style);
// And its Back button: View, Create, - or Back
const char* ui_pad_back_name(int style);

// ---- the flat window's overlays (native 1.4.0) ----------------------------------------------------------------
// The Quick Menu's card, the keyboard and the stats, drawn at the flat window's own pixel size (ui/panel_flat.c).
// They are copied over the picture, not blended: what is not drawn (alpha 0) is left out of the copy.
enum {
    UI_FLAT_ICON_NONE = 0, UI_FLAT_ICON_DISCONNECT, UI_FLAT_ICON_QUIT, UI_FLAT_ICON_VR, UI_FLAT_ICON_KEYBOARD,
    UI_FLAT_ICON_KEYS, UI_FLAT_ICON_CLIPBOARD, UI_FLAT_ICON_COMMANDS, UI_FLAT_ICON_STATS, UI_FLAT_ICON_BACK,
    UI_FLAT_ICON_SEND, UI_FLAT_ICON_PICTURE
};
#define UI_FLAT_MENU_ROWS 16
#define UI_FLAT_MENU_NOTCHES 12
typedef struct {
    const char* title;
    int rows;
    const char* label[UI_FLAT_MENU_ROWS];
    const char* value[UI_FLAT_MENU_ROWS];  // a choice at the row's right end (Stats), NULL for none
    int icon[UI_FLAT_MENU_ROWS];           // UI_FLAT_ICON_*
    int dim[UI_FLAT_MENU_ROWS];            // the PC can't do it now (a press says why)
    int sel, hover;                        // the chosen row (pad, keys) and the one under the pointer, -1 none
    float scale;                           // the card's layout (flat_ui.h FlatUiMenuLayout)
    int titleH, rowH;
    // Native (lane qmpic): the Picture page's track rows (hasTrack): the thumb's place (0..1), the tick at
    // the picture as streamed (-1 none) and the notches, the value beside it in value[] (no pill); the track between
    // trackX0 and trackX1 (card pixels, flatui_menu_track_span). seeThrough: the sheet at about half, blended over the
    // picture like the stats (not copied).
    int hasTrack[UI_FLAT_MENU_ROWS];
    float track[UI_FLAT_MENU_ROWS];
    float mark[UI_FLAT_MENU_ROWS];
    float notch[UI_FLAT_MENU_ROWS][UI_FLAT_MENU_NOTCHES];
    int notches[UI_FLAT_MENU_ROWS];
    float trackX0, trackX1;
    int seeThrough;
} UiFlatMenu;
// The card over the whole canvas (the card's size)
void ui_draw_flat_menu(UiCanvas* cv, const UiFlatMenu* m);
// The headset's Full keyboard (v: kb_map, kb_oneshot, kb_locked, kb_caps, kb_hide_key, kb_compose, hover) over the
// whole canvas, wider than its own shape: its keys stretch sideways, its type and corners follow the height
void ui_draw_flat_keyboard(UiCanvas* cv, const UiView* v);
// The stats lines (split by '\n') in a dark box at the canvas's top left, type scaled by scale (720 px tall is
// 1); the box's size in *w, *h. The box is see-through (UI_FLAT_STATS_SHEET, premultiplied), the text opaque with a
// shadow: it is blended over the picture
#define UI_FLAT_STATS_SHEET 0x80141416u
void ui_draw_flat_stats(UiCanvas* cv, const char* text, float scale, int* w, int* h);
// Native (lane qmpic): the headset's Picture tab's readouts (ui/panel_cog.c), for the flat window's Picture page: a
// grade row's units ("+5", "110%", "1.20"), HDR's (s: "Auto" or "200 nits", "+10", "95%"; row COG_PICTURE_ROW_HDR_*)
// and an option row's cell name (COG_OPTION_*, cell)
void ui_picture_value_text(int row, int units, char* out, size_t cap);
void ui_hdr_value_text(const Settings* s, int row, char* out, size_t cap);
const char* ui_cog_option_text(int option, int cell);

// ---- helpers for the orchestrator -----------------------------------------------------------------------
// Keyboard layout, shared by every sheet: how many keys, each key's rectangle
// in panel UV, and the code and label on a sheet (NULL label: a blank, no key).
int ui_kb_key_count(void);
void ui_kb_key_rect(int index, float rect[4]);
int ui_kb_key_code(int sheet, int index);
const char* ui_kb_key_label(int sheet, int index);   // English label or the character
// The same on a key map (KB_MAP_*); the two above are QWERTY's
int ui_kb_map_key_code(int map, int sheet, int index);
const char* ui_kb_map_key_label(int map, int sheet, int index);
// Native (1.6.0, [vr] type_text): the character that the key with this code says on that map, or 0: a word, a space, and
// everything on the maps an input method on the PC reads (Korean, Japanese)
int ui_kb_map_code_char(int map, int code);
// What the app does once at start for the Korean key map: the shared font (text.h
// ui_font_default) gets the system's Noto Sans CJK for the jamo unless it has them, and
// kbfSetHangulFont is told. Returns 1 with them, 0 without; msg gets a line for the log.
int ui_kb_hangul_start(char* msg, size_t cap);
// The same for the Japanese one, from the font's Japanese face: kanaSetFont is told
int ui_kb_japanese_start(char* msg, size_t cap);
// The Compact keyboard's chip (in the half key of room beside the home row)
void ui_kb_layout_chip_rect(float rect[4]);

// The settings panel's tabs and rows are xr_layout.h's table (cogRowOf); these
// answer the questions the panel has of the settings.
// What the view says of the rows (the session's side is xr_ui.c cogStateOf), and whether one is live
CogState ui_cog_state(const UiView* v);
int ui_cog_row_live(const UiView* v, int tab, int row);
// The cell an option's row rings (settings_option_cell), but the Glow row's in a room is the room's own
// glow (xr_ui.c cogOptionValue, roomGlowOn)
int ui_cog_option_cell(const UiView* v, int option);
// Native (lane a11y-tab, a11y-2): the cells an Accessibility row has, and whether one takes a press
// (the pointer row's Eyes is dimmed where the runtime has no eye gaze, xr_access.h accessEyesCellLive)
int ui_cog_access_cells(const UiView* v, int row);
int ui_cog_access_cell_live(const UiView* v, int row, int cell);

// Preset separations (units of the track) for the 3D tab, in cell order
void ui_presets_for(const Settings* s, int presets[COG_PRESET_CELLS]);

// Where assets (room thumbnails, settings icon) are read from;
// defaults to $MLXR_ASSETS_DIR, then the compiled-in assets directory. Frees
// anything cached.
void ui_panels_set_assets_dir(const char* dir);
void ui_panels_shutdown(void);

// ---- the Graphs stats (native, lane stats-view; panel_stats.c) -------------------------------------------------
// The frame graph is a strip of the drawing, y and height in its pixels, that can be drawn alone
#define UI_STATS_STRIP_Y 34
#define UI_STATS_STRIP_H 72
// All of it, for a cleared canvas 416 wide and 400 high. The height it used, 0 for nothing to show yet.
int ui_draw_stats_graphs(UiCanvas* cv, UiFont* font, const StatsGraph* g);
// The strip alone, a canvas 416 x UI_STATS_STRIP_H
void ui_draw_stats_strip(UiCanvas* cv, const StatsGraph* g);
// Native (lane diag-160): with g->keys the drawing ends in a row of keys (diagKeyRect), DIAG_KEY_H high and this
// far above its bottom
#define UI_STATS_KEYS_PAD 6
// The streams before in place of the graphs, the newest first, over the same row
int ui_draw_stats_history(UiCanvas* cv, UiFont* font, const DiagStream* streams, int n, int keys);

#endif
