// See xr_pairlook.h. GPLv3.
#include "xr_pairlook.h"

#include <math.h>
#include <string.h>

#include "xr_layout.h"   // STEREO_SOURCE_*, sbsSplitsWidePicture

// Set from 36 wallpapers made into pairs (up to 8 percent of an eye's width apart) and made-up desktops and split screen
// games, not yet from films or games on a real PC
#define CORR 0.9f          // the halves' correlation
#define BLOCK_CORR 0.7f    // and that of a block of cells
#define BLOCKS_ALIKE 0.85f // the share of the blocks with something in them that have to be alike
#define BLOCKS_FULL 0.4f   // and the share of all blocks that have to have something in them
#define CONTRAST 4.0f      // luma steps: under this the halves are flat
#define BLOCK_CONTRAST 3.0f
#define MIRROR 0.03f       // how much better the halves have to match than one with the other flipped
#define APART 1.0f         // luma steps a block of two eyes' pictures differs by at least
#define BLOCKS_APART 0.4f  // in this share of the blocks: two copies of one window differ nowhere
#define MOVED 3.0f         // luma steps on average between two pictures that count as two

#define HALF_MAX (PAIR_LOOK_GRID * PAIR_LOOK_GRID / 2)

// The columns 1..w-2 of a half, taken s cells to the right
static void moved(const float* in, int w, int h, float s, float* out) {
    for (int y = 0; y < h; y++) {
        for (int x = 1; x < w - 1; x++) {
            float at = (float)x + s;
            int x0 = (int)floorf(at);
            if (x0 > w - 2) x0 = w - 2;
            float f = at - (float)x0;
            *out++ = in[y * w + x0] * (1.0f - f) + in[y * w + x0 + 1] * f;
        }
    }
}

// Takes each line's mean out, a line running across the seam between the halves: every picture has a light sky over a
// dark ground, or a taskbar, in both its halves
static void lineMeansOut(float* v, int w, int h, int stride, int above) {
    int lines = above ? w : h, n = above ? h : w;
    int line = above ? 1 : stride, step = above ? stride : 1;
    for (int l = 0; l < lines; l++) {
        float mean = 0.0f;
        for (int i = 0; i < n; i++) mean += v[l * line + i * step];
        mean /= (float)n;
        for (int i = 0; i < n; i++) v[l * line + i * step] -= mean;
    }
}

// The correlation of two, their mean squares in aa and bb
static float corrOf(const float* a, const float* b, int n, float* aa, float* bb) {
    float ab = 0.0f, sa = 0.0f, sb = 0.0f;
    for (int i = 0; i < n; i++) {
        ab += a[i] * b[i];
        sa += a[i] * a[i];
        sb += b[i] * b[i];
    }
    *aa = sa / (float)n;
    *bb = sb / (float)n;
    return sa > 0.0f && sb > 0.0f ? ab / sqrtf(sa * sb) : 0.0f;
}

// The same two, their lines' means taken out of copies
static float corrLined(const float* a, const float* b, int w, int h, int above, float* aa, float* bb) {
    float p[HALF_MAX], q[HALF_MAX];
    memcpy(p, a, sizeof(float) * (size_t)(w * h));
    memcpy(q, b, sizeof(float) * (size_t)(w * h));
    lineMeansOut(p, w, h, w, above);
    lineMeansOut(q, w, h, w, above);
    return corrOf(p, q, w * h, aa, bb);
}

static void block(const float* in, int stride, int bw, int bh, float* out) {
    for (int y = 0; y < bh; y++) memcpy(out + y * bw, in + y * stride, sizeof(float) * (size_t)bw);
}

