// See lower_rate.h. Native (lane streaming-160). GPLv3.
#include "lower_rate.h"

int mlxr_lower_kbps(int kbps) {
    int half = kbps / 2;
    if (half < MLXR_LOWER_FLOOR_KBPS) half = MLXR_LOWER_FLOOR_KBPS;
    return half < kbps ? half : 0;
}

int mlxr_lower_may_offer(const MlxrLowerCase* c) {
    if (!c->enabled || c->lowered || c->flat || c->slept || c->last == MLXR_RC_FATAL) return 0;
    // A failover's or a rate restart's series carries its own code, not a drop's
    if (c->termCode != MLXR_RC_CODE_SWITCH && !mlxr_reconnect_retryable(c->termCode)) return 0;
    return mlxr_lower_kbps(c->kbps);
}

int mlxr_lower_pc_ready(int answered, int currentGame, int appId) {
    return answered && appId > 0 && currentGame == appId;
}

void mlxr_lower_open(MlxrLowerOffer* o, int kbps, int64_t nowMs) {
    o->kbps = kbps;
    o->deadlineMs = nowMs + MLXR_LOWER_ANSWER_MS;
}

MlxrLowerChoice mlxr_lower_step(MlxrLowerOffer* o, MlxrLowerChoice choice, int64_t nowMs) {
    if (o->kbps <= 0) return MLXR_LOWER_WAIT;
    if (choice == MLXR_LOWER_WAIT && nowMs >= o->deadlineMs) choice = MLXR_LOWER_CLOSE;
    if (choice != MLXR_LOWER_WAIT) o->kbps = 0;
    return choice;
}
