// Moonlight XR Native (lane flatvr-140): the flat window (flat_window.h). From the flat spike (app/flat_spike.c,
// phase 0.5). GPLv3.
#include "flat_window.h"
#include "flat_mode.h"

#include <stdatomic.h>
#include <SDL.h>
#include <SDL_vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../input/gamepads_sdl.h"
#include "../ui/flat_ui.h"
#include "flat_laser.h"
#include "mlxr_log.h"

// ui/flat_ui.c's key table is in SDL2's keycode numbers
_Static_assert(SDLK_RETURN == '\r' && SDLK_BACKSPACE == '\b' && SDLK_TAB == '\t' && SDLK_ESCAPE == 27 && SDLK_DELETE == 127,
               "SDL's keycodes for the keys that type nothing");
_Static_assert(SDLK_KP_ENTER == (88 | (1 << 30)) && SDLK_HOME == (74 | (1 << 30)) && SDLK_PAGEUP == (75 | (1 << 30))
                   && SDLK_END == (77 | (1 << 30)) && SDLK_PAGEDOWN == (78 | (1 << 30)) && SDLK_RIGHT == (79 | (1 << 30))
                   && SDLK_LEFT == (80 | (1 << 30)) && SDLK_DOWN == (81 | (1 << 30)) && SDLK_UP == (82 | (1 << 30))
                   && SDLK_F1 == (58 | (1 << 30)) && SDLK_F12 == (69 | (1 << 30)) && SDLK_F13 == (104 | (1 << 30))
                   && SDLK_F24 == (115 | (1 << 30)),
               "SDL's keycodes for the keys that type nothing");
_Static_assert(SDL_SCANCODE_A == 4 && SDL_SCANCODE_Z == 29 && SDL_SCANCODE_1 == 30 && SDL_SCANCODE_0 == 39
                   && SDL_SCANCODE_RETURN == 40 && SDL_SCANCODE_SPACE == 44 && SDL_SCANCODE_SLASH == 56
                   && SDL_SCANCODE_CAPSLOCK == 57 && SDL_SCANCODE_INSERT == 73 && SDL_SCANCODE_NUMLOCKCLEAR == 83
                   && SDL_SCANCODE_KP_1 == 89 && SDL_SCANCODE_NONUSBACKSLASH == 100 && SDL_SCANCODE_APPLICATION == 101
                   && SDL_SCANCODE_LCTRL == 224 && SDL_SCANCODE_LSHIFT == 225 && SDL_SCANCODE_LALT == 226
                   && SDL_SCANCODE_LGUI == 227 && SDL_SCANCODE_RCTRL == 228 && SDL_SCANCODE_RGUI == 231,
               "ui/flat_ui.c's scancode table is SDL's");
_Static_assert(SDL_CONTROLLER_BUTTON_A == FLATUI_BTN_A && SDL_CONTROLLER_BUTTON_B == FLATUI_BTN_B
                   && SDL_CONTROLLER_BUTTON_BACK == FLATUI_BTN_BACK && SDL_CONTROLLER_BUTTON_START == FLATUI_BTN_START
                   && SDL_CONTROLLER_BUTTON_LEFTSHOULDER == FLATUI_BTN_LB
                   && SDL_CONTROLLER_BUTTON_RIGHTSHOULDER == FLATUI_BTN_RB && SDL_CONTROLLER_BUTTON_DPAD_UP == FLATUI_BTN_UP
                   && SDL_CONTROLLER_BUTTON_DPAD_DOWN == FLATUI_BTN_DOWN,
               "ui/flat_ui.h's pad buttons are SDL's");
_Static_assert(KMOD_SHIFT == 0x0003 && KMOD_CTRL == 0x00C0 && KMOD_ALT == 0x0300 && KMOD_GUI == 0x0C00, "SDL's KMOD_ bits");

static struct {
    SDL_Window* window;
    VkSurfaceKHR surface;
    int shown;
    int videoInit;
    unsigned long idlePumps;   // flatwin_pump_idle calls (the first one is logged)
    float opacity;
    int fullscreen;            // made fullscreen-desktop (MLXR_FLAT_FULLSCREEN=0: a window at the stream's size)
    int keyLog;                // MLXR_FLAT_KEYLOG=1
    int cursor;                // 1 shown, 0 hidden, -1 not set yet
    int kbFocus;               // what SDL_GetKeyboardFocus() said last: 1 this window, 0 none, 2 another, -1 not read
    unsigned long keymaps;     // SDL_KEYMAPCHANGED events while the window was open
    unsigned keys, texts;      // key and text events since flatwin_take_input_counts (counted, never their contents)
    int dropShortcutText;      // the last event was a shortcut key's press: SDL's text for it is dropped (lane fullkb)
    FlatWinInputSink idleSink;  // the VR side's keys and text (flatwin_set_idle_input), and what it holds down
    void* idleUser;
    uint8_t idleHeld[32];
    // Native (1.4.0, lane flat-laser): gamescope's pointer as SDL gave it (before the correction), the buttons held,
    // and how many touch and button events were logged (what SDL makes of gamescope's laser, for the headset)
    int rawX, rawY;
    unsigned held;
    unsigned fingersLogged, buttonsLogged;
    int lonelyFingerSaid;
} g = { .cursor = -1, .kbFocus = -1, .rawX = -1, .rawY = -1 };

