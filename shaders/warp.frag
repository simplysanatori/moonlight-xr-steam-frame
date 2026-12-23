#version 450
#extension GL_GOOGLE_include_directive : require
// Moonlight XR Native: FRAGMENT_SRC from xr_shaders.c, the "XR warp", which
// is also the colour pass: video sampling, picture grade, tint and, in 3D,
// the occlusion aware gather warp. GPLv3.
//
// Gather warp. Each output pixel samples the color frame shifted by a
// disparity derived from the depth map. u_disparity is signed per eye and
// zero in mono, which makes this exactly the old passthrough. The transform
// (here the video crop rectangle) is applied after the shift since the
// shift is defined in frame space.
//
// Set 0 (push descriptors):
//   0..2  video (see video.glsl)
//   3     u_depth    RGBA8, depth in alpha: the raw map or the upsample
//   4     u_offsets  RGBA8, the offset search's result (only read with
//                    occlusion on)
// Spec constant 0: OUT_LINEAR (common.glsl).
//
// Added for the native port, off (0) reproduces upstream exactly:
//   modes    the switches share one number (bits 1 occlusion, 2 depthCubic,
//            4 showDepth, 8 barTest; 16, 32 and 64 chroma from luma and its
//            chroma siting, see guidedChroma; 128 (lane hdr10) the dither of a
//            10-bit picture), and its other three floats are the zoom
//            (PLAN 4b.6): the x0, y0 and side, in picture uv, of the part of the
//            picture that fills the target; 0 0 1 is the whole of it.
//   extra.x  sharpen strength 0..1 (contrast adaptive, on the video taps
//            before the grade). Upstream asked the compositor for this
//            through XR_FB_composition_layer_settings, which SteamVR on the
//            Frame does not offer.
//   extra.y  split (PLAN 4.3): 0 the whole picture; 1 side by side or 2 top
//            and bottom, a stereo pair the host rendered into the one frame
//   extra.z  which half this eye reads: 0 left or top, 1 right or bottom
//   extra.w  the half's sideways shift, a fraction of its width (the 3D
//            tab's convergence track, signed per eye)
// With a split the depth inputs are not read and no disparity is applied:
// the host already drew each eye.
layout(push_constant) uniform PC {
    vec4 vidRect;
    vec4 vidChroma;
    vec4 grade;    // u_grade
    vec4 tintOn;   // rgb u_tint, a u_gradeOn
    vec4 dispA;    // u_disparity, u_eyeIndex, u_convergence, u_dispTexels
    vec4 dispB;    // u_lowResWidth, u_frameWidth, u_srcInset, u_edgeFade
    vec4 modes;    // x switches (bits: 1 occlusion, 2 depthCubic, 4 showDepth, 8 barTest), yzw zoom x0, y0, side
    vec4 extra;    // x sharpen, y split, z half, w shift
} pc;

#include "common.glsl"
#include "grade.glsl"
#include "video.glsl"

layout(set = 0, binding = 3) uniform sampler2D u_depth;
layout(set = 0, binding = 4) uniform sampler2D u_offsets;

layout(location = 0) in vec2 v_screen;

// Native (lane hdr10): the 8x8 Bayer threshold at a pixel, 0..1 (centred in its step)
float bayer8(vec2 p) {
    ivec2 i = ivec2(p) & 7;
    int v = 0;
    for (int b = 0; b < 3; b++) {
        int x = (i.x >> b) & 1, y = (i.y >> b) & 1;
        v |= (((x ^ y) << 1) | y) << (2 * (2 - b));
    }
    return (float(v) + 0.5) / 64.0;
}
layout(location = 0) out vec4 fragColor;

#define u_disparity pc.dispA.x
#define u_eyeIndex pc.dispA.y
#define u_convergence pc.dispA.z
#define u_dispTexels pc.dispA.w
#define u_lowResWidth pc.dispB.x
#define u_frameWidth pc.dispB.y
#define u_srcInset pc.dispB.z
#define u_edgeFade pc.dispB.w
#define u_switches int(pc.modes.x + 0.5)
#define u_occlusion float(u_switches & 1)
#define u_depthCubic float((u_switches >> 1) & 1)
#define u_showDepth float((u_switches >> 2) & 1)
#define u_barTest float((u_switches >> 3) & 1)
#define u_zoom pc.modes.yzw
#define u_split pc.extra.y
#define u_half pc.extra.z
#define u_shift pc.extra.w

