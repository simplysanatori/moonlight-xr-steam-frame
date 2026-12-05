// Moonlight XR Native: Vulkan through XR_KHR_vulkan_enable2. GPLv3.
#include "xr_vk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mlxr_log.h"
#include "../video/q10c.h"
#include "../video/vk_import.h"

#define XRF(name) PFN_##name name = NULL; xrGetInstanceProcAddr(instance, #name, (PFN_xrVoidFunction*)&name)

// Native (lane flat-vr): the window extensions, added when the driver lists them, so the one device of
// the run can also present to an SDL window (X11: SDL picks xcb when libX11-xcb is there, else xlib).
// Only in a run that can switch to the flat window (xr_vk_want_window, set from the Flat window setting at start)
// or with MLXR_VK_WINDOW_EXTS=1 (--flat-spike sets it): a 1.3.4-style VR run asks SteamVR for the same extensions
// as before.
static const char* const kWindowInstanceExts[] = { "VK_KHR_surface", "VK_KHR_xlib_surface", "VK_KHR_xcb_surface" };

static int g_wantWindow;
void xr_vk_want_window(int on) { g_wantWindow = on; }
static int g_wantTenBit;
void xr_vk_want_ten_bit(int on) { g_wantTenBit = on; }

static int windowExtsWanted(void) {
    const char* v = getenv("MLXR_VK_WINDOW_EXTS");
    return g_wantWindow || (v != NULL && v[0] == '1');
}

static int listed(const VkExtensionProperties* props, uint32_t n, const char* name) {
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(props[i].extensionName, name)) return 1;
    return 0;
}

// The window extensions the loader lists, added to vk->instanceExts
static void addWindowInstanceExts(XrVk* vk) {
    uint32_t n = 0;
    if (vkEnumerateInstanceExtensionProperties(NULL, &n, NULL) != VK_SUCCESS || n == 0) return;
    VkExtensionProperties* props = calloc(n, sizeof(*props));
    if (props == NULL) return;
    if (vkEnumerateInstanceExtensionProperties(NULL, &n, props) == VK_SUCCESS) {
        for (size_t i = 0; i < sizeof(kWindowInstanceExts) / sizeof(kWindowInstanceExts[0]); i++) {
            if (listed(props, n, kWindowInstanceExts[i]) && vk->instanceExtCount < XR_VK_EXTS_MAX)
                vk->instanceExts[vk->instanceExtCount++] = kWindowInstanceExts[i];
        }
    }
    free(props);
    // No surface without VK_KHR_surface: the platform ones alone are no use
    if (vk->instanceExtCount > 0 && strcmp(vk->instanceExts[0], "VK_KHR_surface") != 0) vk->instanceExtCount = 0;
}

int xr_vk_has_instance_ext(const XrVk* vk, const char* name) {
    for (uint32_t i = 0; i < vk->instanceExtCount; i++)
        if (!strcmp(vk->instanceExts[i], name)) return 1;
    return 0;
}