// The rate SDL last gave for the window's display, 0 before the first swapchain, -1 when SDL can't say. The worker reads
// it for a stream started in Flat (app/main.c).
static _Atomic int g_reportedHz;

int flatwin_reported_hz(void) {
    return atomic_load(&g_reportedHz);
}

static void textInputOn(const char* why);
static int screenKeyboardOff(void);

int flatwin_is_open(void) { return g.window != NULL && g.surface != VK_NULL_HANDLE; }

// Native (1.4.0, lane fullkb; Dev build): every key event reaching the window, in one line: the key (a printing key
// that goes as text is not named), the modifiers SDL says are held, and the path it takes. Repeats are not logged.
// MLXR_FLAT_KEYLOG=1 adds the scancode, keycode and SDL's bits, and names every key.
static void keyEventLog(const SDL_Event* e, int route, int vk, int mods) {
    int down = e->type == SDL_KEYDOWN;
    if (g.keyLog)
        MLOG_I("flat: key %s scancode %d keycode 0x%x mods 0x%x%s: route %d vk 0x%02x", down ? "down" : "up",
               (int)e->key.keysym.scancode, (unsigned)e->key.keysym.sym, (unsigned)e->key.keysym.mod,
               e->key.repeat ? " (repeat)" : "", route, (unsigned)vk);
    if (e->key.repeat) return;
    char name[16], held[40];
    snprintf(held, sizeof(held), "%s%s%s%s", mods & 2 ? "+Ctrl" : "", mods & 4 ? "+Alt" : "", mods & 8 ? "+Win" : "",
             mods & 1 ? "+Shift" : "");
    const char* path = route == FLATUI_KEY_SEND        ? "to the PC as a key"
                       : route == FLATUI_KEY_SHORTCUT  ? "to the PC as a shortcut key"
                       : route == FLATUI_KEY_MODIFIER  ? "to the PC as a modifier key"
                       : route == FLATUI_KEY_SHIFT     ? "not sent alone (Shift rides on the keys)"
                       : route == FLATUI_KEY_NONE      ? "not sent (no PC key)"
                                                       : "not sent as a key (its text event carries it)";
    if (route == FLATUI_KEY_TEXT)
        MLOG_I("flat keys: a printing key %s, held %s: %s", down ? "down" : "up", held[0] ? held + 1 : "nothing", path);
    else
        MLOG_I("flat keys: %s %s, held %s: %s", vk ? flatui_vk_name(vk, name, sizeof(name)) : "a key",
               down ? "down" : "up", held[0] ? held + 1 : "nothing", path);
}

// Native (1.4.0, lane fullkb): a key or text event as the window's input (*in), also from the VR side's pump.
// Returns 1 if it makes one. Ctrl, Alt and Win as keys, and a printing key held with one of them as a shortcut key
// (flatui_key_route); a text event SDL makes for a shortcut's key right after it is dropped.
static int keyInput(const SDL_Event* e, FlatWinInput* in) {
    if (e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) {
        g.keys++;
        int vk = 0, down = e->type == SDL_KEYDOWN;
        int route = flatui_key_route((int)e->key.keysym.scancode, (int32_t)e->key.keysym.sym, (int)e->key.keysym.mod, &vk);
        int mods = flatui_key_mods(e->key.keysym.mod);
        g.dropShortcutText = down && route == FLATUI_KEY_SHORTCUT && !e->key.repeat;
        keyEventLog(e, route, vk, mods);
        // The PC repeats a held key itself, as with the physical keyboard
        if (!vk || route == FLATUI_KEY_SHIFT || e->key.repeat) return 0;
        memset(in, 0, sizeof(*in));
        in->vk = vk;
        in->down = down;
        in->mods = mods;
        return 1;
    }
    if (e->type != SDL_TEXTINPUT) return 0;
    g.texts++;
    char clean[sizeof(e->text.text) + 1];
    size_t n = flatui_text_clean(e->text.text, clean, sizeof(clean));
    int drop = g.dropShortcutText;
    g.dropShortcutText = 0;
    if (g.keyLog) {
        char hex[3 * sizeof(e->text.text) + 1];
        size_t h = 0;
        for (const unsigned char* p = (const unsigned char*)e->text.text; *p && h + 4 < sizeof(hex); p++)
            h += (size_t)snprintf(hex + h, sizeof(hex) - h, "%02x ", *p);
        hex[h] = 0;
        MLOG_I("flat: text \"%s\" (%s)%s", clean, hex, drop ? ": dropped (its key went as a shortcut)" : n ? "" : ": nothing to send");
    }
    else {
        // Dev build: every text event, its length only (never what was typed)
        MLOG_I("flat keys: text event, %zu bytes: %s", n,
               drop ? "dropped (its key went as a shortcut)" : n ? "to the PC as text" : "nothing to send");
    }
    if (!n || drop) return 0;
    memset(in, 0, sizeof(*in));
    snprintf(in->text, sizeof(in->text), "%s", clean);
    return 1;
}

