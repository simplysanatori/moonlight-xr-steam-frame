// Moonlight XR Native (lane steamkb-160): Steam's own keyboard in place of the headset's for typing to the PC
// ([vr] keyboard = steam). A process of our own opens it and says what is typed ("mlxr-frame-tools
// steam-keyboard", tools/native/steamkb.cpp: OpenVR beside the OpenXR session, as xr_steamtrack.h's), started
// when the keyboard is opened and gone with it; with keyboard = headset nothing of this runs.
//
// The bar's button, app:keyboard and a gamepad's Y open it (xrSteamKbToggle). While it is up the controllers
// send the PC nothing (xrSteamKbUp), and a panel that opens closes it, since Send keys, Send text to PC and the
// report's note type on ours. Where it can't be had ours is used: known at the start (the row is greyed), or
// when it is asked for (one notice, and ours opens). Frame loop only. GPLv3.
//
// For testing:
//   MLXR_STEAM_KEYBOARD_ROUTE   overlay (the default), app or window (steamkb.cpp)
//   MLXR_STEAM_KEYBOARD_PROBE=1 tries every route once by itself, 10 s into a stream, and logs what happens
//                               ("steam keyboard probe: ..."); nothing typed then goes to the PC
#ifndef MLXR_XR_STEAMKB_H
#define MLXR_XR_STEAMKB_H

#include <stdint.h>
#include <sys/types.h>

#include "xr_kbtext.h"

struct XrCtx;

// [vr] keyboard
#define KEYBOARD_HEADSET 0
#define KEYBOARD_STEAM 1

// Where the PC gets it, as it does the flat window's keys and text (xr_session.h steamKey, steamText)
typedef void (*SteamKbKey)(void* user, int vk, int down, int mods);
typedef void (*SteamKbText)(void* user, const char* utf8);

typedef struct {
    int setting;          // KEYBOARD_
    int dead;             // COG_DEAD_NO_STEAMVR, COG_DEAD_STEAMKB, or COG_LIVE: there is no asking for it
    SteamKbKey key;
    SteamKbText text;
    void* user;

    int up;               // asked for, and not closed since
    int opened;           // and it opened
    pid_t pid;            // the helper, this one's or the last one's still going
    int in, out;          // its stdin (closing it closes the keyboard) and stdout, -1 without
    char line[600];
    int lineLen;
    KbText typed;
    int64_t askedNs, closedNs, openedNs;
    int texts, keys;      // for the log: characters are never logged, only how many
    int kept;             // presses kept from the PC
    int noticed;          // the notice was said this session
    int saidOthers;
    int probe;            // PROBE_
    int64_t probeNs;
} XrSteamKb;

// Once a session, the runtime known: whether it can be had at all, and where the text goes
void xrSteamKbStart(struct XrCtx* ctx, SteamKbKey key, SteamKbText text, void* user);
void xrSteamKbFrame(struct XrCtx* ctx, int64_t now);
void xrSteamKbDestroy(struct XrCtx* ctx);
// Why ours is used although Steam's is chosen, as the Controls tab's row says it (COG_DEAD_, COG_LIVE for not)
int xrSteamKbWhy(struct XrCtx* ctx);
// The keyboard button and its bindings: 1 when it was Steam's to open or close, 0 when it is ours
int xrSteamKbToggle(struct XrCtx* ctx, const char* from);
void xrSteamKbHide(struct XrCtx* ctx, const char* why);
int xrSteamKbUp(const struct XrCtx* ctx);
// Whether the session counts as focused: SteamVR may take the focus for its keyboard, and the stream's sound and
// the keyboards in the room stay on through that
int xrSteamKbFocus(const struct XrCtx* ctx);
// The session's state changed, for the log
void xrSteamKbSession(struct XrCtx* ctx, int was, int is);

#endif
