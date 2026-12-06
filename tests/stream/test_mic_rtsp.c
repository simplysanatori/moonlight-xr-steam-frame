// Moonlight XR Native: the microphone part of the RTSP handshake, against a fake host on 127.0.0.1.
//
// The vendored common-c's RtspConnection.c and SdpGenerator.c are built with the mic additions that
// stream/CMakeLists.txt patches in; this runs that real handshake (performRtspHandshake) against a
// small RTSP server in a thread, one connection per request as Sunshine and Apollo do, and checks:
// the mic is only asked for when the host offers mono Opus mic AND mic encryption (0x08); a refused
// or portless mic SETUP, or a refused mic PLAY, never fails the stream; no well-known port is guessed;
// mic encryption is only switched on in the ANNOUNCE for a mic that was set up. Then the send path:
// a packet reaches the negotiated port encrypted, and a failed send is -1 (not a positive errno).
// A real Apollo host is for the owner's PC. GPLv3.
#include "Limelight-internal.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/evp.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../../stream/commonc_ext.h"
#include "../xrcore/check.h"

// stream/mic_stream.c and the patched sources (not in any header: common-c's own internals)
extern uint16_t MicPortNumber;
int initializeMicrophoneStream(void);
void destroyMicrophoneStream(void);

typedef struct {
    // what the fake host does
    int offerMonoOpus;    // a=rtpmap:96 opus/48000/1 in DESCRIBE
    int offerStereoOnly;  // a=rtpmap:96 opus/48000/2 instead (not a mic offer)
    unsigned encSupported;
    int micSetupStatus;   // status of SETUP streamid=mic
    int micSetupPort;     // 0: no Transport line in the reply
    int micPlayStatus;    // status of PLAY streamid=mic (hosts older than 7.1.431 only)
    // what it saw
    int sawMicSetup, sawMicPlay, sawControlSetup, sawAnnounce, sawPlay;
    char announce[8192];
} Host;

static Host g_host;
static pthread_mutex_t g_hostLock = PTHREAD_MUTEX_INITIALIZER;
static int g_listen = -1;
static volatile int g_stop;

