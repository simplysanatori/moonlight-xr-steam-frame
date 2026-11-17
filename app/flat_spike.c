// Moonlight XR Native: --flat-spike, a dev check for the flat/VR plan (phase 0.5). Not for users. GPLv3.
//
//   moonlight-xr --flat-spike [--seconds N] [--spike-vr N] [--spike-resize]
//
// What a flat start of the client would do, and nothing else (no stream, no pad thread, no evdev):
//  1. one Vulkan device for the run, made through a throwaway XrInstance (no session; destroyed at
//     once) with the window extensions (xr_vk.c, MLXR_VK_WINDOW_EXTS=1 set here); made by the app
//     when there is no runtime;
//  2. an SDL2 window on X11 (SDL_VIDEODRIVER forced to x11), made at opacity 0, shown, then made
//     opaque, its colour cycling at the display's rate for --seconds (default 10); the window and
//     focus events, the SDL joysticks and game controllers (is Steam Input's virtual pad there?) and
//     their buttons logged, with the present rate each second;
//  3. the window faded to opacity 0; with --spike-vr N, kept mapped at 0 while a second XrInstance
//     takes the same device (xr_vk_attach) for a VR session of N seconds showing one quad;
//  4. two more frames at opacity 0 on the same device, then the window destroyed, then the device.
// --spike-resize resizes the window half way through step 2 (the swapchain is made again).
// Everything goes to moonlight.log with "spike:" in front.
#include "flat_spike.h"

#include <SDL.h>
#include <SDL_syswm.h>
#include <SDL_vulkan.h>
#include <math.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../input/gamepads_sdl.h"
#include "../video/vk_import.h"
#include "../xr/mlxr_log.h"
#include "../xr/xr_vk.h"

#define SPIKE_IMAGES 8

static atomic_int g_stop;

static void onSignal(int sig) {
    (void)sig;
    atomic_store(&g_stop, 1);
}

