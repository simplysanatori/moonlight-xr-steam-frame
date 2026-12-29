// Moonlight XR Native (lane flatvr-140): the flat presenter, part of xr_session.c (it shares the device of the run,
// the Video source side, the release and notice mailbox and the quit/switch flags). Included at its end. GPLv3.
//
// The stream's picture fitted in the window (letterboxed: the window can be any shape, the picture keeps its own),
// the toasts, the stats, and the Quick Menu modelled on Artemis's (ClassicOldSong/moonlight-android GameMenu.java,
// only what makes sense for the Frame): Disconnect, Quit App, Switch to VR, Keyboard, PC Keys, Clipboard and Server
// Commands (Apollo only), Picture (native, lane qmpic: the headset's Picture tab's grade, Sharpen and HDR's tracks,
// blended over the undimmed picture), Stats; a card over the dimmed picture drawn at the window's own pixel size with
// the headset's colours and the bar's button faces. Native (1.4.0): nothing is drawn over the picture until it is asked
// for: Moonlight's own Start+Select+L1+R1 opens the menu with Disconnect chosen, and the chord again while it is open
// disconnects at once (in VR the chord still disconnects at once). Keyboard puts the headset's Full keyboard over the
// lower part of the window (the picture stays as it is above it): its keys go to the PC as real key presses, its
// modifiers latch as the headset's do. SteamVR's own keyboard types into the window too (its keys and text go to the
// PC). The menu's rules are in ui/flat_ui.c, its drawing in ui/panel_flat.c. No rooms, 3D or glow.

#include <SDL.h>
#include <errno.h>
#include <sys/prctl.h>
#include <time.h>

#include "../input/gamepads.h"
#include "../input/gamepads_sdl.h"
#include "../ui/canvas.h"
#include "../ui/flat_ui.h"
#include "../ui/panels.h"
#include "../ui/text.h"
#include "flat_mode.h"
#include "flat_click.h"
#include "flat_laser.h"
#include "flat_padkb.h"
#include "flat_window.h"
#include "xr_pad_bridge.h"

_Static_assert(SDL_CONTROLLER_BUTTON_DPAD_LEFT == FLATUI_BTN_LEFT && SDL_CONTROLLER_BUTTON_DPAD_RIGHT == FLATUI_BTN_RIGHT,
               "ui/flat_ui.h's D-pad sideways buttons are SDL's");

#define FLAT_TOAST_MS 4000
enum { FLAT_R_TOAST = 0, FLAT_R_MENU, FLAT_R_KB, FLAT_R_STATS, FLAT_REGIONS };
#define FLAT_DIM 0.35f          // the picture under the Quick Menu
#define FLAT_FIRST_PRESENTS 30  // drawn on every refresh whatever changed, past the one that makes the window opaque: after
                                // VR it is mapped already, so no event of its own asks for another
#define FLAT_SPANS 160          // copies a region may take (a rounded card's corners left out)
#define FLAT_KB_RECTS 4         // the keyboard's parts drawn again at a time (more: all of it)

// Approved text
#define FLAT_TXT_QUICK_TITLE "Quick Menu"
#define FLAT_TXT_PCKEYS_TITLE "PC Keys"
#define FLAT_TXT_VR "Switch to VR"
// PROPOSED text (1.4.0, the owner approves it before release); the rest are the headset's own strings
#define FLAT_TXT_KEYBOARD "Keyboard"
#define FLAT_TXT_CLIPBOARD "Clipboard"
#define FLAT_TXT_COMMANDS "Server Commands"
#define FLAT_TXT_SEND "Send to PC"

// The PC Keys page: Artemis's "Send special keys" (GameMenu.java showSpecialKeysMenu), as Windows virtual keys
// and Moonlight's modifier bits (1 Shift, 2 Ctrl, 4 Alt, 8 Win)
typedef struct FlatKey {
    const char* label;
    int vk, mods;
} FlatKey;
static const FlatKey kFlatKeys[] = {
    { "Esc", 0x1B, 0 },          { "Win", 0x5B, 0 },        { "Alt+Enter", 0x0D, 4 }, { "Alt+F4", 0x73, 4 },
    { "Alt+Tab", 0x09, 4 },      { "Win+D", 0x44, 8 },      { "Win+G", 0x47, 8 },     { "F11", 0x7A, 0 },
    { "Ctrl+Shift+Esc", 0x1B, 3 },
    // native (1.4.0), PROPOSED labels
    { "Ctrl+Alt+Tab", 0x09, 6 }, { "Shift+Tab", 0x09, 1 }, { "Win+Shift+Left", 0x25, 9 }, { "Ctrl+V", 0x56, 2 },
    { "Back", 0, 0 },
};
#define FLAT_KEYS ((int)(sizeof(kFlatKeys) / sizeof(kFlatKeys[0])))
_Static_assert(FLAT_KEYS + 1 <= UI_FLAT_MENU_ROWS, "the PC Keys page fits the card");

typedef struct FlatRegion {
    int on;
    int x, y, w, h;             // in the swapchain image
    uint8_t* px;                // RGBA, w*h: the staging buffer's room for it
    VkDeviceSize off;           // in the staging buffer
    int dirty;                  // what it shows changed: a drawing is asked of the worker
    int valid;                  // the worker's drawing of this layout landed in px
    FlatUiSpan spans[FLAT_SPANS]; // what of it is drawn, copied
    int nSpans;
    // Native (lane flat-perf): the keyboard's parts that landed this frame, for its image (upFull: all of it)
    int nUp, upFull;
    FlatUiRect up[FLAT_KB_RECTS];
    int blend;                  // native (lane qmpic): the drawing that landed is blended (RGBA), not copied
} FlatRegion;

// Native (lane flat-perf): the keyboard as last asked of the worker; a drawing differing only in the key under the
// pointer (or the pad) draws again only that key and the one before it
typedef struct FlatKbSig {
    int map, oneshot, locked, caps, compose;
    char composeText[64];
} FlatKbSig;

// Native (1.4.0): an overlay blended over the picture (premultiplied, drawn by the panel pass): its pixels go up from
// the staging buffer into an image of its own
typedef struct FlatOvImg {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    int w, h;
    VkImageLayout layout;
} FlatOvImg;

typedef struct FlatUi {
    UiFont* font;
    float toastScale;           // window height / 720
    char toast[160];
    int64_t toastUntilMs;
    FlatUiMenu menu;            // ui/flat_ui.h: the page, its row, the pad's and the keys' rules
    int chordSeen;              // Start+Select+L1+R1 held at the last look (logged as it comes)
    FlatUiMenuLayout ml;        // the card for the page now shown
    VkExtent2D ext;
    int hover;                  // the row under the pointer, -1 none
    FlatRegion r[FLAT_REGIONS];
    VkBuffer staging;
    VkDeviceMemory stagingMem;
    uint8_t* stagingPtr;
    VkDeviceSize stagingSize;
    // Native (1.4.0): the keyboard and the stats box are blended over the stream (it shows through): their pixels go
    // up into images of their own, which the panel pass draws over the picture
    FlatOvImg kbI, statsI;
    // Native (lane qmpic): the Picture page's card, blended too (its image as big as the biggest card)
    FlatOvImg menuI;
    // Native (lane qmpic): the Picture page: the picture shown is HDR (its three rows), the track the pointer drags
    // (-1 none), the settings to write (when, 0 none), what the picture was last drawn with (for the log) and what
    // HDR's look was last handed to the importer
    int picHdr;
    int picDrag;
    int64_t picSaveAtMs;
    FlatUiPicture picDrawn;
    int picDrawnSet;
    int hdrPushed[3], hdrPushedSet;
    // The window's keys held on the PC (Windows virtual keys), let go when the menu opens and when Flat ends
    uint8_t keyHeld[32];
    const XrAppConfig* cfg;
    // Native (1.4.0): what the PC streaming offers (the headset's Host sheet's), and the commands page
    XrHostInfo host;
    unsigned hostSeen;
    // The keyboard: the headset's Full keyboard's rules, the key the pad (or the pointer) is on, the one the
    // pointer holds down, the modifiers the PC was last told; "Send to PC" types into a field instead
    FlatUiKbLayout kl;
    KbFull kb;
    int kbFocus;
    int kbMouseHeld;
    int kbModsSent;
    int kbDrawn;                // the modifiers and Caps the keyboard was last drawn with
    // Native (lane flat-perf): the layout's generation (a drawing of another one never lands), the keyboard as
    // last asked of the worker
    unsigned gen;
    unsigned kbAskedGen;
    int kbAskedFocus;
    FlatKbSig kbAskedSig;
    VkFormat format;
    int hideArmed;              // Hide went down: it hides as it comes up (the pad's A never reaches the PC)
    int composeEndArmed;        // Enter or Esc went down in "Send to PC": it acts as it comes up
    XrHostCompose compose;
    unsigned pcButtons;         // the pointer's buttons the PC got down (each gets its up, wherever it comes)
    // The stats: the text shown, when it is made again, the stream's totals a second ago
    char statsText[1024];
    int64_t statsNextMs, statsAtMs;
    uint64_t pictures, presents, statsPictures, statsPresents;
    MlxrHudCum hudPrev;
    MlxrSlowConn slow;
    int refreshHz;
    int picW, picH;             // the picture's size now (config.ini's screen widths are written at it)
    // Native (1.4.0, lane flat-click): the click assist for the PC's mouse (xr/flat_click.h; MLXR_FLAT_CLICK_ASSIST=0
    // off), and how many presses it has logged
    FlatClick click;
    int clickAssist;
    unsigned clickLogged;
} FlatUi;

static void flatKeySend(FlatUi* u, int vk, int down, int mods) {
    vk &= 0xff;
    if (down) u->keyHeld[vk / 8] |= (uint8_t)(1u << (vk % 8));
    else u->keyHeld[vk / 8] &= (uint8_t)~(1u << (vk % 8));
    if (u->cfg && u->cfg->hooks.flatKey) u->cfg->hooks.flatKey(u->cfg->hooks.user, vk, down, mods);
}

static void flatKeysRelease(FlatUi* u) {
    for (int vk = 0; vk < 256; vk++)
        if (u->keyHeld[vk / 8] & (1u << (vk % 8))) flatKeySend(u, vk, 0, 0);
}

static int64_t flatNowMs(void) { return nowNs() / 1000000; }

static int flatKbMap(const FlatUi* u) {
    int m = u->cfg && u->cfg->settings ? u->cfg->settings->keyboard_keymap : KB_MAP_QWERTY;
    if (m == KB_MAP_KOREAN && u->compose.active) return KB_MAP_QWERTY;   // "Send to PC" takes no jamo: no input method here
    return m >= 0 && m < KB_MAP_COUNT ? m : KB_MAP_QWERTY;
}

static int flatHasCommands(const FlatUi* u) { return u->host.cmdWhy == XR_HOSTINFO_OK && u->host.cmdCount > 0; }

// The Server Commands page's rows: the commands and Back, or the line saying why there are none and Back
static int flatCommandRows(const FlatUi* u) {
    int n = u->host.cmdCount > XR_HOST_CMD_SLOTS ? XR_HOST_CMD_SLOTS : u->host.cmdCount;
    return flatHasCommands(u) ? n + 1 : 2;
}

static const char* flatStatsValue(const FlatUi* u) {
    const Settings* s = u->cfg ? u->cfg->settings : NULL;
    int c = s ? flatui_stats_choice(s->stats, s->stats_style) : 0;
    static const UiStr V[4] = { UIS_OFF, UIS_STATS_FULL, UIS_STATS_COMPACT, UIS_STATS_MINIMAL };
    return ui_str(V[c]);
}

// Native (lane qmpic): the picture shown is HDR (PQ or HLG): the stream's colour as the session knows it, or the
// test override hwColour takes (MLXR_VIDEO_COLOUR=<bits>)
static int flatHdrShown(void) {
    uint32_t c = mlxr_vkimp_stream_colour(NULL);
    const char* o = getenv("MLXR_VIDEO_COLOUR");
    if (o && *o) c = (uint32_t)strtoul(o, NULL, 0);
    return (c & (MLXR_COLOUR_PQ | MLXR_COLOUR_HLG)) != 0;
}

// Native (lane qmpic): what the picture is drawn with, from the settings the Picture page and the headset share;
// logged when it changes
static void flatPicture(FlatUi* u, const XrAppConfig* cfg, FlatUiPicture* pic) {
    flatui_picture_of(cfg->settings, pic);
    if (!u->picDrawnSet || memcmp(pic, &u->picDrawn, sizeof(*pic)) != 0) {
        LOGEV("flat: picture drawn with grade %s (offset %.3f, contrast %.3f, exponent %.3f, saturation %.3f), sharpen %d",
              pic->gradeOn ? "on" : "off", pic->grade[0], pic->grade[1], pic->grade[2], pic->grade[3], pic->sharpen);
        u->picDrawn = *pic;
        u->picDrawnSet = 1;
    }
}

// Native (lane qmpic): HDR's look (HDR brightness, black level, HDR saturation) handed to the importer, which every
// HDR frame reads (hwVideoOf), whenever the settings differ from what it has: a run started in Flat never ran VR's
// settings, and the Picture page changes them
static void flatHdrPush(FlatUi* u, const XrAppConfig* cfg) {
    FlatUiPicture pic;
    flatui_picture_of(cfg->settings, &pic);
    int now[3] = { pic.hdrWhite, pic.hdrBlack, pic.hdrSaturation };
    if (u->hdrPushedSet && memcmp(now, u->hdrPushed, sizeof(now)) == 0) return;
    mlxr_vkimp_set_hdr_white((float)pic.hdrWhite);
    mlxr_vkimp_set_hdr_look(pic.hdrBlack, pic.hdrSaturation);
    memcpy(u->hdrPushed, now, sizeof(now));
    u->hdrPushedSet = 1;
    LOGEV("flat: HDR look to the importer: brightness %d nits (0 Auto), black level %d, saturation %d%%", now[0], now[1],
          now[2]);
}

