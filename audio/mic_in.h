// Moonlight XR Native: microphone capture (PulseAudio / PipeWire) and Opus
// VOIP encoding for Artemis/Apollo-compatible microphone passthrough. GPLv3.
//
// Captures 48 kHz mono S16LE audio from the default (or named) PulseAudio
// source on the shared mlxr_pulse mainloop, buffers up to 240 ms (12 x 20 ms),
// encodes 960-sample (20 ms) Opus VOIP frames with in-band FEC enabled, and
// hands each encoded packet to the caller's send callback paced at 20 ms.
#ifndef MLXR_MIC_IN_H
#define MLXR_MIC_IN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MLXR_MIC_SAMPLE_RATE 48000
#define MLXR_MIC_CHANNELS 1
#define MLXR_MIC_FRAME_SAMPLES 960
#define MLXR_MIC_DEFAULT_BITRATE 24000

typedef struct MlxrMicIn MlxrMicIn;

typedef int (*MlxrMicSendFn)(const unsigned char* opusData, int opusLen, uint32_t frameSamples,
                             void* user);

typedef struct {
    const char* source;      // PulseAudio source name; NULL = default source
    const char* streamName;  // PipeWire / PulseAudio node name
    int bitrate;             // Opus target bitrate in bps (0 = MLXR_MIC_DEFAULT_BITRATE)
    bool noPulse;            // true in tests: caller feeds PCM via mlxr_mic_in_push_pcm()
    bool unpaced;            // true in tests: do not sleep 20 ms between frames
    MlxrMicSendFn send;      // called on the encoder thread for each encoded Opus packet
    void* user;
} MlxrMicInParams;

typedef struct {
    uint64_t packetsSent;
    uint64_t sendErrors;
    uint64_t encodeErrors;
    uint64_t samplesCaptured;
    uint64_t samplesTrimmed;
    float level;             // 0..1 recent RMS level
    int running;             // 1 while capture/encoder active
    int muted;
} MlxrMicInStats;

void mlxr_mic_in_params_default(MlxrMicInParams* p);

// Opens the Opus encoder, worker thread, and (unless noPulse) PulseAudio capture stream.
MlxrMicIn* mlxr_mic_in_open(const MlxrMicInParams* p, char* err, int errLen);
void mlxr_mic_in_close(MlxrMicIn* mi);

// Mutes/unmutes microphone transmission. While muted, captured PCM is discarded.
void mlxr_mic_in_set_muted(MlxrMicIn* mi, bool muted);
bool mlxr_mic_in_muted(const MlxrMicIn* mi);

// Pushes mono 48 kHz S16LE samples into the encoder queue (used by the PulseAudio
// read callback and by unit tests). Returns samples queued, or -1 on error.
int mlxr_mic_in_push_pcm(MlxrMicIn* mi, const int16_t* samples, size_t count);

// Current counters and level (any thread).
void mlxr_mic_in_stats(const MlxrMicIn* mi, MlxrMicInStats* out);

#ifdef __cplusplus
}
#endif
#endif
