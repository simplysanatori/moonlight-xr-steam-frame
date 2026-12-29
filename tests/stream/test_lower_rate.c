// Moonlight XR Native (lane streaming-160): when the lower bitrate is offered and what answers it
// (stream/lower_rate.h). GPLv3.
#include <errno.h>
#include <stdio.h>

#include "../xrcore/check.h"
#include "../../stream/lower_rate.h"

static MlxrLowerCase good(void) {
    MlxrLowerCase c = { .enabled = 1, .kbps = 80000, .termCode = -1, .last = MLXR_RC_FAILED };
    return c;
}

int main(void) {
    CHECK(mlxr_lower_kbps(80000) == 40000);
    CHECK(mlxr_lower_kbps(15000) == 10000); // not under 10 Mbps
    CHECK(mlxr_lower_kbps(10000) == 0);     // nothing lower
    CHECK(mlxr_lower_kbps(5000) == 0);      // never raised
    CHECK(mlxr_lower_kbps(0) == 0);

    MlxrLowerCase c = good();
    CHECK(mlxr_lower_may_offer(&c) == 40000);
    c.termCode = ETIMEDOUT;
    CHECK(mlxr_lower_may_offer(&c) == 40000);
    c.termCode = MLXR_RC_CODE_SWITCH;
    CHECK(mlxr_lower_may_offer(&c) == 40000);
    c.termCode = 0; // the PC ended the stream
    CHECK(mlxr_lower_may_offer(&c) == 0);
    c.termCode = -103;
    CHECK(mlxr_lower_may_offer(&c) == 0);
    c = good(); c.last = MLXR_RC_FATAL;
    CHECK(mlxr_lower_may_offer(&c) == 0);
    c = good(); c.enabled = 0;
    CHECK(mlxr_lower_may_offer(&c) == 0);
    c = good(); c.lowered = 1; // once a stream
    CHECK(mlxr_lower_may_offer(&c) == 0);
    c = good(); c.flat = 1;
    CHECK(mlxr_lower_may_offer(&c) == 0);

    CHECK(mlxr_lower_pc_ready(1, 7, 7));
    CHECK(!mlxr_lower_pc_ready(0, 7, 7));
    CHECK(!mlxr_lower_pc_ready(1, 0, 7));
    CHECK(!mlxr_lower_pc_ready(1, 8, 7));

    MlxrLowerOffer o = { 0 };
    CHECK(mlxr_lower_step(&o, MLXR_LOWER_TRY, 0) == MLXR_LOWER_WAIT); // none up
    mlxr_lower_open(&o, 40000, 1000);
    CHECK(mlxr_lower_step(&o, MLXR_LOWER_WAIT, 1000 + MLXR_LOWER_ANSWER_MS - 1) == MLXR_LOWER_WAIT);
    CHECK(mlxr_lower_step(&o, MLXR_LOWER_WAIT, 1000 + MLXR_LOWER_ANSWER_MS) == MLXR_LOWER_NO_ANSWER);
    CHECK(o.kbps == 0);
    CHECK(mlxr_lower_step(&o, MLXR_LOWER_TRY, 999999) == MLXR_LOWER_WAIT); // answered once
    mlxr_lower_open(&o, 40000, 0);
    CHECK(mlxr_lower_step(&o, MLXR_LOWER_TRY, 5) == MLXR_LOWER_TRY && o.kbps == 0);
    mlxr_lower_open(&o, 40000, 0);
    CHECK(mlxr_lower_step(&o, MLXR_LOWER_CLOSE, MLXR_LOWER_ANSWER_MS) == MLXR_LOWER_CLOSE); // a press is a press

    int held = MLXR_LOWER_HELD_ALL;
    CHECK(mlxr_lower_press(&held, 1, 1) == MLXR_LOWER_WAIT); // held from before
    CHECK(mlxr_lower_press(&held, 0, 0) == MLXR_LOWER_WAIT);
    CHECK(mlxr_lower_press(&held, 1, 0) == MLXR_LOWER_TRY);
    CHECK(mlxr_lower_press(&held, 1, 0) == MLXR_LOWER_WAIT);
    CHECK(mlxr_lower_press(&held, 1, 1) == MLXR_LOWER_CLOSE);

    CHECK(mlxr_lower_apply(80000, 0) == 80000);
    CHECK(mlxr_lower_apply(80000, 40000) == 40000);
    CHECK(mlxr_lower_apply(20000, 40000) == 20000); // a slower path's own setting stays

    return checksDone("stream lower_rate");
}
