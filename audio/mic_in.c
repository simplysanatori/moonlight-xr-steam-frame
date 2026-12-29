// Moonlight XR Native: PulseAudio/PipeWire microphone capture + Opus VOIP encoder.
// Encoder configuration matches Artemis (ClassicOldSong/moonlight-android). The capture clock paces
// the sends: a frame is encoded and sent as soon as 20 ms of audio is in, so there is no second clock
// to drift against the device's. GPLv3.
#include "mic_in.h"

#include "pulse_out.h"

#include <math.h>
#include <opus/opus.h>
#include <pthread.h>
#include <pulse/pulseaudio.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIC_MAX_ENCODED_PACKET 1024
// The worker sends each frame as it completes, so a backlog only builds while it is held up (a slow
// send). Then audio older than 4 frames (80 ms) is dropped, so the latency does not stay behind; the
// newest delivery is always kept whole, so a large capture chunk is never cut.
#define MIC_MAX_BUFFERED_SAMPLES (MLXR_MIC_FRAME_SAMPLES * MLXR_MIC_MAX_BACKLOG_FRAMES)

struct MlxrMicIn {
    pa_threaded_mainloop* loop;
    pa_context* ctx;
    pa_stream* stream;
    OpusEncoder* enc;

    MlxrMicSendFn send;
    MlxrMicLogFn log;
    void* user;
    bool noPulse;

    pthread_t worker;
    bool workerRunning;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    bool stop;

    int16_t* pcm;
    size_t pcmCount;
    size_t pcmCap;

    _Atomic int muted;
    _Atomic int dead;
    char lostWhy[128];
    _Atomic uint64_t packetsSent;
    _Atomic uint64_t sendErrors;
    _Atomic uint64_t encodeErrors;
    _Atomic uint64_t samplesCaptured;
    _Atomic uint64_t samplesTrimmed;
    _Atomic float level;
};

static void fail(char* err, int errLen, const char* msg) {
    if (err != NULL && errLen > 0) {
        snprintf(err, (size_t)errLen, "%s", msg);
    }
}

void mlxr_mic_in_params_default(MlxrMicInParams* p) {
    memset(p, 0, sizeof(*p));
    p->streamName = "Moonlight XR Microphone";
    p->bitrate = MLXR_MIC_DEFAULT_BITRATE;
}

static void* workerMain(void* arg) {
    MlxrMicIn* mi = (MlxrMicIn*)arg;
    int16_t frame[MLXR_MIC_FRAME_SAMPLES];
    unsigned char encoded[MIC_MAX_ENCODED_PACKET];

    for (;;) {
        pthread_mutex_lock(&mi->lock);
        while (!mi->stop && mi->pcmCount < MLXR_MIC_FRAME_SAMPLES) {
            pthread_cond_wait(&mi->cond, &mi->lock);
        }
        if (mi->stop) {
            pthread_mutex_unlock(&mi->lock);
            break;
        }
        memcpy(frame, mi->pcm, sizeof(frame));
        mi->pcmCount -= MLXR_MIC_FRAME_SAMPLES;
        if (mi->pcmCount > 0) {
            memmove(mi->pcm, mi->pcm + MLXR_MIC_FRAME_SAMPLES, mi->pcmCount * sizeof(int16_t));
        }
        pthread_mutex_unlock(&mi->lock);

        if (atomic_load(&mi->muted)) {
            atomic_store(&mi->level, 0.0f);
            continue;
        }

        double sumSq = 0.0;
        for (int i = 0; i < MLXR_MIC_FRAME_SAMPLES; i++) {
            double s = (double)frame[i] / 32768.0;
            sumSq += s * s;
        }
        float rms = (float)sqrt(sumSq / (double)MLXR_MIC_FRAME_SAMPLES);
        atomic_store(&mi->level, rms);

        int n = opus_encode(mi->enc, frame, MLXR_MIC_FRAME_SAMPLES, encoded, (opus_int32)sizeof(encoded));
        if (n <= 0) {
            atomic_fetch_add(&mi->encodeErrors, 1);
            continue;
        }
        if (mi->send != NULL) {
            if (mi->send(encoded, n, MLXR_MIC_FRAME_SAMPLES, mi->user) >= 0) {
                atomic_fetch_add(&mi->packetsSent, 1);
            } else {
                atomic_fetch_add(&mi->sendErrors, 1);
            }
        }
    }
    return NULL;
}

