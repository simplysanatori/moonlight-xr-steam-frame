// Moonlight XR Native: Artemis/Apollo-compatible UDP microphone stream for
// moonlight-common-c (matches ClassicOldSong/moonlight-common-c PR #1). GPLv3.
//
// Built as part of the moonlight-common-c target (stream/CMakeLists.txt) without
// modifying the upstream submodule.
#include "Limelight-internal.h"
#include "PlatformSockets.h"
#include "commonc_ext.h"

#include <string.h>

#define MIC_IV_LEN 16
#define MIC_HEADER_FLAGS 0x00
#define MIC_DEFAULT_FRAME_DURATION_SAMPLES 960
#define MIC_PACKET_MAGIC 0x12345678u
#define MIC_PACKET_TYPE_OPUS 0x61u
#define MAX_MIC_PACKET_SIZE 1400
#define SS_ENC_MICROPHONE 0x08u

uint16_t MicPortNumber = 0;
SS_PING MicPingPayload;
int g_mlxrMicEnabled = 0;

static SOCKET micSocket = INVALID_SOCKET;
static PPLT_CRYPTO_CONTEXT micEncryptionCtx = NULL;
static uint32_t micRiKeyId = 0;
static uint16_t micSequenceNumber = 0;
static uint32_t micTimestamp = 0;

#pragma pack(push, 1)
typedef struct _MICROPHONE_PACKET_HEADER {
    uint8_t flags;
    uint8_t packetType;
    uint16_t sequenceNumber;
    uint32_t timestamp;
    uint32_t ssrc;
} MICROPHONE_PACKET_HEADER;
#pragma pack(pop)

void mlxrMicSetEnabled(int enabled) {
    g_mlxrMicEnabled = enabled ? 1 : 0;
}

int initializeMicrophoneStream(void) {
    if (micSocket != INVALID_SOCKET) {
        return 0;
    }
    micEncryptionCtx = PltCreateCryptoContext();
    if (micEncryptionCtx == NULL) {
        return -1;
    }
    memcpy(&micRiKeyId, StreamConfig.remoteInputAesIv, sizeof(micRiKeyId));
    micRiKeyId = BE32(micRiKeyId);
    micSequenceNumber = 0;
    micTimestamp = 0;

    micSocket = bindUdpSocket(RemoteAddr.ss_family, &LocalAddr, AddrLen, 0, SOCK_QOS_TYPE_AUDIO);
    if (micSocket == INVALID_SOCKET) {
        PltDestroyCryptoContext(micEncryptionCtx);
        micEncryptionCtx = NULL;
        return LastSocketFail();
    }
    return 0;
}

void destroyMicrophoneStream(void) {
    if (micSocket != INVALID_SOCKET) {
        closeSocket(micSocket);
        micSocket = INVALID_SOCKET;
    }
    if (micEncryptionCtx != NULL) {
        PltDestroyCryptoContext(micEncryptionCtx);
        micEncryptionCtx = NULL;
    }
    micRiKeyId = 0;
    micSequenceNumber = 0;
    micTimestamp = 0;
    MicPortNumber = 0;
    memset(&MicPingPayload, 0, sizeof(MicPingPayload));
}

