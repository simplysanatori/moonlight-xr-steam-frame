// Moonlight XR Native (1.4.0): gamescope's mode for the flat window (flat_mode.h). Xlib is loaded at run time
// (dlopen), so a run without it, or without gamescope, only says so. GPLv3.
#include "flat_mode.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ui/flat_ui.h"
#include "mlxr_log.h"

static struct {
    int tried, off;                 // looked once; off: MLXR_FLAT_MODE_CONTROL=0, no Xlib or no gamescope
    void* lib;
    Display* (*open)(const char*);
    int (*close)(Display*);
    Window (*root)(Display*);
    Atom (*atom)(Display*, const char*, Bool);
    int (*get)(Display*, Window, Atom, long, long, Bool, Atom, Atom*, int*, unsigned long*, unsigned long*,
               unsigned char**);
    int (*change)(Display*, Window, Atom, Atom, int, int, const unsigned char*, int);
    int (*flush)(Display*);
    int (*xfree)(void*);
    Display* ctl;                   // gamescope's server 0 (Steam's Xwayland)
    char ctlName[16];
    int server;                     // this app's Xwayland server id
    int havePrev;
    long prev[4];
    int set;                        // a value of ours is there now
    int w, h;
    int (*dispW)(Display*, int);
    int (*dispH)(Display*, int);
    int outW, outH;                 // gamescope's output, read from server 0's screen (0: unknown)
} g;

// GAMESCOPE_XWAYLAND_SERVER_ID on a display's root, -1 when it has none
static int serverIdOf(Display* d) {
    Atom type = None;
    int format = 0;
    unsigned long n = 0, after = 0;
    unsigned char* data = NULL;
    int id = -1;
    if (g.get(d, g.root(d), g.atom(d, "GAMESCOPE_XWAYLAND_SERVER_ID", False), 0, 1, False, XA_CARDINAL, &type, &format,
              &n, &after, &data) == Success && type == XA_CARDINAL && format == 32 && n >= 1)
        id = (int)((long*)data)[0];
    if (data) g.xfree(data);
    return id;
}

static int load(void) {
    if (g.tried) return !g.off;
    g.tried = 1;
    const char* sw = getenv("MLXR_FLAT_MODE_CONTROL");
    if (sw && sw[0] == '0') {
        g.off = 1;
        MLOG_I("flat: gamescope's mode left alone (MLXR_FLAT_MODE_CONTROL=0)");
        return 0;
    }
    g.lib = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    if (g.lib) {
        g.open = (Display * (*)(const char*)) dlsym(g.lib, "XOpenDisplay");
        g.close = (int (*)(Display*))dlsym(g.lib, "XCloseDisplay");
        g.root = (Window(*)(Display*))dlsym(g.lib, "XDefaultRootWindow");
        g.atom = (Atom(*)(Display*, const char*, Bool))dlsym(g.lib, "XInternAtom");
        g.get = (int (*)(Display*, Window, Atom, long, long, Bool, Atom, Atom*, int*, unsigned long*, unsigned long*,
                         unsigned char**))dlsym(g.lib, "XGetWindowProperty");
        g.change = (int (*)(Display*, Window, Atom, Atom, int, int, const unsigned char*, int))dlsym(g.lib, "XChangeProperty");
        g.flush = (int (*)(Display*))dlsym(g.lib, "XFlush");
        g.xfree = (int (*)(void*))dlsym(g.lib, "XFree");
        g.dispW = (int (*)(Display*, int))dlsym(g.lib, "XDisplayWidth");
        g.dispH = (int (*)(Display*, int))dlsym(g.lib, "XDisplayHeight");
    }
    if (!g.lib || !g.open || !g.close || !g.root || !g.atom || !g.get || !g.change || !g.flush || !g.xfree) {
        g.off = 1;
        MLOG_W("flat: gamescope's mode left alone: no libX11");
        return 0;
    }
    // This app's own server (its DISPLAY): which Xwayland of gamescope's it is
    Display* own = g.open(NULL);
    g.server = own ? serverIdOf(own) : -1;
    if (own) g.close(own);
    if (g.server < 0) {
        g.off = 1;
        MLOG_I("flat: no gamescope (no GAMESCOPE_XWAYLAND_SERVER_ID on %s): the window's size is the desktop's",
               getenv("DISPLAY") ? getenv("DISPLAY") : "the display");
        return 0;
    }
    // gamescope's server 0, where the property is read: MLXR_GAMESCOPE_CONTROL_DISPLAY, else :0 to :3, by its id
    const char* names[5];
    int n = 0;
    const char* env = getenv("MLXR_GAMESCOPE_CONTROL_DISPLAY");
    if (env && *env) names[n++] = env;
    names[n++] = ":0";
    names[n++] = ":1";
    names[n++] = ":2";
    names[n++] = ":3";
    int ids[5];
    Display* ds[5];
    int pick = -1, tried = 0;
    for (int i = 0; i < n && pick < 0; i++, tried++) { // the first that is server 0: no display past it is opened
        ds[i] = g.open(names[i]);
        ids[i] = ds[i] ? serverIdOf(ds[i]) : -1;
        pick = flatui_mode_control_display(ids, i + 1);
    }
    for (int i = 0; i < tried; i++)
        if (ds[i] && i != pick) g.close(ds[i]);
    if (pick < 0) {
        g.off = 1;
        MLOG_W("flat: gamescope's server 0 not found (tried %s:0 to :3): its mode left alone", env && *env ? "it, " : "");
        return 0;
    }
    g.ctl = ds[pick];
    snprintf(g.ctlName, sizeof(g.ctlName), "%s", names[pick]);
    // Native (1.4.0): gamescope's output size, as Steam's own Xwayland (server 0) has it; SteamOS starts gamescope at
    // 1920x1080, but a larger output lets a fitted screen be larger
    if (g.dispW && g.dispH) {
        g.outW = g.dispW(g.ctl, 0);
        g.outH = g.dispH(g.ctl, 0);
        MLOG_I("flat: gamescope's output read as %dx%d (server 0's screen)", g.outW, g.outH);
    }
    // What was there before, put back at the end
    Atom type = None;
    int format = 0;
    unsigned long cnt = 0, after = 0;
    unsigned char* data = NULL;
    if (g.get(g.ctl, g.root(g.ctl), g.atom(g.ctl, "GAMESCOPE_XWAYLAND_MODE_CONTROL", False), 0, 4, False, XA_CARDINAL,
              &type, &format, &cnt, &after, &data) == Success && type == XA_CARDINAL && format == 32 && cnt == 4) {
        g.havePrev = 1;
        for (int i = 0; i < 4; i++) g.prev[i] = ((long*)data)[i];
    }
    if (data) g.xfree(data);
    MLOG_I("flat: gamescope: this app is Xwayland server %d, server 0 is %s; GAMESCOPE_XWAYLAND_MODE_CONTROL was %s",
           g.server, g.ctlName, g.havePrev ? "set" : "not set");
    if (g.havePrev)
        MLOG_I("flat: gamescope: it was %ld,%ld,%ld,%ld", g.prev[0], g.prev[1], g.prev[2], g.prev[3]);
    return 1;
}

