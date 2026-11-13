// See sentry.h. GPLv3.
#define _GNU_SOURCE
#include "sentry.h"

#include <curl/curl.h>
#include <ctype.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

#include "crash.h"
#include "mlxr_sentry_dsn.h"

const char* mlxr_sentry_dsn(void) { return MLXR_SENTRY_DSN; }

int mlxr_dsn_parse(const char* dsn, MlxrDsn* out) {
    memset(out, 0, sizeof *out);
    if (!dsn || strncmp(dsn, "https://", 8) != 0) return -1;
    const char* p = dsn + 8;
    const char* at = strchr(p, '@');
    const char* slash = strchr(p, '/');
    if (!at || !slash || at > slash) return -1;
    const char* colon = memchr(p, ':', (size_t)(at - p));
    size_t kl = (size_t)((colon ? colon : at) - p);
    if (kl == 0 || kl >= sizeof out->key) return -1;
    memcpy(out->key, p, kl);
    const char* h = at + 1;
    const char* hs = strchr(h, '/');
    if (!hs || hs == h || (size_t)(hs - h) >= sizeof out->host) return -1;
    memcpy(out->host, h, (size_t)(hs - h));
    const char* last = strrchr(hs, '/');
    const char* proj = last + 1;
    size_t pl = strlen(proj);
    while (pl > 0 && proj[pl - 1] == '/') pl--;
    if (pl == 0 && last == hs) return -1;
    if (pl == 0) return -1;
    if (pl >= sizeof out->project) return -1;
    for (size_t i = 0; i < pl; i++) if (proj[i] < '0' || proj[i] > '9') return -1;
    memcpy(out->project, proj, pl);
    size_t pathl = (size_t)(last - hs);
    if (pathl >= sizeof out->path) return -1;
    memcpy(out->path, hs, pathl);
    for (const char* c = out->key; *c; c++)
        if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z'))) return -1;
    for (const char* c = out->host; *c; c++)
        if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '.' || *c == '-' || *c == ':'))
            return -1;
    return 0;
}

void mlxr_dsn_envelope_url(const MlxrDsn* d, char* out, size_t cap) {
    snprintf(out, cap, "https://%s%s/api/%s/envelope/", d->host, d->path, d->project);
}

void mlxr_dsn_auth_header(const MlxrDsn* d, const char* version, char* out, size_t cap) {
    snprintf(out, cap, "X-Sentry-Auth: Sentry sentry_version=7, sentry_key=%s, sentry_client=moonlight-xr-report/%s", d->key,
             version ? version : "0");
}

// ---- JSON ----------------------------------------------------------------------------------------

static void jput(MlxrJson* j, const char* s, size_t n) {
    if (j->n + n + 1 > j->cap) {
        size_t c = j->cap ? j->cap : 4096;
        while (c < j->n + n + 1) c *= 2;
        char* q = realloc(j->p, c);
        if (!q) return;
        j->p = q;
        j->cap = c;
    }
    memcpy(j->p + j->n, s, n);
    j->n += n;
    j->p[j->n] = 0;
}
void mlxr_json_raw(MlxrJson* j, const char* s) { jput(j, s, strlen(s)); }

void mlxr_json_str(MlxrJson* j, const char* s) {
    jput(j, "\"", 1);
    const unsigned char* u = (const unsigned char*)(s ? s : "");
    while (*u) {
        unsigned c = *u;
        if (c == '"' || c == '\\') {
            char e[2] = { '\\', (char)c };
            jput(j, e, 2);
            u++;
        }
        else if (c == '\n') { jput(j, "\\n", 2); u++; }
        else if (c == '\t') { jput(j, "\\t", 2); u++; }
        else if (c < 0x20 || c == 0x7F) {
            char e[8];
            snprintf(e, sizeof e, "\\u%04x", c);
            jput(j, e, 6);
            u++;
        }
        else if (c < 0x80) { jput(j, (const char*)u, 1); u++; }
        else {
            int need = c >= 0xF0 && c <= 0xF4 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : -1;
            int ok = need > 0 && c < 0xF5;
            for (int k = 1; ok && k <= need; k++) ok = (u[k] & 0xC0) == 0x80;
            if (ok) {
                jput(j, (const char*)u, (size_t)need + 1);
                u += need + 1;
            }
            else {
                jput(j, "\xEF\xBF\xBD", 3);
                u++;
            }
        }
    }
    jput(j, "\"", 1);
}
void mlxr_json_item(MlxrJson* j) {
    if (j->need_comma) jput(j, ",", 1);
    j->need_comma = 1;
}
void mlxr_json_key(MlxrJson* j, const char* key) {
    mlxr_json_item(j);
    mlxr_json_str(j, key);
    jput(j, ":", 1);
    j->need_comma = 0;
}
void mlxr_json_kv(MlxrJson* j, const char* key, const char* value) {
    mlxr_json_key(j, key);
    mlxr_json_str(j, value);
    j->need_comma = 1;
}
void mlxr_json_open(MlxrJson* j, char c) {
    char s[2] = { c, 0 };
    jput(j, s, 1);
    j->need_comma = 0;
}
void mlxr_json_close(MlxrJson* j, char c) {
    char s[2] = { c, 0 };
    jput(j, s, 1);
    j->need_comma = 1;
}

