// Unit test for audio/mic_in.c: 48 kHz mono Opus VOIP encoding, mute, and queue trim. GPLv3.
#include "mic_in.h"

#include <math.h>
#include <opus/opus.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

typedef struct {
    pthread_mutex_t lock;
    int count;
    int lastLen;
    uint32_t lastFrameSamples;
    unsigned char pkt[16][1024];
    int pktLen[16];
} Sink;

static int onPacket(const unsigned char* data, int len, uint32_t frameSamples, void* user) {
    Sink* s = (Sink*)user;
    pthread_mutex_lock(&s->lock);
    if (s->count < 16 && len > 0 && len <= 1024) {
        memcpy(s->pkt[s->count], data, (size_t)len);
        s->pktLen[s->count] = len;
    }
    s->count++;
    s->lastLen = len;
    s->lastFrameSamples = frameSamples;
    pthread_mutex_unlock(&s->lock);
    return len;
}

static int waitCount(Sink* s, int want, int timeoutMs) {
    for (int i = 0; i < timeoutMs; i++) {
        pthread_mutex_lock(&s->lock);
        int c = s->count;
        pthread_mutex_unlock(&s->lock);
        if (c >= want) return c;
        usleep(1000);
    }
    pthread_mutex_lock(&s->lock);
    int c = s->count;
    pthread_mutex_unlock(&s->lock);
    return c;
}

int main(void) {
    Sink sink;
    memset(&sink, 0, sizeof(sink));
    pthread_mutex_init(&sink.lock, NULL);

    MlxrMicInParams p;
    mlxr_mic_in_params_default(&p);
    p.noPulse = true;
    p.unpaced = true;
    p.send = onPacket;
    p.user = &sink;

    char err[128] = "";
    MlxrMicIn* mi = mlxr_mic_in_open(&p, err, sizeof(err));
    CHECK(mi != NULL);

    // Push 5 frames (100 ms) of a 440 Hz tone
    int16_t pcm[MLXR_MIC_FRAME_SAMPLES * 5];
    for (int i = 0; i < MLXR_MIC_FRAME_SAMPLES * 5; i++) {
        pcm[i] = (int16_t)(12000.0 * sin(2.0 * 3.14159265358979323846 * 440.0 * (double)i / 48000.0));
    }
    CHECK(mlxr_mic_in_push_pcm(mi, pcm, MLXR_MIC_FRAME_SAMPLES * 5) == MLXR_MIC_FRAME_SAMPLES * 5);
    CHECK(waitCount(&sink, 5, 2000) == 5);
    CHECK(sink.lastFrameSamples == MLXR_MIC_FRAME_SAMPLES);

    // Decode encoded packets with libopus to prove valid VOIP Opus bitstream
    int oerr = 0;
    OpusDecoder* dec = opus_decoder_create(MLXR_MIC_SAMPLE_RATE, MLXR_MIC_CHANNELS, &oerr);
    CHECK(dec != NULL && oerr == OPUS_OK);
    double energy = 0.0;
    int16_t out[MLXR_MIC_FRAME_SAMPLES];
    for (int i = 0; i < 5; i++) {
        int n = opus_decode(dec, sink.pkt[i], sink.pktLen[i], out, MLXR_MIC_FRAME_SAMPLES, 0);
        CHECK(n == MLXR_MIC_FRAME_SAMPLES);
        for (int j = 0; j < n; j++) energy += fabs((double)out[j]);
    }
    opus_decoder_destroy(dec);
    CHECK(energy > 1e6);

    MlxrMicInStats st;
    mlxr_mic_in_stats(mi, &st);
    CHECK(st.packetsSent == 5);
    CHECK(st.encodeErrors == 0);
    CHECK(st.sendErrors == 0);
    CHECK(st.level > 0.05f);
    CHECK(st.running == 1);
    CHECK(st.muted == 0);

    // Mute drops incoming PCM and clears level
    mlxr_mic_in_set_muted(mi, true);
    CHECK(mlxr_mic_in_muted(mi));
    CHECK(mlxr_mic_in_push_pcm(mi, pcm, MLXR_MIC_FRAME_SAMPLES * 2) == 0);
    usleep(20000);
    mlxr_mic_in_stats(mi, &st);
    CHECK(st.packetsSent == 5);
    CHECK(st.muted == 1);
    CHECK(st.level == 0.0f);

    mlxr_mic_in_close(mi);
    pthread_mutex_destroy(&sink.lock);
    printf("test_mic_in: ok\n");
    return 0;
}
