// See xr_diag.h. GPLv3.
#include "xr_diag.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "xr_heat.h"

// ---- the last minutes

void diagSampleNone(DiagSample* s) {
    memset(s, 0, sizeof(*s));
    sysSampleNone(&s->load);
    s->frameMs = s->worstMs = s->low1Fps = s->targetMs = SYS_NONE;
    s->recvFps = s->askedFps = s->rttMs = s->jitterMs = s->decodeMs = SYS_NONE;
    s->slowed = -1;
}

void diagRingAdd(DiagRing* r, const DiagSample* s) {
    r->s[r->next] = *s;
    r->next = (r->next + 1) % DIAG_SAMPLES;
    if (r->count < DIAG_SAMPLES) {
        r->count++;
    }
}

const DiagSample* diagRingAt(const DiagRing* r, int ago) {
    if (ago < 0 || ago >= r->count) {
        return NULL;
    }
    return &r->s[(r->next - 1 - ago + DIAG_SAMPLES) % DIAG_SAMPLES];
}

float diagRingAge(const DiagRing* r, int ago) {
    const DiagSample *newest = diagRingAt(r, 0), *s = diagRingAt(r, ago);
    return newest != NULL && s != NULL ? (float)((double)(newest->load.atNs - s->load.atNs) / 1e9) : 0.0f;
}

// ---- advice

static int known(float v) {
    return v >= 0.0f;   // not SYS_NONE, and not a NaN
}

// The refreshes of the second that had no new frame, percent
static float missedPct(const DiagSample* s) {
    return s->frames > 0 ? 100.0f * (float)s->missed / (float)(s->frames + s->missed) : 0.0f;
}

static float hottest(const SysSample* s) {
    return s->cpuC > s->gpuC ? s->cpuC : s->gpuC;
}

// The frames that left the PC: those that came and those lost on the way
static float sentFps(const DiagSample* s) {
    float loss = s->load.lossPct;
    return known(loss) && loss < 100.0f ? s->recvFps * 100.0f / (100.0f - loss) : s->recvFps;
}

DiagFinding diagJudge(const DiagSample* s) {
    int stream = known(s->recvFps);
    if (!stream && s->frames <= 0) {
        return DIAG_NO_DATA;
    }
    int asked = s->askedFps > 0.0f;
    if (stream && known(s->load.lossPct) && s->load.lossPct >= DIAG_LOSS_PCT) {
        return DIAG_LOSS;
    }
    if (stream && known(s->jitterMs) && s->jitterMs > DIAG_JITTER_MS) {
        return DIAG_JITTER;
    }
    if (stream && asked && known(s->decodeMs) && s->decodeMs > DIAG_DECODE_PERIODS * 1000.0f / s->askedFps) {
        return DIAG_DECODER;
    }
    int missed = missedPct(s) >= DIAG_MISSED_PCT;
    if (missed && (s->slowed > 0 || hottest(&s->load) >= HEAT_WARN_C)) {
        return DIAG_HEAT;
    }
    if (missed && known(s->load.gpuPct) && s->load.gpuPct >= DIAG_GPU_PCT) {
        return DIAG_GPU;
    }
    if (stream && s->recvFps < DIAG_STALL_FPS) {
        return DIAG_STALL;
    }
    if (stream && asked && sentFps(s) < s->askedFps * DIAG_SOURCE_PCT / 100.0f) {
        return DIAG_SOURCE;
    }
    return missed ? DIAG_MISSED : DIAG_CLEAR;
}

