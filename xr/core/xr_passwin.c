// Native (lane pass-160): the passthrough window's place, text and layer (xr_passwin.h)
#include "xr_passwin.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define DEG ((float)M_PI / 180.0f)

float passwinHeight(const PassWin* w) {
    return w->width / PASSWIN_ASPECT;
}

PassWin passwinDefault(void) {
    PassWin w;
    memset(&w, 0, sizeof(w));
    w.pose.orientation = quatFromAngles(0.0f, -atan2f(PASSWIN_DOWN_M, PASSWIN_AHEAD_M), 0.0f);
    w.pose.position = (XrVector3f){ 0.0f, -PASSWIN_DOWN_M, -PASSWIN_AHEAD_M };
    w.width = PASSWIN_WIDTH_M;
    return w;
}

int passwinFormat(const PassWin* w, char* out, size_t cap) {
    float yaw, tilt, turn;
    quatAngles(w->pose.orientation, &yaw, &tilt, &turn);
    int k = snprintf(out, cap, "%ld %ld %ld %ld %ld %ld %ld", lroundf(w->pose.position.x * 1000.0f),
                     lroundf(w->pose.position.y * 1000.0f), lroundf(w->pose.position.z * 1000.0f),
                     lroundf(yaw / DEG * 10.0f), lroundf(tilt / DEG * 10.0f), lroundf(turn / DEG * 10.0f),
                     lroundf(w->width * 1000.0f));
    if (k < 0 || (size_t)k >= cap) {
        if (cap > 0) out[0] = 0;
        return 0;
    }
    return 1;
}

int passwinParse(const char* text, PassWin* w) {
    int v[7], used = 0;
    if (text == NULL || sscanf(text, "%7d %7d %7d %7d %7d %7d %7d%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                               &v[6], &used) != 7) {
        return 0;
    }
    text += used;
    while (*text == ' ') text++;
    int reach = (int)(PASSWIN_REACH_M * 1000.0f);
    for (int k = 0; k < 6; k++) {
        int most = k < 3 ? reach : 1800;
        if (v[k] < -most || v[k] > most) return 0;
    }
    if (*text != 0 || v[6] < (int)lroundf(PASSWIN_WIDTH_MIN_M * 1000.0f)
            || v[6] > (int)lroundf(PASSWIN_WIDTH_MAX_M * 1000.0f)) {
        return 0;
    }
    w->pose.position = (XrVector3f){ (float)v[0] / 1000.0f, (float)v[1] / 1000.0f, (float)v[2] / 1000.0f };
    w->pose.orientation = quatFromAngles((float)v[3] / 10.0f * DEG, (float)v[4] / 10.0f * DEG, (float)v[5] / 10.0f * DEG);
    w->width = (float)v[6] / 1000.0f;
    return 1;
}

int passwinShows(const PassWinAsk* a) {
    return a->on && a->canBlend && !a->passthrough && a->oneProjection;
}

int passwinHost(const PassWinAsk* a) {
    if (!passwinShows(a)) {
        return PASSWIN_HOST_NONE;
    }
    if (a->pictureProjected || a->roomDrawn) {
        return a->pictureProjected ? PASSWIN_HOST_PICTURE : PASSWIN_HOST_ROOM;
    }
    // A curved or 3D picture would have two images made for nothing, for the moment before it comes
    return a->noPicture ? PASSWIN_HOST_NONE : PASSWIN_HOST_BACKDROP;
}
