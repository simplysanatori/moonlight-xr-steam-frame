// Lane streamtest-160: moonlight-xr --stream-test itself, against a made-up PC on 127.0.0.1: tests/backend/fake_host
// for the HTTP side, and here its RTSP, control and video streams (a small H.264 clip sent round, each frame padded
// with filler data to the bitrate asked for). Software decoding. What is checked above all: the PC's Desktop is
// opened once, always closed again, and nothing else on the PC is touched. A real PC, the headset's decoder and a
// real network are not in it. GPLv3.
//
//   test_stream_test_run <moonlight-xr> <h264 clip>
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <arpa/inet.h>
#include <enet/enet.h>
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../../backend/backend.h"
#include "../backend/fake_host.h"
#include "../xrcore/check.h"

#define DESKTOP 881448767

static int64_t nowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// ---- the clip: Annex B frames without SEI ---------------------------------------------

static uint8_t* g_frame[16];
static int g_frameLen[16], g_frames;

static void loadClip(const char* path) {
    AVFormatContext* f = NULL;
    if (avformat_open_input(&f, path, NULL, NULL) < 0 || avformat_find_stream_info(f, NULL) < 0) return;
    AVBSFContext* b = NULL;
    av_bsf_alloc(av_bsf_get_by_name("h264_mp4toannexb"), &b);
    avcodec_parameters_copy(b->par_in, f->streams[0]->codecpar);
    av_bsf_init(b);
    AVPacket* p = av_packet_alloc();
    while (g_frames < 16 && av_read_frame(f, p) >= 0) {
        if (av_bsf_send_packet(b, p) < 0 || av_bsf_receive_packet(b, p) < 0) break;
        uint8_t* out = malloc((size_t)p->size + 64);
        int n = 0;
        for (int i = 0; i + 3 < p->size;) {   // NAL by NAL
            int sc = p->data[i] == 0 && p->data[i + 1] == 0 && p->data[i + 2] == 1 ? 3 : 4, e = i + sc;
            while (e + 3 < p->size && !(p->data[e] == 0 && p->data[e + 1] == 0 &&
                                        (p->data[e + 2] == 1 || (p->data[e + 2] == 0 && p->data[e + 3] == 1)))) e++;
            if (e + 3 >= p->size) e = p->size;
            if ((p->data[i + sc] & 31) != 6) {
                out[n++] = 0;
                memcpy(out + n, "\0\0\1", 3);
                n += 3;
                memcpy(out + n, p->data + i + sc, (size_t)(e - i - sc));
                n += e - i - sc;
            }
            i = e;
        }
        g_frame[g_frames] = out;
        g_frameLen[g_frames++] = n;
        av_packet_unref(p);
    }
    av_packet_free(&p);
    av_bsf_free(&b);
    avformat_close_input(&f);
}

// ---- the PC's streams -----------------------------------------------------------------

static struct {
    double fill;          // share of the asked bitrate sent
    double fps;           // frames a second at most, 0: as asked
    int dropEvery;        // leaves out every n-th packet
    int hostMs10;         // the PC's encode time it reports, tenths of ms
    int streams;          // ANNOUNCEs so far
    int dead;             // no RTSP answer: the stream never comes up
} g_pc;
static atomic_int g_stop, g_askedFps, g_askedKbps, g_payload;
static int g_rtsp, g_video;
static uint16_t g_rtspPort, g_videoPort, g_controlPort;
static ENetHost* g_control;

