// Moonlight XR Native: the panels' art. Upstream drew every panel in Java
// (XrPanels.java) on a loader thread and handed the bitmaps down through the
// nativeUpload* entry points; the frame loop showed whichever sheet the state
// asked for. Here lane U's rasterisers draw each panel into its slot of the
// UI atlas only when what it shows has changed (a view "key" per panel
// compared with the one it was last drawn from).
//
// Native: the frame loop only decides what changed. With a swapchain atlas
// (xrPanelsSetAsync) the drawing itself goes to one worker thread, as
// upstream's loader thread did: a cog redraw takes 4-7 ms and the keyboard or
// picker ~10 ms on the Frame's CPU, most of an 11.1 ms frame at 90 Hz, and the
// owner saw the head-tracked world judder while the menu was open. The frame
// loop hands the worker a job (a copy of everything the panel is drawn from),
// the worker draws it into a buffer of its own, and the frame loop copies a
// finished buffer into the atlas on a later frame, after that frame's fence.
// Only the newest job of a slot is drawn. A CPU-only atlas (the tests and
// snapshots) draws on the caller's thread, as before.
//
// What draws where:
//   settings panel     UI_PANEL_COG, with the thumbs, rings, readouts and the
//                      hover drawn in (upstream: separate quads)
//   clock strip        UI_PANEL_CLOCK, over the panel while it is up
//   keyboard           UI_PANEL_KEYBOARD per sheet and lit modifiers; the key
//                      under the ray is upstream's outline ring quad
//   exit prompt        UI_PANEL_EXIT per hovered button (upstream: 3 sheets)
//   3D button's menu   UI_PANEL_STEREO_PICK per hovered row
//   picker             UI_PANEL_PICKER once; hover and choice are ring quads
//   bar buttons        UI_PANEL_BUTTON_ATLAS once (every face, BTN_CELL_*)
//   hint, Ko-fi        once, when first wanted
//   report sheet       UI_PANEL_REPORT from the native report form
//   toast              UI_PANEL_TOAST per notice
//   stats              ATLAS_OVERLAY, the session's stats lines or the graphs, which
//                      come whole once a second, and between those their frame graph
//                      alone, ATLAS_STATS_STRIP inside it (updateGraphs)
//   splash             ATLAS_SPLASH, the logo and its line (xr_splash.c)
//   launcher lists     UI_PANEL_PC_LIST / UI_PANEL_APP_LIST, with the hover
// GPLv3.
#define _GNU_SOURCE // pthread_setname_np
#include "xr_host.h"
#include "xr_native.h"
#include "xr_bugzip.h"
#include "xr_report.h"
#include "sentry.h"
#include "xr_keyboard.h"

#include "text.h"

#include <pthread.h>
#ifndef MLXR_VERSION
#define MLXR_VERSION "dev"
#endif

// Native (lane a11y-2): room for the cog's key, which holds the whole Settings (near 3 KB): at
// 2048 the key was cut inside the settings, so the tab, the hover and the rest after them never
// asked for a redraw on their own (CogKey's assert below)
#define KEY_MAX 7168   // (lane perapp-160: 4608 before the apps' looks)

// ---- a panel drawing, as the worker gets it ------------------------------------------

typedef enum { JOB_PANEL, JOB_CLOCK, JOB_REPORT, JOB_TOAST, JOB_OVERLAY, JOB_PC_LIST, JOB_APP_LIST, JOB_SPLASH,
               JOB_GRAPHS, JOB_GRAPH_STRIP } JobKind;

// Native (lane stats-view): what the graphs are drawn from, copied for the job. The working out (a sort of the
// frame times among it) is the worker's too.
typedef struct {
    SysHistory history;   // not filled in for the strip alone
    FrameRing frames;
    MlxrHudCum video;     // native (lane streaming-160): the stream's codec and depth
    // Native (lane diag-160): the last minutes, or those held while paused, which of them is picked, and what
    // the page is of; for the streams before (streams), the file they are read from here
    DiagRing diag;
    int paused, ago, network, keys;
    int64_t wallS;
    int streams;
    char historyPath[1100];
    uint64_t historyKey;
    char fit[160];        // native (lane detect-160): the advice when nothing else is wrong
} GraphData;

// Everything a panel is drawn from, by value: the worker never reads the
// context. view.settings and view.stereo_reason are pointed at this job's own
// copies just before it is drawn (jobFix), as the job moves about.
typedef struct {
    int kind;
    int slot;
    UiView view;
    Settings settings;
    char stereoReason[96];
    char text[1024];  // clock line, toast line, stats lines (native: room for a long stats line)
    int outW, outH;   // native: what the stats window drew (pixels of its slot), for the quad
    int wrist;        // native (lane stats-view): the lines are for the wrist, in larger type
    int outKeys;      // native (lane diag-160): the keys drawn under the graphs
    int outStrip;     // the graphs drew their frame graph, so the strip has a place
    GraphData* graph; // owned by the job
    char more[256];   // the toast's quieter line
    char note[2048];  // report form (native 1.4.0: room for a 500-character suggestion)
    int focus, hover, canSend;
    // native (lane sentry-reports): the sheet's kind and face, Send, and what is sent (owned by the job)
    int reportKind, reportFace, remote, canUpload, previewPage, logLines, vrLines;
    char logName[48];
    char headline[128];
    char hint[256];
    int chip, noteMax;
    char* body;
    int toastKind, toastArg;
    unsigned splashKey;   // native (lane wave6-splash): names the words drawn
    int splashStep, splashAlpha;
    int clockBattery, clockCharging, clockSlow;   // native (lane wave3-hud): the clock strip's extras
    int clockGlance;          // native (lane wristglance-160): drawn for the wrist
    char clockPlayed[24];
    UiPcItem* pcs;    // launcher lists, owned by the job
    UiAppItem* apps;
    int count, page, loading, failed;
    UiHover listHover;
    char pcName[64];
    int64_t queuedNs;
} PanelJob;

typedef struct {
    int w, h;          // the slot's rectangle in the atlas
    PanelJob pending;  // the newest drawing wanted, not yet taken
    int hasPending;
    uint8_t* work;     // the worker's canvas (w*h RGBA8)
    uint8_t* done;     // the last finished drawing, waiting for the frame loop
    int hasDone;
    PanelJob doneJob;  // what it was drawn from (lists freed)
    UiHits doneHits;
} SlotWork;

typedef struct XrPanels {
    unsigned char key[ATLAS_SLOTS][KEY_MAX];
    int keyLen[ATLAS_SLOTS];
    int drawn[ATLAS_SLOTS];
    UiHits launcherHits;
    int launcherSlot;
    UiView lastView;
    Settings lastSettings;
    char lastStereoReason[96];
    UiFont* font;     // the drawing thread's only
    // The report form (XrReportForm.java): the note, which takes
    // the keys
    char reportNote[2048];
    int glanceUp;             // native (lane wristglance-160): the glance, at the last look
    int reportFocus;
    // Native (lane sentry-reports, 1.4.0): the chosen chips (1 and up, 0 none), and a Crash's hint line
    int reportArea, reportDuring;
    char reportHint[256];
    // Native (lane sentry-reports): what See What's Sent shows (its page; a new one bumps the count), the
    // crash offer's headline, and the word while a report is made or sent
    char* reportPreview;
    int reportPage, reportPreviewSeq, reportLogLines, reportVrLines;
    char reportLogName[48];
    UiStr reportHeadline;
    UiStr reportBusy;
    // Native: the worker. lock guards slots[], busy, quit and the stats.
    pthread_mutex_t lock;
    pthread_cond_t wake;   // a job is waiting, or quit
    pthread_cond_t idle;   // a job finished
    pthread_t thread;
    int threaded;
    int busy;
    int quit;
    SlotWork slots[ATLAS_SLOTS];
    int64_t drawNs;
    int draws;
    // Native (lane stats-view): when the graphs were last drawn whole and their strip (0 to draw at once), and
    // the drawing thread's: the GPU memory's scale, and what the graphs are worked out into
    int64_t graphsNs, stripNs;
    float memTop;
    StatsGraph graph;
    int64_t waitNs;   // from asking to the drawing landing in the atlas, worst of the window
} XrPanels;

int xrPanelsCreate(XrCtx* ctx) {
    XrPanels* p = calloc(1, sizeof(XrPanels));
    if (p == NULL) {
        return 0;
    }
    p->launcherSlot = -1;
    p->reportFocus = REPORT_ZONE_NOTE;
    p->reportHeadline = UIS_REPORT_CRASH_UNEXPECTED;
    p->reportBusy = UIS_REPORT_PREPARING;
    ctx->reportCanSend = xrReportCanSend();
    pthread_mutex_init(&p->lock, NULL);
    pthread_cond_init(&p->wake, NULL);
    pthread_cond_init(&p->idle, NULL);
    for (int s = 0; s < ATLAS_SLOTS; s++) {
        UiRectPx r = xrAtlasRect(s);
        p->slots[s].w = r.w > 0 ? r.w : 0;
        p->slots[s].h = r.h > 0 ? r.h : 0;
    }
    ctx->panels = p;
    // Ready as upstream says it once Java's art has arrived; here the art is
    // drawn the first time the panel shows
    ctx->pickerReady = 1;
    ctx->envButtonReady = 1;
    ctx->cogButtonReady = 1;
    ctx->cogThumbReady = 1;
    ctx->kbButtonReady = 1;
    ctx->exitButtonReady = 1;
    ctx->rayButtonReady = 1;
    ctx->aimButtonReady = 1;
    // The 3D button only shows with a stereo mode (a depth model or a test
    // pattern), as upstream leaves it out of a session without stereo
    ctx->padButtonReady = 1; // M3: the pad reaches the host
    ctx->stereoButtonReady = ctx->stereoMode != DEPTH_MODE_OFF;
    ctx->kofiReady = 1;
    // Native (1.3.3): the sheet asks with or without hands (the hand
    // lock hint itself still waits on hintWanted, which needs them)
    ctx->hintReady = 1;
    ctx->cogClockReady = 1;
    // The keyboard's layout, which upstream's Java handed down with the art
    xrKeyboardFillTables(ctx);
    return 1;
}

static void jobFree(PanelJob* j) {
    free(j->pcs);
    free(j->apps);
    free(j->body);
    free(j->graph);
    j->graph = NULL;
    j->pcs = NULL;
    j->apps = NULL;
    j->body = NULL;
}

void xrPanelsDestroy(XrCtx* ctx) {
    XrPanels* p = ctx->panels;
    if (p == NULL) {
        return;
    }
    if (p->threaded) {
        pthread_mutex_lock(&p->lock);
        p->quit = 1;
        pthread_cond_broadcast(&p->wake);
        pthread_mutex_unlock(&p->lock);
        pthread_join(p->thread, NULL);
    }
    for (int s = 0; s < ATLAS_SLOTS; s++) {
        if (p->slots[s].hasPending) {
            jobFree(&p->slots[s].pending);
        }
        free(p->slots[s].work);
        free(p->slots[s].done);
    }
    pthread_cond_destroy(&p->idle);
    pthread_cond_destroy(&p->wake);
    pthread_mutex_destroy(&p->lock);
    free(p->reportPreview);
    free(p);
    ctx->panels = NULL;
}

const UiHits* xrPanelsLauncherHits(XrCtx* ctx) {
    return ctx->panels != NULL ? &ctx->panels->launcherHits : NULL;
}

void xrPanelsStats(XrCtx* ctx, int* draws, double* ms) {
    XrPanels* p = ctx->panels;
    *draws = 0;
    *ms = 0.0;
    if (p == NULL) {
        return;
    }
    pthread_mutex_lock(&p->lock);
    *draws = p->draws;
    *ms = p->draws ? p->drawNs / 1e6 / p->draws : 0.0;
    p->draws = 0;
    p->drawNs = 0;
    pthread_mutex_unlock(&p->lock);
}

