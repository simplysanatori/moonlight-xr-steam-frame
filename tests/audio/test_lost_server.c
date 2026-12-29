// The sound server goes away and comes back (PipeWire restarted): pulse_out.c and click.c against a stand in for
// libpulse, so no server is needed. While something still holds the dead connection (the click does for a whole
// session) the next stream gets a new one, and the click opens its own again at the next press.
#include "check.h"
#include "click.h"
#include "pulse_out.h"

#include <pulse/pulseaudio.h>

#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

// ---- the stand in ----

struct pa_threaded_mainloop {
    pthread_mutex_t lock;
};
struct pa_context {
    pa_context_state_t state;
    pa_context_notify_cb_t cb;
    void* user;
};
struct pa_stream {
    pa_context* ctx;
    pa_stream_state_t state;
    pa_stream_notify_cb_t cb;
    void* user;
    pa_buffer_attr attr;
};

static int gUp = 1;                                  // the server answers
static _Atomic int gLoops, gContexts, gStreams;      // alive
static _Atomic size_t gWritten;                      // bytes into live streams
static pa_stream* gLast[8];                          // the streams there are

pa_threaded_mainloop* pa_threaded_mainloop_new(void) {
    pa_threaded_mainloop* m = calloc(1, sizeof *m);
    pthread_mutex_init(&m->lock, NULL);
    gLoops++;
    return m;
}
void pa_threaded_mainloop_free(pa_threaded_mainloop* m) {
    pthread_mutex_destroy(&m->lock);
    free(m);
    gLoops--;
}
int pa_threaded_mainloop_start(pa_threaded_mainloop* m) { return 0; }
void pa_threaded_mainloop_stop(pa_threaded_mainloop* m) {}
void pa_threaded_mainloop_lock(pa_threaded_mainloop* m) { pthread_mutex_lock(&m->lock); }
void pa_threaded_mainloop_unlock(pa_threaded_mainloop* m) { pthread_mutex_unlock(&m->lock); }
pa_mainloop_api* pa_threaded_mainloop_get_api(pa_threaded_mainloop* m) { return NULL; }

pa_proplist* pa_proplist_new(void) { return (pa_proplist*) &gUp; }
void pa_proplist_free(pa_proplist* p) {}
int pa_proplist_sets(pa_proplist* p, const char* key, const char* value) { return 0; }
const char* pa_strerror(int error) { return "stand in"; }
void pa_operation_unref(pa_operation* o) {}

static void contextTo(pa_context* c, pa_context_state_t to) {
    if (c->state != to) {
        c->state = to;
        if (c->cb != NULL) c->cb(c, c->user);
    }
}
pa_context* pa_context_new_with_proplist(pa_mainloop_api* api, const char* name, const pa_proplist* p) {
    gContexts++;
    return calloc(1, sizeof(pa_context));
}
void pa_context_unref(pa_context* c) {
    free(c);
    gContexts--;
}
void pa_context_set_state_callback(pa_context* c, pa_context_notify_cb_t cb, void* user) {
    c->cb = cb;
    c->user = user;
}
int pa_context_connect(pa_context* c, const char* server, pa_context_flags_t flags, const pa_spawn_api* api) {
    contextTo(c, gUp ? PA_CONTEXT_READY : PA_CONTEXT_FAILED);
    return 0;
}
void pa_context_disconnect(pa_context* c) { contextTo(c, PA_CONTEXT_TERMINATED); }
pa_context_state_t pa_context_get_state(const pa_context* c) { return c->state; }
int pa_context_errno(const pa_context* c) { return 0; }

pa_stream* pa_stream_new_with_proplist(pa_context* c, const char* name, const pa_sample_spec* ss,
                                       const pa_channel_map* map, pa_proplist* p) {
    pa_stream* s = calloc(1, sizeof *s);
    s->ctx = c;
    gStreams++;
    for (int i = 0; i < 8; i++) {
        if (gLast[i] == NULL) {
            gLast[i] = s;
            break;
        }
    }
    return s;
}
void pa_stream_unref(pa_stream* s) {
    for (int i = 0; i < 8; i++) {
        if (gLast[i] == s) gLast[i] = NULL;
    }
    free(s);
    gStreams--;
}
void pa_stream_set_write_callback(pa_stream* s, pa_stream_request_cb_t cb, void* user) {}
void pa_stream_set_underflow_callback(pa_stream* s, pa_stream_notify_cb_t cb, void* user) {}
void pa_stream_set_state_callback(pa_stream* s, pa_stream_notify_cb_t cb, void* user) {
    s->cb = cb;
    s->user = user;
}
int pa_stream_connect_playback(pa_stream* s, const char* dev, const pa_buffer_attr* attr, pa_stream_flags_t flags,
                               const pa_cvolume* volume, pa_stream* sync) {
    if (s->ctx->state != PA_CONTEXT_READY) return -1;
    s->attr = *attr;
    s->state = PA_STREAM_READY;
    return 0;
}
int pa_stream_disconnect(pa_stream* s) { return 0; }
pa_stream_state_t pa_stream_get_state(const pa_stream* s) { return s->state; }
const pa_buffer_attr* pa_stream_get_buffer_attr(pa_stream* s) { return &s->attr; }
size_t pa_stream_writable_size(const pa_stream* s) { return s->attr.tlength; }
int pa_stream_write(pa_stream* s, const void* data, size_t bytes, pa_free_cb_t cb, int64_t offset, pa_seek_mode_t mode) {
    gWritten += bytes;
    return 0;
}
int pa_stream_get_latency(pa_stream* s, pa_usec_t* usec, int* negative) { return -1; }
pa_operation* pa_stream_flush(pa_stream* s, pa_stream_success_cb_t cb, void* user) { return NULL; }
pa_operation* pa_stream_cork(pa_stream* s, int cork, pa_stream_success_cb_t cb, void* user) { return NULL; }

