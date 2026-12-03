// Moonlight XR Native (lane flatvr-140): the flat presenter, part of xr_session.c (it shares the device of the run,
// the Video source side, the release and notice mailbox and the quit/switch flags). Included at its end. GPLv3.
//
// The stream's picture fitted in the window (letterboxed: the window can be any shape, the picture keeps its own),
// the toasts, a Menu button that shows while the pointer moves, and the Quick Menu modelled on Artemis's
// (ClassicOldSong/moonlight-android GameMenu.java): Switch to VR, PC Keys, Disconnect, Quit App, Cancel. SteamVR's
// own keyboard types into the window (its keys and text go to the PC), so the menu has no keyboard of its own. It opens like Artemis's from a controller: tap Start, then press it again at once and hold it (Artemis
// ControllerHandler.java: QUICK_MENU_FIRST_STAGE_MS 200, START_DOWN_TIME_MOUSE_MODE_MS 750). No rooms, 3D or glow.

#include <SDL.h>
#include <errno.h>
#include <time.h>

#include "../input/gamepads.h"
#include "../input/gamepads_sdl.h"
#include "../ui/canvas.h"
#include "../ui/flat_ui.h"
#include "../ui/text.h"
#include "flat_window.h"
#include "xr_pad_bridge.h"

#define FLAT_TOAST_MS 4000
#define FLAT_BUTTON_MS 3000
#define FLAT_REGIONS 3          // toast, Menu button, Quick Menu
#define FLAT_REGION_MAX (1100 * 760)
#define FLAT_QUICK_TAP_MS 200   // Artemis's QUICK_MENU_FIRST_STAGE_MS
#define FLAT_QUICK_HOLD_MS 750  // Artemis's START_DOWN_TIME_MOUSE_MODE_MS

// PROPOSED text (the owner approves it before release)
#define FLAT_TXT_MENU "Menu"
#define FLAT_TXT_QUICK_TITLE "Quick Menu"
#define FLAT_TXT_PCKEYS_TITLE "PC Keys"

typedef enum FlatItem {
    FLAT_ITEM_VR = 0,
    FLAT_ITEM_PCKEYS,
    FLAT_ITEM_DISCONNECT,
    FLAT_ITEM_QUIT,
    FLAT_ITEM_CANCEL,
    FLAT_ITEMS
} FlatItem;
static const char* const kFlatItems[FLAT_ITEMS] = {
    "Switch to VR", "PC Keys", "Disconnect", "Quit App", "Cancel",
};

// The PC Keys page: Artemis's "Send special keys" (GameMenu.java showSpecialKeysMenu), as Windows virtual keys
// and Moonlight's modifier bits (1 Shift, 2 Ctrl, 4 Alt, 8 Win)
typedef struct FlatKey {
    const char* label;
    int vk, mods;
} FlatKey;
static const FlatKey kFlatKeys[] = {
    { "Esc", 0x1B, 0 },          { "Win", 0x5B, 0 },        { "Alt+Enter", 0x0D, 4 }, { "Alt+F4", 0x73, 4 },
    { "Alt+Tab", 0x09, 4 },      { "Win+D", 0x44, 8 },      { "Win+G", 0x47, 8 },     { "F11", 0x7A, 0 },
    { "Ctrl+Shift+Esc", 0x1B, 3 }, { "Back", 0, 0 },
};
#define FLAT_KEYS ((int)(sizeof(kFlatKeys) / sizeof(kFlatKeys[0])))

typedef struct FlatRegion {
    int on;
    int x, y, w, h;             // in the swapchain image
    uint8_t* px;                // RGBA, w*h
    VkDeviceSize off;           // in the staging buffer
    int dirty;
} FlatRegion;

