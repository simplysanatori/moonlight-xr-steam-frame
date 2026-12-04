// Moonlight XR Native (lane hdr10): Q10C pictures through TP10 descriptors, see q10c.h.
//
// Ported from FramePlayerX's crates/fp-render/src/q10c.rs (https://github.com/remotesojourner/frameplayerx),
// Copyright 2026 remotesojourner, Licensed under the Apache License, Version 2.0; a modified version of
// FramePlayer, Copyright (c) 2026 yellkell. Changes (C, imported buffers only, no Dolby Vision) are GPLv3,
// Moonlight XR Native contributors; see LICENSE.txt and assets/licenses/frameplayerx_NOTICE.txt.

#define _GNU_SOURCE
#include "q10c.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libdrm/drm_fourcc.h>

static const uint32_t k_q10c_spv[] =
#include "q10c.comp.inc"
	;

#define CARRIER VK_FORMAT_A2B10G10R10_UNORM_PACK32

static void qlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void qlog(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fputs("[q10c] ", stderr);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

// ------------------------------------------------------ the texture descriptor

// (word, shift, bits) of the fields read or changed (Mesa's A6XX_TEX_MEMOBJ)
typedef struct {
	int word, shift, bits;
} field;
static const field TILE_MODE = { 0, 0, 2 };
static const field FMT = { 0, 22, 8 };
static const field WIDTH = { 1, 0, 15 };
static const field HEIGHT = { 1, 15, 15 };
static const field FLAG = { 3, 28, 1 };
static const field FLAG_BUFFER_PITCH = { 10, 0, 7 }; // 64-byte units
static const field FLAG_BUFFER_LOGH = { 10, 12, 4 };
#define WORD_BASE 4  // the pixel address (low word, then 17 bits of the next)
#define WORD_FLAGS 7 // the compression metadata (flag buffer) address
#define TILE6_3 3u
#define FMT6_10_10_10_2_UNORM 0x36u

static uint32_t get(const uint32_t *d, field f)
{
	return (d[f.word] >> f.shift) & ((1u << f.bits) - 1u);
}

static void set(uint32_t *d, field f, uint32_t v)
{
	uint32_t mask = ((1u << f.bits) - 1u) << f.shift;
	d[f.word] = (d[f.word] & ~mask) | ((v << f.shift) & mask);
}

static uint64_t address(const uint32_t *d, int word)
{
	return (uint64_t)d[word] | ((uint64_t)(d[word + 1] & 0x1ffffu) << 32);
}

static void set_address(uint32_t *d, int word, uint64_t a)
{
	d[word] = (uint32_t)a;
	d[word + 1] = (d[word + 1] & ~0x1ffffu) | ((uint32_t)(a >> 32) & 0x1ffffu);
}

static uint32_t log2_next_pow2(uint32_t v)
{
	uint32_t p = 1, l = 0;
	while (p < v) {
		p <<= 1;
		l++;
	}
	return l;
}

bool mlxr_q10c_tp10_band(const uint32_t carrier[MLXR_TP10_WORDS], uint32_t texels, uint32_t carrier_rows, uint32_t fmt,
			 uint32_t width, uint32_t row0, uint32_t rows, uint64_t stride, uint32_t out[MLXR_TP10_WORDS])
{
	bool expected = get(carrier, FMT) == FMT6_10_10_10_2_UNORM && get(carrier, TILE_MODE) == TILE6_3 &&
			get(carrier, WIDTH) == texels && get(carrier, HEIGHT) == carrier_rows && get(carrier, FLAG) == 1 &&
			get(carrier, FLAG_BUFFER_PITCH) != 0;
	if (!expected || row0 % MLXR_TP10_BAND_ALIGN != 0 || rows == 0)
		return false;
	memcpy(out, carrier, MLXR_TP10_WORDS * sizeof(uint32_t));
	set(out, FMT, fmt);
	set(out, WIDTH, width);
	set(out, HEIGHT, rows);
	// Blocks are 4 rows; the block columns are the same as the carrier's
	set(out, FLAG_BUFFER_LOGH, log2_next_pow2((rows + 3) / 4));
	uint64_t meta_pitch = (uint64_t)get(out, FLAG_BUFFER_PITCH) * 64;
	uint64_t base = address(out, WORD_BASE), flags = address(out, WORD_FLAGS);
	set_address(out, WORD_BASE, base + (uint64_t)row0 * stride);
	set_address(out, WORD_FLAGS, flags + (uint64_t)(row0 / 4) * meta_pitch);
	return true;
}

int mlxr_q10c_bands(uint32_t per_row, uint32_t height, uint32_t (*out)[2], int max)
{
	uint64_t fit = MLXR_TP10_MAX_BAND_SAMPLES / (per_row ? per_row : 1);
	uint32_t step = (uint32_t)(fit / MLXR_TP10_BAND_ALIGN * MLXR_TP10_BAND_ALIGN);
	if (step < MLXR_TP10_BAND_ALIGN)
		step = MLXR_TP10_BAND_ALIGN;
	int n = 0;
	for (uint32_t r0 = 0; r0 < height && n < max; r0 += step, n++) {
		out[n][0] = r0;
		out[n][1] = height - r0 < step ? height - r0 : step;
	}
	return n;
}

// ------------------------------------------------------------- the device

static bool has_ext(const VkExtensionProperties *e, uint32_t n, const char *name)
{
	for (uint32_t i = 0; i < n; i++)
		if (!strcmp(e[i].extensionName, name))
			return true;
	return false;
}

bool mlxr_q10c_device_supported(VkPhysicalDevice phys)
{
	VkPhysicalDeviceDriverProperties drv = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
	VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &drv };
	vkGetPhysicalDeviceProperties2(phys, &p2);
	const char *any = getenv("MLXR_Q10C_ANY_DRIVER");
	if (drv.driverID != VK_DRIVER_ID_MESA_TURNIP && !(any && any[0] == '1'))
		return false;
	uint32_t n = 0;
	vkEnumerateDeviceExtensionProperties(phys, NULL, &n, NULL);
	VkExtensionProperties *e = calloc(n ? n : 1, sizeof(*e));
	if (!e)
		return false;
	vkEnumerateDeviceExtensionProperties(phys, NULL, &n, e);
	bool exts = has_ext(e, n, VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME) &&
		    has_ext(e, n, VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME);
	free(e);
	if (!exts)
		return false;
	VkPhysicalDeviceDescriptorBufferFeaturesEXT fdb = {
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT };
	VkPhysicalDeviceVulkan12Features f12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
						 .pNext = &fdb };
	VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12 };
	vkGetPhysicalDeviceFeatures2(phys, &f2);
	return f12.bufferDeviceAddress && fdb.descriptorBuffer && f2.features.shaderStorageImageExtendedFormats;
}

