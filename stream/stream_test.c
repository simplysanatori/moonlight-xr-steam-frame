// Moonlight XR Native (lane streamtest-160): see stream_test.h. GPLv3.
#include "stream_test.h"

#include <stdio.h>
#include <string.h>

#include "../xr/core/xr_abr.h"

// ---- measuring ------------------------------------------------------------------------

#define WINDOW_MS 1000

void mlxr_st_meter_reset(MlxrStMeter* m) {
    memset(m, 0, sizeof(*m));
}

static double perSecond(uint64_t from, uint64_t to, int64_t ms) {
    return ms > 0 && to > from ? (double)(to - from) * 1000.0 / (double)ms : 0.0;
}

void mlxr_st_meter_add(MlxrStMeter* m, const MlxrStCounters* c) {
    if (!m->have) {
        m->first = m->last = m->window = *c;
        m->have = 1;
        return;
    }
    m->last = *c;
    if (c->ms - m->window.ms < WINDOW_MS) return;
    double fps = perSecond(m->window.received, c->received, c->ms - m->window.ms);
    if (!m->windows || fps < m->worstFps) m->worstFps = fps;
    m->windows++;
    if (c->rttMs >= 0) {
        m->rttSum += c->rttMs;
        m->jitterSum += c->jitterMs > 0 ? c->jitterMs : 0;
        m->rttN++;
    }
    m->window = *c;
}

static double percent(uint64_t part, uint64_t whole) {
    return whole ? 100.0 * (double)part / (double)whole : 0.0;
}

void mlxr_st_meter_read(const MlxrStMeter* m, MlxrStMeasure* out) {
    memset(out, 0, sizeof(*out));
    out->rttMs = out->jitterMs = out->decodeMs = out->hostMs = -1;
    if (!m->have) return;
    const MlxrStCounters *a = &m->first, *b = &m->last;
    int64_t ms = b->ms - a->ms;
    uint64_t lost = b->lost - a->lost;
    uint64_t expected = b->packetsExpected - a->packetsExpected, got = b->packetsReceived - a->packetsReceived;
    out->ms = (int)ms;
    out->frames = b->received - a->received;
    out->receivedFps = perSecond(a->received, b->received, ms);
    out->decodedFps = perSecond(a->decoded, b->decoded, ms);
    out->worstFps = m->windows ? m->worstFps : out->receivedFps;
    out->frameLoss = percent(lost, out->frames + lost);
    out->packetLoss = expected > got ? percent(expected - got, expected) : 0;   // a late packet counts as received
    if (m->rttN) {
        out->rttMs = m->rttSum / m->rttN;
        out->jitterMs = m->jitterSum / m->rttN;
    }
    if (b->decodeN > a->decodeN) out->decodeMs = (b->decodeMsSum - a->decodeMsSum) / (double)(b->decodeN - a->decodeN);
    if (b->hostN > a->hostN) out->hostMs = (b->hostMsSum - a->hostMsSum) / (double)(b->hostN - a->hostN);
    out->kbps = ms > 0 ? (int)((double)(b->bytes - a->bytes) * 8.0 / (double)ms) : 0;
    out->codec = b->codec;
}

// ---- judging --------------------------------------------------------------------------

static int networkBad(const MlxrStMeasure* m) {   // Calibration.java's NETWORK
    return m->frameLoss > 1 || m->packetLoss > 2 || m->jitterMs > 12 || m->rttMs > 100;
}

// The hardware decoder works on more than one frame at a time, so a frame may take longer than its own turn; falling
// behind shows in the pictures that come out. More than a frame and a half each is too close to that to offer.
static int decoderBad(const MlxrStMode* asked, const MlxrStMeasure* m, double periods) {
    return m->frames >= MLXR_ST_MIN_FRAMES &&
           (m->decodedFps < m->receivedFps * .93 || m->decodeMs > periods * 1000.0 / asked->fps);
}

