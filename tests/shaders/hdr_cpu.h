// Moonlight XR Native (lane hdr10): the 10-bit and HDR maths on the CPU, what video.glsl's P010 variant and
// shaders/hdr.glsl must match. The HDR parts after FramePlayerX's src/hdr.rs
// (https://github.com/remotesojourner/frameplayerx), Copyright 2026 remotesojourner, Apache-2.0, ported to C.
// GPLv3 for the rest.
#pragma once
#include <math.h>
#include <stdint.h>

#include "passes.h"

// The HDR maths on the CPU, after FramePlayerX's src/hdr.rs (Apache-2.0, Copyright 2026 remotesojourner), in
// double precision: what shaders/hdr.glsl must match
static inline double pqToNits(double e) {
    const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    double p = pow(e < 0 ? 0 : e > 1 ? 1 : e, 1.0 / m2);
    double n = p - c1 > 0 ? p - c1 : 0;
    return pow(n / (c2 - c3 * p), 1.0 / m1) * 10000.0;
}
static inline double nitsToPq(double nits) {
    const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    double y = pow((nits > 0 ? nits : 0) / 10000.0, m1);
    return pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}
static inline double eetfCpu(double e, double src, double dst) {
    if (src <= dst) return e;
    double e1 = e / src, maxLum = dst / src, ks = 1.5 * maxLum - 0.5;
    if (ks < 0) ks = 0;
    if (e1 < ks) return e;
    double t = ((e1 < 1 ? e1 : 1) - ks) / (1.0 - ks), t2 = t * t, t3 = t2 * t;
    double p = (2 * t3 - 3 * t2 + 1) * ks + (t3 - 2 * t2 + t) * (1 - ks) + (-2 * t3 + 3 * t2) * maxLum;
    return p * src;
}
static inline void toneMapCpu(const double in[3], double peak, double white, double out[3]) {
    double m = fmax(fmax(in[0], in[1]), in[2]);
    if (m <= 0) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    double mapped = pqToNits(eetfCpu(nitsToPq(m), nitsToPq(peak), nitsToPq(white)));
    for (int c = 0; c < 3; c++) out[c] = in[c] * mapped / m / white;
}
static inline double compressDistance(double d, double limit) {
    const double t = 0.8, p = 1.2;
    if (d < t) return d;
    double s = (limit - t) / pow(pow((1 - t) / (limit - t), -p) - 1, 1 / p);
    double x = (d - t) / s;
    return t + s * x / pow(1 + pow(x, p), 1 / p);
}
static inline void gamutCompressCpu(double c[3]) {
    const double lim[3] = {1.60, 1.09, 1.12};
    double ach = fmax(fmax(c[0], c[1]), c[2]);
    if (ach <= 0) {
        c[0] = c[1] = c[2] = 0;
        return;
    }
    for (int i = 0; i < 3; i++) c[i] = ach - compressDistance((ach - c[i]) / ach, lim[i]) * ach;
}
static inline void bt2020To709(double c[3]) {
    double r = 1.6605 * c[0] - 0.5876 * c[1] - 0.0728 * c[2];
    double g = -0.1246 * c[0] + 1.1329 * c[1] - 0.0083 * c[2];
    double b = -0.0182 * c[0] - 0.1006 * c[1] + 1.1187 * c[2];
    c[0] = r, c[1] = g, c[2] = b;
}
static inline double hlgInv(double x) {
    const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
    return x <= 0.5 ? x * x / 3.0 : (exp((x - c) / a) + b) / 12.0;
}
static inline double linToSrgb(double c) {
    c = c < 0 ? 0 : c > 1 ? 1 : c;
    return c < 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055;
}