struct mlxr_q10c {
	VkPhysicalDevice phys;
	VkDevice dev;
	uint32_t queue_family;
	PFN_vkGetDescriptorEXT get_descriptor;
	PFN_vkGetDescriptorSetLayoutSizeEXT layout_size;
	PFN_vkGetDescriptorSetLayoutBindingOffsetEXT binding_offset;
	PFN_vkCmdBindDescriptorBuffersEXT bind_buffers;
	PFN_vkCmdSetDescriptorBufferOffsetsEXT set_offsets;
	PFN_vkGetMemoryFdPropertiesKHR fd_props;
	VkDescriptorSetLayout set_layout;
	VkPipelineLayout layout;
	VkPipeline luma, chroma;
	VkDeviceSize set_size;
	VkDeviceSize binding_offsets[3];
	size_t sampled_size, storage_size;
};

static int memory_type(VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags flags)
{
	VkPhysicalDeviceMemoryProperties mp;
	vkGetPhysicalDeviceMemoryProperties(phys, &mp);
	for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
		if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & flags) == flags)
			return (int)i;
	return -1;
}

#define HOST (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)

static VkDeviceMemory allocate(mlxr_q10c *q, VkDeviceSize size, uint32_t bits, VkMemoryPropertyFlags flags,
			       bool address)
{
	int t = memory_type(q->phys, bits, flags);
	if (t < 0)
		return VK_NULL_HANDLE;
	VkMemoryAllocateFlagsInfo af = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
					 .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT };
	VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
				    .pNext = address ? &af : NULL,
				    .allocationSize = size,
				    .memoryTypeIndex = (uint32_t)t };
	VkDeviceMemory m = VK_NULL_HANDLE;
	if (vkAllocateMemory(q->dev, &ai, NULL, &m) != VK_SUCCESS)
		return VK_NULL_HANDLE;
	return m;
}

