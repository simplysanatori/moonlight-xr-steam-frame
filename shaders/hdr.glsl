// Moonlight XR Native (lane hdr10): HDR on the Frame's SDR screen, for the 10-bit video variant (video.glsl,
// VIDEO_NV12 = 2): PQ and HLG to display light, BT.2020 into BT.709 with a soft gamut compression, and BT.2390's
// EETF through the brightest channel down to the SDR reference white (200 nits; FramePlayerX's is BT.2408's 203).
//
// Ported from FramePlayerX (https://github.com/remotesojourner/frameplayerx, crates/fp-render/shaders/hdr.wgsl
// and scene.wgsl's eetf, tone_map and gamut_compress; the same maths as src/hdr.rs), Copyright 2026
// remotesojourner, Licensed under the Apache License, Version 2.0; a modified version of FramePlayer, Copyright
// (c) 2026 yellkell. Changed: GLSL; the peak and the screen's white come as PQ codes from the push block.
// GPLv3 for the changes, see LICENSE.txt and assets/licenses/frameplayerx_NOTICE.txt.

const float PQ_M1 = 0.1593017578125;
const float PQ_M2 = 78.84375;
const float PQ_C1 = 0.8359375;
const float PQ_C2 = 18.8515625;
const float PQ_C3 = 18.6875;
// The screen's white in nits by default (ours 200, BT.2408's 203 in FramePlayerX); HDR brightness moves it
const float HDR_SDR_WHITE = 200.0;
const float HDR_SDR_WHITE_PQ = 0.5791332452;

// Nits of PQ codes
vec3 pq_eotf(vec3 e) {
    vec3 p = pow(clamp(e, vec3(0.0), vec3(1.0)), vec3(1.0 / PQ_M2));
    return pow(max(p - PQ_C1, vec3(0.0)) / (PQ_C2 - PQ_C3 * p), vec3(1.0 / PQ_M1)) * 10000.0;
}

float pq_eotf1(float e) {
    float p = pow(clamp(e, 0.0, 1.0), 1.0 / PQ_M2);
    return pow(max(p - PQ_C1, 0.0) / (PQ_C2 - PQ_C3 * p), 1.0 / PQ_M1) * 10000.0;
}

// PQ code of nits
float pq_oetf1(float nits) {
    float y = pow(max(nits, 0.0) / 10000.0, PQ_M1);
    return pow((PQ_C1 + PQ_C2 * y) / (1.0 + PQ_C3 * y), PQ_M2);
}

vec3 hlg_inverse_oetf(vec3 e) {
    const float a = 0.17883277, b = 0.28466892, c = 0.55991073;
    vec3 o;
    for (int i = 0; i < 3; i++) {
        float x = e[i];
        o[i] = x <= 0.5 ? x * x / 3.0 : (exp((x - c) / a) + b) / 12.0;
    }
    return o;
}

vec3 bt2020_to_709(vec3 c) {
    return vec3(dot(vec3(1.6605, -0.5876, -0.0728), c), dot(vec3(-0.1246, 1.1329, -0.0083), c),
                dot(vec3(-0.0182, -0.1006, 1.1187), c));
}

float max3(vec3 c) {
    return max(max(c.r, c.g), c.b);
}

// Display light in nits, BT.709 primaries (channels may be negative until gamut_compress), of PQ (transfer 1)
// or HLG (2) R'G'B'
vec3 hdr_nits(vec3 rgb, uint transfer, bool wide) {
    vec3 nits;
    if (transfer == 1u) {
        nits = pq_eotf(rgb);
    } else {
        // HLG's OOTF for a 1000-nit display, on the source's own luminance
        vec3 scene = max(hlg_inverse_oetf(clamp(rgb, vec3(0.0), vec3(1.0))), vec3(0.0));
        vec3 k = wide ? vec3(0.2627, 0.6780, 0.0593) : vec3(0.2126, 0.7152, 0.0722);
        nits = scene * pow(max(dot(k, scene), 1e-6), 0.2) * 1000.0;
    }
    if (wide) nits = bt2020_to_709(nits);
    return nits;
}

