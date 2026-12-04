// Moonlight XR Native (lane hdr10): the HDR scene peak, see hdr_peak.h. The detector after FramePlayerX's
// src/hdr.rs PeakDetector (https://github.com/remotesojourner/frameplayerx), Copyright 2026 remotesojourner,
// Apache-2.0, a modified version of FramePlayer, Copyright (c) 2026 yellkell; ported to C. GPLv3 for the changes.
#include "hdr_peak.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t kPeakSpv[] =
#include "hdr_peak.comp.inc"
    ;

// Share of a picture's samples at or below its peak: a few stray bright samples don't set it
#define PERCENTILE 0.9999
// Pictures the peak takes to follow a change within a scene
#define SMOOTHING 20.0f
// A change of the picture's average brightness (PQ) above which the peak follows faster, and above which it
// jumps: a scene cut
#define CUT_LOW 0.01f
#define CUT_HIGH 0.03f

static float nitsFromPq(float e) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    float p = powf(e < 0 ? 0 : e > 1 ? 1 : e, 1.0f / m2);
    float n = p - c1 > 0 ? p - c1 : 0;
    return powf(n / (c2 - c3 * p), 1.0f / m1) * 10000.0f;
}

void mlxr_peak_detector_add(MlxrPeakDetector* d, const uint32_t hist[MLXR_HDR_PEAK_BINS]) {
    uint64_t total = 0;
    for (int i = 0; i < MLXR_HDR_PEAK_BINS; i++) total += hist[i];
    if (!total) return;
    uint64_t want = (uint64_t)ceil((double)total * PERCENTILE), seen = 0;
    int top = MLXR_HDR_PEAK_BINS - 1;
    for (int i = 0; i < MLXR_HDR_PEAK_BINS; i++) {
        seen += hist[i];
        if (seen >= want) {
            top = i;
            break;
        }
    }
    float bins = (float)MLXR_HDR_PEAK_BINS;
    float peak = (float)(top + 1) / bins;
    double sum = 0;
    for (int i = 0; i < MLXR_HDR_PEAK_BINS; i++) sum += (i + 0.5) * hist[i];
    float average = (float)(sum / (double)total) / bins;
    if (!d->have) {
        d->have = 1;
        d->peak = peak;
        d->average = average;
        return;
    }
    float jump = fabsf(average - d->average);
    float k = jump >= CUT_HIGH ? 1.0f
              : jump > CUT_LOW ? 1.0f / SMOOTHING + (jump - CUT_LOW) / (CUT_HIGH - CUT_LOW) * (1.0f - 1.0f / SMOOTHING)
                               : 1.0f / SMOOTHING;
    d->peak += (peak - d->peak) * k;
    d->average += (average - d->average) * k;
}

float mlxr_peak_detector_nits(const MlxrPeakDetector* d) {
    return d->have ? nitsFromPq(d->peak) : MLXR_HDR_DEFAULT_PEAK;
}

struct MlxrHdrPeak {
    VkDevice dev;
    PFN_vkCmdPushDescriptorSetKHR push;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkPipeline pipe;
    VkSampler sampler;
    VkBuffer buf[MLXR_HDR_PEAK_SLOTS];
    VkDeviceMemory mem;
    uint8_t* map; // MLXR_HDR_PEAK_SLOTS histograms, `stride` bytes apart
    VkDeviceSize stride;
    int next;
    int written[MLXR_HDR_PEAK_SLOTS];
    MlxrPeakDetector det;
};

void mlxr_hdr_peak_destroy(MlxrHdrPeak* p) {
    if (!p) return;
    for (int i = 0; i < MLXR_HDR_PEAK_SLOTS; i++)
        if (p->buf[i]) vkDestroyBuffer(p->dev, p->buf[i], NULL);
    if (p->mem) vkFreeMemory(p->dev, p->mem, NULL);
    if (p->pipe) vkDestroyPipeline(p->dev, p->pipe, NULL);
    if (p->layout) vkDestroyPipelineLayout(p->dev, p->layout, NULL);
    if (p->dsl) vkDestroyDescriptorSetLayout(p->dev, p->dsl, NULL);
    if (p->sampler) vkDestroySampler(p->dev, p->sampler, NULL);
    free(p);
}

