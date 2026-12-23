// Kana to kanji with Anthy (libanthy.so.0, LGPL), which SteamOS has for its own
// keyboard. Loaded with dlopen when the Japanese layout first comes up: nothing of
// it is shipped, linked or needed, and without it there is no conversion. All of it
// runs on a thread of its own, since reading the dictionary and the first
// conversion take tens of milliseconds; the frame loop only ever tries the lock.
//
// Which library, its calls, its UTF-8 mode and re-cutting the segments from the
// left are after frame-jp-keyboard's and PolyKey's Anthy bindings (both MIT).
//
// What it leaves on disk: nothing. Anthy learns when a conversion is committed to
// it (anthy_commit_segment), which writes the words in plain text to ~/.anthy, so
// that is never called: what goes to the PC stays out of the headset's files. What
// the system's keyboard has learned there is read, where there is any; where there
// is no ~/.anthy the nameless personality is used, which does not make one. GPLv3.

#ifndef XR_KANACONV_H
#define XR_KANACONV_H

#include "xr_kana.h"

typedef struct KanaConv KanaConv;

enum { KANACONV_LOADING = 0, KANACONV_READY, KANACONV_NONE };

// Starts the thread, which loads the library. lib NULL is libanthy.so.0, home NULL
// is $HOME. NULL when there is no thread to be had.
KanaConv* kanaConvStart(const char* lib, const char* home);
// Once a frame. Never waits: while the thread has the lock it says what it said last
int kanaConvState(KanaConv* c);
// Hands over a request, over any other that has not been begun. Returns 0 when it
// has to be tried again next frame
int kanaConvAsk(KanaConv* c, const KanaAsk* a);
// Returns 1 with an answer in r
int kanaConvPoll(KanaConv* c, KanaResult* r);
// Why there is no conversion, or what was loaded, once the state says so
const char* kanaConvWhy(const KanaConv* c);
// Waits for what is being converted, and ends the thread. The library stays loaded
void kanaConvStop(KanaConv* c);

#endif