static const char* eventName(Uint8 e) {
    switch (e) {
    case SDL_WINDOWEVENT_SHOWN: return "shown";
    case SDL_WINDOWEVENT_HIDDEN: return "hidden";
    case SDL_WINDOWEVENT_EXPOSED: return "exposed";
    case SDL_WINDOWEVENT_MINIMIZED: return "minimised";
    case SDL_WINDOWEVENT_MAXIMIZED: return "maximised";
    case SDL_WINDOWEVENT_RESTORED: return "restored";
    case SDL_WINDOWEVENT_FOCUS_GAINED: return "focus gained";
    case SDL_WINDOWEVENT_FOCUS_LOST: return "focus lost";
    case SDL_WINDOWEVENT_CLOSE: return "close asked";
    default: return NULL;
    }
}

int flatwin_open(const XrVk* vk, int streamW, int streamH) {
    if (flatwin_is_open()) return 0;
    if (!vk->deviceSwapchain || !xr_vk_has_instance_ext(vk, "VK_KHR_surface")) {
        MLOG_E("flat: the device has no window extensions");
        return -1;
    }
    if (!g.videoInit) {
        // gamescope's Xwayland: the launcher strips SDL_VIDEODRIVER for the client, and X11 is what was tested
        setenv("SDL_VIDEODRIVER", "x11", 1);
        // The theater's focus comes and goes with SteamVR's dashboard: a fullscreen window must stay up through it
        SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
        // Background pad events and Steam Input's pad, before SDL's video starts (a no-op when the pad thread did it)
        gamepadsSdlEnv();
        // From here on this thread pumps SDL's events; the pad thread only takes the controllers' from the queue
        gamepadsSdlWindowPumps(1);
        // Native (lane flatfix2): no Steam on-screen keyboard from SDL, set before the video starts (see
        // screenKeyboardOff); SteamDeck=0 only while it does
        const char* deck = getenv("SteamDeck");
        char deckWas[16] = "";
        int deckSet = screenKeyboardOff() && deck;
        // SDL_setenv: SDL 3 reads its own copy of the environment, made when it first looked (sdl2-compat's
        // SDL_setenv sets both)
        if (deckSet) {
            snprintf(deckWas, sizeof(deckWas), "%s", deck);
            SDL_setenv("SteamDeck", "0", 1);
        }
        int videoOk = SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS) == 0;
        if (deckSet) SDL_setenv("SteamDeck", deckWas, 1);
        if (!videoOk) {
            MLOG_E("flat: SDL video could not start: %s", SDL_GetError());
            gamepadsSdlWindowPumps(0);
            return -1;
        }
        g.videoInit = 1;
        MLOG_I("flat: SDL video driver %s", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "none");
    }
    if (!g.window) {
        // The whole of gamescope's X screen (its root is the size Steam's game resolution gives the app): gamescope
        // makes the swapchain the window's size, so a smaller window is a smaller picture scaled up in the theater.
        // MLXR_FLAT_FULLSCREEN=0 (tests, the headset probe): a plain window at the stream's size instead.
        SDL_DisplayMode dm;
        memset(&dm, 0, sizeof(dm));
        int haveDesktop = SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0;
        const char* fs = getenv("MLXR_FLAT_FULLSCREEN");
        g.fullscreen = !(fs && fs[0] == '0');
        int w, h;
        flatwin_start_size(g.fullscreen, haveDesktop ? dm.w : 0, haveDesktop ? dm.h : 0, streamW, streamH, &w, &h);
        Uint32 flags = SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE;
        if (g.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        g.window = SDL_CreateWindow("Moonlight XR for Frame", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags);
        if (!g.window) {
            MLOG_E("flat: SDL_CreateWindow failed: %s", SDL_GetError());
            return -1;
        }
        SDL_SetWindowOpacity(g.window, 0.0f);
        g.opacity = 0.0f;
        MLOG_I("flat: window made (hidden, opacity 0): %dx%d, %s; desktop %s%dx%d at %d Hz; stream %dx%d", w, h,
               g.fullscreen ? "fullscreen on the desktop" : "a plain window (MLXR_FLAT_FULLSCREEN=0)",
               haveDesktop ? "" : "unknown, ", dm.w, dm.h, dm.refresh_rate, streamW, streamH);
    }
    // Text as typed (SteamVR's keyboard comes through gamescope's input method): SDL 2 starts it with the video, SDL 3
    // (sdl2-compat) doesn't
    textInputOn("the window shown");
    {
        const char* kl = getenv("MLXR_FLAT_KEYLOG");
        g.keyLog = kl && kl[0] == '1';
        if (g.keyLog) MLOG_I("flat: key log on (MLXR_FLAT_KEYLOG=1): every key and text event is logged, typed text included");
    }
    unsigned int n = 0;
    const char* names[16];
    if (SDL_Vulkan_GetInstanceExtensions(g.window, &n, NULL) && n <= 16 && SDL_Vulkan_GetInstanceExtensions(g.window, &n, names)) {
        for (unsigned int i = 0; i < n; i++)
            if (!xr_vk_has_instance_ext(vk, names[i])) {
                MLOG_E("flat: SDL needs %s, which the device's instance doesn't have", names[i]);
                return -1;
            }
    }
    if (!SDL_Vulkan_CreateSurface(g.window, vk->instance, &g.surface)) {
        MLOG_E("flat: SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
        g.surface = VK_NULL_HANDLE;
        return -1;
    }
    VkBool32 ok = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(vk->phys, vk->queueFamily, g.surface, &ok);
    if (!ok) {
        MLOG_E("flat: the device's queue family %u cannot present to the window", vk->queueFamily);
        vkDestroySurfaceKHR(vk->instance, g.surface, NULL);
        g.surface = VK_NULL_HANDLE;
        return -1;
    }
    return 0;
}

void flatwin_drop_swapchain(const XrVk* vk, FlatWin* w) {
    vkDeviceWaitIdle(vk->device);
    for (uint32_t i = 0; i < FLATWIN_IMAGES; i++) {
        if (w->drawn[i]) vkDestroySemaphore(vk->device, w->drawn[i], NULL);
        if (w->views[i]) vkDestroyImageView(vk->device, w->views[i], NULL);
        w->drawn[i] = VK_NULL_HANDLE;
        w->views[i] = VK_NULL_HANDLE;
    }
    if (w->swapchain) vkDestroySwapchainKHR(vk->device, w->swapchain, NULL);
    w->swapchain = VK_NULL_HANDLE;
    w->count = 0;
}

int flatwin_swapchain(const XrVk* vk, FlatWin* w) {
    if (!flatwin_is_open()) return -1;
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk->phys, g.surface, &caps) != VK_SUCCESS) return -1;
    int pw = 0, ph = 0;
    SDL_Vulkan_GetDrawableSize(g.window, &pw, &ph);
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX) ext = (VkExtent2D){ (uint32_t)pw, (uint32_t)ph };
    if (ext.width == 0 || ext.height == 0) return 1;
    uint32_t nf = 0;
    VkSurfaceFormatKHR formats[32];
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk->phys, g.surface, &nf, NULL);
    if (nf > 32) nf = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk->phys, g.surface, &nf, formats);
    if (nf == 0) return -1;
    // UNORM: the warp writes the picture's own (gamma) values, as the display wants them
    VkSurfaceFormatKHR fmt = formats[0];
    for (uint32_t i = 0; i < nf; i++)
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            fmt = formats[i];
            break;
        }
    flatwin_drop_swapchain(vk, w);
    uint32_t want = caps.minImageCount + 1;
    if (caps.maxImageCount && want > caps.maxImageCount) want = caps.maxImageCount;
    if (want > FLATWIN_IMAGES) want = FLATWIN_IMAGES;
    VkSwapchainCreateInfoKHR ci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    ci.surface = g.surface;
    ci.minImageCount = want;
    ci.imageFormat = fmt.format;
    ci.imageColorSpace = fmt.colorSpace;
    ci.imageExtent = ext;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha & -caps.supportedCompositeAlpha);
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR; // paced by the display (the theater's refresh under gamescope)
    ci.clipped = VK_TRUE;
    VkResult r = vkCreateSwapchainKHR(vk->device, &ci, NULL, &w->swapchain);
    if (r != VK_SUCCESS) {
        MLOG_E("flat: vkCreateSwapchainKHR failed (%d)", (int)r);
        w->swapchain = VK_NULL_HANDLE;
        return -1;
    }
    // The driver may make more images than asked: more than FLATWIN_IMAGES can't be drawn into (VK_INCOMPLETE)
    uint32_t made = 0;
    vkGetSwapchainImagesKHR(vk->device, w->swapchain, &made, NULL);
    w->count = FLATWIN_IMAGES;
    r = made <= FLATWIN_IMAGES ? vkGetSwapchainImagesKHR(vk->device, w->swapchain, &w->count, w->images) : VK_INCOMPLETE;
    if (r != VK_SUCCESS || w->count == 0) {
        MLOG_E("flat: the swapchain has %u images (%d), at most %d can be used", made, (int)r, FLATWIN_IMAGES);
        vkDestroySwapchainKHR(vk->device, w->swapchain, NULL);
        w->swapchain = VK_NULL_HANDLE;
        w->count = 0;
        return -1;
    }
    VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < w->count; i++) {
        vkCreateSemaphore(vk->device, &si, NULL, &w->drawn[i]);
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = w->images[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt.format;
        vi.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCreateImageView(vk->device, &vi, NULL, &w->views[i]);
    }
    w->format = fmt.format;
    w->extent = ext;
    w->stale = 0;
    w->made++;
    SDL_DisplayMode dm, desk;
    memset(&dm, 0, sizeof(dm));
    memset(&desk, 0, sizeof(desk));
    int di = SDL_GetWindowDisplayIndex(g.window);
    w->refreshHz = di >= 0 && SDL_GetCurrentDisplayMode(di, &dm) == 0 && dm.refresh_rate > 0 ? dm.refresh_rate : 60;
    atomic_store(&g_reportedHz, dm.refresh_rate > 0 ? dm.refresh_rate : -1);
    SDL_GetDesktopDisplayMode(di >= 0 ? di : 0, &desk);
    SDL_Rect bounds = { 0, 0, 0, 0 };
    SDL_GetDisplayBounds(di >= 0 ? di : 0, &bounds);
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g.window, &ww, &wh);
    // The desktop (the X root: gamescope's own size for this app) next to the window and the swapchain, for the
    // headset's question of what decides the theater screen's shape
    MLOG_I("flat: window swapchain %ux%u, %u images, format %d, FIFO at %d Hz (made %llu); window %dx%d (drawable "
           "%dx%d, %s), desktop %dx%d at %d Hz, display %d bounds %dx%d at %d,%d", ext.width, ext.height,
           w->count, (int)fmt.format, w->refreshHz, (unsigned long long)w->made, ww, wh, pw, ph,
           (SDL_GetWindowFlags(g.window) & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP ? "fullscreen"
                                                                                                    : "windowed",
           desk.w, desk.h, desk.refresh_rate, di, bounds.w, bounds.h, bounds.x, bounds.y);
    return 0;
}