static void testLog(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("  common-c: ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static void sendAll(int fd, const char* s, size_t n) {
    while (n > 0) {
        ssize_t w = send(fd, s, n, MSG_NOSIGNAL);
        if (w <= 0) return;
        s += w;
        n -= (size_t)w;
    }
}

static void reply(int fd, int status, const char* headers, const char* body) {
    char buf[4096];
    int n = snprintf(buf, sizeof(buf), "RTSP/1.0 %d %s\r\nCSeq: 1\r\n%s\r\n%s", status,
                     status == 200 ? "OK" : "Not Found", headers ? headers : "", body ? body : "");
    sendAll(fd, buf, (size_t)n);
}

static void serveOne(int fd) {
    char req[16384];
    size_t len = 0;
    req[0] = '\0';
    char* end = NULL;
    while (len < sizeof(req) - 1 && (end = strstr(req, "\r\n\r\n")) == NULL) {
        ssize_t r = recv(fd, req + len, sizeof(req) - 1 - len, 0);
        if (r <= 0) return;
        len += (size_t)r;
        req[len] = '\0';
    }
    if (end == NULL) return;
    size_t headLen = (size_t)(end - req) + 4;
    const char* cl = strstr(req, "Content-length:");
    size_t bodyLen = cl != NULL && cl < end ? (size_t)strtoul(cl + 15, NULL, 10) : 0;
    while (len < headLen + bodyLen && len < sizeof(req) - 1) {
        ssize_t r = recv(fd, req + len, sizeof(req) - 1 - len, 0);
        if (r <= 0) break;
        len += (size_t)r;
        req[len] = '\0';
    }

    char method[32] = "", target[256] = "";
    sscanf(req, "%31s %255s", method, target);
    pthread_mutex_lock(&g_hostLock);
    Host* h = &g_host;
    char hdr[512];
    if (strcmp(method, "OPTIONS") == 0) {
        reply(fd, 200, NULL, NULL);
    } else if (strcmp(method, "DESCRIBE") == 0) {
        char sdp[1024];
        snprintf(sdp, sizeof(sdp),
                 "v=0\r\n"
                 "a=x-ss-general.featureFlags:0\r\n"
                 "a=x-ss-general.encryptionSupported:%u\r\n"
                 "a=x-ss-general.encryptionRequested:0\r\n"
                 "%s",
                 h->encSupported,
                 h->offerMonoOpus ? "a=rtpmap:96 opus/48000/1\r\n" : h->offerStereoOnly ? "a=rtpmap:96 opus/48000/2\r\n" : "");
        reply(fd, 200, NULL, sdp);
    } else if (strcmp(method, "SETUP") == 0 && strstr(target, "streamid=audio") != NULL) {
        reply(fd, 200, "Session: DEADBEEFCAFE;timeout = 90\r\nTransport: server_port=48000\r\n", NULL);
    } else if (strcmp(method, "SETUP") == 0 && strstr(target, "streamid=video") != NULL) {
        reply(fd, 200, "Transport: server_port=47998\r\n", NULL);
    } else if (strcmp(method, "SETUP") == 0 && strstr(target, "streamid=control") != NULL) {
        h->sawControlSetup = 1;
        reply(fd, 200, "Transport: server_port=47999\r\n", NULL);
    } else if (strcmp(method, "SETUP") == 0 && strstr(target, "streamid=mic") != NULL) {
        h->sawMicSetup = 1;
        if (h->micSetupPort > 0) snprintf(hdr, sizeof(hdr), "Transport: server_port=%d\r\n", h->micSetupPort);
        else hdr[0] = '\0';
        reply(fd, h->micSetupStatus, hdr, NULL);
    } else if (strcmp(method, "ANNOUNCE") == 0) {
        h->sawAnnounce = 1;
        snprintf(h->announce, sizeof(h->announce), "%s", req + headLen);
        reply(fd, 200, NULL, NULL);
    } else if (strcmp(method, "PLAY") == 0 && strstr(target, "streamid=mic") != NULL) {
        h->sawMicPlay = 1;
        reply(fd, h->micPlayStatus, NULL, NULL);
    } else if (strcmp(method, "PLAY") == 0) {
        h->sawPlay = 1;
        reply(fd, 200, NULL, NULL);
    } else {
        reply(fd, 404, NULL, NULL);
    }
    pthread_mutex_unlock(&g_hostLock);
}

static void* serverMain(void* arg) {
    (void)arg;
    while (!g_stop) {
        struct pollfd pfd = { .fd = g_listen, .events = POLLIN };
        if (poll(&pfd, 1, 100) <= 0) continue;
        int fd = accept(g_listen, NULL, NULL);
        if (fd < 0) continue;
        serveOne(fd);
        close(fd);
    }
    return NULL;
}

// One handshake as LiStartConnection runs it (platform, audio stream, RTSP), against g_host as set.
static int handshake(const char* appVersion, int micEnabled, uint16_t rtspPort) {
    SERVER_INFORMATION si;
    memset(&si, 0, sizeof(si));
    si.address = "127.0.0.1";
    si.serverInfoAppVersion = appVersion;
    si.serverCodecModeSupport = SCM_H264;

    memset(&StreamConfig, 0, sizeof(StreamConfig));
    StreamConfig.width = 1280;
    StreamConfig.height = 720;
    StreamConfig.fps = 60;
    StreamConfig.bitrate = 10000;
    StreamConfig.packetSize = 1024;
    StreamConfig.streamingRemotely = STREAM_CFG_LOCAL;
    StreamConfig.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
    StreamConfig.supportedVideoFormats = VIDEO_FORMAT_H264;
    StreamConfig.encryptionFlags = ENCFLG_ALL;
    for (int i = 0; i < 16; i++) {
        StreamConfig.remoteInputAesKey[i] = (char)(0x10 + i);
        StreamConfig.remoteInputAesIv[i] = (char)(0xa0 + i);
    }
    memset(&ListenerCallbacks, 0, sizeof(ListenerCallbacks));
    ListenerCallbacks.logMessage = testLog;
    memset(&AudioCallbacks, 0, sizeof(AudioCallbacks));
    memset(&VideoCallbacks, 0, sizeof(VideoCallbacks));
    if (extractVersionQuadFromString(appVersion, AppVersionQuad) < 0) return -1000;

    struct sockaddr_in* sin = (struct sockaddr_in*)&RemoteAddr;
    memset(&RemoteAddr, 0, sizeof(RemoteAddr));
    sin->sin_family = AF_INET;
    sin->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    AddrLen = sizeof(struct sockaddr_in);
    memset(&LocalAddr, 0, sizeof(LocalAddr));
    RtspPortNumber = rtspPort;
    AudioPortNumber = VideoPortNumber = ControlPortNumber = 0;
    NegotiatedVideoFormat = 0;
    ConnectionInterrupted = false;

    mlxrMicSetEnabled(micEnabled);
    if (initializePlatform() != 0) return -1001;
    if (initializeAudioStream() != 0) return -1002;
    int r = performRtspHandshake(&si);
    destroyAudioStream();
    cleanupPlatform();
    return r;
}

static void resetHost(void) {
    pthread_mutex_lock(&g_hostLock);
    memset(&g_host, 0, sizeof(g_host));
    g_host.offerMonoOpus = 1;
    g_host.encSupported = 0x0f;  // control v2, video, audio, microphone
    g_host.micSetupStatus = 200;
    g_host.micSetupPort = 48001; // Apollo's default: base + 12
    g_host.micPlayStatus = 200;
    pthread_mutex_unlock(&g_hostLock);
}

static unsigned announcedEnc(void) {
    const char* a = strstr(g_host.announce, "x-ss-general.encryptionEnabled:");
    return a != NULL ? (unsigned)strtoul(a + strlen("x-ss-general.encryptionEnabled:"), NULL, 10) : 0xffffffffu;
}

static uint32_t be32(const unsigned char* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

int main(void) {
    g_listen = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(g_listen >= 0);
    int one = 1;
    setsockopt(g_listen, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in la = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    CHECK(bind(g_listen, (struct sockaddr*)&la, sizeof(la)) == 0);
    CHECK(listen(g_listen, 8) == 0);
    socklen_t lal = sizeof(la);
    getsockname(g_listen, (struct sockaddr*)&la, &lal);
    uint16_t rtspPort = ntohs(la.sin_port);

    // the "host's" mic port: a UDP socket here, so the send path can be checked end to end
    int udp = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in ua = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    CHECK(udp >= 0 && bind(udp, (struct sockaddr*)&ua, sizeof(ua)) == 0);
    socklen_t ual = sizeof(ua);
    getsockname(udp, (struct sockaddr*)&ua, &ual);
    uint16_t micPort = ntohs(ua.sin_port);

    pthread_t server;
    CHECK(pthread_create(&server, NULL, serverMain, NULL) == 0);
    const char* sunshine = "7.1.431.-1";

    // 1. Apollo-like host, mic on: mic set up on the port the host gave, mic encryption announced
    resetHost();
    g_host.micSetupPort = micPort;
    CHECK(handshake(sunshine, 1, rtspPort) == 0);
    CHECK(g_host.sawMicSetup);
    CHECK(MicPortNumber == micPort);
    CHECK((EncryptionFeaturesEnabled & 0x08u) != 0);
    CHECK(announcedEnc() != 0xffffffffu && (announcedEnc() & 0x08u) != 0);
    CHECK(g_host.sawPlay);

    // 1b. The send path: one packet to the negotiated port, AES-128-CBC with BE32(riKeyId + seq) as IV
    CHECK(initializeMicrophoneStream() == 0);
    CHECK(mlxrIsMicrophoneStreamActive() == 1);
    const unsigned char opus[] = { 0xf8, 0xff, 0xfe, 1, 2, 3, 4, 5, 6, 7, 8 };
    int sent = mlxrSendMicrophoneOpusDataEx(opus, (int)sizeof(opus), 960);
    CHECK(sent == 12 + 16);
    unsigned char pkt[1500];
    struct pollfd upfd = { .fd = udp, .events = POLLIN };
    ssize_t got = poll(&upfd, 1, 2000) > 0 ? recv(udp, pkt, sizeof(pkt), 0) : -1;
    CHECK(got == sent);
    if (got == sent) {
        CHECK(pkt[0] == 0x00 && pkt[1] == 0x61);
        CHECK(pkt[2] == 0 && pkt[3] == 0); // sequence 0
        unsigned char key[16], iv[16] = { 0 };
        memcpy(key, StreamConfig.remoteInputAesKey, 16);
        uint32_t ivNum = be32((const unsigned char*)StreamConfig.remoteInputAesIv) + 0;
        iv[0] = (unsigned char)(ivNum >> 24); iv[1] = (unsigned char)(ivNum >> 16);
        iv[2] = (unsigned char)(ivNum >> 8);  iv[3] = (unsigned char)ivNum;
        EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
        unsigned char plain[64];
        int l1 = 0, l2 = 0;
        CHECK(ctx != NULL && EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), NULL, key, iv) == 1);
        CHECK(EVP_DecryptUpdate(ctx, plain, &l1, pkt + 12, (int)got - 12) == 1);
        CHECK(EVP_DecryptFinal_ex(ctx, plain + l1, &l2) == 1);
        EVP_CIPHER_CTX_free(ctx);
        CHECK(l1 + l2 == (int)sizeof(opus) && memcmp(plain, opus, sizeof(opus)) == 0);
    }
    // 1c. A failed send (here: broadcast without SO_BROADCAST, EACCES) is -1, never a positive errno
    struct sockaddr_storage keep = RemoteAddr;
    ((struct sockaddr_in*)&RemoteAddr)->sin_addr.s_addr = htonl(INADDR_BROADCAST);
    CHECK(mlxrSendMicrophoneOpusDataEx(opus, (int)sizeof(opus), 960) == -1);
    CHECK(mlxrSendMicrophoneOpusDataEx(opus, (int)sizeof(opus), 960) == -1);
    RemoteAddr = keep;
    CHECK(mlxrSendMicrophoneOpusDataEx(opus, (int)sizeof(opus), 960) > 0);
    destroyMicrophoneStream();
    CHECK(mlxrIsMicrophoneStreamActive() == 0);
    CHECK(mlxrSendMicrophoneOpusDataEx(opus, (int)sizeof(opus), 960) == -1);

    // 2. Host offers the mic but not its encryption: no mic SETUP, nothing can be sent in the clear
    resetHost();
    g_host.encSupported = 0x07;
    CHECK(handshake(sunshine, 1, rtspPort) == 0);
    CHECK(!g_host.sawMicSetup);
    CHECK(MicPortNumber == 0);
    CHECK((EncryptionFeaturesEnabled & 0x08u) == 0);
    CHECK(initializeMicrophoneStream() != 0);
    CHECK(mlxrSendMicrophoneOpusDataEx(opus, (int)sizeof(opus), 960) == -1);

    // 3. Only a stereo Opus line: not a mic offer
    resetHost();
    g_host.offerMonoOpus = 0;
    g_host.offerStereoOnly = 1;
    CHECK(handshake(sunshine, 1, rtspPort) == 0);
    CHECK(!g_host.sawMicSetup);
    CHECK(MicPortNumber == 0);

    // 4. Plain Sunshine (no mic offer at all): unchanged handshake
    resetHost();
    g_host.offerMonoOpus = 0;
    g_host.encSupported = 0x07;
    CHECK(handshake(sunshine, 1, rtspPort) == 0);
    CHECK(!g_host.sawMicSetup);
    CHECK(g_host.sawControlSetup && g_host.sawAnnounce && g_host.sawPlay);

    // 5. Mic SETUP refused (404): the stream goes on without a mic, no mic encryption announced
    resetHost();
    g_host.micSetupStatus = 404;
    CHECK(handshake(sunshine, 1, rtspPort) == 0);
    CHECK(g_host.sawMicSetup);
    CHECK(MicPortNumber == 0);
    CHECK(g_host.sawControlSetup && g_host.sawAnnounce && g_host.sawPlay);
    CHECK((EncryptionFeaturesEnabled & 0x08u) == 0);
    CHECK(announcedEnc() != 0xffffffffu && (announcedEnc() & 0x08u) == 0);

    // 6. Mic SETUP with no port in the reply: no mic (no well-known port is guessed), stream goes on
    resetHost();
    g_host.micSetupPort = 0;
    CHECK(handshake(sunshine, 1, rtspPort) == 0);
    CHECK(g_host.sawMicSetup);
    CHECK(MicPortNumber == 0);
    CHECK((EncryptionFeaturesEnabled & 0x08u) == 0);
    CHECK(g_host.sawPlay);

    // 7. Mic off in the settings: never asked for, whatever the host offers
    resetHost();
    CHECK(handshake(sunshine, 0, rtspPort) == 0);
    CHECK(!g_host.sawMicSetup);
    CHECK(MicPortNumber == 0);
    CHECK((EncryptionFeaturesEnabled & 0x08u) == 0);

    // 8. A host before 7.1.431 (separate PLAYs): mic PLAY refused, the stream goes on without a mic
    resetHost();
    g_host.micPlayStatus = 404;
    CHECK(handshake("7.1.415.-1", 1, rtspPort) == 0);
    CHECK(g_host.sawMicSetup && g_host.sawMicPlay);
    CHECK(MicPortNumber == 0);
    CHECK(initializeMicrophoneStream() != 0);

    // 8b. ... and with the mic SETUP refused there, no mic PLAY is sent at all
    resetHost();
    g_host.micSetupStatus = 404;
    CHECK(handshake("7.1.415.-1", 1, rtspPort) == 0);
    CHECK(g_host.sawMicSetup && !g_host.sawMicPlay);
    CHECK(g_host.sawPlay);

    g_stop = 1;
    pthread_join(server, NULL);
    close(g_listen);
    close(udp);
    mlxrMicSetEnabled(0);
    return checksDone("mic_rtsp");
}