// The depth here is a quarter of the frame wide, so a texel of it spans
// four pixels, and a bilinear read joins texels with straight segments.
// A cubic B spline is smooth across texel boundaries, done as four bilinear
// fetches. Every read of the depth in a pixel is on that pixel's row, so
// the vertical half of the spline is worked out once in main, into
// depthRow: the two fetch rows in uv and the share of the first.
// Native (PLAN 4b.6): the picture position this pixel shows. v_screen is the
// pixel's place on the target (0..1 across the whole picture); the zoom
// narrows it to the part of the picture that fills the target, and everything
// below (the depth maps, the shift, the eye's half of a host-rendered pair)
// works on that, so a zoom is a crop of the picture as it would be drawn
vec2 v_plain;
vec2 depthSize;
float depthTexelX;
vec3 depthRow;

vec3 splineAxis(float t) {
    float base = floor(t);
    float f = t - base;
    float f2 = f * f;
    float g0 = 5.0 + f * (-3.0 + f * (-3.0 + 2.0 * f));
    float w1 = 4.0 + f2 * (-6.0 + 3.0 * f);
    return vec3(base - 0.5 + w1 / g0, base + 1.5 + f2 * f / (6.0 - g0), g0 / 6.0);
}

float depthAt(float x) {
    if (u_depthCubic < 0.5) {
        return texture(u_depth, vec2(x, v_plain.y)).a;
    }
    vec3 sx = splineAxis(x * depthSize.x - 0.5);
    vec2 hx = sx.xy * depthTexelX;
    float a00 = texture(u_depth, vec2(hx.x, depthRow.x)).a;
    float a10 = texture(u_depth, vec2(hx.y, depthRow.x)).a;
    float a01 = texture(u_depth, vec2(hx.x, depthRow.y)).a;
    float a11 = texture(u_depth, vec2(hx.y, depthRow.y)).a;
    return mix(mix(a11, a01, sx.z), mix(a10, a00, sx.z), depthRow.z);
}

// Contrast adaptive sharpening (the CAS shape: the weight shrinks where the
// neighbourhood is already near black or white, so it cannot ring past
// either), on the four video texels around the sample. Native port only.
vec3 sharpened(vec2 tc, vec3 c) {
    vec2 t = pc.vidChroma.zw;
    vec3 n = clamp(videoAt(tc - vec2(0.0, t.y)), 0.0, 1.0);
    vec3 s = clamp(videoAt(tc + vec2(0.0, t.y)), 0.0, 1.0);
    vec3 w = clamp(videoAt(tc - vec2(t.x, 0.0)), 0.0, 1.0);
    vec3 e = clamp(videoAt(tc + vec2(t.x, 0.0)), 0.0, 1.0);
    c = clamp(c, 0.0, 1.0);
    vec3 mn = min(c, min(min(n, s), min(w, e)));
    vec3 mx = max(c, max(max(n, s), max(w, e)));
    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, 1e-5), 0.0, 1.0));
    vec3 wt = -amp * mix(0.125, 0.2, clamp(pc.extra.x, 0.0, 1.0));
    return clamp((c + wt * (n + s + w + e)) / (1.0 + 4.0 * wt), 0.0, 1.0);
}

#if VIDEO_NV12 == 2
// The same sharpening for an HDR picture, on the luma (Y', before the PQ/HLG
// decode and the tone map) alone: the four extra taps read only the Y plane,
// and the expensive HDR pipeline runs once per pixel. With the chroma kept, a
// change of Y' moves R', G' and B' together, as the RGB version does on grey.
float p010Luma(vec2 tc, uint mode) {
    float y = texture(videoY, tc).r * P010_TO_CODE;
    return (mode & 1u) != 0u ? y : (y * 1023.0 - 64.0) / 876.0;
}

