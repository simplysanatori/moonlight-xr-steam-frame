// Moonlight XR Native (lane streamtest-160): moonlight-xr --stream-test. Runs stream_test.h's plan against a PC with
// the real connection and decoder, no headset session, no picture, sound or input, and prints a line per result.
// GPLv3.
//
// It opens the PC's Desktop, only when nothing runs there, and that is all it changes. The streaming is done by a
// child process; this one closes the Desktop again whatever became of the child (its end, a cancel, a crash, a lost
// link), and only when the PC still runs what this test opened.
//
// stdout, each line "MLXR_TEST " and a word, then key=value pairs (no names or addresses):
//   start path=wifi|adapter|wired|usb|unknown hz=90 seconds=90
//   opening app=ID              before the PC is asked to open it: from here on there may be something to close
//   try n=1 size=2560x1440 fps=90 codec=hevc kbps=80000
//   tick pct=12                 progress of the whole run
//   result n=1 size=... limit=good|network|decoder|pc|little|changed|failed rx= dec= worst= loss= ploss= rtt=
//          jitter= decms= hostms= got= rate_proven=0|1 bitrate_proven=0|1
//   pick kind=latency|balanced|picture n=1 size=... (as result)
//   none limit=...              nothing was good enough, and what stood in the way
//   error why=...               see StreamTestWhy
//   closing
//   end closed=none|yes|no      none: nothing was opened
#pragma once
#include "../backend/backend.h"
#include "../ui/settings.h"

typedef enum {
    STREAM_TEST_OK = 0,
    STREAM_TEST_NO_HOST,       // no_host: not in hosts.ini or not paired
    STREAM_TEST_UNREACHABLE,   // unreachable
    STREAM_TEST_BUSY,          // busy: something runs on the PC
    STREAM_TEST_NO_DESKTOP,    // no_desktop: its app list has none
    STREAM_TEST_LAUNCH,        // launch: the PC refused to open it
    STREAM_TEST_LOST,          // lost: the PC stopped answering
    STREAM_TEST_TAKEN,         // taken: something else was started on the PC, or the Desktop was closed there
    STREAM_TEST_CANCELLED,     // cancelled
    STREAM_TEST_NO_DECODER,    // decoder: no codec both sides know
    STREAM_TEST_CRASHED,       // crashed: the child ended by itself
} StreamTestWhy;

typedef struct StreamTestLink {
    mlxr_server* server;
    mlxr_computer comp;
    char address[128];
} StreamTestLink;

typedef struct StreamTestSetup {
    const Settings* settings;  // the sizes' aspect, the hotspot setting
    int hz;                    // the headset's refresh rate, 0: 90
    int swDecode;
    // Finds the PC and connects to it, over the network path a stream would take; `link` holds until the next call
    StreamTestWhy (*connect)(StreamTestLink* link);
    // In the child, before its threads: the log, the CPU cores
    void (*prepare)(void);
} StreamTestSetup;

// Before any thread. The exit code: 0, also when nothing was good enough; 1 for an error; 3 unreachable, 4 no host
int stream_test_run(const StreamTestSetup* s);
// The same clean-up alone, for a caller whose test was killed: closes `appId` if that is what the PC runs
int stream_test_close(const StreamTestSetup* s, int appId);
