// See xr_wristkeys.h. GPLv3.
#include "xr_wristkeys.h"

int wristKeysSide(int statsOnWrist, int statsSide) {
    return statsOnWrist && statsSide != STATS_WRIST_INSIDE ? STATS_WRIST_INSIDE : STATS_WRIST_BACK;
}

int wristKeysHold(WristKeysPress* p, int over, float trigger) {
    if (trigger < WRIST_KEYS_REST) {
        p->elsewhere = p->mine = 0;
    }
    else if (!over) {
        p->elsewhere |= p->mine || trigger >= WRIST_KEYS_HELD;
    }
    else if (!p->elsewhere) {
        p->mine = 1;
    }
    return p->mine || (over && !p->elsewhere);
}

int wristKeysPress(WristKeysPress* p, int zone, int down) {
    int fired = -1;
    if (p->pressed != 0) {
        if (zone != p->pressed - 1) {
            p->pressed = 0;
        }
        else if (!down) {
            fired = zone;
            p->pressed = 0;
        }
    }
    else if (down && !p->down) {
        p->pressed = zone + 1;
    }
    p->down = down;
    return fired;
}