static VkImageView view_of(mlxr_q10c *q, VkImage image, VkFormat format)
{
	VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
				     .image = image,
				     .viewType = VK_IMAGE_VIEW_TYPE_2D,
				     .format = format,
				     .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
	VkImageView v = VK_NULL_HANDLE;
	if (vkCreateImageView(q->dev, &vi, NULL, &v) != VK_SUCCESS)
		return VK_NULL_HANDLE;
	return v;
}

void mlxr_q10c_destroy(mlxr_q10c *q)
{
	if (!q)
		return;
	if (q->luma)
		vkDestroyPipeline(q->dev, q->luma, NULL);
	if (q->chroma)
		vkDestroyPipeline(q->dev, q->chroma, NULL);
	if (q->layout)
		vkDestroyPipelineLayout(q->dev, q->layout, NULL);
	if (q->set_layout)
		vkDestroyDescriptorSetLayout(q->dev, q->set_layout, NULL);
	free(q);
}

// ---------------------------------------------------------------- carriers

// The picture's carrier sizes in texels: Y, then UV
static void carriers_of(const mlxr_q10c_picture *g, uint32_t wh[2][2])
{
	uint32_t texels = g->stride / 4;
	wh[0][0] = texels;
	wh[0][1] = g->rows;
	wh[1][0] = texels;
	wh[1][1] = (g->rows + 1) / 2;
}

static void carriers_destroy(mlxr_q10c *q, mlxr_q10c_picture *p)
{
	for (int i = 0; i < 2; i++) {
		if (p->carrier_view[i])
			vkDestroyImageView(q->dev, p->carrier_view[i], NULL);
		if (p->carrier[i])
			vkDestroyImage(q->dev, p->carrier[i], NULL);
		p->carrier_view[i] = VK_NULL_HANDLE;
		p->carrier[i] = VK_NULL_HANDLE;
	}
}

// Creates the carriers and checks they need the memory the decoder's layout has; reqs gets their requirements
static int carriers_create(mlxr_q10c *q, mlxr_q10c_picture *g, bool external, VkMemoryRequirements reqs[2])
{
	uint32_t wh[2][2];
	carriers_of(g, wh);
	for (int i = 0; i < 2; i++) {
		VkSubresourceLayout layout = { .rowPitch = g->stride };
		VkImageDrmFormatModifierExplicitCreateInfoEXT explicit = {
			.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
			.drmFormatModifier = DRM_FORMAT_MOD_QCOM_COMPRESSED,
			.drmFormatModifierPlaneCount = 1,
			.pPlaneLayouts = &layout,
		};
		VkExternalMemoryImageCreateInfo ext = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
							.pNext = &explicit,
							.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
		VkImageCreateInfo ci = {
			.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
			.pNext = external ? (const void *)&ext : (const void *)&explicit,
			.imageType = VK_IMAGE_TYPE_2D,
			.format = CARRIER,
			.extent = { wh[i][0], wh[i][1], 1 },
			.mipLevels = 1,
			.arrayLayers = 1,
			.samples = VK_SAMPLE_COUNT_1_BIT,
			.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
			.usage = VK_IMAGE_USAGE_SAMPLED_BIT,
			// Images over imported memory start UNDEFINED, as Vulkan asks, and are read in GENERAL
			// as the decoder left them (FramePlayerX)
			.initialLayout = external ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_PREINITIALIZED,
		};
		VkResult r = vkCreateImage(q->dev, &ci, NULL, &g->carrier[i]);
		if (r != VK_SUCCESS) {
			qlog("Q10C carrier %ux%u: vkCreateImage %d", wh[i][0], wh[i][1], r);
			return -1;
		}
		vkGetImageMemoryRequirements(q->dev, g->carrier[i], &reqs[i]);
	}
	VkDeviceSize y_size = g->uv_offset;
	if (reqs[0].size != y_size || (VkDeviceSize)g->uv_offset + reqs[1].size > g->len) {
		qlog("Q10C %ux%u: the GPU lays the planes out in %llu + %llu bytes, the decoder in %llu + %llu", g->width,
		     g->height, (unsigned long long)reqs[0].size, (unsigned long long)reqs[1].size,
		     (unsigned long long)y_size, (unsigned long long)(g->len - g->uv_offset));
		return -1;
	}
	if (reqs[1].alignment > 1 && y_size % reqs[1].alignment) {
		qlog("Q10C UV plane misaligned for the GPU");
		return -1;
	}
	return 0;
}