int mlxr_st_clearly_bad(const MlxrStMode* asked, const MlxrStMeasure* m) {
    if (m->ms < 2000) return 0;
    if (m->packetLoss > 8 || m->rttMs > 200) return 1;
    if (m->frames < MLXR_ST_MIN_FRAMES) return 0;
    if (m->frameLoss > 5) return 1;
    return m->decodedFps < m->receivedFps * .75 || decoderBad(asked, m, 2.5);
}

void mlxr_st_judge(MlxrStResult* r, int connected) {
    const MlxrStMeasure* m = &r->m;
    r->bitrateProven = r->rateProven = 0;
    if (!connected || (m->frames == 0 && !networkBad(m))) {   // no whole frame, but packets lost: the network's
        r->verdict = MLXR_ST_FAILED;
        return;
    }
    if (m->codec && m->codec != r->mode.codec) {
        r->verdict = MLXR_ST_CHANGED;
        return;
    }
    r->rateProven = m->receivedFps >= r->mode.fps * MLXR_ST_RATE_SHARE && m->worstFps >= r->mode.fps * .65;
    r->bitrateProven = m->kbps >= r->mode.kbps * MLXR_ST_BITRATE_SHARE;
    // Fewer frames than asked is no fault by itself: the PC sends them when its picture changes. It is one when each
    // took the PC most of its turn to make.
    if (networkBad(m)) r->verdict = MLXR_ST_NETWORK;
    else if (m->frames < MLXR_ST_MIN_FRAMES) r->verdict = MLXR_ST_LITTLE;
    else if (decoderBad(&r->mode, m, 1.5)) r->verdict = MLXR_ST_DECODER;
    else if (!r->rateProven && m->hostMs > 900.0 / r->mode.fps) r->verdict = MLXR_ST_PC;
    else r->verdict = MLXR_ST_GOOD;
}

// ---- the plan -------------------------------------------------------------------------

int mlxr_st_cap_kbps(int kind) {
    switch (kind) {
    case MLXR_ABR_ADAPTER: return 150000;
    case MLXR_ABR_WIRED:
    case MLXR_ABR_USB: return 300000;
    default: return 200000;
    }
}

int mlxr_st_low_hz(int hz) {
    if (hz >= 120) return hz / 2;
    if (hz > 72) return 72;
    return 60;
}

int mlxr_st_pick_sizes(const int* w, const int* h, int n, int outW[MLXR_ST_MAX_SIZES], int outH[MLXR_ST_MAX_SIZES]) {
    static const int heights[MLXR_ST_MAX_SIZES] = { 1080, 1440, 2160 };
    int count = 0, last = -1;
    for (int k = 0; k < MLXR_ST_MAX_SIZES; k++) {
        int best = -1, bestOff = 0;
        for (int i = 0; i < n; i++) {
            int off = h[i] > heights[k] ? h[i] - heights[k] : heights[k] - h[i];
            if (best < 0 || off < bestOff) {
                best = i;
                bestOff = off;
            }
        }
        if (best <= last) continue;
        last = best;
        outW[count] = w[best];
        outH[count] = h[best];
        count++;
    }
    return count;
}

void mlxr_st_plan_init(MlxrStPlan* p, const MlxrStSetup* s) {
    memset(p, 0, sizeof(*p));
    p->s = *s;
    if (p->s.hz < 60) p->s.hz = 60;
    if (p->s.nSizes > MLXR_ST_MAX_SIZES) p->s.nSizes = MLXR_ST_MAX_SIZES;
    p->lowHz = mlxr_st_low_hz(p->s.hz);
}

static double pixels(const MlxrStMode* m) {
    return (double)m->width * m->height * m->fps;
}