// BT.2390's EETF on PQ code e, for a source peaking at PQ src and a display peaking at PQ dst: unchanged below
// the knee, a Hermite spline above it
float eetf(float e, float src, float dst) {
    if (src <= dst) return e;
    float e1 = e / src;
    float maxLum = dst / src;
    float ks = max(1.5 * maxLum - 0.5, 0.0);
    if (e1 < ks) return e;
    float t = (min(e1, 1.0) - ks) / (1.0 - ks);
    float t2 = t * t;
    float t3 = t2 * t;
    float p = (2.0 * t3 - 3.0 * t2 + 1.0) * ks + (t3 - 2.0 * t2 + t) * (1.0 - ks) + (-2.0 * t3 + 3.0 * t2) * maxLum;
    return p * src;
}

// Nits, tone mapped through the brightest channel so hue is kept, for a source peaking at PQ code peakPq, onto a
// screen whose white is `white` nits; 1.0 is that white
vec3 tone_map(vec3 c, float peakPq, float white) {
    float m = max3(c);
    if (m <= 0.0) return vec3(0.0);
    float dstPq = white == HDR_SDR_WHITE ? HDR_SDR_WHITE_PQ : pq_oetf1(white);
    if (peakPq <= dstPq) return c / white;
    float e = pq_oetf1(m);
    float e1 = e / peakPq;
    float maxLum = dstPq / peakPq;
    float ks = max(1.5 * maxLum - 0.5, 0.0);
    if (e1 < ks) return c / white;
    float mapped = pq_eotf1(eetf(e, peakPq, dstPq));
    return c * (mapped / (m * white));
}

// The ACES reference gamut compression, sized for BT.2020 in BT.709: each channel's distance below the
// brightest one is compressed past 0.8, bringing the most saturated BT.2020 colours to BT.709's edge and leaving
// most colours alone
const float GAMUT_THRESHOLD = 0.8;
const vec3 GAMUT_LIMIT = vec3(1.60, 1.09, 1.12);
const float GAMUT_POWER = 1.2;
// Precomputed s = (limit - threshold) / (((1 - threshold) / (limit - threshold))^-power - 1)^(1/power)
const vec3 GAMUT_S = vec3(0.23826120, 0.46885915, 0.40324631);

float compress_distance(float d, float s) {
    if (d < GAMUT_THRESHOLD) return d;
    float x = (d - GAMUT_THRESHOLD) / s;
    return GAMUT_THRESHOLD + s * x / pow(1.0 + pow(x, GAMUT_POWER), 1.0 / GAMUT_POWER);
}

// Native (lane hdr10, ours): HDR saturation, s x the colour's distance from its own luminance (BT.709), hue kept,
// never below zero
vec3 hdr_saturate(vec3 c, float s) {
    float y = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return max(vec3(y) + (c - vec3(y)) * s, vec3(0.0));
}

// Native (lane hdr10, ours): Black level (-50 to +50), a toe on gamma-encoded values e:
// e + k e (exp(-e / a) - exp(-1 / a)), 0 and 1 kept, always rising. The toe widens with the level
// (a = 0.08 (1 + |level| / 25)); lifting k = 3 tanh(0.0453 level) (+5: 0.67, +50: 2.93), crushing
// k = -0.95 tanh(0.2 |level|) (-5: -0.72; the slope at black stays above zero)
vec3 hdr_black_level(vec3 e, float level) {
    float a = 0.08 * (1.0 + abs(level) / 25.0);
    float k = level > 0.0 ? 3.0 * tanh(0.0453 * level) : -0.95 * tanh(0.2 * -level);
    return e + k * e * (exp(-e / a) - exp(-1.0 / a));
}

vec3 gamut_compress(vec3 c) {
    float ach = max3(c);
    if (ach <= 0.0) return vec3(0.0);
    vec3 d = (ach - c) / ach;
    vec3 cd = vec3(compress_distance(d.r, GAMUT_S.r), compress_distance(d.g, GAMUT_S.g),
                   compress_distance(d.b, GAMUT_S.b));
    return ach - cd * ach;
}