void flatwin_test_resize(int width, int height) {
    if (!g.window || width <= 0 || height <= 0) return;
    // A fullscreen window keeps the desktop's size whatever it is asked: it leaves fullscreen first
    if (SDL_GetWindowFlags(g.window) & SDL_WINDOW_FULLSCREEN) {
        int r = SDL_SetWindowFullscreen(g.window, 0);
        MLOG_I("flat: test resize: fullscreen off first%s%s", r ? ": " : "", r ? SDL_GetError() : "");
    }
    SDL_SetWindowSize(g.window, width, height);
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g.window, &ww, &wh);
    MLOG_I("flat: test resize: asked %dx%d, the window says %dx%d", width, height, ww, wh);
}

void flatwin_start_size(int fullscreen, int desktopW, int desktopH, int streamW, int streamH, int* w, int* h) {
    if (fullscreen && desktopW > 0 && desktopH > 0) {
        *w = desktopW;
        *h = desktopH;
    }
    else if (!fullscreen && streamW > 0 && streamH > 0) {
        *w = streamW;
        *h = streamH;
    }
    else if (desktopW > 0 && desktopH > 0) {
        *w = desktopW;
        *h = desktopH;
    }
    else {
        *w = 1280;
        *h = 720;
    }
}

void flatwin_fade(int opaque) {
    if (!g.window) return;
    if (!g.shown && opaque) {
        SDL_ShowWindow(g.window);
        g.shown = 1;
    }
    float o = opaque ? 1.0f : 0.0f;
    if (!opaque) flatlaser_end("Flat ends"); // SteamVR left before VR's session (or the end)
    if (o == g.opacity) return;
    // _NET_WM_WINDOW_OPACITY: gamescope skips a window at 0, so VR keeps the theater (Azahar for Frame's rule)
    int r = SDL_SetWindowOpacity(g.window, o);
    g.opacity = o;
    if (opaque) SDL_RaiseWindow(g.window);
    MLOG_I("flat: window %s%s%s", opaque ? "opaque (flat)" : "see-through for VR (still mapped)", r ? ": " : "",
           r ? SDL_GetError() : "");
}