// PROPOSED wording, English as the rest of the graphs. What to try, not what went wrong: the same stutter can
// have several causes.
static void say(DiagFinding f, const DiagSample* s, char* buf, size_t cap) {
    switch (f) {
    case DIAG_NO_DATA: snprintf(buf, cap, "Nothing was measured here."); break;
    case DIAG_CLEAR: snprintf(buf, cap, "Nothing stands out."); break;
    case DIAG_MISSED:
        snprintf(buf, cap, "The headset missed %d frame%s. None of these figures says why.", s->missed,
                 s->missed == 1 ? "" : "s");
        break;
    case DIAG_SOURCE:
        snprintf(buf, cap, "The PC sent %.0f of %.0f fps. If the picture was moving, try lower graphics in the game.",
                 (double)sentFps(s), (double)s->askedFps);
        break;
    case DIAG_GPU:
        snprintf(buf, cap, "Headset GPU at %.0f %%. Try a lower refresh rate, or Supersample, 3D or the glow off.",
                 (double)s->load.gpuPct);
        break;
    case DIAG_HEAT:
        if (s->slowed > 0) {
            snprintf(buf, cap, "Headset %s slowed for heat. Try a lower refresh rate, or 3D or the glow off.",
                     s->slowed == DIAG_SLOWED_CPU ? "CPU" : s->slowed == DIAG_SLOWED_GPU ? "GPU" : "CPU and GPU");
        }
        else {
            snprintf(buf, cap, "Headset at %.0f \u00B0C. Try a lower refresh rate, or 3D or the glow off.",
                     (double)hottest(&s->load));
        }
        break;
    case DIAG_DECODER:
        snprintf(buf, cap, "Decoding took %.0f ms a frame. Try a lower resolution or frame rate.", (double)s->decodeMs);
        break;
    case DIAG_STALL:
        snprintf(buf, cap, "Almost no video came. If the picture was moving, check the PC and the network.");
        break;
    case DIAG_JITTER:
        snprintf(buf, cap, "The network's delay varied by %.0f ms. Try moving closer to the router, or a lower bitrate.",
                 (double)s->jitterMs);
        break;
    case DIAG_LOSS:
        snprintf(buf, cap, "The network lost %.1f %% of the frames. Try a lower bitrate, or moving closer to the router.",
                 (double)s->load.lossPct);
        break;
    }
}

DiagFinding diagAdvice(const DiagRing* r, int ago, float beforeS, float afterS, char* buf, size_t cap) {
    if (cap > 0) {
        buf[0] = '\0';
    }
    const DiagSample* at = diagRingAt(r, ago);
    if (at == NULL || cap == 0) {
        return DIAG_NO_DATA;
    }
    const DiagSample* best = at;
    DiagFinding found = diagJudge(at);
    for (int step = -1; step <= 1; step += 2) {
        const DiagSample* s;
        for (int k = ago + step; (s = diagRingAt(r, k)) != NULL; k += step) {
            float later = (float)((double)(s->load.atNs - at->load.atNs) / 1e9);
            if (later > afterS || later < -beforeS) {
                break;
            }
            DiagFinding f = diagJudge(s);
            if (f > found) {
                found = f;
                best = s;
            }
        }
    }
    say(found, best, buf, cap);
    return found;
}

// ---- the controls

void diagKeyRect(int key, float* x, float* w) {
    static const float X[DIAG_KEYS] = { 0, 12, 70, 160, 218, 314 };
    static const float W[DIAG_KEYS] = { 0, 52, 84, 52, 90, 90 };
    int k = key > DIAG_KEY_NONE && key < DIAG_KEYS ? key : DIAG_KEY_NONE;
    *x = X[k];
    *w = W[k];
}

int diagKeyAt(float x, float y, float rowY, int keys) {
    if (y < rowY || y >= rowY + DIAG_KEY_H) {
        return DIAG_KEY_NONE;
    }
    for (int k = DIAG_KEY_BACK; k < DIAG_KEYS; k++) {
        float kx, kw;
        diagKeyRect(k, &kx, &kw);
        if ((keys & DIAG_KEY_BIT(k)) && x >= kx && x < kx + kw) {
            return k;
        }
    }
    return DIAG_KEY_NONE;
}

int diagViewKeys(const DiagView* v, const DiagRing* live, int canHistory) {
    if (v->history) {
        return DIAG_KEY_BIT(DIAG_KEY_HISTORY);
    }
    const DiagRing* r = v->paused ? &v->held : live;
    int ago = v->paused ? v->ago : 0;
    int keys = canHistory ? DIAG_KEY_BIT(DIAG_KEY_HISTORY) : 0;
    if (r->count > 0) keys |= DIAG_KEY_BIT(DIAG_KEY_PAUSE) | DIAG_KEY_BIT(DIAG_KEY_NETWORK);
    if (ago + 1 < r->count) keys |= DIAG_KEY_BIT(DIAG_KEY_BACK);
    if (v->paused && ago > 0) keys |= DIAG_KEY_BIT(DIAG_KEY_FORWARD);
    return keys;
}

int diagViewPress(DiagView* v, const DiagRing* live, int canHistory, int key, int64_t nowNs, int64_t wallS) {
    if (key <= DIAG_KEY_NONE || key >= DIAG_KEYS || !(diagViewKeys(v, live, canHistory) & DIAG_KEY_BIT(key))) {
        return 0;
    }
    if (key == DIAG_KEY_HISTORY) {
        v->history = !v->history;
    }
    else if (key == DIAG_KEY_NETWORK) {
        v->network = !v->network;
    }
    else if (key == DIAG_KEY_PAUSE && v->paused) {
        v->paused = 0;
    }
    else if (key == DIAG_KEY_FORWARD) {
        v->ago--;
    }
    else {
        if (!v->paused) {
            v->held = *live;
            v->paused = 1;
            v->ago = 0;
            v->wallS = wallS - (nowNs - diagRingAt(live, 0)->load.atNs) / 1000000000LL;
        }
        v->ago += key == DIAG_KEY_BACK;
    }
    v->serial++;
    return 1;
}