static double nowS(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void logEnv(void) {
    static const char* const names[] = {
        "SDL_VIDEODRIVER", "DISPLAY", "WAYLAND_DISPLAY", "XDG_SESSION_TYPE", "XDG_CURRENT_DESKTOP",
        "SteamAppId", "SteamGameId", "SteamOverlayGameId", "STEAM_COMPAT_APP_ID", "SteamDeck",
        "STEAM_GAMESCOPE_VIRTUAL_WHITE", "GAMESCOPE_WAYLAND_DISPLAY", "GAMESCOPE_XWAYLAND_SERVER_ID",
        "ENABLE_GAMESCOPE_WSI", "SDL_GAMECONTROLLERCONFIG", "SDL_GAMECONTROLLER_IGNORE_DEVICES",
        "SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT", "SDL_JOYSTICK_HIDAPI", "XR_RUNTIME_JSON", "LD_PRELOAD",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const char* v = getenv(names[i]);
        MLOG_I("spike: env %s=%s", names[i], v ? v : "(unset)");
    }
}

// ---- the device -----------------------------------------------------------------------

static XrInstance makeXrInstance(XrSystemId* sys, const char* why) {
    const char* ext = XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
    strcpy(ici.applicationInfo.applicationName, "Moonlight XR for Frame");
    strcpy(ici.applicationInfo.engineName, "mlxr");
    ici.applicationInfo.applicationVersion = 4;
    ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ici.enabledExtensionCount = 1;
    ici.enabledExtensionNames = &ext;
    XrInstance inst = XR_NULL_HANDLE;
    double t = nowS();
    XrResult r = xrCreateInstance(&ici, &inst);
    if (XR_FAILED(r)) {
        MLOG_W("spike: %s: xrCreateInstance failed (%d)", why, (int)r);
        return XR_NULL_HANDLE;
    }
    XrSystemGetInfo sgi = { XR_TYPE_SYSTEM_GET_INFO };
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    r = xrGetSystem(inst, &sgi, sys);
    if (XR_FAILED(r)) {
        MLOG_W("spike: %s: xrGetSystem failed (%d), no headset", why, (int)r);
        xrDestroyInstance(inst);
        return XR_NULL_HANDLE;
    }
    MLOG_I("spike: %s: XrInstance made in %.0f ms", why, (nowS() - t) * 1000.0);
    return inst;
}

// The device of the run: through a throwaway XrInstance, or the app's own without a runtime
static int makeDevice(XrVk* vk) {
    uint32_t nImp = 0;
    const char* const* imp = mlxr_vkimp_device_extensions(&nImp);
    XrSystemId sys = 0;
    XrInstance inst = makeXrInstance(&sys, "flat start");
    if (inst != XR_NULL_HANDLE) {
        int rc = xr_vk_create(inst, sys, imp, nImp, vk);
        double t = nowS();
        XrResult r = xrDestroyInstance(inst);
        MLOG_I("spike: flat start: the throwaway XrInstance destroyed (%d) in %.0f ms, device %s", (int)r,
               (nowS() - t) * 1000.0, rc == 0 ? "kept" : "not made");
        if (rc == 0) return 0;
    }
    MLOG_I("spike: no runtime: the device is the app's own");
    return xr_vk_create_local(imp, nImp, vk);
}

// ---- the window ------------------------------------------------------------------------

typedef struct Win {
    SDL_Window* window;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkFormat format;
    VkExtent2D extent;
    uint32_t count;
    VkImage images[SPIKE_IMAGES];
    VkSemaphore acquired;
    VkSemaphore drawn[SPIKE_IMAGES];
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    int stale;          // the swapchain is made again before the next frame
    uint64_t presents;  // since the last rate line
    uint64_t made;      // swapchains made
} Win;

static void swapchainDrop(const XrVk* vk, Win* w) {
    vkDeviceWaitIdle(vk->device);
    for (uint32_t i = 0; i < SPIKE_IMAGES; i++) {
        if (w->drawn[i]) vkDestroySemaphore(vk->device, w->drawn[i], NULL);
        w->drawn[i] = VK_NULL_HANDLE;
    }
    if (w->swapchain) vkDestroySwapchainKHR(vk->device, w->swapchain, NULL);
    w->swapchain = VK_NULL_HANDLE;
    w->count = 0;
}

static int swapchainMake(const XrVk* vk, Win* w) {
    VkSwapchainKHR old = w->swapchain;
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk->phys, w->surface, &caps) != VK_SUCCESS) return -1;
    int pw = 0, ph = 0;
    SDL_Vulkan_GetDrawableSize(w->window, &pw, &ph);
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX) ext = (VkExtent2D){ (uint32_t)pw, (uint32_t)ph };
    if (ext.width == 0 || ext.height == 0) return -1; // minimised: try again later
    uint32_t nf = 0;
    VkSurfaceFormatKHR formats[32];
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk->phys, w->surface, &nf, NULL);
    if (nf > 32) nf = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk->phys, w->surface, &nf, formats);
    if (nf == 0) return -1;
    VkSurfaceFormatKHR fmt = formats[0];
    for (uint32_t i = 0; i < nf; i++)
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            fmt = formats[i];
            break;
        }
    uint32_t want = caps.minImageCount + 1;
    if (caps.maxImageCount && want > caps.maxImageCount) want = caps.maxImageCount;
    if (want > SPIKE_IMAGES) want = SPIKE_IMAGES;
    VkSwapchainCreateInfoKHR ci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    ci.surface = w->surface;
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
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR; // the display's rate
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    VkResult r = vkCreateSwapchainKHR(vk->device, &ci, NULL, &sc);
    if (old) {
        vkDeviceWaitIdle(vk->device);
        for (uint32_t i = 0; i < SPIKE_IMAGES; i++) {
            if (w->drawn[i]) vkDestroySemaphore(vk->device, w->drawn[i], NULL);
            w->drawn[i] = VK_NULL_HANDLE;
        }
        vkDestroySwapchainKHR(vk->device, old, NULL);
        w->swapchain = VK_NULL_HANDLE;
    }
    if (r != VK_SUCCESS) {
        MLOG_E("spike: vkCreateSwapchainKHR failed (%d)", (int)r);
        return -1;
    }
    w->swapchain = sc;
    w->count = SPIKE_IMAGES;
    vkGetSwapchainImagesKHR(vk->device, sc, &w->count, w->images);
    VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < w->count; i++) vkCreateSemaphore(vk->device, &si, NULL, &w->drawn[i]);
    w->format = fmt.format;
    w->extent = ext;
    w->stale = 0;
    w->made++;
    MLOG_I("spike: window swapchain %ux%u, %u images, format %d, FIFO (made %llu time%s; drawable %dx%d)",
           ext.width, ext.height, w->count, (int)fmt.format, (unsigned long long)w->made, w->made == 1 ? "" : "s", pw,
           ph);
    return 0;
}