float sharpenedLuma(vec2 tc, float c, uint mode) {
    vec2 t = pc.vidChroma.zw;
    float n = clamp(p010Luma(tc - vec2(0.0, t.y), mode), 0.0, 1.0);
    float s = clamp(p010Luma(tc + vec2(0.0, t.y), mode), 0.0, 1.0);
    float w = clamp(p010Luma(tc - vec2(t.x, 0.0), mode), 0.0, 1.0);
    float e = clamp(p010Luma(tc + vec2(t.x, 0.0), mode), 0.0, 1.0);
    c = clamp(c, 0.0, 1.0);
    float mn = min(c, min(min(n, s), min(w, e)));
    float mx = max(c, max(max(n, s), max(w, e)));
    float amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, 1e-5), 0.0, 1.0));
    float wt = -amp * mix(0.125, 0.2, clamp(pc.extra.x, 0.0, 1.0));
    return clamp((c + wt * (n + s + w + e)) / (1.0 + 4.0 * wt), 0.0, 1.0);
}
#endif

// Native (lane text-clarity): chroma from luma. A 4:2:0 frame carries chroma
// at half the resolution each way, and the bilinear read under videoAt smears
// it across a coloured stroke's edge (red text, syntax colours): a 1 px red
// stroke reaches the chroma samples diluted with the paper round it. Over the
// four chroma sites round the pixel the chroma is fitted as a straight line of
// the luma there (read at the same sites, so both are the half resolution
// picture), and the line is put through this pixel's own full resolution
// luma. Where a stroke of one colour lies on a background of another, chroma
// is exactly such a line of luma, so the stroke gets its whole colour back.
// The fit is mixed in by how well it fits (r squared, per chroma channel), so
// a flat patch, an edge between two colours of one luma or a mix of three
// colours keeps the bilinear chroma; the result is held to a valid colour.
// switches bit 16: on; bit 32: chroma sites between luma columns (centre
// siting) rather than on the even ones (left, the H.264/HEVC default); bit
// 64: sites on the even rows rather than between two (a conversion that only
// offers cosited siting).
#if VIDEO_NV12 == 2
// Run chroma-from-luma directly on raw P010 YCbCr before YUV->RGB and HDR
// tone-mapping so the expensive HDR pipeline executes once per pixel instead of
// five times (eliminating the ~4.6x HDR slowdown when chroma_from_luma is on).
vec3 guidedChromaP010(vec2 tc, vec3 ycc, uint mode, vec4 rect) {
    vec2 texel = pc.vidChroma.zw;
    vec2 p = tc / texel;
    float sx = (u_switches & 32) != 0 ? 1.0 : 0.5, sy = (u_switches & 64) != 0 ? 0.5 : 1.0;
    float i0 = floor((p.x - sx) * 0.5), j0 = floor((p.y - sy) * 0.5);
    vec2 hold = (u_split > 0.5 ? 1.5 : 0.5) * texel; // as guidedChroma
    vec2 lo = rect.xy + hold, hi = rect.xy + rect.zw - hold;
    float mY = 0.0, mY2 = 0.0;
    vec2 mC = vec2(0.0), mYC = vec2(0.0), mC2 = vec2(0.0);
    for (int k = 0; k < 4; k++) {
        vec2 site = vec2(2.0 * (i0 + float(k & 1)) + sx, 2.0 * (j0 + float(k >> 1)) + sy);
        vec3 s = p010Ycbcr(clamp(site * texel, lo, hi), mode);
        float y = s.x;
        vec2 ch = s.yz;
        mY += 0.25 * y;
        mY2 += 0.25 * y * y;
        mC += 0.25 * ch;
        mYC += 0.25 * y * ch;
        mC2 += 0.25 * ch * ch;
    }
    float varY = mY2 - mY * mY;
    vec2 cov = mYC - mY * mC, varC = mC2 - mC * mC;
    // PQ puts SDR white at about 0.58 rather than 1, so a given edge's luma
    // spread is that much smaller: the flat-patch floor scales with it
    float floorY = (mode & 4u) != 0u ? 1e-5 * HDR_SDR_WHITE_PQ * HDR_SDR_WHITE_PQ : 1e-5;
    if (varY < floorY) return ycc;
    vec2 pred = mC + cov / varY * (ycc.x - mY);
    vec2 fit = clamp(cov * cov / max(varY * varC, vec2(1e-8)), 0.0, 1.0);
    vec2 ch = clamp(mix(ycc.yz, pred, fit), vec2(-0.5), vec2(0.5));
    return vec3(ycc.x, ch);
}
#endif

