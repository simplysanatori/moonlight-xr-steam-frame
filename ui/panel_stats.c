// Moonlight XR Native (lane stats-view): the Graphs stats. A line for the frame time over the last seconds with
// the display's period as a guide, a small graph each for the GPU, the CPU, the GPU's memory and the heat over
// two minutes, and the rest as plain figures. What was not read is left out and the rest closes up. Each graph
// has its own place and name, so no colour has to be told from another; the four are Okabe and Ito's all the same.
//
// The frame time's line is a strip across the slot of its own (UI_STATS_STRIP_Y), drawn alone between the full
// drawings. GPLv3.
#include "panels.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "xr_hud.h"

#define PAD 12.0f
#define SHEET 0xC8000000u
#define PLOT 0x1EFFFFFFu
#define HALFWAY 0x26FFFFFFu
#define NAME 0xFFC9CED6u
#define FRAME_LINE 0xFFF0E442u   // yellow
#define FRAME_OVER 0xFFD55E00u   // vermillion: a frame past the top of the graph
#define GUIDE 0xE0FFFFFFu

#define LANE_TOP (UI_STATS_STRIP_Y + UI_STATS_STRIP_H + 6)
#define LANE_H 63.0f
#define LANE_PLOT_Y 23.0f
#define LANE_PLOT_H 33.0f
#define LANE_GAP 16.0f
#define FIGURE_H 40.0f
#define FIGURE_COLS 4
// Native (lane diag-160): the advice's two lines, kept free with one line too, so that the keys stay where they are
#define ADVICE_SIZE 15.0f
#define ADVICE_LINE 18.0f
#define ADVICE_H 40.0f
#define KEYS_H ((float)(DIAG_KEY_H + UI_STATS_KEYS_PAD))
#define KEY_FACE 0x30FFFFFFu
#define KEY_OFF 0x12FFFFFFu
#define OFF_TEXT 0x60FFFFFFu
#define HISTORY_TOP 32.0f
#define HISTORY_ROW 40.0f

static void text(UiCanvas* cv, UiFont* font, UiWeight w, float size, float x, float y, UiAlign align, uint32_t c,
                 const char* s) {
    ui_text_draw(cv, font, w, size, x, y, align, c, s, (int)strlen(s));
}

// Where v is between lo (the plot's bottom) and hi (its top), kept on it
static float plotY(float v, float lo, float hi, float y0, float h) {
    float t = hi > lo ? (v - lo) / (hi - lo) : 0.0f;
    return y0 + h * (1.0f - (t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t));
}

// On an eighth of a pixel, so that the line is the same to the byte wherever in the atlas the strip is drawn
static float stripY(float v, const StatsGraph* g) {
    return floorf(plotY(v, 0.0f, g->topMs, 1.5f, (float)UI_STATS_STRIP_H - 3.0f) * 8.0f + 0.5f) / 8.0f;
}

// Native (lane diag-160): paused, the second picked, over a graph of the two minutes
static void cursorAt(UiCanvas* cv, const StatsGraph* g, float x0, float w, float y0, float h) {
    if (statsRead(g->cursorAge)) {
        float x = x0 + w - 2.0f - (w - 4.0f) * g->cursorAge / STATS_GRAPH_HISTORY_S;
        ui_fill_rect(cv, x - 1.0f, y0, x + 1.0f, y0 + h, UI_WHITE);
    }
}

