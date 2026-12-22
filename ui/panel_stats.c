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

#define PAD 12.0f
#define SHEET 0xC8000000u
#define PLOT 0x1EFFFFFFu
#define HALFWAY 0x26FFFFFFu
#define NAME 0xFFC9CED6u
#define FRAME_LINE 0xFFF0E442u   // yellow
#define FRAME_OVER 0xFFD55E00u   // vermillion: a frame past the top of the graph
#define GUIDE 0xE0FFFFFFu

#define LANE_TOP (UI_STATS_STRIP_Y + UI_STATS_STRIP_H + 6)
#define LANE_H 78.0f
#define LANE_PLOT_Y 26.0f
#define LANE_PLOT_H 44.0f
#define LANE_GAP 16.0f
#define FIGURE_H 44.0f
#define FIGURE_COLS 4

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
    // The guide over the line, dashed so that the line is seen on it
    if (g->targetMs > 0.0f) {
        float y = y0 + floorf(stripY(g->targetMs, g));
        for (float x = PAD; x < PAD + STATS_GRAPH_COLS; x += 14.0f) {
            ui_fill_rect(cv, x, y - 1.0f, fminf(x + 6.0f, PAD + STATS_GRAPH_COLS), y + 1.0f, GUIDE);
        }
    }
}

static void laneText(int lane, float v, char* buf, size_t cap) {
    if (!statsRead(v)) {
        buf[0] = '\0';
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
    static const char* const NAMES[STATS_LANES] = { "GPU", "CPU", "GPU memory", "Heat" };
    static const uint32_t COLOURS[STATS_LANES] = { 0xFF56B4E9u, 0xFFE69F00u, 0xFF2BC59Au, 0xFFE58CBEu };
    const StatsLane* l = &g->lane[lane];
    char now[32];
    laneText(lane, l->now, now, sizeof(now));
    text(cv, font, UI_WEIGHT_REGULAR, 17.0f, x0, y0 + 19.0f, UI_ALIGN_LEFT, NAME, NAMES[lane]);
    text(cv, font, UI_WEIGHT_MEDIUM, 21.0f, x0 + w, y0 + 19.0f, UI_ALIGN_RIGHT, UI_WHITE, now);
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
    float h = figuresY + FIGURE_H * (float)rows + (rows > 0 ? 8.0f : 2.0f);
    ui_fill_rrect(cv, 0.0f, 0.0f, (float)cv->w, h, 14.0f, SHEET);
    if (g->frames > 0) {
        char buf[48];
        if (g->targetMs > 0.0f) snprintf(buf, sizeof(buf), "Frame time (%.0f Hz)", 1000.0f / g->targetMs);
        else snprintf(buf, sizeof(buf), "Frame time");
        text(cv, font, UI_WEIGHT_REGULAR, 17.0f, PAD, 26.0f, UI_ALIGN_LEFT, NAME, buf);
        snprintf(buf, sizeof(buf), "%.1f ms", g->frameMs);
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
        text(cv, font, UI_WEIGHT_REGULAR, 15.0f, x, y + 14.0f, UI_ALIGN_LEFT, NAME, f[i].name);
        float size = ui_text_fit_size(font, UI_WEIGHT_MEDIUM, 21.0f, 14.0f, f[i].value, cell - 6.0f);
        text(cv, font, UI_WEIGHT_MEDIUM, size, x, y + 35.0f, UI_ALIGN_LEFT, UI_WHITE, f[i].value);
    }
    return (int)ceilf(h);
}
