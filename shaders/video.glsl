// Moonlight XR Native: the decoded video as the passes read it. Replaces
// upstream's samplerExternalOES plus u_texmatrix. GPLv3.
//
// Include after the push constant block `pc`, whose first two members are
//   vec4 vidRect;    picture region in texture uv: x0, y0, w, h
//   vec4 vidChroma;  xy: chroma sample shift in uv (three-plane only),
//                    zw: one luma texel in uv
// The pass's uv (0..1 over the picture, v = 0 at the top row in memory)
// becomes vidRect.xy + uv * vidRect.zw, which stands in for u_texmatrix:
// no SurfaceTexture transform exists here, only the crop a padded decode
// buffer needs.
//
// VIDEO_NV12 = 0: three R8 planes (software decode), set 0 bindings 0, 1, 2
//   = Y, U, V, BT.709 limited range converted here, the same sums as
//   xr/shaders/yuv420p.frag.
// VIDEO_NV12 = 1: one G8_B8R8_2PLANE_420 image at binding 0 through an
//   immutable sampler with a VkSamplerYcbcrConversion (BT.709, narrow range,
//   or full: MlxrPassesInfo.nv12FullRange), which hands back RGB; bindings 1
//   and 2 are unused.
// VIDEO_NV12 = 2 (native, lane hdr10): 10-bit, two planes as P010 keeps them
//   (the 10 bits at the top of 16): set 0 binding 0 Y (R16), 1 CbCr (R16G16,
//   chroma sited left as H.264/HEVC/AV1's default), binding 2 unused. Here
//   vidChroma.x is the colour (MLXR_COLOUR_* bits: 1 full range, 2 BT.2020,
//   4 PQ, 8 HLG) plus 16 x the screen's white in nits (0: 200), and
//   vidChroma.y the scene's peak as a 12-bit PQ code with HDR's look; HDR is tone
//   mapped to the SDR screen (hdr.glsl, after FramePlayerX). The result is
//   gamma encoded R'G'B' as the other variants give, BT.709 primaries.
#ifndef VIDEO_NV12
#define VIDEO_NV12 0
#endif

#if VIDEO_NV12 == 1 || VIDEO_NV12 == 3
layout(set = 0, binding = 0) uniform sampler2D videoTex;
vec3 videoAt(vec2 tc) {
    return texture(videoTex, tc).rgb;
}
#elif VIDEO_NV12 == 2
#include "hdr.glsl"
layout(set = 0, binding = 0) uniform sampler2D videoY;
layout(set = 0, binding = 1) uniform sampler2D videoC;
// P010's 16-bit value to the 10-bit code over 1023
const float P010_TO_CODE = 65535.0 / 65472.0;

vec3 linearToSrgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

vec3 p010Ycbcr(vec2 tc, uint mode) {
    // A left sited chroma sample: half a luma texel right of a centred one's read (see video's three planes)
    vec2 ctc = tc + vec2(0.5 * pc.vidChroma.z, 0.0);
    float y = texture(videoY, tc).r * P010_TO_CODE;
    vec2 c = texture(videoC, ctc).rg * P010_TO_CODE;
    if ((mode & 1u) != 0u) {
        return vec3(y, c - 512.0 / 1023.0);
    }
    return vec3((y * 1023.0 - 64.0) / 876.0, (c * 1023.0 - 512.0) / 896.0);
}

vec3 p010FromYcbcr(vec3 ycc, uint mode, float white, uint look) {
    float peakPq = float(look & 4095u) / 4095.0;
    uint satBits = (look >> 12u) & 31u;
    uint blackBits = (look >> 17u) & 127u;
    float Y = ycc.x;
    vec2 C = ycc.yz;
    bool wide = (mode & 2u) != 0u;
    float kr = wide ? 0.2627 : 0.2126, kb = wide ? 0.0593 : 0.0722;
    float r = Y + 2.0 * (1.0 - kr) * C.y;
    float b = Y + 2.0 * (1.0 - kb) * C.x;
    float g = (Y - kr * r - kb * b) / (1.0 - kr - kb);
    vec3 rgb = vec3(r, g, b);
    if ((mode & 12u) != 0u) {
        // HDR: to BT.709 nits, into its gamut, then the tone curve, which also keeps every channel within the
        // screen's white (FramePlayerX's shown())
        vec3 nits = hdr_nits(rgb, (mode & 4u) != 0u ? 1u : 2u, wide);
        if (wide) nits = gamut_compress(nits);
        // HDR saturation, in linear BT.709 after the gamut compression, about the colour's own luminance (hue kept)
        if (satBits != 0u) nits = hdr_saturate(nits, float(satBits - 1u) * 0.05);
        vec3 e = linearToSrgb(tone_map(nits, peakPq, white));
        // Black level: a toe on the encoded values, black itself kept
        if (blackBits != 0u) e = hdr_black_level(e, float(blackBits) - 51.0);
        return e;
    }
    if (wide) {
        // BT.2020 SDR: into BT.709's gamut the same way
        vec3 lin = pow(max(rgb, vec3(0.0)), vec3(2.2));
        lin = gamut_compress(bt2020_to_709(lin));
        lin = lin / max(max3(lin), 1.0);
        return pow(lin, vec3(1.0 / 2.2));
    }
    return rgb;
}

vec3 videoAt(vec2 tc) {
    // packed (passes.c videoHeader): x colour 4 bits, white in nits 10 (0: 200); y the peak as a 12-bit PQ code,
    // HDR saturation 5 (percent / 5 + 1, 0: as it is), Black level 7 (level + 51, 0: as it is)
    uint packed = uint(pc.vidChroma.x + 0.5);
    uint mode = packed & 15u;
    uint whiteBits = (packed >> 4u) & 1023u;
    float white = whiteBits != 0u ? float(whiteBits) : HDR_SDR_WHITE;
    uint look = uint(pc.vidChroma.y + 0.5);
    return p010FromYcbcr(p010Ycbcr(tc, mode), mode, white, look);
}
#else
layout(set = 0, binding = 0) uniform sampler2D videoY;
layout(set = 0, binding = 1) uniform sampler2D videoU;
layout(set = 0, binding = 2) uniform sampler2D videoV;
vec3 videoAt(vec2 tc) {
    vec2 ctc = tc + pc.vidChroma.xy;
    float y = (texture(videoY, tc).r - 16.0 / 255.0) * (255.0 / 219.0);
    float u = (texture(videoU, ctc).r - 128.0 / 255.0) * (255.0 / 224.0);
    float v = (texture(videoV, ctc).r - 128.0 / 255.0) * (255.0 / 224.0);
    return vec3(y + 1.5748 * v, y - 0.1873 * u - 0.4681 * v, y + 1.8556 * u);
}
#endif

// From the pass's frame uv, the way upstream did texmatrix * vec4(tc, 0, 1)
vec2 videoTc(vec2 uv) {
    return pc.vidRect.xy + uv * pc.vidRect.zw;
}

vec3 video(vec2 uv) {
    return videoAt(videoTc(uv));
}
