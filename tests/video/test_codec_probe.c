// Moonlight XR Native: which codecs a stream offers. The decoder probe's decision logic needs no device;
// the device itself is asked on the Frame only.
// Copyright (C) 2026 Moonlight XR Native contributors. GPLv3, see LICENSE.txt.
#include "v4l2_decoder.h"

#include <linux/videodev2.h>
#include <stdio.h>

static int fails;
#define CHECK(c)                                                         \
	do {                                                             \
		if (!(c)) {                                              \
			printf("FAIL line %d: %s\n", __LINE__, #c);      \
			fails++;                                         \
		}                                                        \
	} while (0)

int main(void)
{
	// SteamOS 0.5.11: H.264, HEVC and AV1 on the OUTPUT queue; older: no AV1
	uint32_t newer[] = { V4L2_PIX_FMT_H264, V4L2_PIX_FMT_HEVC, v4l2_fourcc('A', 'V', '0', '1') };
	uint32_t older[] = { V4L2_PIX_FMT_H264, V4L2_PIX_FMT_HEVC };
	CHECK(mlxr_vdec_codec_listed(newer, 3, MLXR_CODEC_AV1));
	CHECK(mlxr_vdec_codec_listed(newer, 3, MLXR_CODEC_HEVC));
	CHECK(!mlxr_vdec_codec_listed(older, 2, MLXR_CODEC_AV1));
	CHECK(mlxr_vdec_codec_listed(older, 2, MLXR_CODEC_H264));
	CHECK(!mlxr_vdec_codec_listed(NULL, 0, MLXR_CODEC_AV1));
	CHECK(!mlxr_vdec_codec_listed(newer, 0, MLXR_CODEC_HEVC));

	// offered: Automatic with a decoder that has it, hardware decoding
	CHECK(mlxr_vdec_offer_av1(false, false, false, true));
	CHECK(!mlxr_vdec_offer_av1(false, false, false, false)); // decoder lacks AV1
	CHECK(!mlxr_vdec_offer_av1(false, false, true, true));   // Force software decoding
	CHECK(!mlxr_vdec_offer_av1(true, false, false, true));   // H.264 forced
	CHECK(!mlxr_vdec_offer_av1(false, true, false, true));   // HEVC forced

	// an unknown codec is never supported
	CHECK(!mlxr_vdec_supports((mlxr_codec)7));
	if (fails)
		return 1;
	puts("codec probe: ok");
	return 0;
}