const vec3 LUMA709 = vec3(0.2126, 0.7152, 0.0722);
vec3 guidedChroma(vec2 tc, vec3 c, vec4 rect) {
    vec2 texel = pc.vidChroma.zw;
    vec2 p = tc / texel;
    float sx = (u_switches & 32) != 0 ? 1.0 : 0.5, sy = (u_switches & 64) != 0 ? 0.5 : 1.0;
    float i0 = floor((p.x - sx) * 0.5), j0 = floor((p.y - sy) * 0.5);
    // Every site read is held inside the picture (or the eye's half of it:
    // there a texel and a half clear, as halfTc, so the half resolution
    // chroma under the site never reaches into the other eye's half)
    vec2 hold = (u_split > 0.5 ? 1.5 : 0.5) * texel;
    vec2 lo = rect.xy + hold, hi = rect.xy + rect.zw - hold;
    float mY = 0.0, mY2 = 0.0;
    vec2 mC = vec2(0.0), mYC = vec2(0.0), mC2 = vec2(0.0);
    for (int k = 0; k < 4; k++) {
        vec2 site = vec2(2.0 * (i0 + float(k & 1)) + sx, 2.0 * (j0 + float(k >> 1)) + sy);
        vec3 s = videoAt(clamp(site * texel, lo, hi));
        float y = dot(s, LUMA709);
        vec2 ch = vec2(s.b - y, s.r - y);
        mY += 0.25 * y;
        mY2 += 0.25 * y * y;
        mC += 0.25 * ch;
        mYC += 0.25 * y * ch;
        mC2 += 0.25 * ch * ch;
    }
    float varY = mY2 - mY * mY;
    vec2 cov = mYC - mY * mC, varC = mC2 - mC * mC;
    float Y = dot(c, LUMA709);
    vec2 cur = vec2(c.b - Y, c.r - Y);
    if (varY < 1e-5) return c;
    vec2 pred = mC + cov / varY * (Y - mY);
    vec2 fit = clamp(cov * cov / max(varY * varC, vec2(1e-8)), 0.0, 1.0);
    vec2 ch = mix(cur, pred, fit);
    vec3 rgb;
    rgb.r = Y + ch.y;
    rgb.b = Y + ch.x;
    rgb.g = (Y - LUMA709.r * rgb.r - LUMA709.b * rgb.b) / LUMA709.g;
    return clamp(rgb, 0.0, 1.0);
}

// Native (PLAN 4.3): a host-rendered pair. The eye's half of the picture's
// rectangle (left eye left, or left eye top), uv spread over it, held a texel
// and a half clear of the half's edges, so neither the bilinear tap nor the
// half resolution chroma under it reaches into the other eye's half
vec4 halfRect() {
    vec4 r = pc.vidRect;
    if (u_split < 1.5) {
        r.z *= 0.5;
        r.x += u_half * r.z;
    }
    else {
        r.w *= 0.5;
        r.y += u_half * r.w;
    }
    return r;
}

vec2 halfTc(vec2 uv) {
    vec4 r = halfRect();
    vec2 hold = 1.5 * pc.vidChroma.zw;
    return clamp(r.xy + uv * r.zw, r.xy + hold, r.xy + r.zw - hold);
}

