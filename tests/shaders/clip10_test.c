// Moonlight XR Native (lane hdr10): mlxr-clip10-test, a 10-bit clip through the 10-bit video kind on the desktop.
// FFmpeg decodes frame N of an HEVC Main10 or AV1 10-bit file in software (the desktop has no Iris decoder); its
// samples go up as the P010 planes the Frame's Q10C conversion makes, with the colour its tags give (BT.709 or
// BT.2020, PQ, HLG, range), and the warp pass draws them. Checked, in 8x8 block means (the dither averages out):
//   SDR: against FFmpeg's own conversion (swscale, accurate rounding; its full chroma interpolation gave rows of
//   garbage into RGB48 with FFmpeg 8) to RGB48, which places chroma its own way (2.5/255 allowed),
//   PQ / HLG: against the CPU maths (hdr_cpu.h) on the same samples.
//   mlxr-clip10-test FILE FRAME OUTDIR [--peak NITS] [--tol X]
// Exit 0 pass, 1 fail, 77 no Vulkan device, no clip or no decoder for it. GPLv3.
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "hdr_cpu.h"
#include "passes.h"
#include "vkh.h"

static int g_skip; // no clip (the host's FFmpeg could not make it) or no decoder for it: skipped, not failed

static AVFrame* decodeFrame(const char* path, int want) {
    if (access(path, R_OK) != 0) {
        g_skip = 1;
        return NULL;
    }
    AVFormatContext* fmt = NULL;
    if (avformat_open_input(&fmt, path, NULL, NULL) < 0 || avformat_find_stream_info(fmt, NULL) < 0) return NULL;
    int si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (si < 0) return NULL;
    const AVCodec* c = avcodec_find_decoder(fmt->streams[si]->codecpar->codec_id);
    if (!c) {
        g_skip = 1;
        return NULL;
    }
    AVCodecContext* ctx = avcodec_alloc_context3(c);
    avcodec_parameters_to_context(ctx, fmt->streams[si]->codecpar);
    if (avcodec_open2(ctx, c, NULL) < 0) return NULL;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* f = av_frame_alloc();
    int n = 0, got = 0;
    while (!got && av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == si && avcodec_send_packet(ctx, pkt) >= 0)
            while (!got && avcodec_receive_frame(ctx, f) >= 0) {
                if (n++ == want) got = 1;
                else av_frame_unref(f);
            }
        av_packet_unref(pkt);
    }
    if (!got) {
        avcodec_send_packet(ctx, NULL);
        while (!got && avcodec_receive_frame(ctx, f) >= 0) {
            if (n++ == want) got = 1;
            else av_frame_unref(f);
        }
    }
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt);
    if (!got) av_frame_free(&f);
    return f;
}