// The card of the page now shown, as ui_draw_flat_menu takes it
static void flatMenuView(const FlatUi* u, UiFlatMenu* v) {
    memset(v, 0, sizeof(*v));
    const FlatUiMenu* m = &u->menu;
    int rows = flatui_menu_rows(m);
    if (rows > UI_FLAT_MENU_ROWS) rows = UI_FLAT_MENU_ROWS;
    v->rows = rows;
    v->sel = m->sel;
    v->hover = u->hover;
    v->scale = u->ml.scale;
    v->titleH = u->ml.titleH;
    v->rowH = u->ml.rowH;
    static char confirmTitle[XR_HOST_CMD_NAME + 48];
    switch (m->page) {
    case FLATUI_PCKEYS:
        v->title = FLAT_TXT_PCKEYS_TITLE;
        for (int i = 0; i < rows; i++) {
            v->label[i] = kFlatKeys[i].label;
            if (kFlatKeys[i].vk == 0) {
                v->label[i] = ui_str(UIS_NATIVE_BACK);
                v->icon[i] = UI_FLAT_ICON_BACK;
            }
        }
        break;
    case FLATUI_CLIPBOARD:
        v->title = FLAT_TXT_CLIPBOARD;
        v->label[FLATUI_CLIP_PASTE] = ui_str(UIS_HOST_PASTE);
        v->icon[FLATUI_CLIP_PASTE] = UI_FLAT_ICON_CLIPBOARD;
        v->dim[FLATUI_CLIP_PASTE] = !u->host.clipRead;
        v->label[FLATUI_CLIP_SEND] = FLAT_TXT_SEND;
        v->icon[FLATUI_CLIP_SEND] = UI_FLAT_ICON_SEND;
        v->dim[FLATUI_CLIP_SEND] = !u->host.clipSet;
        v->label[FLATUI_CLIP_BACK] = ui_str(UIS_NATIVE_BACK);
        v->icon[FLATUI_CLIP_BACK] = UI_FLAT_ICON_BACK;
        break;
    case FLATUI_COMMANDS:
        v->title = FLAT_TXT_COMMANDS;
        for (int i = 0; i < rows - 1; i++) {
            if (flatHasCommands(u)) {
                v->label[i] = u->host.cmd[i];
                v->icon[i] = UI_FLAT_ICON_COMMANDS;
            }
            else {
                v->label[i] = ui_str(u->host.cmdWhy == XR_HOSTINFO_NO_PERMISSION ? UIS_HOST_PC_NO_PERMISSION
                                                                                 : UIS_HOST_PC_NO_COMMANDS);
                v->dim[i] = 1;
            }
        }
        v->label[rows - 1] = ui_str(UIS_NATIVE_BACK);
        v->icon[rows - 1] = UI_FLAT_ICON_BACK;
        break;
    case FLATUI_CONFIRM: {
        int n = m->confirmFrom;
        snprintf(confirmTitle, sizeof(confirmTitle), ui_str(UIS_HOST_CONFIRM_RUN_Q),
                 n >= 0 && n < XR_HOST_CMD_SLOTS ? u->host.cmd[n] : "");
        v->title = confirmTitle;
        v->label[FLATUI_CONFIRM_RUN] = ui_str(UIS_HOST_CONFIRM_RUN);
        v->icon[FLATUI_CONFIRM_RUN] = UI_FLAT_ICON_COMMANDS;
        v->label[FLATUI_CONFIRM_BACK] = ui_str(UIS_NATIVE_BACK);
        v->icon[FLATUI_CONFIRM_BACK] = UI_FLAT_ICON_BACK;
        break;
    }
    case FLATUI_PICTURE: {
        // Native (lane qmpic): the headset's Picture tab's rows, its labels and readouts
        static char vals[UI_FLAT_MENU_ROWS][24];
        static const UiStr NAMES[FLATUI_PIC_IDS] = { UIS_ROW_BRIGHTNESS, UIS_ROW_CONTRAST, UIS_ROW_GAMMA,
                                                     UIS_ROW_SATURATION, UIS_ROW_SHARPEN, UIS_ROW_HDR_WHITE,
                                                     UIS_ROW_HDR_BLACK, UIS_ROW_HDR_SATURATION, UIS_RESET,
                                                     UIS_NATIVE_BACK };
        static const int HDR_ROWS[3] = { COG_PICTURE_ROW_HDR_WHITE, COG_PICTURE_ROW_HDR_BLACK,
                                         COG_PICTURE_ROW_HDR_SATURATION };
        const Settings* s = u->cfg ? u->cfg->settings : NULL;
        v->title = ui_str(UIS_TAB_PICTURE);
        v->seeThrough = u->menuI.view != VK_NULL_HANDLE;
        float x0, x1;
        flatui_menu_track_span(&u->ml, &x0, &x1);
        v->trackX0 = x0;
        v->trackX1 = x1;
        for (int i = 0; i < rows; i++) {
            int id = flatui_menu_pic_id(m, i);
            if (id < 0) continue;
            v->label[i] = ui_str(NAMES[id]);
            vals[i][0] = 0;
            if (id == FLATUI_PIC_BACK) v->icon[i] = UI_FLAT_ICON_BACK;
            if (!s) continue;
            if (flatui_pic_is_track(id)) {
                v->hasTrack[i] = 1;
                v->track[i] = flatui_pic_place(s, id);
                v->mark[i] = flatui_pic_mark(id);
                v->notches[i] = flatui_pic_notches(id, v->notch[i], UI_FLAT_MENU_NOTCHES);
                if (id <= FLATUI_PIC_SATURATION) ui_picture_value_text(id, settings_picture_value(s, id), vals[i], sizeof vals[i]);
                else ui_hdr_value_text(s, HDR_ROWS[id - FLATUI_PIC_HDR_WHITE], vals[i], sizeof vals[i]);
                v->value[i] = vals[i];
            }
            else if (id == FLATUI_PIC_SHARPEN) {
                v->value[i] = ui_cog_option_text(COG_OPTION_SHARPEN, s->sharpening);
            }
        }
        break;
    }
    default:
        v->title = FLAT_TXT_QUICK_TITLE;
        for (int i = 0; i < rows; i++) {
            switch (flatui_menu_quick_id(m, i)) {
            case FLATUI_ROW_DISCONNECT: v->label[i] = ui_str(UIS_EXIT_DISCONNECT); v->icon[i] = UI_FLAT_ICON_DISCONNECT; break;
            case FLATUI_ROW_QUIT: v->label[i] = ui_str(UIS_EXIT_QUIT_APP); v->icon[i] = UI_FLAT_ICON_QUIT; break;
            case FLATUI_ROW_VR: v->label[i] = FLAT_TXT_VR; v->icon[i] = UI_FLAT_ICON_VR; break;
            case FLATUI_ROW_KEYBOARD: v->label[i] = FLAT_TXT_KEYBOARD; v->icon[i] = UI_FLAT_ICON_KEYBOARD; break;
            case FLATUI_ROW_PCKEYS: v->label[i] = FLAT_TXT_PCKEYS_TITLE; v->icon[i] = UI_FLAT_ICON_KEYS; break;
            case FLATUI_ROW_CLIPBOARD: v->label[i] = FLAT_TXT_CLIPBOARD; v->icon[i] = UI_FLAT_ICON_CLIPBOARD; break;
            case FLATUI_ROW_COMMANDS: v->label[i] = FLAT_TXT_COMMANDS; v->icon[i] = UI_FLAT_ICON_COMMANDS; break;
            case FLATUI_ROW_PICTURE: v->label[i] = ui_str(UIS_TAB_PICTURE); v->icon[i] = UI_FLAT_ICON_PICTURE; break;
            case FLATUI_ROW_STATS:
                v->label[i] = ui_str(UIS_ROW_STATS);
                v->icon[i] = UI_FLAT_ICON_STATS;
                v->value[i] = flatStatsValue(u);
                break;
            default: break;
            }
        }
        break;
    }
}

// The row's name for the log
static const char* flatRowLabel(const FlatUi* u, int i) {
    UiFlatMenu v;
    flatMenuView(u, &v);
    return i >= 0 && i < v.rows && v.label[i] ? v.label[i] : "?";
}

// The staging buffer the regions' pixels go up through: made again (bigger) when a window needs more
static int flatStagingEnsure(const XrVk* vk, FlatUi* u, VkDeviceSize size) {
    if (size <= u->stagingSize && u->staging) return 0;
    vkDeviceWaitIdle(vk->device);
    if (u->staging) vkDestroyBuffer(vk->device, u->staging, NULL);
    if (u->stagingMem) vkFreeMemory(vk->device, u->stagingMem, NULL);
    u->staging = VK_NULL_HANDLE;
    u->stagingMem = VK_NULL_HANDLE;
    u->stagingPtr = NULL;
    u->stagingSize = 0;
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (vkCreateBuffer(vk->device, &bi, NULL, &u->staging) != VK_SUCCESS) return -1;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk->device, u->staging, &req);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = xr_vk_memory_type(vk, req.memoryTypeBits,
                                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (vkAllocateMemory(vk->device, &ai, NULL, &u->stagingMem) != VK_SUCCESS) return -1;
    vkBindBufferMemory(vk->device, u->staging, u->stagingMem, 0);
    void* p = NULL;
    if (vkMapMemory(vk->device, u->stagingMem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) return -1;
    u->stagingPtr = p;
    u->stagingSize = size;
    return 0;
}

// The menu's card for the page now shown
static void flatMenuPlace(FlatUi* u) {
    if (u->menu.page == FLATUI_PICTURE)
        flatui_menu_layout_picture((int)u->ext.width, (int)u->ext.height, flatui_menu_rows(&u->menu), &u->ml);
    else
        flatui_menu_layout((int)u->ext.width, (int)u->ext.height, flatui_menu_rows(&u->menu), &u->ml);
    FlatRegion* m = &u->r[FLAT_R_MENU];
    int nw = u->ml.w, nh = u->ml.h;
    if (u->ml.x + nw > (int)u->ext.width || u->ml.y + nh > (int)u->ext.height) nw = nh = 0; // a window too small
    int wantBlend = u->menu.page == FLATUI_PICTURE && u->menuI.view != VK_NULL_HANDLE;
    // Wait for the worker before showing a card whose size or blend mode changed (avoids one frame of stale stride/blend)
    if (m->w != nw || m->h != nh || m->blend != wantBlend) m->valid = 0;
    m->x = u->ml.x;
    m->y = u->ml.y;
    m->w = nw;
    m->h = nh;
    m->dirty = 1;
}

// The rectangle around the spans (none: empty)
static FlatUiRect flatSpansBounds(const FlatUiSpan* sp, int n) {
    FlatUiRect b = { 0, 0, 0, 0 };
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    for (int k = 0; k < n; k++) {
        if (sp[k].w <= 0 || sp[k].h <= 0) continue;
        if (b.w == 0 || sp[k].x < x0) x0 = sp[k].x;
        if (b.w == 0 || sp[k].y < y0) y0 = sp[k].y;
        if (b.w == 0 || sp[k].x + sp[k].w > x1) x1 = sp[k].x + sp[k].w;
        if (b.w == 0 || sp[k].y + sp[k].h > y1) y1 = sp[k].y + sp[k].h;
        b.w = 1;
    }
    if (b.w) b = (FlatUiRect){ x0, y0, x1 - x0, y1 - y0 };
    return b;
}

static void flatOvImageDrop(const XrVk* vk, FlatOvImg* o) {
    if (o->view) vkDestroyImageView(vk->device, o->view, NULL);
    if (o->img) vkDestroyImage(vk->device, o->img, NULL);
    if (o->mem) vkFreeMemory(vk->device, o->mem, NULL);
    o->view = VK_NULL_HANDLE;
    o->img = VK_NULL_HANDLE;
    o->mem = VK_NULL_HANDLE;
    o->w = o->h = 0;
}

// An overlay's image at its region's size (made again when the window's size changes it). 0 ok.
static int flatOvImageEnsure(const XrVk* vk, FlatOvImg* o, int w, int h) {
    if (o->img && o->w == w && o->h == h) return 0;
    vkDeviceWaitIdle(vk->device);
    flatOvImageDrop(vk, o);
    if (w <= 0 || h <= 0) return 0;
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = (VkExtent3D){ (uint32_t)w, (uint32_t)h, 1 };
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(vk->device, &ii, NULL, &o->img) != VK_SUCCESS) return -1;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk->device, o->img, &req);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = xr_vk_memory_type(vk, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(vk->device, &ai, NULL, &o->mem) != VK_SUCCESS) return -1;
    vkBindImageMemory(vk->device, o->img, o->mem, 0);
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = o->img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = ii.format;
    vi.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (vkCreateImageView(vk->device, &vi, NULL, &o->view) != VK_SUCCESS) return -1;
    o->w = w;
    o->h = h;
    o->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 0;
}

