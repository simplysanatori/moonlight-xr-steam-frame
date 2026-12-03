// Moonlight XR Native: which video formats a stream offers and which decoder a negotiated format opens (AV1).
// The whole matrix, no device. GPLv3.
#include <linux/videodev2.h>
#include <stdio.h>

#ifndef V4L2_PIX_FMT_AV1 // older kernel headers (the arm64 sysroot's); the fourcc is 'AV01'
#define V4L2_PIX_FMT_AV1 v4l2_fourcc('A', 'V', '0', '1')
#endif

#include "session.h"
#include "v4l2_decoder.h"

static int fails;
#define CHECK(c, ...)                                                                     \
    do {                                                                                  \
        if (!(c)) {                                                                       \
            printf("FAIL line %d: %s  ", __LINE__, #c);                                   \
            printf(__VA_ARGS__);                                                          \
            printf("\n");                                                                 \
            fails++;                                                                      \
        }                                                                                 \
    } while (0)

int main(void) {
    int n = 0;
    // settings codec: 0 Automatic, 1 saved AV1 (streams as Automatic), 2 HEVC, 3 H.264
    for (int set = 0; set < 4; set++)
        for (int h264 = 0; h264 < 2; h264++)
            for (int hevc = 0; hevc < 2; hevc++)
                for (int sw = 0; sw < 2; sw++)
                    for (int has = 0; has < 2; has++) {
                        int f = stream_offer_formats(set, h264, hevc, sw, has);
                        int forcedH264 = h264 || set == 3;
                        int forcedHevc = !forcedH264 && (hevc || set == 2);
                        int wantAv1 = !forcedH264 && !forcedHevc && !sw && has;
                        int want = VIDEO_FORMAT_H264 | (forcedH264 ? 0 : VIDEO_FORMAT_H265) | (wantAv1 ? VIDEO_FORMAT_AV1_MAIN8 : 0);
                        CHECK(f == want, "set=%d h264=%d hevc=%d sw=%d decoderAv1=%d: got 0x%x want 0x%x", set, h264, hevc, sw, has,
                              f, want);
                        n++;
                    }
    // spelled out
    CHECK(stream_offer_formats(0, 0, 0, 0, 1) == (VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265 | VIDEO_FORMAT_AV1_MAIN8), "auto + AV1");
    CHECK(stream_offer_formats(1, 0, 0, 0, 1) == (VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265 | VIDEO_FORMAT_AV1_MAIN8), "saved AV1");
    CHECK(stream_offer_formats(0, 0, 0, 0, 0) == (VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265), "auto, decoder has no AV1");
    CHECK(stream_offer_formats(0, 0, 0, 1, 1) == (VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265), "software decoding");
    CHECK(stream_offer_formats(0, 0, 1, 0, 1) == (VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265), "--hevc");
    CHECK(stream_offer_formats(2, 0, 0, 0, 1) == (VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265), "Prefer HEVC");
    CHECK(stream_offer_formats(0, 1, 0, 0, 1) == VIDEO_FORMAT_H264, "--h264");
    CHECK(stream_offer_formats(3, 0, 0, 0, 1) == VIDEO_FORMAT_H264, "Prefer H.264");

    // the decoder opened for what the host negotiated (drSetup)
    CHECK(stream_codec_for_format(VIDEO_FORMAT_AV1_MAIN8) == MLXR_CODEC_AV1, "AV1 main8");
    CHECK(stream_codec_for_format(VIDEO_FORMAT_AV1_MAIN10) == MLXR_CODEC_AV1, "AV1 main10");
    CHECK(stream_codec_for_format(VIDEO_FORMAT_H265) == MLXR_CODEC_HEVC, "HEVC");
    CHECK(stream_codec_for_format(VIDEO_FORMAT_H265_MAIN10) == MLXR_CODEC_HEVC, "HEVC main10");
    CHECK(stream_codec_for_format(VIDEO_FORMAT_H264) == MLXR_CODEC_H264, "H.264");
    CHECK(mlxr_vdec_codec_fourcc(stream_codec_for_format(VIDEO_FORMAT_AV1_MAIN8)) == V4L2_PIX_FMT_AV1, "AV1 fourcc");
    CHECK(mlxr_vdec_codec_fourcc(stream_codec_for_format(VIDEO_FORMAT_H265)) == V4L2_PIX_FMT_HEVC, "HEVC fourcc");
    CHECK(mlxr_vdec_codec_fourcc(stream_codec_for_format(VIDEO_FORMAT_H264)) == V4L2_PIX_FMT_H264, "H.264 fourcc");
    // software decoding never offers AV1, so it can never be negotiated there
    for (int set = 0; set < 4; set++)
        for (int h264 = 0; h264 < 2; h264++)
            for (int hevc = 0; hevc < 2; hevc++)
                for (int has = 0; has < 2; has++)
                    CHECK(!(stream_offer_formats(set, h264, hevc, 1, has) & VIDEO_FORMAT_MASK_AV1), "sw offered AV1 (set=%d)", set);
    if (fails) return 1;
    printf("av1 offer: %d combinations ok\n", n);
    return 0;
}
