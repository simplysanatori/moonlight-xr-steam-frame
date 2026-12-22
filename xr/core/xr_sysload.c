// See xr_sysload.h. GPLv3.
#include "xr_sysload.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sysSampleNone(SysSample* s) {
    s->atNs = 0;
    s->cpuPct = s->cpuTopPct = s->cpuAppPct = s->gpuPct = s->gpuAppPct = SYS_NONE;
    s->gpuMemMb = s->gpuMemAppMb = s->ramUsedMb = s->ramTotalMb = s->gpuMhz = SYS_NONE;
    s->cpuC = s->gpuC = s->watts = s->fps = s->displayHz = SYS_NONE;
    s->latencyMs = s->mbps = s->lossPct = SYS_NONE;
}

void sysHistoryAdd(SysHistory* h, const SysSample* s) {
    h->s[h->next] = *s;
    h->next = (h->next + 1) % SYS_HISTORY;
    if (h->count < SYS_HISTORY) {
        h->count++;
    }
}

const SysSample* sysHistoryAt(const SysHistory* h, int ago) {
    if (ago < 0 || ago >= h->count) {
        return NULL;
    }
    return &h->s[(h->next - 1 - ago + SYS_HISTORY) % SYS_HISTORY];
}

void frameRingAdd(FrameRing* r, float ms) {
    if (!(ms > 0.0f)) {
        return;
    }
    r->ms[r->next] = ms;
    r->next = (r->next + 1) % FRAME_RING;
    if (r->count < FRAME_RING) {
        r->count++;
    }
}

float frameRingAt(const FrameRing* r, int ago) {
    if (ago < 0 || ago >= r->count) {
        return SYS_NONE;
    }
    return r->ms[(r->next - 1 - ago + FRAME_RING) % FRAME_RING];
}

// The display periods a frame left without a new one of ours, to the nearest
static int missedIn(float ms, float targetMs) {
    if (!(targetMs > 0.0f)) {
        return 0;
    }
    int periods = (int)(ms / targetMs + 0.5f);
    return periods > 1 ? periods - 1 : 0;
}

static int byMs(const void* a, const void* b) {
    float x = *(const float*)a, y = *(const float*)b;
    return x < y ? -1 : x > y;
}

// The nearest rank: the smallest time that pct percent of the frames are at or under
static float rank(const float* sorted, int n, int pct) {
    int k = (n * pct + 99) / 100;
    return sorted[(k < 1 ? 1 : k) - 1];
}

void frameRingFigures(const FrameRing* r, int n, FrameFigures* out) {
    memset(out, 0, sizeof(*out));
    if (n <= 0 || n > r->count) {
        n = r->count;
    }
    if (n == 0) {
        out->avgMs = out->p95Ms = out->p99Ms = out->maxMs = out->low1Fps = SYS_NONE;
        return;
    }
    float ms[FRAME_RING];
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        ms[i] = frameRingAt(r, i);
        sum += ms[i];
        out->missed += missedIn(ms[i], r->targetMs);
    }
    qsort(ms, (size_t)n, sizeof(ms[0]), byMs);
    out->frames = n;
    out->avgMs = (float)(sum / n);
    out->p95Ms = rank(ms, n, 95);
    out->p99Ms = rank(ms, n, 99);
    out->maxMs = ms[n - 1];
    int worst = (n + 99) / 100;
    double slow = 0.0;
    for (int i = n - worst; i < n; i++) {
        slow += ms[i];
    }
    out->low1Fps = (float)(1000.0 * worst / slow);
}

void sysSummaryReset(SysSummary* s) {
    memset(s, 0, sizeof(*s));
    s->cpuAvg = s->cpuMax = s->gpuAvg = s->gpuMax = s->gpuMemMaxMb = SYS_NONE;
    s->cpuCMax = s->gpuCMax = s->wattsAvg = s->wattsMax = s->fpsAvg = s->fpsMin = s->gpuMhzAvg = SYS_NONE;
}

// A figure into its mean and its highest; one not read counts for neither
static void mean(float v, float* avg, int* n) {
    if (v == SYS_NONE) {
        return;
    }
    (*n)++;
    *avg = *n == 1 ? v : *avg + (v - *avg) / (float)*n;
}

static void highest(float v, float* max) {
    if (v != SYS_NONE && (*max == SYS_NONE || v > *max)) {
        *max = v;
    }
}

void sysSummaryAdd(SysSummary* s, const SysSample* one) {
    s->samples++;
    // Samples come a second apart: a longer gap is the headset set down, not stream time
    int64_t gap = one->atNs - s->lastNs;
    s->secs += s->lastNs != 0 && gap > 0 && gap < 5000000000LL ? (double)gap / 1e9 : 1.0;
    s->lastNs = one->atNs;
    mean(one->cpuPct, &s->cpuAvg, &s->cpuN);
    highest(one->cpuPct, &s->cpuMax);
    mean(one->gpuPct, &s->gpuAvg, &s->gpuN);
    highest(one->gpuPct, &s->gpuMax);
    mean(one->gpuMhz, &s->gpuMhzAvg, &s->mhzN);
    highest(one->gpuMemMb, &s->gpuMemMaxMb);
    highest(one->cpuC, &s->cpuCMax);
    highest(one->gpuC, &s->gpuCMax);
    mean(one->watts, &s->wattsAvg, &s->wattsN);
    highest(one->watts, &s->wattsMax);
    if (one->fps != SYS_NONE) {
        if (s->fpsMin == SYS_NONE || one->fps < s->fpsMin) {
            s->fpsMin = one->fps;
        }
        mean(one->fps, &s->fpsAvg, &s->fpsN);
    }
}