static int carriers_bind(mlxr_q10c *q, mlxr_q10c_picture *g, VkDeviceMemory memory)
{
	VkDeviceSize offs[2] = { 0, g->uv_offset };
	for (int i = 0; i < 2; i++) {
		if (vkBindImageMemory(q->dev, g->carrier[i], memory, offs[i]) != VK_SUCCESS) {
			qlog("bind Q10C carrier failed");
			return -1;
		}
		g->carrier_view[i] = view_of(q, g->carrier[i], CARRIER);
		if (!g->carrier_view[i])
			return -1;
	}
	return 0;
}

// The descriptor of one band of a plane (0 Y, 1 UV)
static bool band_descriptor(mlxr_q10c *q, const mlxr_q10c_picture *g, int plane, uint32_t row0, uint32_t rows,
			    uint32_t out[MLXR_TP10_WORDS])
{
	uint32_t carrier[MLXR_TP10_WORDS] = { 0 };
	VkDescriptorImageInfo info = { .imageView = g->carrier_view[plane], .imageLayout = VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorGetInfoEXT gi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
				      .type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
				      .data.pSampledImage = &info };
	q->get_descriptor(q->dev, &gi, sizeof(carrier), carrier);
	uint32_t wh[2][2];
	carriers_of(g, wh);
	uint32_t fmt = plane ? MLXR_TP10_FMT_UV : MLXR_TP10_FMT_Y;
	uint32_t width = plane ? (g->width + 1) / 2 : g->width;
	if (!mlxr_q10c_tp10_band(carrier, wh[plane][0], wh[plane][1], fmt, width, row0, rows, g->stride, out)) {
		char hex[16 * 9 + 1] = "";
		for (int i = 0; i < MLXR_TP10_WORDS; i++)
			snprintf(hex + i * 9, 10, "%08x ", carrier[i]);
		qlog("unexpected texture descriptor for a compressed 32-bit image: %s", hex);
		return false;
	}
	return true;
}

// ---------------------------------------------------------------- creation

// Lays out FramePlayerX's measured 1080p picture in memory of our own and checks its descriptors
static int self_check(mlxr_q10c *q)
{
	mlxr_q10c_picture g = { .width = 1920, .height = 1080, .stride = 2560, .rows = 1088,
				.uv_offset = 2805760, .len = 4210688 };
	VkMemoryRequirements reqs[2];
	int rc = -1;
	VkDeviceMemory mem = VK_NULL_HANDLE;
	if (carriers_create(q, &g, false, reqs))
		goto out;
	mem = allocate(q, g.len, reqs[0].memoryTypeBits & reqs[1].memoryTypeBits, HOST, false);
	if (!mem) {
		qlog("no host-visible memory for the Q10C check");
		goto out;
	}
	if (carriers_bind(q, &g, mem))
		goto out;
	uint32_t d[MLXR_TP10_WORDS];
	if (!band_descriptor(q, &g, 0, 0, 64, d) || !band_descriptor(q, &g, 1, 0, 64, d))
		goto out;
	rc = 0;
out:
	carriers_destroy(q, &g);
	if (mem)
		vkFreeMemory(q->dev, mem, NULL);
	return rc;
}

