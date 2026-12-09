// Moonlight XR Native: Vulkan device created through XR_KHR_vulkan_enable2,
// plus small helpers. SteamVR 2.18 accepts a Vulkan 1.2 instance only;
// newer features are enabled as extensions. GPLv3.
#pragma once
#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define XR_VK_EXTS_MAX 8

typedef struct XrVk {
    VkInstance instance;
    VkPhysicalDevice phys;
    VkDevice device;
    uint32_t queueFamily;
    VkQueue queue;
    VkPhysicalDeviceMemoryProperties mem;
    PFN_vkCmdBeginRenderingKHR cmdBeginRendering;
    PFN_vkCmdEndRenderingKHR cmdEndRendering;
    // Native (lane flat-vr): the window extensions enabled with it (VK_KHR_surface and the X11 ones the
    // loader lists; static strings) and whether the device has VK_KHR_swapchain
    const char* instanceExts[XR_VK_EXTS_MAX];
    uint32_t instanceExtCount;
    int deviceSwapchain;
    // Native (lane hdr10): made with what 10-bit video needs (video/q10c.h: VK_EXT_descriptor_buffer,
    // bufferDeviceAddress, shaderStorageImageExtendedFormats), and whether its 10-bit check passed
    int tenBit, tenBitReady;
    // VK_KHR_fragment_shading_rate pipelineFragmentShadingRate enabled on this device
    int fsrPipeline;
} XrVk;

// extraDeviceExts: more device extensions to enable (e.g. the decoder import
// lane's list); may be NULL.
int xr_vk_create(XrInstance instance, XrSystemId system, const char* const* extraDeviceExts, uint32_t nExtra,
                 XrVk* vk);
// Native (lane flat-vr): the same device made by the app, for a run with no runtime (desktop tests)
// Native (lane flatvr-140): the window extensions on the next device made (MLXR_VK_WINDOW_EXTS=1 also asks)
void xr_vk_want_window(int on);
int xr_vk_create_local(const char* const* extraDeviceExts, uint32_t nExtra, XrVk* vk);
// Native (lane hdr10): the next device made gets what 10-bit video needs when the GPU has it (only then: the
// default device stays as it was), and its 10-bit check runs (video/vk_import.h mlxr_vkimp_probe_ten_bit)
void xr_vk_want_ten_bit(int on);
// Native (lane flat-vr): a later XrInstance takes the device of the run (made through an earlier one,
// which may be gone): asks for its graphics requirements, as a session needs, and checks it wants the
// same GPU. 0 when the device can be used with it.
int xr_vk_attach(XrInstance instance, XrSystemId system, const XrVk* vk);
// 1 when the instance was made with this extension (the window ones)
int xr_vk_has_instance_ext(const XrVk* vk, const char* name);
void xr_vk_destroy(XrVk* vk);

uint32_t xr_vk_memory_type(const XrVk* vk, uint32_t typeBits, VkMemoryPropertyFlags want);
VkShaderModule xr_vk_shader(const XrVk* vk, const uint32_t* code, size_t bytes);
void xr_vk_image_barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                         VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                         VkPipelineStageFlags dstStage);
