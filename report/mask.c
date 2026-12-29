// See mask.h. A port of tools/bug-report.sh's masking (its Python table), rule by rule, each written
// as a scan that finds what the regular expression finds, leftmost first, with the same backtracking
// where it matters. GPLv3.
#define _GNU_SOURCE
#include "mask.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    char kind[8];
    char* key;    // the value, lower case
    char* token;  // "<host1>"
} Tok;

struct MlxrMasker {
    char* home;
    char** names;
    int nnames;
    char** users;
    int nusers;
    char** ssids;
    int nssids;
    Tok* toks;
    int ntoks, captoks;
    int oom;
};

// ---- a growing string -------------------------------------------------------------------------

typedef struct {
    char* p;
    size_t n, cap;
    int oom;
} Buf;

static void bput(Buf* b, const char* s, size_t n) {
    if (b->oom) return;
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 256;
        while (c < b->n + n + 1) c *= 2;
        char* q = realloc(b->p, c);
        if (!q) {
            b->oom = 1;
            return;
        }
        b->p = q;
        b->cap = c;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}
static void bputs(Buf* b, const char* s) { bput(b, s, strlen(s)); }
static char* bdone(Buf* b) {
    if (b->oom) {
        free(b->p);
        return NULL;
    }
    if (!b->p) return strdup("");
    return b->p;
}

// ---- characters, the way Python's re sees them -------------------------------------------------

// The code point that starts at s[i] (n bytes long), or the byte itself for a broken sequence
static uint32_t cp_at(const char* s, size_t i, size_t len, int* n) {
    const unsigned char* u = (const unsigned char*)s;
    unsigned c = u[i];
    *n = 1;
    if (c < 0x80) return c;
    int need = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (need == 0) return c;   // a continuation byte where a character should start
    uint32_t cp = c & (0x3Fu >> need);
    for (int k = 1; k <= need; k++) {
        if (i + (size_t)k >= len || (u[i + k] & 0xC0) != 0x80) return c;   // cut short
        cp = (cp << 6) | (u[i + k] & 0x3F);
    }
    *n = need + 1;
    return cp;
}
// The code point that ends just before s[i], or (uint32_t)-1 at the start
static uint32_t cp_before(const char* s, size_t i) {
    if (i == 0) return (uint32_t)-1;
    size_t j = i - 1;
    int back = 0;
    while (j > 0 && back < 3 && ((unsigned char)s[j] & 0xC0) == 0x80) { j--; back++; }
    int n;
    uint32_t cp = cp_at(s, j, i, &n);
    if (j + (size_t)n != i) return (unsigned char)s[i - 1];
    return cp;
}

static int is_space_cp(uint32_t c) {
    if (c == (uint32_t)-1) return 0;
    if (c == ' ' || (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x1F)) return 1;
    return c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 ||
           c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}
// \w: letters and digits of any script and '_'. Outside ASCII: everything but the spaces and the
// punctuation and symbol blocks that turn up in logs.
static int is_word_cp(uint32_t c) {
    if (c == (uint32_t)-1) return 0;
    if (c < 0x80) return isalnum((int)c) || c == '_';
    if (is_space_cp(c)) return 0;
    if (c < 0xC0)   // Latin-1 punctuation; ª ² ³ µ ¹ º ¼ ½ ¾ count as letters or digits
        return c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA || (c >= 0xBC && c <= 0xBE);
    if (c == 0xD7 || c == 0xF7) return 0;
    if (c >= 0x2000 && c <= 0x2BFF) return c >= 0x2070 && c <= 0x209F;   // punctuation, arrows, symbols; super/subscripts
    if (c >= 0x3000 && c <= 0x303F) return c >= 0x3005 && c <= 0x3007;
    if (c >= 0xFE30 && c <= 0xFE4F) return 0;
    if (c >= 0xFF00 && c <= 0xFF0F) return 0;
    if (c >= 0x1F000 && c <= 0x1FAFF) return 0;   // emoji
    if (c >= 0xE000 && c <= 0xF8FF) return 0;     // private use
    return 1;
}
static int word_at(const char* s, size_t i, size_t len) {
    if (i >= len) return 0;
    int n;
    return is_word_cp(cp_at(s, i, len, &n));
}
static int space_at(const char* s, size_t i, size_t len) {
    if (i >= len) return 0;
    int n;
    return is_space_cp(cp_at(s, i, len, &n));
}
static int word_before(const char* s, size_t i) { return is_word_cp(cp_before(s, i)); }
static size_t cplen(const char* s, size_t i, size_t len) {
    int n;
    cp_at(s, i, len, &n);
    return (size_t)n;
}
// \b at i
static int boundary(const char* s, size_t i, size_t len) { return word_before(s, i) != word_at(s, i, len); }
static int is_hex(char c) { return isxdigit((unsigned char)c) != 0; }
static int is_dig(char c) { return c >= '0' && c <= '9'; }
static int is_alnum_ascii(char c) { return isalnum((unsigned char)c) != 0; }
static size_t run_hex(const char* s, size_t i, size_t len) {
    size_t j = i;
    while (j < len && is_hex(s[j])) j++;
    return j - i;
}
static size_t run_dig(const char* s, size_t i, size_t len) {
    size_t j = i;
    while (j < len && is_dig(s[j])) j++;
    return j - i;
}
// a run of \w
static size_t run_word(const char* s, size_t i, size_t len) {
    size_t j = i;
    while (j < len && word_at(s, j, len)) j += cplen(s, j, len);
    return j - i;
}
// a run of \w and the extra ASCII characters given
static size_t run_word_or(const char* s, size_t i, size_t len, const char* extra) {
    size_t j = i;
    while (j < len) {
        if (strchr(extra, s[j]) && s[j]) { j++; continue; }
        if (!word_at(s, j, len)) break;
        j += cplen(s, j, len);
    }
    return j - i;
}
// a run of \S
static size_t run_nonspace(const char* s, size_t i, size_t len) {
    size_t j = i;
    while (j < len && !space_at(s, j, len)) j += cplen(s, j, len);
    return j - i;
}
// a run of characters that are not white space and not one of the ASCII characters in stop
static size_t run_not(const char* s, size_t i, size_t len, const char* stop, int stop_space) {
    size_t j = i;
    while (j < len) {
        if (s[j] && strchr(stop, s[j])) break;
        if (stop_space && space_at(s, j, len)) break;
        j += cplen(s, j, len);
    }
    return j - i;
}
static int starts(const char* s, size_t i, size_t len, const char* lit) {
    size_t n = strlen(lit);
    return i + n <= len && memcmp(s + i, lit, n) == 0;
}
static int istarts(const char* s, size_t i, size_t len, const char* lit) {
    size_t n = strlen(lit);
    return i + n <= len && strncasecmp(s + i, lit, n) == 0;
}
static size_t count_cp(const char* s) {
    size_t n = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++)
        if ((*p & 0xC0) != 0x80) n++;
    return n;
}