int mlxr_q10c_create(VkPhysicalDevice phys, VkDevice dev, uint32_t queue_family, mlxr_q10c **out)
{
	*out = NULL;
	mlxr_q10c *q = calloc(1, sizeof(*q));
	if (!q)
		return -1;
	q->phys = phys;
	q->dev = dev;
	q->queue_family = queue_family;
	q->get_descriptor = (PFN_vkGetDescriptorEXT)vkGetDeviceProcAddr(dev, "vkGetDescriptorEXT");
	q->layout_size = (PFN_vkGetDescriptorSetLayoutSizeEXT)vkGetDeviceProcAddr(dev, "vkGetDescriptorSetLayoutSizeEXT");
	q->binding_offset = (PFN_vkGetDescriptorSetLayoutBindingOffsetEXT)vkGetDeviceProcAddr(
		dev, "vkGetDescriptorSetLayoutBindingOffsetEXT");
	q->bind_buffers = (PFN_vkCmdBindDescriptorBuffersEXT)vkGetDeviceProcAddr(dev, "vkCmdBindDescriptorBuffersEXT");
	q->set_offsets =
		(PFN_vkCmdSetDescriptorBufferOffsetsEXT)vkGetDeviceProcAddr(dev, "vkCmdSetDescriptorBufferOffsetsEXT");
	q->fd_props = (PFN_vkGetMemoryFdPropertiesKHR)vkGetDeviceProcAddr(dev, "vkGetMemoryFdPropertiesKHR");
	if (!q->get_descriptor || !q->layout_size || !q->binding_offset || !q->bind_buffers || !q->set_offsets ||
	    !q->fd_props) {
		qlog("10-bit stays off: VK_EXT_descriptor_buffer or VK_KHR_external_memory_fd is not enabled");
		goto fail;
	}
	// Compressed (UBWC) 32-bit images to carry TP10
	VkDrmFormatModifierPropertiesEXT mods[64];
	VkDrmFormatModifierPropertiesListEXT list = { .sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT };
	VkFormatProperties2 fp = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &list };
	vkGetPhysicalDeviceFormatProperties2(phys, CARRIER, &fp);
	if (list.drmFormatModifierCount > 64)
		list.drmFormatModifierCount = 64;
	list.pDrmFormatModifierProperties = mods;
	vkGetPhysicalDeviceFormatProperties2(phys, CARRIER, &fp);
	bool compressed = false;
	for (uint32_t i = 0; i < list.drmFormatModifierCount; i++)
		if (mods[i].drmFormatModifier == DRM_FORMAT_MOD_QCOM_COMPRESSED &&
		    (mods[i].drmFormatModifierTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
			compressed = true;
	if (!compressed) {
		qlog("10-bit stays off: no compressed (UBWC) 32-bit images to carry TP10");
		goto fail;
	}
	VkFormat outs[2] = { VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM };
	for (int i = 0; i < 2; i++) {
		VkFormatProperties p;
		vkGetPhysicalDeviceFormatProperties(phys, outs[i], &p);
		VkFormatFeatureFlags need = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
					    VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
		if ((p.optimalTilingFeatures & need) != need) {
			qlog("10-bit stays off: format %d has no storage or filtered sampling", outs[i]);
			goto fail;
		}
	}
	VkPhysicalDeviceDescriptorBufferPropertiesEXT dbp = {
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_PROPERTIES_EXT };
	VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &dbp };
	vkGetPhysicalDeviceProperties2(phys, &p2);
	if (dbp.sampledImageDescriptorSize != MLXR_TP10_WORDS * 4) {
		qlog("10-bit stays off: %zu-byte texture descriptors", dbp.sampledImageDescriptorSize);
		goto fail;
	}
	q->sampled_size = dbp.sampledImageDescriptorSize;
	q->storage_size = dbp.storageImageDescriptorSize;
	VkDescriptorSetLayoutBinding b[3];
	for (uint32_t i = 0; i < 3; i++)
		b[i] = (VkDescriptorSetLayoutBinding){ .binding = i,
						       .descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
									   : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
						       .descriptorCount = 1,
						       .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT };
	VkDescriptorSetLayoutCreateInfo sli = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
						.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
						.bindingCount = 3,
						.pBindings = b };
	if (vkCreateDescriptorSetLayout(dev, &sli, NULL, &q->set_layout) != VK_SUCCESS)
		goto fail;
	VkPushConstantRange pr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 };
	VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
					   .setLayoutCount = 1,
					   .pSetLayouts = &q->set_layout,
					   .pushConstantRangeCount = 1,
					   .pPushConstantRanges = &pr };
	if (vkCreatePipelineLayout(dev, &pli, NULL, &q->layout) != VK_SUCCESS)
		goto fail;
	VkDeviceSize set_size = 0;
	q->layout_size(dev, q->set_layout, &set_size);
	VkDeviceSize align = dbp.descriptorBufferOffsetAlignment ? dbp.descriptorBufferOffsetAlignment : 1;
	q->set_size = (set_size + align - 1) / align * align;
	for (uint32_t i = 0; i < 3; i++)
		q->binding_offset(dev, q->set_layout, i, &q->binding_offsets[i]);
	VkShaderModuleCreateInfo smi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
					 .codeSize = sizeof(k_q10c_spv),
					 .pCode = k_q10c_spv };
	VkShaderModule mod;
	if (vkCreateShaderModule(dev, &smi, NULL, &mod) != VK_SUCCESS)
		goto fail;
	VkPipeline pipes[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
	VkResult pr2 = VK_SUCCESS;
	for (int i = 0; i < 2 && pr2 == VK_SUCCESS; i++) {
		// Spec constant 0: 0 the luma pipeline, 1 the chroma one (FramePlayerX's two entry points)
		uint32_t chroma = (uint32_t)i;
		VkSpecializationMapEntry me = { 0, 0, 4 };
		VkSpecializationInfo si = { 1, &me, 4, &chroma };
		VkComputePipelineCreateInfo ci = {
			.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
			.flags = VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
			.stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
				   .stage = VK_SHADER_STAGE_COMPUTE_BIT,
				   .module = mod,
				   .pName = "main",
				   .pSpecializationInfo = &si },
			.layout = q->layout,
		};
		pr2 = vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, NULL, &pipes[i]);
	}
	vkDestroyShaderModule(dev, mod, NULL);
	q->luma = pipes[0];
	q->chroma = pipes[1];
	if (pr2 != VK_SUCCESS) {
		qlog("10-bit stays off: Q10C pipelines failed (%d)", pr2);
		goto fail;
	}
	if (self_check(q)) {
		qlog("10-bit stays off: the reference picture's layout or descriptors differ");
		goto fail;
	}
	qlog("10-bit: Q10C shown through TP10 descriptors (set %llu bytes)", (unsigned long long)q->set_size);
	*out = q;
	return 0;