typedef struct FlatUi {
    UiFont* font;
    float scale;                // window height / 720
    char toast[160];
    int64_t toastUntilMs;
    int64_t buttonUntilMs;
    int menuOpen;               // 0 closed, 1 Quick Menu, 2 PC Keys
    int sel;                    // highlighted row
    int hover;                  // the row under the pointer, -1 none
    FlatRegion r[FLAT_REGIONS];
    VkBuffer staging;
    VkDeviceMemory stagingMem;
    uint8_t* stagingPtr;
    // Artemis's Start gesture
    int startWas;
    int64_t startUpMs, startDownMs;
    int quickPending;
    unsigned padWas;
    // The window's keys held on the PC (Windows virtual keys), let go when the menu opens and when Flat ends
    uint8_t keyHeld[32];
    const XrAppConfig* cfg;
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

static int flatRows(const FlatUi* u) { return u->menuOpen == 2 ? FLAT_KEYS : FLAT_ITEMS; }
static const char* flatRowLabel(const FlatUi* u, int i) {
    return u->menuOpen == 2 ? kFlatKeys[i].label : kFlatItems[i];
}

// The regions' places for this window size; their pixels are drawn again when they change
static void flatLayout(FlatUi* u, VkExtent2D ext) {
    float s = (float)ext.height / 720.0f;
    if (s < 0.6f) s = 0.6f;
    if (s > 1.5f) s = 1.5f;
    u->scale = s;
    FlatRegion* t = &u->r[0];
    t->w = (int)(640 * s);
    t->h = (int)(64 * s);
    t->x = ((int)ext.width - t->w) / 2;
    t->y = (int)ext.height - t->h - (int)(40 * s);
    FlatRegion* b = &u->r[1];
    b->w = (int)(120 * s);
    b->h = (int)(48 * s);
    b->x = (int)ext.width - b->w - (int)(16 * s);
    b->y = (int)(16 * s);
    FlatRegion* m = &u->r[2];
    m->w = (int)(420 * s);
    m->h = (int)((64 + 52 * FLAT_KEYS) * s);
    m->x = ((int)ext.width - m->w) / 2;
    m->y = ((int)ext.height - m->h) / 2;
    for (int i = 0; i < FLAT_REGIONS; i++) {
        FlatRegion* r = &u->r[i];
        if (r->w * r->h > FLAT_REGION_MAX || r->x < 0 || r->y < 0 || r->x + r->w > (int)ext.width
            || r->y + r->h > (int)ext.height) {
            r->w = r->h = 0; // a window too small for it
        }
        r->dirty = 1;
    }
}

static void flatDrawToast(FlatUi* u) {
    FlatRegion* r = &u->r[0];
    UiCanvas cv;
    ui_cv_init(&cv, r->px, r->w, r->h);
    ui_cv_clear(&cv);
    ui_fill_rect(&cv, 0, 0, (float)r->w, (float)r->h, UI_ARGB(255, 24, 24, 28));
    if (u->font) {
        float size = 26.0f * u->scale;
        float tw = ui_text_width(u->font, UI_WEIGHT_REGULAR, size, u->toast, -1);
        if (tw > r->w - 24 * u->scale) size *= (r->w - 24 * u->scale) / tw;
        tw = ui_text_width(u->font, UI_WEIGHT_REGULAR, size, u->toast, -1);
        ui_text_draw(&cv, u->font, UI_WEIGHT_REGULAR, size, ((float)r->w - tw) / 2.0f,
                     ui_text_baseline_centered(u->font, UI_WEIGHT_REGULAR, size, (float)r->h / 2.0f), UI_ALIGN_LEFT, UI_WHITE,
                     u->toast, -1);
    }
}

static void flatDrawButton(FlatUi* u) {
    FlatRegion* r = &u->r[1];
    UiCanvas cv;
    ui_cv_init(&cv, r->px, r->w, r->h);
    ui_cv_clear(&cv);
    ui_fill_rect(&cv, 0, 0, (float)r->w, (float)r->h, UI_ARGB(255, 40, 40, 48));
    ui_stroke_rrect(&cv, 1, 1, (float)r->w - 1, (float)r->h - 1, 6 * u->scale, 2 * u->scale, UI_ARGB(255, 120, 120, 140));
    if (u->font) {
        float size = 24.0f * u->scale;
        float tw = ui_text_width(u->font, UI_WEIGHT_MEDIUM, size, FLAT_TXT_MENU, -1);
        ui_text_draw(&cv, u->font, UI_WEIGHT_MEDIUM, size, ((float)r->w - tw) / 2.0f,
                     ui_text_baseline_centered(u->font, UI_WEIGHT_MEDIUM, size, (float)r->h / 2.0f), UI_ALIGN_LEFT, UI_WHITE,
                     FLAT_TXT_MENU, -1);
    }
}

static void flatDrawMenu(FlatUi* u) {
    FlatRegion* r = &u->r[2];
    UiCanvas cv;
    ui_cv_init(&cv, r->px, r->w, r->h);
    ui_cv_clear(&cv);
    float s = u->scale;
    int rows = flatRows(u);
    float h = (64 + 52 * rows) * s;
    ui_fill_rect(&cv, 0, 0, (float)r->w, (float)r->h, UI_ARGB(255, 0, 0, 0));
    ui_fill_rect(&cv, 0, 0, (float)r->w, h, UI_ARGB(255, 28, 28, 34));
    if (!u->font) return;
    const char* title = u->menuOpen == 2 ? FLAT_TXT_PCKEYS_TITLE : FLAT_TXT_QUICK_TITLE;
    ui_text_draw(&cv, u->font, UI_WEIGHT_MEDIUM, 28 * s, 20 * s,
                 ui_text_baseline_centered(u->font, UI_WEIGHT_MEDIUM, 28 * s, 32 * s), UI_ALIGN_LEFT, UI_WHITE, title, -1);
    for (int i = 0; i < rows; i++) {
        float y0 = (64 + 52 * i) * s;
        if (i == u->sel || i == u->hover) {
            ui_fill_rect(&cv, 8 * s, y0 + 2 * s, (float)r->w - 8 * s, y0 + 50 * s,
                         i == u->sel ? UI_ARGB(255, 60, 90, 160) : UI_ARGB(255, 50, 50, 60));
        }
        ui_text_draw(&cv, u->font, UI_WEIGHT_REGULAR, 24 * s, 24 * s,
                     ui_text_baseline_centered(u->font, UI_WEIGHT_REGULAR, 24 * s, y0 + 26 * s), UI_ALIGN_LEFT, UI_WHITE,
                     flatRowLabel(u, i), -1);
    }
}

// The row of the Quick Menu at a window point, -1 none
static int flatMenuRowAt(const FlatUi* u, int x, int y) {
    const FlatRegion* r = &u->r[2];
    if (!u->menuOpen || x < r->x || x >= r->x + r->w) return -1;
    int i = (int)(((float)(y - r->y) / u->scale - 64.0f) / 52.0f);
    float rel = (float)(y - r->y) / u->scale - 64.0f;
    return rel >= 0 && i >= 0 && i < flatRows(u) ? i : -1;
}

static int flatInRegion(const FlatRegion* r, int x, int y) {
    return r->on && r->w > 0 && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static void flatSetMenu(FlatUi* u, int open, const char* why) {
    if (open == u->menuOpen) return;
    // While it is open the controller and the keys drive the menu, not the PC (as Artemis's dialog takes it)
    if (open && !u->menuOpen) {
        gamepadsSetActive(0);
        flatKeysRelease(u);
    }
    if (!open && u->menuOpen && atomic_load(&g_streaming)) gamepadsSetActive(1);
    u->menuOpen = open;
    u->sel = 0;
    u->hover = -1;
    u->r[2].dirty = 1;
    LOGEV("flat: %s %s", open == 2 ? "PC Keys" : open ? "Quick Menu opened" : "Quick Menu closed", why);
}

// A row chosen. Returns XR_APP_SWITCH_VR when the switch was asked.
static int flatChoose(FlatUi* u, const XrAppConfig* cfg, int row, XrUiEvents* ev) {
    if (u->menuOpen == 2) {
        if (row < 0 || row >= FLAT_KEYS) return 0;
        const FlatKey* k = &kFlatKeys[row];
        if (k->vk == 0) {
            flatSetMenu(u, 1, "(back)");
            return 0;
        }
        if (cfg->hooks.bindKey) {
            cfg->hooks.bindKey(cfg->hooks.user, k->vk, k->mods, 1);
            cfg->hooks.bindKey(cfg->hooks.user, k->vk, k->mods, 0);
        }
        LOGEV("flat: PC Keys: %s sent", k->label);
        flatSetMenu(u, 0, "(key sent)");
        return 0;
    }
    switch (row) {
    case FLAT_ITEM_VR:
        flatSetMenu(u, 0, "(Switch to VR)");
        xr_app_request_switch(XR_APP_SWITCH_VR);
        return XR_APP_SWITCH_VR;
    case FLAT_ITEM_PCKEYS:
        flatSetMenu(u, 2, "");
        return 0;
    case FLAT_ITEM_DISCONNECT:
        flatSetMenu(u, 0, "(Disconnect)");
        ev->disconnectConfirmed = 1;
        return 0;
    case FLAT_ITEM_QUIT:
        flatSetMenu(u, 0, "(Quit App)");
        ev->exitConfirmed = 1;
        return 0;
    default:
        flatSetMenu(u, 0, "(Cancel)");
        return 0;
    }
}

// The controller: Artemis's Start gesture opens the Quick Menu; in it the D-pad or left stick moves, A chooses,
// B goes back
static int flatPad(FlatUi* u, const XrAppConfig* cfg, XrUiEvents* ev, int64_t now) {
    unsigned b = gamepadsSdlButtons();
    unsigned down = b & ~u->padWas;
    u->padWas = b;
    int start = (b >> SDL_CONTROLLER_BUTTON_START) & 1;
    if (start && !u->startWas) {
        u->startDownMs = now;
        u->quickPending = now - u->startUpMs <= FLAT_QUICK_TAP_MS;
    }
    if (!start && u->startWas) {
        u->startUpMs = now;
        if (u->quickPending && now - u->startDownMs > FLAT_QUICK_HOLD_MS && !u->menuOpen) {
            flatSetMenu(u, 1, "(Start tapped, then held)");
            u->quickPending = 0;
            u->startWas = start;
            return 0;
        }
        u->quickPending = 0;
    }
    u->startWas = start;
    if (!u->menuOpen) return 0;
    int rows = flatRows(u);
    if (down & (1u << SDL_CONTROLLER_BUTTON_DPAD_UP)) u->sel = (u->sel + rows - 1) % rows, u->r[2].dirty = 1;
    if (down & (1u << SDL_CONTROLLER_BUTTON_DPAD_DOWN)) u->sel = (u->sel + 1) % rows, u->r[2].dirty = 1;
    if (down & (1u << SDL_CONTROLLER_BUTTON_B)) flatSetMenu(u, u->menuOpen == 2 ? 1 : 0, "(B)");
    else if (down & (1u << SDL_CONTROLLER_BUTTON_A)) return flatChoose(u, cfg, u->sel, ev);
    return 0;
}

static int flatStagingMake(const XrVk* vk, FlatUi* u) {
    VkDeviceSize size = (VkDeviceSize)FLAT_REGIONS * FLAT_REGION_MAX * 4;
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
    vkMapMemory(vk->device, u->stagingMem, 0, VK_WHOLE_SIZE, 0, &p);
    u->stagingPtr = p;
    for (int i = 0; i < FLAT_REGIONS; i++) {
        u->r[i].off = (VkDeviceSize)i * FLAT_REGION_MAX * 4;
        u->r[i].px = u->stagingPtr + u->r[i].off;
    }
    return 0;
}

// RGBA (the canvas) to the swapchain's BGRA, in place
static void flatSwizzle(FlatRegion* r, VkFormat f) {
    if (f != VK_FORMAT_B8G8R8A8_UNORM && f != VK_FORMAT_B8G8R8A8_SRGB) return;
    uint8_t* p = r->px;
    for (int i = 0; i < r->w * r->h; i++, p += 4) {
        uint8_t t = p[0];
        p[0] = p[2];
        p[2] = t;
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
static int flatMakeCore(const Settings* s) {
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

int xr_flat_run(const XrAppConfig* cfg) {
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    if (g_runs++ == 0) {
        atomic_store(&g_quit, 0);
        atomic_store(&g_streaming, cfg->startStreaming);
    }
    if (atomic_load(&g_switchTo) == XR_APP_SWITCH_FLAT) atomic_store(&g_switchTo, 0); // this is that switch
    if (flatMakeCore(cfg->settings) != 0) {
        LOGE("flat: no Vulkan device with a window swapchain");
        return 1;
    }
    if (!g_core.passes) {
        LOGE("flat: the device of the run has no shader passes");
        return 1;
    }
    XrVk* vk = &g_core.vk;
    Video* vd = &g_core.vd;
    if (flatwin_open(vk, cfg->videoWidth, cfg->videoHeight) != 0) return 1;
    // Steam Input's pad of the Frame's controllers (the theater's grip mode) goes to the PC here, as a physical pad.
    // Flip face buttons as in VR: the setting, for that pad and gamepad mode's alike (a flat start never ran VR's
    // settings, so its "pad output ready" line said off whatever the setting was)
    if (cfg->settings) {
        xrPadBridgeSetFlip(cfg->settings->flip_face_buttons);
        gamepadsSetFlipFaceButtons(cfg->settings->flip_face_buttons);
    }
    gamepadsSdlFlatWindow(1);

    int rc = 1;
    uint64_t frames = 0;
    FlatWin w;
    memset(&w, 0, sizeof(w));
    FlatUi u;
    memset(&u, 0, sizeof(u));
    u.hover = -1;
    u.cfg = cfg;
    u.font = ui_font_default();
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
    if (!pool || !cmd || !fence || !acquired || flatStagingMake(vk, &u) != 0) {
        LOGE("flat: GPU objects could not be made");
        goto done;
    }
    if (flatwin_swapchain(vk, &w) < 0) goto done;
    flatLayout(&u, w.extent);

    pthread_mutex_lock(&g_reqLock);
    g_running = 1;
    pthread_mutex_unlock(&g_reqLock);
    // Sound and the input to the PC follow the focus the hooks are told: the flat window has them for as long as it
    // shows (the theater's focus comes and goes with the dashboard; a switch must never leave the sound muted)
    if (cfg->hooks.focus) cfg->hooks.focus(cfg->hooks.user, 1);

    const char* pacingEnv = getenv("MLXR_VIDEO_PACING");
    MlxrPaceMode paceMode = mlxr_pace_mode_parse(pacingEnv);
    int64_t start = flatNowMs(), lastStats = start;
    uint64_t presents = 0, newPictures = 0;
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
    LOGEV("flat: presenter up (window %ux%u, held frame %s, importer resets so far %llu)", w.extent.width,
          w.extent.height, vd->heldValid ? "yes" : vd->swValid ? "software" : "none",
          (unsigned long long)g_core.importsDropped);

    while (1) {
        mlxr_crash_heartbeat();   // as the VR loop: a flat loop that stops here is a freeze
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
        if (we.focus >= 0) LOGEV("flat: window focus %s (sound and input stay on)", we.focus ? "gained" : "lost");
        if (we.mouseMoved || we.buttonDown[1]) {
            if (u.buttonUntilMs < now) u.r[1].dirty = 1;
            u.buttonUntilMs = now + FLAT_BUTTON_MS;
        }
        if (we.x >= 0) {
            lastX = we.x;
            lastY = we.y;
        }
        int pw = vd->heldValid ? (int)vd->held.width : vd->swValid ? vd->planeW : cfg->videoWidth;
        int ph = vd->heldValid ? (int)vd->held.height : vd->swValid ? vd->planeH : cfg->videoHeight;
        VkRect2D fit = flatFit(w.extent, pw, ph);
        // The window's pointer: hidden over the picture (the PC draws its own), shown over the bars and the menu
        flatwin_cursor(flatui_cursor_shown(u.menuOpen, lastX, lastY, fit.offset.x, fit.offset.y, (int)fit.extent.width,
                                           (int)fit.extent.height));
        int switched = 0;
        if (u.menuOpen) {
            int row = lastX >= 0 ? flatMenuRowAt(&u, lastX, lastY) : -1;
            if (row != u.hover) {
                u.hover = row;
                u.r[2].dirty = 1;
            }
            if (we.buttonDown[1]) {
                if (row >= 0) switched = flatChoose(&u, cfg, row, &ev) == XR_APP_SWITCH_VR;
                else if (!flatInRegion(&u.r[2], lastX, lastY)) flatSetMenu(&u, 0, "(clicked outside)");
            }
        }
        else if (we.buttonDown[1] && u.r[1].on && flatInRegion(&u.r[1], lastX, lastY)) {
            flatSetMenu(&u, 1, "(Menu button)");
        }
        else {
            // The pointer over the picture is the PC's mouse (the theater's laser comes as X11 pointer events)
            if (we.x >= 0 && we.x >= fit.offset.x && we.y >= fit.offset.y && we.x < fit.offset.x + (int)fit.extent.width
                && we.y < fit.offset.y + (int)fit.extent.height && cfg->hooks.pointer && pw > 0 && ph > 0) {
                int px = (int)((int64_t)(we.x - fit.offset.x) * pw / fit.extent.width);
                int py = (int)((int64_t)(we.y - fit.offset.y) * ph / fit.extent.height);
                cfg->hooks.pointer(cfg->hooks.user, px, py, pw, ph);
            }
            for (int bn = 1; bn <= 3; bn++) {
                if (we.buttonDown[bn] && cfg->hooks.button) cfg->hooks.button(cfg->hooks.user, bn, 1);
                if (we.buttonUp[bn] && cfg->hooks.button) cfg->hooks.button(cfg->hooks.user, bn, 0);
            }
            if (we.wheel && cfg->hooks.scroll) cfg->hooks.scroll(cfg->hooks.user, we.wheel * 120);
        }
        // The keys that type nothing and the text (SteamVR's keyboard through gamescope, ui/flat_ui.h), in order; not
        // to the PC while the menu is open
        for (int k = 0; k < we.nInputs && !u.menuOpen; k++) {
            const FlatWinInput* in = &we.inputs[k];
            if (in->vk) flatKeySend(&u, in->vk, in->down, in->mods);
            else if (cfg->hooks.flatText) cfg->hooks.flatText(cfg->hooks.user, in->text);
        }
        if (!switched && flatPad(&u, cfg, &ev, now) == XR_APP_SWITCH_VR) switched = 1;
        if (switched) continue; // the loop's top takes it
        ev.pictureShown = shown;
        XrUiLauncher show;
        memset(&show, 0, sizeof(show));
        if (cfg->hooks.ui) cfg->hooks.ui(cfg->hooks.user, &ev, &show);
        else if (ev.exitConfirmed || ev.disconnectConfirmed) exitAsked = 1;

        // ---- this frame's GPU work
        if (w.stale || !w.swapchain) {
            int sr = flatwin_swapchain(vk, &w);
            if (sr < 0) break;
            if (sr > 0) {
                struct timespec ts = { 0, 16000000 };
                nanosleep(&ts, NULL);
                continue;
            }
            flatLayout(&u, w.extent);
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
                VkRect2D f = flatFit(w.extent, pw, ph);
                LOGEV("flat: window %ux%u, picture %dx%d at %d,%d %ux%u", w.extent.width, w.extent.height, pw, ph,
                      f.offset.x, f.offset.y, f.extent.width, f.extent.height);
            }
        }
        // Once per refresh (gamescope's WSI overrides FIFO, so a present doesn't wait for one): the pacer below then
        // sees one call a refresh and the newest picture is taken after the wait
        {
            paceDeadline = flatui_pace_next(paceDeadline, nowNs(), w.refreshHz);
            struct timespec dl = { (time_t)(paceDeadline / 1000000000LL), (long)(paceDeadline % 1000000000LL) };
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &dl, NULL) == EINTR) {}
        }
        vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
        if (vd->imp) mlxr_vkimp_poll(vd->imp);
        uint32_t idx = 0;
        VkResult ar;
        if (acquireTimeouts > 0 && frames >= 30) {
            acquireTimeouts--; // tests (MLXR_TEST_FLAT_ACQUIRE_TIMEOUTS): as a compositor that holds every image
            struct timespec ts = { 0, 100000000L };
            nanosleep(&ts, NULL);
            ar = VK_TIMEOUT;
        }
        else {
            ar = vkAcquireNextImageKHR(vk->device, w.swapchain, 1000000000ull, acquired, VK_NULL_HANDLE, &idx);
        }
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
        if (idx >= w.count) {
            LOGE("flat: swapchain image %u of %u", idx, w.count);
            break;
        }
        if (ar == VK_SUBOPTIMAL_KHR) w.stale = 1;
        vkResetFences(vk->device, 1, &fence);
        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bi);
        VkImage img = w.images[idx];
        xr_vk_image_barrier(cmd, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                            VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        // (the source stage is the acquire semaphore's wait stage, so the transition waits for the present engine)
        VkClearColorValue black = { { 0, 0, 0, 1 } };
        VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        xr_vk_image_barrier(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);

        // The picture: a new hardware frame, a new software frame, or the one held (always drawn: the swapchain
        // image was cleared)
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
                VkImageView nv12 = himg ? hwView(vk, vd, g_core.passes, himg) : VK_NULL_HANDLE;
                if (!nv12) {
                    hw_video_release(hv, &hf);
                    himg = NULL;
                }
                else {
                    mv.kind = MLXR_VIDEO_NV12;
                    mv.planes[0] = nv12;
                    mv.width = hf.width;
                    mv.height = hf.height;
                    mv.texWidth = hf.coded_width;
                    mv.texHeight = hf.coded_height;
                    have = hwNew = 1;
                }
            }
            if (!have && vd->heldValid) {
                himg = mlxr_vkimp_get(vd->imp, &vd->held);
                VkImageView nv12 = himg ? hwView(vk, vd, g_core.passes, himg) : VK_NULL_HANDLE;
                if (nv12) {
                    mv.kind = MLXR_VIDEO_NV12;
                    mv.planes[0] = nv12;
                    mv.width = vd->held.width;
                    mv.height = vd->held.height;
                    mv.texWidth = vd->held.coded_width;
                    mv.texHeight = vd->held.coded_height;
                    have = heldSampled = 1;
                }
            }
        }
        AVFrame* f = cfg->video ? frame_slot_take(cfg->video) : NULL;
        if (!have && f && swPlanes(vk, vd, f) == 0) {
            swUploadRaw(vd, cmd, f);
            newPictures++;
            have = 2;
        }
        av_frame_free(&f);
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
        if (have) {
            fit = flatFit(w.extent, (int)mv.width, (int)mv.height);
            if (himg) mlxr_vkimp_cmd_acquire(vd->imp, cmd, himg, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            MlxrTarget tg;
            memset(&tg, 0, sizeof(tg));
            tg.view = w.views[idx];
            tg.format = w.format;
            tg.rect = fit;
            MlxrWarpParams wp;
            memset(&wp, 0, sizeof(wp));
            wp.video = mv;
            wp.tint[0] = wp.tint[1] = wp.tint[2] = 1.0f;
            wp.srcInset = -1.0f;
            wp.sharpen = sharpenFor(cfg->settings ? cfg->settings->sharpening : 0);
            mlxr_pass_warp(g_core.passes, cmd, &tg, &wp);
            if (himg) mlxr_vkimp_cmd_release(vd->imp, cmd, himg, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            if (hwNew) newPictures++;
            forceRedraw = 0;
        }
        (void)forceRedraw;

        // The overlay boxes, copied over the picture
        u.r[0].on = u.toast[0] && now < u.toastUntilMs && u.r[0].w > 0;
        u.r[1].on = now < u.buttonUntilMs && !u.menuOpen && u.r[1].w > 0;
        u.r[2].on = u.menuOpen && u.r[2].w > 0;
        int anyOverlay = 0;
        for (int i = 0; i < FLAT_REGIONS; i++) {
            FlatRegion* r = &u.r[i];
            if (!r->on) continue;
            if (r->dirty) {
                if (i == 0) flatDrawToast(&u);
                else if (i == 1) flatDrawButton(&u);
                else flatDrawMenu(&u);
                flatSwizzle(r, w.format);
                r->dirty = 0;
            }
            anyOverlay = 1;
        }
        VkImageLayout layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        if (anyOverlay) {
            xr_vk_image_barrier(cmd, img, layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT);
            for (int i = 0; i < FLAT_REGIONS; i++) {
                FlatRegion* r = &u.r[i];
                if (!r->on) continue;
                VkBufferImageCopy c = { r->off, (uint32_t)r->w, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                                        { r->x, r->y, 0 }, { (uint32_t)r->w, (uint32_t)r->h, 1 } };
                vkCmdCopyBufferToImage(cmd, u.staging, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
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
        VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &w.drawn[idx];
        pi.swapchainCount = 1;
        pi.pSwapchains = &w.swapchain;
        pi.pImageIndices = &idx;
        VkResult pr = vkQueuePresentKHR(vk->queue, &pi);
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
        if (now - lastStats >= 5000) {
            LOGEV("flat: %.1f presents/s, %.1f new pictures/s, %ux%u window, picture %dx%d at %d,%d %ux%u",
                  presents * 1000.0 / (double)(now - lastStats), newPictures * 1000.0 / (double)(now - lastStats),
                  w.extent.width, w.extent.height, pw, ph, fit.offset.x, fit.offset.y, fit.extent.width,
                  fit.extent.height);
            presents = newPictures = 0;
            lastStats = now;
        }
    }

done:
    if (u.menuOpen) flatSetMenu(&u, 0, "(leaving the flat window)");
    flatKeysRelease(&u);
    gamepadsSdlFlatWindow(0); // VR has the Frame's controllers: their pad leaves the PC at rest first
    vkDeviceWaitIdle(vk->device);
    if (vd->imp) mlxr_vkimp_poll(vd->imp);
    flatwin_drop_swapchain(vk, &w);
    // VR keeps the window mapped, see-through; a quit fades it out too and xr_core_shutdown destroys it
    flatwin_fade(0);
    if (acquired) vkDestroySemaphore(vk->device, acquired, NULL);
    if (fence) vkDestroyFence(vk->device, fence, NULL);
    if (pool) vkDestroyCommandPool(vk->device, pool, NULL);
    if (u.staging) vkDestroyBuffer(vk->device, u.staging, NULL);
    if (u.stagingMem) vkFreeMemory(vk->device, u.stagingMem, NULL);
    LOGEV("flat: presenter down (%s; %llu frames; held frame %s)",
          rc == XR_APP_SWITCH_VR ? "for VR" : rc == 0 ? "quit" : "failed", (unsigned long long)frames,
          vd->heldValid ? "kept" : "none");
    return rc;
}