// ---- the envelope --------------------------------------------------------------------------------

void mlxr_event_id(char out[33]) {
    unsigned char b[16];
    ssize_t got = getrandom(b, sizeof b, 0);
    if (got != (ssize_t)sizeof b) {
        struct timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        uint64_t x = (uint64_t)t.tv_nsec ^ ((uint64_t)t.tv_sec << 20) ^ (uint64_t)getpid();
        for (int i = 0; i < 16; i++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            b[i] = (unsigned char)x;
        }
    }
    b[6] = (unsigned char)((b[6] & 0x0F) | 0x40);   // a version 4 UUID, as Sentry's SDKs make them
    b[8] = (unsigned char)((b[8] & 0x3F) | 0x80);
    for (int i = 0; i < 16; i++) snprintf(out + 2 * i, 3, "%02x", b[i]);
}

char* mlxr_envelope_build(const char* event_id, const char* event_json, const MlxrAttachment* att, int natt, size_t* len) {
    MlxrJson j = {0};
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    char sent[40];
    strftime(sent, sizeof sent, "%Y-%m-%dT%H:%M:%SZ", &tm);
    mlxr_json_open(&j, '{');
    mlxr_json_kv(&j, "event_id", event_id);
    mlxr_json_kv(&j, "sent_at", sent);
    mlxr_json_close(&j, '}');
    char head[128];
    snprintf(head, sizeof head, "\n{\"type\":\"event\",\"length\":%zu,\"content_type\":\"application/json\"}\n", strlen(event_json));
    jput(&j, head, strlen(head));
    jput(&j, event_json, strlen(event_json));
    for (int i = 0; i < natt; i++) {
        if (!att[i].data || att[i].size == 0) continue;
        MlxrJson h = {0};
        mlxr_json_open(&h, '{');
        mlxr_json_kv(&h, "type", "attachment");
        mlxr_json_key(&h, "length");
        char n[32];
        snprintf(n, sizeof n, "%zu", att[i].size);
        mlxr_json_raw(&h, n);
        h.need_comma = 1;
        mlxr_json_kv(&h, "filename", att[i].name);
        mlxr_json_kv(&h, "content_type", att[i].content_type);
        mlxr_json_close(&h, '}');
        jput(&j, "\n", 1);
        if (h.p) jput(&j, h.p, h.n);
        free(h.p);
        jput(&j, "\n", 1);
        jput(&j, att[i].data, att[i].size);
    }
    jput(&j, "\n", 1);
    if (len) *len = j.n;
    return j.p;
}

// ---- sending -------------------------------------------------------------------------------------

static const char* ca_store(void) {
    static const char* const CA[] = { "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/cert.pem",
                                      "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem" };
    for (size_t i = 0; i < sizeof CA / sizeof CA[0]; i++)
        if (access(CA[i], R_OK) == 0) return CA[i];
    return NULL;
}

static size_t sink(char* p, size_t s, size_t n, void* u) {
    (void)p;
    (void)u;
    return s * n;
}

// Retry-After: <seconds> (an HTTP date is taken as a minute)
static size_t header_line(char* p, size_t s, size_t n, void* u) {
    size_t len = s * n;
    long* retry = u;
    if (len > 12 && strncasecmp(p, "Retry-After:", 12) == 0) {
        const char* v = p + 12;
        while (*v == ' ' || *v == '\t') v++;
        *retry = isdigit((unsigned char)*v) ? strtol(v, NULL, 10) : 60;
    }
    return len;
}

static pthread_once_t g_curl_once = PTHREAD_ONCE_INIT;
static void curl_init_once(void) { curl_global_init(CURL_GLOBAL_DEFAULT); }
void mlxr_report_global_init(void) { pthread_once(&g_curl_once, curl_init_once); }