// One frame of a solid colour; 0 when it went up (or was skipped for a swapchain made again)
static int winFrame(const XrVk* vk, Win* w, float r, float g, float b) {
    if (w->stale || !w->swapchain) {
        if (swapchainMake(vk, w) != 0) return -1;
    }
    vkWaitForFences(vk->device, 1, &w->fence, VK_TRUE, UINT64_MAX);
    uint32_t idx = 0;
    VkResult ar = vkAcquireNextImageKHR(vk->device, w->swapchain, 1000000000ull, w->acquired, VK_NULL_HANDLE, &idx);
    if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
        MLOG_I("spike: acquire: out of date, swapchain made again");
        w->stale = 1;
        return 0;
    }
    if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
        MLOG_E("spike: vkAcquireNextImageKHR failed (%d)", (int)ar);
        return -1;
    }
    vkResetFences(vk->device, 1, &w->fence);
    vkResetCommandBuffer(w->cmd, 0);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(w->cmd, &bi);
    xr_vk_image_barrier(w->cmd, w->images[idx], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkClearColorValue c = { { r, g, b, 1.0f } };
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(w->cmd, w->images[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c, 1, &range);
    xr_vk_image_barrier(w->cmd, w->images[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                        VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    vkEndCommandBuffer(w->cmd);
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &w->acquired;
    si.pWaitDstStageMask = &stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &w->cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &w->drawn[idx];
    if (vkQueueSubmit(vk->queue, 1, &si, w->fence) != VK_SUCCESS) {
        MLOG_E("spike: vkQueueSubmit failed");
        return -1;
    }
    VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &w->drawn[idx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &w->swapchain;
    pi.pImageIndices = &idx;
    VkResult pr = vkQueuePresentKHR(vk->queue, &pi);
    if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR || ar == VK_SUBOPTIMAL_KHR) {
        MLOG_I("spike: present: %s, swapchain made again", pr == VK_ERROR_OUT_OF_DATE_KHR ? "out of date" : "suboptimal");
        w->stale = 1;
    }
    else if (pr != VK_SUCCESS) {
        MLOG_E("spike: vkQueuePresentKHR failed (%d)", (int)pr);
        return -1;
    }
    w->presents++;
    return 0;
}

static const char* windowEventName(Uint8 e) {
    switch (e) {
    case SDL_WINDOWEVENT_SHOWN: return "shown";
    case SDL_WINDOWEVENT_HIDDEN: return "hidden";
    case SDL_WINDOWEVENT_EXPOSED: return "exposed";
    case SDL_WINDOWEVENT_MOVED: return "moved";
    case SDL_WINDOWEVENT_RESIZED: return "resized";
    case SDL_WINDOWEVENT_SIZE_CHANGED: return "size changed";
    case SDL_WINDOWEVENT_MINIMIZED: return "minimised";
    case SDL_WINDOWEVENT_MAXIMIZED: return "maximised";
    case SDL_WINDOWEVENT_RESTORED: return "restored";
    case SDL_WINDOWEVENT_ENTER: return "pointer in";
    case SDL_WINDOWEVENT_LEAVE: return "pointer out";
    case SDL_WINDOWEVENT_FOCUS_GAINED: return "focus gained";
    case SDL_WINDOWEVENT_FOCUS_LOST: return "focus lost";
    case SDL_WINDOWEVENT_CLOSE: return "close asked";
    case SDL_WINDOWEVENT_TAKE_FOCUS: return "take focus";
    default: return "other";
    }
}

static void logController(int index) {
    SDL_GameController* c = SDL_GameControllerOpen(index);
    if (c == NULL) {
        MLOG_W("spike: game controller %d cannot be opened (%s)", index, SDL_GetError());
        return;
    }
    GpInfo info;
    gpSdlDescribe(c, &info);
    SDL_Joystick* js = SDL_GameControllerGetJoystick(c);
    int steamVirtual = info.vendor == 0x28de && info.product == 0x11ff;
    MLOG_I("spike: game controller added: \"%s\" %04x:%04x guid %s type %s, instance %d, path %s%s%s", info.name,
           info.vendor, info.product, info.guid, gpSdlTypeName(SDL_GameControllerGetType(c)),
           (int)SDL_JoystickInstanceID(js),
#if SDL_VERSION_ATLEAST(2, 24, 0)
           SDL_GameControllerPath(c) ? SDL_GameControllerPath(c) : "?",
#else
           "?",
#endif
           steamVirtual ? " (Steam Input's virtual pad)" : "",
           gpIgnoreReason(&info, getenv("MLXR_GAMEPAD_IGNORE")) ? " (the app would ignore it)" : "");
    // kept open for its button events; closed by SDL_Quit
}

// Every SDL event so far, logged; returns 1 when the window was asked to close
static int pumpEvents(Win* w) {
    int quit = 0;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_WINDOWEVENT:
            if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                w->stale = 1;
            }
            if (ev.window.event == SDL_WINDOWEVENT_CLOSE) quit = 1;
            if (ev.window.event == SDL_WINDOWEVENT_MOVED || ev.window.event == SDL_WINDOWEVENT_RESIZED
                || ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                MLOG_I("spike: window %s (%d, %d)", windowEventName(ev.window.event), (int)ev.window.data1,
                       (int)ev.window.data2);
            }
            else {
                MLOG_I("spike: window %s (flags 0x%x)", windowEventName(ev.window.event),
                       (unsigned)SDL_GetWindowFlags(w->window));
            }
            break;
        case SDL_QUIT:
            MLOG_I("spike: SDL quit event");
            quit = 1;
            break;
        case SDL_JOYDEVICEADDED: {
            SDL_JoystickGUID g = SDL_JoystickGetDeviceGUID(ev.jdevice.which);
            char guid[40];
            SDL_JoystickGetGUIDString(g, guid, sizeof(guid));
            const char* name = SDL_JoystickNameForIndex(ev.jdevice.which);
            MLOG_I("spike: joystick added: \"%s\" %04x:%04x guid %s, index %d, %s", name ? name : "?",
                   SDL_JoystickGetDeviceVendor(ev.jdevice.which), SDL_JoystickGetDeviceProduct(ev.jdevice.which), guid,
                   (int)ev.jdevice.which,
                   SDL_IsGameController(ev.jdevice.which) ? "a game controller" : "no game controller mapping");
            break;
        }
        case SDL_JOYDEVICEREMOVED:
            MLOG_I("spike: joystick removed (instance %d)", (int)ev.jdevice.which);
            break;
        case SDL_CONTROLLERDEVICEADDED:
            logController(ev.cdevice.which);
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            MLOG_I("spike: game controller removed (instance %d)", (int)ev.cdevice.which);
            break;
        case SDL_CONTROLLERBUTTONDOWN:
            MLOG_I("spike: pad %d button %s", (int)ev.cbutton.which,
                   SDL_GameControllerGetStringForButton((SDL_GameControllerButton)ev.cbutton.button));
            break;
        case SDL_KEYDOWN:
            MLOG_I("spike: key %s (window focus %s)", SDL_GetKeyName(ev.key.keysym.sym),
                   SDL_GetKeyboardFocus() == w->window ? "ours" : "elsewhere");
            break;
        case SDL_MOUSEBUTTONDOWN:
            MLOG_I("spike: mouse button %d at %d, %d", (int)ev.button.button, (int)ev.button.x, (int)ev.button.y);
            break;
        default:
            break;
        }
    }
    return quit;
}