double xrPanelsWorstWaitMs(XrCtx* ctx) {
    XrPanels* p = ctx->panels;
    if (p == NULL) {
        return 0.0;
    }
    pthread_mutex_lock(&p->lock);
    double ms = p->waitNs / 1e6;
    p->waitNs = 0;
    pthread_mutex_unlock(&p->lock);
    return ms;
}

const UiView* xrPanelsLastView(XrCtx* ctx) {
    return ctx->panels != NULL ? &ctx->panels->lastView : NULL;
}

// Whether a slot's key differs from the one it was last drawn with; keeps it
static int keyChanged(XrPanels* p, int slot, const void* key, int len) {
    if (len > KEY_MAX) {
        len = KEY_MAX;
    }
    if (p->drawn[slot] && p->keyLen[slot] == len && memcmp(p->key[slot], key, (size_t)len) == 0) {
        return 0;
    }
    memcpy(p->key[slot], key, (size_t)len);
    p->keyLen[slot] = len;
    p->drawn[slot] = 1;
    return 1;
}

// ---- drawing a job (either thread) and landing it (frame loop) ------------------------

static void jobFix(PanelJob* j) {
    j->view.settings = &j->settings;
    j->view.stereo_reason = j->stereoReason[0] ? j->stereoReason : NULL;
}

// A job for one of the panels drawn from the view alone
static void jobPanel(PanelJob* j, int slot, const UiView* v) {
    memset(j, 0, sizeof(*j));
    j->kind = JOB_PANEL;
    j->slot = slot;
    j->view = *v;
    if (v->settings != NULL) {
        j->settings = *v->settings;
    }
    if (v->stereo_reason != NULL) {
        snprintf(j->stereoReason, sizeof(j->stereoReason), "%s", v->stereo_reason);
    }
}

// Native (owner: "it cuts off text on the right side"): the stats lines laid
// out to fit the slot. The lines were drawn at a fixed 17 px from the left
// and the app's lines ("hw decode ... errors", "audio ... (stream totals)")
// are wider than the 384 px slot, so their right ends were cut. Every line
// now wraps at the slot's width (at a space, or mid-word if one word is
// wider than the slot), and the type steps down from 17 px only if the
// wrapped lines would run past the slot's height. The window is as tall as
// its lines, so the quad (xr_layers.c) shows just that much of the slot.
#define OVERLAY_PAD 12.0f
#define OVERLAY_MAX_LINES 96
#define OVERLAY_MIN_SIZE 10.0f

typedef struct {
    const char* s;
    int len;
    int indent;   // a continuation of the line above
} OverlayLine;

static int overlayWrap(UiFont* font, float size, float maxW, const char* text, OverlayLine* out) {
    int n = 0;
    float indentPx = size * 0.8f;
    const char* s = text;
    while (*s != '\0' && n < OVERLAY_MAX_LINES) {
        const char* e = strchr(s, '\n');
        int len = e != NULL ? (int)(e - s) : (int)strlen(s);
        int indent = 0;
        while (len > 0 && n < OVERLAY_MAX_LINES) {
            float room = maxW - (indent ? indentPx : 0.0f);
            if (ui_text_width(font, UI_WEIGHT_REGULAR, size, s, len) <= room) {
                out[n].s = s;
                out[n].len = len;
                out[n].indent = indent;
                n++;
                break;
            }
            // The longest prefix that fits, then back to the last space
            int fit = 1;
            for (int k = 2; k <= len; k++) {
                if (ui_text_width(font, UI_WEIGHT_REGULAR, size, s, k) > room) {
                    break;
                }
                fit = k;
            }
            int cut = fit;
            for (int k = fit; k > 0; k--) {
                if (s[k] == ' ' || s[k - 1] == ' ') {
                    cut = s[k] == ' ' ? k : k - 1;
                    break;
                }
            }
            if (cut <= 0) {
                cut = fit;
            }
            out[n].s = s;
            out[n].len = cut;
            out[n].indent = indent;
            n++;
            s += cut;
            len -= cut;
            while (len > 0 && *s == ' ') {
                s++;
                len--;
            }
            indent = 1;
        }
        s = e != NULL ? e + 1 : s + len;
        if (e == NULL) {
            break;
        }
    }
    return n;
}

// Lays the text out and draws it; says the extent it used in j->outW/outH
static void overlayDraw(UiCanvas* cv, UiFont* font, PanelJob* j) {
    static OverlayLine lines[OVERLAY_MAX_LINES];
    float maxW = (float)cv->w - 2.0f * OVERLAY_PAD;
    // Native (lane stats-view): on the wrist the window is a sixth the size or so, so its type starts larger,
    // and one line may wrap
    float size = j->wrist ? 26.0f : 17.0f;
    int n = 0;
    // Native (lane wave3-hud): a text of one line (the Lite stats) keeps to one line: the type steps down to fit
    // it, to 12 px, instead of the line wrapping
    if (strchr(j->text, '\n') == NULL && !j->wrist) {
        while (size > 12.0f && ui_text_width(font, UI_WEIGHT_REGULAR, size, j->text, (int)strlen(j->text)) > maxW) {
            size -= 1.0f;
        }
    }
    for (; size >= OVERLAY_MIN_SIZE; size -= 1.0f) {
        n = overlayWrap(font, size, maxW, j->text, lines);
        if ((float)n * size * 1.35f + 2.0f * OVERLAY_PAD - size * 0.35f <= (float)cv->h) {
            break;
        }
    }
    if (size < OVERLAY_MIN_SIZE) {
        size = OVERLAY_MIN_SIZE;
        n = overlayWrap(font, size, maxW, j->text, lines);
    }
    float lh = size * 1.35f;
    int h = (int)ceilf((float)n * lh + 2.0f * OVERLAY_PAD - size * 0.35f);
    if (h > cv->h) {
        h = cv->h;
    }
    if (h < 24) {
        h = 24;
    }
    ui_fill_rrect(cv, 0.0f, 0.0f, (float)cv->w, (float)h, 14.0f, 0xB0000000u);
    float y = OVERLAY_PAD + size;
    for (int i = 0; i < n && y < (float)h; i++) {
        ui_text_draw(cv, font, UI_WEIGHT_REGULAR, size, OVERLAY_PAD + (lines[i].indent ? size * 0.8f : 0.0f), y,
                     UI_ALIGN_LEFT, 0xFFFFFFFFu, lines[i].s, lines[i].len);
        y += lh;
    }
    j->outW = cv->w;
    j->outH = h;
}

// Native (lane diag-160): what the last minutes add to the graphs
static void graphDiag(StatsGraph* g, const GraphData* d) {
    if (d->diag.count == 0) {
        return;
    }
    statsGraphDiag(g, &d->diag, d->paused, d->ago, d->network);
    g->keys = d->keys;
    if (d->paused) {
        time_t at = (time_t)(d->wallS - (int64_t)(diagRingAge(&d->diag, d->ago) + 0.5f));
        struct tm tm;
        memset(&tm, 0, sizeof(tm));
        localtime_r(&at, &tm);
        strftime(g->when, sizeof(g->when), "%H:%M:%S", &tm);
        diagAdvice(&d->diag, d->ago, DIAG_MOMENT_S, DIAG_MOMENT_S, g->advice, sizeof(g->advice));
    }
    else if (diagAdvice(&d->diag, 0, DIAG_LIVE_S, 0.0f, g->advice, sizeof(g->advice)) == DIAG_CLEAR && d->fit[0]) {
        snprintf(g->advice, sizeof(g->advice), "%s", d->fit);
    }
}

// Draws the job onto a cleared canvas. 0: nothing drawn (no font)
static int jobDraw(XrPanels* p, PanelJob* j, UiCanvas* cv, UiHits* hits) {
    jobFix(j);
    ui_hits_clear(hits);
    switch (j->kind) {
    case JOB_PANEL: ui_draw_panel((UiPanelId)j->slot, cv, &j->view, NULL); break;
    case JOB_CLOCK: {
        UiClock c = { j->text, j->clockBattery, j->clockCharging, j->clockSlow, j->clockPlayed };
        ui_draw_clock_strip(cv, &c);
        break;
    }
    case JOB_REPORT: {
        UiReport r;
        memset(&r, 0, sizeof(r));
        r.note = j->note;
        r.focus = j->focus;
        r.hover = j->hover;
        r.can_send = j->canSend;
        r.kind = j->reportKind;
        r.face = j->reportFace;
        r.remote = j->remote;
        r.can_upload = j->canUpload;
        r.headline = j->headline;
        r.preview = j->body;
        r.page = j->previewPage;
        r.log_lines = j->logLines;
        r.vrtiming_lines = j->vrLines;
        r.log_name = j->logName;
        r.hint = j->hint;
        r.chip = j->chip;
        r.note_max = j->noteMax;
        ui_draw_report(cv, &r, NULL);
        break;
    }
    case JOB_TOAST: ui_draw_toast(cv, j->text, j->more, j->more[0] == '/' || j->more[0] == '~'); break;
    case JOB_SPLASH: xrSplashDraw(cv, j->text, j->splashAlpha); break;
    case JOB_OVERLAY:
    case JOB_GRAPHS: {
        if (p->font == NULL) {
            p->font = ui_font_default();
            if (p->font == NULL) {
                return 0;
            }
        }
        if (j->kind == JOB_OVERLAY) {
            overlayDraw(cv, p->font, j);
            break;
        }
        // Native (lane diag-160): the streams before, read here so the frame loop reads no file
        if (j->graph->streams) {
            DiagStream before[DIAG_HISTORY];
            int n = diagHistoryLoad(j->graph->historyPath, j->graph->historyKey, before, DIAG_HISTORY);
            j->outW = cv->w;
            j->outH = ui_draw_stats_history(cv, p->font, before, n, j->graph->keys);
            j->outKeys = j->graph->keys;
            break;
        }
        // Native (lane stats-view)
        statsGraphBuild(&p->graph, &j->graph->history, &j->graph->frames, &p->memTop);
        mlxr_stats_video_figure(&j->graph->video, p->graph.videoName, sizeof(p->graph.videoName), p->graph.video,
                                sizeof(p->graph.video)); // native (lane streaming-160)
        p->graph.lowered = j->graph->video.valid && j->graph->video.lowered;
        graphDiag(&p->graph, j->graph);   // native (lane diag-160)
        j->outW = cv->w;
        j->outH = ui_draw_stats_graphs(cv, p->font, &p->graph);
        j->outKeys = p->graph.keys;
        j->outStrip = p->graph.frames > 0 && !j->graph->paused;
        break;
    }
    case JOB_GRAPH_STRIP:
        statsGraphFrames(&p->graph, &j->graph->frames);
        ui_draw_stats_strip(cv, &p->graph);
        break;
    case JOB_PC_LIST: {
        UiPcList l;
        memset(&l, 0, sizeof(l));
        l.items = j->pcs;
        l.count = j->count;
        l.page = j->page;
        l.selected = -1;
        l.hover = j->listHover;
        ui_draw_pc_list(cv, &l, hits);
        break;
    }
    case JOB_APP_LIST: {
        UiAppList l;
        memset(&l, 0, sizeof(l));
        l.pc_name = j->pcName;
        l.items = j->apps;
        l.count = j->count;
        l.page = j->page;
        l.selected = -1;
        l.loading = j->loading;
        l.failed = j->failed;
        l.hover = j->listHover;
        ui_draw_app_list(cv, &l, hits);
        break;
    }
    default: return 0;
    }
    return 1;
}