// ---- tokens --------------------------------------------------------------------------------------

static char* lower_dup(const char* s, size_t n) {
    char* d = malloc(n + 1);
    if (!d) return NULL;
    for (size_t i = 0; i < n; i++) d[i] = (char)tolower((unsigned char)s[i]);
    d[n] = 0;
    return d;
}

// tok(kind, value, label) of the script: one token per (kind, value in lower case), numbered per kind
static const char* tok(MlxrMasker* m, const char* kind, const char* value, size_t n, const char* label) {
    char* key = lower_dup(value, n);
    if (!key) { m->oom = 1; return "<x>"; }
    int same = 0;
    for (int i = 0; i < m->ntoks; i++) {
        if (strcmp(m->toks[i].kind, kind) != 0) continue;
        if (strcmp(m->toks[i].key, key) == 0) { free(key); return m->toks[i].token; }
        same++;
    }
    if (m->ntoks == m->captoks) {
        int c = m->captoks ? m->captoks * 2 : 32;
        Tok* t = realloc(m->toks, (size_t)c * sizeof(Tok));
        if (!t) { free(key); m->oom = 1; return "<x>"; }
        m->toks = t;
        m->captoks = c;
    }
    char buf[96];
    snprintf(buf, sizeof buf, "<%s%d%s%s>", kind, same + 1, label ? ":" : "", label ? label : "");
    Tok* t = &m->toks[m->ntoks];
    snprintf(t->kind, sizeof t->kind, "%s", kind);
    t->key = key;
    t->token = strdup(buf);
    if (!t->token) { free(key); m->oom = 1; return "<x>"; }
    m->ntoks++;
    return t->token;
}

// ---- the lists of names --------------------------------------------------------------------------

static char* strip_dup(const char* s) {
    size_t len = strlen(s), a = 0, b = len;
    while (a < b && space_at(s, a, len)) a += cplen(s, a, len);
    while (b > a) {
        size_t k = b - 1;
        while (k > a && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
        if (!space_at(s, k, len)) break;
        b = k;
    }
    char* d = malloc(b - a + 1);
    if (!d) return NULL;
    memcpy(d, s + a, b - a);
    d[b - a] = 0;
    return d;
}

// Adds to a list kept longest first (by characters), then in byte order: the order decides the numbers the tokens
// get, and tools/bug-report.sh sorts the same way
static void list_add(char*** list, int* n, const char* raw) {
    char* v = strip_dup(raw);
    if (!v) return;
    if (!v[0]) { free(v); return; }
    for (int i = 0; i < *n; i++)
        if (strcmp((*list)[i], v) == 0) { free(v); return; }
    char** l = realloc(*list, (size_t)(*n + 1) * sizeof(char*));
    if (!l) { free(v); return; }
    *list = l;
    size_t len = count_cp(v);
    int at = *n;
    while (at > 0) {
        size_t before = count_cp(l[at - 1]);
        if (before > len || (before == len && strcmp(l[at - 1], v) < 0)) break;
        at--;
    }
    memmove(l + at + 1, l + at, (size_t)(*n - at) * sizeof(char*));
    l[at] = v;
    (*n)++;
}

MlxrMasker* mlxr_masker_new(const char* home) {
    MlxrMasker* m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->home = strdup(home ? home : "");
    if (!m->home) { free(m); return NULL; }
    return m;
}

void mlxr_masker_free(MlxrMasker* m) {
    if (!m) return;
    for (int i = 0; i < m->nnames; i++) free(m->names[i]);
    for (int i = 0; i < m->nusers; i++) free(m->users[i]);
    for (int i = 0; i < m->nssids; i++) free(m->ssids[i]);
    for (int i = 0; i < m->ntoks; i++) { free(m->toks[i].key); free(m->toks[i].token); }
    free(m->names);
    free(m->users);
    free(m->ssids);
    free(m->toks);
    free(m->home);
    free(m);
}

void mlxr_masker_add_name(MlxrMasker* m, const char* name) { if (m && name) list_add(&m->names, &m->nnames, name); }
void mlxr_masker_add_user(MlxrMasker* m, const char* user) { if (m && user) list_add(&m->users, &m->nusers, user); }
void mlxr_masker_add_ssid(MlxrMasker* m, const char* ssid) { if (m && ssid) list_add(&m->ssids, &m->nssids, ssid); }

// ---- the rules -----------------------------------------------------------------------------------

typedef char* (*Rule)(MlxrMasker* m, const char* s, size_t len);

// text.replace(old, new)
static char* replace_all(const char* s, const char* old, const char* rep) {
    Buf o = {0};
    size_t n = strlen(old);
    const char* p = s;
    if (n == 0) return strdup(s);
    for (;;) {
        const char* q = strstr(p, old);
        if (!q) break;
        bput(&o, p, (size_t)(q - p));
        bputs(&o, rep);
        p = q + n;
    }
    bputs(&o, p);
    return bdone(&o);
}

// re.sub(r"(?<![\w<-]|...)WORD(?![\w>-])", rep): a whole word. icase: any ASCII case. lt: '<' and
// '>' count as part of a word too (the learned pass, so a token is never matched inside another).
static char* replace_word(MlxrMasker* m, const char* s, const char* word, int icase, int lt,
                          const char* fixed_rep, const char* tok_kind) {
    Buf o = {0};
    size_t len = strlen(s), wn = strlen(word), i = 0, last = 0;
    if (wn == 0) return strdup(s);
    while (i + wn <= len) {
        int eq = icase ? strncasecmp(s + i, word, wn) == 0 : memcmp(s + i, word, wn) == 0;
        if (eq) {
            uint32_t pc = cp_before(s, i);
            int okb = !(is_word_cp(pc) || pc == '-' || (lt && pc == '<'));
            int n;
            uint32_t nc = i + wn < len ? cp_at(s, i + wn, len, &n) : (uint32_t)-1;
            int oka = !(is_word_cp(nc) || nc == '-' || (lt && nc == '>'));
            if (okb && oka) {
                bput(&o, s + last, i - last);
                bputs(&o, fixed_rep ? fixed_rep : tok(m, tok_kind, word, wn, NULL));
                i += wn;
                last = i;
                continue;
            }
        }
        i++;
    }
    bput(&o, s + last, len - last);
    return bdone(&o);
}

// A rule written as "find a match at i": returns the end of the match (> i) and appends its
// replacement to o, or returns 0 for none at i
typedef size_t (*MatchAt)(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o);

static char* scan(MlxrMasker* m, const char* s, size_t len, MatchAt at) {
    Buf o = {0};
    size_t i = 0, last = 0;
    while (i < len) {
        Buf r = {0};
        size_t e = at(m, s, len, i, &r);
        if (e > i) {
            bput(&o, s + last, i - last);
            if (r.p) bput(&o, r.p, r.n);
            free(r.p);
            i = last = e;
            continue;
        }
        free(r.p);
        i += cplen(s, i, len);
    }
    bput(&o, s + last, len - last);
    return bdone(&o);
}

// -----BEGIN [A-Z ]+-----.*?-----END [A-Z ]+-----
static size_t m_pem(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!starts(s, i, len, "-----BEGIN ")) return 0;
    size_t j = i + 11, k = j;
    while (k < len && ((s[k] >= 'A' && s[k] <= 'Z') || s[k] == ' ')) k++;
    // [A-Z ]+ is greedy but "-----" must follow; a shorter run is followed by a letter or space
    if (k == j || !starts(s, k, len, "-----")) return 0;
    size_t p = k + 5;
    while (p < len) {
        if (starts(s, p, len, "-----END ")) {
            size_t a = p + 9, b = a;
            while (b < len && ((s[b] >= 'A' && s[b] <= 'Z') || s[b] == ' ')) b++;
            if (b > a && starts(s, b, len, "-----")) {
                bputs(o, "<pem block removed>");
                return b + 5;
            }
        }
        p++;
    }
    return 0;
}