static void setOpacity(Win* w, float o) {
    int r = SDL_SetWindowOpacity(w->window, o);
    float got = -1.0f;
    SDL_GetWindowOpacity(w->window, &got);
    MLOG_I("spike: window opacity %.2f (SDL_SetWindowOpacity %d%s%s, reads %.2f)", (double)o, r, r ? ": " : "",
           r ? SDL_GetError() : "", (double)got);
}

// ---- the VR part: a second XrInstance on the same device --------------------------------

static int vrPhase(const XrVk* vk, Win* w, double seconds) {
    XrSystemId sys = 0;
    XrInstance inst = makeXrInstance(&sys, "VR start");
    if (inst == XR_NULL_HANDLE) return -1;
    int rc = -1;
    XrSession session = XR_NULL_HANDLE;
    XrSpace space = XR_NULL_HANDLE;
    XrSwapchain sc = XR_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    if (xr_vk_attach(inst, sys, vk) != 0) goto done;
    XrGraphicsBindingVulkan2KHR gb = { XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR };
    gb.instance = vk->instance;
    gb.physicalDevice = vk->phys;
    gb.device = vk->device;
    gb.queueFamilyIndex = vk->queueFamily;
    XrSessionCreateInfo sci = { XR_TYPE_SESSION_CREATE_INFO };
    sci.next = &gb;
    sci.systemId = sys;
    XrResult xr = xrCreateSession(inst, &sci, &session);
    if (XR_FAILED(xr)) {
        MLOG_E("spike: VR start: xrCreateSession failed (%d)", (int)xr);
        goto done;
    }
    XrReferenceSpaceCreateInfo rsci = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
    rsci.poseInReferenceSpace.orientation.w = 1;
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    if (XR_FAILED(xrCreateReferenceSpace(session, &rsci, &space))) goto done;
    int64_t formats[32];
    uint32_t nf = 0;
    xrEnumerateSwapchainFormats(session, 32, &nf, formats);
    int64_t format = 0;
    for (uint32_t i = 0; i < nf && !format; i++)
        if (formats[i] == VK_FORMAT_R8G8B8A8_SRGB || formats[i] == VK_FORMAT_B8G8R8A8_SRGB) format = formats[i];
    if (!format) goto done;
    XrSwapchainCreateInfo xsci = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    xsci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    xsci.format = format;
    xsci.sampleCount = 1;
    xsci.width = xsci.height = 256;
    xsci.faceCount = xsci.arraySize = xsci.mipCount = 1;
    if (XR_FAILED(xrCreateSwapchain(session, &xsci, &sc))) goto done;
    XrSwapchainImageVulkan2KHR images[8];
    uint32_t ni = 0;
    xrEnumerateSwapchainImages(sc, 0, &ni, NULL);
    if (ni > 8) ni = 8;
    for (uint32_t i = 0; i < ni; i++) images[i] = (XrSwapchainImageVulkan2KHR){ XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR };
    xrEnumerateSwapchainImages(sc, ni, &ni, (XrSwapchainImageBaseHeader*)images);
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

    double start = nowS(), began = 0.0;
    int running = 0, exitAsked = 0, ended = 0;
    uint64_t frames = 0;
    while (!ended && nowS() - start < seconds + 15.0) {
        XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
        while (xrPollEvent(inst, &ev) == XR_SUCCESS) {
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                XrSessionState st = ((XrEventDataSessionStateChanged*)&ev)->state;
                MLOG_I("spike: VR session state %d at %.2f s", (int)st, nowS() - start);
                if (st == XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo sbi = { XR_TYPE_SESSION_BEGIN_INFO };
                    sbi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    running = XR_SUCCEEDED(xrBeginSession(session, &sbi));
                    began = nowS();
                }
                else if (st == XR_SESSION_STATE_STOPPING) {
                    xrEndSession(session);
                    running = 0;
                    ended = 1;
                }
                else if (st == XR_SESSION_STATE_EXITING || st == XR_SESSION_STATE_LOSS_PENDING) {
                    running = 0;
                    ended = 1;
                }
            }
            ev = (XrEventDataBuffer){ XR_TYPE_EVENT_DATA_BUFFER };
        }
        pumpEvents(w);
        if ((atomic_load(&g_stop) || (began > 0.0 && nowS() - began > seconds)) && running && !exitAsked) {
            exitAsked = 1;
            MLOG_I("spike: VR session: exit asked after %llu frames", (unsigned long long)frames);
            xrRequestExitSession(session);
        }
        if (!running) {
            usleep(10000);
            continue;
        }
        XrFrameState fs = { XR_TYPE_FRAME_STATE };
        if (XR_FAILED(xrWaitFrame(session, NULL, &fs))) break;
        xrBeginFrame(session, NULL);
        XrCompositionLayerQuad quad = { XR_TYPE_COMPOSITION_LAYER_QUAD };
        const XrCompositionLayerBaseHeader* layers[1];
        uint32_t nLayers = 0;
        if (fs.shouldRender) {
            uint32_t idx = 0;
            XrSwapchainImageAcquireInfo ai = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
            XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
            wi.timeout = XR_INFINITE_DURATION;
            if (XR_SUCCEEDED(xrAcquireSwapchainImage(sc, &ai, &idx)) && XR_SUCCEEDED(xrWaitSwapchainImage(sc, &wi))) {
                vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
                vkResetFences(vk->device, 1, &fence);
                vkResetCommandBuffer(cmd, 0);
                VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
                bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                vkBeginCommandBuffer(cmd, &bi);
                VkImage im = images[idx].image;
                xr_vk_image_barrier(cmd, im, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                    VK_PIPELINE_STAGE_TRANSFER_BIT);
                float t = (float)(nowS() - start);
                VkClearColorValue c = { { 0.2f + 0.2f * sinf(t), 0.4f, 0.6f, 1.0f } };
                VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                vkCmdClearColorImage(cmd, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c, 1, &range);
                xr_vk_image_barrier(cmd, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
                vkEndCommandBuffer(cmd);
                VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
                si.commandBufferCount = 1;
                si.pCommandBuffers = &cmd;
                vkQueueSubmit(vk->queue, 1, &si, fence);
                // SteamVR shows a released image at once: the clear finishes first
                vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
                XrSwapchainImageReleaseInfo ri = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
                xrReleaseSwapchainImage(sc, &ri);
                quad.space = space;
                quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                quad.subImage.swapchain = sc;
                quad.subImage.imageRect.extent = (XrExtent2Di){ 256, 256 };
                quad.pose.orientation.w = 1.0f;
                quad.pose.position.z = -1.5f;
                quad.size = (XrExtent2Df){ 0.6f, 0.6f };
                layers[nLayers++] = (const XrCompositionLayerBaseHeader*)&quad;
            }
        }
        XrFrameEndInfo fei = { XR_TYPE_FRAME_END_INFO };
        fei.displayTime = fs.predictedDisplayTime;
        fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        fei.layerCount = nLayers;
        fei.layers = layers;
        if (XR_FAILED(xrEndFrame(session, &fei))) break;
        frames++;
    }
    MLOG_I("spike: VR session over: %llu frames in %.1f s", (unsigned long long)frames, began > 0.0 ? nowS() - began : 0.0);
    rc = ended ? 0 : -1;
done:
    if (fence) vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
    if (sc) xrDestroySwapchain(sc);
    if (space) xrDestroySpace(space);
    if (session) xrDestroySession(session);
    double t = nowS();
    XrResult dr = xrDestroyInstance(inst);
    MLOG_I("spike: VR start: XrInstance destroyed (%d) in %.0f ms; the device stays", (int)dr, (nowS() - t) * 1000.0);
    if (fence) vkDestroyFence(vk->device, fence, NULL);
    if (pool) vkDestroyCommandPool(vk->device, pool, NULL);
    return rc;
}

