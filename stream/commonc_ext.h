// Moonlight XR Native (lane wave4-apollo): what the fork adds to the vendored moonlight-common-c. GPLv3.
//
// The submodule is upstream's, which has no way to run one of Apollo's server commands: that is a
// packet of its own on the control stream, which only ControlStream.c can send. stream/CMakeLists.txt
// builds ControlStream.c with commonc_servercmd.inc appended (the submodule itself is never changed),
// which defines the function below in the library.
#pragma once
#include <stdint.h>

// Apollo's "execute server command" (ClassicOldSong's LiSendExecServerCmd): a reliable 4-byte packet
// {cmdId, 0, 0, 0} of type 0x3000 on the encrypted control stream. cmdId is the command's place in the
// <ServerCommand> list serverinfo gave. Returns 1 if the packet was handed to the connection, 0 if not
// (no control connection up, or not a Sunshine-family host with the encrypted control stream). There
// is no answer: the host runs the command, or has no such command or no permission, and says nothing.
int mlxrSendExecServerCmd(uint8_t cmdId);

// Artemis/Apollo-compatible negotiated UDP microphone stream (ClassicOldSong/moonlight-common-c PR #1).
// Enabled before LiStartConnection(); negotiates streamid=mic/0/0 + SS_ENC_MICROPHONE (0x08) only when the
// host offers a=rtpmap:96 opus/48000/1 in RTSP DESCRIBE and advertises mic encryption. The mic is optional:
// a refused or unparsable SETUP leaves it off and the stream goes on. Voice is only ever sent encrypted.
void mlxrMicSetEnabled(int enabled);
// Returns the bytes sent, or -1 (no negotiated encrypted mic stream, packet too big, or the send failed).
int mlxrSendMicrophoneOpusDataEx(const unsigned char* opusData, int opusLength, uint32_t frameDurationSamples);
int mlxrIsMicrophoneStreamActive(void);
// Pure packet builder (exposed for unit tests of header layout & AES-128-CBC encryption): always encrypts.
int mlxrMicBuildPacket(const unsigned char* opusData, int opusLength, uint16_t seq, uint32_t ts,
                       const unsigned char key[16], uint32_t riKeyId,
                       unsigned char* outBuf, int outCap);

// Native (lane streamtest-160): video packets by their RTP sequence numbers, for the stream test's packet loss
// (stream/commonc_rtpcount.inc, built into RtpVideoQueue.c). Off until turned on, before the stream starts; turning
// it on starts at zero.
void mlxrVideoPacketCount(int on);
void mlxrVideoPacketCounts(uint64_t* expected, uint64_t* received);
