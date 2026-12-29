// The pair detector (xr_pairlook.c, native lane detect-160) on what a PC really sends: 2D pictures that have much the
// same in both halves, and pairs. Each scene is a function of the frame's uv, taken into the 32x32 copy the way
// shaders/ambi.frag takes it: 4x4 taps a cell, eight bits a channel.
#include <stdint.h>
#include <string.h>

#include "check.h"
#include "xr_pairlook.h"
#include "xr_shared.h"

#define G PAIR_LOOK_GRID

static uint32_t mixed(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    return h ^ (h >> 16);
}

static float cell(int x, int y, int seed) {
    return (float)(mixed((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)seed * 83492791u) & 0xffff) / 65535.0f;
}

static float noise(float x, float y, int seed) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - (float)x0, fy = y - (float)y0;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float a = cell(x0, y0, seed) * (1.0f - fx) + cell(x0 + 1, y0, seed) * fx;
    float b = cell(x0, y0 + 1, seed) * (1.0f - fx) + cell(x0 + 1, y0 + 1, seed) * fx;
    return a * (1.0f - fy) + b * fy;
}

// A game or a film: a light sky over a dark ground, hills, and six things in front that move with t. eye -1 or 1 is
// one eye of a pair, apart the most it moves things by, in shares of the picture's width; 0 a 2D picture.
static float shot(float u, float v, float t, int seed, float eye, float apart) {
    for (int i = 5; i >= 0; i--) {
        float near = cell(i, 1, seed);
        float cx = 0.1f + 0.8f * cell(i, 2, seed) + 0.12f * sinf(t * (0.4f + cell(i, 3, seed)) + (float)i);
        float cy = 0.25f + 0.6f * cell(i, 4, seed), rx = 0.05f + 0.1f * cell(i, 5, seed), ry = 0.1f + 0.15f * cell(i, 6, seed);
        float dx = (u - eye * 0.5f * apart * near - cx) / rx, dy = (v - cy) / ry;
        if (dx * dx + dy * dy < 1.0f) {
            return 40.0f + 170.0f * cell(i, 7, seed) + 30.0f * noise(dx * 2.0f, dy * 2.0f, seed + i);
        }
    }
    float x = u + eye * 0.25f * apart + 0.05f * t;
    float hill = 0.45f + 0.2f * noise(x * 5.0f, 0.0f, seed + 9);
    return v < hill ? 200.0f - 60.0f * v + 40.0f * noise(x * 6.0f, v * 6.0f, seed + 10)
                    : 90.0f - 50.0f * v + 90.0f * noise(x * 9.0f, v * 9.0f, seed + 11);
}

// A window of text: lines of words, each line its own length
static float window(float x, float y, int seed) {
    int line = (int)(y * 40.0f), at = (int)(x * 60.0f);
    int inked = (y * 40.0f - (float)line) < 0.6f && (float)at < 8.0f + 48.0f * cell(line, 0, seed) && cell(line, 1, seed) > 0.2f;
    return inked && cell(at, line, seed + 1) > 0.3f ? 190.0f : 30.0f;
}

static float taskbar(float u, float v) {
    return v > 0.965f ? (u > 0.15f && u < 0.35f && (int)(u * 120.0f) % 3 ? 180.0f : 20.0f) : -1.0f;
}

enum {
    // 2D pictures
    GAME, FILM_BARS, WIDE_DESKTOP, SPLIT_SIDE, SPLIT_OVER, TWO_WINDOWS, TILES,
    // two copies, or nearly nothing
    COPIES, COPIES_OVER, MIRRORED, MIRRORED_OVER, SAME_WINDOWS, SAME_WINDOWS_TITLED, EMPTY_DESKTOP, DARK,
    // pairs
    PAIR_SBS, PAIR_TB, PAIR_SBS_BARS, PAIR_TB_BARS, PAIR_SBS_HUD, PAIR_SBS_STRONG, PAIR_SBS_SWAPPED, SCENES
};
#define FIRST_COPY COPIES
#define FIRST_PAIR PAIR_SBS