// ---- run ------------------------------------------------------------------------------

int flat_spike_run(double seconds, double vrSeconds, int resize) {
    if (seconds <= 0.0) seconds = 10.0;
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    MLOG_I("spike: --flat-spike, pid %d, %.0f s flat%s%s", (int)getpid(), seconds,
           vrSeconds > 0.0 ? ", then a VR session on a new XrInstance" : "", resize ? ", a resize half way" : "");
    const char* was = getenv("SDL_VIDEODRIVER");
    MLOG_I("spike: SDL_VIDEODRIVER was %s, forced to x11", was ? was : "unset");
    logEnv();
    setenv("SDL_VIDEODRIVER", "x11", 1);
    setenv("MLXR_VK_WINDOW_EXTS", "1", 1); // the window extensions on the device (xr_vk.c)

    XrVk vk;
    memset(&vk, 0, sizeof(vk));
    if (makeDevice(&vk) != 0) {
        MLOG_E("spike: no Vulkan device");
        return 1;
    }
    int rc = 1;
    Win w;
    memset(&w, 0, sizeof(w));
    gpSdlApplyHints(); // as the pad thread (gamepads_sdl.c) would
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS) != 0) {
        MLOG_E("spike: SDL_Init failed: %s", SDL_GetError());
        xr_vk_destroy(&vk);
        return 1;
    }
    {
        SDL_version v;
        SDL_GetVersion(&v);
        MLOG_I("spike: SDL %d.%d.%d, video driver %s, %d joystick(s) at start", v.major, v.minor, v.patch,
               SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "none", SDL_NumJoysticks());
        int maps = gpSdlLoadMappings(NULL, NULL);
        MLOG_I("spike: %d controller mapping(s) loaded", maps);
    }
    w.window = SDL_CreateWindow("Moonlight XR for Frame", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720,
                                SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    if (w.window == NULL) {
        MLOG_E("spike: SDL_CreateWindow failed: %s", SDL_GetError());
        goto quit;
    }
    {
        SDL_SysWMinfo wm;
        SDL_VERSION(&wm.version);
        unsigned long xid = 0;
        if (SDL_GetWindowWMInfo(w.window, &wm) && wm.subsystem == SDL_SYSWM_X11) xid = (unsigned long)wm.info.x11.window;
        MLOG_I("spike: window made hidden, X11 window 0x%lx", xid);
    }
    setOpacity(&w, 0.0f);
    // What SDL wants on the instance for this window, against what the device's instance has
    {
        unsigned int n = 0;
        const char* names[16];
        if (SDL_Vulkan_GetInstanceExtensions(w.window, &n, NULL) && n <= 16
            && SDL_Vulkan_GetInstanceExtensions(w.window, &n, names)) {
            int missing = 0;
            for (unsigned int i = 0; i < n; i++) {
                int have = xr_vk_has_instance_ext(&vk, names[i]);
                missing += !have;
                MLOG_I("spike: SDL wants %s: %s", names[i], have ? "enabled" : "MISSING from the device's instance");
            }
            if (missing) MLOG_E("spike: %d window extension(s) SDL needs are not on the instance", missing);
        }
        else {
            MLOG_E("spike: SDL_Vulkan_GetInstanceExtensions failed: %s", SDL_GetError());
        }
    }
    if (!vk.deviceSwapchain) {
        MLOG_E("spike: the device has no VK_KHR_swapchain; no window frames");
        goto quit;
    }
    if (!SDL_Vulkan_CreateSurface(w.window, vk.instance, &w.surface)) {
        MLOG_E("spike: SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
        goto quit;
    }
    {
        VkBool32 ok = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(vk.phys, vk.queueFamily, w.surface, &ok);
        MLOG_I("spike: the device's queue family %u %s present to the window", vk.queueFamily, ok ? "can" : "CANNOT");
        if (!ok) goto quit;
    }
    {
        VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = vk.queueFamily;
        vkCreateCommandPool(vk.device, &pci, NULL, &w.pool);
        VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = w.pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        vkAllocateCommandBuffers(vk.device, &cai, &w.cmd);
        VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(vk.device, &fci, NULL, &w.fence);
        VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        vkCreateSemaphore(vk.device, &si, NULL, &w.acquired);
    }
    if (swapchainMake(&vk, &w) != 0) goto quit;
    // Shown at opacity 0 with a first frame in it, then opaque
    winFrame(&vk, &w, 0.0f, 0.0f, 0.0f);
    SDL_ShowWindow(w.window);
    MLOG_I("spike: window shown at opacity 0");
    {
        SDL_DisplayMode dm;
        int di = SDL_GetWindowDisplayIndex(w.window);
        if (di >= 0 && SDL_GetCurrentDisplayMode(di, &dm) == 0) {
            MLOG_I("spike: display %d: %dx%d at %d Hz", di, dm.w, dm.h, dm.refresh_rate);
        }
    }
    double start = nowS(), lastRate = start;
    int opaque = 0, resized = 0, frames = 0;
    while (!atomic_load(&g_stop) && nowS() - start < seconds) {
        if (pumpEvents(&w)) break;
        double t = nowS() - start;
        if (!opaque && frames >= 2) {
            setOpacity(&w, 1.0f);
            opaque = 1;
        }
        if (resize && !resized && t > seconds / 2.0) {
            resized = 1;
            SDL_SetWindowSize(w.window, 960, 540);
            MLOG_I("spike: window resized to 960x540 (--spike-resize)");
        }
        // The colour cycles once every 3 s
        float h = (float)fmod(t / 3.0, 1.0) * 6.2831853f;
        if (winFrame(&vk, &w, 0.5f + 0.5f * sinf(h), 0.5f + 0.5f * sinf(h + 2.094f), 0.5f + 0.5f * sinf(h + 4.189f))
            != 0) {
            usleep(10000);
        }
        frames++;
        double n = nowS();
        if (n - lastRate >= 1.0) {
            MLOG_I("spike: %.1f presents/s (%ux%u)", (double)w.presents / (n - lastRate), w.extent.width, w.extent.height);
            w.presents = 0;
            lastRate = n;
        }
    }
    MLOG_I("spike: flat part over after %d frames; fading to opacity 0", frames);
    setOpacity(&w, 0.0f);
    winFrame(&vk, &w, 0.0f, 0.0f, 0.0f);
    rc = 0;
    if (vrSeconds > 0.0 && !atomic_load(&g_stop)) {
        MLOG_I("spike: the window stays mapped at opacity 0 for the VR session");
        if (vrPhase(&vk, &w, vrSeconds) != 0) {
            MLOG_E("spike: the VR session on the device of the run failed");
            rc = 1;
        }
    }
    // The device after the XrInstance(s) went: two more frames, then the window goes
    for (int i = 0; i < 2; i++) {
        pumpEvents(&w);
        if (winFrame(&vk, &w, 0.0f, 0.0f, 0.0f) != 0) rc = 1;
    }
    vkWaitForFences(vk.device, 1, &w.fence, VK_TRUE, UINT64_MAX);
    MLOG_I("spike: two frames after the XrInstance(s) went: %s", rc == 0 ? "submitted and fenced" : "FAILED");
quit:
    if (vk.device) vkDeviceWaitIdle(vk.device);
    swapchainDrop(&vk, &w);
    if (w.acquired) vkDestroySemaphore(vk.device, w.acquired, NULL);
    if (w.fence) vkDestroyFence(vk.device, w.fence, NULL);
    if (w.pool) vkDestroyCommandPool(vk.device, w.pool, NULL);
    if (w.surface) vkDestroySurfaceKHR(vk.instance, w.surface, NULL);
    if (w.window) SDL_DestroyWindow(w.window);
    MLOG_I("spike: window destroyed");
    SDL_Quit();
    xr_vk_destroy(&vk);
    MLOG_I("spike: done (%d)", rc);
    return rc;
}
