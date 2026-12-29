// The stream's resolution against the screen it is on (xr_fitres.c, native lane detect-160): a headset with 24 pixels
// a degree (2640 over 110 degrees, as a Frame's eye image), screens near and far, bent, cropped, zoomed, split and in
// a pair, and the sizes the Settings page has.
#include <string.h>

#include "check.h"
#include "xr_fitres.h"
#include "xr_layout.h"

#define RAD (3.14159265f / 180.0f)

static const FitSize WIDE[] = { { 640, 360 }, { 854, 480 }, { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 } };
static const FitSize ALL[] = {
    { 640, 360 }, { 854, 480 }, { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 1024, 768 }, { 1600, 1200 },
    { 2560, 1080 }, { 3440, 1440 }, { 3840, 1600 }, { 3840, 1080 },
};
#define N(a) (int)(sizeof(a) / sizeof(a[0]))

static const Vec3 EYE = { 0, 0, 0 };

static SplitPlace screen(float distance, float width, float aspect, float radius) {
    SplitPlace s;
    memset(&s, 0, sizeof(s));
    s.pose.orientation.w = 1.0f;
    s.pose.position.z = -distance;
    s.width = width;
    s.height = width * aspect;
    s.radius = radius;
    return s;
}

// The ratio of a stream of w x h with only part of it on the screen
static float ratioOf(const SplitPlace* s, float w, float h, float partW, float partH, float pxDeg) {
    return sqrtf(w * partW * h * partH) / fitShown(EYE, s, pxDeg, pxDeg);
}

static void shown(void) {
    float pxDeg = fitPxPerDeg(2640, -55.0f * RAD, 55.0f * RAD);
    CHECK_NEAR(pxDeg, 24.0, 1e-3);
    CHECK_NEAR(fitPxPerDeg(2640, -50.0f * RAD, 60.0f * RAD), 24.0, 1e-3);   // an eye's own, not even
    CHECK(fitPxPerDeg(0, -1.0f, 1.0f) == 0.0f && fitPxPerDeg(2640, 0.0f, 0.0f) == 0.0f);
    // 3 m wide at 3 m: 53.13 degrees across, 31.42 down
    SplitPlace s = screen(3.0f, 3.0f, 9.0f / 16.0f, 0.0f);
    CHECK_NEAR(fitShown(EYE, &s, 24.0f, 24.0f), 24.0 * sqrt(53.130 * 31.417), 0.5);
    // Nearer, larger, and off to one side smaller
    SplitPlace nearer = screen(1.5f, 3.0f, 9.0f / 16.0f, 0.0f), aside = s;
    CHECK(fitShown(EYE, &nearer, 24.0f, 24.0f) > 1.6f * fitShown(EYE, &s, 24.0f, 24.0f));
    aside.pose.position.x = 3.0f;
    CHECK(fitShown(EYE, &aside, 24.0f, 24.0f) < 0.8f * fitShown(EYE, &s, 24.0f, 24.0f));
    // Bent round the viewer the width is an arc: 3 m of a 3 m circle is a radian
    SplitPlace bent = screen(3.0f, 3.0f, 9.0f / 16.0f, 3.0f);
    CHECK_NEAR(fitShown(EYE, &bent, 24.0f, 24.0f), 24.0 * sqrt(57.296 * 31.417), 0.5);
    SplitPlace none = screen(3.0f, 0.0f, 1.0f, 0.0f);
    CHECK(fitShown(EYE, &none, 24.0f, 24.0f) == 0.0f && fitShown(EYE, &s, 0.0f, 24.0f) == 0.0f);
}

// What is said for a 16:9 stream of w x h at one screen; the size it names in *pick
static FitVerdict said(const SplitPlace* s, int w, int h, float partW, float partH, FitSize* pick) {
    float r = ratioOf(s, (float)w, (float)h, partW, partH, 24.0f);
    FitVerdict v = fitJudge(r, FIT_OK);
    int i = fitPick(v, r, w, h, ALL, N(ALL));
    *pick = i >= 0 ? ALL[i] : (FitSize){ 0, 0 };
    return i >= 0 ? v : FIT_OK;
}

static void screens(void) {
    FitSize p;
    // The screen as it comes, 3 m at 3 m: 1080p and 1440p are left alone, 4K is far more than it shows
    SplitPlace s = screen(3.0f, 3.0f, 9.0f / 16.0f, 0.0f);
    CHECK(said(&s, 1920, 1080, 1, 1, &p) == FIT_OK && said(&s, 2560, 1440, 1, 1, &p) == FIT_OK);
    CHECK(said(&s, 1280, 720, 1, 1, &p) == FIT_OK);
    CHECK(said(&s, 3840, 2160, 1, 1, &p) == FIT_MORE && p.w == 2560 && p.h == 1440);
    CHECK(said(&s, 640, 360, 1, 1, &p) == FIT_FEWER && p.w == 1280);
    // As large as it goes: 720p is too little, 4K is not too much
    SplitPlace wall = screen(3.0f, 8.0f, 9.0f / 16.0f, 0.0f);
    CHECK(said(&wall, 1280, 720, 1, 1, &p) == FIT_FEWER && p.w == 2560);
    CHECK(said(&wall, 1920, 1080, 1, 1, &p) == FIT_OK && said(&wall, 3840, 2160, 1, 1, &p) == FIT_OK);
    // A small one: 1440p is more than it needs
    SplitPlace desk = screen(3.0f, 1.2f, 9.0f / 16.0f, 0.0f);
    CHECK(said(&desk, 2560, 1440, 1, 1, &p) == FIT_MORE && p.w == 1280);
    // Zoomed in to a quarter of the picture 4K is not too much any more, and at 4x not 1440p's quarter enough
    CHECK(said(&s, 3840, 2160, 0.5f, 0.5f, &p) == FIT_OK);
    CHECK(said(&s, 2560, 1440, 0.25f, 0.25f, &p) == FIT_FEWER && p.w == 3840);
    // Cropped to its middle half the screen has half the pixels, whatever its size
    CHECK(said(&desk, 2560, 1440, 0.5f, 0.5f, &p) == FIT_OK);
    // A half size side by side pair has half the pixels across for an eye, a full size one a picture each
    CHECK(said(&s, 3840, 2160, 0.5f, 1, &p) == FIT_OK);
    CHECK(said(&wall, 1280, 720, 0.5f, 1, &p) == FIT_FEWER && p.w == 3840);
    SplitPlace full = screen(3.0f, 3.0f, 9.0f / 16.0f, 0.0f);
    CHECK(said(&full, 3840, 1080, 0.5f, 1, &p) == FIT_OK);
    // A 21:9 stream gets a 21:9 size, and one in no shape the page has gets none
    SplitPlace ultra = screen(3.0f, 1.6f, 9.0f / 21.0f, 0.0f);
    CHECK(said(&ultra, 3840, 1600, 1, 1, &p) == FIT_MORE && p.w == 2560 && p.h == 1080);
    CHECK(said(&desk, 2160, 3840, 1, 1, &p) == FIT_OK && p.w == 0);
    // Split in three, each of the screens has a third of the width
    SplitPlace third = screen(3.0f, 2.0f, 27.0f / 32.0f, 0.0f);
    CHECK(said(&third, 3840, 1080, 1.0f / 3.0f, 1, &p) == FIT_OK);
}

