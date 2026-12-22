// Moonlight XR Native, tests/m4: the lower bitrate offer on the exit prompt's sheet (lane streaming-160): Try and
// Close from the ray's presses, A and B with a fresh press only, a press off the sheet, the exit prompt's own
// handling kept out, and the sheet's art. GPLv3.
#include "check.h"
#include "scene.h"

#include "../../stream/lower_rate.h"

#include <string.h>

static float in[IN_SLOTS];

static int step(Scene* s, int kbps) { return xrLowerOfferStep(s->ctx, &s->settings, kbps, in); }

// The offer up afresh
static void up(Scene* s) {
    scene_reset(s);
    memset(in, 0, sizeof(in));
    memset(s->ctx->padRead, 0, sizeof(s->ctx->padRead));
    step(s, 0);
    s->ctx->cogOpen = 1;
    CHECK(step(s, 40000) == MLXR_LOWER_WAIT);
    CHECK(s->ctx->exitConfirmOpen && !s->ctx->cogOpen);
}

int main(void) {
    Scene* s = scene_new();
    CHECK(step(s, 0) == -1); // no offer: the exit prompt is its own

    up(s);
    CHECK(exitPromptHasDisconnect(s->ctx) == 0); // two buttons, in Exit's and Cancel's places
    float v = (EXIT_BTN_T + EXIT_BTN_B) * 0.5f;
    CHECK(exitPromptZoneFor((EXIT_EXIT_L + EXIT_EXIT_R) * 0.5f, v, 0) == EXIT_ZONE_EXIT);
    scene_frame(s, NULL);
    scene_frame(s, NULL);

    // The ray on Try: the prompt says Exit, which is the offer's Try, once
    in[IN_EXIT] = (float)EXIT_SLOT_QUIT;
    s->ctx->exitConfirmOpen = 0;
    CHECK(step(s, 40000) == MLXR_LOWER_TRY);
    CHECK(step(s, 40000) == MLXR_LOWER_WAIT && !s->ctx->exitConfirmOpen);
    in[IN_EXIT] = 0.0f;
    CHECK(step(s, 0) == MLXR_LOWER_WAIT && !s->ctx->exitConfirmOpen);
    CHECK(step(s, 0) == -1);

    // The ray on Close
    up(s);
    s->ctx->exitConfirmOpen = 0;
    s->ctx->exitHoverZone = EXIT_ZONE_CANCEL;
    CHECK(step(s, 40000) == MLXR_LOWER_CLOSE);

    // A press off the sheet puts the prompt away: it comes back, unanswered
    up(s);
    s->ctx->exitConfirmOpen = 0;
    s->ctx->exitHoverZone = EXIT_ZONE_NONE;
    CHECK(step(s, 40000) == MLXR_LOWER_WAIT && s->ctx->exitConfirmOpen);

    // A held since before the offer does nothing until let go and pressed again
    scene_reset(s);
    memset(in, 0, sizeof(in));
    step(s, 0);
    s->ctx->padRead[HAND_RIGHT].lower = 1;
    step(s, 40000);
    CHECK(step(s, 40000) == MLXR_LOWER_WAIT);
    s->ctx->padRead[HAND_RIGHT].lower = 0;
    CHECK(step(s, 40000) == MLXR_LOWER_WAIT);
    s->ctx->padRead[HAND_RIGHT].lower = 1;
    CHECK(step(s, 40000) == MLXR_LOWER_TRY);

    // B is Close
    up(s);
    CHECK(step(s, 40000) == MLXR_LOWER_WAIT);
    s->ctx->padRead[HAND_RIGHT].upper = 1;
    CHECK(step(s, 40000) == MLXR_LOWER_CLOSE);

    // Withdrawn (timed out) while up
    up(s);
    step(s, 0);
    CHECK(!s->ctx->exitConfirmOpen);

    scene_free(s);
    return checksDone("m4 loweroffer");
}