void diagViewLive(DiagView* v) {
    if (v->paused || v->history) {
        v->paused = v->history = 0;
        v->serial++;
    }
}

int diagPressStep(DiagPress* p, int src, int key, int down, int edge, int64_t nowNs) {
    if (p->src != 0 && src != p->src - 1) {
        p->src = 0;   // another ray has the pointer
    }
    if (p->src == 0) {
        if (src >= 0 && key != DIAG_KEY_NONE && down && edge) {
            p->src = src + 1;
            p->key = key;
            p->repeated = 0;
            p->nextNs = nowNs + DIAG_REPEAT_AFTER_NS;
        }
        return DIAG_KEY_NONE;
    }
    if (!down) {
        p->src = 0;
        return key == p->key && !p->repeated ? key : DIAG_KEY_NONE;
    }
    if (key == p->key && (key == DIAG_KEY_BACK || key == DIAG_KEY_FORWARD) && nowNs >= p->nextNs) {
        p->repeated = 1;
        p->nextNs = nowNs + DIAG_REPEAT_NS;
        return key;
    }
    return DIAG_KEY_NONE;
}

// ---- the streams before

static float higher(float a, float b) {
    return a > b ? a : b;   // SYS_NONE is under any figure
}

void diagSessionCount(DiagSession* s, uint64_t received, uint64_t lost) {
    int again = received < s->atReceived || lost < s->atLost;
    s->received += again ? received : received - s->atReceived;
    s->lost += again ? lost : lost - s->atLost;
    s->atReceived = received;
    s->atLost = lost;
}

void diagSessionAdd(DiagSession* s, const SysSummary* run, double secs) {
    SysSummary* t = &s->sum;
    if (t->samples == 0 && t->frames == 0) {
        sysSummaryReset(t);
    }
    if (run->fpsN > 0) {
        t->fpsAvg = t->fpsN == 0 ? run->fpsAvg
                : (t->fpsAvg * (float)t->fpsN + run->fpsAvg * (float)run->fpsN) / (float)(t->fpsN + run->fpsN);
        t->fpsN += run->fpsN;
    }
    t->samples += run->samples;
    t->frames += run->frames;
    t->missed += run->missed;
    for (int i = 0; i < SYS_HIST_STEPS; i++) {
        t->hist[i] += run->hist[i];
    }
    t->cpuCMax = higher(t->cpuCMax, run->cpuCMax);
    t->gpuCMax = higher(t->gpuCMax, run->gpuCMax);
    s->secs += secs > 0.0 ? secs : 0.0;
}

int diagSessionStream(const DiagSession* s, DiagStream* out) {
    memset(out, 0, sizeof(*out));
    if (s->key == 0 || s->secs < DIAG_HISTORY_MIN_S) {
        return 0;
    }
    out->key = s->key;
    out->startS = s->startS;
    out->secs = (int)(s->secs + 0.5);
    out->width = s->width;
    out->height = s->height;
    out->rate = s->rate;
    out->codec = s->codec;
    out->tenBit = s->tenBit != 0;
    out->hdr = s->hdr != 0;
    out->fps = s->sum.fpsN > 0 ? s->sum.fpsAvg : SYS_NONE;
    out->low1Fps = sysSummaryLow1Fps(&s->sum);
    out->missed = s->sum.missed;
    uint64_t sent = s->received + s->lost;
    out->lossPct = sent > 0 ? (float)(100.0 * (double)s->lost / (double)sent) : SYS_NONE;
    out->peakC = higher(s->sum.cpuCMax, s->sum.gpuCMax);
    return 1;
}