// Whether a codec is out for a mode: the PC would not send it, or the headset or the PC could not keep up with it at
// this many pixels a second or fewer. One that gave no stream is out where it never worked, or at that size and up.
static int codecOut(const MlxrStPlan* p, const MlxrStMode* m, int codec) {
    if (codec == MLXR_ST_H264 && (m->width > 4096 || m->height > 4096)) return 1;
    int worked = 0, failed = 0, failedLighter = 0;
    for (int i = 0; i < p->n; i++) {
        const MlxrStResult* r = &p->r[i];
        if (r->mode.codec != codec) continue;
        int lighter = pixels(&r->mode) <= pixels(m);
        if (r->verdict == MLXR_ST_CHANGED) return 1;
        if ((r->verdict == MLXR_ST_DECODER || r->verdict == MLXR_ST_PC) && lighter) return 1;
        if (r->verdict == MLXR_ST_FAILED) {
            failed++;
            failedLighter += lighter;
        } else {
            worked = 1;
        }
    }
    int only = p->s.codecs == MLXR_ST_BIT(codec);
    return worked ? failedLighter > 0 : failed > only;   // the only codec there is gets a second chance
}

// The rank-th best codec still in for the mode; 0 for none
static int codecFor(const MlxrStPlan* p, const MlxrStMode* m, int rank) {
    static const int order[] = { MLXR_ST_AV1, MLXR_ST_HEVC, MLXR_ST_H264 };
    for (int i = 0; i < 3; i++) {
        if (!(p->s.codecs & MLXR_ST_BIT(order[i])) || codecOut(p, m, order[i])) continue;
        if (rank-- == 0) return order[i];
    }
    return 0;
}

static const MlxrStResult* goodAt(const MlxrStPlan* p, int w, int h, int fps) {
    for (int i = p->n - 1; i >= 0; i--) {
        const MlxrStResult* r = &p->r[i];
        if (r->verdict == MLXR_ST_GOOD && r->mode.width == w && r->mode.height == h && r->mode.fps == fps) return r;
    }
    return NULL;
}

static int anyGood(const MlxrStPlan* p) {
    for (int i = 0; i < p->n; i++) {
        if (p->r[i].verdict == MLXR_ST_GOOD) return 1;
    }
    return 0;
}

enum { W_SMALL, W_MID, W_LARGE, W_MID_RAISED, W_MID_CODEC, W_LARGE_LOW, W_SMALL_H264, W_MID_LOW, W_LIGHT };
#define LIGHT_KBPS 10000

// One wish of the plan with the results so far taken in; 0 when it is not wanted (any more)
static int wishMode(const MlxrStPlan* p, int wish, MlxrStResult* out) {
    const MlxrStSetup* s = &p->s;
    int last = s->nSizes - 1, mid = last >= 1 ? 1 : 0;
    int size = 0, fps = s->hz, rank = 0;
    if (p->tries[wish] >= 2) return 0;
    switch (wish) {
    case W_SMALL: break;
    case W_MID:
        if (mid < 1) return 0;
        size = mid;
        break;
    case W_LARGE:
        if (last < 2) return 0;
        size = last;
        break;
    case W_MID_RAISED: size = mid; break;
    case W_MID_CODEC: size = mid; rank = 1; break;
    case W_LARGE_LOW: size = last; fps = p->lowHz; break;
    case W_SMALL_H264: break;
    case W_MID_LOW: size = mid; fps = p->lowHz; break;
    case W_LIGHT: fps = p->lowHz; break;
    }
    if (s->nSizes < 1) return 0;
    MlxrStMode m = { s->width[size], s->height[size], fps, 0, 0 };
    // the slower rate is for a size that did not run at the headset's; the light one for when nothing did
    if ((wish == W_LARGE_LOW || wish == W_MID_LOW) && (fps == s->hz || goodAt(p, m.width, m.height, s->hz))) return 0;
    if (wish == W_LIGHT && anyGood(p)) return 0;
    m.codec = wish == W_SMALL_H264 ? MLXR_ST_H264 : codecFor(p, &m, rank);
    if (!m.codec || !(s->codecs & MLXR_ST_BIT(m.codec)) || codecOut(p, &m, m.codec)) return 0;

    int usual = s->usualKbps(m.width, m.height, m.fps);
    m.kbps = usual;
    out->raised = 0;
    if (wish == W_LIGHT && m.kbps > LIGHT_KBPS) m.kbps = LIGHT_KBPS;
    if (wish == W_MID_RAISED) {
        const MlxrStResult* base = goodAt(p, m.width, m.height, fps);
        if (!base || !base->bitrateProven || base->mode.kbps < usual) return 0;
        m.codec = base->mode.codec;
        m.kbps = usual * 2;
        out->raised = 1;
    }
    if (m.kbps > s->capKbps) m.kbps = s->capKbps;
    if (p->linkKbps && m.kbps > p->linkKbps) m.kbps = p->linkKbps;
    if (out->raised && m.kbps < usual * 1.25) return 0;
    if (wish != W_LIGHT && m.kbps < usual / 4) return 0;   // too thin for the size to be worth offering
    if (m.kbps < MLXR_ABR_FLOOR_KBPS) m.kbps = MLXR_ABR_FLOOR_KBPS;
    for (int i = 0; i < p->n; i++) {
        if (memcmp(&p->r[i].mode, &m, sizeof(m)) == 0) return 0;
    }
    // A second go is for a try that failed; what a good or a still one said stands
    for (int i = 0; i < p->n; i++) {
        if (p->r[i].wish == wish && (p->r[i].verdict == MLXR_ST_GOOD || p->r[i].verdict == MLXR_ST_LITTLE)) return 0;
    }
    out->mode = m;
    out->wish = wish;
    return 1;
}