// What a drawing changes besides its pixels, once it is in the atlas
static void jobLand(XrCtx* ctx, XrPanels* p, const PanelJob* j, const UiHits* hits) {
    switch (j->kind) {
    case JOB_PANEL:
        if (j->slot == UI_PANEL_FIRSTRUN) {
            ctx->firstRunReady = 1;
        }
        else if (j->slot == UI_PANEL_PADCARD) {
            ctx->padCardReady = 1;
        }
        if (j->slot == UI_PANEL_HOST) {
            ctx->hostDrawnWrist = j->view.host_wrist;   // native (lane deck-160): whose drawing it is
        }
        if (j->slot == UI_PANEL_COG) {
            ctx->cogDrawnCal = j->view.eyecal_step;   // native (lane eye-calibration): which face is up
            p->lastSettings = j->settings;
            snprintf(p->lastStereoReason, sizeof(p->lastStereoReason), "%s", j->stereoReason);
            p->lastView = j->view;
            p->lastView.settings = &p->lastSettings;
            p->lastView.stereo_reason = p->lastStereoReason[0] ? p->lastStereoReason : NULL;
        }
        break;
    case JOB_CLOCK: ctx->glanceDrawn = j->clockGlance; break;   // native (lane wristglance-160)
    case JOB_REPORT: ctx->reportReady = 1; break;
    case JOB_TOAST:
        ctx->toastDrawnKind = j->toastKind;
        ctx->toastDrawnArg = j->toastArg;
        ctx->toastArtReady = 1;
        break;
    case JOB_SPLASH:
        ctx->splashUi.drawnKey = j->splashKey;
        ctx->splashUi.drawnStep = j->splashStep;
        ctx->splashUi.artReady = 1;
        break;
    case JOB_OVERLAY:
    case JOB_GRAPHS:
        ctx->overlayStrip = j->outStrip;   // native (lane stats-view)
        ctx->statsKeys = j->outKeys;       // native (lane diag-160)
        ctx->overlayW = j->outW;
        ctx->overlayH = j->outH;
        ctx->overlayHasContent = 1;
        break;
    case JOB_PC_LIST:
    case JOB_APP_LIST:
        if (p->launcherSlot == j->slot) {
            p->launcherHits = *hits;
        }
        break;
    default: break;
    }
}

// The worker: newest job of each slot, the panels the ray is on first
static const int JOB_ORDER[] = { UI_PANEL_COG, UI_PANEL_KEYBOARD, UI_PANEL_EXIT,
                                 UI_PANEL_STEREO_PICK, UI_PANEL_TOAST,
                                 UI_PANEL_PC_LIST, UI_PANEL_APP_LIST, UI_PANEL_REPORT, UI_PANEL_PICKER,
                                 UI_PANEL_CLOCK };

static int nextJob(XrPanels* p) {
    for (size_t i = 0; i < sizeof(JOB_ORDER) / sizeof(JOB_ORDER[0]); i++) {
        if (p->slots[JOB_ORDER[i]].hasPending) {
            return JOB_ORDER[i];
        }
    }
    for (int s = 0; s < ATLAS_SLOTS; s++) {
        if (p->slots[s].hasPending) {
            return s;
        }
    }
    return -1;
}

static void* panelWorker(void* arg) {
    XrPanels* p = arg;
    pthread_setname_np(pthread_self(), "mlxr-panels");
    pthread_mutex_lock(&p->lock);
    for (;;) {
        int s;
        while (!p->quit && (s = nextJob(p)) < 0) {
            pthread_cond_wait(&p->wake, &p->lock);
        }
        if (p->quit) {
            break;
        }
        SlotWork* sw = &p->slots[s];
        PanelJob job = sw->pending;
        sw->hasPending = 0;
        p->busy = 1;
        if (sw->work == NULL) {
            sw->work = malloc((size_t)sw->w * (size_t)sw->h * 4);
        }
        uint8_t* work = sw->work;
        pthread_mutex_unlock(&p->lock);

        static UiHits hits; // the worker's only
        int64_t t0 = nowNs();
        int ok = 0;
        if (work != NULL) {
            UiCanvas cv;
            ui_cv_init(&cv, work, sw->w, sw->h);
            ui_cv_clear(&cv);
            ok = jobDraw(p, &job, &cv, &hits);
        }
        int64_t t1 = nowNs();
        jobFree(&job);

        pthread_mutex_lock(&p->lock);
        if (ok) {
            sw->work = sw->done;
            sw->done = work;
            sw->doneJob = job;
            sw->doneHits = hits;
            sw->hasDone = 1;
            p->draws++;
            p->drawNs += t1 - t0;
        }
        p->busy = 0;
        pthread_cond_broadcast(&p->idle);
    }
    pthread_mutex_unlock(&p->lock);
    return NULL;
}

// Finished drawings into the atlas: frame loop only, after the frame's fence
// (xrAtlasTouch copies into the staging buffer the GPU reads)
static void collect(XrCtx* ctx, XrPanels* p) {
    if (!p->threaded) {
        return;
    }
    uint8_t* atlas = xrAtlasPixels(ctx);
    // Native (1.3.4): with two frames in flight xrAtlasTouch may wait for the frame before's copy out of the
    // staging buffer (up to xrGpuWaitFor's limit). That wait is made here, before the lock, so the panel
    // worker is not held behind it (the keyboard's drawings came late); the touches below then find it done.
    // Nothing else submits between the two (frame loop only). With one frame in flight it returns at once.
    // Native (lane stats-view): the stats, which come up to four times a second all through a game, never make
    // the frame wait: with nothing else to land they are left for a frame that finds the copies done.
    int any = 0, stats = 0;
    pthread_mutex_lock(&p->lock);
    for (int s = 0; s < ATLAS_SLOTS; s++) {
        int* kind = s == ATLAS_OVERLAY || s == ATLAS_STATS_STRIP ? &stats : &any;
        *kind |= p->slots[s].hasDone;
    }
    pthread_mutex_unlock(&p->lock);
    if (!any && (!stats || xrAtlasCopying(ctx))) {
        return;
    }
    int64_t now = nowNs();   // before the wait, as before: the log's panel wait does not count the GPU's copy
    xrAtlasWaitCopies(ctx);
    pthread_mutex_lock(&p->lock);
    for (int s = 0; s < ATLAS_SLOTS; s++) {
        SlotWork* sw = &p->slots[s];
        if (!sw->hasDone) {
            continue;
        }
        sw->hasDone = 0;
        if (s == ATLAS_STATS_STRIP && !ctx->overlayStrip) {
            continue;   // native (lane stats-view): another style is up by now
        }
        UiRectPx r = xrAtlasRect(s);
        for (int y = 0; y < sw->h; y++) {
            memcpy(atlas + ((size_t)(r.y + y) * UI_ATLAS_W + (size_t)r.x) * 4, sw->done + (size_t)y * sw->w * 4,
                   (size_t)sw->w * 4);
        }
        jobLand(ctx, p, &sw->doneJob, &sw->doneHits);
        xrAtlasTouch(ctx, s);
        if (now - sw->doneJob.queuedNs > p->waitNs) {
            p->waitNs = now - sw->doneJob.queuedNs;
        }
    }
    pthread_mutex_unlock(&p->lock);
}

// A drawing wanted: drawn here and now with a CPU-only atlas, else handed to
// the worker (replacing an older one of the slot not yet taken)
static void submit(XrCtx* ctx, XrPanels* p, PanelJob* j) {
    int slot = j->slot;
    j->queuedNs = nowNs();
    if (!p->threaded) {
        static UiHits hits;
        UiRectPx r = xrAtlasRect(slot);
        UiCanvas cv;
        ui_cv_sub(&cv, xrAtlasPixels(ctx), UI_ATLAS_W, r.x, r.y, r.w, r.h);
        ui_cv_clear(&cv);
        int64_t t0 = nowNs();
        int ok = jobDraw(p, j, &cv, &hits);
        int64_t t1 = nowNs();
        if (ok) {
            jobLand(ctx, p, j, &hits);
            xrAtlasTouch(ctx, slot);
            pthread_mutex_lock(&p->lock);
            p->draws++;
            p->drawNs += t1 - t0;
            pthread_mutex_unlock(&p->lock);
        }
        jobFree(j);
        return;
    }
    pthread_mutex_lock(&p->lock);
    SlotWork* sw = &p->slots[slot];
    if (sw->hasPending) {
        jobFree(&sw->pending);
    }
    sw->pending = *j;
    sw->hasPending = 1;
    pthread_cond_signal(&p->wake);
    pthread_mutex_unlock(&p->lock);
}

// A slot's drawings not yet landed are dropped (the report sheet reopened)
static void dropSlot(XrPanels* p, int slot) {
    pthread_mutex_lock(&p->lock);
    SlotWork* sw = &p->slots[slot];
    if (sw->hasPending) {
        jobFree(&sw->pending);
        sw->hasPending = 0;
    }
    sw->hasDone = 0;
    pthread_mutex_unlock(&p->lock);
}

int xrPanelsSetAsync(XrCtx* ctx) {
    XrPanels* p = ctx->panels;
    if (p == NULL || p->threaded) {
        return p != NULL;
    }
    if (pthread_create(&p->thread, NULL, panelWorker, p) != 0) {
        LOGW("panels: no worker thread, drawing on the frame loop");
        return 0;
    }
    p->threaded = 1;
    LOGI("panels: drawn on a worker thread");
    return 1;
}

void xrPanelsFlush(XrCtx* ctx) {
    XrPanels* p = ctx->panels;
    if (p == NULL || !p->threaded) {
        return;
    }
    pthread_mutex_lock(&p->lock);
    while (p->busy || nextJob(p) >= 0) {
        pthread_cond_wait(&p->idle, &p->lock);
    }
    pthread_mutex_unlock(&p->lock);
    collect(ctx, p);
}