int pairLookHalves(const float* a, const float* b, int w, int h, int above) {
    if (w < 4 || h < 4 || w * h > HALF_MAX) {
        return PAIR_LOOK_UNSURE;
    }
    // The whole picture's own shift between the eyes, up to a cell either way
    float p[HALF_MAX], q[HALF_MAX], bestP[HALF_MAX], bestQ[HALF_MAX];
    int cw = w - 2, n = cw * h;
    float corr = -2.0f, aa = 0.0f, bb = 0.0f;
    for (int s = -4; s <= 4; s++) {
        float xx, yy;
        moved(a, w, h, -(float)s / 8.0f, p);
        moved(b, w, h, (float)s / 8.0f, q);
        float c = corrLined(p, q, cw, h, above, &xx, &yy);
        if (c > corr) {
            corr = c;
            aa = xx;
            bb = yy;
            memcpy(bestP, p, sizeof(float) * (size_t)n);
            memcpy(bestQ, q, sizeof(float) * (size_t)n);
        }
    }
    if (fminf(aa, bb) < CONTRAST * CONTRAST) {
        return PAIR_LOOK_UNSURE;
    }
    moved(a, w, h, 0.0f, p);
    moved(b, w, h, 0.0f, q);
    // Block by block: a pair is alike everywhere, a split screen game or two windows only in places
    int bw = above ? 5 : 7, bh = above ? 8 : 4;
    int all = 0, full = 0, alike = 0, apart = 0;
    for (int y = 0; y + bh <= h; y += bh) {
        for (int x = 0; x + bw <= cw; x += bw) {
            float pb[40], qb[40], xx, yy;
            int at = y * cw + x;
            all++;
            block(bestP + at, cw, bw, bh, pb);
            block(bestQ + at, cw, bw, bh, qb);
            float c = corrLined(pb, qb, bw, bh, above, &xx, &yy);
            if (fmaxf(xx, yy) < BLOCK_CONTRAST * BLOCK_CONTRAST) {
                continue;
            }
            full++;
            alike += c > BLOCK_CORR && fminf(xx, yy) > 0.3f * fmaxf(xx, yy);
            float off = 0.0f;
            for (int r = 0; r < bh; r++) {
                for (int i = 0; i < bw; i++) off += fabsf(p[at + r * cw + i] - q[at + r * cw + i]);
            }
            apart += off > APART * (float)(bw * bh);
        }
    }
    if ((float)full < BLOCKS_FULL * (float)all) {
        return PAIR_LOOK_UNSURE;
    }
    if (corr < CORR || (float)alike < BLOCKS_ALIKE * (float)full) {
        return PAIR_LOOK_NO;
    }
    // Two copies of one picture, or of one that is its own mirror image
    if ((float)apart < BLOCKS_APART * (float)full) {
        return PAIR_LOOK_UNSURE;
    }
    float flip[HALF_MAX], xx, yy;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < cw; x++) flip[y * cw + x] = above ? q[(h - 1 - y) * cw + x] : q[y * cw + cw - 1 - x];
    }
    return corrLined(p, flip, cw, h, above, &xx, &yy) > corr - MIRROR ? PAIR_LOOK_UNSURE : PAIR_LOOK_YES;
}

int pairWatchDue(const PairWatch* w, int64_t now) {
    return !w->quiet && now >= w->nextNs;
}

int pairWatchLook(PairWatch* w, int64_t now, const unsigned char* rgba) {
    enum { G = PAIR_LOOK_GRID, H = G / 2 };
    float luma[G * G], left[G * H], right[G * H];
    float off = 0.0f;
    for (int i = 0; i < G * G; i++) {
        const unsigned char* c = rgba + i * 4;
        luma[i] = (float)(c[0] + 2 * c[1] + c[2]) * 0.25f;
        off += fabsf(luma[i] - w->last[i]);
    }
    for (int y = 0; y < G; y++) {
        memcpy(left + y * H, luma + y * G, sizeof(float) * H);
        memcpy(right + y * H, luma + y * G + H, sizeof(float) * H);
    }
    int sbs = pairLookHalves(left, right, H, G, 0);
    int tb = pairLookHalves(luma, luma + G * H, G, H, 1);
    // Both: a wall of one picture, which is neither
    int kind = sbs == tb ? 0 : sbs == PAIR_LOOK_YES ? STEREO_SOURCE_SBS : tb == PAIR_LOOK_YES ? STEREO_SOURCE_TB : 0;
    int soon = 0;
    if (kind && (kind != w->kind || off > MOVED * (float)(G * G))) {
        w->run = kind == w->kind ? w->run + 1 : 1;
        w->kind = kind;
        memcpy(w->last, luma, sizeof(luma));
        soon = 1;
    }
    else if (w->kind && (w->kind == STEREO_SOURCE_SBS ? sbs : tb) == PAIR_LOOK_NO) {
        w->kind = w->run = 0;
    }
    w->looks++;
    w->nextNs = now + (soon || w->looks < PAIR_LOOK_FIRST ? PAIR_LOOK_SOON_NS : PAIR_LOOK_LATER_NS);
    if (w->run < PAIR_LOOK_AGREE) {
        return 0;
    }
    w->quiet = 1;
    return w->kind;
}

int pairLooksFull(int source, int frameW, int frameH) {
    // Side by side at 32:9 (sbsSplitsWidePicture's line) or over each other in a frame no wider than it is tall
    return source == STEREO_SOURCE_SBS ? sbsSplitsWidePicture(source, 1, frameW, frameH)
         : source == STEREO_SOURCE_TB && frameW <= frameH;
}