// The instance, the physical device and the device: through the runtime (instance not NULL) or made
// by the app (desktop tests, no runtime)
static int createIn(XrInstance instance, XrSystemId system, const char* const* extraDeviceExts, uint32_t nExtra,
                    XrVk* vk) {
    memset(vk, 0, sizeof(*vk));
    PFN_xrGetVulkanGraphicsRequirements2KHR xrGetVulkanGraphicsRequirements2KHR = NULL;
    PFN_xrCreateVulkanInstanceKHR xrCreateVulkanInstanceKHR = NULL;
    PFN_xrGetVulkanGraphicsDevice2KHR xrGetVulkanGraphicsDevice2KHR = NULL;
    PFN_xrCreateVulkanDeviceKHR xrCreateVulkanDeviceKHR = NULL;
    XrGraphicsRequirementsVulkan2KHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    if (instance != XR_NULL_HANDLE) {
        xrGetInstanceProcAddr(instance, "xrGetVulkanGraphicsRequirements2KHR",
                              (PFN_xrVoidFunction*)&xrGetVulkanGraphicsRequirements2KHR);
        xrGetInstanceProcAddr(instance, "xrCreateVulkanInstanceKHR", (PFN_xrVoidFunction*)&xrCreateVulkanInstanceKHR);
        xrGetInstanceProcAddr(instance, "xrGetVulkanGraphicsDevice2KHR",
                              (PFN_xrVoidFunction*)&xrGetVulkanGraphicsDevice2KHR);
        xrGetInstanceProcAddr(instance, "xrCreateVulkanDeviceKHR", (PFN_xrVoidFunction*)&xrCreateVulkanDeviceKHR);
        if (!xrGetVulkanGraphicsRequirements2KHR || !xrCreateVulkanInstanceKHR || !xrGetVulkanGraphicsDevice2KHR ||
            !xrCreateVulkanDeviceKHR) {
            MLOG_E("XR_KHR_vulkan_enable2 entry points missing");
            return -1;
        }
        if (XR_FAILED(xrGetVulkanGraphicsRequirements2KHR(instance, system, &req))) return -1;
    }
    int window = windowExtsWanted();
    if (window) addWindowInstanceExts(vk);

    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Moonlight XR for Frame";
    app.applicationVersion = 1;
    app.pEngineName = "mlxr";
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = vk->instanceExtCount;
    ici.ppEnabledExtensionNames = vk->instanceExtCount ? vk->instanceExts : NULL;
    VkResult vr = VK_SUCCESS;
    if (instance != XR_NULL_HANDLE) {
        XrVulkanInstanceCreateInfoKHR xci = {XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
        xci.systemId = system;
        xci.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
        xci.vulkanCreateInfo = &ici;
        if (XR_FAILED(xrCreateVulkanInstanceKHR(instance, &xci, &vk->instance, &vr)) || vr != VK_SUCCESS) {
            MLOG_E("xrCreateVulkanInstanceKHR failed (vk %d)", vr);
            return -1;
        }
        XrVulkanGraphicsDeviceGetInfoKHR gi = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
        gi.systemId = system;
        gi.vulkanInstance = vk->instance;
        if (XR_FAILED(xrGetVulkanGraphicsDevice2KHR(instance, &gi, &vk->phys))) return -1;
    }
    else {
        if ((vr = vkCreateInstance(&ici, NULL, &vk->instance)) != VK_SUCCESS) {
            MLOG_E("vkCreateInstance failed (vk %d)", vr);
            return -1;
        }
        uint32_t np = 1;
        vr = vkEnumeratePhysicalDevices(vk->instance, &np, &vk->phys);
        if ((vr != VK_SUCCESS && vr != VK_INCOMPLETE) || np == 0 || !vk->phys) {
            MLOG_E("no Vulkan physical device");
            return -1;
        }
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk->phys, &props);
    vkGetPhysicalDeviceMemoryProperties(vk->phys, &vk->mem);

    uint32_t nq = 0;
    VkQueueFamilyProperties qf[16];
    vkGetPhysicalDeviceQueueFamilyProperties(vk->phys, &nq, NULL);
    if (nq > 16) nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(vk->phys, &nq, qf);
    vk->queueFamily = UINT32_MAX;
    for (uint32_t i = 0; i < nq; i++)
        if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            vk->queueFamily = i;
            break;
        }
    if (vk->queueFamily == UINT32_MAX) return -1;

    const char* exts[32];
    uint32_t n = 0;
    exts[n++] = VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME;
    exts[n++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME; // mlxr_passes binds textures as push descriptors
    for (uint32_t i = 0; i < nExtra && n < 32; i++) exts[n++] = extraDeviceExts[i];
    // Native (lane flat-vr): the window's swapchain, with the surface extensions only,
    // plus optional VK_KHR_fragment_shading_rate for coarse-shaded rooms in 3D/curved mode.
    vk->fsrPipeline = 0;
    {
        uint32_t nd = 0;
        vkEnumerateDeviceExtensionProperties(vk->phys, NULL, &nd, NULL);
        VkExtensionProperties* dp = nd ? calloc(nd, sizeof(*dp)) : NULL;
        if (dp && vkEnumerateDeviceExtensionProperties(vk->phys, NULL, &nd, dp) == VK_SUCCESS) {
            if (window && vk->instanceExtCount > 0 && n < 32
                && listed(dp, nd, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
                exts[n++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
                vk->deviceSwapchain = 1;
            }
            if (n < 32 && listed(dp, nd, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
                VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsrQ = {
                    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR
                };
                VkPhysicalDeviceFeatures2 qf2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
                qf2.pNext = &fsrQ;
                vkGetPhysicalDeviceFeatures2(vk->phys, &qf2);
                if (fsrQ.pipelineFragmentShadingRate) {
                    exts[n++] = VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME;
                    vk->fsrPipeline = 1;
                }
            }
        }
        free(dp);
    }
    // Native (lane hdr10): 10-bit's extension, only when asked for and the GPU has all it needs
    vk->tenBit = 0;
    vk->tenBitReady = 0;
    if (g_wantTenBit && n < 32) {
        if (mlxr_q10c_device_supported(vk->phys)) {
            exts[n++] = VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME;
            vk->tenBit = 1;
        }
        else {
            MLOG_I("vulkan: 10-bit video asked for, but this GPU or driver lacks what it needs (Turnip with "
                   "VK_EXT_descriptor_buffer, buffer device address, extended storage formats)");
        }
    }
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = vk->queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dr = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
    dr.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceVulkan11Features f11 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    f11.pNext = &dr;
    f11.samplerYcbcrConversion = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    f12.pNext = &f11;
    f12.timelineSemaphore = VK_TRUE;
    f12.hostQueryReset = VK_TRUE;
    VkPhysicalDeviceDescriptorBufferFeaturesEXT fdb = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT};
    if (vk->tenBit) {
        fdb.pNext = f12.pNext;
        fdb.descriptorBuffer = VK_TRUE;
        f12.pNext = &fdb;
        f12.bufferDeviceAddress = VK_TRUE;
    }
    VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsrFeat = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR
    };
    if (vk->fsrPipeline) {
        fsrFeat.pNext = f12.pNext;
        fsrFeat.pipelineFragmentShadingRate = VK_TRUE;
        f12.pNext = &fsrFeat;
    }
    VkPhysicalDeviceFeatures2 f2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f12;
    f2.features.textureCompressionASTC_LDR = VK_TRUE; // room atlases ship as ASTC
    f2.features.samplerAnisotropy = VK_TRUE;
    if (vk->tenBit) f2.features.shaderStorageImageExtendedFormats = VK_TRUE;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &f2;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = n;
    dci.ppEnabledExtensionNames = exts;
    if (instance != XR_NULL_HANDLE) {
        XrVulkanDeviceCreateInfoKHR xdci = {XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
        xdci.systemId = system;
        xdci.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
        xdci.vulkanPhysicalDevice = vk->phys;
        xdci.vulkanCreateInfo = &dci;
        if (XR_FAILED(xrCreateVulkanDeviceKHR(instance, &xdci, &vk->device, &vr)) || vr != VK_SUCCESS) {
            MLOG_E("xrCreateVulkanDeviceKHR failed (vk %d)", vr);
            return -1;
        }
    }
    else if ((vr = vkCreateDevice(vk->phys, &dci, NULL, &vk->device)) != VK_SUCCESS) {
        MLOG_E("vkCreateDevice failed (vk %d)", vr);
        return -1;
    }
    vkGetDeviceQueue(vk->device, vk->queueFamily, 0, &vk->queue);
    // Native (lane hdr10): FramePlayerX's check of what Q10C relies on, once per device
    if (vk->tenBit) {
        vk->tenBitReady = mlxr_vkimp_probe_ten_bit(vk->phys, vk->device, vk->queueFamily) ? 1 : 0;
        MLOG_I("vulkan: 10-bit video %s", vk->tenBitReady ? "ready (Q10C through TP10 descriptors)" : "not available");
    }
    else if (getenv("MLXR_TEN_BIT_GPU")) {
        mlxr_vkimp_probe_ten_bit(vk->phys, vk->device, vk->queueFamily); // desktop tests: the forced answer
    }
    mlxr_vkimp_ten_bit_set_decided();
    vk->cmdBeginRendering = (PFN_vkCmdBeginRenderingKHR)vkGetDeviceProcAddr(vk->device, "vkCmdBeginRenderingKHR");
    vk->cmdEndRendering = (PFN_vkCmdEndRenderingKHR)vkGetDeviceProcAddr(vk->device, "vkCmdEndRenderingKHR");
    MLOG_I("vulkan: room fragment shading rate %s",
           vk->fsrPipeline ? "enabled (VK_KHR_fragment_shading_rate)" : "not available");
    if (instance != XR_NULL_HANDLE) {
        MLOG_I("vulkan: %s, device api %u.%u, runtime accepts %u.%u..%u.%u, %u extra device extensions",
               props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
               XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
               XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported), nExtra);
    }
    else {
        MLOG_I("vulkan: %s, device api %u.%u, made by the app (no runtime), %u extra device extensions",
               props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion), nExtra);
    }
    char names[160] = "";
    for (uint32_t i = 0; i < vk->instanceExtCount; i++) {
        strncat(names, i ? " " : "", sizeof(names) - strlen(names) - 1);
        strncat(names, vk->instanceExts[i], sizeof(names) - strlen(names) - 1);
    }
    if (window) {
        MLOG_I("vulkan: window extensions: instance %s, device %s",
               names[0] ? names : "none listed", vk->deviceSwapchain ? VK_KHR_SWAPCHAIN_EXTENSION_NAME : "no swapchain");
    }
    return 0;
}

// Native (lane flatvr-140): a failure part way leaves nothing behind (the instance, a device), so a try again
// without the window extensions, or the app's own device after it, starts clean
static int create(XrInstance instance, XrSystemId system, const char* const* extraDeviceExts, uint32_t nExtra,
                  XrVk* vk) {
    int r = createIn(instance, system, extraDeviceExts, nExtra, vk);
    if (r != 0) xr_vk_destroy(vk);
    // Native (lane hdr10): never worse than without 10-bit: a device that would not take its extension is made again
    // without it (10-bit stays off this run)
    if (r != 0 && g_wantTenBit) {
        MLOG_W("vulkan: no device with 10-bit video's extension; again without it");
        g_wantTenBit = 0;
        r = createIn(instance, system, extraDeviceExts, nExtra, vk);
        if (r != 0) xr_vk_destroy(vk);
        g_wantTenBit = 1;
    }
    return r;
}

int xr_vk_create(XrInstance instance, XrSystemId system, const char* const* extraDeviceExts, uint32_t nExtra,
                 XrVk* vk) {
    if (instance == XR_NULL_HANDLE) return -1;
    return create(instance, system, extraDeviceExts, nExtra, vk);
}

int xr_vk_create_local(const char* const* extraDeviceExts, uint32_t nExtra, XrVk* vk) {
    return create(XR_NULL_HANDLE, 0, extraDeviceExts, nExtra, vk);
}

int xr_vk_attach(XrInstance instance, XrSystemId system, const XrVk* vk) {
    XRF(xrGetVulkanGraphicsRequirements2KHR);
    XRF(xrGetVulkanGraphicsDevice2KHR);
    if (!xrGetVulkanGraphicsRequirements2KHR || !xrGetVulkanGraphicsDevice2KHR) {
        MLOG_E("XR_KHR_vulkan_enable2 entry points missing");
        return -1;
    }
    // Before a session, once on each instance (XR_KHR_vulkan_enable2)
    XrGraphicsRequirementsVulkan2KHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    if (XR_FAILED(xrGetVulkanGraphicsRequirements2KHR(instance, system, &req))) {
        MLOG_E("vulkan: the new XR instance gave no graphics requirements");
        return -1;
    }
    XrVulkanGraphicsDeviceGetInfoKHR gi = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    gi.systemId = system;
    gi.vulkanInstance = vk->instance;
    VkPhysicalDevice wanted = VK_NULL_HANDLE;
    XrResult r = xrGetVulkanGraphicsDevice2KHR(instance, &gi, &wanted);
    if (XR_FAILED(r) || wanted != vk->phys) {
        MLOG_E("vulkan: the new XR instance wants %s; the device of the run cannot be used",
               XR_FAILED(r) ? "no GPU (xrGetVulkanGraphicsDevice2KHR failed)" : "another GPU");
        return -1;
    }
    MLOG_I("vulkan: the device of the run taken by a new XR instance (same GPU, runtime accepts %u.%u..%u.%u)",
           XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
           XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported));
    return 0;
}

void xr_vk_destroy(XrVk* vk) {
    if (vk->device) vkDestroyDevice(vk->device, NULL);
    if (vk->instance) vkDestroyInstance(vk->instance, NULL);
    memset(vk, 0, sizeof(*vk));
}

uint32_t xr_vk_memory_type(const XrVk* vk, uint32_t typeBits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < vk->mem.memoryTypeCount; i++)
        if ((typeBits & (1u << i)) && (vk->mem.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

VkShaderModule xr_vk_shader(const XrVk* vk, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(vk->device, &ci, NULL, &m);
    return m;
}

void xr_vk_image_barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                         VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                         VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, NULL, 0, NULL, 1, &b);
}