fail:
	mlxr_q10c_destroy(q);
	return -1;
}

// ---------------------------------------------------------------- pictures

void mlxr_q10c_picture_destroy(mlxr_q10c *q, mlxr_q10c_picture *p)
{
	carriers_destroy(q, p);
	for (int i = 0; i < 2; i++) {
		if (p->out_view[i])
			vkDestroyImageView(q->dev, p->out_view[i], NULL);
		if (p->out[i])
			vkDestroyImage(q->dev, p->out[i], NULL);
		if (p->out_memory[i])
			vkFreeMemory(q->dev, p->out_memory[i], NULL);
	}
	if (p->descriptors)
		vkDestroyBuffer(q->dev, p->descriptors, NULL);
	if (p->descriptor_memory)
		vkFreeMemory(q->dev, p->descriptor_memory, NULL);
	if (p->memory)
		vkFreeMemory(q->dev, p->memory, NULL);
	memset(p, 0, sizeof(*p));
}

static VkDeviceMemory import_fd(mlxr_q10c *q, int fd, VkDeviceSize len, uint32_t bits)
{
	VkMemoryFdPropertiesKHR fdp = { .sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR };
	if (q->fd_props(q->dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &fdp) != VK_SUCCESS) {
		qlog("vkGetMemoryFdPropertiesKHR failed");
		return VK_NULL_HANDLE;
	}
	uint32_t usable = bits & fdp.memoryTypeBits;
	if (!usable) {
		qlog("no memory type for the decoder's buffer (images 0x%x, dma-buf 0x%x)", bits, fdp.memoryTypeBits);
		return VK_NULL_HANDLE;
	}
	int dfd = fcntl(fd, F_DUPFD_CLOEXEC, 0); // vkAllocateMemory takes it
	if (dfd < 0) {
		qlog("dup dma-buf fd failed: %s", strerror(errno));
		return VK_NULL_HANDLE;
	}
	VkImportMemoryFdInfoKHR imf = { .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
					.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
					.fd = dfd };
	VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
				    .pNext = &imf,
				    .allocationSize = len,
				    .memoryTypeIndex = (uint32_t)__builtin_ctz(usable) };
	VkDeviceMemory m = VK_NULL_HANDLE;
	if (vkAllocateMemory(q->dev, &ai, NULL, &m) != VK_SUCCESS) {
		qlog("vkAllocateMemory (Q10C dma-buf import) failed");
		close(dfd);
		return VK_NULL_HANDLE;
	}
	return m;
}