static void stripAt(UiCanvas* cv, const StatsGraph* g, float y0) {
    const float h = (float)UI_STATS_STRIP_H;
    ui_fill_rect(cv, PAD, y0, PAD + STATS_GRAPH_COLS, y0 + h, PLOT);
    float lastTop = -1.0f, lastBottom = -1.0f;
    for (int c = 0; c < STATS_GRAPH_COLS; c++) {
        if (g->colHi[c] < 0.0f) {
            lastTop = -1.0f;
            continue;
        }
        float x = PAD + (float)c;
        float top = y0 + stripY(g->colHi[c], g) - 1.5f;
        float bottom = y0 + stripY(g->colLo[c], g) + 1.5f;
        // Joined to the column before it
        float from = top, to = bottom;
        if (lastTop >= 0.0f) {
            if (lastBottom < from) from = lastBottom - 1.5f;
            if (lastTop > to) to = lastTop + 1.5f;
        }
        ui_fill_rect(cv, x, from, x + 1.0f, to, FRAME_LINE);
        if (g->colHi[c] > g->topMs) {
            ui_fill_rect(cv, x, y0, x + 1.0f, y0 + 6.0f, FRAME_OVER);
        }
        lastTop = top;
        lastBottom = bottom;
    }
    cursorAt(cv, g, PAD, STATS_GRAPH_COLS, y0, h);
    // The guide over the line, dashed so that the line is seen on it
    if (g->targetMs > 0.0f) {
        float y = y0 + floorf(stripY(g->targetMs, g));
        for (float x = PAD; x < PAD + STATS_GRAPH_COLS; x += 14.0f) {
            ui_fill_rect(cv, x, y - 1.0f, fminf(x + 6.0f, PAD + STATS_GRAPH_COLS), y + 1.0f, GUIDE);
        }
    }
}

static void laneText(int network, int lane, float v, char* buf, size_t cap) {
    if (!statsRead(v)) {
        buf[0] = '\0';
    }
    else if (network) {
        snprintf(buf, cap, lane == STATS_NET_LOSS ? "%.1f %%" : lane == STATS_NET_RECEIVED ? "%.0f fps" : "%.0f ms", v);
    }
    else if (lane == STATS_LANE_GPU_MEM) {
        if (v < 1000.0f) snprintf(buf, cap, "%.0f MB", v);
        else snprintf(buf, cap, "%.1f GB", v / 1024.0f);
    }
    else {
        snprintf(buf, cap, lane == STATS_LANE_HEAT ? "%.0f \u00b0C" : "%.0f %%", v);
    }
}

static void laneAt(UiCanvas* cv, UiFont* font, const StatsGraph* g, int lane, float x0, float y0, float w) {
    static const char* const NAMES[2][STATS_LANES] = { { "GPU", "CPU", "GPU memory", "Heat" },
                                                       { "Round trip", "Jitter", "Loss", "Received" } };
    static const uint32_t COLOURS[STATS_LANES] = { 0xFF56B4E9u, 0xFFE69F00u, 0xFF2BC59Au, 0xFFE58CBEu };
    const StatsLane* l = &g->lane[lane];
    char now[32];
    laneText(g->network, lane, l->now, now, sizeof(now));
    text(cv, font, UI_WEIGHT_REGULAR, 17.0f, x0, y0 + 18.0f, UI_ALIGN_LEFT, NAME, NAMES[g->network != 0][lane]);
    text(cv, font, UI_WEIGHT_MEDIUM, 21.0f, x0 + w, y0 + 18.0f, UI_ALIGN_RIGHT, UI_WHITE, now);
    float py = y0 + LANE_PLOT_Y;
    ui_fill_rect(cv, x0, py, x0 + w, py + LANE_PLOT_H, PLOT);
    ui_fill_rect(cv, x0, py + LANE_PLOT_H * 0.5f, x0 + w, py + LANE_PLOT_H * 0.5f + 1.0f, HALFWAY);
    float px = 0.0f, lastY = 0.0f, lastAge = 0.0f;
    int joined = 0;
    for (int i = 0; i < g->samples; i++) {
        if (!statsRead(l->v[i])) {
            joined = 0;
            continue;
        }
        float x = x0 + w - 2.0f - (w - 4.0f) * g->age[i] / STATS_GRAPH_HISTORY_S;
        float y = plotY(l->v[i], l->lo, l->hi, py + 2.0f, LANE_PLOT_H - 4.0f);
        joined = joined && lastAge - g->age[i] <= STATS_GRAPH_GAP_S;
        // A sample on its own is a dot
        ui_line(cv, joined ? px : x, joined ? lastY : y, x, y, 3.0f, COLOURS[lane]);
        px = x;
        lastY = y;
        lastAge = g->age[i];
        joined = 1;
    }
    cursorAt(cv, g, x0, w, py, LANE_PLOT_H);
}