static const char* const NAMES[SCENES] = {
    "a game", "a film with black bars", "a 32:9 desktop", "two players side by side", "two players over each other",
    "two different windows", "six pictures in a grid", "a desktop twice", "a desktop twice, over each other",
    "a desktop and its mirror image", "the same over each other", "one window twice", "one window twice, one title lit",
    "an almost empty desktop", "a dark scene", "side by side", "top-bottom", "side by side, a film with bars",
    "top-bottom, a film with bars", "side by side with the game's own signs", "side by side, strong",
    "side by side, right eye first",
};

static float bars(float v) { return v < 0.12f || v > 0.88f; }

static float hud(float u, float v) {
    return (u > 0.05f && u < 0.22f && v > 0.05f && v < 0.12f) || (u > 0.78f && u < 0.95f && v > 0.82f && v < 0.93f) ? 235.0f : -1.0f;
}

static float scene(int which, float u, float v, float t, int seed) {
    int right = u >= 0.5f, low = v >= 0.5f;
    float hu = right ? u * 2.0f - 1.0f : u * 2.0f, hv = low ? v * 2.0f - 1.0f : v * 2.0f;
    float bar;
    switch (which) {
        case GAME: return shot(u, v, t, seed, 0.0f, 0.0f);
        case FILM_BARS: return bars(v) ? 0.0f : shot(u, (v - 0.12f) / 0.76f, t, seed, 0.0f, 0.0f);
        case WIDE_DESKTOP:
            if ((bar = taskbar(u, v)) >= 0.0f) return bar;
            if (u > 0.08f && u < 0.4f && v > 0.1f && v < 0.8f) return window((u - 0.08f) / 0.32f, (v - 0.1f) / 0.7f, seed + (int)t);
            if (u > 0.55f && u < 0.95f && v > 0.05f && v < 0.9f) return shot((u - 0.55f) / 0.4f, (v - 0.05f) / 0.85f, t, seed + 3, 0.0f, 0.0f);
            return shot(u * 2.0f, v, 0.0f, seed, 0.0f, 0.0f);
        // The same place seen from two spots, the same signs and the same car in the middle of each
        case SPLIT_SIDE:
            if ((bar = hud(hu, v)) >= 0.0f) return bar;
            if (fabsf(hu - 0.5f) < 0.12f && v > 0.6f && v < 0.8f) return right ? 60.0f : 120.0f;
            return shot(hu * 0.6f + (right ? 0.35f : 0.0f), v, t * (right ? 1.0f : 1.3f), seed, 0.0f, 0.0f);
        case SPLIT_OVER:
            if ((bar = hud(u, hv)) >= 0.0f) return bar;
            if (fabsf(u - 0.5f) < 0.06f && hv > 0.6f && hv < 0.9f) return low ? 60.0f : 120.0f;
            return shot(u * 0.6f + (low ? 0.35f : 0.0f), hv, t * (low ? 1.0f : 1.3f), seed, 0.0f, 0.0f);
        case TWO_WINDOWS:
            if ((bar = taskbar(u, v)) >= 0.0f) return bar;
            return v < 0.04f ? 70.0f : window(hu, v, seed + right * 50);
        case TILES: {
            int col = (int)(u * 3.0f), row = low;
            float x = (u * 3.0f - (float)col) * 1.1f - 0.05f, y = hv * 1.1f - 0.05f;
            return x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f ? 25.0f : shot(x, y, t, seed + col + row * 3, 0.0f, 0.0f);
        }
        case COPIES: return (bar = taskbar(hu, v)) >= 0.0f ? bar : shot(hu, v, t, seed, 0.0f, 0.0f);
        case COPIES_OVER: return (bar = taskbar(u, hv)) >= 0.0f ? bar : shot(u, hv, t, seed, 0.0f, 0.0f);
        case MIRRORED: return shot(right ? 1.0f - hu : hu, v, t, seed, 0.0f, 0.0f);
        case MIRRORED_OVER: return shot(u, low ? 1.0f - hv : hv, t, seed, 0.0f, 0.0f);
        case SAME_WINDOWS:
        case SAME_WINDOWS_TITLED:
            if ((bar = taskbar(u, v)) >= 0.0f) return bar;
            return v < 0.04f ? (which == SAME_WINDOWS_TITLED && right ? 110.0f : 70.0f) : window(hu, v, seed + (int)t);
        case EMPTY_DESKTOP:
            if ((bar = taskbar(u, v)) >= 0.0f) return bar;
            return u < 0.03f && v < 0.4f && (int)(v * 20.0f) % 2 ? 200.0f : 30.0f + 25.0f * v;
        case DARK: return 6.0f + 4.0f * noise(u * 8.0f, v * 8.0f + t, seed);
        case PAIR_SBS: return shot(hu, v, t, seed, right ? 1.0f : -1.0f, 0.03f);
        case PAIR_SBS_STRONG: return shot(hu, v, t, seed, right ? 1.0f : -1.0f, 0.045f);
        case PAIR_SBS_SWAPPED: return shot(hu, v, t, seed, right ? -1.0f : 1.0f, 0.03f);
        case PAIR_TB: return shot(u, hv, t, seed, low ? 1.0f : -1.0f, 0.03f);
        case PAIR_SBS_BARS: return bars(v) ? 0.0f : shot(hu, (v - 0.12f) / 0.76f, t, seed, right ? 1.0f : -1.0f, 0.03f);
        case PAIR_TB_BARS: return bars(hv) ? 0.0f : shot(u, (hv - 0.12f) / 0.76f, t, seed, low ? 1.0f : -1.0f, 0.03f);
        case PAIR_SBS_HUD: return (bar = hud(hu, v)) >= 0.0f ? bar : shot(hu, v, t, seed, right ? 1.0f : -1.0f, 0.03f);
    }
    return 0.0f;
}