void sysSummaryFrame(SysSummary* s, float ms, float targetMs) {
    if (!(ms > 0.0f)) {
        return;
    }
    s->frames++;
    s->missed += (uint64_t)missedIn(ms, targetMs);
    if (ms > s->worstMs) {
        s->worstMs = ms;
    }
    int step = ms >= (SYS_HIST_STEPS - 1) / 20.0f ? SYS_HIST_STEPS - 1 : (int)(ms * 20.0f + 0.5f);
    s->hist[step]++;
}

float sysSummaryLow1Fps(const SysSummary* s) {
    if (s->frames == 0) {
        return SYS_NONE;
    }
    uint64_t worst = (s->frames + 99) / 100, left = worst;
    double sum = 0.0;
    for (int i = SYS_HIST_STEPS - 1; i >= 0 && left > 0; i--) {
        uint64_t take = s->hist[i] < left ? s->hist[i] : left;
        sum += (double)take * (double)i / 20.0;
        left -= take;
    }
    return sum > 0.0 ? (float)(1000.0 * (double)worst / sum) : SYS_NONE;
}

// snprintf onto the end of buf
__attribute__((format(printf, 3, 4))) static void add(char* buf, size_t cap, const char* fmt, ...) {
    size_t n = strlen(buf);
    if (n + 1 >= cap) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + n, cap - n, fmt, ap);
    va_end(ap);
}

void sysSummaryLine(const SysSummary* s, double secs, int width, int height, int rate, const char* mode3d,
                    char* buf, size_t cap) {
    if (cap == 0) {
        return;
    }
    long t = secs > 0.0 ? (long)(secs + 0.5) : 0;
    buf[0] = '\0';
    add(buf, cap, "perf summary: ");
    if (t >= 3600) {
        add(buf, cap, "%ld:%02ld:%02ld", t / 3600, t / 60 % 60, t % 60);
    }
    else {
        add(buf, cap, "%ld:%02ld", t / 60, t % 60);
    }
    add(buf, cap, ", %dx%d at %d, 3D %s", width, height, rate, mode3d);
    if (s->fpsAvg != SYS_NONE) {
        add(buf, cap, ", %.1f fps", (double)s->fpsAvg);
    }
    float low = sysSummaryLow1Fps(s);
    if (low != SYS_NONE) {
        add(buf, cap, ", 1 %% low %.0f, %llu missed", (double)low, (unsigned long long)s->missed);
    }
    if (s->cpuAvg != SYS_NONE) {
        add(buf, cap, ", CPU %.0f %% (%.0f max)", (double)s->cpuAvg, (double)s->cpuMax);
    }
    if (s->gpuAvg != SYS_NONE) {
        add(buf, cap, ", GPU %.0f %% (%.0f max)", (double)s->gpuAvg, (double)s->gpuMax);
        if (s->gpuMhzAvg != SYS_NONE) {
            add(buf, cap, " at %.0f MHz", (double)s->gpuMhzAvg);
        }
    }
    else if (s->gpuMhzAvg != SYS_NONE) {
        add(buf, cap, ", GPU at %.0f MHz", (double)s->gpuMhzAvg);
    }
    if (s->gpuMemMaxMb != SYS_NONE) {
        add(buf, cap, ", GPU memory %.0f MB", (double)s->gpuMemMaxMb);
    }
    if (s->cpuCMax != SYS_NONE) {
        add(buf, cap, ", %.0f C CPU", (double)s->cpuCMax);
    }
    if (s->gpuCMax != SYS_NONE) {
        add(buf, cap, ", %.0f C GPU", (double)s->gpuCMax);
    }
    if (s->wattsAvg != SYS_NONE) {
        add(buf, cap, ", %.1f W", (double)s->wattsAvg);
    }
}

// "12" or "n/a"
static const char* num(float v, int decimals, char* out, size_t cap) {
    if (v == SYS_NONE) {
        snprintf(out, cap, "n/a");
    }
    else {
        snprintf(out, cap, "%.*f", decimals, (double)v);
    }
    return out;
}

void sysLoadLine(const SysSample* s, const FrameFigures* f, char* buf, size_t cap) {
    char a[16], b[16], c[16];
    if (cap == 0) {
        return;
    }
    buf[0] = '\0';
    add(buf, cap, "CPU %s %% (busiest %s, ours %s)", num(s->cpuPct, 0, a, sizeof(a)),
        num(s->cpuTopPct, 0, b, sizeof(b)), num(s->cpuAppPct, 0, c, sizeof(c)));
    add(buf, cap, ", GPU %s %% (ours %s)", num(s->gpuPct, 0, a, sizeof(a)), num(s->gpuAppPct, 0, b, sizeof(b)));
    add(buf, cap, ", GPU memory %s MB (ours %s)", num(s->gpuMemMb, 0, a, sizeof(a)),
        num(s->gpuMemAppMb, 0, b, sizeof(b)));
    add(buf, cap, ", RAM %s of %s MB", num(s->ramUsedMb, 0, a, sizeof(a)), num(s->ramTotalMb, 0, b, sizeof(b)));
    add(buf, cap, ", %s W", num(s->watts, 1, a, sizeof(a)));
    if (f->frames > 0) {
        add(buf, cap, "; frame %.2f ms avg (95 %% %.2f, 99 %% %.2f, max %.2f), 1 %% low %.0f, %d missed",
            (double)f->avgMs, (double)f->p95Ms, (double)f->p99Ms, (double)f->maxMs, (double)f->low1Fps, f->missed);
    }
}