typedef struct {
    const char* name;
    char value[24];
} Figure;

static int figures(const StatsGraph* g, Figure* f) {
    int n = 0;
#define FIGURE(v, title, ...) \
    if (statsRead(v)) { \
        f[n].name = title; \
        snprintf(f[n++].value, sizeof(f[0].value), __VA_ARGS__); \
    }
    FIGURE(g->fps, "FPS", "%.0f", g->fps)
    FIGURE(g->low1Fps, "1% low", "%.0f", g->low1Fps)
    FIGURE(g->missed, "Missed", "%.0f", g->missed)
    FIGURE(g->latencyMs, "Latency", "%.0f ms", g->latencyMs)
    FIGURE(g->mbps, g->lowered ? "Lowered rate" : "Bitrate", "%.0f Mb/s", g->mbps)
    FIGURE(g->watts, "Power", "%.1f W", g->watts)
    FIGURE(g->gpuMhz, "GPU clock", "%.0f MHz", g->gpuMhz)
#undef FIGURE
    // Native (lane streaming-160): last, so the others stay where they are, and only into a row that has room
    if (g->videoName[0] && n % FIGURE_COLS != 0) {
        f[n].name = g->videoName;
        snprintf(f[n++].value, sizeof(f[0].value), "%s", g->video);
    }
    return n;
}

void ui_draw_stats_strip(UiCanvas* cv, const StatsGraph* g) {
    ui_fill_rect(cv, 0.0f, 0.0f, (float)cv->w, (float)cv->h, SHEET);
    stripAt(cv, g, 0.0f);
}

// ---- native (lane diag-160): the advice, the keys and the streams before. English, as the rest of the graphs.

static void adviceAt(UiCanvas* cv, UiFont* font, const char* s, float y) {
    UiTextLine line[2];
    int n = ui_text_wrap(font, UI_WEIGHT_REGULAR, ADVICE_SIZE, s, STATS_GRAPH_COLS, line, 2);
    for (int i = 0; i < n && i < 2; i++) {
        ui_text_draw(cv, font, UI_WEIGHT_REGULAR, ADVICE_SIZE, PAD, y + 15.0f + ADVICE_LINE * (float)i, UI_ALIGN_LEFT,
                     UI_WHITE, s + line[i].start, line[i].len);
    }
}

static void keysAt(UiCanvas* cv, UiFont* font, float y, int keys, int history, int paused, int network) {
    const char* const NAMES[DIAG_KEYS] = { "", "", paused ? "Live" : "Pause", "", network ? "Headset" : "Network",
                                           history ? "Graphs" : "History" };
    for (int k = DIAG_KEY_BACK; k < DIAG_KEYS; k++) {
        int on = (keys & DIAG_KEY_BIT(k)) != 0;
        // A step that cannot be taken now is dim; the others are there when they can be pressed
        if (!on && (history || (k != DIAG_KEY_BACK && k != DIAG_KEY_FORWARD))) {
            continue;
        }
        float x, w;
        diagKeyRect(k, &x, &w);
        ui_fill_rrect(cv, x, y, x + w, y + DIAG_KEY_H, 8.0f, on ? KEY_FACE : KEY_OFF);
        uint32_t ink = on ? UI_WHITE : OFF_TEXT;
        float cx = x + w * 0.5f, cy = y + DIAG_KEY_H * 0.5f;
        if (NAMES[k][0]) {
            text(cv, font, UI_WEIGHT_MEDIUM, 17.0f, cx, ui_text_baseline_centered(font, UI_WEIGHT_MEDIUM, 17.0f, cy),
                 UI_ALIGN_CENTER, ink, NAMES[k]);
        }
        else {
            float d = k == DIAG_KEY_BACK ? -6.0f : 6.0f;
            const float arrow[6] = { cx + d, cy, cx - d, cy - 8.0f, cx - d, cy + 8.0f };
            ui_fill_poly(cv, arrow, 3, ink);
        }
    }
}