// The copy of a frame, with the codec's own noise in it
static void copyOf(int which, float t, int seed, unsigned char* rgba) {
    for (int y = 0; y < G; y++) {
        for (int x = 0; x < G; x++) {
            float sum = 0.0f;
            for (int i = 0; i < 16; i++) {
                float u = ((float)x + ((float)(i % 4) + 0.5f) * 0.25f) / G, v = ((float)y + ((float)(i / 4) + 0.5f) * 0.25f) / G;
                sum += scene(which, u, v, t, seed);
            }
            float n = sum / 16.0f + 1.0f * (cell(x, y, (int)(t * 7.0f) + 1000) - 0.5f);
            unsigned char c = (unsigned char)(n < 0.0f ? 0.0f : n > 255.0f ? 255.0f : n + 0.5f);
            unsigned char* p = rgba + (y * G + x) * 4;
            p[0] = p[1] = p[2] = c;
            p[3] = 255;
        }
    }
}

static int64_t clock_;

// A stream of one scene for some looks from t on, step seconds of it between two; what it said
static int stream(PairWatch* w, int which, int seed, int looks, float t, float step) {
    unsigned char rgba[G * G * 4];
    int said = 0;
    for (int i = 0; i < looks; i++) {
        clock_ = w->nextNs > clock_ ? w->nextNs : clock_;
        if (!pairWatchDue(w, clock_)) {
            break;
        }
        copyOf(which, t + step * (float)i, seed, rgba);
        int s = pairWatchLook(w, clock_, rgba);
        said = s ? s : said;
    }
    return said;
}

static void scenes(void) {
    enum { SEEDS = 10 };
    for (int which = 0; which < SCENES; which++) {
        int said[3] = { 0, 0, 0 };
        for (int seed = 0; seed < SEEDS; seed++) {
            PairWatch w;
            memset(&w, 0, sizeof(w));
            said[stream(&w, which, seed * 100 + 7, 14, 0.0f, 2.0f)]++;
        }
        printf("  %-40s nothing %2d, SBS %2d, top-bottom %2d of %d\n", NAMES[which], said[0], said[1], said[2], SEEDS);
        if (which < FIRST_PAIR) {
            CHECK(said[0] == SEEDS);
        }
        else {
            // A pair missed is only a notice missed, but most are found, and none as the other kind. The strong one
            // has 7 percent of an eye's width between its nearest and its furthest thing, twice what films have.
            int kind = which == PAIR_TB || which == PAIR_TB_BARS ? STEREO_SOURCE_TB : STEREO_SOURCE_SBS;
            CHECK(said[kind] * 10 >= SEEDS * (which == PAIR_SBS_STRONG ? 5 : 9));
            CHECK(said[STEREO_SOURCE_SBS + STEREO_SOURCE_TB - kind] == 0);
        }
    }
}