int main(int argc, char** argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: mlxr-clip10-test FILE FRAME OUTDIR [--peak NITS] [--tol X]\n");
        return 2;
    }
    float peak = 1000.0f;
    double tol = 1.5;
    for (int i = 4; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--peak")) peak = (float)atof(argv[i + 1]);
        if (!strcmp(argv[i], "--tol")) tol = atof(argv[i + 1]);
    }
    AVFrame* f = decodeFrame(argv[1], atoi(argv[2]));
    if (!f) {
        fprintf(stderr, "%s: no frame %s%s\n", argv[1], argv[2], g_skip ? " (no clip or no decoder: skipped)" : "");
        return g_skip ? 77 : 1;
    }
    if (f->format != AV_PIX_FMT_YUV420P10LE) {
        fprintf(stderr, "%s: %s, not yuv420p10le\n", argv[1], av_get_pix_fmt_name(f->format));
        return 1;
    }
    uint32_t W = (uint32_t)f->width, H = (uint32_t)f->height, cw = (W + 1) / 2, ch = (H + 1) / 2;
    uint32_t colour = 0;
    if (f->color_range == AVCOL_RANGE_JPEG) colour |= MLXR_COLOUR_FULL_RANGE;
    if (f->colorspace == AVCOL_SPC_BT2020_NCL || f->color_primaries == AVCOL_PRI_BT2020) colour |= MLXR_COLOUR_BT2020;
    if (f->color_trc == AVCOL_TRC_SMPTE2084) colour |= MLXR_COLOUR_PQ;
    if (f->color_trc == AVCOL_TRC_ARIB_STD_B67) colour |= MLXR_COLOUR_HLG;
    int hdr = (colour & (MLXR_COLOUR_PQ | MLXR_COLOUR_HLG)) != 0;
    printf("%s frame %s: %ux%u, %s%s%s%s\n", argv[1], argv[2], W, H, colour & MLXR_COLOUR_BT2020 ? "BT.2020" : "BT.709",
           colour & MLXR_COLOUR_PQ ? " PQ" : colour & MLXR_COLOUR_HLG ? " HLG" : " SDR",
           colour & MLXR_COLOUR_FULL_RANGE ? " full" : " limited", hdr ? "" : " (against swscale)");

    Vkh vk;
    int dev = vkh_init(&vk);
    if (dev) return dev == VKH_NO_DEVICE ? 77 : 1;
    MlxrPasses* P = NULL;
    MlxrPassesInfo info = {vk.phys, vk.device, VK_NULL_HANDLE, 0, MLXR_CHROMA_LEFT, 0.0f};
    if (mlxr_passes_create(&info, &P)) return 1;
    VkCommandBuffer cmd = vkh_begin(&vk);
    mlxr_passes_prepare(P, cmd);
    vkh_submit(&vk);

    // The planes as P010 keeps them
    uint16_t* y = malloc((size_t)W * H * 2);
    uint16_t* c = malloc((size_t)cw * ch * 4);
    for (uint32_t r = 0; r < H; r++)
        for (uint32_t x = 0; x < W; x++) y[r * W + x] = (uint16_t)(((const uint16_t*)(f->data[0] + r * f->linesize[0]))[x] << 6);
    for (uint32_t r = 0; r < ch; r++)
        for (uint32_t x = 0; x < cw; x++) {
            c[(r * cw + x) * 2] = (uint16_t)(((const uint16_t*)(f->data[1] + r * f->linesize[1]))[x] << 6);
            c[(r * cw + x) * 2 + 1] = (uint16_t)(((const uint16_t*)(f->data[2] + r * f->linesize[2]))[x] << 6);
        }
    VkhImage iy, ic, out;
    if (vkh_image(&vk, W, H, VK_FORMAT_R16_UNORM, &iy) || vkh_image(&vk, cw, ch, VK_FORMAT_R16G16_UNORM, &ic) ||
        vkh_upload(&vk, &iy, VK_IMAGE_ASPECT_COLOR_BIT, W, H, 2, y) ||
        vkh_upload(&vk, &ic, VK_IMAGE_ASPECT_COLOR_BIT, cw, ch, 4, c) || vkh_image(&vk, W, H, VK_FORMAT_R8G8B8A8_UNORM, &out))
        return 1;
    MlxrWarpParams w;
    memset(&w, 0, sizeof(w));
    w.video.kind = MLXR_VIDEO_P010;
    w.video.planes[0] = iy.view;
    w.video.planes[1] = ic.view;
    w.video.width = W;
    w.video.height = H;
    w.video.colour = colour;
    w.video.hdrPeak = peak;
    w.convergence = 0.5f;
    w.lowResWidth = (float)(W / 4);
    w.srcInset = 0.5f / (float)W;
    w.edgeFade = 16.0f / (float)W;
    w.grade[1] = w.grade[2] = w.grade[3] = 1.0f;
    w.tint[0] = w.tint[1] = w.tint[2] = 1.0f;
    MlxrTarget t = {0};
    t.view = out.view;
    t.format = VK_FORMAT_R8G8B8A8_UNORM;
    t.rect = (VkRect2D){{0, 0}, {W, H}};
    cmd = vkh_begin(&vk);
    vkh_layout(&vk, &out, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    mlxr_pass_warp(P, cmd, &t, &w);
    vkh_layout(&vk, &out, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (vkh_submit(&vk)) return 1;
    uint8_t* got = malloc((size_t)W * H * 8);
    vkh_read(&vk, &out, got);
    char path[1024];
    const char* base = strrchr(argv[1], '/');
    snprintf(path, sizeof(path), "%s/clip10_%s.ppm", argv[3], base ? base + 1 : argv[1]);
    vkh_write_ppm(path, got, W, H);

    // The reference, per pixel in 0..255
    float* ref = malloc((size_t)W * H * 3 * sizeof(float));
    if (!hdr) {
        struct SwsContext* sws = sws_getContext((int)W, (int)H, AV_PIX_FMT_YUV420P10LE, (int)W, (int)H, AV_PIX_FMT_RGB48LE,
                                                SWS_BILINEAR | SWS_ACCURATE_RND, NULL, NULL, NULL);
        const int* coef = sws_getCoefficients(colour & MLXR_COLOUR_BT2020 ? SWS_CS_BT2020 : SWS_CS_ITU709);
        sws_setColorspaceDetails(sws, coef, colour & MLXR_COLOUR_FULL_RANGE ? 1 : 0, coef, 1, 0, 1 << 16, 1 << 16);
        uint16_t* rgb = malloc((size_t)W * H * 6);
        uint8_t* dst[1] = {(uint8_t*)rgb};
        int ls[1] = {(int)W * 6};
        sws_scale(sws, (const uint8_t* const*)f->data, f->linesize, 0, (int)H, dst, ls);
        if (tol < 2.5) tol = 2.5;
        for (size_t i = 0; i < (size_t)W * H * 3; i++) ref[i] = rgb[i] / 257.0f;
        if (colour & MLXR_COLOUR_BT2020) {
            // BT.2020 SDR: into BT.709 as the shader does it, after swscale's matrix
            for (size_t i = 0; i < (size_t)W * H; i++) {
                double e[3] = {ref[i * 3] / 255.0, ref[i * 3 + 1] / 255.0, ref[i * 3 + 2] / 255.0}, o[3];
                shownCpu(e, MLXR_COLOUR_BT2020, peak, o);
                for (int k = 0; k < 3; k++) ref[i * 3 + k] = (float)(o[k] * 255.0);
            }
        }
        free(rgb);
        sws_freeContext(sws);
    }
    else {
        // The shader's chroma read: left sited, bilinear (chroma x at luma x / 2, y at luma y / 2 - 0.25)
        int cwi = (int)cw, chi = (int)ch;
        for (uint32_t r = 0; r < H; r++)
            for (uint32_t x = 0; x < W; x++) {
                const uint16_t* Y = (const uint16_t*)(f->data[0] + r * f->linesize[0]);
                double cxf = x / 2.0, cyf = r / 2.0 - 0.25;
                int x0 = (int)floor(cxf), y0 = (int)floor(cyf);
                double ax = cxf - x0, ay = cyf - y0, cc[2];
                for (int p = 0; p < 2; p++) {
                    double v = 0;
                    for (int j = 0; j < 2; j++)
                        for (int i = 0; i < 2; i++) {
                            int xx = x0 + i < 0 ? 0 : x0 + i >= cwi ? cwi - 1 : x0 + i;
                            int yy = y0 + j < 0 ? 0 : y0 + j >= chi ? chi - 1 : y0 + j;
                            double t = ((const uint16_t*)(f->data[1 + p] + yy * f->linesize[1 + p]))[xx];
                            v += t * (i ? ax : 1 - ax) * (j ? ay : 1 - ay);
                        }
                    cc[p] = v;
                }
                double e[3], o[3];
                ycbcr10ToRgb(Y[x], cc[0], cc[1], colour, e);
                shownCpu(e, colour, peak, o);
                for (int k = 0; k < 3; k++) ref[((size_t)r * W + x) * 3 + k] = (float)(o[k] * 255.0);
            }
    }
    double worst = 0, sum = 0;
    int blocks = 0;
    for (uint32_t by = 0; by + 8 <= H; by += 8)
        for (uint32_t bx = 0; bx + 8 <= W; bx += 8) {
            for (int k = 0; k < 3; k++) {
                double a = 0, b = 0;
                for (uint32_t r = by; r < by + 8; r++)
                    for (uint32_t x = bx; x < bx + 8; x++) {
                        a += got[((size_t)r * W + x) * 4 + k];
                        double v = ref[((size_t)r * W + x) * 3 + k];
                        b += v < 0 ? 0 : v > 255 ? 255 : v;
                    }
                double e = fabs(a - b) / 64.0;
                if (e > worst) worst = e;
                sum += e;
            }
            blocks++;
        }
    printf("%d 8x8 blocks: largest mean difference %.3f, average %.3f (of 255); allowed %.2f\n", blocks, worst,
           sum / (blocks * 3.0), tol);
    int ok = worst <= tol;
    printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    vkDeviceWaitIdle(vk.device);
    vkh_image_free(&vk, &iy);
    vkh_image_free(&vk, &ic);
    vkh_image_free(&vk, &out);
    mlxr_passes_destroy(P);
    vkh_destroy(&vk);
    free(y);
    free(c);
    free(got);
    free(ref);
    av_frame_free(&f);
    return ok ? 0 : 1;
}
