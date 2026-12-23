// Moonlight XR Native, tests/keyboard: the conversion's thread (xr_kanaconv.h) with a
// made up library, and with the real one where the build was told of one
// (MLXR_TEST_ANTHY): test_kb_kanaconv LIB HOME real (or learned: with words the
// headset's own keyboard learned, which have to stay as they are). The real one never gets the
// account's own home. GPLv3.
#include <dirent.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "text.h"
#include "xr_kanaconv.h"

static double ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static int settled(KanaConv* c) {
    for (int i = 0; i < 5000 && kanaConvState(c) == KANACONV_LOADING; i++) usleep(1000);
    return kanaConvState(c);
}

static XrKana k;
static KanaConv* conv;
static double worst;

// The frame loop's part, until the answer is in
static void convertNow(void) {
    static KanaResult r;
    for (int i = 0; i < 5000 && k.asked != 0; i++) {
        double t = ms();
        if (k.askNew && kanaConvAsk(conv, &k.ask)) k.askNew = 0;
        int got = kanaConvPoll(conv, &r);
        t = ms() - t;
        if (t > worst) worst = t;
        if (got) kanaAnswer(&k, &r);
        else usleep(500);
    }
    CHECK(k.asked == 0);
}

static void type(const char* s) {
    const char* end = s + strlen(s);
    uint32_t cp;
    while (s < end) {
        s += ui_utf8_decode(s, end, &cp);
        kanaPress(&k, (int)cp, 0);
    }
}

static int commits(const char* want) {
    kanaPress(&k, 13, 0);
    int same = strcmp(k.out, want) == 0;
    if (!same) fprintf(stderr, "\"%s\", not \"%s\"\n", k.out, want);
    kanaTook(&k);
    return same;
}

static int converts(const char* kana, const char* want) {
    type(kana);
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    convertNow();
    return commits(want);
}

// Names, sizes and times of all under a folder
static void listing(const char* dir, char* out, size_t cap) {
    DIR* d = opendir(dir);
    for (struct dirent* e; d != NULL && (e = readdir(d)) != NULL;) {
        char path[1024];
        struct stat st;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0) continue;
        size_t n = strlen(out);
        snprintf(out + n, cap - n, "%s %ld %ld.%ld\n", path, (long)st.st_size, (long)st.st_mtim.tv_sec, st.st_mtim.tv_nsec);
        if (S_ISDIR(st.st_mode)) listing(path, out, cap);
    }
    if (d != NULL) closedir(d);
}