// One look at each: a 2D picture is never a pair, and what is nearly one is doubted
static void looks(void) {
    int wrong = 0, copies = 0, n = 0;
    for (int which = 0; which < FIRST_PAIR; which++) {
        for (int seed = 0; seed < 15; seed++) {
            unsigned char rgba[G * G * 4];
            copyOf(which, (float)seed * 0.7f, seed * 31 + 5, rgba);
            PairWatch w;
            memset(&w, 0, sizeof(w));
            pairWatchLook(&w, 0, rgba);
            wrong += w.kind != 0;
            n++;
            copies += which >= FIRST_COPY && w.kind != 0;
        }
    }
    printf("  single looks at 2D pictures: %d of %d called a pair, %d of them copies\n", wrong, n, copies);
    CHECK(copies == 0);
    CHECK(wrong * 50 < n);
}

static void watch(void) {
    PairWatch w;
    memset(&w, 0, sizeof(w));
    // Said on the fourth picture, once, two seconds apart
    clock_ = 5;
    CHECK(pairWatchDue(&w, clock_));
    CHECK(stream(&w, PAIR_SBS, 3, PAIR_LOOK_AGREE - 1, 0.0f, 2.0f) == 0 && w.run == PAIR_LOOK_AGREE - 1);
    CHECK(!pairWatchDue(&w, clock_ + PAIR_LOOK_SOON_NS - 1) && pairWatchDue(&w, clock_ + PAIR_LOOK_SOON_NS));
    CHECK(stream(&w, PAIR_SBS, 3, 1, 9.0f, 2.0f) == STEREO_SOURCE_SBS);
    CHECK(w.quiet && !pairWatchDue(&w, INT64_MAX));
    // A pair that stands still (a paused film, or a desktop that only looks like one) is one picture, and after the
    // first few looks it is looked at twice a minute
    memset(&w, 0, sizeof(w));
    CHECK(stream(&w, PAIR_SBS, 3, 40, 1.0f, 0.0f) == 0 && w.run == 1);
    CHECK(w.nextNs == clock_ + PAIR_LOOK_LATER_NS);
    // and going on it is found, two seconds a look again
    int64_t from = clock_;
    CHECK(stream(&w, PAIR_SBS, 3, PAIR_LOOK_AGREE - 1, 3.0f, 2.0f) == STEREO_SOURCE_SBS);
    CHECK(clock_ - from == PAIR_LOOK_LATER_NS + 2 * PAIR_LOOK_SOON_NS);
    // A dark scene in between neither counts nor starts it over; a 2D picture does start it over
    memset(&w, 0, sizeof(w));
    stream(&w, PAIR_TB, 4, 2, 0.0f, 2.0f);
    CHECK(w.kind == STEREO_SOURCE_TB && w.run == 2);
    stream(&w, DARK, 4, 1, 0.0f, 0.0f);
    CHECK(w.run == 2);
    stream(&w, GAME, 4, 1, 0.0f, 0.0f);
    CHECK(w.run == 0 && w.kind == 0);
    // Told to be quiet (the user has picked a source): never due
    w.quiet = 1;
    CHECK(!pairWatchDue(&w, INT64_MAX));
    // An odd size is not looked at
    float few[4] = { 0 };
    CHECK(pairLookHalves(few, few, 2, 2, 0) == PAIR_LOOK_UNSURE);
}

static void sizes(void) {
    CHECK(!pairLooksFull(STEREO_SOURCE_SBS, 1920, 1080) && !pairLooksFull(STEREO_SOURCE_SBS, 3440, 1440));
    CHECK(pairLooksFull(STEREO_SOURCE_SBS, 3840, 1080) && pairLooksFull(STEREO_SOURCE_SBS, 5120, 1440));
    CHECK(!pairLooksFull(STEREO_SOURCE_TB, 1920, 1080) && !pairLooksFull(STEREO_SOURCE_TB, 3840, 1080));
    CHECK(pairLooksFull(STEREO_SOURCE_TB, 1920, 2160) && !pairLooksFull(STEREO_SOURCE_DEPTH, 1920, 2160));
}

int main(void) {
    scenes();
    looks();
    watch();
    sizes();
    return checksDone("pairlook");
}