int mlxr_mic_in_push_pcm(MlxrMicIn* mi, const int16_t* samples, size_t count) {
    if (mi == NULL || samples == NULL || count == 0) return 0;
    if (atomic_load(&mi->muted)) {
        atomic_store(&mi->level, 0.0f);
        return 0;
    }

    pthread_mutex_lock(&mi->lock);
    if (mi->stop) {
        pthread_mutex_unlock(&mi->lock);
        return 0;
    }
    size_t need = mi->pcmCount + count;
    if (need > mi->pcmCap) {
        size_t cap = mi->pcmCap == 0 ? MLXR_MIC_FRAME_SAMPLES * 4 : mi->pcmCap;
        while (cap < need) cap *= 2;
        int16_t* resized = (int16_t*)realloc(mi->pcm, cap * sizeof(int16_t));
        if (resized == NULL) {
            pthread_mutex_unlock(&mi->lock);
            return -1;
        }
        mi->pcm = resized;
        mi->pcmCap = cap;
    }
    memcpy(mi->pcm + mi->pcmCount, samples, count * sizeof(int16_t));
    mi->pcmCount += count;
    atomic_fetch_add(&mi->samplesCaptured, count);
    size_t keep = count > MIC_MAX_BUFFERED_SAMPLES ? count : MIC_MAX_BUFFERED_SAMPLES;
    if (mi->pcmCount > keep) {
        size_t trim = mi->pcmCount - keep;
        memmove(mi->pcm, mi->pcm + trim, keep * sizeof(int16_t));
        mi->pcmCount = keep;
        atomic_fetch_add(&mi->samplesTrimmed, trim);
    }
    if (mi->pcmCount >= MLXR_MIC_FRAME_SAMPLES) {
        pthread_cond_signal(&mi->cond);
    }
    pthread_mutex_unlock(&mi->lock);
    return (int)count;
}

static void readCallback(pa_stream* s, size_t nbytes, void* userdata) {
    (void)nbytes;
    MlxrMicIn* mi = (MlxrMicIn*)userdata;
    for (;;) {
        const void* data = NULL;
        size_t avail = 0;
        if (pa_stream_peek(s, &data, &avail) < 0 || avail == 0) break;
        if (data != NULL && avail >= sizeof(int16_t)) {
            mlxr_mic_in_push_pcm(mi, (const int16_t*)data, avail / sizeof(int16_t));
        }
        pa_stream_drop(s);
    }
}

// Runs on the Pulse mainloop. mlxr_mic_in_close() takes this callback off before it disconnects, so
// either state here means the capture went away under us (PipeWire restarted, the source vanished).
// Not reopened: the shared connection is usually gone too, and the stream goes on without the mic.
static void stateCallback(pa_stream* s, void* userdata) {
    MlxrMicIn* mi = (MlxrMicIn*)userdata;
    pa_stream_state_t st = pa_stream_get_state(s);
    if (st == PA_STREAM_FAILED || st == PA_STREAM_TERMINATED) {
        if (atomic_exchange(&mi->dead, 1) == 0) {
            if (st == PA_STREAM_FAILED) {
                snprintf(mi->lostWhy, sizeof(mi->lostWhy), "capture stream failed: %s",
                         pa_strerror(pa_context_errno(pa_stream_get_context(s))));
            } else {
                snprintf(mi->lostWhy, sizeof(mi->lostWhy), "capture stream ended");
            }
            if (mi->log != NULL) mi->log(mi->lostWhy, mi->user);
        }
    }
}