static void fake(const char* lib, const char* home) {
    char log[600], dir[600], text[2048] = "";
    snprintf(log, sizeof(log), "%s/calls", home);
    snprintf(dir, sizeof(dir), "%s/.anthy", home);
    unlink(log);
    rmdir(dir);
    setenv("MLXR_FAKE_ANTHY_LOG", log, 1);
    // No library, and one that will not start
    KanaConv* none = kanaConvStart("/nonexistent/libanthy.so.0", home);
    CHECK(settled(none) == KANACONV_NONE && strstr(kanaConvWhy(none), "no /nonexistent") != NULL);
    kanaConvStop(none);
    none = kanaConvStart("libm.so.6", home);
    CHECK(settled(none) == KANACONV_NONE && strstr(kanaConvWhy(none), "has no anthy_init") != NULL);
    kanaConvStop(none);
    setenv("MLXR_FAKE_ANTHY_BROKEN", "1", 1);
    none = kanaConvStart(lib, home);
    CHECK(settled(none) == KANACONV_NONE);
    kanaConvStop(none);
    unsetenv("MLXR_FAKE_ANTHY_BROKEN");
    kanaConvStop(NULL);

    conv = kanaConvStart(lib, home);
    CHECK(settled(conv) == KANACONV_READY);
    kanaSetConvert(&k, 1);
    CHECK(converts("あいうえお", "<あいう><えお>"));
    type("あいうえお");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    convertNow();
    kanaPress(&k, KANA_CODE_CAND - 1, 0);
    kanaPress(&k, KANA_CODE_SHORTER, 0);
    convertNow();
    CHECK(k.res.segs == 3 && k.res.seg[0].len == 3 && k.res.seg[1].len == 1);
    CHECK(commits("[あいう]<え><お>"));
    // The kana and the katakana are always among them, last
    type("あい");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    convertNow();
    CHECK(k.res.seg[0].count == 4 && strcmp(kanaResultText(&k.res, 0, 2), "あい") == 0
          && strcmp(kanaResultText(&k.res, 0, 3), "アイ") == 0);
    kanaReset(&k);
    // A slow one holds nobody up, and a request over one not begun takes its place
    setenv("MLXR_FAKE_ANTHY_SLOW", "1", 1);
    worst = 0.0;
    type("ああ");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    convertNow();
    CHECK(worst < 100.0 && commits("<ああ>"));
    kanaConvStop(conv);
    unsetenv("MLXR_FAKE_ANTHY_SLOW");
    // It was told where home is, and as there is no ~/.anthy to have no name of its own
    FILE* f = fopen(log, "r");
    CHECK(f != NULL);
    if (f) {
        text[fread(text, 1, sizeof(text) - 1, f)] = '\0';
        fclose(f);
    }
    CHECK(strstr(text, "HOME(") != NULL && strstr(text, "personality()") != NULL && strstr(text, "commit") == NULL);
    // With one, what is there is read: no personality is named
    unlink(log);
    mkdir(dir, 0700);
    conv = kanaConvStart(lib, home);
    CHECK(settled(conv) == KANACONV_READY && strstr(kanaConvWhy(conv), "learned") != NULL);
    kanaConvStop(conv);
    text[0] = '\0';
    f = fopen(log, "r");
    if (f) {
        text[fread(text, 1, sizeof(text) - 1, f)] = '\0';
        fclose(f);
    }
    CHECK(strstr(text, "HOME(") != NULL && strstr(text, "personality") == NULL);
    rmdir(dir);
    unlink(log);
}

static unsigned seed = 1;
static int rnd(int n) { return (int)((seed = seed * 1103515245u + 12345u) >> 16 & 0x7FFF) % n; }

// As the headset's own keyboard leaves it: a conversion committed to the library, by
// another process, for a home of its own
static void learn(const char* lib, const char* home) {
    pid_t child = fork();
    if (child == 0) {
        void* so = dlopen(lib, RTLD_NOW);
        void (*over)(const char*, const char*) = so ? (void (*)(const char*, const char*))dlsym(so, "anthy_conf_override") : NULL;
        int (*init)(void) = so ? (int (*)(void))dlsym(so, "anthy_init") : NULL;
        void* (*make)(void) = so ? (void* (*)(void))dlsym(so, "anthy_create_context") : NULL;
        int (*enc)(void*, int) = so ? (int (*)(void*, int))dlsym(so, "anthy_context_set_encoding") : NULL;
        int (*set)(void*, const char*) = so ? (int (*)(void*, const char*))dlsym(so, "anthy_set_string") : NULL;
        int (*commit)(void*, int, int) = so ? (int (*)(void*, int, int))dlsym(so, "anthy_commit_segment") : NULL;
        if (!over || !init || !make || !enc || !set || !commit) _exit(1);
        over("HOME", home);
        if (init() != 0) _exit(1);
        void* c = make();
        enc(c, 2);
        for (int i = 0; i < 3; i++) {
            set(c, "かんじ");
            commit(c, 0, 1);
        }
        _exit(0);
    }
    int st = -1;
    CHECK(child > 0 && waitpid(child, &st, 0) == child && st == 0);
}