static void streamAt(UiCanvas* cv, UiFont* font, const DiagStream* d, float y) {
    static const char* const CODECS[] = { "", "H.264", "HEVC", "AV1" };
    char buf[96], part[32];
    time_t start = (time_t)d->startS;
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    localtime_r(&start, &tm);
    int min = (d->secs + 30) / 60;
    if (d->secs < 60) snprintf(part, sizeof(part), "%d s", d->secs);
    else if (min < 60) snprintf(part, sizeof(part), "%d min", min);
    else snprintf(part, sizeof(part), "%d h %d min", min / 60, min % 60);
    size_t n = strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    snprintf(buf + n, sizeof(buf) - n, ", %s", part);
    float size = 14.0f, half = STATS_GRAPH_COLS * 0.5f - 4.0f;
    text(cv, font, UI_WEIGHT_MEDIUM, ui_text_fit_size(font, UI_WEIGHT_MEDIUM, size, 10.0f, buf, half + 14.0f), PAD,
         y + 15.0f, UI_ALIGN_LEFT, UI_WHITE, buf);
    n = (size_t)snprintf(buf, sizeof(buf), "%dx%d", d->width, d->height);
    if (d->rate > 0) n += (size_t)snprintf(buf + n, sizeof(buf) - n, ", %d fps", d->rate);
    if (d->codec > MLXR_HUD_CODEC_NONE && d->codec <= MLXR_HUD_CODEC_AV1) {
        snprintf(buf + n, sizeof(buf) - n, ", %s%s", CODECS[d->codec], d->tenBit ? d->hdr ? " HDR" : " 10-bit" : "");
    }
    text(cv, font, UI_WEIGHT_REGULAR, ui_text_fit_size(font, UI_WEIGHT_REGULAR, size, 10.0f, buf, half - 14.0f),
         PAD + STATS_GRAPH_COLS, y + 15.0f, UI_ALIGN_RIGHT, NAME, buf);
    n = 0;
    buf[0] = '\0';
#define PART(...) n += (size_t)snprintf(buf + n, n < sizeof(buf) ? sizeof(buf) - n : 0, __VA_ARGS__)
    if (statsRead(d->fps)) PART("%.0f fps, ", d->fps);
    if (statsRead(d->low1Fps)) PART("1%% low %.0f, ", d->low1Fps);
    PART("%llu missed", (unsigned long long)d->missed);
    if (statsRead(d->lossPct)) PART(", %.1f %% loss", d->lossPct);
    if (statsRead(d->peakC)) PART(", peak %.0f \u00b0C", d->peakC);
#undef PART
    text(cv, font, UI_WEIGHT_REGULAR, ui_text_fit_size(font, UI_WEIGHT_REGULAR, size, 10.0f, buf, STATS_GRAPH_COLS),
         PAD, y + 32.0f, UI_ALIGN_LEFT, NAME, buf);
}

int ui_draw_stats_history(UiCanvas* cv, UiFont* font, const DiagStream* streams, int n, int keys) {
    float h = HISTORY_TOP + HISTORY_ROW * (float)(n > 0 ? n : 1) + KEYS_H + 4.0f;
    ui_fill_rrect(cv, 0.0f, 0.0f, (float)cv->w, h, 14.0f, SHEET);
    text(cv, font, UI_WEIGHT_MEDIUM, 17.0f, PAD, 24.0f, UI_ALIGN_LEFT, UI_WHITE, "Last Streams of This App");
    for (int i = 0; i < n; i++) {
        streamAt(cv, font, &streams[i], HISTORY_TOP + HISTORY_ROW * (float)i);
    }
    if (n == 0) {
        text(cv, font, UI_WEIGHT_REGULAR, 15.0f, PAD, HISTORY_TOP + 20.0f, UI_ALIGN_LEFT, NAME,
             "None yet. A stream is added when it ends.");
    }
    keysAt(cv, font, h - KEYS_H, keys, 1, 0, 0);
    return (int)ceilf(h);
}

