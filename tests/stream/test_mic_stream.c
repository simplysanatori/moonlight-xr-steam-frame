// Unit test for Artemis/Apollo UDP microphone packet framing & AES-128-CBC encryption. GPLv3.
#include <openssl/evp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "commonc_ext.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static uint16_t readLe16(const unsigned char* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t readLe32(const unsigned char* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int main(void) {
    const unsigned char payload[] = { 0x48, 0x65, 0x6c, 0x6c, 0x6f, 0x20, 0x4f, 0x70, 0x75, 0x73, 0x21 };
    const int payloadLen = (int)sizeof(payload);
    unsigned char pkt[256];

    // 1. Plaintext packet layout matches Artemis MICROPHONE_PACKET_HEADER
    int n = mlxrMicBuildPacket(payload, payloadLen, 42, 960 * 42, 0, NULL, 0, pkt, (int)sizeof(pkt));
    CHECK(n == 12 + payloadLen);
    CHECK(pkt[0] == 0x00);
    CHECK(pkt[1] == 0x61);
    CHECK(readLe16(pkt + 2) == 42);
    CHECK(readLe32(pkt + 4) == 960u * 42u);
    CHECK(readLe32(pkt + 8) == 0x12345678u);
    CHECK(memcmp(pkt + 12, payload, (size_t)payloadLen) == 0);

    // 2. Encrypted packet decrypts cleanly with AES-128-CBC + PKCS7 and BE32(riKeyId + seq) IV
    const unsigned char key[16] = {
        0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87,
        0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f
    };
    const uint32_t riKeyId = 0x01020304u;
    const uint16_t seq = 7;
    n = mlxrMicBuildPacket(payload, payloadLen, seq, 960 * seq, 1, key, riKeyId, pkt, (int)sizeof(pkt));
    CHECK(n == 12 + 16); // 11 bytes padded to 16-byte AES block
    CHECK(pkt[0] == 0x00 && pkt[1] == 0x61);
    CHECK(readLe16(pkt + 2) == seq);
    CHECK(readLe32(pkt + 4) == 960u * seq);
    CHECK(readLe32(pkt + 8) == 0x12345678u);

    unsigned char iv[16] = {0};
    uint32_t ivNum = riKeyId + seq;
    iv[0] = (unsigned char)((ivNum >> 24) & 0xff);
    iv[1] = (unsigned char)((ivNum >> 16) & 0xff);
    iv[2] = (unsigned char)((ivNum >> 8) & 0xff);
    iv[3] = (unsigned char)(ivNum & 0xff);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    CHECK(ctx != NULL);
    unsigned char plain[64] = {0};
    int len1 = 0, len2 = 0;
    CHECK(EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), NULL, key, iv) == 1);
    CHECK(EVP_DecryptUpdate(ctx, plain, &len1, pkt + 12, n - 12) == 1);
    CHECK(EVP_DecryptFinal_ex(ctx, plain + len1, &len2) == 1);
    EVP_CIPHER_CTX_free(ctx);

    CHECK(len1 + len2 == payloadLen);
    CHECK(memcmp(plain, payload, (size_t)payloadLen) == 0);

    // 2b. Block-aligned 16-byte payload produces 32-byte PKCS7 ciphertext and decrypts cleanly
    const unsigned char blockPayload[16] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    };
    const uint16_t seq2 = 8;
    n = mlxrMicBuildPacket(blockPayload, 16, seq2, 960 * seq2, 1, key, riKeyId, pkt, (int)sizeof(pkt));
    CHECK(n == 12 + 32);
    uint32_t ivNum2 = riKeyId + seq2;
    memset(iv, 0, sizeof(iv));
    iv[0] = (unsigned char)((ivNum2 >> 24) & 0xff);
    iv[1] = (unsigned char)((ivNum2 >> 16) & 0xff);
    iv[2] = (unsigned char)((ivNum2 >> 8) & 0xff);
    iv[3] = (unsigned char)(ivNum2 & 0xff);
    ctx = EVP_CIPHER_CTX_new();
    CHECK(ctx != NULL);
    len1 = 0; len2 = 0;
    memset(plain, 0, sizeof(plain));
    CHECK(EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), NULL, key, iv) == 1);
    CHECK(EVP_DecryptUpdate(ctx, plain, &len1, pkt + 12, n - 12) == 1);
    CHECK(EVP_DecryptFinal_ex(ctx, plain + len1, &len2) == 1);
    EVP_CIPHER_CTX_free(ctx);
    CHECK(len1 + len2 == 16);
    CHECK(memcmp(plain, blockPayload, 16) == 0);

    // 3. Oversized payload is rejected cleanly
    unsigned char big[1500];
    memset(big, 0xaa, sizeof(big));
    CHECK(mlxrMicBuildPacket(big, (int)sizeof(big), 0, 0, 0, NULL, 0, pkt, (int)sizeof(pkt)) == -1);

    printf("test_mic_stream: ok\n");
    return 0;
}