static void real(const char* lib, const char* home) {
    static char before[8192], after[8192];
    listing(home, before, sizeof(before));
    double t = ms();
    conv = kanaConvStart(lib, home);
    CHECK(settled(conv) == KANACONV_READY);
    printf("%s, %.1f ms\n", kanaConvWhy(conv), ms() - t);
    kanaSetConvert(&k, 1);
    t = ms();
    CHECK(converts("きょうはいいてんきですね", "今日はいい天気ですね"));
    printf("first conversion %.1f ms\n", ms() - t);
    CHECK(converts("わたしのなまえ", "私の名前"));
    CHECK(converts("すごいゲームをSteamであそぶ。", "すごいゲームをSteamで遊ぶ。"));
    CHECK(converts("「3にんで？」", "「3人で？」"));
    // Segment by segment, and one made shorter
    type("ここではきものをぬぐ");
    kanaPress(&k, KANA_CODE_CONVERT, 0);
    convertNow();
    int first = k.res.seg[0].len;
    CHECK(k.converted && k.res.segs >= 2 && first >= 2);
    kanaPress(&k, KANA_CODE_SHORTER, 0);
    convertNow();
    CHECK(k.converted && k.res.seg[0].len == first - 1);
    kanaPress(&k, KANA_CODE_LONGER, 0);
    convertNow();
    CHECK(k.res.seg[0].len == first);
    kanaReset(&k);
    // Whatever can be typed, cut any way: it has to live through that, in this process
    static const int MARKS[3] = { KANA_CODE_DAKUTEN, KANA_CODE_HANDAKUTEN, KANA_CODE_SMALL };
    int asked = 0, answered = 0;
    double most = 0.0;
    for (int run = 0; run < 600; run++) {
        int len = 1 + rnd(KANA_MAX);
        for (int i = 0; i < len; i++) {
            KanaView v;
            kanaView(&k, &v);
            v.sheet = rnd(8) ? KANA_HIRA : rnd(KANA_FN);
            int code = kanaKeyCode(&v, rnd(12) ? rnd(KANA_GRID_KEYS) : KANA_KEY_CAND + rnd(10));
            if (code >= 32 && code < KB_CODE_VK) kanaPress(&k, code, 0);
            if (rnd(5) == 0) kanaPress(&k, MARKS[rnd(3)], 0);
        }
        kanaPress(&k, KANA_CODE_CONVERT, 0);
        asked += k.asked != 0;
        t = ms();
        convertNow();
        if (ms() - t > most) most = ms() - t;
        answered += k.converted;
        for (int i = 0; k.converted && i < 3; i++) {
            kanaPress(&k, KANA_CODE_SEG - rnd(4), 0);
            kanaPress(&k, rnd(2) ? KANA_CODE_LONGER : KANA_CODE_SHORTER, 0);
            convertNow();
            kanaPress(&k, KANA_CODE_CAND - rnd(3), 0);
        }
        kanaReset(&k);
    }
    printf("%d of %d random texts converted, the slowest in %.1f ms; the longest poll %.3f ms\n", answered, asked, most, worst);
    CHECK(answered == asked);
    kanaConvStop(conv);
    // The next session in the same process: the library is still loaded, and was started once
    conv = kanaConvStart(lib, home);
    CHECK(settled(conv) == KANACONV_READY);
    if (kanaConvState(conv) != KANACONV_READY) fprintf(stderr, "again: %s\n", kanaConvWhy(conv));
    else CHECK(converts("わたしのなまえ", "私の名前"));
    kanaConvStop(conv);
    listing(home, after, sizeof(after));
    CHECK(strcmp(before, after) == 0);
    if (strcmp(before, after) != 0) fprintf(stderr, "before:\n%safter:\n%s", before, after);
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    mkdir(argv[2], 0700);
    if (argc > 3) {
        char dir[600];
        snprintf(dir, sizeof(dir), "%s/.anthy", argv[2]);
        if (strcmp(argv[3], "learned") == 0) {
            mkdir(dir, 0700);
            learn(argv[1], argv[2]);
        }
        CHECK((access(dir, F_OK) == 0) == (strcmp(argv[3], "learned") == 0));
        real(argv[1], argv[2]);
    }
    else fake(argv[1], argv[2]);
    return checksDone(argc > 3 ? "kb kana conversion, the real library" : "kb kana conversion");
}