void flatwin_cursor(int shown) {
    shown = shown ? 1 : 0;
    if (!g.window || shown == g.cursor) return;
    SDL_ShowCursor(shown ? SDL_ENABLE : SDL_DISABLE);
    if (g.cursor < 0) MLOG_I("flat: the window's pointer hides over the picture (the PC draws its own)");
    g.cursor = shown;
}

void flatwin_take_input_counts(unsigned* keys, unsigned* texts) {
    *keys = g.keys;
    *texts = g.texts;
    g.keys = g.texts = 0;
}

int flatwin_has_focus(void) { return g.window && (SDL_GetWindowFlags(g.window) & SDL_WINDOW_INPUT_FOCUS) != 0; }

// Native (lane flatbtn): text input on without Steam's on-screen keyboard. SDL 3 (3.4.2 under sdl2-compat 2.32.64 on
// SteamOS) shows the screen keyboard with every SDL_StartTextInput when SDL_ENABLE_SCREEN_KEYBOARD is unset and
// Steam's SteamDeck=1 is in the environment (SDL_video.c AutoShowingScreenKeyboard); its X11 driver then opens
// steam://open/keyboard?XPosition=0&YPosition=0&Width=0&Height=0&Mode=1 (SDL_x11keyboard.c X11_ShowScreenKeyboard),
// which Steam answers with its keyboard, or Full Keyboard in its place. The hint stops only that: text input stays
// on, so gamescope's input method (SteamVR's keyboard, Full Keyboard) still types.
// Native (lane flatfix2): Dev 17 set the hint at the first textInputOn, after the window was made, and the keyboard
// still came up: sdl2-compat turns text input on with the video (as SDL 2 did) and, in 2.32.64, starts it again on
// every new window (FinishWindowCreation -> SDL3_StartTextInputWithProperties) with the hint still unset. So it is set
// before SDL's video starts, and SteamDeck reads 0 while the video starts (SDL 3's X11 driver takes is_steam_deck
// from it then: no Steam keyboard support at all for this process); it is back as it was right after, for anything
// this process starts. MLXR_FLAT_SCREEN_KEYBOARD=1: SDL's own choice, as before. Any request SDL made is logged.
static int screenKeyboardOff(void) {
    static int off = -1;
    if (off < 0) {
        const char* e = getenv("MLXR_FLAT_SCREEN_KEYBOARD");
        off = !(e && e[0] == '1');
        if (off) SDL_SetHintWithPriority("SDL_ENABLE_SCREEN_KEYBOARD", "0", SDL_HINT_OVERRIDE); // over an env var too
        const char* deck = getenv("SteamDeck");
        MLOG_I("flat: text input without Steam's on-screen keyboard: %s (SteamDeck=%s%s)",
               off ? "SDL_ENABLE_SCREEN_KEYBOARD=0 before SDL's video starts" : "off, SDL's own choice (MLXR_FLAT_SCREEN_KEYBOARD=1)",
               deck ? deck : "unset", off && deck ? ", read as 0 while SDL's video starts" : "");
    }
    return off;
}