static int make_output(mlxr_q10c *q, mlxr_q10c_picture *p, int i, VkFormat format, uint32_t w, uint32_t h)
{
	VkImageCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
				 .imageType = VK_IMAGE_TYPE_2D,
				 .format = format,
				 .extent = { w, h, 1 },
				 .mipLevels = 1,
				 .arrayLayers = 1,
				 .samples = VK_SAMPLE_COUNT_1_BIT,
				 .tiling = VK_IMAGE_TILING_OPTIMAL,
				 .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
				 .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
	if (vkCreateImage(q->dev, &ci, NULL, &p->out[i]) != VK_SUCCESS)
		return -1;
	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(q->dev, p->out[i], &req);
	p->out_memory[i] = allocate(q, req.size, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false);
	if (!p->out_memory[i] || vkBindImageMemory(q->dev, p->out[i], p->out_memory[i], 0) != VK_SUCCESS)
		return -1;
	p->out_view[i] = view_of(q, p->out[i], format);
	return p->out_view[i] ? 0 : -1;
}

int mlxr_q10c_import(mlxr_q10c *q, const mlxr_vframe *f, mlxr_q10c_picture *p)
{
	memset(p, 0, sizeof(*p));
	if (f->drm_format != MLXR_FOURCC_Q10C || f->fd[0] < 0 || f->fd[0] != f->fd[1]) {
		qlog("not a Q10C frame in one buffer");
		return -1;
	}
	uint32_t stride, uvo, size;
	if (!mlxr_vdec_q10c_layout(f->coded_width, f->coded_height, &stride, &uvo, &size) || stride != f->pitch[0] ||
	    uvo != f->offset[1] || (f->object_size && f->object_size < size)) {
		qlog("Q10C %ux%u: the decoder's layout differs from the expected one", f->coded_width, f->coded_height);
		return -1;
	}
	p->width = f->width;
	p->height = f->height;
	p->stride = stride;
	p->rows = f->coded_height;
	p->uv_offset = uvo;
	p->len = size;
	VkMemoryRequirements reqs[2];
	if (carriers_create(q, p, true, reqs))
		goto fail;
	p->memory = import_fd(q, f->fd[0], f->object_size ? f->object_size : size,
			      reqs[0].memoryTypeBits & reqs[1].memoryTypeBits);
	if (!p->memory || carriers_bind(q, p, p->memory))
		goto fail;
	uint32_t cw = (p->width + 1) / 2, ch = (p->height + 1) / 2;
	if (make_output(q, p, 0, VK_FORMAT_R16_UNORM, p->width, p->height) ||
	    make_output(q, p, 1, VK_FORMAT_R16G16_UNORM, cw, ch)) {
		qlog("Q10C output planes %ux%u failed", p->width, p->height);
		goto fail;
	}
	// The bands of both planes, each with its descriptors at its own offset
	uint32_t yb[MLXR_Q10C_MAX_BANDS][2], ub[MLXR_Q10C_MAX_BANDS][2];
	int ny = mlxr_q10c_bands(p->width, p->height, yb, MLXR_Q10C_MAX_BANDS / 2);
	int nu = mlxr_q10c_bands(cw * 2, ch, ub, MLXR_Q10C_MAX_BANDS / 2);
	for (int i = 0; i < ny + nu; i++) {
		bool uv = i >= ny;
		p->band[i].uv = uv;
		p->band[i].row0 = uv ? ub[i - ny][0] : yb[i][0];
		p->band[i].rows = uv ? ub[i - ny][1] : yb[i][1];
		p->band[i].offset = (VkDeviceSize)i * q->set_size;
	}
	p->bands = (uint32_t)(ny + nu);
	VkDeviceSize total = (VkDeviceSize)p->bands * q->set_size;
	VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
				  .size = total,
				  .usage = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT |
					   VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT };
	if (vkCreateBuffer(q->dev, &bi, NULL, &p->descriptors) != VK_SUCCESS)
		goto fail;
	VkMemoryRequirements breq;
	vkGetBufferMemoryRequirements(q->dev, p->descriptors, &breq);
	p->descriptor_memory = allocate(q, breq.size, breq.memoryTypeBits, HOST, true);
	if (!p->descriptor_memory || vkBindBufferMemory(q->dev, p->descriptors, p->descriptor_memory, 0) != VK_SUCCESS)
		goto fail;
	VkBufferDeviceAddressInfo ba = { .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = p->descriptors };
	p->descriptor_address = vkGetBufferDeviceAddress(q->dev, &ba);
	uint8_t *base = NULL;
	if (vkMapMemory(q->dev, p->descriptor_memory, 0, total, 0, (void **)&base) != VK_SUCCESS)
		goto fail;
	bool ok = true;
	for (uint32_t i = 0; i < p->bands && ok; i++) {
		uint8_t *set_at = base + p->band[i].offset;
		uint32_t tp10[MLXR_TP10_WORDS];
		ok = band_descriptor(q, p, (int)p->band[i].uv, p->band[i].row0, p->band[i].rows, tp10);
		if (!ok)
			break;
		memcpy(set_at + q->binding_offsets[0], tp10, q->sampled_size);
		for (int o = 0; o < 2; o++) {
			VkDescriptorImageInfo info = { .imageView = p->out_view[o], .imageLayout = VK_IMAGE_LAYOUT_GENERAL };
			VkDescriptorGetInfoEXT gi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
						      .type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
						      .data.pStorageImage = &info };
			q->get_descriptor(q->dev, &gi, q->storage_size, set_at + q->binding_offsets[1 + o]);
		}
	}
	vkUnmapMemory(q->dev, p->descriptor_memory);
	if (!ok)
		goto fail;
	return 0;