// R'G'B' (0..1) of 10-bit codes, as video.glsl's P010 variant
static inline void ycbcr10ToRgb(double y10, double cb10, double cr10, uint32_t colour, double rgb[3]) {
    double Y, Cb, Cr;
    if (colour & MLXR_COLOUR_FULL_RANGE) {
        Y = y10 / 1023.0, Cb = (cb10 - 512.0) / 1023.0, Cr = (cr10 - 512.0) / 1023.0;
    }
    else {
        Y = (y10 - 64.0) / 876.0, Cb = (cb10 - 512.0) / 896.0, Cr = (cr10 - 512.0) / 896.0;
    }
    int wide = (colour & MLXR_COLOUR_BT2020) != 0;
    double kr = wide ? 0.2627 : 0.2126, kb = wide ? 0.0593 : 0.0722;
    rgb[0] = Y + 2 * (1 - kr) * Cr;
    rgb[2] = Y + 2 * (1 - kb) * Cb;
    rgb[1] = (Y - kr * rgb[0] - kb * rgb[2]) / (1 - kr - kb);
}

// The shown (gamma encoded, BT.709) colour of R'G'B', FramePlayerX's shown() with our sRGB encode
// HDR saturation (hdr.glsl hdr_saturate) and Black level (hdr_black_level), ours
static inline void saturateCpu(double c[3], double s) {
    double y = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
    for (int i = 0; i < 3; i++) c[i] = fmax(y + (c[i] - y) * s, 0.0);
}
static inline double blackLevelCpu(double e, double level) {
    double a = 0.08 * (1.0 + fabs(level) / 25.0);
    double k = level > 0.0 ? 3.0 * tanh(0.0453 * level) : -0.95 * tanh(0.2 * -level);
    return e + k * e * (exp(-e / a) - exp(-1.0 / a));
}

static inline void shownCpuLook(const double rgbIn[3], uint32_t colour, double peak, double white, double sat, double black,
                                double out[3]);
static inline void shownCpu(const double rgbIn[3], uint32_t colour, double peak, double white, double out[3]) {
    shownCpuLook(rgbIn, colour, peak, white, 1.0, 0.0, out);
}
static inline void shownCpuLook(const double rgbIn[3], uint32_t colour, double peak, double white, double sat, double black,
                                double out[3]) {
    int wide = (colour & MLXR_COLOUR_BT2020) != 0;
    double c[3] = {rgbIn[0], rgbIn[1], rgbIn[2]};
    if (colour & (MLXR_COLOUR_PQ | MLXR_COLOUR_HLG)) {
        double nits[3];
        if (colour & MLXR_COLOUR_PQ) {
            for (int i = 0; i < 3; i++) nits[i] = pqToNits(c[i]);
        }
        else {
            double s[3];
            for (int i = 0; i < 3; i++) s[i] = fmax(hlgInv(c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i]), 0);
            double l = wide ? 0.2627 * s[0] + 0.6780 * s[1] + 0.0593 * s[2] : 0.2126 * s[0] + 0.7152 * s[1] + 0.0722 * s[2];
            for (int i = 0; i < 3; i++) nits[i] = s[i] * pow(fmax(l, 1e-6), 0.2) * 1000.0;
        }
        if (wide) {
            bt2020To709(nits);
            gamutCompressCpu(nits);
        }
        if (sat != 1.0) saturateCpu(nits, sat);
        double lin[3];
        toneMapCpu(nits, peak, white, lin);
        for (int i = 0; i < 3; i++) out[i] = blackLevelCpu(linToSrgb(lin[i]), black);
        return;
    }
    if (wide) {
        double lin[3];
        for (int i = 0; i < 3; i++) lin[i] = pow(fmax(c[i], 0), 2.2);
        bt2020To709(lin);
        gamutCompressCpu(lin);
        double m = fmax(fmax(fmax(lin[0], lin[1]), lin[2]), 1.0);
        for (int i = 0; i < 3; i++) out[i] = pow(lin[i] / m, 1 / 2.2);
        return;
    }
    for (int i = 0; i < 3; i++) out[i] = c[i];
}

