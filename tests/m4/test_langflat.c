// Moonlight XR Native, tests/m4 (1.6.0): the headset language in a run that starts in the flat window: xrLanguageStart
// sets it from the settings with no VR context, and the VR session that follows a switch keeps it. A process of its own:
// the language is taken once per process (test_lang.c has the VR start). GPLv3.
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "scene.h"

int main(void) {
    Settings flat;
    settings_defaults(&flat);
    flat.language = 1 + ui_lang_find("de");
    CHECK(ui_str_lang_current() == 0);
    xrLanguageStart(&flat);
    CHECK(ui_str_lang_current() == ui_lang_find("de"));
    // the Quick Menu's rows with a translation
    static const UiStr ROWS[] = { UIS_TAB_PICTURE, UIS_ROW_STATS, UIS_NATIVE_BACK };
    for (size_t i = 0; i < sizeof(ROWS) / sizeof(ROWS[0]); i++)
        CHECK(ui_str_translated(ui_lang_find("de"), ROWS[i]) &&
              strcmp(ui_str(ROWS[i]), ui_str_lang(ui_lang_find("de"), ROWS[i])) == 0);
    // Switch to VR: xrApplySettings, here with another language in the file by now
    Scene* s = scene_new();
    Settings other = s->settings;
    other.language = 1 + ui_lang_find("fr");
    xrApplySettings(s->ctx, &other);
    CHECK(ui_str_lang_current() == ui_lang_find("de"));
    scene_free(s);
    ui_str_set_lang(0);
    return checksDone("m4 langflat");
}