// \b[\w.+-]+@[\w-]+(\.[\w-]+)+\b
static size_t email_groups(const char* s, size_t len, size_t q, int count) {
    if (q < len && s[q] == '.') {
        size_t r = run_word_or(s, q + 1, len, "-");
        // [\w-]+ greedy, then shorter
        size_t ends[64];
        int ne = 0;
        size_t j = q + 1;
        while (j < q + 1 + r && ne < 64) { j += (s[j] == '-') ? 1 : cplen(s, j, len); ends[ne++] = j; }
        for (int k = ne - 1; k >= 0; k--) {
            size_t res = email_groups(s, len, ends[k], count + 1);
            if (res) return res;
        }
    }
    if (count >= 1 && boundary(s, q, len)) return q;
    return 0;
}
static size_t m_email(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len)) return 0;
    size_t l = run_word_or(s, i, len, ".+-");
    if (l == 0 || i + l >= len || s[i + l] != '@') return 0;
    size_t d = i + l + 1;
    size_t r = run_word_or(s, d, len, "-");
    if (r == 0) return 0;
    size_t ends[256];
    int ne = 0;
    size_t j = d;
    while (j < d + r && ne < 256) { j += (s[j] == '-') ? 1 : cplen(s, j, len); ends[ne++] = j; }
    for (int k = ne - 1; k >= 0; k--) {
        size_t res = email_groups(s, len, ends[k], 0);
        if (res) {
            bputs(o, "<email>");
            return res;
        }
    }
    return 0;
}

// \b([0-9A-Fa-f]{2}:){15,}[0-9A-Fa-f]{2}\b
static size_t m_fingerprint(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len)) return 0;
    int k = 0;
    size_t p = i;
    while (p + 3 <= len && is_hex(s[p]) && is_hex(s[p + 1]) && s[p + 2] == ':') { k++; p += 3; }
    for (; k >= 15; k--) {
        size_t q = i + 3 * (size_t)k;
        if (q + 2 <= len && is_hex(s[q]) && is_hex(s[q + 1]) && boundary(s, q + 2, len)) {
            bputs(o, "<fingerprint>");
            return q + 2;
        }
    }
    return 0;
}

// \b([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\b
static size_t m_mac(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len) || i + 17 > len) return 0;
    for (int g = 0; g < 5; g++) {
        size_t p = i + 3 * (size_t)g;
        if (!is_hex(s[p]) || !is_hex(s[p + 1]) || (s[p + 2] != ':' && s[p + 2] != '-')) return 0;
    }
    if (!is_hex(s[i + 15]) || !is_hex(s[i + 16]) || !boundary(s, i + 17, len)) return 0;
    bputs(o, "<mac>");
    return i + 17;
}

// \b8-4-4-4-12\b hex
static size_t m_uuid(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    static const int parts[5] = { 8, 4, 4, 4, 12 };
    if (!boundary(s, i, len)) return 0;
    size_t p = i;
    for (int k = 0; k < 5; k++) {
        for (int c = 0; c < parts[k]; c++, p++)
            if (p >= len || !is_hex(s[p])) return 0;
        if (k < 4) {
            if (p >= len || s[p] != '-') return 0;
            p++;
        }
    }
    if (!boundary(s, p, len)) return 0;
    bputs(o, tok(m, "uuid", s + i, p - i, NULL));
    return p;
}