// The view a panel is drawn from: the live settings and what the context says
static void buildView(XrCtx* ctx, const Settings* live, UiView* v) {
    ui_view_init(v, live);
    v->session.head_aim = headAimSwitchOn(ctx->headAimSetting, ctx->headAimFlipped);
    v->session.pad_mode = ctx->motion.on ? -1 : ctx->padMode;   // -1: motion aim, neither (lane motionaim-160)
    v->session.ray = raySwitchOn(ctx->raySetting, ctx->rayFlipped);
    v->session.stereo_on = ctx->stereoLive;
    v->cog_tab = ctx->cogTab;
    // The room up, as the environment id the Room tab's rows are stored under
    int style = roomEffective(ctx);
    v->room_env = style >= ROOM_STYLE_FIRST && style <= ROOM_STYLE_LAST ? ENV_ID_HOME_THEATER + style - 1 : -1;
    v->curve_ok = ctx->cylinderSupported;
    v->stereo_ok = ctx->stereoMode != DEPTH_MODE_OFF;
    v->stereo_source = ctx->stereoSource;
    v->bar_show_aim = headAimCanAct(ctx);
    v->bar_show_stereo = ctx->stereoButtonReady;
    v->bar_show_here = xrBringHereCanAct(ctx);
    v->kb_sheet = ctx->kbState;
    v->kb_mods = ctx->kbMods | (ctx->hostChord.active ? ctx->hostChord.mods : 0);
    v->kb_layout = xrKeyboardLayout(ctx);
    v->kb_map = xrKeyboardMap(ctx);
    v->kb_oneshot = ctx->kbFull.oneshot | (ctx->hostChord.active ? ctx->hostChord.mods : 0);
    // the Compact keyboard's locked modifiers (KB_STICKY_SHIFT is KBF_LSHIFT's bit)
    v->kb_locked = v->kb_layout == KB_LAYOUT_FULL ? ctx->kbFull.locked : ctx->kbSticky.locked;
    v->kb_chord = ctx->hostChord.active ? 1 + (ctx->hostEditStep == XR_HOSTEDIT_KEYS) : 0;
    v->kb_chord_mods = ctx->hostChord.mods;
    v->kb_accent = ctx->kbHold.row;
    v->kb_accent_first = ctx->kbHold.rowFirst;
    v->kb_compose = ctx->hostCompose.active ? 1 + (ctx->hostEditStep != XR_HOSTEDIT_NONE) : 0;
    if (ctx->hostCompose.active) {
        xrHostComposeTail(ctx->hostCompose.text, 14, v->kb_compose_text, sizeof(v->kb_compose_text));
    }
    if (xrKeyboardKana(ctx)) {
        v->kana = ctx->kanaShown;
    }
    v->kb_caps = ctx->kbFull.caps;
    v->kb_chip = !ctx->reportOpen && !ctx->hostCompose.active;   // a text field of ours stays Compact
    v->version = MLXR_VERSION;   // the top-level VERSION file, through CMake
    v->report_can_send = ctx->reportCanSend;   // native (lane sentry-reports)
    v->report_queued = ctx->reportQueued;
    v->report_badge = ctx->reportBadge;
    v->commit = NULL;
    v->log_path = "~/Games/MoonlightXRNative/moonlight.log";
    // M6: why the 3D is off (off in settings, no model, the model failed)
    v->stereo_reason = ctx->depthReason[0] ? ctx->depthReason : ui_str(UIS_THREE_D_OFF_IN_SETTINGS);
    v->env_live_cells = ctx->pickerCells;
    v->env_selected = -1;
    v->exit_question = ctx->launcher != LAUNCHER_NONE ? ui_str(UIS_NATIVE_EXIT_APP) : NULL;
    v->exit_disconnect = exitPromptHasDisconnect(ctx);
    v->lower_mbps = (ctx->lowerKbps + 500) / 1000;   // native (lane streaming-160)
    v->hint_kind = ctx->hintKind;   // native (1.3.3): the hand lock hint; (1.3.4) the passthrough sheets
    v->pt_hides = (xrPassthroughHidesModels(ctx) ? UI_PT_HIDES_CONTROLLERS : 0u)
                | (xrPassthroughHidesGlow(ctx) ? UI_PT_HIDES_GLOW : 0u);   // native (1.3.4)
    v->steam_kb_why = xrSteamKbWhy(ctx);   // native (lane steamkb-160)
    v->passwin_why = xrPassWinWhy(ctx);   // native (lane pass-160)
    v->gun = ctx->lightgun.active;   // native (1.3.4): the light gun sets the pointer's rows
    v->cpu_all_already = ctx->cpuAllAlready;   // native (1.4.0)
    v->pad = ctx->padLive;   // Native (lane wave3-cards): the pad card, and the first-run card's wording
    v->access_eyes = xrAccessEyes(ctx);   // Native (lane a11y-tab): the Accessibility tab's eye line
    v->access_row = xrAccessHoverRow(ctx);   // Native (lane a11y-2): and the row its footer describes
    v->access_cal = ctx->eyeCalResult;        // Native (lane eye-calibration): the last run, and a run's face
    v->eyecal_step = xrEyeCalStep(ctx);
}

// What the ray is on in the settings panel, as lane U's hover
static UiHover cogHover(XrCtx* ctx) {
    UiHover h = { UI_HIT_NONE, 0, 0 };
    int row = ctx->cogHoverSlider;
    if (ctx->cogReportHot) {
        h.kind = UI_HIT_BUTTON;
        h.a = UI_BTN_REPORT;
    }
    else if (ctx->cogFeatureHot) {
        h.kind = UI_HIT_BUTTON;
        h.a = UI_BTN_FEATURE;
    }
    else if (ctx->cogQueueHot) {
        h.kind = UI_HIT_BUTTON;
        h.a = UI_BTN_REPORT_QUEUE;
    }
    else if (ctx->cogKofiHot) {
        h.kind = UI_HIT_BUTTON;
        h.a = UI_BTN_KOFI;
    }
    else if (row >= 0 && ctx->cogHoverCell >= 0) {
        h.kind = UI_HIT_CELL;
        h.a = row;
        h.b = ctx->cogHoverCell;
    }
    else if (row >= 0 && ctx->cogHoverStep != 0) {
        h.kind = ctx->cogHoverStep > 0 ? UI_HIT_TRACK_UP : UI_HIT_TRACK_DOWN;
        h.a = row;
    }
    else if (row >= 0 || ctx->cogDragSlider >= 0) {
        h.kind = UI_HIT_TRACK_RUN;
        h.a = row >= 0 ? row : ctx->cogDragSlider;
    }
    return h;
}

typedef struct {
    Settings s;
    SessionToggles t;
    int tab, curveOk, stereoOk, showAim, roomEnv;
    UiHover hover;
    int gun;            // native (1.3.4)
    int steamKbWhy;     // native (lane steamkb-160)
    int passWinWhy;     // native (lane pass-160)
    unsigned ptHides;   // native (1.3.4)
    int accessEyes;
    int accessRow;
    int accessCal, eyecalStep;
    int cpuAll;         // native (1.4.0): Use all CPU cores hidden
    int stereoSource;   // native (1.6.0): in force, which a tag in the app's name can have set over the setting
    int reportQueued, reportBadge;
} CogKey;
_Static_assert(sizeof(CogKey) <= KEY_MAX, "the cog's key is compared whole");

static void updateCog(XrCtx* ctx, XrPanels* p, const UiView* base) {
    if (!ctx->cogOpen && ctx->panelFades[FADE_COG].level <= 0.0f) {
        return;
    }
    UiView v = *base;
    v.hover = cogHover(ctx);
    CogKey k;
    memset(&k, 0, sizeof(k));
    k.s = *v.settings;
    k.t = v.session;
    k.tab = v.cog_tab;
    k.curveOk = v.curve_ok;
    k.stereoOk = v.stereo_ok;
    k.showAim = v.bar_show_aim;
    k.roomEnv = v.room_env;
    k.hover = v.hover;
    k.gun = v.gun;
    k.steamKbWhy = v.steam_kb_why;
    k.passWinWhy = v.passwin_why;
    k.ptHides = v.pt_hides;
    k.accessEyes = v.access_eyes;
    k.accessRow = v.access_row;
    k.accessCal = v.access_cal;
    k.eyecalStep = v.eyecal_step;
    k.cpuAll = v.cpu_all_already;
    k.stereoSource = v.stereo_source;
    k.reportQueued = v.report_queued;
    k.reportBadge = v.report_badge;
    if (!keyChanged(p, UI_PANEL_COG, &k, sizeof(k))) {
        return;
    }
    PanelJob j;
    jobPanel(&j, UI_PANEL_COG, &v);
    submit(ctx, p, &j);
}

static void updateClock(XrCtx* ctx, XrPanels* p, const char* clockText, int64_t now) {
    // Native (lane wristglance-160): the same strip on a wrist, with the time played where the cog's has the
    // slow connection badge
    const int glance = !ctx->cogOpen && xrWristGlanceUp(ctx);
    const int came = glance && !p->glanceUp;
    p->glanceUp = glance;
    if ((!ctx->cogOpen && !glance) || clockText == NULL) {
        return;
    }
    // Native (lane wave3-hud): the time, and beside it the headset's battery and the slow connection badge
    struct {
        char time[32];
        int battery, charging, slow, glance, played;
    } k;
    memset(&k, 0, sizeof(k));
    snprintf(k.time, sizeof(k.time), "%s", clockText);
    k.battery = ctx->batteryPresent ? ctx->batteryPercent : -1;
    k.charging = ctx->batteryPresent && ctx->batteryCharging;
    k.slow = !glance && ctx->slowConn != 0;
    k.glance = glance;
    k.played = glance ? wristGlanceMinutes(ctx->playStartNs, now) : -1;
    if (!keyChanged(p, UI_PANEL_CLOCK, &k, sizeof(k))) {
        return;
    }
    if (came) {
        ctx->glanceDrawn = 0;   // coming up with something new to show: not the old picture meanwhile
    }
    PanelJob j;
    memset(&j, 0, sizeof(j));
    j.kind = JOB_CLOCK;
    j.slot = UI_PANEL_CLOCK;
    snprintf(j.text, sizeof(j.text), "%s", clockText);
    j.clockBattery = k.battery;
    j.clockCharging = k.charging;
    j.clockSlow = k.slow;
    j.clockGlance = glance;
    if (k.played >= 60) {
        snprintf(j.clockPlayed, sizeof(j.clockPlayed), ui_str(UIS_NATIVE_PLAYED_HOURS), k.played / 60, k.played % 60);
    }
    else if (k.played >= 0) {
        snprintf(j.clockPlayed, sizeof(j.clockPlayed), ui_str(UIS_NATIVE_PLAYED_MIN), k.played);
    }
    submit(ctx, p, &j);
}

static void updateKeyboard(XrCtx* ctx, XrPanels* p, const UiView* base) {
    if (!ctx->kbOpen) {
        return;
    }
    struct {
        int k[14];
        char tail[sizeof(base->kb_compose_text)];
    } k;
    memset(&k, 0, sizeof(k));
    int keys[14] = { ctx->kbState, ctx->kbMods, ctx->kbLayoutShown, ctx->kbFull.oneshot,
                     ctx->kbFull.locked, ctx->kbFull.caps, ctx->reportOpen, ctx->kbSticky.locked,
                     base->kb_chord, ctx->hostChord.mods, base->kb_compose,
                     ctx->kbHold.row, ctx->kbHold.rowFirst, ctx->kanaRev };
    memcpy(k.k, keys, sizeof(keys));
    snprintf(k.tail, sizeof(k.tail), "%s", base->kb_compose_text);   // what "Send text to PC" has typed
    if (!keyChanged(p, UI_PANEL_KEYBOARD, &k, sizeof(k))) {
        return;
    }
    UiView v = *base;
    v.hover.kind = UI_HIT_NONE;
    PanelJob j;
    jobPanel(&j, UI_PANEL_KEYBOARD, &v);
    submit(ctx, p, &j);
}

static void updateExit(XrCtx* ctx, XrPanels* p, const UiView* base) {
    if (!ctx->exitConfirmOpen && ctx->panelFades[FADE_EXIT].level <= 0.0f) {
        return;
    }
    int zone[3] = { ctx->exitHoverZone, ctx->launcher != LAUNCHER_NONE, ctx->lowerKbps };
    if (!keyChanged(p, UI_PANEL_EXIT, zone, sizeof(zone))) {
        return;
    }
    UiView v = *base;
    v.hover.kind = zone[0] == EXIT_ZONE_NONE ? UI_HIT_NONE : UI_HIT_BUTTON;
    v.hover.a = zone[0] == EXIT_ZONE_EXIT ? UI_BTN_EXIT_CONFIRM
              : zone[0] == EXIT_ZONE_DISCONNECT ? UI_BTN_EXIT_DISCONNECT
              : zone[0] == EXIT_ZONE_FLAT ? UI_BTN_EXIT_FLAT : UI_BTN_EXIT_CANCEL;
    PanelJob j;
    jobPanel(&j, UI_PANEL_EXIT, &v);
    submit(ctx, p, &j);
}

// Native: the 3D button's menu, per hovered row and what is in force
static void updateStereoPick(XrCtx* ctx, XrPanels* p, const UiView* base) {
    if (!ctx->stereoPickOpen && ctx->panelFades[FADE_STEREO].level <= 0.0f) {
        return;
    }
    int key[3] = { ctx->stereoPickRow, ctx->stereoLive, ctx->stereoSource };
    if (!keyChanged(p, UI_PANEL_STEREO_PICK, key, sizeof(key))) {
        return;
    }
    UiView v = *base;
    v.hover.kind = key[0] < 0 ? UI_HIT_NONE : UI_HIT_CELL;
    v.hover.a = COG_ROW3D_SOURCE;
    v.hover.b = key[0];
    PanelJob j;
    jobPanel(&j, UI_PANEL_STEREO_PICK, &v);
    submit(ctx, p, &j);
}

