// Anthy on a thread of its own. See xr_kanaconv.h. GPLv3.
#include "xr_kanaconv.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// anthy.h's, which is not here to include
#define ANTHY_LIB "libanthy.so.0"
#define ANTHY_UTF8 2
#define ANTHY_RECONVERT_DISABLE 1
typedef struct { int segments; } AnthyConvStat;
typedef struct { int candidates, len; } AnthySegmentStat;

typedef struct {
    void* context;
    int (*init)(void);
    void (*confOverride)(const char*, const char*);
    int (*setPersonality)(const char*);
    void* (*createContext)(void);
    void (*releaseContext)(void*);
    int (*setEncoding)(void*, int);
    int (*setReconversion)(void*, int);
    int (*setString)(void*, const char*);
    void (*resize)(void*, int, int);
    int (*getStat)(void*, AnthyConvStat*);
    int (*getSegmentStat)(void*, int, AnthySegmentStat*);
    int (*getSegment)(void*, int, int, char*, int);
} Anthy;

struct KanaConv {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    // Under the lock
    int state, stop, asked, answered;
    KanaAsk ask;
    KanaResult result;
    // The frame loop's
    int seen;
    // The thread's; why is written before the state says anything but loading
    char lib[256], home[512], why[320];
    KanaAsk work;
    KanaResult made;
};

static int load(KanaConv* c, Anthy* a) {
    memset(a, 0, sizeof(*a));
    // Never closed: its state is the process's, and what it allocated is not all given back
    void* lib = dlopen(c->lib, RTLD_NOW | RTLD_LOCAL);
    if (lib == NULL) {
        snprintf(c->why, sizeof(c->why), "no %s", c->lib);
        return 0;
    }
    struct { void** to; const char* name; } calls[] = {
        { (void**)&a->init, "anthy_init" },
        { (void**)&a->confOverride, "anthy_conf_override" },
        { (void**)&a->setPersonality, "anthy_set_personality" },
        { (void**)&a->createContext, "anthy_create_context" },
        { (void**)&a->releaseContext, "anthy_release_context" },
        { (void**)&a->setEncoding, "anthy_context_set_encoding" },
        { (void**)&a->setReconversion, "anthy_set_reconversion_mode" },
        { (void**)&a->setString, "anthy_set_string" },
        { (void**)&a->resize, "anthy_resize_segment" },
        { (void**)&a->getStat, "anthy_get_stat" },
        { (void**)&a->getSegmentStat, "anthy_get_segment_stat" },
        { (void**)&a->getSegment, "anthy_get_segment" },
    };
    for (size_t i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
        *calls[i].to = dlsym(lib, calls[i].name);
        if (*calls[i].to == NULL) {
            snprintf(c->why, sizeof(c->why), "%s has no %s", c->lib, calls[i].name);
            return 0;
        }
    }
    // Before the first context, the only time a personality can be chosen
    int learned = 0;
    if (c->home[0] != '\0') {
        char dir[sizeof(c->home) + 8];
        struct stat st;
        snprintf(dir, sizeof(dir), "%s/.anthy", c->home);
        learned = stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
        a->confOverride("HOME", c->home);
    }
    if (a->init() != 0) {
        snprintf(c->why, sizeof(c->why), "%s did not start (its dictionary)", c->lib);
        return 0;
    }
    if (!learned) {
        a->setPersonality("");
    }
    a->context = a->createContext();
    if (a->context == NULL || a->setEncoding(a->context, ANTHY_UTF8) != ANTHY_UTF8) {
        snprintf(c->why, sizeof(c->why), "%s has no UTF-8", c->lib);
        return 0;
    }
    // Typed katakana stays as it is; else Anthy would read it back into hiragana first
    a->setReconversion(a->context, ANTHY_RECONVERT_DISABLE);
    snprintf(c->why, sizeof(c->why), "%s%s", c->lib, learned ? ", with what the system's keyboard learned" : "");
    return 1;
}

static void put(char* out, int* n, int cp) {
    if (cp < 0x80) {
        out[(*n)++] = (char)cp;
        return;
    }
    if (cp < 0x800) {
        out[(*n)++] = (char)(0xC0 | cp >> 6);
    }
    else {
        out[(*n)++] = (char)(0xE0 | cp >> 12);
        out[(*n)++] = (char)(0x80 | (cp >> 6 & 0x3F));
    }
    out[(*n)++] = (char)(0x80 | (cp & 0x3F));
}

static int segmentLen(const Anthy* a, int seg, int* candidates) {
    AnthySegmentStat st = { 0, 0 };
    if (a->getSegmentStat(a->context, seg, &st) != 0) {
        return 0;
    }
    *candidates = st.candidates;
    return st.len;
}

static int segmentCount(const Anthy* a) {
    AnthyConvStat st = { 0 };
    return a->getStat(a->context, &st) == 0 ? st.segments : 0;
}