static void picks(void) {
    // The largest there is when none is enough, nothing when that is what it streams or hardly another
    CHECK(fitPick(FIT_FEWER, 0.2f, 1280, 720, WIDE, N(WIDE)) == 5);
    CHECK(fitPick(FIT_FEWER, 0.2f, 1280, 720, WIDE, 5) == 4);   // (the decoder's or H.264's limit leaves the last out)
    CHECK(fitPick(FIT_FEWER, 0.2f, 3840, 2160, WIDE, N(WIDE)) == -1);
    CHECK(fitPick(FIT_MORE, 9.0f, 640, 360, WIDE, N(WIDE)) == -1);
    CHECK(fitPick(FIT_MORE, 2.6f, 2560, 1440, WIDE, N(WIDE)) == 3);
    CHECK(fitPick(FIT_MORE, 2.6f, 2048, 1152, WIDE, 3) == -1);   // no smaller one with enough
    CHECK(fitPick(FIT_OK, 1.0f, 1920, 1080, WIDE, N(WIDE)) == -1);
    CHECK(fitPick(FIT_MORE, 3.0f, 0, 0, WIDE, N(WIDE)) == -1 && fitPick(FIT_MORE, 3.0f, 1920, 1080, WIDE, 0) == -1);
    // Whatever is said is not said again, or the other way round, once it is done
    for (int i = 0; i < N(WIDE); i++) {
        for (float r = 0.05f; r < 12.0f; r *= 1.07f) {
            FitVerdict v = fitJudge(r, FIT_OK);
            int k = fitPick(v, r, WIDE[i].w, WIDE[i].h, WIDE, N(WIDE));
            if (k < 0) continue;
            float then = r * (float)WIDE[k].w / (float)WIDE[i].w;
            CHECK(v == FIT_MORE ? WIDE[k].w < WIDE[i].w : WIDE[k].w > WIDE[i].w);
            CHECK(fitJudge(then * 0.999f, FIT_OK) == FIT_OK || (v == FIT_MORE && fitPick(FIT_MORE, then * 0.999f, WIDE[k].w, WIDE[k].h, WIDE, N(WIDE)) < 0)
                  || (v == FIT_FEWER && k == N(WIDE) - 1));
        }
    }
    // A verdict holds past the line it came at, and an unknown ratio has none
    CHECK(fitJudge(2.4f, FIT_OK) == FIT_OK && fitJudge(2.4f, FIT_MORE) == FIT_MORE && fitJudge(2.2f, FIT_MORE) == FIT_OK);
    CHECK(fitJudge(0.7f, FIT_OK) == FIT_OK && fitJudge(0.7f, FIT_FEWER) == FIT_FEWER && fitJudge(0.8f, FIT_FEWER) == FIT_OK);
    CHECK(fitJudge(0.0f, FIT_MORE) == FIT_OK && fitJudge(NAN, FIT_FEWER) == FIT_OK);
}

static void words(void) {
    char line[160];
    fitStatsLine(FIT_MORE, "1440p", 2560, 1440, line, sizeof(line));
    CHECK(!strcmp(line, "At this screen size, 1440p (2560x1440) is enough"));
    fitStatsLine(FIT_FEWER, "4K", 3840, 2160, line, sizeof(line));
    CHECK(!strcmp(line, "At this screen size, 4K (3840x2160) would be sharper"));
    fitStatsLine(FIT_OK, "1440p", 2560, 1440, line, sizeof(line));
    CHECK(line[0] == '\0');
    fitAdvice(FIT_MORE, "1440p", 2560, 1440, line, sizeof(line));
    CHECK(!strcmp(line, "The stream has more pixels than this screen size shows. 1440p (2560x1440) is enough."));
    fitAdvice(FIT_FEWER, "1440p", 2560, 1440, line, sizeof(line));
    CHECK(!strcmp(line, "The stream has too few pixels for this screen size. 1440p (2560x1440) would be sharper."));
    fitAdvice(FIT_OK, "", 0, 0, line, sizeof(line));
    CHECK(line[0] == '\0');
}

int main(void) {
    shown();
    screens();
    picks();
    words();
    return checksDone("fitres");
}
