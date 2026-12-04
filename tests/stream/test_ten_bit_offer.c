// Moonlight XR Native (lane hdr10): when a stream asks for 10-bit and which formats it then offers. No device. GPLv3.
#include <stdio.h>

#include "session.h"

#include <Limelight.h>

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

int main(void) {
    // settings (ten_bit, hdr), env, sw decode, GPU ready, failed
    CHECK(stream_ten_bit_mode(0, 0, NULL, 0, 1, 0) == 0, "off by default");
    CHECK(stream_ten_bit_mode(1, 0, NULL, 0, 1, 0) == 1, "10-bit");
    CHECK(stream_ten_bit_mode(0, 1, NULL, 0, 1, 0) == 2, "HDR");
    CHECK(stream_ten_bit_mode(1, 1, NULL, 0, 1, 0) == 2, "HDR wins");
    CHECK(stream_ten_bit_mode(1, 0, NULL, 1, 1, 0) == 0, "software decoding");
    CHECK(stream_ten_bit_mode(1, 0, NULL, 0, 0, 0) == 0, "GPU not ready");
    CHECK(stream_ten_bit_mode(0, 1, NULL, 0, 1, 1) == 0, "failed earlier");
    CHECK(stream_ten_bit_mode(0, 0, "1", 0, 1, 0) == 1, "env 1");
    CHECK(stream_ten_bit_mode(0, 0, "2", 0, 1, 0) == 2, "env 2");
    CHECK(stream_ten_bit_mode(1, 1, "0", 0, 1, 0) == 0, "env 0");
    CHECK(stream_ten_bit_mode(1, 0, "x", 0, 1, 0) == 1, "env other: settings");
    CHECK(stream_ten_bit_mode(0, 0, "12", 0, 1, 0) == 0, "env not one digit");
    CHECK(stream_ten_bit_mode(0, 0, "2", 1, 1, 0) == 0, "env, software decoding");

    int all = VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265 | VIDEO_FORMAT_AV1_MAIN8;
    CHECK(stream_offer_ten_bit(all, 0) == all, "mode 0 unchanged");
    CHECK(stream_offer_ten_bit(all, 1) == (all | VIDEO_FORMAT_H265_MAIN10 | VIDEO_FORMAT_AV1_MAIN10), "both Main10");
    CHECK(stream_offer_ten_bit(all, 2) == (all | VIDEO_FORMAT_H265_MAIN10 | VIDEO_FORMAT_AV1_MAIN10), "HDR the same");
    int hevc = VIDEO_FORMAT_H264 | VIDEO_FORMAT_H265;
    CHECK(stream_offer_ten_bit(hevc, 1) == (hevc | VIDEO_FORMAT_H265_MAIN10), "AV1 Main10 only with AV1");
    CHECK(stream_offer_ten_bit(VIDEO_FORMAT_H264, 1) == VIDEO_FORMAT_H264, "H.264 forced: nothing");
    // every offer the real matrix gives keeps its 8-bit formats
    for (int set = 0; set < 4; set++)
        for (int sw = 0; sw < 2; sw++)
            for (int av1 = 0; av1 < 2; av1++) {
                int f = stream_offer_formats(set, 0, 0, sw, av1);
                int t = stream_offer_ten_bit(f, 1);
                CHECK((t & f) == f, "8-bit kept");
                CHECK(!(t & VIDEO_FORMAT_AV1_MAIN10) || (f & VIDEO_FORMAT_AV1_MAIN8), "AV1 Main10 without Main8");
                CHECK(stream_codec_for_format(t & VIDEO_FORMAT_MASK_10BIT ? VIDEO_FORMAT_H265_MAIN10 : f) >= 0, "codec");
            }
    printf("%s\n", fails ? "FAILED" : "ok");
    return fails ? 1 : 0;
}