static void convert(const Anthy* a, const KanaAsk* q, KanaResult* r) {
    char text[3 * KANA_MAX + 1];
    int n = 0, count;
    kanaResultInit(r, q->id);
    for (int i = 0; i < q->len; i++) {
        put(text, &n, q->cp[i]);
    }
    text[n] = '\0';
    if (a->setString(a->context, text) != 0) {
        return;
    }
    // The lengths asked for, from the left: each cut moves only what is after it
    for (int s = 0; s < q->cuts && s < segmentCount(a); s++) {
        int by = q->cut[s] - segmentLen(a, s, &count);
        if (by != 0) {
            a->resize(a->context, s, by);
        }
    }
    int segs = segmentCount(a), at = 0;
    for (int s = 0; s < segs && s < KANA_MAX; s++) {
        count = 0;
        int len = segmentLen(a, s, &count);
        if (len <= 0 || at + len > q->len) {
            kanaResultInit(r, q->id);   // not what was asked about
            return;
        }
        kanaResultSeg(r, len);
        // The kana itself and as katakana are always there, last. A candidate too
        // long for this is left out
        char typed[3 * KANA_MAX + 1], kata[3 * KANA_MAX + 1], cand[256];
        int tn = 0, kn = 0;
        for (int i = at; i < at + len; i++) {
            put(typed, &tn, q->cp[i]);
            put(kata, &kn, kanaKatakana(q->cp[i]));
        }
        typed[tn] = kata[kn] = '\0';
        for (int i = 0; i < count && r->seg[s].count < KANA_CANDS_PER_SEG - 2; i++) {
            if (a->getSegment(a->context, s, i, cand, sizeof(cand)) > 0) {
                kanaResultAdd(r, cand);
            }
        }
        kanaResultAdd(r, typed);
        kanaResultAdd(r, kata);
        at += len;
    }
}

static void* worker(void* user) {
    KanaConv* c = user;
    Anthy a;
    int ok = load(c, &a);
    pthread_mutex_lock(&c->lock);
    c->state = ok ? KANACONV_READY : KANACONV_NONE;
    while (ok && !c->stop) {
        if (!c->asked) {
            pthread_cond_wait(&c->wake, &c->lock);
            continue;
        }
        c->work = c->ask;
        c->asked = 0;
        pthread_mutex_unlock(&c->lock);
        convert(&a, &c->work, &c->made);
        pthread_mutex_lock(&c->lock);
        c->result = c->made;
        c->answered = 1;
    }
    pthread_mutex_unlock(&c->lock);
    if (a.context != NULL) {
        a.releaseContext(a.context);
    }
    return NULL;
}

KanaConv* kanaConvStart(const char* lib, const char* home) {
    KanaConv* c = calloc(1, sizeof(*c));
    if (c == NULL) {
        return NULL;
    }
    if (home == NULL) {
        home = getenv("HOME");
    }
    snprintf(c->lib, sizeof(c->lib), "%s", lib != NULL ? lib : ANTHY_LIB);
    snprintf(c->home, sizeof(c->home), "%s", home != NULL ? home : "");
    pthread_mutex_init(&c->lock, NULL);
    pthread_cond_init(&c->wake, NULL);
    if (pthread_create(&c->thread, NULL, worker, c) != 0) {
        pthread_cond_destroy(&c->wake);
        pthread_mutex_destroy(&c->lock);
        free(c);
        return NULL;
    }
    return c;
}

int kanaConvState(KanaConv* c) {
    if (c->seen == KANACONV_LOADING && pthread_mutex_trylock(&c->lock) == 0) {
        c->seen = c->state;
        pthread_mutex_unlock(&c->lock);
    }
    return c->seen;
}

int kanaConvAsk(KanaConv* c, const KanaAsk* a) {
    if (pthread_mutex_trylock(&c->lock) != 0) {
        return 0;
    }
    c->ask = *a;
    c->asked = 1;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    return 1;
}

int kanaConvPoll(KanaConv* c, KanaResult* r) {
    if (pthread_mutex_trylock(&c->lock) != 0) {
        return 0;
    }
    int got = c->answered;
    if (got) {
        *r = c->result;
        c->answered = 0;
    }
    pthread_mutex_unlock(&c->lock);
    return got;
}

const char* kanaConvWhy(const KanaConv* c) { return c->why; }

void kanaConvStop(KanaConv* c) {
    if (c == NULL) {
        return;
    }
    pthread_mutex_lock(&c->lock);
    c->stop = 1;
    pthread_cond_signal(&c->wake);
    pthread_mutex_unlock(&c->lock);
    pthread_join(c->thread, NULL);
    pthread_cond_destroy(&c->wake);
    pthread_mutex_destroy(&c->lock);
    memset(c, 0, sizeof(*c));   // what was typed
    free(c);
}