// (?<![0-9A-Za-z.])\d{1,3}(\.\d{1,3}){3}(?![0-9A-Za-z]) and the script's v4()
static int in_net(const unsigned a[4], unsigned b0, unsigned b1, unsigned b2, unsigned b3, int bits) {
    uint32_t x = (a[0] << 24) | (a[1] << 16) | (a[2] << 8) | a[3];
    uint32_t n = (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
    uint32_t mask = bits == 0 ? 0 : 0xFFFFFFFFu << (32 - bits);
    return (x & mask) == (n & mask);
}
static size_t m_ipv4(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    if (!is_dig(s[i])) return 0;
    if (i > 0 && (is_alnum_ascii(s[i - 1]) || s[i - 1] == '.')) return 0;
    size_t p = i;
    size_t st[4], ln[4];
    for (int k = 0; k < 4; k++) {
        if (k > 0) {
            if (p >= len || s[p] != '.') return 0;
            p++;
        }
        size_t d = run_dig(s, p, len);
        if (d < 1 || d > 3) return 0;
        st[k] = p;
        ln[k] = d;
        p += d;
    }
    if (p < len && is_alnum_ascii(s[p])) return 0;
    // the 12 characters before it: "GfeVersion 3.23.0.74" is a version
    size_t b = i;
    for (int c = 0; c < 12 && b > 0; c++) {
        b--;
        while (b > 0 && ((unsigned char)s[b] & 0xC0) == 0x80) b--;
    }
    char pre[64];
    size_t pn = i - b < sizeof pre - 1 ? i - b : sizeof pre - 1;
    for (size_t k = 0; k < pn; k++) pre[k] = (char)tolower((unsigned char)s[i - pn + k]);
    pre[pn] = 0;
    int keep = strstr(pre, "version") || strstr(pre, "ver ");
    unsigned a[4];
    for (int k = 0; k < 4 && !keep; k++) {
        if (ln[k] > 1 && s[st[k]] == '0') keep = 1;   // ipaddress refuses leading zeros
        unsigned v = 0;
        for (size_t c = 0; c < ln[k]; c++) v = v * 10 + (unsigned)(s[st[k] + c] - '0');
        if (v > 255) keep = 1;
        a[k] = v;
    }
    const char* label = NULL;
    if (!keep) {
        if (a[0] == 127 || (a[0] == 0 && a[1] == 0 && a[2] == 0 && a[3] == 0) ||
            (a[0] == 255 && a[1] == 255 && a[2] == 255 && a[3] == 255))
            keep = 1;
        else if (in_net(a, 100, 64, 0, 0, 10)) label = "cgnat";
        else if (in_net(a, 169, 254, 0, 0, 16)) label = "link-local";
        else if (in_net(a, 224, 0, 0, 0, 4)) keep = 1;
        else if (in_net(a, 0, 0, 0, 0, 8) || in_net(a, 10, 0, 0, 0, 8) || in_net(a, 172, 16, 0, 0, 12) ||
                 in_net(a, 192, 0, 0, 0, 29) || in_net(a, 192, 0, 0, 170, 31) || in_net(a, 192, 0, 2, 0, 24) ||
                 in_net(a, 192, 168, 0, 0, 16) || in_net(a, 198, 18, 0, 0, 15) || in_net(a, 198, 51, 100, 0, 24) ||
                 in_net(a, 203, 0, 113, 0, 24) || in_net(a, 240, 0, 0, 0, 4))
            label = "lan";
        else label = "public";
    }
    if (keep) bput(o, s + i, p - i);
    else bputs(o, tok(m, "ip", s + i, p - i, label));
    return p;
}

// ipaddress.IPv6Address(s) accepts it (no embedded IPv4: the match has no dots); value out
static int parse_v6(const char* s, size_t n, uint16_t out[8]) {
    char buf[128];
    if (n >= sizeof buf) return 0;
    memcpy(buf, s, n);
    buf[n] = 0;
    char* parts[16];
    int np = 0;
    char* p = buf;
    for (;;) {
        if (np >= 10) return 0;
        parts[np++] = p;
        char* c = strchr(p, ':');
        if (!c) break;
        *c = 0;
        p = c + 1;
    }
    if (np < 3 || np > 9) return 0;
    int skip = -1;
    for (int i = 1; i < np - 1; i++)
        if (!parts[i][0]) {
            if (skip >= 0) return 0;
            skip = i;
        }
    int hi, lo;
    if (skip >= 0) {
        hi = skip;
        lo = np - skip - 1;
        if (!parts[0][0]) { if (--hi) return 0; }
        if (!parts[np - 1][0]) { if (--lo) return 0; }
        if (8 - (hi + lo) < 1) return 0;
    }
    else {
        if (np != 8 || !parts[0][0] || !parts[np - 1][0]) return 0;
        hi = np;
        lo = 0;
    }
    uint16_t v[8] = {0};
    int idx = 0;
    for (int i = 0; i < hi; i++) {
        const char* h = parts[i];
        size_t hl = strlen(h);
        if (hl < 1 || hl > 4 || run_hex(h, 0, hl) != hl) return 0;
        v[idx++] = (uint16_t)strtoul(h, NULL, 16);
    }
    idx = 8 - lo;
    for (int i = np - lo; i < np; i++) {
        const char* h = parts[i];
        size_t hl = strlen(h);
        if (hl < 1 || hl > 4 || run_hex(h, 0, hl) != hl) return 0;
        v[idx++] = (uint16_t)strtoul(h, NULL, 16);
    }
    memcpy(out, v, sizeof v);
    return 1;
}

// (?<![\w:])[0-9A-Fa-f]{0,4}(:[0-9A-Fa-f]{0,4}){2,7}(%[\w.-]+)?(?![\w:])
static int v6_after_ok(const char* s, size_t q, size_t len) {
    if (q >= len) return 1;
    return !(word_at(s, q, len) || s[q] == ':');
}
static size_t v6_tail(const char* s, size_t len, size_t q) {
    if (q < len && s[q] == '%') {
        size_t r = run_word_or(s, q + 1, len, ".-");
        // greedy, then shorter (by characters)
        size_t ends[256];
        int ne = 0;
        size_t j = q + 1;
        while (j < q + 1 + r && ne < 256) { j += (s[j] == '.' || s[j] == '-') ? 1 : cplen(s, j, len); ends[ne++] = j; }
        for (int k = ne - 1; k >= 0; k--)
            if (v6_after_ok(s, ends[k], len)) return ends[k];
    }
    if (v6_after_ok(s, q, len)) return q;
    return 0;
}
static size_t v6_groups(const char* s, size_t len, size_t q, int count) {
    if (count < 7 && q < len && s[q] == ':') {
        size_t r = run_hex(s, q + 1, len);
        if (r > 4) r = 4;
        for (size_t b = r + 1; b-- > 0;) {
            size_t res = v6_groups(s, len, q + 1 + b, count + 1);
            if (res) return res;
        }
    }
    if (count >= 2) return v6_tail(s, len, q);
    return 0;
}
static size_t m_ipv6(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    if (!(is_hex(s[i]) || s[i] == ':')) return 0;
    uint32_t pc = cp_before(s, i);
    if (is_word_cp(pc) || pc == ':') return 0;
    size_t r = run_hex(s, i, len);
    if (r > 4) r = 4;
    size_t end = 0;
    for (size_t a = r + 1; a-- > 0 && !end;) end = v6_groups(s, len, i + a, 0);
    if (!end) return 0;
    size_t n = end - i;
    const char* t = s + i;
    int colons = 0, hex = 0, dbl = 0;
    for (size_t k = 0; k < n; k++) {
        if (t[k] == ':') colons++;
        if (is_hex(t[k])) hex = 1;
        if (k + 1 < n && t[k] == ':' && t[k + 1] == ':') dbl = 1;
    }
    size_t addr_n = n;
    for (size_t k = 0; k < n; k++) if (t[k] == '%') { addr_n = k; break; }
    uint16_t v[8];
    int keep = colons < 2 || !hex || (!dbl && colons < 7) || !parse_v6(t, addr_n, v);
    if (!keep) {
        int zero = 1;
        for (int k = 0; k < 7; k++) if (v[k]) zero = 0;
        if (zero && (v[7] == 0 || v[7] == 1)) keep = 1;   // :: and ::1
    }
    if (keep) bput(o, t, n);
    else bputs(o, tok(m, "ipv6-", t, n, (v[0] & 0xFFC0) == 0xFE80 ? "link-local" : NULL));
    return end;
}

// (?<![0-9A-Za-z])[0-9A-Fa-f]{min,max}(?![0-9A-Za-z]) with a letter in it -> rep
static size_t hexrun_rule(const char* s, size_t len, size_t i, Buf* o, size_t min, size_t max, const char* rep) {
    if (!is_hex(s[i]) || (i > 0 && is_alnum_ascii(s[i - 1]))) return 0;
    size_t r = run_hex(s, i, len);
    if (r < min || r > max || (i + r < len && is_alnum_ascii(s[i + r]))) return 0;
    int letter = 0;
    for (size_t k = 0; k < r; k++) if (isalpha((unsigned char)s[i + k])) letter = 1;
    if (letter) bputs(o, rep);
    else bput(o, s + i, r);
    return i + r;
}
static size_t m_hex32(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) { (void)m; return hexrun_rule(s, len, i, o, 32, (size_t)-1, "<hex>"); }
static size_t m_hex16(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) { (void)m; return hexrun_rule(s, len, i, o, 16, 31, "<id>"); }

// \b7656119\d{10}\b
static size_t m_steamid64(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len) || !starts(s, i, len, "7656119")) return 0;
    if (i + 17 > len || run_dig(s, i + 7, len) < 10 || !boundary(s, i + 17, len)) return 0;
    bputs(o, "<steamid>");
    return i + 17;
}
// \bSTEAM_[0-5]:[01]:\d+\b
static size_t m_steamid2(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len) || !starts(s, i, len, "STEAM_") || i + 10 > len) return 0;
    if (s[i + 6] < '0' || s[i + 6] > '5' || s[i + 7] != ':' || (s[i + 8] != '0' && s[i + 8] != '1') || s[i + 9] != ':') return 0;
    size_t d = run_dig(s, i + 10, len);
    if (d == 0 || !boundary(s, i + 10 + d, len)) return 0;
    bputs(o, "<steamid>");
    return i + 10 + d;
}