int mlxr_hdr_peak_create(VkPhysicalDevice phys, VkDevice dev, MlxrHdrPeak** out) {
    *out = NULL;
    MlxrHdrPeak* p = calloc(1, sizeof(*p));
    if (!p) return -1;
    p->dev = dev;
    p->push = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(dev, "vkCmdPushDescriptorSetKHR");
    if (!p->push) goto fail;
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(dev, &si, NULL, &p->sampler) != VK_SUCCESS) goto fail;
    VkDescriptorSetLayoutBinding b[3] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutCreateInfo dli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    dli.bindingCount = 3;
    dli.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev, &dli, NULL, &p->dsl) != VK_SUCCESS) goto fail;
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 8};
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &p->dsl;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev, &pli, NULL, &p->layout) != VK_SUCCESS) goto fail;
    VkShaderModuleCreateInfo smi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smi.codeSize = sizeof(kPeakSpv);
    smi.pCode = kPeakSpv;
    VkShaderModule mod;
    if (vkCreateShaderModule(dev, &smi, NULL, &mod) != VK_SUCCESS) goto fail;
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = mod;
    ci.stage.pName = "main";
    ci.layout = p->layout;
    VkResult r = vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, NULL, &p->pipe);
    vkDestroyShaderModule(dev, mod, NULL);
    if (r != VK_SUCCESS) goto fail;
    // The histograms, host visible and coherent, one buffer each over one allocation
    const VkDeviceSize one = MLXR_HDR_PEAK_BINS * sizeof(uint32_t);
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = one;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    for (int i = 0; i < MLXR_HDR_PEAK_SLOTS; i++)
        if (vkCreateBuffer(dev, &bi, NULL, &p->buf[i]) != VK_SUCCESS) goto fail;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, p->buf[0], &req);
    VkDeviceSize stride = (req.size + req.alignment - 1) / req.alignment * req.alignment;
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    int type = -1;
    for (uint32_t i = 0; i < mp.memoryTypeCount && type < 0; i++)
        if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) type = (int)i;
    if (type < 0) goto fail;
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = stride * MLXR_HDR_PEAK_SLOTS;
    ai.memoryTypeIndex = (uint32_t)type;
    if (vkAllocateMemory(dev, &ai, NULL, &p->mem) != VK_SUCCESS) goto fail;
    void* map = NULL;
    if (vkMapMemory(dev, p->mem, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) goto fail;
    for (int i = 0; i < MLXR_HDR_PEAK_SLOTS; i++)
        if (vkBindBufferMemory(dev, p->buf[i], p->mem, stride * (VkDeviceSize)i) != VK_SUCCESS) goto fail;
    p->map = map;
    p->stride = stride;
    *out = p;
    return 0;
fail:
    mlxr_hdr_peak_destroy(p);
    return -1;
}

static const uint32_t* slotHist(const MlxrHdrPeak* p, int slot) {
    return (const uint32_t*)(p->map + p->stride * (VkDeviceSize)slot);
}

void mlxr_hdr_peak_record(MlxrHdrPeak* p, VkCommandBuffer cmd, const MlxrVideo* v) {
    if (!p || !v || v->kind != MLXR_VIDEO_P010) return;
    int slot = p->next;
    p->next = (p->next + 1) % MLXR_HDR_PEAK_SLOTS;
    // The measurement made MLXR_HDR_PEAK_SLOTS pictures ago in this slot is done (at most SLOTS - 1 frames are in
    // flight): into the detector before the slot is cleared
    if (p->written[slot]) mlxr_peak_detector_add(&p->det, slotHist(p, slot));
    p->written[slot] = 1;
    vkCmdFillBuffer(cmd, p->buf[slot], 0, VK_WHOLE_SIZE, 0);
    VkBufferMemoryBarrier bb = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    bb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    bb.srcQueueFamilyIndex = bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer = p->buf[slot];
    bb.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 1, &bb,
                         0, NULL);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p->pipe);
    VkDescriptorBufferInfo hb = {p->buf[slot], 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo ii[2] = {{p->sampler, v->planes[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                   {p->sampler, v->planes[1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w[3];
    memset(w, 0, sizeof(w));
    for (int i = 0; i < 3; i++) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstBinding = (uint32_t)i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        if (i) w[i].pImageInfo = &ii[i - 1];
        else w[i].pBufferInfo = &hb;
    }
    p->push(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p->layout, 0, 3, w);
    // About 64K samples a picture, as a grid
    uint32_t px = v->width * v->height;
    uint32_t step = (uint32_t)sqrtf((float)px / 65536.0f);
    if (step < 1) step = 1;
    uint32_t pcs[2] = {v->colour, step};
    vkCmdPushConstants(cmd, p->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcs), pcs);
    uint32_t gx = (v->width + step - 1) / step, gy = (v->height + step - 1) / step;
    vkCmdDispatch(cmd, (gx + 15) / 16, (gy + 15) / 16, 1);
    bb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &bb, 0,
                         NULL);
}

float mlxr_hdr_peak_nits(const MlxrHdrPeak* p) {
    return p && p->det.have ? mlxr_peak_detector_nits(&p->det) : 0.0f;
}

void mlxr_hdr_peak_reset(MlxrHdrPeak* p) {
    if (!p) return;
    memset(&p->det, 0, sizeof(p->det));
    memset(p->written, 0, sizeof(p->written));
}