// Native: the Host sheet, per hovered zone, confirmation and macro list
static void updateHost(XrCtx* ctx, XrPanels* p, const UiView* base) {
    // Native (lane deck-160): the same slot drawn for the left wrist, while the sheet itself is away
    int open = ctx->hostOpen || ctx->panelFades[FADE_HOST].level > 0.0f;
    int floats = keysFloatShown(ctx);   // native (lane pckeys-160): and the sheet left open, drawn as itself
    if (!open && !floats && !wristKeysDrawn(ctx)) {
        return;
    }
    struct {
        int zone, confirm, count, page, wrist, all, macroPage, chosen, held, canHold, isHold, app;
        unsigned holds;
        char appName[XR_BIND_APP_MAX];
        char names[XR_HOST_MACRO_SLOTS][XR_MACRO_NAME];
        char label[XR_HOST_CMD_NAME];
        XrHostInfo info;
    } k;
    memset(&k, 0, sizeof(k));
    k.zone = ctx->hostHoverZone;
    k.confirm = ctx->hostConfirm;
    k.page = ctx->hostPage;
    k.wrist = !open && !floats;
    k.info = ctx->hostInfo;
    // Native (lane pckeys-160): the page of macros showing
    k.all = ctx->macros.count;
    k.macroPage = ctx->hostMacroPage;
    k.chosen = k.page == XR_HOST_PAGE_EDIT ? ctx->hostChosen : -1;
    // and the app's own (1.6.0)
    k.app = ctx->macros.appCount;
    if (xrMacroAppOk(ctx->bindApp)) {
        snprintf(k.appName, sizeof(k.appName), "%s", ctx->bindApp);
    }
    k.count = xrHostMacrosOnPage(k.all, k.app, k.macroPage);
    for (int i = 0; i < k.count; i++) {
        const XrMacro* m = &ctx->macros.macro[k.macroPage * XR_HOST_MACRO_SLOTS + i];
        snprintf(k.names[i], sizeof(k.names[i]), "%s", m->name);
        k.holds |= (unsigned)xrHostSeqHolds(&m->seq) << i;
    }
    // Native (1.6.0): the macro held down now, and whether the one picked is or can be one
    k.held = ctx->hostHeld.src != 0 && ctx->hostHeld.page == k.macroPage ? ctx->hostHeld.cell : 0;
    const XrMacro* chosen = xrMacroAt(&ctx->macros, k.chosen);
    if (chosen != NULL) {
        k.canHold = xrMacroCanHold(chosen);
        k.isHold = xrHostSeqHolds(&chosen->seq);
    }
    if (k.confirm >= 0 && k.page == XR_HOST_PAGE_PC) {
        // a command: its name is the question
        int n = k.confirm - XR_HOST_PC_CMD_FIRST;
        if (n >= 0 && n < XR_HOST_CMD_SLOTS) {
            snprintf(k.label, sizeof(k.label), "%s", k.info.cmd[n]);
        }
    }
    else if (k.confirm >= 0 && k.page == XR_HOST_PAGE_EDIT) {
        if (chosen != NULL) {
            snprintf(k.label, sizeof(k.label), "%s", chosen->name);
        }
    }
    else if (k.confirm >= 0) {
        XrHostSeq seq;
        int ask;
        char name[XR_MACRO_NAME];
        xrHostCellSeq(k.confirm, k.macroPage, &ctx->macros, &seq, &ask, name, sizeof(name));
        snprintf(k.label, sizeof(k.label), "%s", name);
    }
    if (!keyChanged(p, UI_PANEL_HOST, &k, sizeof(k))) {
        return;
    }
    UiView v = *base;
    v.hover.kind = UI_HIT_NONE;
    if (k.zone >= 0 && k.zone < XR_HOST_CELLS) {
        v.hover.kind = UI_HIT_HOST_CELL;
        v.hover.a = k.zone;
    }
    else if (k.zone == XR_HOST_ZONE_CLOSE || k.zone == XR_HOST_ZONE_CONFIRM_SEND
             || k.zone == XR_HOST_ZONE_CONFIRM_CANCEL || k.zone == XR_HOST_ZONE_PAGE) {
        v.hover.kind = UI_HIT_BUTTON;
        v.hover.a = k.zone == XR_HOST_ZONE_CLOSE ? UI_BTN_HOST_CLOSE
                  : k.zone == XR_HOST_ZONE_PAGE ? UI_BTN_HOST_PAGE
                  : k.zone == XR_HOST_ZONE_CONFIRM_SEND ? UI_BTN_HOST_CONFIRM : UI_BTN_HOST_CANCEL;
    }
    else if (k.zone >= XR_HOST_ZONE_MACROS && k.zone <= XR_HOST_ZONE_MACROS + XR_HOST_MACRO_PAGE_APP) {
        v.hover.kind = UI_HIT_BUTTON;
        v.hover.a = UI_BTN_HOST_MACROS;
        v.hover.b = k.zone - XR_HOST_ZONE_MACROS;
    }
    v.host_macro_all = k.all;
    v.host_macro_app = k.app;
    snprintf(v.host_app, sizeof(v.host_app), "%s", k.appName);
    v.host_macro_page = k.macroPage;
    v.host_chosen = k.chosen;
    v.host_holds = k.holds;
    v.host_held = k.held;
    v.host_can_hold = k.canHold;
    v.host_is_hold = k.isHold;
    v.host_macros = k.count;
    for (int i = 0; i < k.count; i++) {
        snprintf(v.host_macro[i], sizeof(v.host_macro[i]), "%s", k.names[i]);
    }
    v.host_confirm = k.confirm;
    snprintf(v.host_confirm_label, sizeof(v.host_confirm_label), "%s", k.label);
    v.host_page = k.page;
    v.host_info = k.info;
    v.host_confirm_cmd = k.page == XR_HOST_PAGE_PC ? 1 : k.page == XR_HOST_PAGE_EDIT ? 2 : 0;
    v.host_wrist = k.wrist;
    PanelJob j;
    jobPanel(&j, UI_PANEL_HOST, &v);
    submit(ctx, p, &j);
}

// Drawn once (and again only if what it depends on changes)
static void updateOnce(XrCtx* ctx, XrPanels* p, const UiView* base, int slot, int wanted) {
    if (!wanted) {
        return;
    }
    int k[5] = { base->env_live_cells, base->bar_show_aim, base->bar_show_stereo, base->bar_show_here,
                 base->hint_kind };
    if (!keyChanged(p, slot, k, sizeof(k))) {
        return;
    }
    UiView v = *base;
    v.hover.kind = UI_HIT_NONE;
    PanelJob j;
    jobPanel(&j, slot, &v);
    submit(ctx, p, &j);
}

// Native (lane wave3-cards): the first-run card, drawn when it comes up (and again if the
// gamepad shortcut, the gamepad-as-mouse chord or the pad's style it words changes), and the
// pad card, drawn again when what you could see of the pad changes
static void updateCards(XrCtx* ctx, XrPanels* p, const UiView* base) {
    if (ctx->firstRunUp) {
        struct { int toggle, chord, style; } k;
        memset(&k, 0, sizeof(k));
        k.toggle = base->settings->gamepad_toggle;
        k.chord = base->settings->pad_mouse_chord;
        k.style = base->pad.style;
        if (keyChanged(p, UI_PANEL_FIRSTRUN, &k, sizeof(k))) {
            UiView v = *base;
            v.hover.kind = UI_HIT_NONE;
            PanelJob j;
            jobPanel(&j, UI_PANEL_FIRSTRUN, &v);
            submit(ctx, p, &j);
        }
    }
    if (ctx->padCardUp) {
        PadLive q;
        padLiveQuantise(&base->pad, &q);
        struct { int style, buttons, lt, rt, lx, ly, rx, ry, touching, gyro; float tx, ty; } k;
        memset(&k, 0, sizeof(k));
        k.style = q.style;
        k.buttons = q.buttons;
        k.lt = q.lt;
        k.rt = q.rt;
        k.lx = q.lx;
        k.ly = q.ly;
        k.rx = q.rx;
        k.ry = q.ry;
        k.touching = q.touching;
        k.gyro = q.gyro;
        k.tx = q.touchX;
        k.ty = q.touchY;
        if (keyChanged(p, UI_PANEL_PADCARD, &k, sizeof(k))) {
            UiView v = *base;
            v.hover.kind = UI_HIT_NONE;
            v.pad = q;
            PanelJob j;
            jobPanel(&j, UI_PANEL_PADCARD, &v);
            submit(ctx, p, &j);
        }
    }
}

// Native (lane sentry-reports, 1.4.0): characters, not bytes
static int noteChars(const char* s) {
    int n = 0;
    for (; *s; s++) {
        n += ((unsigned char)*s & 0xC0) != 0x80;
    }
    return n;
}

static void updateReport(XrCtx* ctx, XrPanels* p) {
    if (!ctx->reportOpen) {
        return;
    }
    struct {
        char note[2048];
        int focus, hover, canSend;
        int kind, face, remote, canUpload, page, seq, headline, busy, chip;
        char hint[256];
    } k;
    memset(&k, 0, sizeof(k));
    snprintf(k.note, sizeof(k.note), "%s", p->reportNote);
    k.focus = p->reportFocus;
    k.hover = ctx->reportHoverZone;
    k.canSend = 0;
    for (const char* c = p->reportNote; *c && !k.canSend; c++) {
        k.canSend = *c != ' ' && *c != '\n' && *c != '\t';   // native (lane sentry-reports): spaces are no note
    }
    if (ctx->reportKind == REPORT_KIND_FEATURE && noteChars(p->reportNote) > XR_REPORT_FEATURE_MAX) {
        k.canSend = 0;   // 1.4.0: a suggestion is 500 characters at most (the count under the field says so)
    }
    ctx->reportSendReady = k.canSend;
    // native (lane sentry-reports)
    k.kind = ctx->reportKind;
    k.face = ctx->reportFace;
    k.remote = ctx->reportCanSend;
    k.canUpload = ctx->reportCanSend && (k.canSend || ctx->reportKind == REPORT_KIND_CRASH);
    ctx->reportUploadReady = k.canUpload;
    k.page = p->reportPage;
    k.seq = p->reportPreviewSeq;
    k.headline = (int)p->reportHeadline;
    k.busy = (int)p->reportBusy;
    k.chip = ctx->reportKind == REPORT_KIND_FEATURE ? p->reportArea : ctx->reportKind == REPORT_KIND_PROBLEM ? p->reportDuring : 0;
    snprintf(k.hint, sizeof(k.hint), "%s", ctx->reportKind == REPORT_KIND_CRASH ? p->reportHint : "");
    if (!keyChanged(p, UI_PANEL_REPORT, &k, sizeof(k))) {
        return;
    }
    PanelJob j;
    memset(&j, 0, sizeof(j));
    j.kind = JOB_REPORT;
    j.slot = UI_PANEL_REPORT;
    memcpy(j.note, k.note, sizeof(j.note));
    j.focus = k.focus;
    j.hover = k.hover;
    j.canSend = k.canSend;
    j.reportKind = k.kind;
    j.reportFace = k.face;
    j.remote = k.remote;
    j.canUpload = k.canUpload;
    j.previewPage = k.page;
    j.logLines = p->reportLogLines;
    j.vrLines = p->reportVrLines;
    snprintf(j.logName, sizeof(j.logName), "%s", p->reportLogName);
    snprintf(j.headline, sizeof(j.headline), "%s", ui_str(p->reportHeadline));
    snprintf(j.hint, sizeof(j.hint), "%s", k.hint);
    j.chip = k.chip;
    j.noteMax = k.kind == REPORT_KIND_FEATURE ? XR_REPORT_FEATURE_MAX : 0;
    if (k.face == REPORT_FACE_PREVIEW && p->reportPreview != NULL) {
        j.body = strdup(p->reportPreview);
    }
    else if (k.face == REPORT_FACE_BUSY) {
        j.body = strdup(ui_str(p->reportBusy));
    }
    submit(ctx, p, &j);
}