uint64_t diagStreamKey(const char* pc, const char* app) {
    if (app == NULL || app[0] == '\0') {
        return 0;
    }
    uint64_t h = 14695981039346656037u;   // FNV-1a
    for (const char* p = pc != NULL ? pc : ""; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211u;
    h = (h ^ '\n') * 1099511628211u;
    for (const char* p = app; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211u;
    return h != 0 ? h : 1;
}

int diagHistoryPath(const char* configPath, char* out, size_t cap) {
    const char* slash = strrchr(configPath, '/');
    int dir = slash != NULL ? (int)(slash - configPath) + 1 : 0;
    int n = snprintf(out, cap, "%.*s%s", dir, configPath, DIAG_HISTORY_FILE);
    return n > 0 && (size_t)n < cap;
}

// Whole numbers only, so a locale's decimal comma changes nothing: the rates in tenths, the loss in
// hundredths, the heat in degrees, -1 for a figure not read
static int scaled(float v, float by) {
    return !known(v) ? -1 : v * by < 1e9f ? (int)(v * by + 0.5f) : 1000000000;
}

static float unscaled(int v, float by) {
    return v < 0 ? SYS_NONE : (float)v / by;
}

static int writeLine(FILE* f, const DiagStream* d) {
    return fprintf(f, "%016" PRIx64 " %" PRId64 " %d %d %d %d %d %d %d %d %d %" PRIu64 " %d %d\n", d->key, d->startS,
                   d->secs, d->width, d->height, d->rate, d->codec, d->tenBit, d->hdr, scaled(d->fps, 10.0f),
                   scaled(d->low1Fps, 10.0f), d->missed, scaled(d->lossPct, 100.0f), scaled(d->peakC, 1.0f)) > 0;
}

static int readLine(const char* line, DiagStream* d) {
    int fps, low, loss, heat;
    memset(d, 0, sizeof(*d));
    if (sscanf(line, "%" SCNx64 " %" SCNd64 " %d %d %d %d %d %d %d %d %d %" SCNu64 " %d %d", &d->key, &d->startS,
               &d->secs, &d->width, &d->height, &d->rate, &d->codec, &d->tenBit, &d->hdr, &fps, &low, &d->missed,
               &loss, &heat) != 14 || d->key == 0) {
        return 0;
    }
    d->fps = unscaled(fps, 10.0f);
    d->low1Fps = unscaled(low, 10.0f);
    d->lossPct = unscaled(loss, 100.0f);
    d->peakC = unscaled(heat, 1.0f);
    return 1;
}

// The file's lines, the oldest first, the newest DIAG_HISTORY_ALL of them. Any other line is passed over.
static int readAll(const char* path, DiagStream* all) {
    FILE* f = fopen(path, "r");
    if (f == NULL) {
        return 0;
    }
    char line[256];
    int n = 0;
    DiagStream d;
    while (fgets(line, sizeof(line), f) != NULL) {
        if (!readLine(line, &d)) {
            continue;
        }
        if (n == DIAG_HISTORY_ALL) {
            memmove(all, all + 1, sizeof(*all) * (size_t)--n);
        }
        all[n++] = d;
    }
    fclose(f);
    return n;
}

int diagHistoryLoad(const char* path, uint64_t key, DiagStream* out, int max) {
    DiagStream* all = malloc(sizeof(*all) * DIAG_HISTORY_ALL);
    if (all == NULL) {
        return 0;
    }
    int n = 0;
    for (int i = readAll(path, all) - 1; i >= 0 && n < max; i--) {
        if (all[i].key == key) {
            out[n++] = all[i];
        }
    }
    free(all);
    return n;
}

int diagHistoryAdd(const char* path, const DiagStream* one) {
    char tmp[1100];
    int len = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (len <= 0 || (size_t)len >= sizeof(tmp)) {
        return -ENAMETOOLONG;
    }
    DiagStream* all = malloc(sizeof(*all) * DIAG_HISTORY_ALL);
    if (all == NULL) {
        return -ENOMEM;
    }
    int n = readAll(path, all), same = 0;
    for (int i = 0; i < n; i++) same += all[i].key == one->key;
    FILE* f = fopen(tmp, "w");
    if (f == NULL) {
        int e = errno;
        free(all);
        return -e;
    }
    int ok = fputs("# Moonlight XR: the last streams of each PC and app, for the Graphs stats' History. PC and app (a "
                   "hash), start,\n# seconds, width, height, fps asked for, codec, 10-bit, HDR, fps x10, 1% low x10, "
                   "missed, loss % x100, peak C\n", f) >= 0;
    int drop = same - (DIAG_HISTORY - 1), over = n - (drop > 0 ? drop : 0) + 1 - DIAG_HISTORY_ALL;
    for (int i = 0; i < n; i++) {
        if (all[i].key == one->key && drop > 0) {
            drop--;
        }
        else if (over > 0) {
            over--;
        }
        else {
            ok = writeLine(f, &all[i]) && ok;
        }
    }
    free(all);
    ok = writeLine(f, one) && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(tmp, path) != 0) {
        int e = ok ? errno : EIO;
        unlink(tmp);
        return -e;
    }
    return 0;
}
