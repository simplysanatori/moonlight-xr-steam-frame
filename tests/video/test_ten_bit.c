// Moonlight XR Native (lane hdr10): the 10-bit decisions without a device: the Q10C layout (FramePlayerX's
// measured 1080p picture), the TP10 band descriptors made from Turnip's carrier descriptor as read on the Frame,
// and the bands under the texture unit's 2^24-sample limit (FramePlayerX's q10c.rs tests, Apache-2.0, Copyright
// 2026 remotesojourner, ported). GPLv3.
#include <stdio.h>
#include <string.h>

#include "q10c.h"
#include "v4l2_decoder.h"

static int fails;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL line %d: %s  ", __LINE__, #c);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            fails++;                                                    \
        }                                                               \
    } while (0)

// Turnip's descriptor of a 640x1080 carrier at 0x1_0002_6000, as read on the Frame (Mesa 26.3)
static const uint32_t CARRIER_1080[16] = { 0x0d806883, 0x021c0280, 0x20050002, 0x100002a8, 0x0002b000, 0x00020001, 0,
					   0x00026000, 0x00000001, 0x00000140, 0x00009601, 0, 0, 0, 0, 0 };

static unsigned long long addr(const uint32_t *d, int w)
{
	return (unsigned long long)d[w] | ((unsigned long long)(d[w + 1] & 0x1ffff) << 32);
}

int main(void)
{
	// The layout: FramePlayerX's measured 1920x1080 picture (CAPTURE 1920x1088)
	uint32_t stride, uvo, size;
	CHECK(mlxr_vdec_q10c_layout(1920, 1088, &stride, &uvo, &size), "1080p");
	CHECK(stride == 2560 && uvo == 2805760 && size == 4210688, "1080p: %u %u %u", stride, uvo, size);
	CHECK(mlxr_vdec_q10c_layout(3840, 2160, &stride, &uvo, &size) && stride == 5120, "4K stride %u", stride);
	CHECK(mlxr_vdec_q10c_layout(2560, 1440, &stride, &uvo, &size) && stride == 3584, "1440p stride %u", stride);
	CHECK(!mlxr_vdec_q10c_layout(0, 1080, &stride, &uvo, &size), "zero size");
	uint32_t f[4];
	CHECK(mlxr_vdec_ten_bit_formats(f, 4) == 2 && f[0] == MLXR_FOURCC_Q10C && f[1] == MLXR_FOURCC_P010,
	      "Q10C first, then P010");

	// Carrier descriptors become TP10 bands
	uint32_t whole[16], band[16];
	CHECK(mlxr_q10c_tp10_band(CARRIER_1080, 640, 1080, MLXR_TP10_FMT_Y, 1920, 0, 1080, 2560, whole), "whole");
	CHECK(whole[0] == 0x27806883 && whole[1] == 0x021c0780, "format and width: %08x %08x", whole[0], whole[1]);
	CHECK(!memcmp(whole + 2, CARRIER_1080 + 2, 14 * 4), "the rest kept");
	CHECK(mlxr_q10c_tp10_band(CARRIER_1080, 640, 1080, MLXR_TP10_FMT_Y, 1920, 512, 256, 2560, band), "band");
	CHECK(((band[1] >> 15) & 0x7fff) == 256, "height");
	CHECK(((band[10] >> 12) & 0xf) == 6, "flag buffer logh");
	CHECK(addr(band, 4) == 0x10002b000ull + 512 * 2560, "base %llx", addr(band, 4));
	CHECK(addr(band, 7) == 0x100026000ull + 128 * 64, "flags %llx", addr(band, 7));
	CHECK(band[5] >> 17 == CARRIER_1080[5] >> 17, "depth kept");
	CHECK(!mlxr_q10c_tp10_band(CARRIER_1080, 641, 1080, MLXR_TP10_FMT_Y, 1920, 0, 1080, 2560, band), "other width");
	uint32_t other[16];
	memcpy(other, CARRIER_1080, sizeof(other));
	other[0] = (other[0] & ~(0xffu << 22)) | (0x30u << 22);
	CHECK(!mlxr_q10c_tp10_band(other, 640, 1080, MLXR_TP10_FMT_Y, 1920, 0, 1080, 2560, band), "other format");
	CHECK(!mlxr_q10c_tp10_band(CARRIER_1080, 640, 1080, MLXR_TP10_FMT_Y, 1920, 32, 64, 2560, band), "unaligned");

	// Bands stay under the sample limit (the values FramePlayerX measured exact)
	uint32_t b[32][2];
	CHECK(mlxr_q10c_bands(1920, 1080, b, 32) == 1 && b[0][1] == 1080, "1080p one band");
	CHECK(mlxr_q10c_bands(4096, 4096, b, 32) == 1, "4096^2 one band");
	CHECK(mlxr_q10c_bands(8192, 4096, b, 32) == 2 && b[1][0] == 2048 && b[1][1] == 2048, "8K");
	CHECK(mlxr_q10c_bands(7680, 3840, b, 32) == 2 && b[0][1] == 2176 && b[1][1] == 1664, "7680x3840");
	CHECK(mlxr_q10c_bands(5760, 3840, b, 32) == 2 && b[0][1] == 2880 && b[1][1] == 960, "5760x3840");
	int n = mlxr_q10c_bands(5000, 3001, b, 32);
	uint32_t sum = 0;
	for (int i = 0; i < n; i++) {
		sum += b[i][1];
		CHECK(b[i][0] % 64 == 0 && 5000ull * b[i][1] <= (1ull << 24), "band %d", i);
	}
	CHECK(sum == 3001, "bands cover the plane");
	printf("%s\n", fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
