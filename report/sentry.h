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

// POSTs the envelope: https only, no redirects, 10 s to connect and 20 s in all, the system's
// certificate store (none found: nothing is sent). 0, or -1 and a reason.
int mlxr_envelope_send(const char* dsn, const char* version, const char* body, size_t len, char* err, size_t ecap);

// 32 random hex digits
void mlxr_event_id(char out[33]);

#endif