fail:
	mlxr_q10c_picture_destroy(q, p);
	return -1;
}

static void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags ss,
		    VkAccessFlags sa, VkPipelineStageFlags ds, VkAccessFlags da, uint32_t sq, uint32_t dq)
{
	VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
				   .srcAccessMask = sa,
				   .dstAccessMask = da,
				   .oldLayout = from,
				   .newLayout = to,
				   .srcQueueFamilyIndex = sq,
				   .dstQueueFamilyIndex = dq,
				   .image = image,
				   .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
	vkCmdPipelineBarrier(cmd, ss, ds, 0, 0, NULL, 0, NULL, 1, &b);
}

void mlxr_q10c_record(mlxr_q10c *q, VkCommandBuffer cmd, mlxr_q10c_picture *p)
{
	const uint32_t I = VK_QUEUE_FAMILY_IGNORED, FOREIGN = VK_QUEUE_FAMILY_FOREIGN_EXT, Q = q->queue_family;
	const VkPipelineStageFlags CS = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
	for (int i = 0; i < 2; i++)
		barrier(cmd, p->out[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
			CS, VK_ACCESS_SHADER_WRITE_BIT, I, I);
	// From the decoder, as it wrote the buffer: compressed data read in GENERAL (FramePlayerX, as on the Frame)
	for (int i = 0; i < 2; i++)
		barrier(cmd, p->carrier[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, CS, VK_ACCESS_SHADER_READ_BIT, FOREIGN, Q);
	VkDescriptorBufferBindingInfoEXT bind = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT,
						  .address = p->descriptor_address,
						  .usage = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT };
	q->bind_buffers(cmd, 1, &bind);
	for (uint32_t i = 0; i < p->bands; i++) {
		bool uv = p->band[i].uv;
		uint32_t width = uv ? (p->width + 1) / 2 : p->width;
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, uv ? q->chroma : q->luma);
		uint32_t zero = 0;
		VkDeviceSize off = p->band[i].offset;
		q->set_offsets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, q->layout, 0, 1, &zero, &off);
		vkCmdPushConstants(cmd, q->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &p->band[i].row0);
		vkCmdDispatch(cmd, (width + 7) / 8, (p->band[i].rows + 7) / 8, 1);
	}
	// Back to the decoder once read
	for (int i = 0; i < 2; i++)
		barrier(cmd, p->carrier[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, CS, VK_ACCESS_SHADER_READ_BIT,
			VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, Q, FOREIGN);
	for (int i = 0; i < 2; i++)
		barrier(cmd, p->out[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, CS,
			VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | CS, VK_ACCESS_SHADER_READ_BIT, I, I);
}