static void textInputOn(const char* why) {
    screenKeyboardOff();
    SDL_StartTextInput();
    if (g.window && SDL_IsScreenKeyboardShown(g.window))
        MLOG_I("flat: keyboard request: SDL asked Steam for its on-screen keyboard (steam://open/keyboard) when text input "
               "went on (%s)", why);
}

// Native (1.4.0, Dev 5): the keyboard's way into the window, for the headset's "the first key, then nothing". SDL's own
// keyboard focus is read each pump and a change logged in one short line; on a gain, text input is asked for again (a
// focus that went to another surface, SteamVR's keyboard overlay say, may have ended it).
static void keyboardFocusCheck(const char* why) {
    SDL_Window* k = SDL_GetKeyboardFocus();
    int now = !k ? 0 : k == g.window ? 1 : 2;
    if (now == g.kbFocus) return;
    int was = g.kbFocus;
    g.kbFocus = now;
    if (now == 1 && was >= 0) {
        textInputOn(why);
        MLOG_I("flat: keyboard focus: this window (%s; text input on again: %s)", why, SDL_IsTextInputActive() ? "yes" : "no");
    }
    else {
        MLOG_I("flat: keyboard focus: %s (%s)", now == 1 ? "this window" : now == 0 ? "none" : "another window", why);
    }
}

// Native (1.4.0): under gamescope's OpenVR backend the laser's pointer is off when the window is smaller than its
// 1920x1080 output (the fitted screen); moved back under the laser (MLXR_FLAT_POINTER_FIX=0: off). Used when the
// client's own laser (flat_laser.h) has no hit.
static void pointerFix(int* x, int* y, const char* what) {
    static int fixOn = -1;
    if (fixOn < 0) {
        const char* f = getenv("MLXR_FLAT_POINTER_FIX");
        fixOn = !(f && strcmp(f, "0") == 0);
    }
    if (!fixOn || !g.window) return;
    int ww = 0, wh = 0, ow = 1920, oh = 1080;
    flatmode_output(&ow, &oh);
    SDL_GetWindowSize(g.window, &ww, &wh);
    int rx = *x, ry = *y;
    flatui_pointer_fix(ww, wh, ow, oh, x, y);
    static unsigned long moves;
    if ((rx != *x || ry != *y) && (++moves <= 5 || moves % 300 == 0))
        MLOG_I("flat: %s %d,%d moved under the laser to %d,%d (window %dx%d in %dx%d)", what, rx, ry, *x, *y, ww, wh, ow, oh);
}