MlxrMicIn* mlxr_mic_in_open(const MlxrMicInParams* p, char* err, int errLen) {
    if (p == NULL) {
        fail(err, errLen, "missing mic params");
        return NULL;
    }
    MlxrMicIn* mi = (MlxrMicIn*)calloc(1, sizeof(*mi));
    if (mi == NULL) {
        fail(err, errLen, "out of memory");
        return NULL;
    }
    mi->send = p->send;
    mi->log = p->log;
    mi->user = p->user;
    mi->noPulse = p->noPulse;
    pthread_mutex_init(&mi->lock, NULL);
    pthread_cond_init(&mi->cond, NULL);

    int opusErr = OPUS_OK;
    mi->enc = opus_encoder_create(MLXR_MIC_SAMPLE_RATE, MLXR_MIC_CHANNELS, OPUS_APPLICATION_VOIP, &opusErr);
    if (mi->enc == NULL || opusErr != OPUS_OK) {
        fail(err, errLen, opus_strerror(opusErr));
        mlxr_mic_in_close(mi);
        return NULL;
    }
    int bitrate = p->bitrate > 0 ? p->bitrate : MLXR_MIC_DEFAULT_BITRATE;
    opus_encoder_ctl(mi->enc, OPUS_SET_BITRATE(bitrate));
    opus_encoder_ctl(mi->enc, OPUS_SET_VBR(1));
    opus_encoder_ctl(mi->enc, OPUS_SET_COMPLEXITY(10));
    opus_encoder_ctl(mi->enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(mi->enc, OPUS_SET_LSB_DEPTH(16));
    opus_encoder_ctl(mi->enc, OPUS_SET_DTX(0));
    opus_encoder_ctl(mi->enc, OPUS_SET_INBAND_FEC(1));
    opus_encoder_ctl(mi->enc, OPUS_SET_PACKET_LOSS_PERC(5));
    opus_encoder_ctl(mi->enc, OPUS_SET_EXPERT_FRAME_DURATION(OPUS_FRAMESIZE_20_MS));

    if (pthread_create(&mi->worker, NULL, workerMain, mi) != 0) {
        fail(err, errLen, "failed to create microphone encoder thread");
        mlxr_mic_in_close(mi);
        return NULL;
    }
    mi->workerRunning = true;

    if (!mi->noPulse) {
        if (mlxr_pulse_acquire(&mi->loop, &mi->ctx, err, errLen) != 0) {
            mi->loop = NULL;
            mi->ctx = NULL;
            mlxr_mic_in_close(mi);
            return NULL;
        }
        pa_sample_spec ss = {
            .format = PA_SAMPLE_S16LE,
            .rate = MLXR_MIC_SAMPLE_RATE,
            .channels = MLXR_MIC_CHANNELS,
        };
        pa_proplist* props = pa_proplist_new();
        pa_proplist_sets(props, PA_PROP_MEDIA_ROLE, "phone");
        const char* name = p->streamName != NULL ? p->streamName : "Moonlight XR Microphone";
        pa_proplist_sets(props, "node.name", name);

        pa_threaded_mainloop_lock(mi->loop);
        mi->stream = pa_stream_new_with_proplist(mi->ctx, name, &ss, NULL, props);
        pa_proplist_free(props);
        if (mi->stream == NULL) {
            fail(err, errLen, pa_strerror(pa_context_errno(mi->ctx)));
            pa_threaded_mainloop_unlock(mi->loop);
            mlxr_mic_in_close(mi);
            return NULL;
        }
        pa_stream_set_read_callback(mi->stream, readCallback, mi);
        pa_stream_set_state_callback(mi->stream, stateCallback, mi);

        pa_buffer_attr ba;
        ba.maxlength = (uint32_t)-1;
        ba.tlength = (uint32_t)-1;
        ba.prebuf = (uint32_t)-1;
        ba.minreq = (uint32_t)-1;
        ba.fragsize = (uint32_t)(MLXR_MIC_FRAME_SAMPLES * sizeof(int16_t));

        int rc = pa_stream_connect_record(mi->stream, p->source, &ba, PA_STREAM_ADJUST_LATENCY);
        if (rc < 0) {
            fail(err, errLen, pa_strerror(pa_context_errno(mi->ctx)));
            pa_stream_unref(mi->stream);
            mi->stream = NULL;
            pa_threaded_mainloop_unlock(mi->loop);
            mlxr_mic_in_close(mi);
            return NULL;
        }
        pa_threaded_mainloop_unlock(mi->loop);
    }

    return mi;
}

void mlxr_mic_in_close(MlxrMicIn* mi) {
    if (mi == NULL) return;
    if (mi->loop != NULL) {
        pa_threaded_mainloop_lock(mi->loop);
        if (mi->stream != NULL) {
            pa_stream_set_read_callback(mi->stream, NULL, NULL);
            pa_stream_set_state_callback(mi->stream, NULL, NULL);
            pa_stream_disconnect(mi->stream);
            pa_stream_unref(mi->stream);
            mi->stream = NULL;
        }
        pa_threaded_mainloop_unlock(mi->loop);
        mlxr_pulse_release(mi->loop);
        mi->loop = NULL;
        mi->ctx = NULL;
    }
    if (mi->workerRunning) {
        pthread_mutex_lock(&mi->lock);
        mi->stop = true;
        pthread_cond_broadcast(&mi->cond);
        pthread_mutex_unlock(&mi->lock);
        pthread_join(mi->worker, NULL);
        mi->workerRunning = false;
    }
    if (mi->enc != NULL) {
        opus_encoder_destroy(mi->enc);
        mi->enc = NULL;
    }
    free(mi->pcm);
    pthread_mutex_destroy(&mi->lock);
    pthread_cond_destroy(&mi->cond);
    free(mi);
}

void mlxr_mic_in_set_muted(MlxrMicIn* mi, bool muted) {
    if (mi == NULL) return;
    atomic_store(&mi->muted, muted ? 1 : 0);
    if (muted) {
        pthread_mutex_lock(&mi->lock);
        mi->pcmCount = 0;
        pthread_mutex_unlock(&mi->lock);
        atomic_store(&mi->level, 0.0f);
    }
}

bool mlxr_mic_in_muted(const MlxrMicIn* mi) {
    return mi != NULL && atomic_load(&mi->muted) != 0;
}

void mlxr_mic_in_stats(const MlxrMicIn* mi, MlxrMicInStats* out) {
    memset(out, 0, sizeof(*out));
    if (mi == NULL) return;
    out->packetsSent = atomic_load(&mi->packetsSent);
    out->sendErrors = atomic_load(&mi->sendErrors);
    out->encodeErrors = atomic_load(&mi->encodeErrors);
    out->samplesCaptured = atomic_load(&mi->samplesCaptured);
    out->samplesTrimmed = atomic_load(&mi->samplesTrimmed);
    out->level = atomic_load(&mi->level);
    out->muted = atomic_load(&mi->muted);
    out->running = mi->workerRunning && !atomic_load(&mi->dead);
}