static void put(const long v[4]) {
    g.change(g.ctl, g.root(g.ctl), g.atom(g.ctl, "GAMESCOPE_XWAYLAND_MODE_CONTROL", False), XA_CARDINAL, 32,
             PropModeReplace, (const unsigned char*)v, 4);
    g.flush(g.ctl);
}

void flatmode_set(int width, int height) {
    if (!load() || (g.set && width == g.w && height == g.h)) return;
    // Native (1.4.0): by default the screen is the stream's shape fitted unscaled inside gamescope's 1920x1080 output
    // (SteamOS starts it so), so SteamVR's panel takes that shape; MLXR_FLAT_MODE=stream gives the stream's own size
    // (sharper inside a 16:9 panel); MLXR_FLAT_OUTPUT=WxH names another output size
    const char* pol = getenv("MLXR_FLAT_MODE");
    int fit = !(pol && strcmp(pol, "stream") == 0);
    int askW = width, askH = height;
    if (fit) {
        int ow = 1920, oh = 1080;
        flatmode_output(&ow, &oh);
        if (flatui_mode_same_shape(width, height, ow, oh)) {
            fit = 0; // the output's own shape (16:9): its own size, full detail, and the panel is that shape anyway
        } else if (!flatui_mode_fit(width, height, ow, oh, &width, &height)) {
            width = askW;
            height = askH;
            fit = 0;
        }
    }
    if (g.set && width == g.w && height == g.h) return;
    long v[4];
    if (!flatui_mode_value(v, g.server, width, height)) {
        MLOG_W("flat: gamescope: %dx%d can't be a mode, left as it is", width, height);
        return;
    }
    if (fit) v[3] = 0; // inside the output: no super resolution, so gamescope shows it at scale 1
    if (!g.set) atexit(flatmode_restore);
    put(v);
    g.set = 1;
    g.w = width;
    g.h = height;
    MLOG_I("flat: gamescope: GAMESCOPE_XWAYLAND_MODE_CONTROL on %s set to %ld,%ld,%ld,%ld (%s %dx%d)", g.ctlName,
           v[0], v[1], v[2], v[3], fit ? "the stream's shape fitted unscaled in the output, from" : "the stream's size",
           askW, askH);
}

void flatmode_restore(void) {
    if (!g.set || !g.ctl) return;
    long v[4];
    flatui_mode_restore_value(v, g.server, g.havePrev, g.prev);
    put(v);
    g.set = 0;
    MLOG_I("flat: gamescope: GAMESCOPE_XWAYLAND_MODE_CONTROL on %s back to %ld,%ld,%ld,%ld", g.ctlName, v[0], v[1], v[2],
           v[3]);
}

void flatmode_output(int* w, int* h) {
    const char* o = getenv("MLXR_FLAT_OUTPUT");
    int ow = 0, oh = 0;
    if (o && sscanf(o, "%dx%d", &ow, &oh) == 2 && ow >= 320 && oh >= 240) {
        *w = ow;
        *h = oh;
        return;
    }
    if (load() && g.outW >= 320 && g.outH >= 240) {
        *w = g.outW;
        *h = g.outH;
    }
}
