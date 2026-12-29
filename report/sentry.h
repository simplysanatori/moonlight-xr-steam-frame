// A Sentry envelope, built by hand, and its one POST with libcurl. The event holds only the fields this
// file writes (no operating system context, user, server name, modules, sessions or breadcrumbs): what
// "See What's Sent" shows is what goes. GPLv3.
#ifndef MLXR_REPORT_SENTRY_H
#define MLXR_REPORT_SENTRY_H

#include <stddef.h>

// The DSN this build was configured with (MLXR_SENTRY_DSN_FILE, never in the repository), "" for none
const char* mlxr_sentry_dsn(void);

typedef struct {
    char key[64];        // the public key
    char host[256];      // host[:port]
    char path[256];      // "" or "/prefix"
    char project[32];
} MlxrDsn;
// Only https DSNs are accepted. 0, or -1.
int mlxr_dsn_parse(const char* dsn, MlxrDsn* out);
// https://host/path/api/project/envelope/
void mlxr_dsn_envelope_url(const MlxrDsn* d, char* out, size_t cap);
// "Sentry sentry_version=7, sentry_key=..., sentry_client=moonlight-xr-report/<version>"
void mlxr_dsn_auth_header(const MlxrDsn* d, const char* version, char* out, size_t cap);

// ---- JSON ----------------------------------------------------------------------------------------
typedef struct {
    char* p;
    size_t n, cap;
    int need_comma;
} MlxrJson;
void mlxr_json_raw(MlxrJson* j, const char* s);
// A JSON string; invalid UTF-8 becomes U+FFFD
void mlxr_json_str(MlxrJson* j, const char* s);
void mlxr_json_key(MlxrJson* j, const char* key);   // "key": (with a comma before when needed)
void mlxr_json_kv(MlxrJson* j, const char* key, const char* value);
void mlxr_json_open(MlxrJson* j, char c);           // '{' or '['
void mlxr_json_close(MlxrJson* j, char c);
void mlxr_json_item(MlxrJson* j);                   // a comma before an array item when needed

typedef struct {
    const char* name;          // "report.txt"
    const char* content_type;  // "text/plain"
    const char* data;
    size_t size;
} MlxrAttachment;

// header + event + attachments, as Sentry's envelope format has them. A new string.
char* mlxr_envelope_build(const char* event_id, const char* event_json, const MlxrAttachment* att, int natt, size_t* len);

// How a send ended. The UI says one of these in its own words; the curl text only goes to the log.
typedef enum {
    MLXR_SEND_OK = 0,
    MLXR_SEND_OFFLINE,        // no network, no name lookup, no connection, no certificate store
    MLXR_SEND_TIMEOUT,        // Sentry did not answer in time, or answered 5xx
    MLXR_SEND_RATE_LIMITED,   // HTTP 429 (Retry-After kept), or our own limits
    MLXR_SEND_REJECTED,       // any other HTTP answer (400, 401, 403, 413...)
    MLXR_SEND_ALREADY,        // this report was sent before (report.h)
    MLXR_SEND_NO_DSN,         // this build cannot send
    MLXR_SEND_UNREADABLE,     // Send Saved Reports: nothing went, what was kept can't be read
} MlxrSendResult;
typedef struct {
    long http;                // the HTTP status (0 for none)
    long retry_after;         // seconds to wait (RATE_LIMITED)
    char why[200];            // for the log
} MlxrSendInfo;
// The result for a curl code (0 for CURLE_OK) and an HTTP status
MlxrSendResult mlxr_send_result(int curl_code, long http);
// Seconds left of a rate limit Sentry asked for (Retry-After), 0 for none. Kept in the state dir
// (crash.h's), so the VR client, mlxr-cli and the flat launcher all keep to it.
long mlxr_send_wait_seconds(void);
void mlxr_send_set_wait(long seconds);

// curl_global_init, once (call at start; the senders call it too)
void mlxr_report_global_init(void);

// POSTs the envelope: https only, no redirects, 10 s to connect and 20 s in all, the system's
// certificate store (none found: nothing is sent). Waits out a Retry-After without asking.
#ifdef MLXR_REPORT_TEST_HOOKS
// Tests only: answers in place of the network (a curl code; the HTTP status and Retry-After seconds), and the
// build then counts as one that can send
extern int (*mlxr_send_test_answer)(const char* body, size_t len, long* http, long* retry);
#endif
MlxrSendResult mlxr_envelope_send(const char* dsn, const char* version, const char* body, size_t len, MlxrSendInfo* info);

// 32 random hex digits
void mlxr_event_id(char out[33]);

#endif