// SEP+ then VALUE+ with the backtracking of a greedy separator class: the longest separator run
// after which the value class has a character. val(s, at, len) is the value run's length.
typedef size_t (*ValRun)(const char* s, size_t i, size_t len);
static size_t sep_value(const char* s, size_t len, size_t p, const char* seps, ValRun val, size_t* sep_len, size_t* val_end) {
    size_t r = 0;
    while (p + r < len && s[p + r] && strchr(seps, s[p + r])) r++;
    for (size_t sl = r; sl >= 1; sl--) {
        size_t v = val(s, p + sl, len);
        if (v > 0) {
            *sep_len = sl;
            *val_end = p + sl + v;
            return 1;
        }
    }
    return 0;
}
static size_t val_nonspace(const char* s, size_t i, size_t len) { return run_nonspace(s, i, len); }

// (\b(?:account_?id|steam_?id|persona(?:_?name)?|user_?name|login|gamertag|machine_?id|device_?id|android_id|udid)[=: ]+)\S+  (any case)
static size_t m_account(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    static const char* const KW[] = { "account_id", "accountid", "steam_id", "steamid", "persona_name", "personaname", "persona",
                                      "user_name", "username", "login", "gamertag", "machine_id", "machineid", "device_id",
                                      "deviceid", "android_id", "udid" };
    if (!boundary(s, i, len)) return 0;
    for (size_t k = 0; k < sizeof KW / sizeof KW[0]; k++) {
        if (!istarts(s, i, len, KW[k])) continue;
        size_t p = i + strlen(KW[k]), sl, ve;
        if (sep_value(s, len, p, "=: ", val_nonspace, &sl, &ve)) {
            bput(o, s + i, p + sl - i);
            bputs(o, "<id>");
            return ve;
        }
    }
    return 0;
}

// /run/user/\d+
static size_t m_runuser(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!starts(s, i, len, "/run/user/")) return 0;
    size_t d = run_dig(s, i + 10, len);
    if (!d) return 0;
    bputs(o, "/run/user/<uid>");
    return i + 10 + d;
}