static int bound(int type, uint16_t* port) {
    int fd = socket(AF_INET, type, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t l = sizeof(a);
    if (bind(fd, (struct sockaddr*)&a, sizeof(a)) != 0) return -1;
    if (type == SOCK_STREAM) listen(fd, 8);
    getsockname(fd, (struct sockaddr*)&a, &l);
    *port = ntohs(a.sin_port);
    return fd;
}

static int number(const char* sdp, const char* key) {
    const char* at = strstr(sdp, key);
    return at ? atoi(at + strlen(key)) : 0;
}

static void serveRtsp(int fd) {
    char req[16384] = "";
    size_t len = 0;
    char* end = NULL;
    struct timeval tv = { 2, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    size_t want = 0;
    while (len < sizeof(req) - 1 && (!end || len < want)) {
        ssize_t r = recv(fd, req + len, sizeof(req) - 1 - len, 0);
        if (r <= 0) break;
        len += (size_t)r;
        req[len] = 0;
        if (!end && (end = strstr(req, "\r\n\r\n")) != NULL) {
            const char* cl = strcasestr(req, "Content-length:");
            want = (size_t)(end - req) + 4 + (cl && cl < end ? strtoul(cl + 15, NULL, 10) : 0);
        }
    }
    if (!end) return;
    char hdr[256] = "";
    const char* body = "";
    if (!strncmp(req, "DESCRIBE", 8)) body = "v=0\r\na=x-ss-general.featureFlags:0\r\n";
    else if (!strncmp(req, "SETUP", 5)) {
        char* eol = strchr(req, '\r');
        *eol = 0;
        int port = strstr(req, "video") ? g_videoPort : strstr(req, "control") ? g_controlPort : 9;
        snprintf(hdr, sizeof(hdr), "Session: DEADBEEFCAFE;timeout = 90\r\nTransport: server_port=%d\r\n", port);
    }
    else if (!strncmp(req, "ANNOUNCE", 8)) {
        atomic_store(&g_askedFps, number(end, "x-nv-video[0].maxFPS:"));
        atomic_store(&g_askedKbps, number(end, "x-ml-video.configuredBitrateKbps:"));
        atomic_store(&g_payload, number(end, "x-nv-video[0].packetSize:") - 16);   // less the NV_VIDEO_PACKET header
        g_pc.streams++;
    }
    char out[1024];
    int n = snprintf(out, sizeof(out), "RTSP/1.0 200 OK\r\nCSeq: 1\r\n%s\r\n%s", hdr, body);
    if (send(fd, out, (size_t)n, MSG_NOSIGNAL) < 0) return;
}

static void* rtspMain(void* arg) {
    (void)arg;
    while (!atomic_load(&g_stop)) {
        struct pollfd p = { g_rtsp, POLLIN, 0 };
        if (poll(&p, 1, 50) <= 0) continue;
        int fd = accept(g_rtsp, NULL, NULL);
        if (fd < 0) continue;
        if (!g_pc.dead) serveRtsp(fd);
        close(fd);
    }
    return NULL;
}

static void* controlMain(void* arg) {
    (void)arg;
    ENetEvent e;
    while (!atomic_load(&g_stop)) {
        while (enet_host_service(g_control, &e, 5) > 0) {
            if (e.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(e.packet);
        }
    }
    return NULL;
}

static void put32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }   // the headers are little endian, as this machine

static void sendFrame(const struct sockaddr_in* to, uint32_t index, uint16_t* seq, uint32_t* packetIndex, int size) {
    int payload = atomic_load(&g_payload);
    int f = (int)((index - 1) % (uint32_t)g_frames);
    static uint8_t data[2000000];
    static unsigned sent;
    int len = 8;
    memset(data, 0, 8);
    data[0] = 1;
    data[1] = (uint8_t)g_pc.hostMs10;
    data[3] = f == 0 ? 2 : 1;
    memcpy(data + len, g_frame[f], (size_t)g_frameLen[f]);
    len += g_frameLen[f];
    if (size > (int)sizeof(data)) size = sizeof(data);
    if (size > 250 * payload) size = 250 * payload;
    if (size > len + 6) {   // filler data
        memcpy(data + len, "\0\0\0\1\x0c", 5);
        memset(data + len + 5, 0xff, (size_t)(size - len - 6));
        data[size - 1] = 0x80;
        len = size;
    }
    int n = (len + payload - 1) / payload;
    memset(data + len, 0, (size_t)(n * payload - len < (int)sizeof(data) - len ? n * payload - len : 0));
    for (int i = 0; i < n; i++) {
        uint8_t p[2048] = { 0x90, 0 };
        uint16_t s = htons((*seq)++);
        memcpy(p + 2, &s, 2);
        put32(p + 16, (*packetIndex)++ << 8);
        put32(p + 20, index);
        p[24] = (uint8_t)(1 | (i == 0 ? 4 : 0) | (i == n - 1 ? 2 : 0));
        p[26] = 0x10;
        put32(p + 28, ((uint32_t)n << 22) | ((uint32_t)i << 12));
        memcpy(p + 32, data + i * payload, (size_t)payload);
        if (g_pc.dropEvery && ++sent % (unsigned)g_pc.dropEvery == 0) continue;
        sendto(g_video, p, 32 + (size_t)payload, MSG_DONTWAIT, (const struct sockaddr*)to, sizeof(*to));
    }
}

static void* videoMain(void* arg) {
    (void)arg;
    struct sockaddr_in to;
    int have = 0;
    uint32_t index = 1, packetIndex = 0;
    uint16_t seq = 0;
    double next = 0;
    while (!atomic_load(&g_stop)) {
        struct pollfd p = { g_video, POLLIN, 0 };
        if (poll(&p, 1, 1) > 0) {
            char ping[64];
            struct sockaddr_in from;
            socklen_t l = sizeof(from);
            if (recvfrom(g_video, ping, sizeof(ping), 0, (struct sockaddr*)&from, &l) > 0 &&
                (!have || from.sin_port != to.sin_port)) {   // another port: the next stream
                to = from;
                index = 1;
                packetIndex = 0;
                seq = 0;
                have = 1;
                next = (double)nowMs();
            }
        }
        double asked = atomic_load(&g_askedFps), fps = g_pc.fps > 0 && g_pc.fps < asked ? g_pc.fps : asked;
        if (!have || fps < 1 || atomic_load(&g_payload) < 100) continue;
        while ((double)nowMs() >= next) {
            sendFrame(&to, index++, &seq, &packetIndex, (int)(atomic_load(&g_askedKbps) * 125.0 * g_pc.fill / asked));
            next += 1000.0 / fps;
        }
    }
    return NULL;
}

// ---- one run of the client ------------------------------------------------------------

typedef struct Run {
    char out[32768];
    int exitCode;
    int64_t ms;
} Run;

static const char* g_client;
static char g_dir[256];
static fake_host* g_host;

typedef enum { LET_RUN, CANCEL, KILL_CHILD, KILL_BOTH, OTHER_APP } Act;

static pid_t childOf(pid_t pid) {
    char path[96];
    snprintf(path, sizeof(path), "/proc/%d/task/%d/children", (int)pid, (int)pid);
    FILE* f = fopen(path, "r");
    int c = 0;
    if (f) {
        if (fscanf(f, "%d", &c) != 1) c = 0;
        fclose(f);
    }
    return c;
}

// `act` happens when `at` is in the output (after `afterMs`)
static void run(Run* r, const char* const* extra, Act act, const char* at, int afterMs) {
    memset(r, 0, sizeof(*r));
    int64_t began = nowMs(), actAt = 0;
    int fd[2];
    if (pipe(fd) != 0) return;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(fd[1], 1);
        close(fd[0]);
        close(fd[1]);
        setenv("MLXR_CONFIG_DIR", g_dir, 1);
        setenv("MLXR_LOG_DIR", g_dir, 1);
        setenv("HOME", g_dir, 1);
        setenv("MLXR_SOFTAP_SOCK", "/nonexistent", 1);
        setenv("SDL_AUDIODRIVER", "dummy", 1);
        setenv("PULSE_SERVER", "none", 1);
        const char* argv[24] = { g_client, "--stream-test", "--host", "FAKE-HOST-UUID-0001", "--sw-decode" };
        int n = 5;
        for (int i = 0; extra && extra[i]; i++) argv[n++] = extra[i];
        execv(g_client, (char* const*)argv);
        _exit(127);
    }
    close(fd[1]);
    size_t len = 0;
    for (;;) {
        struct pollfd p = { fd[0], POLLIN, 0 };
        if (poll(&p, 1, 20) > 0) {
            ssize_t n = read(fd[0], r->out + len, sizeof(r->out) - 1 - len);
            if (n <= 0) break;
            len += (size_t)n;
        }
        if (act != LET_RUN && !actAt && strstr(r->out, at)) actAt = nowMs() + afterMs;
        if (act != LET_RUN && actAt && nowMs() >= actAt) {
            pid_t worker = childOf(pid);
            if (act == CANCEL) kill(pid, SIGTERM);
            if (act == KILL_BOTH) kill(pid, SIGKILL);
            if (act == KILL_CHILD || act == KILL_BOTH) kill(worker, SIGKILL);
            if (act == OTHER_APP) fake_host_set_current_game(g_host, 1093255277);
            act = LET_RUN;
        }
        if (nowMs() - began > 40000) kill(pid, SIGKILL);
    }
    close(fd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    r->exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    r->ms = nowMs() - began;
}

static int has(const Run* r, const char* what) {
    if (strstr(r->out, what)) return 1;
    fprintf(stderr, "no \"%s\" in:\n%s\n", what, r->out);
    return 0;
}

static fake_opts g_opts;
static mlxr_identity g_id;

// A new PC with the client paired to it, in the client's hosts.ini
static void newPc(void) {
    mlxr_error e = { 0 };
    if (g_host) fake_host_stop(g_host);
    memset(&g_pc, 0, sizeof(g_pc));
    g_pc.fill = 1;
    g_pc.hostMs10 = 30;
    g_opts.pin = "4821";
    g_host = fake_host_start(&g_opts);
    mlxr_server* s = mlxr_server_new(&g_id, "127.0.0.1", fake_host_http_port(g_host));
    mlxr_computer c;
    char* cert = NULL;
    CHECK(mlxr_server_get_info(s, false, &c, NULL, &e) == MLXR_OK);
    CHECK(mlxr_pair(s, c.app_version, "4821", 10000, &cert, &e) == MLXR_OK);
    static mlxr_hosts hosts;
    memset(&hosts, 0, sizeof(hosts));
    mlxr_host_record rec;
    memset(&rec, 0, sizeof(rec));
    snprintf(rec.uuid, sizeof(rec.uuid), "FAKE-HOST-UUID-0001");
    snprintf(rec.name, sizeof(rec.name), "fake-host");
    snprintf(rec.address, sizeof(rec.address), "127.0.0.1");
    rec.http_port = fake_host_http_port(g_host);
    rec.https_port = fake_host_https_port(g_host);
    CHECK(mlxr_host_cert_save(g_dir, &rec, cert, &e) == MLXR_OK);
    CHECK(mlxr_hosts_upsert(&hosts, &rec) != NULL);
    CHECK(mlxr_hosts_save(g_dir, &hosts, &e) == MLXR_OK);
    mlxr_hosts_free(&hosts);
    free(cert);
    mlxr_server_free(s);
}

static int counts(int launch, int cancel) {
    int l = fake_host_count(g_host, "launch"), c = fake_host_count(g_host, "cancel");
    if (l == launch && c == cancel) return 1;
    fprintf(stderr, "launch %d (expected %d), cancel %d (expected %d)\n", l, launch, c, cancel);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    signal(SIGPIPE, SIG_IGN);
    g_client = argv[1];
    loadClip(argv[2]);
    CHECK(g_frames > 2);
    snprintf(g_dir, sizeof(g_dir), "/tmp/mlxr-stream-test-XXXXXX");
    if (!mkdtemp(g_dir)) return 1;
    mlxr_error e = { 0 };
    CHECK(mlxr_identity_load_or_create(g_dir, &g_id, NULL, &e) == MLXR_OK);
    g_rtsp = bound(SOCK_STREAM, &g_rtspPort);
    g_video = bound(SOCK_DGRAM, &g_videoPort);
    int spare = bound(SOCK_DGRAM, &g_controlPort);   // a free port, for ENet
    close(spare);
    enet_initialize();
    ENetAddress ea;
    enet_address_set_host(&ea, "127.0.0.1");
    enet_address_set_port(&ea, g_controlPort);
    g_control = enet_host_create(AF_INET, &ea, 8, 0x30, 0, 0);
    CHECK(g_rtsp >= 0 && g_video >= 0 && g_control != NULL);
    char url[64];
    snprintf(url, sizeof(url), "rtsp://127.0.0.1:%u", g_rtspPort);
    g_opts.rtsp_url = url;
    pthread_t t[3];
    pthread_create(&t[0], NULL, rtspMain, NULL);
    pthread_create(&t[1], NULL, controlMain, NULL);
    pthread_create(&t[2], NULL, videoMain, NULL);
    static Run r;
    const char* const small[] = { "--mode", "1280x720x60", "--headset-rate", "72", NULL };

    // the PC lists HEVC and sends H.264: said so, then H.264 is what is offered, proven at the rate sent
    setenv("MLXR_STREAM_TEST_MS", "300,2200,11000", 1);
    newPc();
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(r.exitCode == 0);
    CHECK(has(&r, "MLXR_TEST start path=") && has(&r, " hz=72 "));
    CHECK(has(&r, "MLXR_TEST opening app=881448767"));
    CHECK(has(&r, "codec=hevc") && has(&r, "limit=changed"));
    CHECK(has(&r, "codec=h264") && has(&r, "limit=good"));
    CHECK(has(&r, "MLXR_TEST pick kind=latency") && has(&r, "MLXR_TEST pick kind=balanced") && has(&r, "MLXR_TEST pick kind=picture"));
    CHECK(has(&r, "rate_proven=1 bitrate_proven=1"));
    CHECK(has(&r, "MLXR_TEST end closed=yes"));
    CHECK(strstr(r.out, "fake-host") == NULL && strstr(r.out, "127.0.0.1") == NULL);
    CHECK(counts(1, 1) && fake_host_count(g_host, "resume") >= 1 && fake_host_current_game(g_host) == 0);
    char q[1024];
    fake_host_last_launch(g_host, q, sizeof(q));
    CHECK(strstr(q, "sops=0") && strstr(q, "localAudioPlayMode=1"));   // its display and its sound are left alone
    CHECK(g_pc.streams >= 2);

    // a still desktop: few frames, little video, and the result says neither was proven
    newPc();
    g_pc.fps = 24;
    g_pc.fill = .05;
    setenv("MLXR_STREAM_TEST_MS", "300,2200,8000", 1);
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(has(&r, "MLXR_TEST pick kind=balanced") && has(&r, "rate_proven=0 bitrate_proven=0"));
    CHECK(strstr(r.out, "bitrate_proven=1") == NULL);
    CHECK(counts(1, 1));

    // packets go missing: the network is what limits, and nothing is offered
    newPc();
    g_pc.dropEvery = 40;
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(has(&r, "limit=network") && has(&r, "MLXR_TEST none limit=network"));
    CHECK(has(&r, "end closed=yes") && counts(1, 1));

    // something runs already: not touched
    newPc();
    fake_host_set_current_game(g_host, 1093255277);
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(r.exitCode == 1 && has(&r, "MLXR_TEST error why=busy") && has(&r, "end closed=none"));
    CHECK(counts(0, 0) && fake_host_count(g_host, "resume") == 0 && fake_host_current_game(g_host) == 1093255277);
    // the Desktop too: it is not this test's
    fake_host_set_current_game(g_host, DESKTOP);
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(has(&r, "why=busy") && counts(0, 0) && fake_host_current_game(g_host) == DESKTOP);

    // cancelled, and the child killed in the middle of a try: the Desktop is closed
    setenv("MLXR_STREAM_TEST_MS", "300,8000,30000", 1);
    newPc();
    run(&r, small, CANCEL, "MLXR_TEST try n=1", 1200);
    CHECK(has(&r, "error why=cancelled") && has(&r, "end closed=yes") && counts(1, 1) && fake_host_current_game(g_host) == 0);
    CHECK(strstr(r.out, "MLXR_TEST pick") == NULL && r.ms < 15000);
    newPc();
    run(&r, small, KILL_CHILD, "MLXR_TEST try n=1", 1200);
    CHECK(has(&r, "error why=crashed") && has(&r, "end closed=yes") && counts(1, 1) && fake_host_current_game(g_host) == 0);
    // both killed: the caller's own clean-up closes it, and only what the test opened
    newPc();
    run(&r, small, KILL_BOTH, "MLXR_TEST try n=1", 1200);
    CHECK(strstr(r.out, "end closed") == NULL && fake_host_current_game(g_host) == DESKTOP);
    const char* const closing[] = { "--stream-test-close", "881448767", NULL };
    run(&r, closing, LET_RUN, NULL, 0);
    CHECK(r.exitCode == 0 && has(&r, "end closed=yes") && counts(1, 1) && fake_host_current_game(g_host) == 0);
    fake_host_set_current_game(g_host, 1093255277);
    run(&r, closing, LET_RUN, NULL, 0);
    CHECK(counts(1, 1) && fake_host_current_game(g_host) == 1093255277);

    // another app started, and the Desktop closed, on the PC between two tries: the first is left running
    setenv("MLXR_STREAM_TEST_MS", "300,1000,30000", 1);
    newPc();
    run(&r, small, OTHER_APP, "MLXR_TEST try n=1", 100);
    CHECK(has(&r, "error why=taken") && has(&r, "end closed=none") && counts(1, 0));
    CHECK(fake_host_current_game(g_host) == 1093255277);

    // no Desktop, a PC that refuses, a PC not known
    g_opts.no_desktop = true;
    newPc();
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(has(&r, "error why=no_desktop") && counts(0, 0));
    g_opts.no_desktop = false;
    g_opts.refuse_launch = true;
    newPc();
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(has(&r, "error why=launch") && has(&r, "end closed=none") && counts(1, 0));
    g_opts.refuse_launch = false;
    newPc();
    g_pc.dead = 1;   // opened, and no stream ever: closed again
    run(&r, small, LET_RUN, NULL, 0);
    CHECK(has(&r, "limit=failed") && has(&r, "none limit=failed") && has(&r, "end closed=yes") && counts(1, 1));

    atomic_store(&g_stop, 1);
    for (int i = 0; i < 3; i++) pthread_join(t[i], NULL);
    fake_host_stop(g_host);
    enet_host_destroy(g_control);
    char cmd[320];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_dir);
    if (checksFailed) fprintf(stderr, "the client's log is in %s\n", g_dir);
    else if (strncmp(g_dir, "/tmp/mlxr-stream-test-", 22) == 0 && system(cmd) != 0) fprintf(stderr, "left %s\n", g_dir);
    return checksDone("stream_test_run");
}