static int64_t pumpNowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void flatwin_pump(FlatWinEvents* ev) {
    memset(ev, 0, sizeof(*ev));
    ev->focus = -1;
    ev->x = ev->y = -1;
    SDL_PumpEvents();
    SDL_Event e;
    // Native (1.4.0, lane flat-laser): this pump's pointer activity from gamescope, for the client's laser
    int activity = 0, rawFresh = 0, buttonEvent = 0, fixX = -1, fixY = -1;
    int fingerFresh = 0, fingerDown = 0, touchButtonDown = 0, fingerX = 0, fingerY = 0;
    int ww = 0, wh = 0;
    if (g.window) SDL_GetWindowSize(g.window, &ww, &wh);
    // Everything but the controllers' (SDL_JOYAXISMOTION .. 0x6FF), which the pad thread takes
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_FIRSTEVENT, SDL_JOYAXISMOTION - 1) > 0
           || SDL_PeepEvents(&e, 1, SDL_GETEVENT, 0x700, SDL_LASTEVENT) > 0) {
        switch (e.type) {
        case SDL_QUIT:
            ev->closeAsked = 1;
            break;
        case SDL_WINDOWEVENT: {
            const char* n = eventName(e.window.event);
            if (n) MLOG_I("flat: window %s", n);
            ev->window = 1;
            if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED) ev->resized = 1;
            if (e.window.event == SDL_WINDOWEVENT_CLOSE) ev->closeAsked = 1;
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) ev->focus = 1;
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) ev->focus = 0;
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED || e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                keyboardFocusCheck(e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED ? "focus gained" : "focus lost");
            break;
        }
        case SDL_KEYMAPCHANGED:
            // gamescope's input method swaps the keymap for a character it can't type with the one it has
            g.keymaps++;
            if (g.keymaps <= 20 || g.keymaps % 100 == 0)
                MLOG_I("flat: keymap changed (%lu so far)%s", g.keymaps, g.keymaps == 20 ? "; from now on every 100th" : "");
            break;
        case SDL_MOUSEMOTION: {
            ev->mouseMoved = 1;
            activity = rawFresh = 1;
            int mx = e.motion.x, my = e.motion.y;
            g.rawX = mx;
            g.rawY = my;
            pointerFix(&mx, &my, "pointer");
            ev->x = fixX = mx;
            ev->y = fixY = my;
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            activity = buttonEvent = 1;
            int touch = e.button.which == SDL_TOUCH_MOUSEID;
            if (e.button.button >= 1 && e.button.button <= 3) {
                unsigned bit = 1u << e.button.button;
                if (e.type == SDL_MOUSEBUTTONDOWN) {
                    ev->buttonDown[e.button.button] = 1;
                    g.held |= bit;
                }
                else {
                    ev->buttonUp[e.button.button] = 1;
                    g.held &= ~bit;
                }
            }
            if (touch && e.type == SDL_MOUSEBUTTONDOWN) touchButtonDown = 1;
            // SDL's mouse button made from a touch is held inside the window (SDL_touch.c clamps it); the touch's
            // own position isn't, and gamescope doesn't clamp a touch: the bottom strip's clicks are there
            int bx = touch && fingerFresh ? fingerX : e.button.x, by = touch && fingerFresh ? fingerY : e.button.y;
            if (g.buttonsLogged < 8) {
                g.buttonsLogged++;
                MLOG_I("flat: button %d %s from %s at %d,%d%s", e.button.button, e.type == SDL_MOUSEBUTTONDOWN ? "down" : "up",
                       touch ? "a touch (SDL's)" : "the mouse", e.button.x, e.button.y,
                       touch && fingerFresh ? " (the touch itself further on)" : "");
            }
            pointerFix(&bx, &by, "button");
            ev->x = fixX = bx;
            ev->y = fixY = by;
            break;
        }
        case SDL_FINGERDOWN:
        case SDL_FINGERUP:
        case SDL_FINGERMOTION:
            // gamescope's passthrough touch (its laser clicks): SDL gives the touch in 0..1 of the window, not
            // clamped, and makes mouse events of it (SDL_TOUCH_MOUSEID, clamped) that carry the buttons
            activity = 1;
            fingerFresh = 1;
            fingerX = (int)(e.tfinger.x * (float)(ww > 1 ? ww - 1 : 1) + 0.5f);
            fingerY = (int)(e.tfinger.y * (float)(wh > 1 ? wh - 1 : 1) + 0.5f);
            if (e.type == SDL_FINGERDOWN) fingerDown = 1;
            if (g.fingersLogged < 8 && (e.type != SDL_FINGERMOTION || g.fingersLogged < 4)) {
                g.fingersLogged++;
                MLOG_I("flat: touch %s %.4f,%.4f (window %d,%d of %dx%d), touch device %lld finger %lld",
                       e.type == SDL_FINGERDOWN ? "down" : e.type == SDL_FINGERUP ? "up" : "moved", e.tfinger.x,
                       e.tfinger.y, fingerX, fingerY, ww, wh, (long long)e.tfinger.touchId, (long long)e.tfinger.fingerId);
            }
            break;
        case SDL_MOUSEWHEEL:
            ev->wheel += e.wheel.y;
            break;
        case SDL_KEYDOWN:
        case SDL_KEYUP:
        case SDL_TEXTINPUT:
            if (ev->nInputs < FLATWIN_INPUTS && keyInput(&e, &ev->inputs[ev->nInputs])) ev->nInputs++;
            break;
        case SDL_TEXTEDITING:
            if (g.keyLog) MLOG_I("flat: text being composed \"%s\" (start %d, length %d): not sent", e.edit.text,
                                 e.edit.start, e.edit.length);
            break;
        default:
            break;
        }
    }
    keyboardFocusCheck("read after the events");
    if (fingerDown && !touchButtonDown && !g.lonelyFingerSaid) {
        g.lonelyFingerSaid = 1;
        MLOG_I("flat: a touch came down with no mouse button from SDL (SDL's touch mouse events off?): no click");
    }
    // Native (1.4.0, lane flat-laser): the client's own laser, where it meets gamescope's panel, in place of
    // gamescope's pointer (flat_laser.h; MLXR_FLAT_LASER=0: off)
    if (g.window && ww > 0 && wh > 0) {
        FlatLaserInput in;
        memset(&in, 0, sizeof(in));
        in.winW = ww;
        in.winH = wh;
        in.activity = activity;
        in.held = g.held != 0;
        in.rawX = g.rawX;
        in.rawY = g.rawY;
        in.rawFresh = rawFresh;
        in.fixX = fixX;
        in.fixY = fixY;
        in.buttonEvent = buttonEvent;
        int lx = 0, ly = 0;
        if (flatlaser_frame(&in, pumpNowMs(), &lx, &ly)) {
            ev->x = lx;
            ev->y = ly;
            ev->mouseMoved = 1;
        }
    }
}

