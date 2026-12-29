// Moonlight XR Native (lane streaming-160): after the reconnect series has failed (reconnect.h), whether to offer
// one more try at half the bitrate, and the answer to that offer. After Moonlight XR's StreamRecovery reduce(). No
// network, no headset, no clock of its own, so a test drives all of it. GPLv3.
//
// The offer is made once per stream, only when the PC still answers and the same app still runs there. The lower
// bitrate holds until that stream ends and is never saved. No answer in MLXR_LOWER_ANSWER_MS is Close, except in the
// longer reconnect (1.6.0), which then goes on with its tries.
#pragma once
#include <stdint.h>

#include "reconnect.h"

#define MLXR_LOWER_FLOOR_KBPS 10000
#define MLXR_LOWER_ANSWER_MS 20000

// Half of kbps, not under the floor; 0 when that is no lower than kbps
int mlxr_lower_kbps(int kbps);

typedef struct MlxrLowerCase {
    int enabled;               // [stream] lower_bitrate_offer
    int lowered;               // this stream has had its lower bitrate, or the offer of it, already
    int flat;                  // the flat window is showing: nobody would see the offer
    int kbps;                  // the bitrate the stream was started with
    int termCode;              // the code the series began with
    MlxrReconnectOutcome last; // what the last try came to
} MlxrLowerCase;

// The bitrate to offer, 0 for no offer: what is known before the PC is asked
int mlxr_lower_may_offer(const MlxrLowerCase* c);
// 1 when the PC answered and appId is what it runs
int mlxr_lower_pc_ready(int answered, int currentGame, int appId);
// The bitrate a stream of a lowered session is started with: kbps, held to lowered when that is set and under it
static inline int mlxr_lower_apply(int kbps, int lowered) { return lowered > 0 && kbps > lowered ? lowered : kbps; }

// NO_ANSWER: its time ran out, or it could no longer be seen (mlxr_lower_step's; not a press)
typedef enum { MLXR_LOWER_WAIT = 0, MLXR_LOWER_TRY = 1, MLXR_LOWER_CLOSE = 2, MLXR_LOWER_NO_ANSWER = 3 } MlxrLowerChoice;

typedef struct MlxrLowerOffer {
    int kbps;                  // 0: no offer up
    int64_t deadlineMs;
} MlxrLowerOffer;

void mlxr_lower_open(MlxrLowerOffer* o, int kbps, int64_t nowMs);
// Once per loop turn with the user's choice (MLXR_LOWER_WAIT: none yet). Returns TRY, CLOSE or NO_ANSWER once, and the
// offer is then down; WAIT while it stands or when none is up.
MlxrLowerChoice mlxr_lower_step(MlxrLowerOffer* o, MlxrLowerChoice choice, int64_t nowMs);

// A and B as the offer reads them: only a fresh press counts. *held starts as MLXR_LOWER_HELD_ALL, so a button
// already down when the offer came up has to be let go first.
#define MLXR_LOWER_HELD_A 1
#define MLXR_LOWER_HELD_B 2
#define MLXR_LOWER_HELD_ALL 3
// (Inline: the headset UI reads it without linking the stream library)
static inline MlxrLowerChoice mlxr_lower_press(int* held, int a, int b) {
    int now = (a ? MLXR_LOWER_HELD_A : 0) | (b ? MLXR_LOWER_HELD_B : 0);
    int fresh = now & ~*held;
    *held = now;
    // Both at once: Close, which changes nothing
    if (fresh & MLXR_LOWER_HELD_B) return MLXR_LOWER_CLOSE;
    return (fresh & MLXR_LOWER_HELD_A) ? MLXR_LOWER_TRY : MLXR_LOWER_WAIT;
}
