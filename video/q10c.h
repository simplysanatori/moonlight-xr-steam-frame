// Moonlight XR Native (lane hdr10): the Steam Frame decoder's 10-bit pictures, Q10C (Qualcomm's compressed
// TP10, three 10-bit samples in four bytes), shown with the stock Turnip driver.
//
// Ported from FramePlayerX's q10c.rs (https://github.com/remotesojourner/frameplayerx,
// crates/fp-render/src/q10c.rs and shaders/q10c.wgsl), Copyright 2026 remotesojourner, Apache-2.0, itself a
// modified version of FramePlayer, Copyright (c) 2026 yellkell. Changed: C and GLSL; the decoder's buffer is
// always imported (no copy mode); no in-place sampling of the TP10 descriptors by the eye passes; no Dolby Vision.
//
// How it works (FramePlayerX's words, shortened): Turnip has no TP10 images, but the GPU reads TP10 itself
// (FMT6_TP10_Y and FMT6_TP10_UV), and Turnip lays out a compressed (UBWC) 32-bit image byte for byte as the
// decoder lays out a TP10 plane: a TP10 block of 48x4 samples is 64x4 bytes, as is a 32-bit block of 16x4
// texels. So each plane is bound as a "carrier" image of 32-bit texels, the carrier's texture descriptor is
// fetched through VK_EXT_descriptor_buffer, and its format and width are changed to the TP10 ones (fields from
// Mesa's a6xx register descriptions). A compute pass copies the samples into P010 planes (R16 and R16G16), which
// the video passes sample (MLXR_VIDEO_P010). The texture unit reads a TP10 texture wrongly past 2^24 samples, so
// planes are read in bands of whole metadata tiles, each with its own descriptor. mlxr_q10c_create checks
// everything about Turnip this relies on (on FramePlayerX's measured 1080p reference picture); anything else
// leaves 10-bit off.
//
// GPLv3 for the changes; the FramePlayerX parts stay under Apache-2.0 (assets/licenses/frameplayerx_NOTICE.txt).
#ifndef MLXR_Q10C_H
#define MLXR_Q10C_H

#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#include "v4l2_decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

// The a6xx/a7xx texture descriptor (Mesa's A6XX_TEX_MEMOBJ), 16 words
#define MLXR_TP10_WORDS 16
#define MLXR_TP10_FMT_Y 0x9e
#define MLXR_TP10_FMT_UV 0x9f
// Most samples one TP10 texture reads correctly; bands start on metadata tiles (16 rows of 4-row blocks)
#define MLXR_TP10_MAX_BAND_SAMPLES (1u << 24)
#define MLXR_TP10_BAND_ALIGN 64u
#define MLXR_Q10C_MAX_BANDS 32

// The descriptor of rows row0 .. row0 + rows of a TP10 plane `width` samples (UV pairs for the UV plane) wide,
// made from the descriptor of its carrier (texels x carrier_rows). False when the carrier's descriptor is not
// laid out as this expects (FramePlayerX's tp10_band).
bool mlxr_q10c_tp10_band(const uint32_t carrier[MLXR_TP10_WORDS], uint32_t texels, uint32_t carrier_rows, uint32_t fmt,
			 uint32_t width, uint32_t row0, uint32_t rows, uint64_t stride, uint32_t out[MLXR_TP10_WORDS]);
// The bands (first row, rows) that read a plane of `height` rows of `per_row` samples; returns how many (at
// most max)
int mlxr_q10c_bands(uint32_t per_row, uint32_t height, uint32_t (*out)[2], int max);

// Device extensions and features it needs, for the device's creation (only when a 10-bit setting is on):
// VK_EXT_descriptor_buffer (and VK_EXT_image_drm_format_modifier, already enabled for the importer);
// VkPhysicalDeviceDescriptorBufferFeaturesEXT.descriptorBuffer, Vulkan12 bufferDeviceAddress and
// shaderStorageImageExtendedFormats. True when the physical device has them all and is Turnip
// (MLXR_Q10C_ANY_DRIVER=1 lets another driver try, for desktop tests: its self-check then fails).
bool mlxr_q10c_device_supported(VkPhysicalDevice phys);

typedef struct mlxr_q10c mlxr_q10c;

// The conversion pipelines, made once. Returns 0, or -1 (logged) when this GPU and driver can't show Q10C
// pictures (the self-check on the reference layout included).
int mlxr_q10c_create(VkPhysicalDevice phys, VkDevice dev, uint32_t queue_family, mlxr_q10c **out);
void mlxr_q10c_destroy(mlxr_q10c *q);

// One decoder buffer's resources: the dma-buf imported, its two carriers, the P010 planes it is converted into,
// and the bands' descriptors.
typedef struct {
	uint32_t width, height;       // visible
	uint32_t stride, rows, uv_offset, len;
	VkDeviceMemory memory;        // the decoder's buffer, imported
	VkImage carrier[2];
	VkImageView carrier_view[2];
	VkImage out[2];               // R16 (Y) and R16G16 (CbCr), width x height and half that
	VkImageView out_view[2];
	VkDeviceMemory out_memory[2];
	VkBuffer descriptors;
	VkDeviceMemory descriptor_memory;
	VkDeviceAddress descriptor_address;
	uint32_t bands;
	struct { uint32_t uv, row0, rows; VkDeviceSize offset; } band[MLXR_Q10C_MAX_BANDS];
} mlxr_q10c_picture;

// Imports a Q10C frame's buffer (frame->drm_format MLXR_FOURCC_Q10C). 0, or -1 (logged, nothing left behind).
int mlxr_q10c_import(mlxr_q10c *q, const mlxr_vframe *frame, mlxr_q10c_picture *out);
void mlxr_q10c_picture_destroy(mlxr_q10c *q, mlxr_q10c_picture *p);
// Records the conversion of the picture the decoder just wrote into its P010 planes: the carriers taken from
// the decoder (VK_QUEUE_FAMILY_FOREIGN_EXT) and handed back after, the planes left in
// SHADER_READ_ONLY_OPTIMAL for the fragment and compute stages.
void mlxr_q10c_record(mlxr_q10c *q, VkCommandBuffer cmd, mlxr_q10c_picture *p);

#ifdef __cplusplus
}
#endif
#endif
