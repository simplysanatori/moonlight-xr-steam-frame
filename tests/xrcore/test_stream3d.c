// The 3D a stream starts with (xr_stream3d.h): the tag in the app's name, what wins over what, and what of a
// tagged stream reaches the settings
#include "check.h"
#include "xr_shared.h"
#include "xr_stream3d.h"

#include <string.h>

static int tagIs(const char* name, const char* text, int source, int full) {
    int s = -7, f = -7;
    const char* t = stream3dTag(name, &s, &f);
    return t != NULL && !strcmp(t, text) && s == source && f == full;
}

static int noTag(const char* name) {
    int s = -7, f = -7;
    return stream3dTag(name, &s, &f) == NULL && s == -7 && f == -7;
}

static void tags(void) {
    CHECK(tagIs("Game [SBS]", "[SBS]", STEREO_SOURCE_SBS, 1));
    CHECK(tagIs("Game [HSBS] Demo", "[HSBS]", STEREO_SOURCE_SBS, 0));
    CHECK(tagIs("[TAB] Film", "[TAB]", STEREO_SOURCE_TB, 1));
    CHECK(tagIs("Film[htab]", "[HTAB]", STEREO_SOURCE_TB, 0));
    CHECK(tagIs("[sBs]", "[SBS]", STEREO_SOURCE_SBS, 1));
    // two tags: the first; a bracket that is no tag, or an unclosed one, is passed over
    CHECK(tagIs("Game [HTAB] [SBS]", "[HTAB]", STEREO_SOURCE_TB, 0));
    CHECK(tagIs("[2024] Game [SBS]", "[SBS]", STEREO_SOURCE_SBS, 1));
    CHECK(tagIs("[SBS[TAB]", "[TAB]", STEREO_SOURCE_TB, 1));
    CHECK(tagIs("[[SBS]]", "[SBS]", STEREO_SOURCE_SBS, 1));
    CHECK(noTag("[SBSomething]") && noTag("SBS") && noTag("Game SBS]") && noTag("Game [SBS"));
    CHECK(noTag("[ SBS ]") && noTag("(SBS)") && noTag("[FSBS]") && noTag("[") && noTag("") && noTag(NULL));
    CHECK(noTag("J\xc3\xa9r\xc3\xb4me \xe2\x80\x94 [\xe7\xab\x8b\xe4\xbd\x93]"));
}

static void precedence(void) {
    Stream3d t;
    int source = STEREO_SOURCE_DEPTH, full = 0, stereo = 0;
    CHECK(stream3dStart(&t, "Game [SBS]", 1) == STREAM3D_FROM_PROFILE && !t.tagged);
    stream3dInForce(&t, &source, &full, &stereo);
    CHECK(source == STEREO_SOURCE_DEPTH && full == 0 && stereo == 0);
    CHECK(stream3dStart(&t, "Game", 0) == STREAM3D_FROM_SETTINGS && !t.tagged);
    source = STEREO_SOURCE_TB;
    full = 1;
    stream3dInForce(&t, &source, &full, &stereo);
    CHECK(source == STEREO_SOURCE_TB && full == 1 && stereo == 0);
    CHECK(stream3dStart(&t, "Game [HSBS]", 0) == STREAM3D_FROM_TAG && t.tagged);
    stream3dInForce(&t, &source, &full, &stereo);
    CHECK(source == STEREO_SOURCE_SBS && full == 0 && stereo == 1);
    // over: the settings again
    stream3dEnd(&t);
    source = STEREO_SOURCE_TB;
    full = 1;
    stereo = 0;
    stream3dInForce(&t, &source, &full, &stereo);
    CHECK(source == STEREO_SOURCE_TB && full == 1 && stereo == 0);
}

static void changes(void) {
    Stream3d t;
    // No tag: a change is the setting, as it always was
    stream3dStart(&t, "Game", 0);
    CHECK(stream3dKeepSource(&t, STEREO_SOURCE_TB, STEREO_SOURCE_DEPTH) == STEREO_SOURCE_TB);
    CHECK(stream3dKeepStereo(&t, 0, 1) == 0 && stream3dKeepStereo(&t, 1, 0) == 1);

    // The tag's 3D on is not a change of the 3D switch, however often it is looked at
    stream3dStart(&t, "Game [SBS]", 0);
    CHECK(stream3dKeepStereo(&t, 1, 0) == 0 && stream3dKeepStereo(&t, 1, 0) == 0);
    CHECK(stream3dKeepStereo(&t, 1, 1) == 1);
    // Off, with the setting on: off for the session and kept; on again is where the tag had it: as it was
    CHECK(stream3dKeepStereo(&t, 0, 1) == 0 && stream3dKeepStereo(&t, 0, 0) == 0);
    int source = STEREO_SOURCE_DEPTH, full = 0, stereo = 1;
    stream3dInForce(&t, &source, &full, &stereo);
    CHECK(source == STEREO_SOURCE_SBS && full == 1 && stereo == 0);
    CHECK(stream3dKeepStereo(&t, 1, 0) == 1 && stream3dKeepStereo(&t, 1, 1) == 1);
    // Off and on with the setting off: still off
    CHECK(stream3dKeepStereo(&t, 0, 0) == 0 && stream3dKeepStereo(&t, 1, 0) == 0);

    // The source: another one is the session's and kept, the tag's own puts the setting back
    CHECK(stream3dKeepSource(&t, STEREO_SOURCE_TB, STEREO_SOURCE_DEPTH) == STEREO_SOURCE_TB);
    source = STEREO_SOURCE_TB;
    full = 0;
    stream3dInForce(&t, &source, &full, &stereo);
    CHECK(source == STEREO_SOURCE_TB && full == 0);   // [SBS] says nothing of a top-bottom pair's size
    CHECK(stream3dKeepSource(&t, STEREO_SOURCE_SBS, STEREO_SOURCE_TB) == STEREO_SOURCE_DEPTH);
    CHECK(stream3dKeepSource(&t, STEREO_SOURCE_DEPTH, STEREO_SOURCE_DEPTH) == STEREO_SOURCE_DEPTH);
    CHECK(t.nowSource == STEREO_SOURCE_DEPTH);
    CHECK(stream3dFull(&t, STEREO_SOURCE_SBS, 0) == 1 && stream3dFull(&t, STEREO_SOURCE_TB, 0) == 0);

    // The next stream of the app: its tag, not the last session's change
    CHECK(stream3dStart(&t, "Game [SBS]", 0) == STREAM3D_FROM_TAG && t.nowSource == STEREO_SOURCE_SBS && t.nowStereo == 1);
}

int main(void) {
    tags();
    precedence();
    changes();
    return checksDone("stream3d");
}