MlxrSendResult mlxr_send_result(int curl_code, long http) {
    switch (curl_code) {
    case CURLE_OK: break;
    case CURLE_OPERATION_TIMEDOUT: return MLXR_SEND_TIMEOUT;
    default: return MLXR_SEND_OFFLINE;   // name lookup, connection, TLS, a dropped line
    }
    if (http >= 200 && http < 300) return MLXR_SEND_OK;
    if (http == 429) return MLXR_SEND_RATE_LIMITED;
    if (http >= 500 && http < 600) return MLXR_SEND_TIMEOUT;
    return MLXR_SEND_REJECTED;
}

long mlxr_send_wait_seconds(void) {
    long until = (long)mlxr_state_get(NULL, "sentry-retry-until");
    long now = (long)time(NULL);
    if (until <= now) return 0;
    if (until - now > 24 * 3600) return 24 * 3600;
    return until - now;
}

void mlxr_send_set_wait(long seconds) {
    if (seconds <= 0) {
        mlxr_state_set(NULL, "sentry-retry-until", 0);
        return;
    }
    if (seconds > 24 * 3600) seconds = 24 * 3600;
    mlxr_state_set(NULL, "sentry-retry-until", (int)(time(NULL) + seconds));
}

#ifdef MLXR_REPORT_TEST_HOOKS
int (*mlxr_send_test_answer)(const char* body, size_t len, long* http, long* retry);
#endif

// How an answer (or none) goes: the result, why (for the log only) and Sentry's wait
static MlxrSendResult finish(int rc, long code, long retry, const char* curl_words, MlxrSendInfo* info) {
    info->http = code;
    MlxrSendResult r = mlxr_send_result(rc, code);
    if (rc != CURLE_OK) snprintf(info->why, sizeof info->why, "not sent: %s", curl_words);
    else if (r != MLXR_SEND_OK) snprintf(info->why, sizeof info->why, "not accepted (HTTP %ld)", code);
    if (r == MLXR_SEND_RATE_LIMITED) {
        info->retry_after = retry > 0 ? retry : 60;
        mlxr_send_set_wait(info->retry_after);
    }
    return r;
}

MlxrSendResult mlxr_envelope_send(const char* dsn, const char* version, const char* body, size_t len, MlxrSendInfo* info) {
    MlxrSendInfo dummy;
    if (!info) info = &dummy;
    memset(info, 0, sizeof *info);
    MlxrDsn d;
    int test = 0;
#ifdef MLXR_REPORT_TEST_HOOKS
    test = mlxr_send_test_answer != NULL;
#endif
    if (!test && mlxr_dsn_parse(dsn, &d) != 0) {
        snprintf(info->why, sizeof info->why, "no usable DSN in this build");
        return MLXR_SEND_NO_DSN;
    }
    long wait = mlxr_send_wait_seconds();
    if (wait > 0) {
        info->retry_after = wait;
        snprintf(info->why, sizeof info->why, "Sentry asked to wait %ld s more", wait);
        return MLXR_SEND_RATE_LIMITED;
    }
#ifdef MLXR_REPORT_TEST_HOOKS
    if (test) {
        long code = 0, retry = 0;
        int rc = mlxr_send_test_answer(body, len, &code, &retry);
        return finish(rc, code, retry, rc != 0 ? "the test's network is down" : "", info);
    }
#endif
    const char* ca = ca_store();
    if (!ca) {
        snprintf(info->why, sizeof info->why, "no certificate store on this system; nothing sent");
        return MLXR_SEND_OFFLINE;
    }
    mlxr_report_global_init();
    char url[600], auth[300];
    mlxr_dsn_envelope_url(&d, url, sizeof url);
    mlxr_dsn_auth_header(&d, version, auth, sizeof auth);
    CURL* c = curl_easy_init();
    if (!c) {
        snprintf(info->why, sizeof info->why, "curl did not start");
        return MLXR_SEND_OFFLINE;
    }
    struct curl_slist* h = NULL;
    h = curl_slist_append(h, "Content-Type: application/x-sentry-envelope");
    h = curl_slist_append(h, auth);
    h = curl_slist_append(h, "Expect:");
    char ua[96];
    snprintf(ua, sizeof ua, "moonlight-xr-report/%s", version ? version : "0");
    long retry = 0;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_USERAGENT, ua);
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)len);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_CAINFO, ca);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, sink);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, header_line);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &retry);
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
    return finish((int)rc, code, retry, rc != CURLE_OK ? curl_easy_strerror(rc) : "", info);
}