int mlxr_st_plan_next(const MlxrStPlan* p, int elapsedMs, MlxrStResult* out) {
    memset(out, 0, sizeof(*out));
    if (p->n >= MLXR_ST_MAX_TRIES || elapsedMs + p->s.tryMs > p->s.budgetMs) return 0;
    // no stream twice running from the start: the third would not have one either
    if (p->n == 2 && p->r[0].verdict == MLXR_ST_FAILED && p->r[1].verdict == MLXR_ST_FAILED) return 0;
    // nor does a screen that shows nothing new start to for the fourth
    if (p->n == 3 && p->r[0].verdict == MLXR_ST_LITTLE && p->r[1].verdict == MLXR_ST_LITTLE &&
        p->r[2].verdict == MLXR_ST_LITTLE) {
        return 0;
    }
    for (int w = 0; w < MLXR_ST_WISHES; w++) {
        if (wishMode(p, w, out)) return 1;
    }
    return 0;
}

void mlxr_st_plan_add(MlxrStPlan* p, const MlxrStResult* r) {
    if (p->n >= MLXR_ST_MAX_TRIES) return;
    p->r[p->n++] = *r;
    if (r->wish >= 0 && r->wish < MLXR_ST_WISHES) p->tries[r->wish]++;
    if (r->verdict != MLXR_ST_NETWORK) return;
    // half of what the network did not carry, or the most it did carry when that is more
    int next = r->mode.kbps / 2;
    for (int i = 0; i < p->n; i++) {
        const MlxrStResult* g = &p->r[i];
        if (g->verdict == MLXR_ST_GOOD && g->bitrateProven && g->mode.kbps < r->mode.kbps && g->mode.kbps > next) {
            next = g->mode.kbps;
        }
    }
    if (!p->linkKbps || next < p->linkKbps) p->linkKbps = next;
}

// ---- the answer -----------------------------------------------------------------------

enum { LATENCY, BALANCED, PICTURE };

// Calibration.java's COMPETITIVE, BALANCED and QUALITY
static double score(const MlxrStResult* r, int kind) {
    const MlxrStMeasure* m = &r->m;
    double steady = r->rateProven ? m->worstFps / r->mode.fps : 1.0;   // a still desktop's rate says nothing
    if (steady > 1) steady = 1;
    double detail = r->mode.height / 1080.0, speed = r->mode.fps / 60.0, mbps = r->mode.kbps / 1000.0;
    double risk = m->frameLoss * 12 + m->packetLoss * 5 + (m->jitterMs > 0 ? m->jitterMs : 0) + (1 - steady) * 20;
    double delay = (m->rttMs > 0 ? m->rttMs : 0) + (m->decodeMs > 0 ? m->decodeMs : 0) + 1000.0 / r->mode.fps;
    switch (kind) {
    case LATENCY: return speed * 14 - delay - risk - mbps / 10;
    case BALANCED: return (detail < 1.34 ? detail : 1.34) * 30 + speed * 9 - delay * .45 - risk * 1.5 - mbps / 8;
    default: return detail * 45 + speed * 6 - delay * .3 - risk + mbps / 20;   // the same size: the higher bitrate
    }
}