// The report form (XrReportForm.java, cut down): a key typed while the sheet
// is up goes into the field that has the keys, never to the host
void xrPanelsReportKey(XrCtx* ctx, int code) {
    XrPanels* p = ctx->panels;
    if (p == NULL) {
        return;
    }
    char* field = p->reportNote;
    size_t cap = sizeof(p->reportNote);
    size_t len = strlen(field);
    if (ctx->reportFace == REPORT_FACE_BUSY) {
        return;   // native (lane sentry-reports): the note being sent does not change under it
    }
    if (ctx->reportFace == REPORT_FACE_PREVIEW || ctx->reportFace == REPORT_FACE_CONSENT) {
        ctx->reportFace = REPORT_FACE_COMPOSE;   // what was shown is not what would go any more
    }
    if (code == 8) {
        // Back over one whole UTF-8 character
        while (len > 0) {
            len--;
            if (((unsigned char)field[len] & 0xC0) != 0x80) {
                break;
            }
        }
        field[len] = '\0';
    }
    else if (code == 13) {
        if (len + 1 < cap) {
            field[len] = '\n';
            field[len + 1] = '\0';
        }
    }
    else if (ctx->reportKind == REPORT_KIND_FEATURE && noteChars(field) >= XR_REPORT_FEATURE_MAX) {
        // native (lane sentry-reports, 1.4.0): a suggestion stops at 500 characters
    }
    else if (code >= 32 && code < KB_CODE_VK) {
        char utf8[4];
        int n = ui_utf8_encode((uint32_t)code, utf8);
        if (n > 0 && len + (size_t)n < cap) {
            memcpy(field + len, utf8, (size_t)n);
            field[len + n] = '\0';
        }
    }
}

// Native (lane sentry-reports, 1.4.0): the chips' words as report.h takes them
static const char* const AREA_WORDS[REPORT_AREA_CHIPS] = { "streaming", "display", "controls", "audio", "launcher", "other" };
static const char* const DURING_WORDS[REPORT_DURING_CHIPS] = { "stream", "menu", "start" };
static const UiStr DURING_STR[REPORT_DURING_CHIPS] = { UIS_REPORT_DURING_STREAM, UIS_REPORT_DURING_MENU, UIS_REPORT_DURING_START };

static void crashFace(XrPanels* p, const char* key, int count, long long first);

static void startJob(XrCtx* ctx, XrPanels* p, int job, const char* reportDir) {
    XrReportChoice choice = { NULL, NULL };
    if (ctx->reportKind == REPORT_KIND_FEATURE && p->reportArea > 0) choice.area = AREA_WORDS[p->reportArea - 1];
    if (ctx->reportKind == REPORT_KIND_PROBLEM && p->reportDuring > 0) choice.during = DURING_WORDS[p->reportDuring - 1];
    const char* kind = ctx->reportKind == REPORT_KIND_CRASH ? "crash" : ctx->reportKind == REPORT_KIND_FEATURE ? "feature" : "problem";
    if (xrReportStart(job, ctx->reportKind, p->reportNote, &choice, reportDir)) {
        if (job != XR_REPORT_SAVE) {
            ctx->reportFace = REPORT_FACE_BUSY;
            p->reportBusy = job == XR_REPORT_SEND ? UIS_REPORT_SENDING : UIS_REPORT_PREPARING;
        }
        LOGEV("report (%s): %s", kind, job == XR_REPORT_SEND ? "sending" : job == XR_REPORT_PREVIEW ? "making the preview" : "saving");
    }
    else {
        xrPanelsNotice(ctx, ui_str(UIS_NATIVE_REPORT_ZIP_BUSY));
    }
}

