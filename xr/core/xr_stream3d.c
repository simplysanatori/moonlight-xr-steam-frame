// See xr_stream3d.h. GPLv3.
#include "xr_stream3d.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

#include "xr_shared.h"

static const struct {
    const char* text;
    int source, full;
} TAGS[] = {
    { "[SBS]", STEREO_SOURCE_SBS, 1 },
    { "[HSBS]", STEREO_SOURCE_SBS, 0 },
    { "[TAB]", STEREO_SOURCE_TB, 1 },
    { "[HTAB]", STEREO_SOURCE_TB, 0 },
};

static int startsWith(const char* at, const char* tag) {
    for (; *tag; at++, tag++) {
        if (toupper((unsigned char)*at) != *tag) {
            return 0;
        }
    }
    return 1;
}

const char* stream3dTag(const char* name, int* source, int* full) {
    for (const char* at = name ? strchr(name, '[') : NULL; at != NULL; at = strchr(at + 1, '[')) {
        for (size_t i = 0; i < sizeof(TAGS) / sizeof(TAGS[0]); i++) {
            if (startsWith(at, TAGS[i].text)) {
                *source = TAGS[i].source;
                *full = TAGS[i].full;
                return TAGS[i].text;
            }
        }
    }
    return NULL;
}

int stream3dStart(Stream3d* t, const char* app, int profileSets) {
    memset(t, 0, sizeof(*t));
    if (profileSets) {
        return STREAM3D_FROM_PROFILE;
    }
    if (stream3dTag(app, &t->source, &t->full) == NULL) {
        return STREAM3D_FROM_SETTINGS;
    }
    t->tagged = 1;
    t->nowSource = t->source;
    t->nowStereo = 1;
    return STREAM3D_FROM_TAG;
}

void stream3dEnd(Stream3d* t) {
    memset(t, 0, sizeof(*t));
}

void stream3dInForce(const Stream3d* t, int* source, int* full, int* stereo) {
    if (!t->tagged) {
        return;
    }
    *source = t->nowSource;
    *full = stream3dFull(t, t->nowSource, *full);
    *stereo = t->nowStereo;
}

int stream3dFull(const Stream3d* t, int source, int settingFull) {
    return t->tagged && source == t->source ? t->full : settingFull;
}

// One value: the tag's word for it, what is in force, and the setting before the headset's first change
static int keep(int tag, int* inForce, int* moved, int* old, int now, int setting) {
    *inForce = now;
    if (now == tag) {
        // Where the tag had it: the setting is what it was, whatever it has been in between
        int back = *moved ? *old : setting;
        *moved = 0;
        return back;
    }
    if (!*moved) {
        *moved = 1;
        *old = setting;
    }
    return now;
}

int stream3dKeepSource(Stream3d* t, int now, int setting) {
    return t->tagged ? keep(t->source, &t->nowSource, &t->movedSource, &t->oldSource, now, setting) : now;
}

int stream3dKeepStereo(Stream3d* t, int now, int setting) {
    return t->tagged ? keep(1, &t->nowStereo, &t->movedStereo, &t->oldStereo, now, setting) : now;
}