int mlxrMicBuildPacket(const unsigned char* opusData, int opusLength, uint16_t seq, uint32_t ts,
                       int encrypted, const unsigned char key[16], uint32_t riKeyId,
                       unsigned char* outBuf, int outCap) {
    MICROPHONE_PACKET_HEADER header;
    if (opusData == NULL || opusLength <= 0 || outBuf == NULL || outCap < (int)sizeof(header)) {
        return -1;
    }
    if (opusLength > MAX_MIC_PACKET_SIZE - (int)sizeof(header)) {
        return -1;
    }

    memset(&header, 0, sizeof(header));
    header.flags = MIC_HEADER_FLAGS;
    header.packetType = MIC_PACKET_TYPE_OPUS;
    header.sequenceNumber = LE16(seq);
    header.timestamp = LE32(ts);
    header.ssrc = LE32(MIC_PACKET_MAGIC);

    if (encrypted) {
        PPLT_CRYPTO_CONTEXT ctx = micEncryptionCtx != NULL ? micEncryptionCtx : PltCreateCryptoContext();
        int ownCtx = (ctx != micEncryptionCtx);
        if (ctx == NULL || key == NULL) {
            return -1;
        }
        unsigned char iv[MIC_IV_LEN] = {0};
        unsigned char encryptedData[ROUND_TO_PKCS7_PADDED_LEN(MAX_MIC_PACKET_SIZE)];
        int encryptedLength = (int)sizeof(encryptedData);
        uint32_t ivSeq = BE32(riKeyId + seq);
        memcpy(iv, &ivSeq, sizeof(ivSeq));

        bool ok = PltEncryptMessage(ctx,
                                    ALGORITHM_AES_CBC,
                                    CIPHER_FLAG_RESET_IV | CIPHER_FLAG_FINISH,
                                    (unsigned char*)key,
                                    16,
                                    iv, sizeof(iv),
                                    NULL, 0,
                                    (unsigned char*)opusData, opusLength,
                                    encryptedData, &encryptedLength);
        if (ownCtx) {
            PltDestroyCryptoContext(ctx);
        }
        if (!ok) {
            return -1;
        }
        int total = (int)sizeof(header) + encryptedLength;
        if (total > MAX_MIC_PACKET_SIZE || total > outCap) {
            return -1;
        }
        memcpy(outBuf, &header, sizeof(header));
        memcpy(outBuf + sizeof(header), encryptedData, (size_t)encryptedLength);
        return total;
    }

    int total = (int)sizeof(header) + opusLength;
    if (total > MAX_MIC_PACKET_SIZE || total > outCap) {
        return -1;
    }
    memcpy(outBuf, &header, sizeof(header));
    memcpy(outBuf + sizeof(header), opusData, (size_t)opusLength);
    return total;
}

int mlxrSendMicrophoneOpusDataEx(const unsigned char* opusData, int opusLength,
                                 uint32_t frameDurationSamples) {
    LC_SOCKADDR saddr;
    unsigned char packet[MAX_MIC_PACKET_SIZE];
    int packetLength;
    int err;

    if (micSocket == INVALID_SOCKET || MicPortNumber == 0 || opusData == NULL || opusLength <= 0) {
        return -1;
    }

    int encrypted = (EncryptionFeaturesEnabled & SS_ENC_MICROPHONE) != 0 && micEncryptionCtx != NULL;
    packetLength = mlxrMicBuildPacket(opusData, opusLength, micSequenceNumber, micTimestamp,
                                      encrypted, (const unsigned char*)StreamConfig.remoteInputAesKey,
                                      micRiKeyId, packet, (int)sizeof(packet));
    if (packetLength < 0) {
        Limelog("MIC: Failed to build microphone packet (%d bytes)\n", opusLength);
        return -1;
    }

    ++micSequenceNumber;
    micTimestamp += frameDurationSamples != 0 ? frameDurationSamples : MIC_DEFAULT_FRAME_DURATION_SAMPLES;

    memcpy(&saddr, &RemoteAddr, sizeof(saddr));
    SET_PORT(&saddr, MicPortNumber);

    err = sendto(micSocket, (const char*)packet, packetLength, 0, (struct sockaddr*)&saddr, AddrLen);
    if (err < 0) {
        return LastSocketError();
    }
    return err;
}

int mlxrIsMicrophoneEncryptionEnabled(void) {
    return (EncryptionFeaturesEnabled & SS_ENC_MICROPHONE) != 0 ? 1 : 0;
}

int mlxrIsMicrophoneStreamActive(void) {
    return (micSocket != INVALID_SOCKET && MicPortNumber != 0) ? 1 : 0;
}