// \b(\w+)(://)([^/\s@]*@)?(\[[0-9A-Fa-f:.%\w]+\]|[A-Za-z0-9][\w.-]*)
static size_t url_host(const char* s, size_t len, size_t h) {
    if (h >= len) return 0;
    if (s[h] == '[') {
        size_t r = run_word_or(s, h + 1, len, ":.%");
        if (r && h + 1 + r < len && s[h + 1 + r] == ']') return r + 2;
        return 0;
    }
    if (!is_alnum_ascii(s[h])) return 0;
    return 1 + run_word_or(s, h + 1, len, ".-");
}
static size_t m_url(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    if (!word_at(s, i, len) || word_before(s, i)) return 0;
    size_t w = run_word(s, i, len);
    if (!starts(s, i + w, len, "://")) return 0;
    size_t a = i + w + 3;
    for (int withUser = 1; withUser >= 0; withUser--) {
        size_t h = a;
        if (withUser) {
            size_t u = run_not(s, a, len, "/@", 1);
            if (a + u >= len || s[a + u] != '@') continue;
            h = a + u + 1;
        }
        size_t hn = url_host(s, len, h);
        if (!hn) continue;
        char host[512];
        size_t cn = hn < sizeof host - 1 ? hn : sizeof host - 1;
        for (size_t k = 0; k < cn; k++) host[k] = (char)tolower((unsigned char)s[h + k]);
        host[cn] = 0;
        int keep = !strcmp(host, "github.com") || !strcmp(host, "api.github.com") || !strcmp(host, "ko-fi.com") ||
                   !strcmp(host, "localhost") || host[0] == '<' || !strncmp(host, "[<", 2) ||
                   (w == 4 && strncasecmp(s + i, "file", 4) == 0);
        if (keep) bput(o, s + i, h + hn - i);
        else {
            bput(o, s + i, w + 3);
            if (withUser) bputs(o, "<user>@");
            bputs(o, tok(m, "host", s + h, hn, NULL));
        }
        return h + hn;
    }
    return 0;
}

// ^(?!(?:MLXR|MESA|VK|XR|OPENXR|ENABLE|LD|LIBGL|__)\w*=)[A-Z][A-Z0-9_]{2,}=.*$  (multi-line)
static char* r_envline(MlxrMasker* m, const char* s, size_t len) {
    (void)m;
    static const char* const OK[] = { "MLXR", "MESA", "VK", "XR", "OPENXR", "ENABLE", "LD", "LIBGL", "__" };
    Buf o = {0};
    size_t i = 0;
    while (i <= len) {
        const char* nl = memchr(s + i, '\n', len - i);
        size_t e = nl ? (size_t)(nl - s) : len;
        int drop = 0;
        if (e > i && s[i] >= 'A' && s[i] <= 'Z') {
            size_t k = i + 1;
            while (k < e && ((s[k] >= 'A' && s[k] <= 'Z') || is_dig(s[k]) || s[k] == '_')) k++;
            if (k - i >= 3 && k < e && s[k] == '=') {
                drop = 1;
                for (size_t a = 0; a < sizeof OK / sizeof OK[0] && drop; a++) {
                    if (!starts(s, i, len, OK[a])) continue;
                    size_t q = i + strlen(OK[a]);
                    q += run_word(s, q, len);
                    if (q < len && s[q] == '=') drop = 0;
                }
            }
        }
        if (drop) bputs(&o, "<environment line removed>");
        else bput(&o, s + i, e - i);
        if (!nl) break;
        bput(&o, "\n", 1);
        i = e + 1;
    }
    return bdone(&o);
}

// [A-Za-z0-9+/]{64,}={0,2}, kept when a twentieth of it or more is '/' (a path)
static size_t m_base64(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
#define B64(c) (isalnum((unsigned char)(c)) || (c) == '+' || (c) == '/')
    if (!B64(s[i]) || (i > 0 && B64(s[i - 1]))) return 0;
    size_t j = i;
    while (j < len && B64(s[j])) j++;
#undef B64
    if (j - i < 64) return 0;
    size_t e = j;
    if (e < len && s[e] == '=') { e++; if (e < len && s[e] == '=') e++; }
    size_t slashes = 0;
    for (size_t k = i; k < e; k++) if (s[k] == '/') slashes++;
    if (slashes * 20 > e - i) bput(o, s + i, e - i);
    else bputs(o, "<base64>");
    return e;
}

// (uniqueid[=: ]+)\S+  (any case)
static size_t m_uniqueid(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!istarts(s, i, len, "uniqueid")) return 0;
    size_t sl, ve;
    if (!sep_value(s, len, i + 8, "=: ", val_nonspace, &sl, &ve)) return 0;
    bput(o, s + i, 8 + sl);
    bputs(o, "<id>");
    return ve;
}

// (serial[\s'=:]+)'?[^\s',)]+'?  (any case)
static size_t m_serial(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!istarts(s, i, len, "serial")) return 0;
    size_t p = i + 6, r = 0;
    while (p + r < len && (s[p + r] == '\'' || s[p + r] == '=' || s[p + r] == ':' || space_at(s, p + r, len)))
        r += cplen(s, p + r, len);
    // the separator run backs off a character at a time
    size_t ends[256];
    int ne = 0;
    size_t j = p;
    while (j < p + r && ne < 256) { j += cplen(s, j, len); ends[ne++] = j; }
    for (int k = ne - 1; k >= 0; k--) {
        size_t q = ends[k];
        size_t v = q + (q < len && s[q] == '\'');
        size_t n = run_not(s, v, len, "',)", 1);
        if (n == 0) continue;
        size_t e = v + n;
        if (e < len && s[e] == '\'') e++;
        bput(o, s + i, q - i);
        bputs(o, "<serial>");
        return e;
    }
    return 0;
}

// (userdata/)\d+
static size_t m_userdata(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!starts(s, i, len, "userdata/")) return 0;
    size_t d = run_dig(s, i + 9, len);
    if (!d) return 0;
    bputs(o, "userdata/<id>");
    return i + 9 + d;
}

