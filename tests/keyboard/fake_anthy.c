// Moonlight XR Native, tests/keyboard: a libanthy.so.0 that is not one, for
// test_kb_kanaconv.c and test_kb_kanainput.c. It cuts a text into threes, and a
// segment's candidates are <segment> and [segment]. With MLXR_FAKE_ANTHY_LOG set it
// writes each call that says where it reads and writes. GPLv3.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// As xr_kanaconv.c has them: a call through a pointer of another type is one -fsanitize=undefined stops at
typedef struct { int segments; } AnthyConvStat;
typedef struct { int candidates, len; } AnthySegmentStat;

struct ctx { char at[128][5]; int n, seg[128], segs; };
static struct ctx the;
static int inits;

static void note(const char* what, const char* with) {
    const char* path = getenv("MLXR_FAKE_ANTHY_LOG");
    FILE* f = path ? fopen(path, "a") : NULL;
    if (f) {
        fprintf(f, "%s(%s)\n", what, with);
        fclose(f);
    }
}

int anthy_init(void) { inits++; return getenv("MLXR_FAKE_ANTHY_BROKEN") ? -1 : 0; }
void anthy_conf_override(const char* var, const char* val) { note(var, val); }
int anthy_set_personality(const char* id) { note("personality", id); return 0; }
void* anthy_create_context(void) { return inits ? &the : NULL; }
void anthy_release_context(void* c) { (void)c; }
int anthy_context_set_encoding(void* c, int e) { (void)c; return e; }
int anthy_set_reconversion_mode(void* c, int m) { (void)c; return m; }

static void cut(struct ctx* c, int from, int at) {
    c->segs = from;
    while (at < c->n) {
        int len = c->n - at < 3 ? c->n - at : 3;
        c->seg[c->segs++] = len;
        at += len;
    }
}

int anthy_set_string(void* p, const char* s) {
    struct ctx* c = p;
    memset(c, 0, sizeof(*c));
    if (getenv("MLXR_FAKE_ANTHY_SLOW")) usleep(300000);
    while (*s && c->n < 128) {
        int len = (*s & 0x80) == 0 ? 1 : (*s & 0xE0) == 0xC0 ? 2 : (*s & 0xF0) == 0xE0 ? 3 : 4;
        memcpy(c->at[c->n++], s, (size_t)len);
        s += len;
    }
    cut(c, 0, 0);
    return 0;
}

void anthy_resize_segment(void* p, int n, int by) {
    struct ctx* c = p;
    int at = 0;
    if (n < 0 || n >= c->segs || c->seg[n] + by < 1) return;
    for (int i = 0; i < n; i++) at += c->seg[i];
    if (at + c->seg[n] + by > c->n) return;
    c->seg[n] += by;
    cut(c, n + 1, at + c->seg[n]);
}

int anthy_get_stat(void* p, AnthyConvStat* st) { st->segments = ((struct ctx*)p)->segs; return 0; }

int anthy_get_segment_stat(void* p, int n, AnthySegmentStat* st) {
    struct ctx* c = p;
    if (n < 0 || n >= c->segs) return -1;
    st->candidates = 2;
    st->len = c->seg[n];
    return 0;
}

int anthy_get_segment(void* p, int s, int cand, char* buf, int cap) {
    struct ctx* c = p;
    char text[600] = "";
    int at = 0;
    if (s < 0 || s >= c->segs || cand < 0 || cand > 1) return -1;
    for (int i = 0; i < s; i++) at += c->seg[i];
    strcat(text, cand ? "[" : "<");
    for (int i = 0; i < c->seg[s]; i++) strcat(text, c->at[at + i]);
    strcat(text, cand ? "]" : ">");
    if ((int)strlen(text) + 1 > cap) return -1;
    strcpy(buf, text);
    return (int)strlen(text);
}

// Never to be called: the words would go to disk
int anthy_commit_segment(void* p, int s, int c) { (void)p; (void)s; (void)c; note("commit", ""); abort(); }