// Native (1.4.0, lane fullkb): every key the VR side's sink holds down is let go there
static void idleRelease(const char* why) {
    int n = 0;
    for (int vk = 0; vk < 256; vk++) {
        if (!(g.idleHeld[vk / 8] & (1u << (vk % 8)))) continue;
        g.idleHeld[vk / 8] &= (uint8_t)~(1u << (vk % 8));
        if (!g.idleSink) continue;
        FlatWinInput in;
        memset(&in, 0, sizeof(in));
        in.vk = vk;
        g.idleSink(g.idleUser, &in);
        n++;
    }
    if (n) MLOG_I("flat keys: %d held key(s) let go in VR (%s)", n, why);
}

void flatwin_set_idle_input(FlatWinInputSink sink, void* user) {
    if (sink != g.idleSink || user != g.idleUser) idleRelease(sink ? "a new sink" : "VR's frame loop ended");
    g.idleSink = sink;
    g.idleUser = user;
}

void flatwin_pump_idle(void) {
    if (!g.videoInit) return;
    SDL_PumpEvents();
    g.idlePumps++;
    SDL_Event e;
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_FIRSTEVENT, SDL_JOYAXISMOTION - 1) > 0
           || SDL_PeepEvents(&e, 1, SDL_GETEVENT, 0x700, SDL_LASTEVENT) > 0) {
        if (e.type == SDL_WINDOWEVENT) {
            const char* n = eventName(e.window.event);
            if (n) MLOG_I("flat: window %s (not shown: dropped)", n);
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) idleRelease("the window lost the focus");
        }
        // Native (1.4.0, lane fullkb): in VR the window stays mapped (see-through), and gamescope's keyboard focus
        // may be on it: a keyboard typing through gamescope (Full Keyboard's libei, SteamVR's input method) reaches
        // it there. Its keys and text go to the VR side's sink (flatwin_set_idle_input), as the flat window's do.
        FlatWinInput in;
        if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP || e.type == SDL_TEXTINPUT) && keyInput(&e, &in)) {
            if (!g.idleSink) {
                MLOG_I("flat keys: not sent (outside the flat window and VR's frame loop)");
                continue;
            }
            if (in.vk) {
                if (in.down) g.idleHeld[in.vk / 8] |= (uint8_t)(1u << (in.vk % 8));
                else g.idleHeld[in.vk / 8] &= (uint8_t)~(1u << (in.vk % 8));
            }
            g.idleSink(g.idleUser, &in);
        }
    }
    if (g.idlePumps == 1) MLOG_I("flat: SDL events pumped outside the flat window (controllers keep working in VR)");
}

void flatwin_destroy(const XrVk* vk) {
    if (g.window) {
        flatwin_fade(0);
        SDL_PumpEvents();
    }
    if (g.surface && vk && vk->instance) vkDestroySurfaceKHR(vk->instance, g.surface, NULL);
    g.surface = VK_NULL_HANDLE;
    if (g.window) {
        SDL_DestroyWindow(g.window);
        MLOG_I("flat: window destroyed");
    }
    g.window = NULL;
    if (g.videoInit) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        gamepadsSdlWindowPumps(0);
    }
    g.videoInit = 0;
    g.shown = 0;
    g.cursor = -1;
    g.kbFocus = -1;
    g.rawX = g.rawY = -1;
    g.held = 0;
}