int ui_draw_stats_graphs(UiCanvas* cv, UiFont* font, const StatsGraph* g) {
    Figure f[8];
    int nf = figures(g, f), lanes = 0;
    for (int l = 0; l < STATS_LANES; l++) lanes += g->lane[l].on;
    float top = g->frames > 0 ? (float)LANE_TOP : PAD;
    float figuresY = top + LANE_H * (float)((lanes + 1) / 2);
    int rows = (nf + FIGURE_COLS - 1) / FIGURE_COLS;
    if (g->frames == 0 && lanes == 0 && nf == 0) {
        return 0;
    }
    float adviceY = figuresY + FIGURE_H * (float)rows + 2.0f;
    float keysY = adviceY + (g->advice[0] ? ADVICE_H : 4.0f);
    float h = keysY + (g->keys ? KEYS_H : 2.0f);
    ui_fill_rrect(cv, 0.0f, 0.0f, (float)cv->w, h, 14.0f, SHEET);
    if (g->frames > 0) {
        char buf[48];
        int paused = statsRead(g->cursorAge);
        if (paused && g->targetMs > 0.0f) snprintf(buf, sizeof(buf), "%s (%.0f Hz)", g->when, 1000.0f / g->targetMs);
        else if (paused) snprintf(buf, sizeof(buf), "%s", g->when);
        else if (g->targetMs > 0.0f) snprintf(buf, sizeof(buf), "Frame time (%.0f Hz)", 1000.0f / g->targetMs);
        else snprintf(buf, sizeof(buf), "Frame time");
        text(cv, font, UI_WEIGHT_REGULAR, 17.0f, PAD, 26.0f, UI_ALIGN_LEFT, NAME, buf);
        buf[0] = '\0';
        if (paused && statsRead(g->frameMs)) {
            snprintf(buf, sizeof(buf), "%.1f ms, worst %.1f", g->frameMs, g->worstMs);
        }
        else if (!paused) snprintf(buf, sizeof(buf), "%.1f ms", g->frameMs);
        text(cv, font, UI_WEIGHT_MEDIUM, 21.0f, PAD + STATS_GRAPH_COLS, 26.0f, UI_ALIGN_RIGHT, UI_WHITE, buf);
        stripAt(cv, g, (float)UI_STATS_STRIP_Y);
    }
    const float laneW = (STATS_GRAPH_COLS - LANE_GAP) * 0.5f;
    for (int l = 0, i = 0; l < STATS_LANES; l++) {
        if (g->lane[l].on) {
            laneAt(cv, font, g, l, PAD + (float)(i % 2) * (laneW + LANE_GAP), top + LANE_H * (float)(i / 2), laneW);
            i++;
        }
    }
    const float cell = STATS_GRAPH_COLS / (float)FIGURE_COLS;
    for (int i = 0; i < nf; i++) {
        float x = PAD + cell * (float)(i % FIGURE_COLS), y = figuresY + FIGURE_H * (float)(i / FIGURE_COLS);
        text(cv, font, UI_WEIGHT_REGULAR, 14.0f, x, y + 14.0f, UI_ALIGN_LEFT, NAME, f[i].name);
        float size = ui_text_fit_size(font, UI_WEIGHT_MEDIUM, 21.0f, 14.0f, f[i].value, cell - 6.0f);
        text(cv, font, UI_WEIGHT_MEDIUM, size, x, y + 34.0f, UI_ALIGN_LEFT, UI_WHITE, f[i].value);
    }
    if (g->advice[0]) adviceAt(cv, font, g->advice, adviceY);
    if (g->keys) keysAt(cv, font, keysY, g->keys, 0, statsRead(g->cursorAge), g->network);
    return (int)ceilf(h);
}