// The server dies: its streams fail, then the connection, as libpulse says it
static void serverDies(pa_threaded_mainloop* loop, pa_context* ctx) {
    pa_threaded_mainloop_lock(loop);
    for (int i = 0; i < 8; i++) {
        if (gLast[i] != NULL && gLast[i]->ctx == ctx) {
            gLast[i]->state = PA_STREAM_FAILED;
            if (gLast[i]->cb != NULL) gLast[i]->cb(gLast[i], gLast[i]->user);
        }
    }
    contextTo(ctx, PA_CONTEXT_FAILED);
    pa_threaded_mainloop_unlock(loop);
}

// ---- the tests ----

static void testSharedConnection(void) {
    char err[160];
    pa_threaded_mainloop *a, *b, *c, *d;
    pa_context *ca, *cb, *cc, *cd;
    CHECK(mlxr_pulse_acquire(&a, &ca, err, sizeof err) == 0);
    CHECK(mlxr_pulse_acquire(&b, &cb, err, sizeof err) == 0);
    CHECK(a == b && ca == cb && gContexts == 1);
    serverDies(a, ca);
    // The stream lets go of the dead one and opens again; the click still holds it
    mlxr_pulse_release(b);
    CHECK(gContexts == 1);
    if (mlxr_pulse_acquire(&c, &cc, err, sizeof err) != 0) {
        CHECK(!"a new connection while the dead one is still held");
        mlxr_pulse_release(a);
        return;
    }
    CHECK(c != a && pa_context_get_state(cc) == PA_CONTEXT_READY && gContexts == 2);
    CHECK(mlxr_pulse_acquire(&d, &cd, err, sizeof err) == 0 && d == c && cd == cc && gContexts == 2);
    // Each holder gives back its own
    mlxr_pulse_release(a);
    CHECK(gContexts == 1 && gLoops == 1 && pa_context_get_state(cc) == PA_CONTEXT_READY);
    mlxr_pulse_release(c);
    CHECK(gContexts == 1);
    mlxr_pulse_release(d);
    CHECK(gContexts == 0 && gLoops == 0);
    // No server at all: an error, nothing kept
    gUp = 0;
    CHECK(mlxr_pulse_acquire(&a, &ca, err, sizeof err) == -1 && gContexts == 0 && gLoops == 0);
    gUp = 1;
}

static size_t press(void) {
    size_t before = gWritten;
    mlxr_click_play(MLXR_CLICK_PRESS);
    for (int i = 0; i < 200 && gWritten == before; i++) usleep(5000);
    return gWritten - before;
}

static void testClick(void) {
    char err[160];
    CHECK(mlxr_click_init(NULL, err, sizeof err) == 0);
    CHECK(press() > 0);
    // The stream's sink, on the same connection
    MlxrPulseOutParams p;
    mlxr_pulse_out_params_default(&p);
    MlxrPulseOut* game = mlxr_pulse_out_open(&p, err, sizeof err);
    CHECK(game != NULL && gContexts == 1 && gStreams == 2);
    pa_threaded_mainloop* loop;
    pa_context* ctx;
    CHECK(mlxr_pulse_acquire(&loop, &ctx, err, sizeof err) == 0);
    serverDies(loop, ctx);
    mlxr_pulse_release(loop);
    // A reconnect before any press: the stream has sound again
    mlxr_pulse_out_close(game);
    game = mlxr_pulse_out_open(&p, err, sizeof err);
    CHECK(game != NULL && gContexts == 2);
    // The click's next press is heard, and lets go of the dead connection
    CHECK(press() > 0);
    CHECK(gContexts == 1 && gStreams == 2);
    CHECK(press() > 0);
    mlxr_pulse_out_close(game);
    mlxr_click_shutdown();
    CHECK(gContexts == 0 && gLoops == 0 && gStreams == 0);
}

int main(void) {
    testSharedConnection();
    testClick();
    return checksDone("audio_lost_server");
}
