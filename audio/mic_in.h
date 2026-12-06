// Moonlight XR Native: microphone capture (PulseAudio / PipeWire) and Opus
// VOIP encoding for Artemis/Apollo-compatible microphone passthrough. GPLv3.
//
// Captures 48 kHz mono S16LE audio from the default (or named) PulseAudio
// source on the shared mlxr_pulse mainloop, encodes 960-sample (20 ms) Opus VOIP
// frames with in-band FEC enabled as soon as each is captured (the capture clock
// paces the sends), and hands each encoded packet to the caller's send callback.
// A backlog (only while sends are held up) is cut to the newest 80 ms, or the
// newest delivery when that is longer.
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
#define MLXR_MIC_MAX_BACKLOG_FRAMES 4

typedef struct MlxrMicIn MlxrMicIn;

// Returns >= 0 when the packet went out, < 0 when it did not (counted in sendErrors).
typedef int (*MlxrMicSendFn)(const unsigned char* opusData, int opusLen, uint32_t frameSamples,
                             void* user);
// One line for the log, e.g. that the capture stream failed (called on the Pulse thread).
typedef void (*MlxrMicLogFn)(const char* msg, void* user);

typedef struct {
    const char* source;      // PulseAudio source name; NULL = default source
    const char* streamName;  // PipeWire / PulseAudio node name
    int bitrate;             // Opus target bitrate in bps (0 = MLXR_MIC_DEFAULT_BITRATE)
    bool noPulse;            // true in tests: caller feeds PCM via mlxr_mic_in_push_pcm()
    MlxrMicSendFn send;      // called on the encoder thread for each encoded Opus packet
    MlxrMicLogFn log;        // optional: capture problems worth a log line
    void* user;              // passed to send and log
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