// The picture itself, opaque
void picture() {
    v_plain = u_zoom.xy + v_screen * u_zoom.z;
    if (u_depthCubic > 0.5) {
        depthSize = vec2(textureSize(u_depth, 0));
        depthTexelX = 1.0 / depthSize.x;
        vec3 sy = splineAxis(v_plain.y * depthSize.y - 0.5);
        depthRow = vec3(sy.xy / depthSize.y, sy.z);
    }
    if (u_showDepth > 0.5) {
        float dd = depthAt(v_plain.x);
        fragColor = encodeOut(vec4(dd, dd, dd, 1.0));
        return;
    }
    vec2 tc = v_plain;
    // The shift dies away over the last few pixels at the side edges, so
    // nothing asks to leave the frame and the edge column is not smeared
    float edgeW = smoothstep(0.0, max(u_edgeFade, 1e-6), min(v_plain.x, 1.0 - v_plain.x));
    float disp = EDGE_FADE ? 0.0 : edgeW * u_disparity;
    if (u_split > 0.5) {
        // Native: the host drew this eye; only the convergence track's shift
        tc.x += u_shift;
    }
    else if (u_occlusion > 0.5) {
        // The offset map already picked the right surface; two Newton steps
        // against the full resolution depth settle the position on it.
        // Sample u_offsets with discontinuity-aware 4-tap fetch: smoothly
        // interpolate across continuous surfaces, but snap to the nearest
        // texel at silhouette/hole boundaries so foreground and background
        // offsets never blend into a mid-air ghost outline.
        int reach = int(ceil(abs(u_dispTexels) * max(u_convergence, 1.0 - u_convergence))) + 2;
        ivec2 offSize = textureSize(u_offsets, 0);
        vec2 op = v_plain * vec2(offSize) - 0.5;
        ivec2 ob = ivec2(floor(op));
        vec2 of = fract(op);
        vec4 e00 = texelFetch(u_offsets, clamp(ob, ivec2(0), offSize - 1), 0);
        vec4 e10 = texelFetch(u_offsets, clamp(ob + ivec2(1, 0), ivec2(0), offSize - 1), 0);
        vec4 e01 = texelFetch(u_offsets, clamp(ob + ivec2(0, 1), ivec2(0), offSize - 1), 0);
        vec4 e11 = texelFetch(u_offsets, clamp(ob + ivec2(1, 1), ivec2(0), offSize - 1), 0);
        bool leftEye = u_eyeIndex < 0.5;
        float o00 = (leftEye ? e00.r : e00.g) - 0.5;
        float o10 = (leftEye ? e10.r : e10.g) - 0.5;
        float o01 = (leftEye ? e01.r : e01.g) - 0.5;
        float o11 = (leftEye ? e11.r : e11.g) - 0.5;
        float h00 = leftEye ? e00.b : e00.a;
        float h10 = leftEye ? e10.b : e10.a;
        float h01 = leftEye ? e01.b : e01.a;
        float h11 = leftEye ? e11.b : e11.a;
        float oMin = min(min(o00, o10), min(o01, o11));
        float oMax = max(max(o00, o10), max(o01, o11));
        bool anyHole = max(max(h00, h10), max(h01, h11)) > 0.5;
        bool allHole = min(min(h00, h10), min(h01, h11)) > 0.5;
        float span = (oMax - oMin) * 2.0 * float(reach);
        float off;
        float hole;
        if ((!anyHole && span < 1.25) || (allHole && span <= 2.5)) {
            off = mix(mix(o00, o10, of.x), mix(o01, o11, of.x), of.y);
            hole = allHole ? 1.0 : 0.0;
        } else {
            // the nearest of the four (floor(v_plain * offSize) is ob, plus one where of reaches a half)
            vec4 en = of.y < 0.5 ? (of.x < 0.5 ? e00 : e10) : (of.x < 0.5 ? e01 : e11);
            off = (leftEye ? en.r : en.g) - 0.5;
            hole = leftEye ? en.b : en.a;
        }
        tc.x = v_plain.x + edgeW * off * 2.0 * float(reach) / u_lowResWidth;
        // Native (lane wave5-depth, PLAN 5.2): a hole the shift opened
        // (offset.frag) already has its fill from the background side; the
        // Newton steps would only walk it back onto the stretched edge
        float h = 1.0 / u_frameWidth;
        for (int i = 0; i < 2 && hole < 0.5; i++) {
            float d0 = depthAt(tc.x);
            float e = (tc.x - v_plain.x) + disp * (d0 - u_convergence);
            // Always run step 0 to remove 8-bit u_offsets quantization bias
            // (128/255 != 0.5); skip step 1's gradient fetches once converged.
            if (i > 0 && abs(e) < 0.05 * h) {
                break;
            }
            float dm = texture(u_depth, vec2(tc.x - h, v_plain.y)).a;
            float dp = texture(u_depth, vec2(tc.x + h, v_plain.y)).a;
            float slope = 1.0 + disp * (dp - dm) / (2.0 * h);
            if (abs(slope) < 0.25) {
                slope = 0.25;
            }
            tc.x -= clamp(e / slope, -4.0 * h, 4.0 * h);
        }
    } else {
        tc.x -= disp * (depthAt(v_plain.x) - u_convergence);
    }
    if (u_barTest > 0.5) {
        float b = 1.0 - step(0.004, abs(tc.x - 0.5));
        fragColor = encodeOut(vec4(b, b, b, 1.0));
        return;
    }
    // Held half a texel inside, so the bilinear tap never reaches past the
    // picture's edge whatever the shift did
    tc.x = clamp(tc.x, u_srcInset, 1.0 - u_srcInset);
    vec2 vtc = u_split > 0.5 ? halfTc(tc) : videoTc(tc);
    // HDR is sharpened on its luma, before the decode (sharpenedLuma)
    bool lumaSharpened = false;
#if VIDEO_NV12 == 2
    {
        uint packed = uint(pc.vidChroma.x + 0.5);
        uint mode = packed & 15u;
        uint whiteBits = (packed >> 4u) & 1023u;
        float white = whiteBits != 0u ? float(whiteBits) : HDR_SDR_WHITE;
        uint look = uint(pc.vidChroma.y + 0.5);
        vec3 ycc = p010Ycbcr(vtc, mode);
        if ((u_switches & 16) != 0) {
            ycc = guidedChromaP010(vtc, ycc, mode, u_split > 0.5 ? halfRect() : pc.vidRect);
        }
        lumaSharpened = pc.extra.x > 0.0 && (mode & 12u) != 0u;
        if (lumaSharpened) {
            ycc.x = sharpenedLuma(vtc, ycc.x, mode);
        }
        vec3 rgb = p010FromYcbcr(ycc, mode, white, look);
        if ((u_switches & 16) != 0) {
            rgb = clamp(rgb, 0.0, 1.0);
        }
        fragColor = vec4(rgb, 1.0);
    }
#else
    fragColor = vec4(videoAt(vtc), 1.0);
    if ((u_switches & 16) != 0) {
        fragColor.rgb = guidedChroma(vtc, fragColor.rgb, u_split > 0.5 ? halfRect() : pc.vidRect);
    }
#endif
    if (pc.extra.x > 0.0 && !lumaSharpened) {
        fragColor.rgb = sharpened(vtc, fragColor.rgb);
    }
    // On the colour alone, after the shift
    if (pc.tintOn.a > 0.5) {
        fragColor.rgb = grade(fragColor.rgb, pc.grade);
    }
    fragColor.rgb *= pc.tintOn.rgb;
    // Native (lane hdr10): the 10-bit picture's extra steps kept on the 8-bit target, an ordered (8x8 Bayer)
    // dither of half a step either way, in the gamma encoded values the target stores
    if ((u_switches & 128) != 0) {
        fragColor.rgb = clamp(fragColor.rgb + (bayer8(gl_FragCoord.xy) - 0.5) / 255.0, 0.0, 1.0);
    }
    fragColor = encodeOut(fragColor);
}

void main() {
    picture();
    // Native (lane picture-160): the flat 2D picture's edge fade, which has no disparity: dispA is what is shown of
    // the target (the crop), x0, y0, w, h in its uv, and dispB.xy its size in pixels, w the fade's share; extra.z the
    // corners' radius
    if (EDGE_FADE) {
        fragColor *= edgeAlpha((v_screen - pc.dispA.xy) / pc.dispA.zw, pc.dispB.xy, pc.dispB.w, pc.extra.z, 1.0);
    }
}
