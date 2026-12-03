// Moonlight XR Native: the file source with an AV1 clip. FFmpeg has no AV1 Annex B filter, so AV1 passes through the
// "null" one; with no decoder for it (software decoding, or no Iris here) the source must end cleanly. An H.264
// clip through the same path must still produce frames, so "no frames" for AV1 means something. GPLv3.
// usage: test_file_source_av1 AV1.mp4 H264.mp4
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <stdio.h>
#include <time.h>

#include "file_source.h"
#include "frame_slot.h"

static int frames_from(const char* path, int hw) {
    FrameSlot slot;
    frame_slot_init(&slot);
    FileSource* fs = file_source_start(path, &slot, hw);
    if (!fs) return -1;
    struct timespec t = { 0, 700 * 1000 * 1000 };
    nanosleep(&t, NULL);
    int n = 0;
    AVFrame* f;
    while ((f = frame_slot_take(&slot)) != NULL) {
        n++;
        av_frame_free(&f);
    }
    file_source_stop(fs);
    frame_slot_destroy(&slot);
    return n;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    int fails = 0;
    int av1sw = frames_from(argv[1], 0);
    int av1hw = frames_from(argv[1], 1); // no Iris here: hardware open fails, then no software AV1 either
    int h264sw = frames_from(argv[2], 0);
    printf("av1 software: %d frames, av1 hardware (none here): %d, h264 software: %d\n", av1sw, av1hw, h264sw);
    // a system FFmpeg (the x86 build) may have an AV1 decoder; the bundled one on the Frame has none
    int haveSwAv1 = avcodec_find_decoder(AV_CODEC_ID_AV1) != NULL;
    printf("this FFmpeg %s an AV1 decoder\n", haveSwAv1 ? "has" : "has no");
    if (av1sw < 0 || av1hw < 0) { printf("FAIL: the source did not start\n"); fails++; }
    if (!haveSwAv1 && av1sw != 0) { printf("FAIL: software decoding produced AV1 frames without a decoder\n"); fails++; }
    if (!haveSwAv1 && av1hw != 0) { printf("FAIL: AV1 with no decoder produced frames\n"); fails++; }
    if (h264sw < 1) { printf("FAIL: the H.264 control produced no frames\n"); fails++; }
    return fails ? 1 : 0;
}
