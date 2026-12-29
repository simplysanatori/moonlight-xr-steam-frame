// Moonlight XR Native (1.6.0): whether the stream about to be launched asks for 10-bit (stream/session.h's
// stream_ten_bit_mode), once the GPU can answer. A stream started in Flat gets here before the window's Vulkan device
// is made, and an answer read then is always no. Header only, for app/main.c and its test. GPLv3.
#pragma once
#include <stdatomic.h>
#include <stdbool.h>

#include "../stream/session.h"

#define TEN_BIT_DEVICE_WAIT_MS 5000

// The GPU's side (video/vk_import.h's mlxr_vkimp_ten_bit_wait, _ready and _has_failed)
typedef struct TenBitGpu {
    bool (*wait)(int timeoutMs, const atomic_int* stop); // returns at once when the device is already made
    bool (*ready)(void);
    bool (*failed)(void);
} TenBitGpu;

// stream_ten_bit_mode's answer. Waits for the device only when 10-bit is wanted and could be had. streamCan: the PC
// lists 10-bit and the codec isn't held to H.264, which has none here; without that the stream is 8-bit whatever this
// says.
static inline int tenBitAtLaunch(const TenBitGpu* gpu, int settingTenBit, int settingHdr, const char* env, int swDecode,
                                 int streamCan, const atomic_int* stop) {
    if (streamCan && stream_ten_bit_mode(settingTenBit, settingHdr, env, swDecode, 1, gpu->failed()) > 0)
        gpu->wait(TEN_BIT_DEVICE_WAIT_MS, stop);
    return stream_ten_bit_mode(settingTenBit, settingHdr, env, swDecode, gpu->ready(), gpu->failed());
}