// \bframe_[0-9A-Fa-f]{6,}\b
static size_t m_frameid(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len) || !starts(s, i, len, "frame_")) return 0;
    size_t r = run_hex(s, i + 6, len);
    if (r < 6 || !boundary(s, i + 6 + r, len)) return 0;
    bputs(o, "frame_<id>");
    return i + 6 + r;
}

// (\bssid[=: ]+)[^\n,;)]+  (any case)
static size_t val_ssid(const char* s, size_t i, size_t len) {
    size_t j = i;
    while (j < len && s[j] != '\n' && s[j] != ',' && s[j] != ';' && s[j] != ')') j++;
    return j - i;
}
static size_t m_ssid(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len) || !istarts(s, i, len, "ssid")) return 0;
    size_t sl, ve;
    if (!sep_value(s, len, i + 4, "=: ", val_ssid, &sl, &ve)) return 0;
    bput(o, s + i, 4 + sl);
    bputs(o, "<ssid>");
    return ve;
}

// (Wi-Fi \()[^,)\n]+
static size_t m_wifi(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!starts(s, i, len, "Wi-Fi (")) return 0;
    size_t j = i + 7;
    while (j < len && s[j] != ',' && s[j] != ')' && s[j] != '\n') j++;
    if (j == i + 7) return 0;
    bputs(o, "Wi-Fi (<ssid>");
    return j;
}

// \b[\w-]+\.local\b
static size_t m_local(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    if (!boundary(s, i, len)) return 0;
    size_t r = run_word_or(s, i, len, "-");
    if (!r || !starts(s, i + r, len, ".local") || !boundary(s, i + r + 6, len)) return 0;
    bputs(o, tok(m, "host", s + i, r, NULL));
    bputs(o, ".local");
    return i + r + 6;
}

// (\bhost(?:name)?[=: ]+)([\w.-]+)(?=\s+(?:answers|not reachable|chosen|is unreachable)|\s*$)  (any case, multi-line)
static size_t m_hostline(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    if (!boundary(s, i, len) || !istarts(s, i, len, "host")) return 0;
    size_t p = i + 4;
    if (istarts(s, p, len, "name")) p += 4;
    size_t sl = 0;
    while (p + sl < len && (s[p + sl] == '=' || s[p + sl] == ':' || s[p + sl] == ' ')) sl++;
    if (!sl) return 0;
    size_t v = p + sl, vn = run_word_or(s, v, len, ".-");
    if (!vn) return 0;
    size_t e = v + vn, w = e;
    int nl = 0;
    while (w < len && space_at(s, w, len)) {
        if (s[w] == '\n') nl = 1;
        w += cplen(s, w, len);
    }
    int ok = nl || w >= len;
    if (!ok && w > e) {
        static const char* const W[] = { "answers", "not reachable", "chosen", "is unreachable" };
        for (size_t k = 0; k < 4 && !ok; k++) ok = istarts(s, w, len, W[k]);
    }
    if (!ok) return 0;
    bput(o, s + i, v - i);
    bputs(o, tok(m, "host", s + v, vn, NULL));
    return e;
}

// (session ended on )([^<\s]\S*)
static size_t m_session(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    if (!starts(s, i, len, "session ended on ")) return 0;
    size_t v = i + 17;
    if (v >= len || s[v] == '<' || space_at(s, v, len)) return 0;
    size_t n = run_nonspace(s, v, len);
    bput(o, s + i, 17);
    bputs(o, tok(m, "host", s + v, n, NULL));
    return v + n;
}

// ^(\s*name\s*=\s*)([^<\s].*)$  (multi-line): the value, stripped, as a host
static size_t m_nameline(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    if (i > 0 && s[i - 1] != '\n') return 0;
    size_t p = i;
    while (p < len && space_at(s, p, len)) p += cplen(s, p, len);
    if (!starts(s, p, len, "name")) return 0;
    p += 4;
    while (p < len && space_at(s, p, len)) p += cplen(s, p, len);
    if (p >= len || s[p] != '=') return 0;
    p++;
    while (p < len && space_at(s, p, len)) p += cplen(s, p, len);
    if (p >= len || s[p] == '<') return 0;
    const char* nl = memchr(s + p, '\n', len - p);
    size_t e = nl ? (size_t)(nl - s) : len;
    char* v = malloc(e - p + 1);
    if (!v) return 0;
    memcpy(v, s + p, e - p);
    v[e - p] = 0;
    char* st = strip_dup(v);
    free(v);
    if (!st) return 0;
    bput(o, s + i, p - i);
    bputs(o, tok(m, "host", st, strlen(st), NULL));
    free(st);
    return e;
}

// /(?:var/)?home/[^/\s]+ -> ~
static size_t m_homepath(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    size_t p;
    if (starts(s, i, len, "/var/home/")) p = i + 10;
    else if (starts(s, i, len, "/home/")) p = i + 6;
    else return 0;
    size_t n = run_not(s, p, len, "/", 1);
    if (!n) return 0;
    bputs(o, "~");
    return p + n;
}

// re.sub(r"[^\s(<>]+['’]s\b", "<name>'s", text): a possessive goes, the product name stays
static int quote_at(const char* s, size_t k, size_t len, size_t* qn) {
    if (k < len && s[k] == '\'') { *qn = 1; return 1; }
    if (k + 3 <= len && (unsigned char)s[k] == 0xE2 && (unsigned char)s[k + 1] == 0x80 && (unsigned char)s[k + 2] == 0x99) {
        *qn = 3;
        return 1;
    }
    return 0;
}
static void possessive(const char* s, size_t len, Buf* o) {
    size_t i = 0, last = 0;
    while (i < len) {
        size_t r = run_not(s, i, len, "(<>", 1);
        int hit = 0;
        if (r > 0) {
            size_t ends[512];
            int ne = 0;
            size_t j = i;
            while (j < i + r && ne < 512) { j += cplen(s, j, len); ends[ne++] = j; }
            for (int k = ne - 1; k >= 0 && !hit; k--) {
                size_t qn, q = ends[k];
                if (quote_at(s, q, len, &qn) && q + qn < len && s[q + qn] == 's' && boundary(s, q + qn + 1, len)) {
                    bput(o, s + last, i - last);
                    bputs(o, "<name>'s");
                    i = last = q + qn + 1;
                    hit = 1;
                }
            }
        }
        if (!hit) i += i < len ? cplen(s, i, len) : 1;
    }
    bput(o, s + last, len - last);
}