// The overlay's parts that landed (rects in its region, rows r->w long in the staging buffer) up into its image,
// then the image's (sx, sy, sw, sh) blended over the target at (x, y)
static void flatOvDraw(VkCommandBuffer cmd, VkBuffer staging, FlatOvImg* o, const FlatRegion* r, const FlatUiRect* up,
                       int nUp, VkImageView target, VkFormat format, int sx, int sy, int sw, int sh) {
    if (nUp > 0) {
        xr_vk_image_barrier(cmd, o->img, o->layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            o->layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_SHADER_READ_BIT,
                            VK_ACCESS_TRANSFER_WRITE_BIT,
                            o->layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                                                                   : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy c[FLAT_KB_RECTS];
        if (nUp > FLAT_KB_RECTS) nUp = FLAT_KB_RECTS;
        for (int k = 0; k < nUp; k++) {
            const FlatUiRect* q = &up[k];
            VkBufferImageCopy one = { r->off + ((VkDeviceSize)q->y * (VkDeviceSize)r->w + (VkDeviceSize)q->x) * 4,
                                      (uint32_t)r->w, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                      { q->x, q->y, 0 }, { (uint32_t)q->w, (uint32_t)q->h, 1 } };
            c[k] = one;
        }
        vkCmdCopyBufferToImage(cmd, staging, o->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)nUp, c);
        xr_vk_image_barrier(cmd, o->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        o->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    if (o->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL || sw <= 0 || sh <= 0 || o->w <= 0 || o->h <= 0) return;
    MlxrTarget kt;
    memset(&kt, 0, sizeof(kt));
    kt.view = target;
    kt.format = format;
    kt.rect = (VkRect2D){ { r->x + sx, r->y + sy }, { (uint32_t)sw, (uint32_t)sh } };
    MlxrPanelParams kp;
    memset(&kp, 0, sizeof(kp));
    kp.src = o->view;
    kp.eyes = 1;
    // A flat 1 x 1 surface filling the rectangle: clip x = 2x, y = 2y (GL style)
    float m[16] = { 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    memcpy(kp.mvp[0], m, sizeof(m));
    kp.eyeRect[0] = kt.rect;
    kp.uvRect[0][0] = (float)sx / (float)o->w;
    kp.uvRect[0][1] = (float)sy / (float)o->h;
    kp.uvRect[0][2] = (float)sw / (float)o->w;
    kp.uvRect[0][3] = (float)sh / (float)o->h;
    kp.width = kp.height = 1.0f;
    kp.segments = 1;
    kp.color[0] = kp.color[1] = kp.color[2] = kp.color[3] = 1.0f;
    mlxr_pass_panel(g_core.passes, cmd, &kt, &kp);
}

static VkDeviceSize flatBytes(int w, int h) {
    return ((VkDeviceSize)(w > 0 ? w : 1) * (VkDeviceSize)(h > 0 ? h : 1) * 4 + 255) & ~(VkDeviceSize)255;
}

// The regions' places for this window size (the staging buffer holds the toast, the biggest page's card, the
// keyboard and the stats); their pixels are drawn again
static int flatLayout(const XrVk* vk, FlatUi* u, VkExtent2D ext) {
    u->ext = ext;
    u->gen++;
    for (int i = 0; i < FLAT_REGIONS; i++) u->r[i].valid = 0;
    float s = (float)ext.height / 720.0f;
    if (s < 0.4f) s = 0.4f;
    if (s > 2.5f) s = 2.5f;
    u->toastScale = s;
    FlatRegion* t = &u->r[FLAT_R_TOAST];
    t->w = (int)(640 * s);
    if (t->w > (int)(0.9f * (float)ext.width)) t->w = (int)(0.9f * (float)ext.width);
    t->h = (int)(64 * s);
    t->x = ((int)ext.width - t->w) / 2;
    t->y = (int)ext.height - t->h - (int)(40 * s);
    if (t->x < 0 || t->y < 0) t->w = t->h = 0;
    t->dirty = 1;
    // The card's room: the largest any page's rows make (a card shrinks to fit, so it isn't always the longest)
    VkDeviceSize menuBytes = 0;
    int menuW = 0, menuH = 0; // native (lane qmpic): the Picture card's image holds any of its sizes
    for (int rows = 1; rows <= UI_FLAT_MENU_ROWS; rows++) {
        FlatUiMenuLayout ml;
        flatui_menu_layout((int)ext.width, (int)ext.height, rows, &ml);
        VkDeviceSize b = flatBytes(ml.w, ml.h);
        if (b > menuBytes) menuBytes = b;
        flatui_menu_layout_picture((int)ext.width, (int)ext.height, rows, &ml);
        b = flatBytes(ml.w, ml.h);
        if (b > menuBytes) menuBytes = b;
        if (ml.w > menuW) menuW = ml.w;
        if (ml.h > menuH) menuH = ml.h;
    }
    // The keyboard at the bottom; the stats' room at the top left (the box drawn in it is smaller)
    flatui_kb_layout((int)ext.width, (int)ext.height, &u->kl);
    FlatRegion* k = &u->r[FLAT_R_KB];
    k->x = u->kl.x;
    k->y = u->kl.y;
    k->w = u->kl.w;
    k->h = u->kl.h;
    k->dirty = 1;
    FlatRegion* st = &u->r[FLAT_R_STATS];
    int margin = (int)(16 * s);
    st->x = st->y = margin;
    st->w = (int)(0.6f * (float)ext.width) - margin;
    st->h = (int)(0.6f * (float)ext.height) - margin;
    if (st->w < 1 || st->h < 1) st->w = st->h = 0;
    st->dirty = 1;
    VkDeviceSize sizes[FLAT_REGIONS] = { flatBytes(t->w, t->h), menuBytes, flatBytes(k->w, k->h), flatBytes(st->w, st->h) };
    VkDeviceSize total = 0;
    for (int i = 0; i < FLAT_REGIONS; i++) total += sizes[i];
    if (flatStagingEnsure(vk, u, total + 256) != 0) return -1;
    VkDeviceSize off = 0;
    for (int i = 0; i < FLAT_REGIONS; i++) {
        u->r[i].off = off;
        u->r[i].px = u->stagingPtr + off;
        off += sizes[i];
    }
    flatMenuPlace(u);
    if (flatOvImageEnsure(vk, &u->kbI, k->w, k->h) != 0) {
        LOGW("flat: the keyboard's image could not be made: no keyboard");
        flatOvImageDrop(vk, &u->kbI);
    }
    if (flatOvImageEnsure(vk, &u->statsI, st->w, st->h) != 0) {
        LOGW("flat: the stats box's image could not be made: no stats");
        flatOvImageDrop(vk, &u->statsI);
    }
    if (flatOvImageEnsure(vk, &u->menuI, menuW, menuH) != 0) {
        LOGW("flat: the Picture card's image could not be made: it is copied");
        flatOvImageDrop(vk, &u->menuI);
    }
    return 0;
}

// ---- Native (lane flat-perf): the overlays' worker ---------------------------------------------------------------
// The toast, the Quick Menu's card, the keyboard and the stats box are drawn on a thread of their own, as the
// headset's panel worker draws its panels (xr_panels.c): the presenter hands it a job (a copy of everything the
// region is drawn from), the worker draws it into a buffer of its own, and the presenter copies a finished drawing
// into the staging buffer after a later frame's fence, until then showing the last one. Only the newest job of a
// region is drawn. The keyboard keeps its drawing: when only the key under the pointer changed, only that key and
// the one before it are drawn again (clipped) and only they go up into its image. The font is the worker's alone.

typedef struct FlatJob {
    int region;
    unsigned gen;
    int w, h;
    VkFormat format;
    float scale;
    int nRects;                         // the keyboard: only these (0: all of it)
    FlatUiRect rects[FLAT_KB_RECTS];
    char toast[160];
    UiFlatMenu menu;
    char text[2 * UI_FLAT_MENU_ROWS + 1][128];
    UiView kb;
    Settings settings;
    int hasSettings;
    char stats[1024];
    int64_t askedNs;
} FlatJob;

typedef struct FlatWorkRegion {
    FlatJob pending;
    int hasPending, busy;
    uint8_t* px;                        // the worker's drawing (w x h RGBA), kept for the keyboard's parts
    int w, h;
    unsigned gen;
    int hasDone, doneFull, nDone;
    FlatUiRect done[FLAT_KB_RECTS];
    FlatUiSpan spans[FLAT_SPANS];
    int nSpans;
    int blend;                          // native (lane qmpic): drawn to be blended (left RGBA)
} FlatWorkRegion;

static struct {
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_t thread;
    int running, quit;
    FlatWorkRegion r[FLAT_REGIONS];
    FlatJob job;                        // the one being drawn (the worker's)
    // for the 5 s line
    unsigned draws, kbParts, kbFull;
    double drawMs, drawMax, waitMax;
} g_fw = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER };

// RGBA (the canvas) to the swapchain's BGRA, in place, inside the drawn spans
static void flatSwizzleSpans(uint8_t* px, int w, const FlatUiSpan* sp, int n, VkFormat f) {
    if (f != VK_FORMAT_B8G8R8A8_UNORM && f != VK_FORMAT_B8G8R8A8_SRGB) return;
    for (int k = 0; k < n; k++)
        for (int y = sp[k].y; y < sp[k].y + sp[k].h; y++) {
            uint8_t* p = px + ((size_t)y * (size_t)w + (size_t)sp[k].x) * 4;
            for (int x = 0; x < sp[k].w; x++, p += 4) {
                uint8_t t = p[0];
                p[0] = p[2];
                p[2] = t;
            }
        }
}

static void flatJobDraw(FlatJob* j, FlatWorkRegion* wr, int full) {
    UiCanvas cv;
    ui_cv_init(&cv, wr->px, wr->w, wr->h);
    UiFont* font = ui_font_default();
    if (j->region == FLAT_R_KB) {
        j->kb.settings = j->hasSettings ? &j->settings : NULL;
        if (full) {
            ui_cv_clear(&cv);
            ui_draw_flat_keyboard(&cv, &j->kb);
            return;
        }
        for (int i = 0; i < j->nRects; i++) {
            const FlatUiRect* q = &j->rects[i];
            for (int y = q->y; y < q->y + q->h; y++) memset(wr->px + ((size_t)y * (size_t)wr->w + (size_t)q->x) * 4, 0, (size_t)q->w * 4);
            ui_cv_set_clip(&cv, (float)q->x, (float)q->y, (float)(q->x + q->w), (float)(q->y + q->h));
            ui_draw_flat_keyboard(&cv, &j->kb);
            ui_cv_reset_clip(&cv);
        }
        return;
    }
    ui_cv_clear(&cv);
    if (j->region == FLAT_R_TOAST) {
        float sc = j->scale;
        ui_fill_rrect(&cv, 0, 0, (float)wr->w, (float)wr->h, 16.0f * sc, 0xF0141416u);
        if (font) {
            float size = 26.0f * sc;
            float tw = ui_text_width(font, UI_WEIGHT_REGULAR, size, j->toast, -1);
            if (tw > wr->w - 24 * sc) size *= (wr->w - 24 * sc) / tw;
            tw = ui_text_width(font, UI_WEIGHT_REGULAR, size, j->toast, -1);
            ui_text_draw(&cv, font, UI_WEIGHT_REGULAR, size, ((float)wr->w - tw) / 2.0f,
                         ui_text_baseline_centered(font, UI_WEIGHT_REGULAR, size, (float)wr->h / 2.0f), UI_ALIGN_LEFT,
                         UI_WHITE, j->toast, -1);
        }
    }
    else if (j->region == FLAT_R_MENU) {
        ui_draw_flat_menu(&cv, &j->menu);
    }
    else {
        int w = 0, h = 0;
        ui_draw_flat_stats(&cv, j->stats, j->scale, &w, &h);
    }
    // What is drawn of it (a rounded card's corners and the stats' empty room left out), in the swapchain's order
    wr->nSpans = flatui_spans(wr->px, wr->w, wr->h, wr->spans, FLAT_SPANS);
    // the stats box (and the Picture card) go into an RGBA image of their own (blended), the others straight into
    // the swapchain's
    wr->blend = j->region == FLAT_R_STATS || (j->region == FLAT_R_MENU && j->menu.seeThrough);
    if (!wr->blend) flatSwizzleSpans(wr->px, wr->w, wr->spans, wr->nSpans, j->format);
}

static void* flatWorker(void* arg) {
    (void)arg;
    prctl(PR_SET_NAME, "flat-ui", 0, 0, 0);
    pthread_mutex_lock(&g_fw.lock);
    while (!g_fw.quit) {
        int i = 0;
        while (i < FLAT_REGIONS && !(g_fw.r[i].hasPending && !g_fw.r[i].busy)) i++;
        if (i == FLAT_REGIONS) {
            pthread_cond_wait(&g_fw.wake, &g_fw.lock);
            continue;
        }
        FlatWorkRegion* wr = &g_fw.r[i];
        g_fw.job = wr->pending;
        wr->hasPending = 0;
        FlatJob* j = &g_fw.job;
        int fresh = 0;
        if (!wr->px || wr->w != j->w || wr->h != j->h || wr->gen != j->gen) {
            if (!wr->px || wr->w != j->w || wr->h != j->h) {
                free(wr->px);
                wr->px = j->w > 0 && j->h > 0 ? malloc((size_t)j->w * (size_t)j->h * 4) : NULL;
            }
            wr->w = wr->px ? j->w : 0;
            wr->h = wr->px ? j->h : 0;
            wr->gen = j->gen;
            wr->hasDone = 0;
            fresh = 1;
        }
        if (!wr->px) continue;
        wr->busy = 1;
        pthread_mutex_unlock(&g_fw.lock);
        int full = fresh || j->region != FLAT_R_KB || j->nRects <= 0;
        int64_t t0 = nowNs();
        flatJobDraw(j, wr, full);
        int64_t t1 = nowNs();
        pthread_mutex_lock(&g_fw.lock);
        wr->busy = 0;
        if (full || wr->doneFull) {
            wr->doneFull = 1;
            wr->nDone = 0;
        }
        else {
            for (int k = 0; k < j->nRects && !wr->doneFull; k++) {
                int n = flatui_rects_add(wr->done, wr->nDone, FLAT_KB_RECTS, j->rects[k]);
                if (n < 0) {
                    wr->doneFull = 1;
                    wr->nDone = 0;
                }
                else {
                    wr->nDone = n;
                }
            }
        }
        wr->hasDone = 1;
        double ms = (double)(t1 - t0) / 1e6, wait = (double)(t1 - j->askedNs) / 1e6;
        g_fw.draws++;
        if (j->region == FLAT_R_KB) {
            if (full) g_fw.kbFull++;
            else g_fw.kbParts++;
        }
        g_fw.drawMs += ms;
        if (ms > g_fw.drawMax) g_fw.drawMax = ms;
        if (wait > g_fw.waitMax) g_fw.waitMax = wait;
    }
    pthread_mutex_unlock(&g_fw.lock);
    return NULL;
}

static void flatWorkerStart(void) {
    memset(&g_fw.r, 0, sizeof(g_fw.r));
    g_fw.quit = 0;
    g_fw.draws = g_fw.kbParts = g_fw.kbFull = 0;
    g_fw.drawMs = g_fw.drawMax = g_fw.waitMax = 0;
    if (pthread_create(&g_fw.thread, NULL, flatWorker, NULL) == 0) g_fw.running = 1;
    else LOGE("flat: the overlays' worker could not start: no overlays");
}

static void flatWorkerStop(void) {
    if (g_fw.running) {
        pthread_mutex_lock(&g_fw.lock);
        g_fw.quit = 1;
        pthread_cond_broadcast(&g_fw.wake);
        pthread_mutex_unlock(&g_fw.lock);
        pthread_join(g_fw.thread, NULL);
        g_fw.running = 0;
    }
    for (int i = 0; i < FLAT_REGIONS; i++) {
        free(g_fw.r[i].px);
        g_fw.r[i].px = NULL;
    }
}

static void flatKbSigOf(const FlatUi* u, FlatKbSig* sig);
static void flatMenuView(const FlatUi* u, UiFlatMenu* v);

// A string of the job's own (the card's labels may point into what the presenter changes later)
static const char* flatJobText(FlatJob* j, int* slot, const char* t) {
    if (!t || *slot >= (int)(sizeof(j->text) / sizeof(j->text[0]))) return t;
    snprintf(j->text[*slot], sizeof(j->text[0]), "%s", t);
    return j->text[(*slot)++];
}

// The region's drawing asked of the worker, from what it shows now (a job waiting for it replaced; the keyboard's
// parts to draw again added up)
static void flatAsk(FlatUi* u, int i) {
    FlatRegion* r = &u->r[i];
    if (!g_fw.running || r->w <= 0 || r->h <= 0) return;
    static FlatJob j; // the presenter's alone
    memset(&j, 0, offsetof(FlatJob, text));
    j.region = i;
    j.gen = u->gen;
    j.w = r->w;
    j.h = r->h;
    j.format = u->format;
    j.scale = u->toastScale;
    j.askedNs = nowNs();
    if (i == FLAT_R_TOAST) {
        snprintf(j.toast, sizeof(j.toast), "%s", u->toast);
    }
    else if (i == FLAT_R_MENU) {
        flatMenuView(u, &j.menu);
        int slot = 0;
        j.menu.title = flatJobText(&j, &slot, j.menu.title);
        for (int k = 0; k < j.menu.rows && k < UI_FLAT_MENU_ROWS; k++) {
            j.menu.label[k] = flatJobText(&j, &slot, j.menu.label[k]);
            j.menu.value[k] = flatJobText(&j, &slot, j.menu.value[k]);
        }
    }
    else if (i == FLAT_R_STATS) {
        snprintf(j.stats, sizeof(j.stats), "%s", u->statsText);
    }
    else {
        memset(&j.kb, 0, sizeof(j.kb)); // the keyboard reads only its own fields
        j.hasSettings = u->cfg && u->cfg->settings;
        if (j.hasSettings) j.settings = *u->cfg->settings;
        j.kb.kb_layout = KB_LAYOUT_FULL;
        j.kb.kb_map = flatKbMap(u);
        j.kb.kb_oneshot = u->kb.oneshot;
        j.kb.kb_locked = u->kb.locked;
        j.kb.kb_caps = u->kb.caps;
        j.kb.kb_hide_key = 1;
        j.kb.kb_see_through = 1;
        j.kb.hover.kind = UI_HIT_KEY;
        j.kb.hover.a = u->kbFocus;
        j.kb.hover.b = -1;
        if (u->compose.active) {
            j.kb.kb_compose = 1;
            xrHostComposeTail(u->compose.text, 40, j.kb.kb_compose_text, sizeof(j.kb.kb_compose_text));
        }
        // Only the key under the pointer changed since the last ask: that key and the one before it
        FlatKbSig sig;
        flatKbSigOf(u, &sig);
        if (u->kbAskedGen == u->gen && memcmp(&sig, &u->kbAskedSig, sizeof(sig)) == 0 && u->kbAskedFocus != u->kbFocus) {
            int pad = 3 + r->h / 100;
            FlatUiRect q;
            int n = 0;
            if (flatui_kb_key_rect(sig.map, u->kbAskedFocus, r->w, r->h, pad, &q)) n = flatui_rects_add(j.rects, n, FLAT_KB_RECTS, q);
            if (n >= 0 && flatui_kb_key_rect(sig.map, u->kbFocus, r->w, r->h, pad, &q)) n = flatui_rects_add(j.rects, n, FLAT_KB_RECTS, q);
            j.nRects = n > 0 ? n : 0;
            if (n == 0) j.nRects = -1; // nothing to draw (no key either side): skipped below
        }
        int unchanged = u->kbAskedGen == u->gen && memcmp(&sig, &u->kbAskedSig, sizeof(sig)) == 0
                        && u->kbAskedFocus == u->kbFocus;
        u->kbAskedGen = u->gen;
        u->kbAskedSig = sig;
        u->kbAskedFocus = u->kbFocus;
        if (j.nRects < 0 || (unchanged && r->valid)) return;
    }
    pthread_mutex_lock(&g_fw.lock);
    FlatWorkRegion* wr = &g_fw.r[i];
    if (i == FLAT_R_KB && wr->hasPending && wr->pending.gen == j.gen) {
        // a job not yet taken: its parts with these (all of it when either is all)
        if (wr->pending.nRects <= 0 || j.nRects <= 0) j.nRects = 0;
        else {
            int n = wr->pending.nRects;
            FlatUiRect list[FLAT_KB_RECTS];
            memcpy(list, wr->pending.rects, sizeof(list));
            for (int k = 0; k < j.nRects && n >= 0; k++) n = flatui_rects_add(list, n, FLAT_KB_RECTS, j.rects[k]);
            j.nRects = n > 0 ? n : 0;
            if (n > 0) memcpy(j.rects, list, sizeof(list));
        }
    }
    wr->pending = j;
    wr->hasPending = 1;
    pthread_cond_signal(&g_fw.wake);
    pthread_mutex_unlock(&g_fw.lock);
}

// After the frame's fence: the worker's finished drawings into the staging buffer (the keyboard's parts only), for
// this layout. 1 when any did: it goes into its image this frame or never (nUp), so the frame is drawn
static int flatLand(FlatUi* u) {
    if (!g_fw.running) return 0;
    int landed = 0;
    pthread_mutex_lock(&g_fw.lock);
    for (int i = 0; i < FLAT_REGIONS; i++) {
        FlatRegion* r = &u->r[i];
        FlatWorkRegion* wr = &g_fw.r[i];
        r->nUp = r->upFull = 0;
        // The keyboard hidden: its parts wait for it to show again (landed now they would never go up into its image,
        // and nothing would ask for them again)
        if (i == FLAT_R_KB && u->menu.page != FLATUI_KEYBOARD) continue;
        if (!wr->hasDone || wr->busy || wr->gen != u->gen || wr->w != r->w || wr->h != r->h || !r->px) continue;
        if (i == FLAT_R_KB) {
            int full = wr->doneFull || !r->valid || u->kbI.layout == VK_IMAGE_LAYOUT_UNDEFINED;
            FlatUiRect all = { 0, 0, r->w, r->h };
            const FlatUiRect* list = full ? &all : wr->done;
            int n = full ? 1 : wr->nDone;
            for (int k = 0; k < n; k++) {
                const FlatUiRect* q = &list[k];
                for (int y = q->y; y < q->y + q->h; y++) {
                    size_t o = ((size_t)y * (size_t)r->w + (size_t)q->x) * 4;
                    memcpy(r->px + o, wr->px + o, (size_t)q->w * 4);
                }
                r->up[r->nUp++] = *q;
            }
            r->upFull = full;
        }
        else {
            // only what is drawn (the spans), and the spans themselves
            r->nSpans = wr->nSpans;
            memcpy(r->spans, wr->spans, sizeof(r->spans[0]) * (size_t)wr->nSpans);
            for (int k = 0; k < r->nSpans; k++) {
                const FlatUiSpan* q = &r->spans[k];
                for (int y = q->y; y < q->y + q->h; y++) {
                    size_t o = ((size_t)y * (size_t)r->w + (size_t)q->x) * 4;
                    memcpy(r->px + o, wr->px + o, (size_t)q->w * 4);
                }
            }
            r->blend = wr->blend;
            if (r->blend && r->nSpans > 0) {
                // the stats box (or the Picture card) goes up whole (its rounded corners' clear pixels too, over an
                // older box's)
                FlatUiRect q = flatSpansBounds(r->spans, r->nSpans);
                for (int y = q.y; y < q.y + q.h; y++) {
                    size_t o = ((size_t)y * (size_t)r->w + (size_t)q.x) * 4;
                    memcpy(r->px + o, wr->px + o, (size_t)q.w * 4);
                }
                r->nUp = 1;
            }
        }
        r->valid = 1;
        landed = 1;
        wr->hasDone = 0;
        wr->doneFull = 0;
        wr->nDone = 0;
    }
    pthread_mutex_unlock(&g_fw.lock);
    return landed;
}

// "4 drawings, 3.1 ms avg, 9.0 max, landed within 14 ms; keyboard 3 parts, 1 whole" for the 5 s line; cleared
static void flatWorkerText(char* out, size_t cap) {
    pthread_mutex_lock(&g_fw.lock);
    snprintf(out, cap, "%u drawings, %.1f ms avg, %.1f max, asked to drawn within %.0f ms; keyboard %u parts, %u whole",
             g_fw.draws, g_fw.draws ? g_fw.drawMs / g_fw.draws : 0.0, g_fw.drawMax, g_fw.waitMax, g_fw.kbParts, g_fw.kbFull);
    g_fw.draws = g_fw.kbParts = g_fw.kbFull = 0;
    g_fw.drawMs = g_fw.drawMax = g_fw.waitMax = 0;
    pthread_mutex_unlock(&g_fw.lock);
}

// ---- the keyboard ----------------------------------------------------------------------------------------------

// No typed text left behind in memory (as the headset's clipboard path)
static void flatWipe(char* p, size_t n) {
    volatile char* v = p;
    while (n--) *v++ = 0;
}

static void flatKbSigOf(const FlatUi* u, FlatKbSig* sig) {
    memset(sig, 0, sizeof(*sig));
    sig->map = flatKbMap(u);
    sig->oneshot = u->kb.oneshot;
    sig->locked = u->kb.locked;
    sig->caps = u->kb.caps;
    sig->compose = u->compose.active;
    if (u->compose.active) xrHostComposeTail(u->compose.text, 40, sig->composeText, sizeof(sig->composeText));
}

// The modifiers down on the PC follow the keyboard's (none while "Send to PC" types into its field)
static void flatKbMods(FlatUi* u) {
    const XrAppConfig* cfg = u->cfg;
    int mods = u->compose.active ? 0 : kbfDownMods(&u->kb);
    if (mods != u->kbModsSent) {
        u->kbModsSent = mods;
        if (cfg && cfg->hooks.modifiers) cfg->hooks.modifiers(cfg->hooks.user, mods);
    }
    // Drawn again only when what is lit changed (a held key repeating 30 times a second draws nothing)
    int drawn = kbfDownMods(&u->kb) | u->kb.locked << 8 | (u->kb.caps ? 1 << 16 : 0);
    if (drawn != u->kbDrawn) {
        u->kbDrawn = drawn;
        u->r[FLAT_R_KB].dirty = 1;
    }
}

static void flatComposeEnd(FlatUi* u, int send, const char* why);


// A key event of the keyboard: to the PC as the headset's Full keyboard sends it (the key slot's code and flags,
// through the same hook), or into "Send to PC"'s field
static void flatKbEmit(FlatUi* u, const KbfEvent* ev, int key) {
    const XrAppConfig* cfg = u->cfg;
    if (ev->kind != KBF_EV_DOWN && ev->kind != KBF_EV_UP) return;
    if (u->compose.active) {
        // Enter sends and Esc gives up as the key comes up (the page closes then, with the pad's A let go)
        if (ev->kind == KBF_EV_UP && (ev->vk == 0x0D || ev->vk == 0x1B) && u->composeEndArmed == ev->vk) {
            u->composeEndArmed = 0;
            flatComposeEnd(u, ev->vk == 0x0D, ev->vk == 0x0D ? "(Enter)" : "(Esc)");
            return;
        }
        if (ev->kind != KBF_EV_DOWN) return;
        int code = 0;
        if (ev->vk == 0x0D || ev->vk == 0x1B) {
            u->composeEndArmed = ev->vk;
            return;
        }
        if (ev->vk == 0x08) code = 8;
        else if (ev->vk == 0x20) code = ' ';
        else {
            const char* label = kbfLabelFor(flatKbMap(u), key, kbfDownMods(&u->kb), u->kb.caps);
            uint32_t cp = 0;
            if (label && label[0] && (label[0] != '@' || !label[1]) && ui_utf8_count(label, -1) == 1)   // a lone "@" is the character
                ui_utf8_decode(label, label + strlen(label), &cp);
            code = (int)cp;
        }
        if (code && xrHostComposeKey(&u->compose, code) == XR_COMPOSE_SEND) flatComposeEnd(u, 1, "(Enter)");
        u->r[FLAT_R_KB].dirty = 1;
        return;
    }
    if (cfg && cfg->hooks.key)
        cfg->hooks.key(cfg->hooks.user, KB_CODE_VK + ev->vk,
                       ev->mods | (ev->kind == KBF_EV_DOWN ? KBF_FLAG_DOWN : KBF_FLAG_UP));
}

static void flatSetMenu(FlatUi* u, int page, int sel, const char* why);

// A key of the keyboard goes down (the pad's A or the pointer); Hide hides it
static void flatKbPress(FlatUi* u, int key, int64_t nowNsV) {
    if (key < 0) return;
    if (flatui_kb_is_hide(key)) {
        u->hideArmed = 1; // hides as it comes up
        return;
    }
    KbfEvent ev;
    kbfPress(&u->kb, key, 0, nowNsV, &ev);
    // MLXR_FLAT_KEYLOG=1 (the headset's keyboard test, tests): every key, which is otherwise never logged
    static int keylog = -1;
    if (keylog < 0) keylog = getenv("MLXR_FLAT_KEYLOG") && atoi(getenv("MLXR_FLAT_KEYLOG")) == 1;
    if (keylog)
        LOGEV("flat: keyboard: key %d (vk 0x%02x) %s, modifiers 0x%02x%s", key, kbfKey(key)->vk,
              ev.kind == KBF_EV_DOWN ? "down" : "lit", kbfDownMods(&u->kb), u->compose.active ? " (Send to PC)" : "");
    flatKbEmit(u, &ev, key);
    flatKbMods(u);
}

static void flatKbRelease(FlatUi* u, int64_t nowNsV) {
    if (u->hideArmed) {
        u->hideArmed = 0;
        flatSetMenu(u, FLATUI_CLOSED, 0, "(Hide)");
        return;
    }
    int key = kbfHeld(&u->kb, 0);
    if (key < 0) return;
    KbfEvent ev;
    kbfRelease(&u->kb, 0, nowNsV, &ev);
    flatKbEmit(u, &ev, key);
    flatKbMods(u);
}

// Everything the keyboard holds let go (it hides, the menu opens over it, Flat ends)
static void flatKbLetGo(FlatUi* u) {
    KbfEvent ev;
    int key = kbfHeld(&u->kb, 0);
    int composing = u->compose.active;
    u->compose.active = 0; // a key held while composing went nowhere: its up goes nowhere either
    kbfReleaseAll(&u->kb, &ev);
    if (!composing) flatKbEmit(u, &ev, key);
    u->kbMouseHeld = 0;
    u->hideArmed = 0;
    u->composeEndArmed = 0;
    flatKbMods(u);
    flatWipe(u->compose.text, sizeof(u->compose.text)); // given up (Hide, B, the chord): nothing typed kept
    xrHostComposeStop(&u->compose);
}

static void flatComposeEnd(FlatUi* u, int send, const char* why) {
    const XrAppConfig* cfg = u->cfg;
    if (send && u->compose.len > 0) {
        LOGEV("flat: Send to PC: %d bytes typed %s", u->compose.len, why);
        if (cfg && cfg->hooks.hostAction) cfg->hooks.hostAction(cfg->hooks.user, XR_HOSTACT_COPY, 0, u->compose.text);
    }
    else {
        LOGEV("flat: Send to PC: nothing sent %s", why);
    }
    flatWipe(u->compose.text, sizeof(u->compose.text));
    xrHostComposeStop(&u->compose);
    flatSetMenu(u, FLATUI_CLOSED, 0, why);
}

// Text the window typed (SteamVR's keyboard) into "Send to PC"'s field
static void flatComposeText(FlatUi* u, const char* utf8) {
    const char* p = utf8;
    const char* end = utf8 + strlen(utf8);
    while (p < end && u->compose.active) {
        uint32_t cp = 0;
        p += ui_utf8_decode(p, end, &cp);
        xrHostComposeKey(&u->compose, (int)cp);
    }
    u->r[FLAT_R_KB].dirty = 1;
}

// ---- the menu ----------------------------------------------------------------------------------------------------

static void flatPicSave(FlatUi* u, const char* why);
static void flatSetMenu(FlatUi* u, int page, int sel, const char* why) {
    if (page == u->menu.page && page != FLATUI_QUICK) return;
    int was = u->menu.page;
    // While it is open the controller and the keys drive the menu, not the PC (as Artemis's dialog takes it)
    if (page) gamepadsSetMenuHold(page == FLATUI_KEYBOARD ? GP_HOLD_KEYBOARD : GP_HOLD_MENU);
    if (page && !was) flatKeysRelease(u);
    if (was == FLATUI_KEYBOARD && page != FLATUI_KEYBOARD) flatKbLetGo(u);
    if (was == FLATUI_PICTURE && page != FLATUI_PICTURE) {
        u->picDrag = -1;
        if (u->picSaveAtMs) flatPicSave(u, "(the Picture page left)");
    }
    if (!page && was) gamepadsSetMenuHold(GP_HOLD_NONE);
    flatui_menu_set_page(&u->menu, page, sel, gamepadsSdlButtons());
    u->hover = -1;
    if (page == FLATUI_KEYBOARD) {
        u->kbFocus = flatui_kb_focus(flatKbMap(u), u->kbFocus);
        u->r[FLAT_R_KB].dirty = 1;
    }
    flatMenuPlace(u);
    static const char* const NAMES[FLATUI_PAGES] = { "Quick Menu closed", "Quick Menu", "PC Keys", "Clipboard",
                                                     "Server Commands", "Run a server command?", "Keyboard", "Picture" };
    LOGEV("flat: %s%s %s", NAMES[page >= 0 && page < FLATUI_PAGES ? page : 0],
          page == FLATUI_QUICK && !was ? " opened" : "", why);
}

// The real widths a save writes are at the picture shown now, as VR shows it: one eye's of a full size pair
static void flatPictureNow(const FlatUi* u, Settings* s) {
    if (u->picW <= 0 || u->picH <= 0) return;
    int w, h;
    xrStream3dPictureSize(s, u->picW, u->picH, &w, &h);
    settings_screen_picture_now(s, w, h);
}

// The Stats row's choice: the headset's setting, in config.ini at once
static void flatStatsStep(FlatUi* u, int dir) {
    Settings* s = u->cfg ? u->cfg->settings : NULL;
    if (!s) return;
    int c = flatui_stats_step(flatui_stats_choice(s->stats, s->stats_style), dir);
    flatui_stats_set(c, &s->stats, &s->stats_style);
    // as the headset's own save: the real widths written are at the picture shown now
    flatPictureNow(u, s);
    settings_look_keep(s);   // native (lane perapp-160): with a look in force the change is the app's
    int r = settings_save(s, u->cfg->settingsPath);
    LOGEV("flat: stats %s from the Quick Menu (config.ini %s)", c == 0 ? "off" : c == 1 ? "full" : c == 2 ? "compact" : "minimal",
          r == 0 ? "saved" : "not saved");
    u->statsNextMs = 0;
    u->statsText[0] = 0;
    u->r[FLAT_R_STATS].dirty = 1;
    u->r[FLAT_R_MENU].dirty = 1;
}

// Native (lane qmpic): the Picture page's settings to config.ini (the headset's own save: the real widths written are
// at the picture shown now); at once, or after the changes stop for half a second (a held step, a drag)
#define FLAT_PIC_SAVE_MS 500
static void flatPicSave(FlatUi* u, const char* why) {
    Settings* s = u->cfg ? u->cfg->settings : NULL;
    u->picSaveAtMs = 0;
    if (!s) return;
    flatPictureNow(u, s);
    settings_look_keep(s);   // native (lane perapp-160): with a look in force the change is the app's
    int r = settings_save(s, u->cfg->settingsPath);
    LOGEV("flat: picture settings %s (config.ini %s): brightness %d, contrast %d, gamma %d, saturation %d, sharpen %d, "
          "HDR brightness %d, black level %d, HDR saturation %d", why, r == 0 ? "saved" : "not saved",
          s->picture_brightness, s->picture_contrast, s->picture_gamma, s->picture_saturation, s->sharpening,
          s->hdr_white, s->hdr_black, s->hdr_saturation);
}

static void flatPicChanged(FlatUi* u, int id, int changed, const char* how) {
    if (!changed) return;
    u->picSaveAtMs = flatNowMs() + FLAT_PIC_SAVE_MS;
    u->r[FLAT_R_MENU].dirty = 1;
    UiFlatMenu v;
    flatMenuView(u, &v);
    int row = flatui_menu_pic_row(&u->menu, id);
    LOGEV("flat: Picture: %s %s %s", row >= 0 && v.label[row] ? v.label[row] : "?",
          row >= 0 && v.value[row] ? v.value[row] : "", how);
}

// A page's Back
static int flatBack(FlatUi* u) {
    flatui_menu_back(&u->menu);
    u->hover = -1;
    flatMenuPlace(u);
    LOGEV("flat: back to %s", u->menu.page == FLATUI_QUICK ? "the Quick Menu" : "Server Commands");
    return 0;
}

// A row chosen (by the pad, a key or the mouse). Returns XR_APP_SWITCH_VR when the switch was asked.
static int flatChoose(FlatUi* u, const XrAppConfig* cfg, int row, XrUiEvents* ev) {
    FlatUiMenu* m = &u->menu;
    switch (m->page) {
    case FLATUI_PCKEYS: {
        if (row < 0 || row >= FLAT_KEYS) return 0;
        const FlatKey* k = &kFlatKeys[row];
        if (k->vk == 0) return flatBack(u);
        if (cfg->hooks.bindKey) {
            cfg->hooks.bindKey(cfg->hooks.user, k->vk, k->mods, 1);
            cfg->hooks.bindKey(cfg->hooks.user, k->vk, k->mods, 0);
        }
        LOGEV("flat: PC Keys: %s sent", k->label);
        flatSetMenu(u, FLATUI_CLOSED, 0, "(key sent)");
        return 0;
    }
    case FLATUI_CLIPBOARD:
        if (row == FLATUI_CLIP_PASTE) {
            flatSetMenu(u, FLATUI_CLOSED, 0, "(Paste from PC)");
            if (cfg->hooks.hostAction) cfg->hooks.hostAction(cfg->hooks.user, XR_HOSTACT_PASTE, 0, NULL);
        }
        else if (row == FLATUI_CLIP_SEND) {
            // The keyboard types into a field of its own (and SteamVR's keyboard too); Enter sends it
            flatSetMenu(u, FLATUI_KEYBOARD, 0, "(Send to PC: waiting for text)");
            xrHostComposeStart(&u->compose);
            u->kbFocus = flatui_kb_focus(flatKbMap(u), u->kbFocus); // Korean is QWERTY now, with no Hangul key
            flatKbMods(u);
        }
        else {
            return flatBack(u);
        }
        return 0;
    case FLATUI_COMMANDS:
        if (flatHasCommands(u) && row >= 0 && row < flatCommandRows(u) - 1) {
            m->confirmFrom = row;
            flatSetMenu(u, FLATUI_CONFIRM, FLATUI_CONFIRM_RUN, "");
        }
        else if (row == flatCommandRows(u) - 1) {
            return flatBack(u);
        }
        return 0;
    case FLATUI_PICTURE: {
        // Native (lane qmpic): A (or a click) on Sharpen steps it on, on HDR brightness goes to Auto and back to the
        // reference 200 nits; Reset puts the grade's four back; a track's own row does nothing (left and right move it)
        Settings* s = cfg->settings;
        int id = flatui_menu_pic_id(m, row);
        if (id == FLATUI_PIC_BACK) return flatBack(u);
        if (!s) return 0;
        if (id == FLATUI_PIC_SHARPEN) flatPicChanged(u, id, flatui_pic_step(s, id, 1), "(chosen)");
        else if (id == FLATUI_PIC_HDR_WHITE) {
            s->hdr_white = settings_hdr_white_nits(s->hdr_white) == HDR_WHITE_AUTO ? HDR_WHITE_REFERENCE : HDR_WHITE_AUTO;
            flatPicChanged(u, id, 1, "(chosen)");
        }
        else if (id == FLATUI_PIC_RESET && flatui_pic_reset(s)) {
            u->picSaveAtMs = flatNowMs();
            u->r[FLAT_R_MENU].dirty = 1;
            LOGEV("flat: Picture: Reset (the grade's four as streamed)");
        }
        return 0;
    }
    case FLATUI_CONFIRM:
        if (row == FLATUI_CONFIRM_RUN) {
            int n = m->confirmFrom;
            flatSetMenu(u, FLATUI_CLOSED, 0, "(server command)");
            if (n >= 0 && n < u->host.cmdCount && cfg->hooks.hostAction)
                cfg->hooks.hostAction(cfg->hooks.user, XR_HOSTACT_CMD, n, u->host.cmd[n]);
            LOGEV("flat: server command %d", n);
            return 0;
        }
        return flatBack(u);
    default:
        break;
    }
    switch (flatui_menu_quick_id(m, row)) {
    case FLATUI_ROW_VR:
        flatSetMenu(u, FLATUI_CLOSED, 0, "(Switch to VR)");
        xr_app_request_switch(XR_APP_SWITCH_VR);
        return XR_APP_SWITCH_VR;
    case FLATUI_ROW_DISCONNECT:
        flatSetMenu(u, FLATUI_CLOSED, 0, "(Disconnect)");
        ev->disconnectConfirmed = 1;
        return 0;
    case FLATUI_ROW_QUIT:
        flatSetMenu(u, FLATUI_CLOSED, 0, "(Quit App)");
        ev->exitConfirmed = 1;
        return 0;
    case FLATUI_ROW_KEYBOARD:
        flatSetMenu(u, FLATUI_KEYBOARD, 0, "");
        return 0;
    case FLATUI_ROW_PCKEYS:
        flatSetMenu(u, FLATUI_PCKEYS, 0, "");
        return 0;
    case FLATUI_ROW_CLIPBOARD:
        flatSetMenu(u, FLATUI_CLIPBOARD, 0, "");
        return 0;
    case FLATUI_ROW_COMMANDS:
        flatSetMenu(u, FLATUI_COMMANDS, 0, "");
        return 0;
    case FLATUI_ROW_STATS:
        flatStatsStep(u, 1);
        return 0;
    case FLATUI_ROW_PICTURE:
        flatSetMenu(u, FLATUI_PICTURE, 0, "");
        return 0;
    default:
        return 0;
    }
}

// What the menu's rules say to do (the pad's or a key's): returns XR_APP_SWITCH_VR when the switch was asked
static int flatMenuAct(FlatUi* u, const XrAppConfig* cfg, XrUiEvents* ev, FlatUiAct act, int row, const char* how) {
    switch (act) {
    case FLATUI_ACT_DISCONNECT_NOW:
        flatSetMenu(u, FLATUI_CLOSED, 0, "(Start+Select+L1+R1 again: disconnecting)");
        ev->disconnectConfirmed = 1;
        return 0;
    case FLATUI_ACT_REDRAW:
        flatMenuPlace(u);
        LOGEV("flat: %s: %s", u->menu.page == FLATUI_QUICK ? "Quick Menu" : "page", flatRowLabel(u, u->menu.sel));
        return 0;
    case FLATUI_ACT_CLOSE:
        flatSetMenu(u, FLATUI_CLOSED, 0, how);
        return 0;
    case FLATUI_ACT_CHOOSE:
        return flatChoose(u, cfg, row, ev);
    case FLATUI_ACT_CYCLE:
        if (u->menu.page == FLATUI_PICTURE) {
            int id = flatui_menu_pic_id(&u->menu, row);
            flatPicChanged(u, id, cfg->settings ? flatui_pic_step(cfg->settings, id, u->menu.dx) : 0,
                           u->menu.dx > 0 ? "(right)" : "(left)");
            return 0;
        }
        flatStatsStep(u, u->menu.dx);
        return 0;
    case FLATUI_ACT_MOVE:
        u->kbFocus = flatui_kb_move(flatKbMap(u), u->kbFocus, u->menu.dx, u->menu.dy);
        u->r[FLAT_R_KB].dirty = 1;
        return 0;
    case FLATUI_ACT_KEY_DOWN:
        flatKbPress(u, u->kbFocus, nowNs());
        return 0;
    case FLATUI_ACT_KEY_UP:
        if (!u->kbMouseHeld) flatKbRelease(u, nowNs());
        return 0;
    default:
        return 0;
    }
}

// The controller: Start+Select+L1+R1 opens the Quick Menu (and disconnects while it is open); in it the D-pad or the
// left stick moves, A chooses, B goes back; on the keyboard they move between keys, press one and hide it
// Native (1.4.0, lane flat-click): the click assist's switch and numbers from the environment (the defaults otherwise):
// MLXR_FLAT_CLICK_ASSIST=0 off; MLXR_FLAT_CLICK_SNAP, _DEAD, _LATE (per mille of the window's width), _HOLD and
// _DOUBLE (ms) for trying other numbers on the headset
static void flatClickInit(FlatUi* u) {
    const char* e = getenv("MLXR_FLAT_CLICK_ASSIST");
    u->clickAssist = !(e && e[0] == '0');
    memset(&u->click, 0, sizeof(u->click));
    flatclick_defaults(&u->click.p);
    struct {
        const char* name;
        int* v;
    } knobs[] = { { "MLXR_FLAT_CLICK_SNAP", &u->click.p.snapPermille }, { "MLXR_FLAT_CLICK_DEAD", &u->click.p.deadPermille },
                  { "MLXR_FLAT_CLICK_LATE", &u->click.p.latePermille }, { "MLXR_FLAT_CLICK_HOLD", &u->click.p.holdMs },
                  { "MLXR_FLAT_CLICK_DOUBLE", &u->click.p.doubleMs } };
    for (size_t i = 0; i < sizeof(knobs) / sizeof(knobs[0]); i++) {
        const char* k = getenv(knobs[i].name);
        if (k && *k && atoi(k) >= 0) *knobs[i].v = atoi(k);
    }
    flatclick_reset(&u->click);
    const FlatClickParams* p = &u->click.p;
    if (!u->clickAssist) LOGEV("flat: click assist off (MLXR_FLAT_CLICK_ASSIST=0)");
    else
        LOGEV("flat: click assist on: a press within %d ms and %d.%d %% of the window's width of the last one goes out "
              "on it; a held button's pointer stays until the laser goes %d.%d %% (first %d ms), then %d.%d %%",
              p->doubleMs, p->snapPermille / 10, p->snapPermille % 10, p->deadPermille / 10, p->deadPermille % 10,
              p->holdMs, p->latePermille / 10, p->latePermille % 10);
}

#define FLAT_CLICK_LOGGED 12

// Native (1.4.0, lane flat-click): the Frame's pad's keyboard button in SteamVR's laser mode (xr/flat_padkb.h): the
// pad thread asks this for each of the Frame's pad's buttons; a toggle is taken by the presenter's loop.
// MLXR_FLAT_KB_BUTTON=a, b, x or y (the default) names SDL's button, off (or 0) none
static FlatPadKb g_padKb;          // the pad thread's
static int g_padKbButton = FLATPADKB_Y;
static atomic_int g_padKbToggles;
static atomic_int g_pmKbToggles;   // native (lane mouse-160): Y on a gamepad that is the PC's mouse

void xr_app_flat_toggle_keyboard(void) { atomic_fetch_add(&g_pmKbToggles, 1); }

static const char* flatPadButtonName(int b) {
    return b == FLATPADKB_A ? "A" : b == FLATPADKB_B ? "B" : b == FLATPADKB_X ? "X" : b == FLATPADKB_Y ? "Y" : "none";
}

_Static_assert(FLATPADKB_TRIGGER == GPSDL_FLAT_TRIGGER, "the pad thread's trigger button");

// Native (lane flatfix2): an age for the log ("never" for -1)
static const char* flatAgeText(int64_t ago, char* buf, size_t cap) {
    if (ago < 0 || ago == FLATLASER_HOVER_NEVER) snprintf(buf, cap, "never");
    else snprintf(buf, cap, "%lld ms ago", (long long)ago);
    return buf;
}

static int flatPadKbHook(void* user, int button, int down) {
    (void)user;
    FlatPadKbLaser las;
    flatlaser_mode_ages(&las.hoverAgoMs, &las.pointerAgoMs, &las.gripAgoMs);
    int why = 0;
    int r = flatpadkb_button(&g_padKb, button, down, g_padKbButton, flatNowMs(), &las, &why);
    // every press of the keyboard's button, with what decided it (the hover, gamescope's pointer, the last grip)
    if (down && button == g_padKbButton) {
        char h[32], p[32], gr[32];
        LOGEV("flat: the pad's %s %s (%s; SteamVR's laser over the window %s, gamescope's pointer moved %s, last grip "
              "press %s)", flatPadButtonName(button), r == FLATPADKB_TOGGLE ? "shows or hides the keyboard, kept from the PC"
              : "goes to the PC", flatpadkb_why(why), flatAgeText(las.hoverAgoMs, h, sizeof(h)),
              flatAgeText(las.pointerAgoMs, p, sizeof(p)), flatAgeText(las.gripAgoMs, gr, sizeof(gr)));
    }
    if (r == FLATPADKB_TOGGLE) atomic_fetch_add(&g_padKbToggles, 1);
    return r != FLATPADKB_PC;
}

static void flatPadKbStart(void) {
    const char* e = getenv("MLXR_FLAT_KB_BUTTON");
    g_padKbButton = FLATPADKB_Y;
    if (e && *e) {
        int c = e[0] | 0x20;
        g_padKbButton = c == 'a' ? FLATPADKB_A : c == 'b' ? FLATPADKB_B : c == 'x' ? FLATPADKB_X : c == 'y' ? FLATPADKB_Y : -1;
    }
    memset(&g_padKb, 0, sizeof(g_padKb));
    atomic_store(&g_padKbToggles, 0);
    atomic_store(&g_pmKbToggles, 0);
    if (g_padKbButton < 0) {
        LOGEV("flat: the pad's keyboard button off (MLXR_FLAT_KB_BUTTON=%s)", e);
        gamepadsSdlSetFlatButtonHook(NULL, NULL);
        return;
    }
    LOGEV("flat: the Frame's pad's %s shows or hides the keyboard in SteamVR's laser mode: its laser over the window, "
          "gamescope's pointer moved in the last %d s and since the last grip press, nothing but %s or Start from the pad "
          "in the last %d s; otherwise it is the PC's", flatPadButtonName(g_padKbButton), FLATPADKB_POINTER_MS / 1000,
          flatPadButtonName(g_padKbButton), FLATPADKB_GAMEPAD_MS / 1000);
    gamepadsSdlSetFlatButtonHook(flatPadKbHook, NULL);
}

// The keyboard shown or hidden for the pad's keyboard button, as the Quick Menu's Keyboard row and Hide do
static void flatPadKbTake(FlatUi* u) {
    for (int n = atomic_exchange(&g_padKbToggles, 0); n > 0; n--) {
        char why[48];
        snprintf(why, sizeof(why), "(the pad's %s)", flatPadButtonName(g_padKbButton));
        flatSetMenu(u, u->menu.page == FLATUI_KEYBOARD ? FLATUI_CLOSED : FLATUI_KEYBOARD, 0, why);
    }
    for (int n = atomic_exchange(&g_pmKbToggles, 0); n > 0; n--) {
        int page = flatui_kb_toggle(u->menu.page);
        if (page >= 0) flatSetMenu(u, page, 0, "(Y on the gamepad that is the mouse)");
    }
}

// The PC's mouse: the place to send it this pump (the click assist's), the first presses and releases logged
static void flatClickStep(FlatUi* u, int64_t now, int winW, const FlatWinEvents* we, int* x, int* y) {
    *x = we->x;
    *y = we->y;
    if (!u->clickAssist) return;
    int r = flatclick_step(&u->click, now, winW, we->x, we->y, we->buttonDown, we->buttonUp, x, y);
    if (!(r & (FLATCLICK_PRESS | FLATCLICK_RELEASE)) || u->clickLogged >= FLAT_CLICK_LOGGED) return;
    u->clickLogged++;
    const FlatClickPress* lp = &u->click.last;
    if ((r & FLATCLICK_PRESS) && lp->toPress < 0)
        LOGEV("flat: click assist: press %u at %d,%d: %s%s", u->click.presses, *x, *y, flatclick_why(lp->why),
              u->clickLogged == FLAT_CLICK_LOGGED ? "; no more logged" : "");
    else if (r & FLATCLICK_PRESS)
        LOGEV("flat: click assist: press %u at %d,%d: %s (%lld ms after the last press, %d px from it, %d px from the "
              "laser at its release)%s", u->click.presses, *x, *y, flatclick_why(lp->why), (long long)lp->sinceMs,
              lp->toPress, lp->toRelease, u->clickLogged == FLAT_CLICK_LOGGED ? "; no more logged" : "");
    if (r & FLATCLICK_RELEASE)
        LOGEV("flat: click assist: release after %lld ms, the laser went %d px from the press: %s%s",
              (long long)lp->heldMs, lp->travel, lp->dragged ? "a drag" : "a click (released at the press's place)",
              u->clickLogged == FLAT_CLICK_LOGGED ? "; no more logged" : "");
}

static int flatPad(FlatUi* u, const XrAppConfig* cfg, XrUiEvents* ev, int64_t now) {
    int row = -1;
    unsigned buttons = gamepadsSdlButtons();
    // Dev 4 on the Frame: the chord gave nothing and the log said nothing. Always said: the four held together
    int chord = (buttons & FLATUI_CHORD) == FLATUI_CHORD;
    if (chord != u->chordSeen) {
        u->chordSeen = chord;
        if (chord) LOGEV("flat: Start+Select+L1+R1 held on the pad (Quick Menu %s)", u->menu.page ? "open" : "closed");
    }
    int wasPage = u->menu.page;
    FlatUiAct act = flatui_menu_pad(&u->menu, buttons, gamepadsSdlTakePresses(), gamepadsSdlLeftX(), gamepadsSdlLeftY(),
                                    now, &row);
    if (act == FLATUI_ACT_OPENED) {
        // flatui_menu_pad opened it (from the window or the keyboard): the PC's side (the pad off the PC, the keys
        // and the keyboard let go) and the card follow
        int sel = u->menu.sel;
        u->menu.page = wasPage;
        flatSetMenu(u, FLATUI_QUICK, sel, "(Start+Select+L1+R1: Disconnect chosen)");
        u->menu.chordHeld = 1;
        return 0;
    }
    return flatMenuAct(u, cfg, ev, act, row, "(B)");
}

// Native (1.4.0): what the PC streaming offers, when it changes (the Quick Menu's Apollo rows follow).
// MLXR_TEST_FLAT_APOLLO=1 (tests): as an Apollo PC with two server commands, whatever is streaming.
static void flatHostInfo(FlatUi* u) {
    pthread_mutex_lock(&g_reqLock);
    int fresh = g_hostInfoSerial != u->hostSeen;
    u->hostSeen = g_hostInfoSerial;
    if (fresh) u->host = g_hostInfo;
    pthread_mutex_unlock(&g_reqLock);
    if (!fresh) return;
    const char* test = getenv("MLXR_TEST_FLAT_APOLLO");
    if (test && atoi(test) == 1 && !u->host.apollo) {
        memset(&u->host, 0, sizeof(u->host));
        u->host.apollo = u->host.clipRead = u->host.clipSet = 1;
        u->host.cmdCount = 2;
        snprintf(u->host.cmd[0], XR_HOST_CMD_NAME, "Sleep PC");
        snprintf(u->host.cmd[1], XR_HOST_CMD_NAME, "Lock PC");
    }
    int open = u->menu.page;
    flatui_menu_set_quick(&u->menu, u->host.apollo, flatCommandRows(u));
    if (open != u->menu.page || open != FLATUI_CLOSED) flatMenuPlace(u);
    LOGEV("flat: the PC %s Apollo (%d server commands): the Quick Menu has %d rows", u->host.apollo ? "is" : "is not",
          u->host.cmdCount, u->menu.quickCount);
}

// Native (1.4.0): the stats, once a second while they are on: the headset's words (its Compact and Minimal styles
// from the stream's totals; Full is the display's and the video's rates and the app's line)
static void flatStats(FlatUi* u, const XrAppConfig* cfg, int64_t now, int videoW, int videoH) {
    const Settings* s = cfg->settings;
    if (!s || !s->stats) {
        if (u->statsText[0]) {
            u->statsText[0] = 0;
            u->r[FLAT_R_STATS].dirty = 1;
        }
        u->statsNextMs = 0;
        u->hudPrev.valid = 0;
        return;
    }
    if (now < u->statsNextMs) return;
    double secs = u->statsAtMs > 0 && now > u->statsAtMs ? (double)(now - u->statsAtMs) / 1000.0 : 1.0;
    int first = u->statsNextMs == 0;
    u->statsAtMs = now;
    u->statsNextMs = now + 1000;
    double fps = (double)(u->pictures - u->statsPictures) / secs;
    double hz = (double)(u->presents - u->statsPresents) / secs;
    u->statsPictures = u->pictures;
    u->statsPresents = u->presents;
    if (first) {
        // The rates need a second to count: the first look only starts them (and the stream's totals)
        MlxrHudCum c0;
        memset(&c0, 0, sizeof(c0));
        u->hudPrev.valid = 0;
        if (cfg->hooks.hud && cfg->hooks.hud(cfg->hooks.user, &c0) && c0.valid) u->hudPrev = c0;
        return;
    }
    MlxrHudCum cum;
    memset(&cum, 0, sizeof(cum));
    MlxrHudFigures fig;
    memset(&fig, 0, sizeof(fig));
    int have = cfg->hooks.hud && cfg->hooks.hud(cfg->hooks.user, &cum) && cum.valid;
    if (have) {
        mlxr_hud_window(&u->hudPrev, &cum, secs, fps, &fig);
        u->hudPrev = cum;
    }
    else {
        u->hudPrev.valid = 0;
    }
    int slow = mlxr_slow_update(&u->slow, now, have && fig.valid ? &fig : NULL);
    char text[sizeof(u->statsText)];
    text[0] = 0;
    // Native (lane stats-view): the headset's Graphs are Full here, as the Stats row has it
    int style = s->stats_style > STATS_STYLE_LITE ? STATS_STYLE_FULL : s->stats_style;
    if (style != STATS_STYLE_FULL && fig.valid) {
        if (style == STATS_STYLE_LITE) mlxr_hud_lite(&fig, slow, text, sizeof(text));
        else mlxr_hud_panel(&fig, slow, NULL, (double)u->refreshHz, text, sizeof(text));
    }
    else {
        char app[768] = "";
        if (cfg->hooks.stats) cfg->hooks.stats(cfg->hooks.user, app, sizeof(app));
        int n = snprintf(text, sizeof(text), "Display %d Hz, %.0f fps\nVideo %dx%d, %.0f fps\n", u->refreshHz, hz,
                         videoW, videoH, fps);
        // The app's line, one clause a line
        for (const char* p = app; *p && n > 0 && n < (int)sizeof(text) - 2; p++) {
            if (p[0] == ';' && p[1] == ' ') {
                text[n++] = '\n';
                p++;
            }
            else {
                text[n++] = *p;
            }
        }
        if (n > 0 && n < (int)sizeof(text)) text[n] = 0;
    }
    if (strcmp(text, u->statsText) != 0) {
        snprintf(u->statsText, sizeof(u->statsText), "%s", text);
        u->r[FLAT_R_STATS].dirty = 1;
    }
}

// Letterbox: the picture's shape kept in any window
static VkRect2D flatFit(VkExtent2D ext, int pw, int ph) {
    VkRect2D r = { { 0, 0 }, ext };
    if (pw <= 0 || ph <= 0) return r;
    double sx = (double)ext.width / pw, sy = (double)ext.height / ph, s = sx < sy ? sx : sy;
    uint32_t w = (uint32_t)(pw * s + 0.5), h = (uint32_t)(ph * s + 0.5);
    if (w > ext.width) w = ext.width;
    if (h > ext.height) h = ext.height;
    r.extent = (VkExtent2D){ w ? w : 1, h ? h : 1 };
    r.offset = (VkOffset2D){ (int32_t)(ext.width - r.extent.width) / 2, (int32_t)(ext.height - r.extent.height) / 2 };
    return r;
}

// The device of the run for a flat start: through a throwaway XrInstance (no session), else the app's own when
// there is no runtime (desktop tests). The shader passes and the timeline with it.
static int flatMakeCore(const Settings* s, int videoFullRange) {
    if (g_core.made) return 0;
    // The GPU switches a VR start sets before its Vulkan instance (the Foveated rendering setting turns Valve's
    // fdm_injection layer off through the environment): this device is the one VR uses later
    {
        uint32_t n = 0;
        XrExtensionProperties* exts = NULL;
        if (XR_SUCCEEDED(xrEnumerateInstanceExtensionProperties(NULL, 0, &n, NULL)) && n > 0 && n < 1024) {
            exts = calloc(n, sizeof(*exts));
            if (exts) {
                for (uint32_t i = 0; i < n; i++) exts[i].type = XR_TYPE_EXTENSION_PROPERTIES;
                if (XR_FAILED(xrEnumerateInstanceExtensionProperties(NULL, n, &n, exts))) n = 0;
            }
            else {
                n = 0;
            }
        }
        else {
            n = 0;
        }
        gpuSwitchesAtStart(exts, n, s);
        free(exts);
    }
    uint32_t nImp = 0;
    const char* const* imp = mlxr_vkimp_device_extensions(&nImp);
    xr_vk_want_window(1);
    XrVk vk;
    memset(&vk, 0, sizeof(vk));
    int made = -1;
    const char* ext = XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
    snprintf(ici.applicationInfo.applicationName, sizeof(ici.applicationInfo.applicationName), "Moonlight XR for Frame");
    snprintf(ici.applicationInfo.engineName, sizeof(ici.applicationInfo.engineName), "mlxr");
    ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ici.enabledExtensionCount = 1;
    ici.enabledExtensionNames = &ext;
    XrInstance inst = XR_NULL_HANDLE;
    if (XR_SUCCEEDED(xrCreateInstance(&ici, &inst))) {
        XrSystemGetInfo sgi = { XR_TYPE_SYSTEM_GET_INFO };
        sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId sys = 0;
        if (XR_SUCCEEDED(xrGetSystem(inst, &sgi, &sys))) made = xr_vk_create(inst, sys, imp, nImp, &vk);
        xrDestroyInstance(inst);
        LOGEV("flat: device made through a throwaway XrInstance (no session): %s", made == 0 ? "yes" : "no");
    }
    if (made != 0) {
        LOGEV("flat: no runtime: the device is the app's own");
        made = xr_vk_create_local(imp, nImp, &vk);
    }
    if (made != 0) return -1;
    if (!vk.deviceSwapchain) {
        LOGE("flat: the device has no swapchain extension");
        xr_vk_destroy(&vk);
        return -1;
    }
    MlxrPassesInfo pi;
    memset(&pi, 0, sizeof(pi));
    pi.phys = vk.phys;
    pi.device = vk.device;
    pi.nv12 = 1;
    pi.nv12Chroma = MLXR_CHROMA_LEFT;
    pi.atlasAnisotropy = ROOM_ANISOTROPY_MAX;
    pi.nv12FullRange = videoFullRange;
    MlxrPasses* passes = NULL;
    if (mlxr_passes_create(&pi, &passes) != 0) {
        xr_vk_destroy(&vk);
        return -1;
    }
    VkSemaphoreTypeCreateInfo st = { VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
    st.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    sci.pNext = &st;
    VkSemaphore tl = VK_NULL_HANDLE;
    vkCreateSemaphore(vk.device, &sci, NULL, &tl);
    // The passes' white image (mlxr_passes_prepare), once
    VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    pci.queueFamilyIndex = vk.queueFamily;
    VkCommandPool pool = VK_NULL_HANDLE;
    vkCreateCommandPool(vk.device, &pci, NULL, &pool);
    VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cai.commandPool = pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(vk.device, &cai, &cmd);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    vkBeginCommandBuffer(cmd, &bi);
    mlxr_passes_prepare(passes, cmd);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    vkQueueSubmit(vk.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(vk.queue);
    vkDestroyCommandPool(vk.device, pool, NULL);
    memset(&g_core, 0, sizeof(g_core));
    g_core.made = 1;
    g_core.vk = vk;
    g_core.passes = passes;
    g_core.vd.timeline = tl;
    return 0;
}

// This thread's CPUs as the kernel lists them ("3-7")
static void flatThreadCpus(char* out, size_t cap) {
    FILE* f = fopen("/proc/thread-self/status", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "Cpus_allowed_list:", 18) == 0) {
            const char* p = line + 18;
            while (*p == ' ' || *p == '\t') p++;
            snprintf(out, cap, "%s", p);
            size_t n = strlen(out);
            while (n && (out[n - 1] == '\n' || out[n - 1] == ' ')) out[--n] = 0;
            break;
        }
    }
    fclose(f);
}

// What this frame would show, for flatui_draw_due
static void flatDrawnOf(const FlatUi* u, int have, const MlxrVideo* mv, const VkRect2D* fit, float dim,
                        const FlatUiPicture* look, FlatUiDrawn* d) {
    memset(d, 0, sizeof(*d));
    if (have) {
        for (int i = 0; i < 3; i++) d->planes[i] = (uint64_t)(uintptr_t)mv->planes[i];
        d->picture = (int)mv->kind + 1;
        d->videoW = (int)mv->width;
        d->videoH = (int)mv->height;
        d->texW = (int)mv->texWidth;
        d->texH = (int)mv->texHeight;
        d->colour = mv->colour;
        d->hdr[0] = mv->hdrBlack;
        d->hdr[1] = mv->hdrSaturationLess1;
        d->peak = mv->hdrPeak;
        d->white = mv->hdrWhite;
        d->x = fit->offset.x;
        d->y = fit->offset.y;
        d->w = (int)fit->extent.width;
        d->h = (int)fit->extent.height;
        d->dim = dim;
        d->look = *look;
    }
    _Static_assert(FLAT_REGIONS <= FLATUI_BOXES, "an overlay has no box");
    for (int i = 0; i < FLAT_REGIONS; i++) {
        const FlatRegion* r = &u->r[i];
        if (!r->on || !r->valid) continue;
        d->box[i].shown = 1;
        d->box[i].blend = r->blend;
        d->box[i].x = r->x;
        d->box[i].y = r->y;
        d->box[i].w = r->w;
        d->box[i].h = r->h;
    }
}

int xr_flat_run(const XrAppConfig* cfg) {
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    if (g_runs++ == 0) {
        atomic_store(&g_quit, 0);
        atomic_store(&g_streaming, cfg->startStreaming);
    }
    if (atomic_load(&g_switchTo) == XR_APP_SWITCH_FLAT) atomic_store(&g_switchTo, 0); // this is that switch
    if (flatMakeCore(cfg->settings, cfg->videoFullRange) != 0) {
        LOGE("flat: no Vulkan device with a window swapchain");
        return 1;
    }
    if (!g_core.passes) {
        LOGE("flat: the device of the run has no shader passes");
        return 1;
    }
    XrVk* vk = &g_core.vk;
    Video* vd = &g_core.vd;
    int openW = cfg->videoWidth, openH = cfg->videoHeight;
    if (cfg->settings) xrStream3dWholeSize(cfg->settings, openW, openH, &openW, &openH);   // native (lane detect-160)
    if (flatwin_open(vk, openW, openH) != 0) return 1;
    // Steam Input's pad of the Frame's controllers (the theater's grip mode) goes to the PC here, as a physical pad.
    // Flip face buttons as in VR: the setting, for that pad and gamepad mode's alike (a flat start never ran VR's
    // settings, so its "pad output ready" line said off whatever the setting was)
    if (cfg->settings) {
        xrPadBridgeSetFlip(cfg->settings->flip_face_buttons);
        gamepadsSetFlipFaceButtons(cfg->settings->flip_face_buttons);
    }
    gamepadsSdlFlatWindow(1);
    flatPadKbStart();
    // gamescope's X screen for this app (which the fullscreen window fills) to the stream's size, live
    flatmode_set(openW, openH);

    int rc = 1;
    uint64_t frames = 0;
    // The swapchain's image a refresh with nothing to draw kept for the next one (`acquired` signalled, not waited on)
    uint32_t idx = 0;
    int holding = 0;
    FlatWin w;
    memset(&w, 0, sizeof(w));
    FlatUi u;
    memset(&u, 0, sizeof(u));
    u.hover = -1;
    u.picDrag = -1;
    u.cfg = cfg;
    u.font = ui_font_default();
    u.kbFocus = -1;
    u.hostSeen = ~0u;
    u.refreshHz = 60;
    kbfInit(&u.kb);
    if (cfg->settings) xrLanguageStart(cfg->settings);   // before the menu is drawn, and before the overlays' worker
    if (flatKbMap(&u) == KB_MAP_KOREAN && !kbfHangulFont()) {   // a flat start never ran VR's settings, which do this
        char msg[640];
        ui_kb_hangul_start(msg, sizeof(msg));
        LOGI("%s", msg);
    }
    flatClickInit(&u);
    if (cfg->settings) kbfSetHoldMs(&u.kb, cfg->settings->keyboard_hold_ms); // the headset's hold time for a lock
    mlxr_slow_init(&u.slow);
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    {
        VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = vk->queueFamily;
        vkCreateCommandPool(vk->device, &pci, NULL, &pool);
        VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        vkAllocateCommandBuffers(vk->device, &cai, &cmd);
        VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(vk->device, &fci, NULL, &fence);
        VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        vkCreateSemaphore(vk->device, &si, NULL, &acquired);
    }
    flatui_menu_init(&u.menu, FLAT_KEYS);
    if (!pool || !cmd || !fence || !acquired) {
        LOGE("flat: GPU objects could not be made");
        goto done;
    }
    if (flatwin_swapchain(vk, &w) < 0) goto done;
    u.format = w.format;
    flatWorkerStart();
    if (flatLayout(vk, &u, w.extent) != 0) goto done;

    pthread_mutex_lock(&g_reqLock);
    g_running = 1;
    pthread_mutex_unlock(&g_reqLock);
    // Sound and the input to the PC follow the focus the hooks are told: the flat window has them for as long as it
    // shows (the theater's focus comes and goes with the dashboard; a switch must never leave the sound muted)
    if (cfg->hooks.focus) cfg->hooks.focus(cfg->hooks.user, 1);

    const char* pacingEnv = getenv("MLXR_VIDEO_PACING");
    MlxrPaceMode paceMode = mlxr_pace_mode_parse(pacingEnv);
    int64_t start = flatNowMs(), lastStats = start;
    uint64_t presents = 0, newPictures = 0, kept = 0;
    FlatUiDrawn drawn; // the last present's
    memset(&drawn, 0, sizeof(drawn));
    int64_t drawnAt = start;
    int shown = 0, faded = 0, exitAsked = 0;
    // Tests and the headset probe: MLXR_TEST_FLAT_RESIZE=WxH,WxH,... resizes the window every 2 s once the picture
    // shows (a fullscreen window leaves fullscreen first; MLXR_FLAT_FULLSCREEN=0 starts it as a plain window)
    const char* resizeTest = getenv("MLXR_TEST_FLAT_RESIZE");
    // Tests: MLXR_TEST_FLAT_ACQUIRE_TIMEOUTS=N: N acquires (from the 30th frame) time out, 0.1 s each
    int acquireTimeouts = getenv("MLXR_TEST_FLAT_ACQUIRE_TIMEOUTS") ? atoi(getenv("MLXR_TEST_FLAT_ACQUIRE_TIMEOUTS")) : 0;
    int skippedAcquires = 0;
    int oddResults = 0; // unexpected acquire or present results in a row (the swapchain made again each time)
    int64_t resizeAt = 0;
    int forceRedraw = vd->heldValid || vd->swValid; // the frame held across the switch, before a new one comes
    int lastX = -1, lastY = -1;
    int64_t paceDeadline = 0;
    int rateSaid = 0;
    // Native (lane flat-perf): where each turn's time goes, for the 5 s line (flatui_timing_*)
    FlatUiTiming tim;
    memset(&tim, 0, sizeof(tim));
    double part[FLATUI_T_PARTS];
    memset(part, 0, sizeof(part));
    int64_t prevTop = 0;
    unsigned kbUploadsFull = 0, kbUploadsParts = 0;
    LOGEV("flat: presenter up (window %ux%u, held frame %s, importer resets so far %llu)", w.extent.width,
          w.extent.height, vd->heldValid ? "yes" : vd->swValid ? "software" : "none",
          (unsigned long long)g_core.importsDropped);

    while (1) {
        mlxr_crash_heartbeat();   // as the VR loop: a flat loop that stops here is a freeze
        {
            int64_t top = nowNs();
            if (prevTop) {
                part[FLATUI_T_LOOP] = (double)(top - prevTop) / 1e6;
                flatui_timing_add(&tim, part, top / 1000000);
            }
            prevTop = top;
            memset(part, 0, sizeof(part));
        }
        int64_t now = flatNowMs();
        if (atomic_load(&g_quit) || (cfg->seconds > 0 && (now - start) / 1000.0 > cfg->seconds) || exitAsked) {
            rc = 0;
            break;
        }
        if (atomic_load(&g_switchTo) == XR_APP_SWITCH_VR) {
            LOGEV("flat: leaving the flat window for VR");
            rc = XR_APP_SWITCH_VR;
            break;
        }
        // The mailbox: a stop of the stream, notices
        pthread_mutex_lock(&g_reqLock);
        int release = g_releaseAsked;
        g_releaseAsked = 0;
        unsigned serial = g_releaseSerial;
        int nNotices = g_noticeCount;
        char notices[4][160];
        memcpy(notices, g_notices, sizeof(notices));
        g_noticeCount = 0;
        pthread_mutex_unlock(&g_reqLock);
        if (nNotices > 0) {
            snprintf(u.toast, sizeof(u.toast), "%s", notices[nNotices - 1]);
            u.toastUntilMs = now + FLAT_TOAST_MS;
            u.r[0].dirty = 1;
        }
        if (release) {
            vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
            vkDeviceWaitIdle(vk->device);
            hwDestroy(vk, vd);
            vd->swValid = 0;
            AVFrame* stale = cfg->video ? frame_slot_take(cfg->video) : NULL;
            av_frame_free(&stale);
            shown = 0;
            LOGEV("flat: video released (stream stopped)");
            pthread_mutex_lock(&g_reqLock);
            g_releaseDone = serial;
            pthread_cond_broadcast(&g_reqDone);
            pthread_mutex_unlock(&g_reqLock);
        }

        // The window's events
        int64_t tEv = nowNs();
        FlatWinEvents we;
        flatwin_pump(&we);
        XrUiEvents ev;
        memset(&ev, 0, sizeof(ev));
        if (we.closeAsked) {
            // The window's close (gamescope or a desktop): as the bar's exit in VR
            LOGEV("flat: window close asked: ending as the exit does");
            ev.exitConfirmed = 0;
            atomic_store(&g_quit, 1);
        }
        if (resizeTest && *resizeTest && shown && now >= resizeAt) {
            if (resizeAt) {
                int rw = 0, rh = 0;
                if (sscanf(resizeTest, "%dx%d", &rw, &rh) == 2) {
                    LOGEV("flat: test resize to %dx%d", rw, rh);
                    flatwin_test_resize(rw, rh);
                }
                resizeTest = strchr(resizeTest, ',');
                if (resizeTest) resizeTest++;
            }
            resizeAt = now + 2000;
        }
        if (we.resized) w.stale = 1;
        if (we.window) forceRedraw = 1; // uncovered, shown again: whatever the compositor kept of it
        if (we.focus >= 0) LOGEV("flat: window focus %s (sound and input stay on)", we.focus ? "gained" : "lost");
        // Native (1.4.0, lane fullkb): no key release comes once the focus has gone, so a Ctrl or Alt held from the
        // window (Full Keyboard's) would stay down on the PC: everything the window holds there is let go
        if (we.focus == 0) flatKeysRelease(&u);
        if (we.x >= 0) {
            lastX = we.x;
            lastY = we.y;
        }
        flatHostInfo(&u);
        int listOpen = u.menu.page != FLATUI_CLOSED && u.menu.page != FLATUI_KEYBOARD;
        int kbOpen = u.menu.page == FLATUI_KEYBOARD;
        // The keyboard takes the pointer over itself, and while it holds a key the pointer pressed
        int kbPointer = kbOpen && (u.kbMouseHeld || (lastX >= 0 && flatui_kb_inside(&u.kl, lastX, lastY)));
        int pw = vd->heldValid ? (int)vd->held.width : vd->swValid ? vd->planeW : cfg->videoWidth;
        int ph = vd->heldValid ? (int)vd->held.height : vd->swValid ? vd->planeH : cfg->videoHeight;
        // Native (lane detect-160): in the shape [screen] shape asks for; pw x ph stays the picture as sent
        int shapeW = pw, shapeH = ph;
        if (cfg->settings) xrStream3dWholeSize(cfg->settings, pw, ph, &shapeW, &shapeH);
        VkRect2D fit = flatFit(w.extent, shapeW, shapeH);
        flatmode_set(shapeW, shapeH); // the picture's size changed (the stream's own, once frames come): gamescope's follows
        // The window's pointer: hidden over the picture (the PC draws its own), shown over the bars and the menu
        flatwin_cursor(flatui_cursor_shown(listOpen || kbPointer, lastX, lastY, fit.offset.x, fit.offset.y,
                                           (int)fit.extent.width, (int)fit.extent.height));
        int switched = 0;
        // The click assist is for the PC's mouse only: the keyboard and the Quick Menu forget it
        if ((kbPointer || listOpen) && u.clickAssist && (u.click.presses || u.click.pinned)) flatclick_reset(&u.click);
        if (kbPointer || listOpen) { // a button the PC got down still gets its up
            unsigned ups = flatui_buttons_up(&u.pcButtons, we.buttonUp);
            for (int bn = 1; bn <= 3; bn++)
                if ((ups & (1u << bn)) && cfg->hooks.button) cfg->hooks.button(cfg->hooks.user, bn, 0);
        }
        if (kbPointer) {
            // Native (1.4.0): the keyboard: the key under the pointer has the focus, a click presses it (down with
            // the button, up with its release, wherever that is)
            int key = lastX >= 0 ? flatui_kb_key_at(&u.kl, flatKbMap(&u), lastX, lastY) : -1;
            if (we.mouseMoved && key >= 0 && key != u.kbFocus) {
                u.kbFocus = key;
                u.r[FLAT_R_KB].dirty = 1;
            }
            if (we.buttonDown[1] && key >= 0 && kbfHeld(&u.kb, 0) < 0) {
                u.kbFocus = key;
                u.kbMouseHeld = 1;
                flatKbPress(&u, key, nowNs());
            }
            if (we.buttonUp[1] && u.kbMouseHeld) {
                u.kbMouseHeld = 0;
                flatKbRelease(&u, nowNs());
            }
        }
        else if (listOpen) {
            // The mouse on the card: the row under it lit, a click chooses it; a click off the card closes it
            int row = lastX >= 0 ? flatui_menu_row_at(&u.ml, lastX, lastY) : -1;
            if (u.menu.page != FLATUI_PICTURE) u.picDrag = -1;
            if (u.picDrag >= 0) row = u.picDrag; // a track held keeps its row lit
            if (row != u.hover) {
                u.hover = row;
                u.r[1].dirty = 1;
            }
            // Native (lane qmpic): a Picture track pressed or dragged takes the value under the pointer, as the
            // headset's drag does (written when it is let go)
            if (u.picDrag >= 0 && cfg->settings) {
                int id = flatui_menu_pic_id(&u.menu, u.picDrag);
                if (we.mouseMoved || we.buttonUp[1]) {
                    float x0, x1;
                    flatui_menu_track_span(&u.ml, &x0, &x1);
                    float t = x1 > x0 ? ((float)(lastX - u.ml.x) - x0) / (x1 - x0) : 0.0f;
                    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
                    flatPicChanged(&u, id, flatui_pic_set_at(cfg->settings, id, t), "(dragged)");
                }
                if (we.buttonUp[1]) {
                    u.picDrag = -1;
                    if (u.picSaveAtMs) flatPicSave(&u, "(drag let go)");
                }
            }
            else if (we.buttonDown[1]) {
                float t = u.menu.page == FLATUI_PICTURE && row >= 0 && flatui_pic_is_track(flatui_menu_pic_id(&u.menu, row))
                              ? flatui_menu_track_at(&u.ml, row, lastX, lastY) : -1.0f;
                if (t >= 0.0f && cfg->settings) {
                    int id = flatui_menu_pic_id(&u.menu, row);
                    u.picDrag = row;
                    u.menu.sel = row;
                    flatPicChanged(&u, id, flatui_pic_set_at(cfg->settings, id, t), "(pressed)");
                    u.r[FLAT_R_MENU].dirty = 1;
                }
                else if (row >= 0) switched = flatChoose(&u, cfg, row, &ev) == XR_APP_SWITCH_VR;
                else if (!flatui_menu_inside(&u.ml, lastX, lastY)) flatSetMenu(&u, FLATUI_CLOSED, 0, "(clicked outside)");
            }
        }
        else {
            // The pointer over the picture is the PC's mouse (the theater's laser comes as X11 pointer events), at the
            // click assist's place (the press's while a button is held still, a double click's second press on the
            // first), sent before the buttons
            int ax = -1, ay = -1;
            flatClickStep(&u, tEv / 1000000, (int)w.extent.width, &we, &ax, &ay); // the pump's time
            if (ax >= 0 && ax >= fit.offset.x && ay >= fit.offset.y && ax < fit.offset.x + (int)fit.extent.width
                && ay < fit.offset.y + (int)fit.extent.height && cfg->hooks.pointer && pw > 0 && ph > 0) {
                int px = (int)((int64_t)(ax - fit.offset.x) * pw / fit.extent.width);
                int py = (int)((int64_t)(ay - fit.offset.y) * ph / fit.extent.height);
                cfg->hooks.pointer(cfg->hooks.user, px, py, pw, ph);
            }
            for (int bn = 1; bn <= 3; bn++) {
                if (we.buttonDown[bn] && cfg->hooks.button) {
                    u.pcButtons |= 1u << bn;
                    cfg->hooks.button(cfg->hooks.user, bn, 1);
                }
                if (we.buttonUp[bn] && cfg->hooks.button) {
                    u.pcButtons &= ~(1u << bn);
                    cfg->hooks.button(cfg->hooks.user, bn, 0);
                }
            }
            if (we.wheel && cfg->hooks.scroll)
                cfg->hooks.scroll(cfg->hooks.user, flatui_wheel(we.wheel, cfg->settings && cfg->settings->reverse_scroll_sticks));
        }
        // The keys that type nothing and the text (SteamVR's keyboard through gamescope, ui/flat_ui.h), in order: the
        // menu's while it is open (Up, Down, Enter, Esc), else the PC's
        for (int k = 0; k < we.nInputs && !switched; k++) {
            const FlatWinInput* in = &we.inputs[k];
            if (u.menu.page != FLATUI_CLOSED && u.menu.page != FLATUI_KEYBOARD) {
                int row = -1;
                if (in->vk && in->down)
                    switched = flatMenuAct(&u, cfg, &ev, flatui_menu_key(&u.menu, in->vk, &row), row, "(Esc)") == XR_APP_SWITCH_VR;
                continue;
            }
            if (u.compose.active) {
                // "Send to PC" types into its field: SteamVR's keyboard's text too; Enter sends, Esc gives up
                if (!in->vk) flatComposeText(&u, in->text);
                else if (in->down && in->vk == 0x0D) flatComposeEnd(&u, 1, "(Enter)");
                else if (in->down && in->vk == 0x1B) flatComposeEnd(&u, 0, "(Esc)");
                else if (in->down && in->vk == 0x08 && xrHostComposeKey(&u.compose, 8)) u.r[FLAT_R_KB].dirty = 1;
                continue;
            }
            if (in->vk) flatKeySend(&u, in->vk, in->down, in->mods);
            else if (cfg->hooks.flatText) cfg->hooks.flatText(cfg->hooks.user, in->text);
        }
        if (!switched) flatPadKbTake(&u);
        if (!switched && flatPad(&u, cfg, &ev, now) == XR_APP_SWITCH_VR) switched = 1;
        if (switched) continue; // the loop's top takes it
        // The keyboard's held key repeats and a held modifier locks (the headset's Full keyboard's rules)
        if (u.menu.page == FLATUI_KEYBOARD && kbfHeld(&u.kb, 0) >= 0) {
            KbfEvent kev;
            int key = kbfHeld(&u.kb, 0), before = kbfDownMods(&u.kb);
            kbfTick(&u.kb, 0, nowNs(), &kev);
            flatKbEmit(&u, &kev, key);
            if (kbfDownMods(&u.kb) != before || kev.kind != KBF_EV_NONE) flatKbMods(&u);
        }
        // Native (lane qmpic): the Picture page's HDR rows follow the picture (HDR or not); its changes written once
        // they stop
        {
            int hdr = flatHdrShown();
            if (hdr != u.picHdr) {
                u.picHdr = hdr;
                flatui_menu_set_picture(&u.menu, hdr);
                if (u.menu.page == FLATUI_PICTURE) {
                    if (u.picDrag >= 0) u.picDrag = -1;
                    flatMenuPlace(&u);
                }
                LOGEV("flat: the picture is %s: the Picture page %s HDR's rows", hdr ? "HDR" : "not HDR",
                      hdr ? "shows" : "hides");
            }
            if (u.picSaveAtMs && now >= u.picSaveAtMs && u.picDrag < 0) flatPicSave(&u, "(changed)");
        }
        u.refreshHz = w.refreshHz > 0 ? w.refreshHz : 60;
        u.picW = pw;
        u.picH = ph;
        flatStats(&u, cfg, now, pw, ph);
        ev.pictureShown = shown;
        XrUiLauncher show;
        memset(&show, 0, sizeof(show));
        if (cfg->hooks.ui) cfg->hooks.ui(cfg->hooks.user, &ev, &show);
        else if (ev.exitConfirmed || ev.disconnectConfirmed) exitAsked = 1;
        part[FLATUI_T_EVENTS] += (double)(nowNs() - tEv) / 1e6;

        // ---- this frame's GPU work
        if ((w.stale && !holding) || !w.swapchain) { // (a kept image is drawn and presented first)
            int sr = flatwin_swapchain(vk, &w);
            if (sr < 0) break;
            if (sr > 0) {
                struct timespec ts = { 0, 16000000 };
                nanosleep(&ts, NULL);
                continue;
            }
            u.format = w.format;
            if (flatLayout(vk, &u, w.extent) != 0) {
                LOGE("flat: the menu's staging buffer could not be made");
                break;
            }
            forceRedraw = 1;
            if (!rateSaid && cfg->fps > w.refreshHz + 1) {
                // A stream started in VR at a higher rate keeps it: a running stream can't be asked for fewer frames
                // without starting it again, which can end the app on the PC (rateRematch never restarts either)
                rateSaid = 1;
                LOGEV("flat: the stream runs at up to %d fps, the window refreshes at %d Hz: the newest picture is shown "
                      "each refresh and the rest dropped (the stream's rate stays: starting the stream again matches it)",
                      cfg->fps, w.refreshHz);
            }
            {
                VkRect2D f = flatFit(w.extent, shapeW, shapeH);
                LOGEV("flat: window %ux%u, picture %dx%d at %d,%d %ux%u", w.extent.width, w.extent.height, pw, ph,
                      f.offset.x, f.offset.y, f.extent.width, f.extent.height);
            }
        }
        // Once per refresh (gamescope's WSI overrides FIFO, so a present doesn't wait for one): the pacer below then
        // sees one call a refresh and the newest picture is taken after the wait
        int64_t tRef = nowNs();
        {
            paceDeadline = flatui_pace_next(paceDeadline, nowNs(), w.refreshHz);
            struct timespec dl = { (time_t)(paceDeadline / 1000000000LL), (long)(paceDeadline % 1000000000LL) };
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &dl, NULL) == EINTR) {}
        }
        int64_t tFence = nowNs();
        part[FLATUI_T_REFRESH] = (double)(tFence - tRef) / 1e6;
        vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
        if (vd->imp) mlxr_vkimp_poll(vd->imp);
        int64_t tAcq = nowNs();
        part[FLATUI_T_FENCE] = (double)(tAcq - tFence) / 1e6;
        VkResult ar = VK_SUCCESS;
        if (acquireTimeouts > 0 && frames >= 30 && !holding) {
            acquireTimeouts--; // tests (MLXR_TEST_FLAT_ACQUIRE_TIMEOUTS): as a compositor that holds every image
            struct timespec ts = { 0, 100000000L };
            nanosleep(&ts, NULL);
            ar = VK_TIMEOUT;
        }
        else if (!holding) {
            ar = vkAcquireNextImageKHR(vk->device, w.swapchain, 1000000000ull, acquired, VK_NULL_HANDLE, &idx);
        }
        int64_t tRec = nowNs();
        part[FLATUI_T_ACQUIRE] = (double)(tRec - tAcq) / 1e6;
        if (ar == VK_TIMEOUT || ar == VK_NOT_READY) {
            // No image within the second (the compositor holds them, a hidden window): this frame skipped, the
            // semaphore untouched
            if (skippedAcquires++ % 10 == 0) LOGW("flat: no swapchain image within 1 s (%d): frame skipped", (int)ar);
            continue;
        }
        if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
            w.stale = 1;
            continue;
        }
        if (ar == VK_ERROR_DEVICE_LOST || ar == VK_ERROR_SURFACE_LOST_KHR || ar == VK_ERROR_OUT_OF_HOST_MEMORY
            || ar == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
            LOGE("flat: vkAcquireNextImageKHR failed (%d)", (int)ar);
            break;
        }
        if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
            // Anything else (full-screen exclusive lost, ...): the swapchain made again
            LOGW("flat: vkAcquireNextImageKHR returned %d: swapchain made again", (int)ar);
            if (++oddResults > 3) {
                LOGE("flat: vkAcquireNextImageKHR keeps returning %d", (int)ar);
                break;
            }
            w.stale = 1;
            continue;
        }
        holding = 1;
        if (idx >= w.count) {
            LOGE("flat: swapchain image %u of %u", idx, w.count);
            break;
        }
        if (ar == VK_SUBOPTIMAL_KHR) w.stale = 1;

        // The picture: a new hardware frame, a new software frame, or the one held (the swapchain image has none of it).
        // An image is there by now: what is taken here is drawn and presented
        int64_t tVid = nowNs();
        flatHdrPush(&u, cfg); // native (lane qmpic): HDR's look as the settings have it, before a frame is read
        HwVideo* hv = hw_video_current();
        if (hv != vd->src) {
            vkDeviceWaitIdle(vk->device);
            hwDestroy(vk, vd);
            if (hv) {
                mlxr_vkimp_config ic;
                memset(&ic, 0, sizeof(ic));
                ic.phys = vk->phys;
                ic.device = vk->device;
                ic.queue_family = vk->queueFamily;
                ic.release = hwReleaseCb;
                ic.release_user = hv;
                ic.linear_filter = true;
                ic.ten_bit = vk->tenBit != 0; // native (lane hdr10)
                if (mlxr_vkimp_create(&ic, &vd->imp) == 0) g_core.importsMade++;
                else vd->imp = NULL;
                vd->src = hv;
                LOGEV("flat: hardware video: importer %s", vd->imp ? "ready" : "failed");
            }
        }
        MlxrVideo mv;
        memset(&mv, 0, sizeof(mv));
        int have = 0, hwNew = 0, heldSampled = 0;
        const mlxr_vkimp_image* himg = NULL;
        mlxr_vframe hf;
        if (vd->imp) {
            if (hw_video_format_change_pending(hv)) {
                vkDeviceWaitIdle(vk->device);
                hwDropImports(vk, vd);
                hw_video_format_change_done(hv);
            }
            if (hw_video_take_refresh(hv, paceMode, w.refreshHz, (uint64_t)nowNs(), &hf)) {
                himg = mlxr_vkimp_get(vd->imp, &hf);
                if (!hwVideoOf(vk, vd, g_core.passes, himg, &hf, &mv)) { // native (lane hdr10): NV12 or 10-bit
                    hw_video_release(hv, &hf);
                    himg = NULL;
                }
                else {
                    have = hwNew = 1;
                }
            }
            if (!have && vd->heldValid) {
                himg = mlxr_vkimp_get(vd->imp, &vd->held);
                if (hwVideoOf(vk, vd, g_core.passes, himg, &vd->held, &mv)) // native (lane hdr10): NV12 or 10-bit
                    have = heldSampled = 1;
            }
        }
        AVFrame* f = cfg->video ? frame_slot_take(cfg->video) : NULL;
        int swNew = !have && f && swPlanes(vk, vd, f) == 0;
        if (swNew) {
            newPictures++;
            u.pictures++;
            have = 2;
        }
        else {
            av_frame_free(&f);
        }
        if (!have && vd->swValid) have = 2;
        if (have == 2) {
            mv.kind = MLXR_VIDEO_YUV420P;
            mv.planes[0] = vd->planes[0].view;
            mv.planes[1] = vd->planes[1].view;
            mv.planes[2] = vd->planes[2].view;
            mv.width = (uint32_t)vd->planeW;
            mv.height = (uint32_t)vd->planeH;
            mv.chroma = MLXR_CHROMA_LEFT;
        }
        part[FLATUI_T_VIDEO] = (double)(nowNs() - tVid) / 1e6;
        if (have) {
            shapeW = (int)mv.width;
            shapeH = (int)mv.height;
            if (cfg->settings) xrStream3dWholeSize(cfg->settings, shapeW, shapeH, &shapeW, &shapeH);
            fit = flatFit(w.extent, shapeW, shapeH);
        }
        // Dimmed under the Quick Menu's card (native, lane qmpic: not under the Picture page's, which shows what it
        // changes)
        float dim = u.menu.page != FLATUI_CLOSED && u.menu.page != FLATUI_KEYBOARD && u.menu.page != FLATUI_PICTURE ? FLAT_DIM
                                                                                                                    : 1.0f;
        // Native (lane qmpic): the headset's picture grade and sharpening, live from the settings (the Picture page's or
        // the headset's)
        FlatUiPicture pic;
        memset(&pic, 0, sizeof(pic));
        if (have) flatPicture(&u, cfg, &pic);

        // The overlay boxes: the worker's finished drawings landed, new ones asked for
        int64_t tUi = nowNs();
        int landed = flatLand(&u);
        u.r[FLAT_R_TOAST].on = u.toast[0] && now < u.toastUntilMs && u.r[FLAT_R_TOAST].w > 0;
        u.r[FLAT_R_MENU].on = u.menu.page != FLATUI_CLOSED && u.menu.page != FLATUI_KEYBOARD && u.r[FLAT_R_MENU].w > 0;
        u.r[FLAT_R_KB].on = u.menu.page == FLATUI_KEYBOARD && u.r[FLAT_R_KB].w > 0 && u.kbI.view;
        u.r[FLAT_R_STATS].on = u.statsText[0] && u.r[FLAT_R_STATS].w > 0 && u.statsI.view;
        int anyOverlay = 0;
        for (int i = 0; i < FLAT_REGIONS; i++) {
            FlatRegion* r = &u.r[i];
            if (!r->on) continue;
            if (r->dirty) {
                flatAsk(&u, i);
                r->dirty = 0;
            }
            if (i != FLAT_R_KB && i != FLAT_R_STATS && !r->blend && r->valid && r->nSpans > 0) anyOverlay = 1;
        }
        part[FLATUI_T_UI] = (double)(nowNs() - tUi) / 1e6;

        // A refresh with nothing new to show leaves the window as it is: no GPU work, no present, the image kept for the
        // next one
        FlatUiDrawn next;
        flatDrawnOf(&u, have, &mv, &fit, dim, &pic, &next);
        int must = hwNew || swNew || landed || forceRedraw || w.stale || frames < FLAT_FIRST_PRESENTS || !shown;
        u.presents++; // the Stats box's: the refreshes the window kept up with
        if (!flatui_draw_due(&drawn, &next, must, now - drawnAt)) {
            kept++;
            goto turned;
        }
        memcpy(&drawn, &next, sizeof(drawn));
        drawnAt = now;
        vkResetFences(vk->device, 1, &fence);
        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bi);
        if (swNew) swUploadRaw(vd, cmd, f);
        av_frame_free(&f);
        // The window's image: black where the picture leaves any of it, else not cleared (the warp writes every pixel of
        // its rectangle, but draws nothing at all when its pipeline can't be made)
        int clear = flatui_clear_due(have, (int)w.extent.width, (int)w.extent.height, fit.offset.x, fit.offset.y,
                                     (int)fit.extent.width, (int)fit.extent.height)
                    || mlxr_passes_warm(g_core.passes, MLXR_PASS_WARP, mv.kind, w.format, VK_FORMAT_UNDEFINED) != 0;
        VkImage img = w.images[idx];
        // (the source stage is the acquire semaphore's wait stage, so the transition waits for the present engine)
        xr_vk_image_barrier(cmd, img, VK_IMAGE_LAYOUT_UNDEFINED,
                            clear ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0,
                            clear ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT,
                            clear ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        if (clear) {
            VkClearColorValue black = { { 0, 0, 0, 1 } };
            VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
            xr_vk_image_barrier(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        }
        if (have) {
            if (himg) mlxr_vkimp_cmd_acquire(vd->imp, cmd, himg, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            if (himg && hwNew) hdrPeakMeasure(vk, vd, cmd, &mv); // native (lane hdr10)
            MlxrTarget tg;
            memset(&tg, 0, sizeof(tg));
            tg.view = w.views[idx];
            tg.format = w.format;
            tg.rect = fit;
            MlxrWarpParams wp;
            memset(&wp, 0, sizeof(wp));
            wp.video = mv;
            wp.tint[0] = wp.tint[1] = wp.tint[2] = dim;
            wp.srcInset = -1.0f;
            wp.gradeOn = pic.gradeOn;
            memcpy(wp.grade, pic.grade, sizeof(wp.grade));
            wp.sharpen = sharpenFor(pic.sharpen);
            mlxr_pass_warp(g_core.passes, cmd, &tg, &wp);
            if (himg) mlxr_vkimp_cmd_release(vd->imp, cmd, himg, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            if (hwNew) newPictures++;
            if (hwNew) u.pictures++;
            forceRedraw = 0;
        }

        // The overlay boxes, over the picture
        tUi = nowNs();
        // The stats box over the picture (under the keyboard), the picture showing through it: its box (the spans'
        // bounds) goes up when a new drawing landed, and only the box is blended
        if (u.r[FLAT_R_STATS].on && u.r[FLAT_R_STATS].valid && u.r[FLAT_R_STATS].nSpans > 0) {
            FlatRegion* r = &u.r[FLAT_R_STATS];
            FlatUiRect box = flatSpansBounds(r->spans, r->nSpans);
            flatOvDraw(cmd, u.staging, &u.statsI, r, &box, r->nUp > 0 ? 1 : 0, w.views[idx], w.format, box.x, box.y,
                       box.w, box.h);
            r->nUp = 0;
        }
        // The keyboard over the picture, the picture showing through it (premultiplied, blended by the panel pass); only
        // its parts drawn again go up
        if (u.r[FLAT_R_KB].on && u.r[FLAT_R_KB].valid) {
            FlatRegion* r = &u.r[FLAT_R_KB];
            if (r->nUp > 0) {
                if (r->upFull) kbUploadsFull++;
                else kbUploadsParts++;
            }
            flatOvDraw(cmd, u.staging, &u.kbI, r, r->up, r->nUp, w.views[idx], w.format, 0, 0, r->w, r->h);
            r->nUp = 0;
        }
        // Native (lane qmpic): the Picture page's card, blended over the picture it changes (its image holds any of its
        // sizes: only the card's part of it is drawn)
        if (u.r[FLAT_R_MENU].on && u.r[FLAT_R_MENU].valid && u.r[FLAT_R_MENU].blend && u.menuI.view) {
            FlatRegion* r = &u.r[FLAT_R_MENU];
            FlatUiRect all = { 0, 0, r->w, r->h };
            flatOvDraw(cmd, u.staging, &u.menuI, r, &all, r->nUp > 0 ? 1 : 0, w.views[idx], w.format, 0, 0, r->w, r->h);
            r->nUp = 0;
        }
        part[FLATUI_T_UI] += (double)(nowNs() - tUi) / 1e6;
        VkImageLayout layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        if (anyOverlay) {
            xr_vk_image_barrier(cmd, img, layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT);
            // Bottom to top (the stats under the card and the keyboard, the toast over all), each region's copies
            // after the one before it is written (they may overlap)
            static const int ORDER[FLAT_REGIONS] = { FLAT_R_STATS, FLAT_R_KB, FLAT_R_MENU, FLAT_R_TOAST };
            // (the keyboard and the stats are blended above, not copied)
            int copied = 0;
            for (int o = 0; o < FLAT_REGIONS; o++) {
                FlatRegion* r = &u.r[ORDER[o]];
                if (!r->on || !r->valid || r->nSpans <= 0 || ORDER[o] == FLAT_R_KB || ORDER[o] == FLAT_R_STATS || r->blend)
                    continue;
                if (copied++)
                    xr_vk_image_barrier(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                                        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
                VkBufferImageCopy c[FLAT_SPANS];
                for (int sp = 0; sp < r->nSpans; sp++) {
                    const FlatUiSpan* q = &r->spans[sp];
                    VkBufferImageCopy one = { r->off + ((VkDeviceSize)q->y * (VkDeviceSize)r->w + (VkDeviceSize)q->x) * 4,
                                              (uint32_t)r->w, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                              { r->x + q->x, r->y + q->y, 0 }, { (uint32_t)q->w, (uint32_t)q->h, 1 } };
                    c[sp] = one;
                }
                vkCmdCopyBufferToImage(cmd, u.staging, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)r->nSpans, c);
            }
            layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        }
        xr_vk_image_barrier(cmd, img, layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                            anyOverlay ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0,
                            anyOverlay ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        vkEndCommandBuffer(cmd);
        uint64_t signal = ++vd->value;
        VkSemaphore sigs[2] = { w.drawn[idx], vd->timeline };
        uint64_t vals[2] = { 0, signal };
        VkTimelineSemaphoreSubmitInfo ts = { VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
        ts.signalSemaphoreValueCount = 2;
        ts.pSignalSemaphoreValues = vals;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.pNext = &ts;
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &acquired;
        si.pWaitDstStageMask = &stage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        si.signalSemaphoreCount = 2;
        si.pSignalSemaphores = sigs;
        if (vkQueueSubmit(vk->queue, 1, &si, fence) != VK_SUCCESS) {
            LOGE("flat: vkQueueSubmit failed");
            break;
        }
        holding = 0;
        // The held frame: a new one replaces it (the old one goes back to the decoder once the GPU is past it)
        if (hwNew) {
            if (vd->heldValid) mlxr_vkimp_frame_done_timeline(vd->imp, &vd->held, vd->timeline, vd->heldValue);
            vd->held = hf;
            vd->heldValid = 1;
            vd->heldValue = signal;
        }
        else if (heldSampled) {
            vd->heldValue = signal;
        }
        int64_t tPre = nowNs();
        // the submit part: the recording and the submit, the video and the overlays' own parts taken out
        part[FLATUI_T_SUBMIT] = (double)(tPre - tRec) / 1e6 - part[FLATUI_T_VIDEO] - part[FLATUI_T_UI];
        if (part[FLATUI_T_SUBMIT] < 0) part[FLATUI_T_SUBMIT] = 0;
        VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &w.drawn[idx];
        pi.swapchainCount = 1;
        pi.pSwapchains = &w.swapchain;
        pi.pImageIndices = &idx;
        VkResult pr = vkQueuePresentKHR(vk->queue, &pi);
        part[FLATUI_T_PRESENT] = (double)(nowNs() - tPre) / 1e6;
        if (pr == VK_ERROR_DEVICE_LOST || pr == VK_ERROR_SURFACE_LOST_KHR || pr == VK_ERROR_OUT_OF_HOST_MEMORY
            || pr == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
            LOGE("flat: vkQueuePresentKHR failed (%d)", (int)pr);
            break;
        }
        if (pr != VK_SUCCESS) {
            // Out of date, suboptimal, or anything else that isn't the device or the surface lost: made again
            if (pr != VK_ERROR_OUT_OF_DATE_KHR && pr != VK_SUBOPTIMAL_KHR) {
                LOGW("flat: vkQueuePresentKHR returned %d: swapchain made again", (int)pr);
                if (++oddResults > 3) {
                    LOGE("flat: vkQueuePresentKHR keeps returning %d", (int)pr);
                    break;
                }
            }
            w.stale = 1;
        }
        else {
            oddResults = 0;
        }
        frames++;
        presents++;
        // Opaque only once a frame is in it (gamescope shows the newest opaque window)
        if (!faded && frames >= 2) {
            flatwin_fade(1);
            faded = 1;
        }
        if (have && !shown) {
            shown = 1;
            LOGEV("flat: picture shown %lld ms after the presenter started", (long long)(flatNowMs() - start));
            if (cfg->hooks.presenterShown) cfg->hooks.presenterShown(cfg->hooks.user, 1);
        }
        else if (!have && faded && !shown && frames == 2 && cfg->hooks.presenterShown) {
            // No stream yet (the PC still starting): the window is up; Last Used follows it
            cfg->hooks.presenterShown(cfg->hooks.user, 1);
        }
turned:
        if (now - lastStats >= 5000) {
            unsigned keys, texts;
            flatwin_take_input_counts(&keys, &texts);
            LOGEV("flat: %.1f presents/s, %.1f new pictures/s, %.1f refreshes/s with nothing new, %ux%u window, picture %dx%d "
                  "at %d,%d %ux%u; %u key and %u text events",
                  presents * 1000.0 / (double)(now - lastStats), newPictures * 1000.0 / (double)(now - lastStats),
                  kept * 1000.0 / (double)(now - lastStats), w.extent.width, w.extent.height, pw, ph, fit.offset.x,
                  fit.offset.y, fit.extent.width, fit.extent.height, keys, texts);
            // Native (lane flat-perf): where the time went, the laser thread's SteamVR reads, the overlays' worker, and
            // this thread's CPUs (Use all CPU cores, MLXR_CPU_FLAT)
            char tt[1024], wt[256], cpus[64] = "?";
            flatui_timing_text(&tim, tt, sizeof(tt));
            flatWorkerText(wt, sizeof(wt));
            FlatLaserStats ls;
            flatlaser_take_stats(&ls);
            flatThreadCpus(cpus, sizeof(cpus));
            double secs = (double)(now - lastStats) / 1000.0;
            LOGEV("flat: timing avg/max ms: %s; overlays' worker: %s, keyboard uploads %u parts %u whole; laser thread: "
                  "%s%.0f turns/s, %.1f ray reads/s, %.1f intersections/s, %.1f events/s, %u grip presses, slowest turn %lld ms; "
                  "presenter on CPUs %s",
                  tt, wt, kbUploadsParts, kbUploadsFull,
                  ls.joined > 0 ? "" : ls.joined < 0 ? "(SteamVR not joined) " : "(not started) ", ls.ticks / secs,
                  ls.rayReads / secs, ls.intersections / secs, ls.events / secs, ls.grips, (long long)ls.worstMs, cpus);
            // the stream's side as VR logs it (losses, IDR requests, socket and Wi-Fi drops, the receive thread's
            // wait for a CPU), so Flat and VR compare in one log
            if (atomic_load(&g_streaming) && cfg->hooks.latency) {
                char appLat[1600] = "";
                cfg->hooks.latency(cfg->hooks.user, appLat, sizeof(appLat));
                if (appLat[0]) LOGEV("flat: latency (stream): %s", appLat);
            }
            kbUploadsFull = kbUploadsParts = 0;
            presents = newPictures = kept = 0;
            lastStats = now;
        }
    }

done:
    if (u.menu.page != FLATUI_CLOSED) flatSetMenu(&u, FLATUI_CLOSED, 0, "(leaving the flat window)");
    if (u.picSaveAtMs) flatPicSave(&u, "(leaving the flat window)"); // native (lane qmpic)
    flatKbLetGo(&u);
    flatKeysRelease(&u);
    for (int bn = 1; bn <= 3; bn++)
        if ((u.pcButtons & (1u << bn)) && cfg->hooks.button) cfg->hooks.button(cfg->hooks.user, bn, 0);
    gamepadsSdlSetFlatButtonHook(NULL, NULL);
    gamepadsSdlFlatWindow(0); // VR has the Frame's controllers: their pad leaves the PC at rest first
    flatmode_restore();       // gamescope's X screen back to what it was (the launcher's window wants 1920x1080)
    if (holding) { // the kept image's semaphore, waited on so it can go
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &acquired;
        si.pWaitDstStageMask = &stage;
        vkQueueSubmit(vk->queue, 1, &si, VK_NULL_HANDLE);
    }
    vkDeviceWaitIdle(vk->device);
    if (vd->imp) mlxr_vkimp_poll(vd->imp);
    flatwin_drop_swapchain(vk, &w);
    // VR keeps the window mapped, see-through; a quit fades it out too and xr_core_shutdown destroys it
    flatwin_fade(0);
    if (acquired) vkDestroySemaphore(vk->device, acquired, NULL);
    if (fence) vkDestroyFence(vk->device, fence, NULL);
    if (pool) vkDestroyCommandPool(vk->device, pool, NULL);
    flatWorkerStop();
    flatOvImageDrop(vk, &u.kbI);
    flatOvImageDrop(vk, &u.statsI);
    flatOvImageDrop(vk, &u.menuI);
    if (u.staging) vkDestroyBuffer(vk->device, u.staging, NULL);
    if (u.stagingMem) vkFreeMemory(vk->device, u.stagingMem, NULL);
    LOGEV("flat: presenter down (%s; %llu frames; held frame %s)",
          rc == XR_APP_SWITCH_VR ? "for VR" : rc == 0 ? "quit" : "failed", (unsigned long long)frames,
          vd->heldValid ? "kept" : "none");
    return rc;
}