// A press on the report sheet that the app acts on (IN_REPORT)
void xrPanelsReportEvent(XrCtx* ctx, int event, const char* reportDir) {
    XrPanels* p = ctx->panels;
    if (p == NULL) {
        return;
    }
    if (event == REPORT_SEND_SAVED) {
        // native (lane sentry-reports, 1.4.0): the About tab's Send Saved Reports, on a press only
        if (xrReportStart(XR_REPORT_SEND_QUEUE, REPORT_KIND_PROBLEM, "", NULL, reportDir)) {
            xrPanelsNotice(ctx, ui_str(UIS_REPORT_SENDING));
            LOGEV("saved reports: sending");
        }
        else {
            xrPanelsNotice(ctx, ui_str(UIS_NATIVE_REPORT_ZIP_BUSY));
        }
        return;
    }
    if (event == REPORT_OPENED) {
        p->reportNote[0] = '\0';
        p->reportFocus = REPORT_ZONE_NOTE;
        p->reportArea = 0;
        p->reportDuring = 0;
        ctx->reportReady = 0;
        ctx->reportFace = REPORT_FACE_COMPOSE;
        xrReportForget();   // native (lane sentry-reports, 1.4.0): a new report, with a new event ID
        if (ctx->reportKind == REPORT_KIND_CRASH && xrReportBadge()) {
            // the badge pressed: the crash report that waits, without an offer of its own
            char key[32];
            int count = 1;
            long long first = 0;
            if (xrReportWaiting(key, sizeof(key), &count, &first)) {
                crashFace(p, key, count, first);
            }
        }
        p->drawn[UI_PANEL_REPORT] = 0; // drawn afresh for this opening
        dropSlot(p, UI_PANEL_REPORT);  // Native: nor a drawing of the last one landing
    }
    else if (event >= REPORT_ZONE_CHIP && event < REPORT_ZONE_CHIP + REPORT_CHIPS_MAX) {
        // native (lane sentry-reports, 1.4.0): a chip is chosen; the chosen one again clears it
        int* chip = ctx->reportKind == REPORT_KIND_FEATURE ? &p->reportArea : &p->reportDuring;
        int i = event - REPORT_ZONE_CHIP + 1;
        *chip = *chip == i ? 0 : i;
    }
    else if (event == REPORT_ZONE_NOTE && ctx->reportFace == REPORT_FACE_PREVIEW) {
        p->reportPage++;   // native (lane sentry-reports): the field turns the page of what is sent
    }
    else if (event == REPORT_ZONE_NOTE) {
        p->reportFocus = event;
    }
    else if (event == REPORT_ZONE_TAB_PROBLEM || event == REPORT_ZONE_TAB_FEATURE) {
        ctx->reportFace = REPORT_FACE_COMPOSE;
    }
    else if (event == REPORT_ZONE_CANCEL && ctx->reportFace == REPORT_FACE_CONSENT) {
        ctx->reportFace = REPORT_FACE_COMPOSE;   // the first Send's screen, cancelled: back to the note
    }
    else if (event == REPORT_ZONE_SEE && ctx->reportFace == REPORT_FACE_PREVIEW) {
        ctx->reportFace = REPORT_FACE_COMPOSE;   // Back
    }
    else if (event == REPORT_ZONE_SEE) {
        // native (lane sentry-reports): the report is made (masked) off the frame loop, then shown
        startJob(ctx, p, XR_REPORT_PREVIEW, reportDir);
    }
    else if (event == REPORT_ZONE_UPLOAD) {
        // native (lane sentry-reports, 1.4.0): the first Send shows one screen first, never again
        if (ctx->reportFace != REPORT_FACE_CONSENT && !xrReportConsentShown()) {
            ctx->reportFace = REPORT_FACE_CONSENT;
            LOGEV("report: the first Send's screen");
            return;
        }
        if (ctx->reportFace == REPORT_FACE_CONSENT) {
            xrReportConsentDone();
        }
        startJob(ctx, p, XR_REPORT_SEND, reportDir);
    }
    else if (ctx->reportKind == REPORT_KIND_CRASH && (event == REPORT_ZONE_ZIP || event == REPORT_ZONE_CANCEL)) {
        // native (lane sentry-reports): the crash offer's Save (a masked zip of what Send would send) and
        // Don't Send; either way it is not offered again
        if (event == REPORT_ZONE_CANCEL) {
            xrReportDismissCrash();
            ctx->reportBadge = 0;
            LOGEV("crash report: not sent");
        }
        else {
            startJob(ctx, p, XR_REPORT_SAVE, reportDir);
        }
    }
    else if (ctx->reportKind == REPORT_KIND_FEATURE && event == REPORT_ZONE_SEND) {
        // native (lane sentry-reports): Suggest a Feature's Save keeps the words, with the app and SteamOS versions,
        // in a zip in reports/ (masked, as Send would send them); a toast says where
        LOGEV("feature suggestion from the headset: \"%s\"", p->reportNote);
        startJob(ctx, p, XR_REPORT_SAVE, reportDir);
    }
    else if (event == REPORT_ZONE_SEND || event == REPORT_ZONE_ZIP) {
        // Native: there is no report server here; the note goes in the log and
        // in a file beside it, for the owner to pass on
        if (event == REPORT_ZONE_ZIP && p->reportNote[0] == '\0') {
            LOGEV("problem report from the headset: no note, the zip only");
        }
        else {
            LOGEV("problem report from the headset: \"%s\"", p->reportNote);
        }
        if (reportDir != NULL && (event == REPORT_ZONE_SEND || p->reportNote[0] != '\0')) {
            char path[512];
            time_t t = time(NULL);
            struct tm tm;
            localtime_r(&t, &tm);
            snprintf(path, sizeof(path), "%s/report-%04d%02d%02d-%02d%02d%02d.txt", reportDir,
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
            FILE* f = fopen(path, "w");
            if (f != NULL) {
                fprintf(f, "%s\n", p->reportNote);
                if (p->reportDuring > 0) {
                    fprintf(f, "Happened During: %s\n", ui_str(DURING_STR[p->reportDuring - 1]));
                }
                fclose(f);
                LOGEV("problem report saved to %s", path);
            }
        }
        // Native (lane wave3-hud): Save and zip also makes the masked bug report, off this thread; xrPanelsReportPoll
        // says where it landed
        if (event == REPORT_ZONE_ZIP) {
            if (xrBugzipStart(reportDir)) {
                LOGEV("problem report: making the masked zip (bug-report.sh)");
            }
            else {
                xrPanelsNotice(ctx, ui_str(UIS_NATIVE_REPORT_ZIP_BUSY));
            }
        }
    }
}

// The zip run that ended since the last frame, on the toast (with the path on its second line) and in the log
// Native (lane sentry-reports): "~/..." for a path in the home folder
static void homeShort(const char* path, char* out, size_t cap) {
    const char* home = getenv("HOME");
    size_t hl = home != NULL ? strlen(home) : 0;
    if (hl > 1 && strncmp(path, home, hl) == 0 && path[hl] == '/') {
        snprintf(out, cap, "~%s", path + hl);
    }
    else {
        snprintf(out, cap, "%s", path);
    }
}

// Native (lane sentry-reports, 1.4.0): a reason key's headline and hint (report.h's keys)
static void crashWords(const char* key, UiStr* title, UiStr* hint) {
    static const struct { const char* key; UiStr title, hint; } K[] = {
        { "crashed", UIS_REPORT_CRASH_CRASHED, UIS_REPORT_HINT_CRASHED },
        { "abort", UIS_REPORT_CRASH_CRASHED, UIS_REPORT_HINT_CRASHED },
        { "out-of-memory", UIS_REPORT_CRASH_OOM, UIS_REPORT_HINT_OOM },
        { "device-lost", UIS_REPORT_CRASH_GPU, UIS_REPORT_HINT_GPU },
        { "xr-lost", UIS_REPORT_CRASH_XR, UIS_REPORT_HINT_XR },
        { "decoder", UIS_REPORT_CRASH_DECODER, UIS_REPORT_HINT_DECODER },
        { "froze", UIS_REPORT_CRASH_FROZE, UIS_REPORT_HINT_FROZE },
        { "killed", UIS_REPORT_CRASH_STOPPED, UIS_REPORT_HINT_STOPPED },
    };
    for (size_t i = 0; i < sizeof(K) / sizeof(K[0]); i++) {
        if (strcmp(key, K[i].key) == 0) {
            *title = K[i].title;
            *hint = K[i].hint;
            return;
        }
    }
    *title = UIS_REPORT_CRASH_UNEXPECTED;
    *hint = UIS_REPORT_HINT_UNEXPECTED;
}

// The crash sheet's headline and hint; folded crashes of one kind are one offer: "Crashed 3 times since ..."
static void crashFace(XrPanels* p, const char* key, int count, long long first) {
    UiStr hint;
    crashWords(key, &p->reportHeadline, &hint);
    snprintf(p->reportHint, sizeof(p->reportHint), "%s", ui_str(hint));
    if (count > 1 && first > 0) {
        time_t t = (time_t)first;
        struct tm tm;
        localtime_r(&t, &tm);
        char when[48], times[128];
        strftime(when, sizeof(when), "%b %-d, %H:%M", &tm);
        snprintf(times, sizeof(times), ui_str(UIS_REPORT_CRASH_COUNT), count, when);
        size_t n = strlen(p->reportHint);
        snprintf(p->reportHint + n, sizeof(p->reportHint) - n, " %s.", times);
    }
}

// How a send went, on the toast (the log has why)
static void sendToast(XrCtx* ctx, const XrReportResult* r) {
    char line[256];
    switch (r->send) {
    case MLXR_SEND_OK:
        snprintf(line, sizeof(line), ui_str(r->kind == REPORT_KIND_FEATURE ? UIS_REPORT_FEATURE_SENT : UIS_REPORT_SENT), r->ref);
        break;
    case MLXR_SEND_ALREADY: snprintf(line, sizeof(line), ui_str(UIS_REPORT_SEND_ALREADY), r->ref); break;
    case MLXR_SEND_TIMEOUT: snprintf(line, sizeof(line), "%s", ui_str(UIS_REPORT_SEND_TIMEOUT)); break;
    case MLXR_SEND_RATE_LIMITED:
        snprintf(line, sizeof(line), ui_str(UIS_REPORT_SEND_LIMITED), r->waitMinutes > 0 ? r->waitMinutes : 1);
        break;
    case MLXR_SEND_REJECTED: snprintf(line, sizeof(line), "%s", ui_str(UIS_REPORT_SEND_REJECTED)); break;
    case MLXR_SEND_NO_DSN: snprintf(line, sizeof(line), "%s", ui_str(UIS_REPORT_NO_DSN)); break;
    case MLXR_SEND_UNREADABLE: snprintf(line, sizeof(line), "%s", ui_str(UIS_NATIVE_REPORT_SEND_UNREADABLE)); break;
    default: snprintf(line, sizeof(line), "%s", ui_str(UIS_REPORT_NOT_SENT)); break;   // offline
    }
    xrPanelsNotice(ctx, line);
}

// Native (lane sentry-reports): a report job that ended, and a crash from the last run to offer
static void reportJobPoll(XrCtx* ctx) {
    XrPanels* p = ctx->panels;
    XrReportResult r;
    if (p != NULL && xrReportPoll(&r)) {
        int open = ctx->reportOpen && ctx->reportFace == REPORT_FACE_BUSY;
        if (r.job == XR_REPORT_PREVIEW) {
            if (r.ok) {
                free(p->reportPreview);
                p->reportPreview = r.preview;
                r.preview = NULL;
                p->reportPage = 0;
                p->reportPreviewSeq++;
                p->reportLogLines = r.logLines;
                p->reportVrLines = r.vrtimingLines;
                snprintf(p->reportLogName, sizeof(p->reportLogName), "%s", r.logName);
                if (open) ctx->reportFace = REPORT_FACE_PREVIEW;
            }
            else {
                LOGW("report preview failed: %s", r.message);
                if (open) ctx->reportFace = REPORT_FACE_COMPOSE;
                xrPanelsNoticeMore(ctx, ui_str(UIS_REPORT_NOT_SAVED), r.message);
            }
        }
        else if (r.job == XR_REPORT_SEND || r.job == XR_REPORT_SEND_QUEUE) {
            if (r.send == MLXR_SEND_OK || r.send == MLXR_SEND_ALREADY) LOGEV("report sent (%s)", r.ref);
            else LOGW("report not sent: %s", r.message);
            if (open) {
                // sent, kept or zipped: the sheet's work is done either way
                ctx->reportOpen = 0;
                ctx->kbOpen = 0;
            }
            sendToast(ctx, &r);
            ctx->reportQueued = xrReportQueued();
        }
        else if (r.ok) {
            char shown[512];
            homeShort(r.message, shown, sizeof(shown));
            LOGEV("%s saved: %s", r.kind == REPORT_KIND_FEATURE ? "feature suggestion" : r.kind == REPORT_KIND_CRASH ? "crash report" : "report", r.message);
            xrPanelsNoticeMore(ctx, ui_str(r.kind == REPORT_KIND_FEATURE ? UIS_REPORT_FEATURE_SAVED : UIS_REPORT_SAVED), shown);
        }
        else {
            LOGW("%s not saved: %s", r.kind == REPORT_KIND_FEATURE ? "feature suggestion" : "crash report", r.message);
            xrPanelsNoticeMore(ctx, ui_str(UIS_REPORT_NOT_SAVED), r.message);
        }
        free(r.preview);
    }
    char key[32];
    int count = 1;
    long long first = 0;
    if (p != NULL && xrReportTakeOffer(key, sizeof(key), &count, &first)) {
        crashFace(p, key, count, first);
        ctx->reportOffer = 1;
        LOGEV("crash report from the last run (%s, %d): offered on the report sheet", key, count);
    }
    // the About tab's badge and Send Saved Reports (cached in xr_report.c)
    ctx->reportBadge = xrReportBadge();
    ctx->reportQueued = ctx->reportCanSend ? xrReportQueued() : 0;
}

void xrPanelsReportPoll(XrCtx* ctx) {
    int ok = 0;
    char result[512];
    reportJobPoll(ctx);
    if (!xrBugzipPoll(&ok, result, sizeof(result))) {
        return;
    }
    if (ok) {
        LOGEV("problem report zip: %s", result);
        const char* home = getenv("HOME");
        char shown[512];
        size_t hl = home != NULL ? strlen(home) : 0;
        if (hl > 1 && strncmp(result, home, hl) == 0 && result[hl] == '/') {
            snprintf(shown, sizeof(shown), "~%s", result + hl);
        }
        else {
            snprintf(shown, sizeof(shown), "%s", result);
        }
        xrPanelsNoticeMore(ctx, ui_str(UIS_NATIVE_REPORT_ZIP_DONE), shown);
    }
    else {
        LOGW("problem report zip failed: %s", result);
        xrPanelsNotice(ctx, ui_str(UIS_NATIVE_REPORT_ZIP_FAIL));
    }
}

// The toast's words for a notice (XrRenderer.updateToast)
static void toastText(XrCtx* ctx, int kind, int arg, char* text, size_t cap, const char** more) {
    *more = "";
    switch (kind) {
    case TOAST_RATE: snprintf(text, cap, ui_str(UIS_TOAST_RATE), arg); break;
    case TOAST_HANDS_LOCKED: snprintf(text, cap, "%s", ui_str(UIS_TOAST_HANDS_LOCKED)); break;
    case TOAST_HANDS_UNLOCKED: snprintf(text, cap, "%s", ui_str(UIS_TOAST_HANDS_UNLOCKED)); break;
    case TOAST_3D_OFF: snprintf(text, cap, "%s", ui_str(UIS_TOAST_3D_OFF)); break;
    case TOAST_3D_ON: snprintf(text, cap, "%s", ui_str(UIS_TOAST_3D_ON)); break;
    case TOAST_HEAD_AIM_ON:
        snprintf(text, cap, "%s", ui_str(UIS_TOAST_HEAD_AIM_ON));
        *more = ui_str(UIS_TOAST_HEAD_AIM_ON_MORE);
        break;
    case TOAST_HEAD_AIM_OFF: snprintf(text, cap, "%s", ui_str(UIS_TOAST_HEAD_AIM_OFF)); break;
    case TOAST_GAMEPAD_MODE:
    case TOAST_MOTION_AIM:   // native (lane motionaim-160)
        snprintf(text, cap, "%s", ui_str(kind == TOAST_MOTION_AIM ? UIS_ROW_MOTION_AIM : UIS_TOAST_GAMEPAD_MODE));
        *more = ui_str(ctx->padShortcut == PAD_SHORTCUT_STICKS ? UIS_TOAST_BACK_STICKS
                       : ctx->padShortcut == PAD_SHORTCUT_TRIGGERS_GRIPS ? UIS_TOAST_BACK_TRIGGERS_GRIPS
                                                                         : UIS_TOAST_BACK_MENU_GRIP);
        break;
    case TOAST_POINTER_MODE: snprintf(text, cap, "%s", ui_str(UIS_TOAST_POINTER_MODE)); break;
    // Native (1.3.4, owner's text): the change waits for the next stream
    case TOAST_FOVEATED_OFF:
    case TOAST_FOVEATED_ON:
        snprintf(text, cap, "%s", ui_str(kind == TOAST_FOVEATED_ON ? UIS_TOAST_FOVEATED_ON : UIS_TOAST_FOVEATED_OFF));
        if (arg) *more = ui_str(UIS_TOAST_FOVEATED_MORE);
        break;
    default: text[0] = '\0'; break;
    }
}

// Native text notices (TOAST_TEXT + slot upstream): what the app wants said
static char noticeTexts[TOAST_TEXT_SLOTS][160];
static char noticeMores[TOAST_TEXT_SLOTS][256];   // native (lane wave3-hud): the quieter line under it
static int noticeNext;

void xrPanelsNoticeLong(XrCtx* ctx, const char* text, const char* more, int64_t showNs) {
    int slot = noticeNext++ % TOAST_TEXT_SLOTS;
    snprintf(noticeTexts[slot], sizeof(noticeTexts[slot]), "%s", text);
    snprintf(noticeMores[slot], sizeof(noticeMores[slot]), "%s", more != NULL ? more : "");
    noticePushFor(&ctx->notices, TOAST_TEXT, slot, showNs);
    LOGI("toast: %s%s%s", text, more != NULL && more[0] ? " / " : "", more != NULL ? more : "");
}

void xrPanelsNoticeMore(XrCtx* ctx, const char* text, const char* more) {
    xrPanelsNoticeLong(ctx, text, more, 0);
}

void xrPanelsNotice(XrCtx* ctx, const char* text) {
    xrPanelsNoticeMore(ctx, text, NULL);
}

// A notice went up this frame (IN_TOAST): its words into the toast's slot
void xrPanelsToast(XrCtx* ctx, int kind, int arg) {
    XrPanels* p = ctx->panels;
    if (p == NULL || xrAtlasPixels(ctx) == NULL) {
        return;
    }
    PanelJob j;
    memset(&j, 0, sizeof(j));
    j.kind = JOB_TOAST;
    j.slot = UI_PANEL_TOAST;
    j.toastKind = kind;
    j.toastArg = arg;
    const char* more = "";
    if (kind == TOAST_TEXT) {
        int slot = (arg % TOAST_TEXT_SLOTS + TOAST_TEXT_SLOTS) % TOAST_TEXT_SLOTS;
        snprintf(j.text, sizeof(j.text), "%s", noticeTexts[slot]);
        more = noticeMores[slot];
    }
    else {
        toastText(ctx, kind, arg, j.text, sizeof(j.text), &more);
    }
    snprintf(j.more, sizeof(j.more), "%s", more);
    // (xr_layers shows the toast once the art drawn is this notice's kind
    // and argument, so the last toast's art never stands in while the worker
    // draws this one)
    submit(ctx, p, &j);
}

// Native (lane wave6-splash): the splash's art (xr_splash.c), the logo and a line under it
void xrPanelsSplash(XrCtx* ctx, const char* line, unsigned key, int step, int alpha) {
    XrPanels* p = ctx->panels;
    if (p == NULL || xrAtlasPixels(ctx) == NULL) {
        return;
    }
    PanelJob j;
    memset(&j, 0, sizeof(j));
    j.kind = JOB_SPLASH;
    j.slot = ATLAS_SPLASH;
    snprintf(j.text, sizeof(j.text), "%s", line != NULL ? line : "");
    j.splashKey = key;
    j.splashStep = step;
    j.splashAlpha = alpha;
    submit(ctx, p, &j);
}

// The stats strip: a dark sheet with the session's lines (upstream's overlay
// was Java's PerfOverlay text drawn into a bitmap)
//
// Native (lane stats-view): the Graphs style. All of it once a second, its frame graph alone every quarter
// second between (lane diag-160: paused, or on the streams before, only when a key changes it). Drawn only while it is seen, or about to be (statsDrawn).
#define GRAPHS_NS 1000000000LL
#define GRAPH_STRIP_NS 250000000LL

static void updateGraphs(XrCtx* ctx, XrPanels* p, int64_t now) {
    // The key says the slot holds the graphs, so the text styles draw again after them and they after those
    // Native (lane diag-160): with what is picked in it, so that a press shows at once. The keys only while paused
    // or on the streams before: as they come, the next second's drawing has them. A wrist, gamepad
    // mode and motion aim have none (xrStatsKeys), from the first.
    DiagView* v = &ctx->diagView;
    int still = v->paused || v->history;
    struct { char tag[8]; unsigned serial, streams; int keys, keyless; } key;
    memset(&key, 0, sizeof(key));
    snprintf(key.tag, sizeof(key.tag), "\x01graphs");
    key.serial = v->serial;
    key.streams = v->history ? ctx->diagHistorySerial : 0;
    key.keys = still ? xrStatsKeys(ctx) : 0;
    key.keyless = ctx->statsPosition != STATS_POS_FRONT || ctx->padMode || ctx->motion.live;
    int whole = keyChanged(p, ATLAS_OVERLAY, &key, (int)sizeof(key))
            || (!still && (now - p->graphsNs >= GRAPHS_NS || now < p->graphsNs));
    if (!whole && (still || now - p->stripNs < GRAPH_STRIP_NS || !ctx->overlayStrip)) {
        return;
    }
    PanelJob j;
    memset(&j, 0, sizeof(j));
    j.kind = whole ? JOB_GRAPHS : JOB_GRAPH_STRIP;
    j.slot = whole ? ATLAS_OVERLAY : ATLAS_STATS_STRIP;
    j.graph = malloc(sizeof(GraphData));
    if (j.graph == NULL) {
        return;
    }
    j.graph->streams = v->history;
    j.graph->paused = v->paused;
    j.graph->frames = ctx->frameRing;
    if (whole) {
        j.graph->history = ctx->sysHistory;
        j.graph->video = ctx->statsVideo;
        j.graph->diag = v->paused ? v->held : ctx->diag;
        j.graph->ago = v->ago;
        j.graph->network = v->network;
        j.graph->wallS = v->wallS;
        j.graph->keys = xrStatsKeys(ctx);
        j.graph->historyKey = ctx->diagKey;
        snprintf(j.graph->historyPath, sizeof(j.graph->historyPath), "%s", ctx->diagHistoryPath);
        xrFitText(ctx, 1, j.graph->fit, sizeof(j.graph->fit));
        p->graphsNs = now;
    }
    p->stripNs = now;
    submit(ctx, p, &j);
}

static void updateOverlay(XrCtx* ctx, XrPanels* p, const char* statsText, int64_t now) {
    // Native (lane diag-160): with the keys out of reach the graphs go on as they come
    if (!ctx->overlayVisible || ctx->statsStyle != STATS_STYLE_GRAPHS || ctx->statsPosition != STATS_POS_FRONT
            || ctx->padMode || ctx->motion.live) {
        diagViewLive(&ctx->diagView);
    }
    if (statsText == NULL || !statsDrawn(ctx)) {
        return;
    }
    if (ctx->statsStyle == STATS_STYLE_GRAPHS) {
        updateGraphs(ctx, p, now);
        return;
    }
    char key[1600];
    int wrist = ctx->statsPosition != STATS_POS_FRONT;
    int len = snprintf(key, sizeof(key), "%d%s", wrist, statsText);
    if (!keyChanged(p, ATLAS_OVERLAY, key, len < (int)sizeof(key) ? len + 1 : (int)sizeof(key))) {
        return;
    }
    PanelJob j;
    memset(&j, 0, sizeof(j));
    j.kind = JOB_OVERLAY;
    j.slot = ATLAS_OVERLAY;
    j.wrist = wrist;
    snprintf(j.text, sizeof(j.text), "%s", statsText);
    submit(ctx, p, &j);
}

// ---- the launcher's lists ----------------------------------------------------------

int launcherListUv(XrCtx* ctx, float u, float v, float* lu, float* lv) {
    // The list as large as fits the picture, centred: its width over the
    // picture's, and its height over the picture's
    float pictureAspect = (float)ctx->videoWidth / (float)ctx->videoHeight;
    float listAspect = ctx->launcherAspect > 0.0f ? ctx->launcherAspect : 1.6f;
    float sw = 1.0f, sh = 1.0f;
    if (listAspect < pictureAspect) {
        sw = listAspect / pictureAspect;
    }
    else {
        sh = pictureAspect / listAspect;
    }
    *lu = (u - 0.5f) / sw + 0.5f;
    *lv = (v - 0.5f) / sh + 0.5f;
    return *lu >= 0.0f && *lu <= 1.0f && *lv >= 0.0f && *lv <= 1.0f;
}

int xrPanelsLauncherHit(XrCtx* ctx, float lu, float lv) {
    XrPanels* p = ctx->panels;
    if (p == NULL) {
        return -1;
    }
    int i = ui_hits_at(&p->launcherHits, lu, lv);
    return i >= 0 && p->launcherHits.hit[i].enabled ? i : -1;
}

typedef struct {
    int mode, count, page, loading, failed;
    UiHover hover;
    unsigned hash;
    char pcName[64];
} ListKey;

static unsigned hashBytes(unsigned h, const void* data, size_t n) {
    const unsigned char* b = data;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ b[i]) * 16777619u;
    }
    return h;
}