static int proven(const MlxrStResult* r) {
    return r->rateProven + r->bitrateProven;
}

static int bestOf(const MlxrStPlan* p, int level, int kind) {
    int best = -1;
    double top = 0;
    for (int i = 0; i < p->n; i++) {
        const MlxrStResult* r = &p->r[i];
        if (r->verdict != MLXR_ST_GOOD || proven(r) < level || (r->raised && !r->bitrateProven)) continue;
        double v = score(r, kind);
        if (best < 0 || v > top) {
            best = i;
            top = v;
        }
    }
    return best;
}

void mlxr_st_pick(const MlxrStPlan* p, MlxrStPicks* out) {
    int level = 0;
    for (int i = 0; i < p->n; i++) {
        if (p->r[i].verdict == MLXR_ST_GOOD && proven(&p->r[i]) > level) level = proven(&p->r[i]);
    }
    out->latency = bestOf(p, level, LATENCY);
    out->balanced = bestOf(p, level, BALANCED);
    out->picture = bestOf(p, level, PICTURE);
    out->limit = MLXR_ST_GOOD;
    if (out->balanced >= 0) return;
    // Nothing good: what stood in the way of the lightest try that ran
    const MlxrStResult* light = NULL;
    for (int i = 0; i < p->n; i++) {
        const MlxrStResult* r = &p->r[i];
        if (r->verdict == MLXR_ST_FAILED || r->verdict == MLXR_ST_CHANGED) continue;
        if (!light || pixels(&r->mode) < pixels(&light->mode) ||
            (pixels(&r->mode) == pixels(&light->mode) && r->mode.kbps < light->mode.kbps)) {
            light = r;
        }
    }
    out->limit = light ? light->verdict : p->n ? p->r[p->n - 1].verdict : MLXR_ST_FAILED;
}

// ---- lines ----------------------------------------------------------------------------

const char* mlxr_st_codec_name(int codec) {
    switch (codec) {
    case MLXR_ST_H264: return "h264";
    case MLXR_ST_HEVC: return "hevc";
    case MLXR_ST_AV1: return "av1";
    default: return "none";
    }
}

const char* mlxr_st_verdict_name(MlxrStVerdict v) {
    static const char* const names[] = { "good", "network", "decoder", "pc", "little", "changed", "failed" };
    return (unsigned)v < sizeof(names) / sizeof(*names) ? names[v] : "failed";
}

void mlxr_st_mode_text(const MlxrStMode* m, char* buf, size_t cap) {
    snprintf(buf, cap, "size=%dx%d fps=%d codec=%s kbps=%d", m->width, m->height, m->fps,
             mlxr_st_codec_name(m->codec), m->kbps);
}

void mlxr_st_result_text(const MlxrStResult* r, char* buf, size_t cap) {
    char mode[96];
    const MlxrStMeasure* m = &r->m;
    mlxr_st_mode_text(&r->mode, mode, sizeof(mode));
    snprintf(buf, cap,
             "%s limit=%s rx=%.1f dec=%.1f worst=%.1f loss=%.2f ploss=%.2f rtt=%.1f jitter=%.1f decms=%.1f hostms=%.1f "
             "got=%d rate_proven=%d bitrate_proven=%d",
             mode, mlxr_st_verdict_name(r->verdict), m->receivedFps, m->decodedFps, m->worstFps, m->frameLoss,
             m->packetLoss, m->rttMs, m->jitterMs, m->decodeMs, m->hostMs, m->kbps, r->rateProven, r->bitrateProven);
}