// (\b(?:keyboard found:|keyboard gone:|gamepad #\d+ arrived:|gamepad:)[ \t]+)(.*)$
static size_t m_devline(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    if (!boundary(s, i, len)) return 0;
    size_t p = 0;
    if (starts(s, i, len, "keyboard found:")) p = i + 15;
    else if (starts(s, i, len, "keyboard gone:")) p = i + 14;
    else if (starts(s, i, len, "gamepad #")) {
        size_t d = run_dig(s, i + 9, len);
        if (d && starts(s, i + 9 + d, len, " arrived:")) p = i + 9 + d + 9;
    }
    if (!p && starts(s, i, len, "gamepad:")) p = i + 8;
    if (!p) return 0;
    size_t sp = 0;
    while (p + sp < len && (s[p + sp] == ' ' || s[p + sp] == '\t')) sp++;
    if (!sp) return 0;
    size_t v = p + sp;
    const char* nl = memchr(s + v, '\n', len - v);
    size_t e = nl ? (size_t)(nl - s) : len;
    bput(o, s + i, v - i);
    possessive(s + v, e - v, o);
    return e;
}

// (\bkeyboard )(.+?)( grabbed for the host| released|: grab failed)
static size_t m_kbdgrab(MlxrMasker* m, const char* s, size_t len, size_t i, Buf* o) {
    (void)m;
    static const char* const END[] = { " grabbed for the host", " released", ": grab failed" };
    if (!boundary(s, i, len) || !starts(s, i, len, "keyboard ")) return 0;
    size_t v = i + 9;
    if (v >= len || s[v] == '\n') return 0;
    size_t k = v + cplen(s, v, len);
    for (;;) {
        for (size_t a = 0; a < 3; a++) {
            if (starts(s, k, len, END[a])) {
                bput(o, s + i, 9);
                possessive(s + v, k - v, o);
                bputs(o, END[a]);
                return k + strlen(END[a]);
            }
        }
        if (k >= len || s[k] == '\n') return 0;
        k += cplen(s, k, len);
    }
}

static const MatchAt RULES[] = {
    m_pem, m_email, m_fingerprint, m_mac, m_uuid, m_ipv4, m_ipv6, m_hex32, m_hex16, m_steamid64, m_steamid2,
    m_account, m_runuser, m_url, NULL /* environment lines */, m_base64, m_uniqueid, m_serial, m_userdata,
    m_frameid, m_ssid, m_wifi, m_local, m_hostline, m_session, m_nameline, m_homepath, m_devline, m_kbdgrab,
};

char* mlxr_mask_text(MlxrMasker* m, const char* text) {
    if (!m || !text) return NULL;
    char* cur = (m->home[0] && strcmp(m->home, "/") != 0) ? replace_all(text, m->home, "~") : strdup(text);
    for (int i = 0; cur && i < m->nnames; i++) {
        char* n = replace_word(m, cur, m->names[i], 1, 0, NULL, "host");
        free(cur);
        cur = n;
    }
    for (int i = 0; cur && i < m->nusers; i++) {
        char* n = replace_word(m, cur, m->users[i], 0, 0, "<user>", NULL);
        free(cur);
        cur = n;
    }
    // The adapter's ID before the networks' names: one named "frame" would leave it as <ssid>_1A2B3C4D
    if (cur) {
        char* n = scan(m, cur, strlen(cur), m_frameid);
        free(cur);
        cur = n;
    }
    // Inside other words too, unlike the script: "MyNet-5G" must not leave MyNet, even if "frames" then becomes <ssid>s
    for (int i = 0; cur && i < m->nssids; i++) {
        if (count_cp(m->ssids[i]) < 3) continue;
        char* n = replace_all(cur, m->ssids[i], "<ssid>");
        free(cur);
        cur = n;
    }
    for (size_t r = 0; cur && r < sizeof RULES / sizeof RULES[0]; r++) {
        char* n = RULES[r] ? scan(m, cur, strlen(cur), RULES[r]) : r_envline(m, cur, strlen(cur));
        free(cur);
        cur = n;
    }
    if (m->oom) {
        free(cur);
        return NULL;
    }
    return cur;
}

int mlxr_mask_learned(MlxrMasker* m, char** text) {
    if (!m || !text || !*text) return -1;
    // the host tokens of more than two characters, longest first (the earlier first among equals)
    int n = 0;
    int* idx = malloc(sizeof(int) * (size_t)(m->ntoks + 1));
    if (!idx) return -1;
    for (int i = 0; i < m->ntoks; i++) {
        if (strcmp(m->toks[i].kind, "host") != 0 || count_cp(m->toks[i].key) <= 2 || m->toks[i].key[0] == '<') continue;
        size_t l = count_cp(m->toks[i].key);
        int at = n;
        while (at > 0 && count_cp(m->toks[idx[at - 1]].key) < l) at--;
        memmove(idx + at + 1, idx + at, (size_t)(n - at) * sizeof(int));
        idx[at] = i;
        n++;
    }
    char* cur = *text;
    int own = 0;
    for (int k = 0; k < n; k++) {
        char* nx = replace_word(m, cur, m->toks[idx[k]].key, 1, 1, m->toks[idx[k]].token, NULL);
        if (!nx) {
            if (own) free(cur);
            free(idx);
            return -1;
        }
        if (own) free(cur);
        cur = nx;
        own = 1;
    }
    free(idx);
    if (own) {
        free(*text);
        *text = cur;
    }
    return 0;
}

int mlxr_mask_files(MlxrMasker* m, char** texts, int n) {
    for (int i = 0; i < n; i++) {
        char* t = mlxr_mask_text(m, texts[i]);
        if (!t) return -1;
        free(texts[i]);
        texts[i] = t;
    }
    for (int i = 0; i < n; i++)
        if (mlxr_mask_learned(m, &texts[i]) != 0) return -1;
    return 0;
}