static void updateLauncher(XrCtx* ctx, XrPanels* p, const XrLauncherView* lv) {
    if (lv == NULL || lv->mode == LAUNCHER_NONE) {
        ctx->launcher = LAUNCHER_NONE;
        return;
    }
    ctx->launcher = lv->mode;
    int slot = lv->mode == LAUNCHER_PCS ? UI_PANEL_PC_LIST : UI_PANEL_APP_LIST;
    int w, h;
    ui_panel_native_size((UiPanelId)slot, &w, &h);
    ctx->launcherAspect = (float)w / (float)h;
    ListKey k;
    memset(&k, 0, sizeof(k));
    k.mode = lv->mode;
    k.page = lv->page;
    k.loading = lv->loading;
    k.failed = lv->failed;
    k.hash = 2166136261u;
    if (lv->mode == LAUNCHER_PCS) {
        k.count = lv->pcCount;
        k.hash = hashBytes(k.hash, lv->pcs, sizeof(UiPcItem) * (size_t)(lv->pcCount > 0 ? lv->pcCount : 0));
    }
    else {
        k.count = lv->appCount;
        k.hash = hashBytes(k.hash, lv->apps, sizeof(UiAppItem) * (size_t)(lv->appCount > 0 ? lv->appCount : 0));
        snprintf(k.pcName, sizeof(k.pcName), "%s", lv->pcName != NULL ? lv->pcName : "");
    }
    // The hover is the hit the ray is on in the last drawing
    int hi = ctx->launcherHoverHit;
    if (p->launcherSlot == slot && hi >= 0 && hi < p->launcherHits.count) {
        k.hover.kind = p->launcherHits.hit[hi].kind;
        k.hover.a = p->launcherHits.hit[hi].a;
        k.hover.b = p->launcherHits.hit[hi].b;
    }
    if (p->launcherSlot == slot && !keyChanged(p, slot, &k, sizeof(k))) {
        return;
    }
    if (p->launcherSlot != slot) {
        keyChanged(p, slot, &k, sizeof(k));
        p->launcherSlot = slot;
        ctx->launcherHoverHit = -1;
        k.hover.kind = UI_HIT_NONE;
        // Native: nothing to press until the new list's drawing lands
        ui_hits_clear(&p->launcherHits);
    }
    PanelJob j;
    memset(&j, 0, sizeof(j));
    j.kind = lv->mode == LAUNCHER_PCS ? JOB_PC_LIST : JOB_APP_LIST;
    j.slot = slot;
    j.page = lv->page;
    j.loading = lv->loading;
    j.failed = lv->failed;
    j.listHover = k.hover;
    j.count = k.count > 0 ? k.count : 0;
    if (lv->mode == LAUNCHER_PCS) {
        if (j.count > 0 && lv->pcs != NULL) {
            j.pcs = malloc(sizeof(UiPcItem) * (size_t)j.count);
            if (j.pcs == NULL) return;
            memcpy(j.pcs, lv->pcs, sizeof(UiPcItem) * (size_t)j.count);
        }
        else {
            j.count = 0;
        }
    }
    else {
        snprintf(j.pcName, sizeof(j.pcName), "%s", k.pcName);
        if (j.count > 0 && lv->apps != NULL) {
            j.apps = malloc(sizeof(UiAppItem) * (size_t)j.count);
            if (j.apps == NULL) return;
            memcpy(j.apps, lv->apps, sizeof(UiAppItem) * (size_t)j.count);
        }
        else {
            j.count = 0;
        }
    }
    submit(ctx, p, &j);
}

void xrPanelsUpdate(XrCtx* ctx, const Settings* live, const XrLauncherView* launcher,
                    const char* statsText, const char* clockText, int64_t now) {
    XrPanels* p = ctx->panels;
    if (p == NULL || xrAtlasPixels(ctx) == NULL) {
        return;
    }
    // What the worker finished since the last frame goes up first
    collect(ctx, p);
    UiView base;
    buildView(ctx, live, &base);
    updateOnce(ctx, p, &base, UI_PANEL_BUTTON_ATLAS, 1);
    updateOnce(ctx, p, &base, UI_PANEL_PICKER, ctx->pickerOpen || ctx->panelFades[FADE_PICKER].level > 0.0f);
    updateOnce(ctx, p, &base, UI_PANEL_KOFI, ctx->kofiOpen || ctx->panelFades[FADE_KOFI].level > 0.0f);
    updateOnce(ctx, p, &base, UI_PANEL_HINT, ctx->hintOpen || ctx->panelFades[FADE_HINT].level > 0.0f);
    updateCog(ctx, p, &base);
    updateClock(ctx, p, clockText, now);
    updateKeyboard(ctx, p, &base);
    updateExit(ctx, p, &base);
    updateStereoPick(ctx, p, &base);
    updateHost(ctx, p, &base);
    updateCards(ctx, p, &base);
    updateReport(ctx, p);
    xrPanelsReportPoll(ctx);
    updateOverlay(ctx, p, statsText, now);
    updateLauncher(ctx, p, launcher);
}
