// Settings: defaults identical to upstream, INI round trip, defaults written commented out,
// clamping on load, tolerant parsing, config directory handling.
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "panels.h"
#include "settings.h"
#include "ui_strings.h"
#include "xr_cards.h"
#include "xr_dwell.h"
#include "xr_headaim.h"
#include "xr_layout.h"
#include "xr_lightgun.h"
#include "xr_padgyro.h"
#include "xr_steamctl.h"
#include "xr_shared.h"

static int geti(const Settings* s, const char* name) {
    const SettingDesc* d = settings_find(name);
    if (!d) { fprintf(stderr, "no setting %s\n", name); checksFailed++; return -999; }
    return settings_get(s, d);
}

static const char* gets(const Settings* s, const char* name) {
    const SettingDesc* d = settings_find(name);
    return d ? settings_get_str(s, d) : "<missing>";
}

static void test_defaults(void) {
    Settings s;
    settings_defaults(&s);
    // stream (PreferenceConfiguration DEFAULT_RESOLUTION 2560x1440, DEFAULT_FPS 90, auto bitrate, stereo)
    CHECK(strcmp(gets(&s, "stream.host"), "") == 0);
    CHECK(strcmp(gets(&s, "stream.app"), "") == 0);
    CHECK(strcmp(SETTINGS_RESOLUTIONS[s.resolution], "2560x1440") == 0);
    CHECK(settings_fps_value(&s) == 90);
    CHECK(geti(&s, "bitrate_kbps") == 0);
    CHECK(geti(&s, "codec") == 0);
    CHECK(geti(&s, "virtual_surround") == 0);
    CHECK(geti(&s, "network_path") == 0);   // auto
    // VR Settings table of the fork README
    CHECK(geti(&s, "pointer") == 1);
    CHECK(geti(&s, "pointer_sleep") == 1);
    CHECK(geti(&s, "show_ray") == 1);
    CHECK(geti(&s, "controller_model") == 0);
    CHECK(geti(&s, "head_aim") == 0);
    CHECK(geti(&s, "head_aim_sensitivity") == 8);
    CHECK(geti(&s, "head_aim_deadzone") == 2);
    CHECK(geti(&s, "gamepad_toggle") == PAD_SHORTCUT_MENU_GRIP);
    CHECK(geti(&s, "rumble_mix") == PAD_RUMBLE_MIX_BOTH && geti(&s, "rumble_intensity") == 100);
    CHECK(geti(&s, "pad_grip") == PAD_GRIP_BUMPERS);   // native: the grips are bumpers, as ever
    CHECK(geti(&s, "click_sound") == 1);
    CHECK(geti(&s, "notices") == NOTICES_ALL);   // native: every toast, as before the setting
    CHECK(geti(&s, "gaze") == 0 && geti(&s, "hand_tracking") == 0);   // native defaults (M4): off on the Frame until checked
    CHECK(geti(&s, "passthrough") == 0);
    CHECK(settings_environment_id(&s) == ENV_ID_VOID);   // black void unless passthrough is on
    s.passthrough = 1;
    CHECK(settings_environment_id(&s) == ENV_ID_PASSTHROUGH);
    s.passthrough = 0;
    CHECK(geti(&s, "depth_source") == DEPTH_SOURCE_FULL && DEPTH_SOURCE_FULL == 0);   // ZipDepth Full, the default
    CHECK(geti(&s, "env_res") == ENV_RES_STANDARD);
    CHECK(geti(&s, "picture_brightness") == 0 && geti(&s, "picture_contrast") == 100);
    CHECK(geti(&s, "picture_gamma") == 100 && geti(&s, "picture_saturation") == 100);
    // VR Debugging
    CHECK(geti(&s, "depth_rate") == DEPTH_RATE_DEFAULT && DEPTH_RATE_DEFAULT == 20);
    CHECK(geti(&s, "depth_debug") == 0 && geti(&s, "eye_swap") == 0);
    CHECK(geti(&s, "file_log") == FILE_LOG_BASIC);
    // the panel's rows
    CHECK(geti(&s, "head_locked") == 0);
    CHECK(geti(&s, "sharpening") == 1);      // native: normal (upstream quality)
    CHECK(geti(&s, "supersampling") == 1);   // native: normal (upstream off)
    CHECK(geti(&s, "picture_filter") == 1);  // native (lane text-clarity): on, by measurement
    CHECK(geti(&s, "chroma_from_luma") == 1);
    CHECK(geti(&s, "env_res_auto") == 0);
    CHECK(geti(&s, "stats") == 0);
    CHECK(geti(&s, "glow") == 0 && geti(&s, "glow_level") == 50 && geti(&s, "screen_light") == 1);
    CHECK(geti(&s, "separation") == -1 && settings_separation_units(&s) == 6);   // ZipDepth's own
    CHECK(geti(&s, "convergence") == -1 && settings_convergence_percent(&s) == 50);
    s.depth_source = 1;
    CHECK(settings_separation_units(&s) == 6);   // ZipDepth's: off streams flat, still its pair
    s.depth_source = DEPTH_SOURCE_DEFAULT;
    // where the picture hangs: 3 m away, 3 m wide, level
    CHECK(geti(&s, "distance_cm") == 300 && geti(&s, "width_cm") == 300);
    CHECK(geti(&s, "height_cm") == 0 && geti(&s, "tilt_deg") == 0 && geti(&s, "rotate_deg") == 0);
    CHECK(geti(&s, "curve") == 0);
    // rooms: XrShared's ROOM_ constants
    CHECK(geti(&s, "room_4_brightness") == ROOM_THEATER_BRIGHTNESS && geti(&s, "room_4_screen") == ROOM_THEATER_SCREEN);
    CHECK(geti(&s, "room_5_brightness") == ROOM_GRAND_CINEMA_BRIGHTNESS && geti(&s, "room_5_screen") == 100);
    CHECK(geti(&s, "room_6_brightness") == ROOM_SYNTHWAVE_BRIGHTNESS && geti(&s, "room_6_screen") == 100);
    CHECK(geti(&s, "room_4_glow") == 0 && geti(&s, "room_5_glow") == 0 && geti(&s, "room_6_glow") == 0);
    CHECK(geti(&s, "room_4_light") == ROOM_LIGHT_DEFAULT && geti(&s, "room_5_light") == 150 && geti(&s, "room_6_light") == 150);
    CHECK(settings_room_index(ENV_ID_HOME_THEATER) == 0 && settings_room_index(ENV_ID_SYNTHWAVE) == 2);
    CHECK(settings_room_index(ENV_ID_VOID) == -1 && settings_room_index(ENV_ID_PASSTHROUGH) == -1);
    CHECK(settings_room_resizable(ENV_ID_HOME_THEATER) && !settings_room_resizable(ENV_ID_GRAND_CINEMA));
    // derived stream values: Moonlight's bitrate curve
    CHECK(settings_bitrate_kbps(&s) == 80000);                       // 1440p90: owner's 80 Mbps (de55376)
    CHECK(settings_default_bitrate_kbps(2560, 1440, 60) == 80000);
    CHECK(settings_default_bitrate_kbps(2560, 1440, 120) != 80000);   // outside the owner's range: the curve
    // Native (lane refresh): above 90 at 1440p, the flat launcher's rule (twice the curve)
    CHECK(settings_default_bitrate_kbps(2560, 1440, 120) == 113000);
    CHECK(settings_default_bitrate_kbps(2560, 1440, 144) == 124000);
    // Native (lane aspect-ratio): other sizes at 60 fps and up: the 1440p figure by pixel count, 150 Mbps at most
    CHECK(settings_default_bitrate_kbps(1920, 1080, 60) == 45000);
    CHECK(settings_default_bitrate_kbps(3840, 2160, 60) == 150000);
    CHECK(settings_default_bitrate_kbps(1280, 720, 30) == 5000);
    CHECK(settings_default_bitrate_kbps(640, 360, 30) == 1000);
    int w, h;
    settings_resolution(&s, &w, &h);
    CHECK(w == 2560 && h == 1440);
    s.bitrate_kbps = 12345;
    CHECK(settings_bitrate_kbps(&s) == 12345);
    // every default is inside its own range and the table has what the README lists
    int n;
    const SettingDesc* t = settings_table(&n);
    CHECK(n >= 60);
    Settings d2;
    settings_defaults(&d2);
    for (int i = 0; i < n; i++) {
        if (t[i].type == SET_STR) continue;
        int v = settings_get(&d2, &t[i]);
        CHECK(v >= t[i].min && v <= t[i].max);
        CHECK(settings_is_default(&d2, &t[i]));
        CHECK(t[i].doc && t[i].doc[0]);
        for (int j = i + 1; j < n; j++) CHECK(strcmp(t[i].key, t[j].key) != 0);   // unique keys
        if (t[i].type == SET_ENUM) {
            CHECK(t[i].nnames == t[i].max + 1);
            for (int a = 0; a < t[i].nnames; a++)
                for (int b = a + 1; b < t[i].nnames; b++) CHECK(strcmp(t[i].names[a], t[i].names[b]) != 0);
        }
    }
    CHECK(settings_find("nope") == NULL && settings_find("vr.nope") == NULL);
    CHECK(settings_find("VR.POINTER") != NULL);
    settings_clamp(&d2);
    Settings d3;
    settings_defaults(&d3);
    CHECK(settings_equal(&d2, &d3));
}

static const char* const README_KEYS[] = {
    // VR Settings
    "pointer", "pointer_sleep", "show_ray", "controller_model", "head_aim",
    "head_aim_sensitivity", "head_aim_deadzone", "gamepad_toggle", "pad_grip", "rumble_mix", "rumble_intensity", "click_sound", "gaze",
    "notices", "click_steadiness", "scroll_speed", "lightgun", "lightgun_reload", "lightgun_recoil", "pad_gyro", "pad_gyro_ratchet", "head_look", "head_look_px_deg", "opentrack", "opentrack_host", "opentrack_port", "pointer_source", "head_dwell_ms", "mouse_mode", "mouse_speed", "gyro_mouse", "gyro_mouse_speed", "pad_trackpad", "pad_deadzone_left", "pad_deadzone_right", "pad_trigger_left", "pad_trigger_right", "pad_curve_left", "pad_curve_right", "pad_rumble_left", "pad_rumble_right", "mouse_switching", "steam_controller_pointer", "back_as_guide", "hand_tracking", "passthrough", "environment", "depth_source", "env_res",
    "picture_brightness", "picture_contrast", "picture_gamma", "picture_saturation",
    // VR Debugging
    "depth_rate", "depth_debug", "eye_swap", "file_log",
    // elsewhere
    "virtual_surround", "network_path",
    // stream
    "host", "app", "resolution", "fps", "bitrate_kbps", "codec",
    // the panel: Screen, Display, 3D, Room
    "distance_cm", "height_cm", "tilt_deg", "rotate_deg", "curve", "width_cm", "azimuth_deg",
    "head_locked", "sharpening", "supersampling", "stats", "stats_style", "glow", "glow_level", "screen_light", "cpu_all_cores",
    "separation", "convergence", "stereo_source", "sbs_full",
    "room_4_brightness", "room_4_glow", "room_4_light", "room_4_screen",
    "room_5_brightness", "room_5_glow", "room_5_light", "room_5_screen",
    "room_6_brightness", "room_6_glow", "room_6_light", "room_6_screen",
};

static void test_table_covers_readme(void) {
    for (size_t i = 0; i < sizeof README_KEYS / sizeof README_KEYS[0]; i++) {
        CHECK(settings_find(README_KEYS[i]) != NULL);
    }
}

static void make_nondefault(Settings* s, unsigned seed) {
    int n;
    const SettingDesc* t = settings_table(&n);
    srand(seed);
    for (int i = 0; i < n; i++) {
        const SettingDesc* d = &t[i];
        if (d->type == SET_STR) {
            char buf[40];
            snprintf(buf, sizeof buf, "value %d / \"q\" #h %u", i, seed);
            settings_set_str(s, d, buf);
        } else {
            int span = d->max - d->min + 1;
            int v = d->min + (span > 1 ? rand() % span : 0);
            settings_set(s, d, v);
        }
    }
    settings_clamp(s);
}

static void test_round_trip(void) {
    // every setting moved off its default, one at a time
    int n;
    const SettingDesc* t = settings_table(&n);
    for (int i = 0; i < n; i++) {
        Settings s, back;
        settings_defaults(&s);
        settings_defaults(&back);
        const SettingDesc* d = &t[i];
        if (d->type == SET_STR) {
            settings_set_str(&s, d, "other");
        } else {
            if (strncmp(d->key, "room_", 5) == 0 && strstr(d->key, "_screen") && !settings_room_resizable(atoi(d->key + 5))) {
                continue;   // a room that keeps its picture whole has no other size
            }
            if (strcmp(d->key, "aspect") == 0) {
                continue;   // native (lane aspect-ratio): a preset resolution's own; moved with a custom size (test_aspect_ratio)
            }
            // the first value after the default that survives the clamp (glow level moves by 5, bitrate starts at 500)
            int def = settings_get(&s, d);
            for (int v = def + 1; v <= d->max + 1; v++) {
                settings_set(&s, d, v > d->max ? d->min : v);
                settings_clamp(&s);
                if (!settings_is_default(&s, d)) break;
            }
        }
        settings_clamp(&s);
        CHECK(!settings_is_default(&s, d));
        char* text = settings_to_text(&s);
        CHECK(text != NULL);
        SettingsLoadInfo info;
        settings_from_text(&back, text, &info);
        CHECK(settings_equal(&s, &back));
        CHECK(info.applied == 1 && info.unknown == 0 && info.bad == 0 && info.clamped == 0);
        // exactly one active line, and it is this one
        int active = 0;
        for (const char* p = text; *p;) {
            const char* e = strchr(p, '\n');
            if (!e) e = p + strlen(p);
            if (e > p && *p != '#' && *p != '[') {
                active++;
                CHECK(strncmp(p, d->key, strlen(d->key)) == 0);
            }
            p = *e ? e + 1 : e;
        }
        CHECK(active == 1);
        free(text);
    }
    // a text as long as its setting holds comes back whole
    for (int i = 0; i < n; i++) {
        if (t[i].type != SET_STR) continue;
        Settings s, back;
        settings_defaults(&s);
        settings_defaults(&back);
        char* field = (char*)&s + t[i].offset;
        for (size_t k = 0; k + 1 < t[i].scap; k++) field[k] = (char)('a' + k % 26);
        char* text = settings_to_text(&s);
        settings_from_text(&back, text, NULL);
        CHECK(strcmp(settings_get_str(&back, &t[i]), field) == 0);
        free(text);
    }
    // random combinations through the text form
    for (unsigned seed = 1; seed <= 60; seed++) {
        Settings s, back;
        settings_defaults(&s);
        settings_defaults(&back);
        make_nondefault(&s, seed);
        char* text = settings_to_text(&s);
        settings_from_text(&back, text, NULL);
        CHECK(settings_equal(&s, &back));
        // saving what was loaded gives the same text
        char* again = settings_to_text(&back);
        CHECK(strcmp(text, again) == 0);
        free(text);
        free(again);
    }
}

static void test_defaults_commented_out(void) {
    Settings s;
    settings_defaults(&s);
    char* text = settings_to_text(&s);
    // every setting is present, and none is active
    int n;
    const SettingDesc* t = settings_table(&n);
    for (int i = 0; i < n; i++) {
        char needle[160];
        snprintf(needle, sizeof needle, "\n#%s = ", t[i].key);
        CHECK(strstr(text, needle) != NULL);
        snprintf(needle, sizeof needle, "\n%s = ", t[i].key);
        CHECK(strstr(text, needle) == NULL);
    }
    CHECK(strstr(text, "[stream]") && strstr(text, "[vr]") && strstr(text, "[debug]") && strstr(text, "[display]") &&
          strstr(text, "[3d]") && strstr(text, "[screen]") && strstr(text, "[rooms]"));
    // an old file whose commented lines hold last version's defaults: loading it gives the NEW defaults
    char* old = strdup(text);
    char* p = strstr(old, "#fps = 90");
    CHECK(p != NULL);
    if (p) memcpy(p, "#fps = 60", 9);
    p = strstr(old, "#head_aim_sensitivity = 8");
    if (p) memcpy(p, "#head_aim_sensitivity = 3", 25);
    Settings loaded;
    settings_defaults(&loaded);
    settings_from_text(&loaded, old, NULL);
    CHECK(settings_fps_value(&loaded) == 90 && loaded.head_aim_sensitivity == 8);
    // ...while an active line, even one equal to the default, is the user's
    Settings user;
    settings_defaults(&user);
    settings_from_text(&user, "[stream]\nfps = 60\n", NULL);
    CHECK(settings_fps_value(&user) == 60);
    free(old);
    free(text);
}

static void test_clamping(void) {
    Settings s;
    settings_defaults(&s);
    SettingsLoadInfo info;
    settings_from_text(&s,
        "[vr]\nhead_aim_sensitivity = 999\nhead_aim_deadzone = -5\npicture_gamma = 10\npicture_brightness = 51\n"
        "[debug]\ndepth_rate = 100\n"
        "[rooms]\nroom_5_screen = 40\nroom_4_screen = 10\nroom_6_brightness = 1000\n"
        "[display]\nglow_level = 53\n"
        "[stream]\nbitrate_kbps = 100\nresolution = 9\nfps = 4\n"
        "[3d]\nseparation = 99\nconvergence = 500\n"
        "[screen]\ndistance_cm = 1\nwidth_cm = 99999\n", &info);
    CHECK(s.head_aim_sensitivity == HEAD_AIM_SENSITIVITY_MAX);
    CHECK(s.head_aim_deadzone == HEAD_AIM_DEADZONE_MIN);
    CHECK(s.picture_gamma == PICTURE_GAMMA_MIN);
    CHECK(s.picture_brightness == PICTURE_BRIGHTNESS_MAX);
    CHECK(s.depth_rate == DEPTH_RATE_MAX);
    CHECK(s.room[1].screen == 100);                      // the Grand Cinema keeps its picture whole
    CHECK(s.room[0].screen == ROOM_SCREEN_MIN);          // the theater's lane starts at a quarter
    CHECK(s.room[2].brightness == ROOM_BRIGHTNESS_MAX);
    CHECK(s.glow_level == 55);                           // five percent steps
    CHECK(s.bitrate_kbps == 500);                        // 500..500000 where not 0
    CHECK(s.resolution == 4);                            // an enum index out of range is unreadable, the default stays
    CHECK(s.fps == 4);                                   // 4 is a valid index (120)
    CHECK(s.separation == COG_SEP_STEPS && s.convergence == 100);
    CHECK(s.screen_distance_cm == 20 && s.screen_width_cm == 800);
    CHECK(info.bad == 1);       // resolution = 9
    CHECK(info.clamped >= 10);
    // a struct filled with garbage comes out clamped
    Settings g;
    memset(&g, 0x7F, sizeof g);
    settings_clamp(&g);
    int n;
    const SettingDesc* t = settings_table(&n);
    for (int i = 0; i < n; i++) {
        if (t[i].type == SET_STR) { CHECK(strlen(settings_get_str(&g, &t[i])) < t[i].scap); continue; }
        int v = settings_get(&g, &t[i]);
        CHECK(v >= t[i].min && v <= t[i].max);
    }
    memset(&g, 0x80, sizeof g);   // large negatives
    settings_clamp(&g);
    for (int i = 0; i < n; i++) {
        if (t[i].type == SET_STR) continue;
        int v = settings_get(&g, &t[i]);
        CHECK(v >= t[i].min && v <= t[i].max);
    }
    // enum by name or by index, bool spellings
    Settings e;
    settings_defaults(&e);
    settings_from_text(&e, "[stream]\ncodec = HEVC\nresolution = 1920x1080\nvirtual_surround = Yes\n", NULL);
    CHECK(e.codec == 2 && strcmp(SETTINGS_RESOLUTIONS[e.resolution], "1920x1080") == 0);
    CHECK(e.virtual_surround == 1);
}

// Native (lane aspect-ratio): [stream] aspect, resolution and custom_width x custom_height
static void test_aspect_ratio(void) {
    Settings s;
    settings_defaults(&s);
    CHECK(s.aspect == SETTINGS_ASPECT_16_9 && strcmp(gets(&s, "stream.aspect"), "") != 0);
    CHECK(strcmp(SETTINGS_RESOLUTIONS[s.resolution], "2560x1440") == 0);
    CHECK(SETTINGS_RESOLUTION_COUNT == 26 && strcmp(SETTINGS_RESOLUTIONS[SETTINGS_RESOLUTION_CUSTOM], "custom") == 0);
    // the six 16:9 sizes keep their old places (a number in an older file is one of them)
    static const char* const OLD[] = { "640x360", "854x480", "1280x720", "1920x1080", "2560x1440", "3840x2160" };
    for (int i = 0; i < 6; i++) CHECK(strcmp(SETTINGS_RESOLUTIONS[i], OLD[i]) == 0);
    // every preset: its name is its size, its size finds it, and setting that size picks it and its aspect
    for (int i = 0; i < SETTINGS_RESOLUTION_CUSTOM; i++) {
        const SettingsResolution* r = &SETTINGS_RESOLUTION_PRESETS[i];
        char name[32];
        snprintf(name, sizeof name, "%dx%d", r->width, r->height);
        CHECK(strcmp(SETTINGS_RESOLUTIONS[i], name) == 0);
        CHECK(settings_resolution_find(r->width, r->height) == i);
        CHECK(settings_aspect_nearest(r->width, r->height) == r->aspect);
        Settings t;
        settings_defaults(&t);
        settings_set_resolution_size(&t, r->width, r->height);
        CHECK(t.resolution == i && t.aspect == r->aspect);
        int w = 0, h = 0;
        settings_resolution(&t, &w, &h);
        CHECK(w == r->width && h == r->height);
        // named by the height ("4K" for 3840x2160)
        char label[16];
        snprintf(label, sizeof label, "%dp", r->height);
        CHECK(strcmp(r->label, label) == 0 || (r->width == 3840 && r->height == 2160 && strcmp(r->label, "4K") == 0));
    }
    // each aspect's list, smallest first, with the owner's sizes
    int list[32];
    CHECK(settings_aspect_presets(SETTINGS_ASPECT_4_3, list, 32) == 6);
    CHECK(settings_aspect_presets(SETTINGS_ASPECT_16_9, list, 32) == 6);
    CHECK(settings_aspect_presets(SETTINGS_ASPECT_16_10, list, 32) == 6);
    CHECK(settings_aspect_presets(SETTINGS_ASPECT_21_9, list, 32) == 4);
    CHECK(SETTINGS_RESOLUTION_PRESETS[list[1]].width == 3440 && SETTINGS_RESOLUTION_PRESETS[list[1]].height == 1440);
    CHECK(settings_aspect_presets(SETTINGS_ASPECT_32_9, list, 32) == 3);
    CHECK(SETTINGS_RESOLUTION_PRESETS[list[2]].width == 7680 && SETTINGS_RESOLUTION_PRESETS[list[2]].height == 2160);
    for (int a = 0; a < SETTINGS_ASPECT_COUNT; a++) {
        int n = settings_aspect_presets(a, list, 32);
        for (int i = 1; i < n; i++) CHECK(SETTINGS_RESOLUTION_PRESETS[list[i]].height > SETTINGS_RESOLUTION_PRESETS[list[i - 1]].height);
    }

    // a size that is no preset is custom, in the aspect it was typed under, and goes through the file
    settings_defaults(&s);
    settings_set_aspect(&s, SETTINGS_ASPECT_21_9, 0);
    settings_set_resolution_size(&s, 3000, 1300);
    CHECK(s.resolution == SETTINGS_RESOLUTION_CUSTOM && s.aspect == SETTINGS_ASPECT_21_9);
    int w, h;
    settings_resolution(&s, &w, &h);
    CHECK(w == 3000 && h == 1300);
    char* text = settings_to_text(&s);
    CHECK(strstr(text, "\nresolution = custom\n") != NULL);
    CHECK(strstr(text, "\ncustom_width = 3000\n") != NULL && strstr(text, "\ncustom_height = 1300\n") != NULL);
    CHECK(strstr(text, "\naspect = 21:9\n") != NULL);
    Settings back;
    settings_defaults(&back);
    SettingsLoadInfo info;
    settings_from_text(&back, text, &info);
    settings_clamp(&back);
    CHECK(info.bad == 0 && info.unknown == 0);
    CHECK(settings_equal(&s, &back));
    free(text);
    // a preset goes through the file by its name, the aspect with it
    settings_defaults(&s);
    settings_set_resolution_size(&s, 3440, 1440);
    CHECK(s.aspect == SETTINGS_ASPECT_21_9 && strcmp(SETTINGS_RESOLUTIONS[s.resolution], "3440x1440") == 0);
    text = settings_to_text(&s);
    CHECK(strstr(text, "\nresolution = 3440x1440\n") != NULL && strstr(text, "\naspect = 21:9\n") != NULL);
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    settings_clamp(&back);
    CHECK(settings_equal(&s, &back));
    free(text);

    // older files: the owner's 3440x1440 is Ultrawide 1440p; any other size is custom in the nearest aspect;
    // a number is one of the six old sizes and nothing past them
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\nresolution = 3440x1440\n", &info);
    settings_clamp(&s);
    CHECK(info.bad == 0 && s.aspect == SETTINGS_ASPECT_21_9 && strcmp(SETTINGS_RESOLUTIONS[s.resolution], "3440x1440") == 0);
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\nresolution = 3000X1300\n", &info);
    settings_clamp(&s);
    CHECK(info.bad == 0 && s.resolution == SETTINGS_RESOLUTION_CUSTOM && s.aspect == SETTINGS_ASPECT_21_9);
    CHECK(s.custom_width == 3000 && s.custom_height == 1300);
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\nresolution = 3\n", &info);
    CHECK(info.bad == 0 && strcmp(SETTINGS_RESOLUTIONS[s.resolution], "1920x1080") == 0);
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\nresolution = 7\nresolution = 100x100\nresolution = 9000x1000\n", &info);
    CHECK(info.bad == 3 && s.resolution == 4);
    // a custom size that is a preset reads as the preset; a preset's aspect is its own, whatever the file says
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\naspect = 4:3\nresolution = custom\ncustom_width = 1920\ncustom_height = 1200\n", &info);
    settings_clamp(&s);
    CHECK(strcmp(SETTINGS_RESOLUTIONS[s.resolution], "1920x1200") == 0 && s.aspect == SETTINGS_ASPECT_16_10);
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\naspect = 32:9\nresolution = 1920x1080\n", &info);
    settings_clamp(&s);
    CHECK(s.aspect == SETTINGS_ASPECT_16_9);
    // the default custom size is 2560x1440 (when a file says custom and nothing more)
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\nresolution = custom\n", &info);
    settings_resolution(&s, &w, &h);
    CHECK(w == 2560 && h == 1440);

    // a new aspect takes its size nearest the height now; the lower of two as near
    settings_defaults(&s);   // 2560x1440
    settings_set_aspect(&s, SETTINGS_ASPECT_21_9, 0);
    settings_resolution(&s, &w, &h);
    CHECK(w == 3440 && h == 1440);
    settings_set_aspect(&s, SETTINGS_ASPECT_32_9, 0);
    settings_resolution(&s, &w, &h);
    CHECK(w == 5120 && h == 1440);
    settings_set_resolution_size(&s, 1920, 1080);
    settings_set_aspect(&s, SETTINGS_ASPECT_4_3, 0);   // 960 and 1200 are as near 1080
    settings_resolution(&s, &w, &h);
    CHECK(w == 1280 && h == 960);
    // with H.264 the 32:9 1440p (5120 wide) is passed over for the nearest it can stream
    settings_defaults(&s);
    settings_set_aspect(&s, SETTINGS_ASPECT_32_9, 1);
    settings_resolution(&s, &w, &h);
    CHECK(w == 3840 && h == 1080);
    // the aspect in force already: a custom size stays
    settings_set_aspect(&s, SETTINGS_ASPECT_21_9, 0);
    settings_set_resolution_size(&s, 3000, 1300);
    settings_set_aspect(&s, SETTINGS_ASPECT_21_9, 0);
    CHECK(s.resolution == SETTINGS_RESOLUTION_CUSTOM && s.custom_width == 3000);
    settings_set_aspect(&s, 99, 0);
    CHECK(s.aspect == SETTINGS_ASPECT_21_9);

    // what is greyed out: wider than 4096 with H.264, past the decoder's 8192 with anything
    CHECK(settings_resolution_limit(4096, 2160, 1) == SETTINGS_SIZE_OK);
    CHECK(settings_resolution_limit(3840, 2400, 1) == SETTINGS_SIZE_OK);
    CHECK(settings_resolution_limit(5120, 1440, 1) == SETTINGS_SIZE_H264_WIDTH);
    CHECK(settings_resolution_limit(5120, 2160, 0) == SETTINGS_SIZE_OK);
    CHECK(settings_resolution_limit(7680, 2160, 0) == SETTINGS_SIZE_OK);
    CHECK(settings_resolution_limit(7680, 2160, 1) == SETTINGS_SIZE_H264_WIDTH);
    CHECK(settings_resolution_limit(8200, 1000, 0) == SETTINGS_SIZE_DECODER);
    CHECK(settings_resolution_limit(2000, 8200, 1) == SETTINGS_SIZE_DECODER);
    int greyH264 = 0, greyAny = 0;
    for (int i = 0; i < SETTINGS_RESOLUTION_CUSTOM; i++) {
        greyH264 += settings_resolution_limit(SETTINGS_RESOLUTION_PRESETS[i].width, SETTINGS_RESOLUTION_PRESETS[i].height, 1) != 0;
        greyAny += settings_resolution_limit(SETTINGS_RESOLUTION_PRESETS[i].width, SETTINGS_RESOLUTION_PRESETS[i].height, 0) != 0;
    }
    CHECK(greyH264 == 3 && greyAny == 0);   // 5120x2160, 5120x1440, 7680x2160

    // the default bitrate: the owner's 80 Mbps at 1440p, by pixel count for the rest, never under Moonlight's
    // curve, 150 Mbps at most; below 60 fps the curve as it was
    CHECK(settings_default_bitrate_kbps(2560, 1440, 90) == 80000);
    CHECK(settings_default_bitrate_kbps(3440, 1440, 90) == 107500);
    CHECK(settings_default_bitrate_kbps(2560, 1080, 60) == 60000);
    CHECK(settings_default_bitrate_kbps(1920, 1200, 90) == 50000);
    CHECK(settings_default_bitrate_kbps(1600, 1200, 72) == 41500);
    CHECK(settings_default_bitrate_kbps(5120, 1440, 90) == 150000);
    CHECK(settings_default_bitrate_kbps(7680, 2160, 144) == 150000);
    CHECK(settings_default_bitrate_kbps(3440, 1440, 120) == 150000);   // 113 Mbps x 1.34, held to 150
    CHECK(settings_default_bitrate_kbps(2560, 1080, 120) == 85000);    // 113 Mbps x 0.75, to 500 kbps
    CHECK(settings_default_bitrate_kbps(640, 360, 60) == 5000);
    CHECK(settings_default_bitrate_kbps(640, 480, 30) == 1000);        // 30 fps: the curve
    for (int i = 0; i < SETTINGS_RESOLUTION_CUSTOM; i++) {
        const SettingsResolution* r = &SETTINGS_RESOLUTION_PRESETS[i];
        int k = settings_default_bitrate_kbps(r->width, r->height, 90);
        CHECK(k % 500 == 0 && k >= 500 && k <= 150000);
    }
    settings_defaults(&s);
    settings_set_resolution_size(&s, 3440, 1440);
    CHECK(settings_bitrate_kbps(&s) == 107500);

#ifdef MLXR_LAUNCHER_QML
    // the flat launcher's own table (launcher/qml/XrSettingsView.qml): the same sizes, names and aspects in the
    // same order, and the same aspects
    FILE* f = fopen(MLXR_LAUNCHER_QML, "r");
    CHECK(f != NULL);
    if (f) {
        static const char* const ASPECTS[] = { "4:3", "16:9", "16:10", "21:9", "32:9" };
        char line[512];
        int n = 0, na = 0;
        while (fgets(line, sizeof line, f)) {
            char a[16], l[16], key[16];
            int qw = 0, qh = 0;
            if (sscanf(line, " { aspect: \"%15[^\"]\", text: qsTr(\"%15[^\"]\"), w: %d, h: %d }", a, l, &qw, &qh) == 4) {
                CHECK(n < SETTINGS_RESOLUTION_CUSTOM);
                if (n < SETTINGS_RESOLUTION_CUSTOM) {
                    const SettingsResolution* r = &SETTINGS_RESOLUTION_PRESETS[n];
                    CHECK(qw == r->width && qh == r->height && strcmp(l, r->label) == 0);
                    CHECK(strcmp(a, ASPECTS[r->aspect]) == 0);
                }
                n++;
            } else if (sscanf(line, " { key: \"%15[^\"]\", text:", key) == 1) {
                CHECK(na < SETTINGS_ASPECT_COUNT && strcmp(key, ASPECTS[na < SETTINGS_ASPECT_COUNT ? na : 0]) == 0);
                const SettingDesc* d = settings_find("stream.aspect");
                CHECK(d && na < d->nnames && strcmp(d->names[na], key) == 0);
                na++;
            }
        }
        fclose(f);
        CHECK(n == SETTINGS_RESOLUTION_CUSTOM);
        CHECK(na == SETTINGS_ASPECT_COUNT);
    }
#endif
}

// Keys removed because nothing read them: an old config.ini that still has
// them loads, the rest of the file applies, and they are not written again
// The config.ini bitrate follows the flat launcher's 500 Mbps ceiling (it stopped at 150)
static void test_bitrate_ceiling(void) {
    Settings s;
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\nbitrate_kbps = 300000\n", NULL);
    CHECK(s.bitrate_kbps == 300000 && settings_bitrate_kbps(&s) == 300000);
    settings_from_text(&s, "[stream]\nbitrate_kbps = 500000\n", NULL);
    CHECK(settings_bitrate_kbps(&s) == 500000);
    SettingsLoadInfo info;
    settings_from_text(&s, "[stream]\nbitrate_kbps = 900000\n", &info);
    CHECK(s.bitrate_kbps == 500000 && info.clamped == 1);
    settings_from_text(&s, "[stream]\nbitrate_kbps = 100\n", NULL);
    CHECK(s.bitrate_kbps == 500);
    // the default curve is untouched
    CHECK(settings_default_bitrate_kbps(2560, 1440, 144) == 124000);
    CHECK(MLXR_BITRATE_MAX_KBPS == 500000);
}

static void test_removed_keys(void) {
    // Native (lane wave6-i18n): language is back as [ui] language (the headset UI's); the old
    // [stream] one still reads as unknown
    static const char* const GONE[] = { "auto_desktop", "check_updates", "vr_mode", "doff_grace", "audio_config", "frame_pacing" };
    for (size_t i = 0; i < sizeof GONE / sizeof GONE[0]; i++) {
        CHECK(settings_find(GONE[i]) == NULL);
    }
    CHECK(settings_find("stream.language") == NULL && settings_find("ui.language") != NULL);
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    settings_from_text(&s,
        "[stream]\nauto_desktop = true\ncheck_updates = false\nlanguage = fr\nfps = 72\naudio_config = 5.1\nframe_pacing = smoothness\n"
        "[vr]\nvr_mode = false\ndoff_grace = false\nshow_ray = false\n", &info);
    CHECK(info.unknown == 7 && info.bad == 0);
    CHECK(info.applied == 2 && settings_fps_value(&s) == 72 && s.show_ray == 0);
    char* text = settings_to_text(&s);
    CHECK(text != NULL);
    for (size_t i = 0; text && i < sizeof GONE / sizeof GONE[0]; i++) {
        CHECK(strstr(text, GONE[i]) == NULL);
    }
    free(text);
}

static void test_notices(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    settings_from_text(&s, "[vr]\nnotices = important\n", &info);
    CHECK(s.notices == NOTICES_IMPORTANT && info.applied == 1 && info.bad == 0);
    settings_from_text(&s, "[vr]\nnotices = Off\n", &info);
    CHECK(s.notices == NOTICES_OFF);
    settings_from_text(&s, "[vr]\nnotices = 0\n", &info);
    CHECK(s.notices == NOTICES_ALL);
    settings_from_text(&s, "[vr]\nnotices = loud\n", &info);   // not a value: the last good one stays
    CHECK(s.notices == NOTICES_ALL && info.bad == 1);
    s.notices = NOTICES_IMPORTANT;
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nnotices = important\n") != NULL);
    free(text);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#notices = all\n") != NULL);
    free(text);
    // the Picture tab's row reads it
    SessionToggles t;
    session_from_settings(&s, &t);
    s.notices = NOTICES_OFF;
    CHECK(settings_option_cell(&s, &t, COG_OPTION_NOTICES) == NOTICES_OFF);
}

// Show controllers is a kind: off, frame, gun, custom. Files from before it was a switch say true
// and false (or 0 and 1) and keep their meaning: the Frame's controllers, or none. Lane fix-polish
// took the generic controller out: its name and its old number 2 read as the Frame's, and the old
// numbers of gun (3) and custom (4) keep their meaning
static void test_controller_model(void) {
    static const struct { const char* text; int want; } OK[] = {
        { "off", CONTROLLER_MODEL_OFF }, { "frame", CONTROLLER_MODEL_FRAME }, { "generic", CONTROLLER_MODEL_FRAME },
        { "Generic", CONTROLLER_MODEL_FRAME },
        { "gun", CONTROLLER_MODEL_GUN }, { "custom", CONTROLLER_MODEL_CUSTOM }, { "Gun", CONTROLLER_MODEL_GUN },
        { "0", CONTROLLER_MODEL_OFF }, { "1", CONTROLLER_MODEL_FRAME }, { "2", CONTROLLER_MODEL_FRAME },
        { "3", CONTROLLER_MODEL_GUN }, { "4", CONTROLLER_MODEL_CUSTOM },
        { "true", CONTROLLER_MODEL_FRAME }, { "false", CONTROLLER_MODEL_OFF }, { "on", CONTROLLER_MODEL_FRAME },
    };
    for (size_t i = 0; i < sizeof OK / sizeof OK[0]; i++) {
        Settings s;
        SettingsLoadInfo info;
        char text[64];
        settings_defaults(&s);
        s.controller_model = CONTROLLER_MODEL_GUN;   // so a value that does not apply is seen
        snprintf(text, sizeof text, "[vr]\ncontroller_model = %s\n", OK[i].text);
        settings_from_text(&s, text, &info);
        CHECK(s.controller_model == OK[i].want && info.applied == 1 && info.bad == 0);
    }
    // Not a kind: the last good one stays, and it is counted
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    s.controller_model = CONTROLLER_MODEL_GUN;
    settings_from_text(&s, "[vr]\ncontroller_model = 5\n", &info);
    CHECK(s.controller_model == CONTROLLER_MODEL_GUN && info.bad == 1);
    settings_from_text(&s, "[vr]\ncontroller_model = knife\n", &info);
    CHECK(s.controller_model == CONTROLLER_MODEL_GUN && info.bad == 1);
    settings_from_text(&s, "[vr]\ncontroller_model = -1\n", &info);
    CHECK(s.controller_model == CONTROLLER_MODEL_GUN && info.bad == 1);
    // "generic" is never written back, and the names the file lists have no generic
    settings_from_text(&s, "[vr]\ncontroller_model = generic\n", &info);
    char* back = settings_to_text(&s);
    CHECK(back != NULL && strstr(back, "\ncontroller_model = frame\n") != NULL && strstr(back, "generic |") == NULL
          && strstr(back, "[off | frame | gun | custom]") != NULL);
    free(back);
    // Written by name, the default commented out
    s.controller_model = CONTROLLER_MODEL_CUSTOM;
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\ncontroller_model = custom\n") != NULL);
    free(text);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#controller_model = off\n") != NULL);
    free(text);
    // The Controls tab's row: a cell for each kind but custom, which marks none of them
    SessionToggles t;
    session_from_settings(&s, &t);
    for (int k = CONTROLLER_MODEL_OFF; k < CONTROLLER_MODEL_COUNT; k++) {
        s.controller_model = k;
        CHECK(settings_option_cell(&s, &t, COG_OPTION_CONTROLLERS) == k);
    }
    CHECK(COG_CONTROLLERS_CELLS == CONTROLLER_MODEL_CUSTOM);
}

// The cog opens on the tab it was last left on: [display] cog_tab, the tab
// names the file always had (the seven tabs of 1.3.4 are cogTabFromFile's), screen to start with
static void test_cog_tab(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_SCREEN);
    settings_from_text(&s, "[display]\ncog_tab = display\n", &info);
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_PICTURE && info.applied == 1 && info.bad == 0);
    settings_from_text(&s, "[display]\ncog_tab = 3d\n", &info);
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_3D);
    settings_from_text(&s, "[display]\ncog_tab = picture\n", &info);
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_PICTURE && s.cog_tab == 3 && info.bad == 0);
    settings_from_text(&s, "[display]\ncog_tab = about\n", &info);
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_ABOUT);
    // native (lane a11y-tab): the Accessibility tab, kept by name like the others
    settings_from_text(&s, "[display]\ncog_tab = accessibility\n", &info);
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_ACCESS && info.bad == 0);
    {
        char* t = settings_to_text(&s);
        CHECK(t != NULL && strstr(t, "\ncog_tab = accessibility\n") != NULL);
        free(t);
    }
    settings_from_text(&s, "[display]\ncog_tab = 1\n", &info);   // an index works too
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_PICTURE);
    settings_from_text(&s, "[display]\ncog_tab = sound\n", &info);   // not a tab: the last good one stays
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_PICTURE && info.bad == 1);
    settings_from_text(&s, "[display]\ncog_tab = 9\n", &info);
    CHECK(cogTabFromFile(s.cog_tab) == COG_TAB_PICTURE && info.bad == 1);
    s.cog_tab = cogTabToFile(COG_TAB_3D);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\ncog_tab = 3d\n") != NULL);
    free(text);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#cog_tab = screen\n") != NULL);
    free(text);
}

// Native (PLAN 4.3): the 3D source and full-size SBS, through the file and
// back, with the names, an index, a bad value and the panel's view
static void test_stereo_source(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.stereo_source == STEREO_SOURCE_DEPTH && s.sbs_full == 0);
    CHECK(settings_find("3d.stereo_source") != NULL && settings_find("3d.sbs_full") != NULL);
    settings_from_text(&s, "[3d]\nstereo_source = sbs\nsbs_full = true\n", &info);
    CHECK(s.stereo_source == STEREO_SOURCE_SBS && s.sbs_full == 1 && info.applied == 2 && info.bad == 0);
    settings_from_text(&s, "[3d]\nstereo_source = Top-Bottom\n", &info);
    CHECK(s.stereo_source == STEREO_SOURCE_TB);
    settings_from_text(&s, "[3d]\nstereo_source = 1\n", &info);   // an index works too
    CHECK(s.stereo_source == STEREO_SOURCE_SBS);
    settings_from_text(&s, "[3d]\nstereo_source = anaglyph\n", &info);   // not a source: the last good one stays
    CHECK(s.stereo_source == STEREO_SOURCE_SBS && info.bad == 1);
    s.stereo_source = STEREO_SOURCE_TB;
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nstereo_source = top-bottom\n") != NULL);
    CHECK(text != NULL && strstr(text, "\nsbs_full = true\n") != NULL);
    Settings back;
    settings_defaults(&back);
    if (text != NULL) settings_from_text(&back, text, &info);
    CHECK(back.stereo_source == STEREO_SOURCE_TB && back.sbs_full == 1 && settings_equal(&s, &back));
    free(text);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#stereo_source = depth\n") != NULL);
    CHECK(text != NULL && strstr(text, "\n#sbs_full = false\n") != NULL);
    free(text);
    // the panel's view: the PC's pair needs no depth model, so the 3D rows
    // and the bar's button are there with the model off
    s.depth_source = 1;   // off
    UiView v;
    ui_view_init(&v, &s);
    CHECK(!v.stereo_ok && !v.bar_show_stereo && v.stereo_source == STEREO_SOURCE_DEPTH);
    s.stereo_source = STEREO_SOURCE_SBS;
    ui_view_init(&v, &s);
    CHECK(v.stereo_ok && v.bar_show_stereo && v.stereo_source == STEREO_SOURCE_SBS);
}

// Native (ncnn): ZipDepth Full (zipdepth) is the default depth model. A file that never chose one
// (1.3.2 wrote "#depth_source = zipdepth", commented out) takes it; a saved zipdepth stays, and is
// written commented out (as is the default), so it follows the program's default
static void test_depth_source_default(void) {
    Settings s;
    settings_defaults(&s);
    CHECK(s.depth_source == DEPTH_SOURCE_FULL);
    CHECK(settings_separation_units(&s) == 6);   // ZipDepth's own
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#depth_source = zipdepth\n") != NULL);
    free(text);
    Settings old;
    settings_defaults(&old);
    settings_from_text(&old, "[vr]\n#depth_source = zipdepth\n", NULL);
    CHECK(old.depth_source == DEPTH_SOURCE_FULL);
    Settings full;
    settings_defaults(&full);
    SettingsLoadInfo info;
    settings_from_text(&full, "[vr]\ndepth_source = zipdepth\n", &info);
    CHECK(full.depth_source == DEPTH_SOURCE_FULL && info.bad == 0);
    text = settings_to_text(&full);
    CHECK(text != NULL && strstr(text, "\n#depth_source = zipdepth\n") != NULL);
    Settings back;
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.depth_source == DEPTH_SOURCE_FULL);
    free(text);
    // a non-default source is written active
    Settings other;
    settings_defaults(&other);
    other.depth_source = 1;   // off
    text = settings_to_text(&other);
    CHECK(text != NULL && strstr(text, "\ndepth_source = off\n") != NULL);
    free(text);
    // ZipDepth Light: written active under its own name, read back
    Settings light;
    settings_defaults(&light);
    light.depth_source = DEPTH_SOURCE_LIGHT;
    CHECK(settings_separation_units(&light) == 6);   // ZipDepth's own, Light too
    text = settings_to_text(&light);
    CHECK(text != NULL && strstr(text, "\ndepth_source = zipdepth-light\n") != NULL);
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    CHECK(back.depth_source == DEPTH_SOURCE_LIGHT && info.bad == 0);
    free(text);
    // EdgePad: the same, and its number is not 1.4.0's 8 (zipdepth-int8, below)
    Settings edge;
    settings_defaults(&edge);
    edge.depth_source = DEPTH_SOURCE_EDGEPAD;
    CHECK(settings_separation_units(&edge) == 6);
    text = settings_to_text(&edge);
    CHECK(text != NULL && strstr(text, "\ndepth_source = edgepad\n") != NULL);
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    CHECK(back.depth_source == DEPTH_SOURCE_EDGEPAD && info.bad == 0);
    free(text);
    // a model this version does not know (as edgepad is to 1.5.0) leaves the default
    settings_defaults(&back);
    settings_from_text(&back, "[vr]\ndepth_source = some-later-model\n", &info);
    CHECK(back.depth_source == DEPTH_SOURCE_DEFAULT && info.bad == 1);
    // legacy 1.3.x / 1.4.0 values migrate cleanly without error or index shift: 1.4.0's
    // ZipDepth Light (zipdepth-int8) is ZipDepth Light, MiDaS is ZipDepth Full
    Settings mig;
    settings_defaults(&mig);
    settings_from_text(&mig, "[vr]\ndepth_source = zipdepth-int8\n", &info);
    CHECK(mig.depth_source == DEPTH_SOURCE_LIGHT && info.bad == 0);
    text = settings_to_text(&mig);
    CHECK(text != NULL && strstr(text, "\ndepth_source = zipdepth-light\n") != NULL);
    free(text);
    settings_defaults(&mig);
    settings_from_text(&mig, "[vr]\ndepth_source = ZipDepth-Int8\n", &info);
    CHECK(mig.depth_source == DEPTH_SOURCE_LIGHT && info.bad == 0);
    settings_defaults(&mig);
    settings_from_text(&mig, "[vr]\ndepth_source = midas\n", &info);
    CHECK(mig.depth_source == DEPTH_SOURCE_FULL && info.bad == 0);
    settings_defaults(&mig);
    settings_from_text(&mig, "[vr]\ndepth_source = 1\n", &info);   // old midas -> zipdepth
    CHECK(mig.depth_source == DEPTH_SOURCE_FULL && info.bad == 0);
    settings_defaults(&mig);
    settings_from_text(&mig, "[vr]\ndepth_source = 2\n", &info);   // old off -> off
    CHECK(mig.depth_source == 1 && info.bad == 0);
    settings_defaults(&mig);
    settings_from_text(&mig, "[vr]\ndepth_source = 8\n", &info);   // old zipdepth-int8 -> zipdepth-light
    CHECK(mig.depth_source == DEPTH_SOURCE_LIGHT && info.bad == 0);
    settings_defaults(&mig);
    settings_from_text(&mig, "[vr]\ndepth_source = 7\n", &info);   // old shifttest -> shifttest
    CHECK(mig.depth_source == 6 && info.bad == 0);
}

// Native (lane wave2-bind-wire): Click steadiness and the stick's wheel speed
static void test_click_and_scroll(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.click_steadiness == CLICK_STEADY_NORMAL && s.scroll_speed == SCROLL_SPEED_DEFAULT);
    settings_from_text(&s, "[vr]\nclick_steadiness = steady\nscroll_speed = 250\n", &info);
    CHECK(s.click_steadiness == CLICK_STEADY_STEADY && s.scroll_speed == 250 && info.bad == 0);
    settings_from_text(&s, "[vr]\nclick_steadiness = Off\n", &info);
    CHECK(s.click_steadiness == CLICK_STEADY_OFF);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nclick_steadiness = off\n") != NULL);
    CHECK(text != NULL && strstr(text, "\nscroll_speed = 250\n") != NULL);
    free(text);
    SessionToggles t;
    session_from_settings(&s, &t);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_CLICK_STEADY) == CLICK_STEADY_OFF);
    s.click_steadiness = CLICK_STEADY_STEADY;
    CHECK(settings_option_cell(&s, &t, COG_OPTION_CLICK_STEADY) == CLICK_STEADY_STEADY);
}

// Native (lane wave3-cards): the first-run controls card's once-only mark and the pad card's mode
static void test_cards_settings(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.first_run_shown == 0 && s.pad_card == PADCARD_AUTO);
    memset(&info, 0, sizeof info);
    settings_from_text(&s, "[vr]\nfirst_run_shown = yes\npad_card = OFF\n", &info);
    CHECK(s.first_run_shown == 1 && s.pad_card == PADCARD_OFF && info.bad == 0);
    settings_from_text(&s, "[vr]\npad_card = 1\n", &info);
    CHECK(s.pad_card == PADCARD_ON);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nfirst_run_shown = true\n") != NULL && strstr(text, "\npad_card = on\n") != NULL);
    free(text);
    // a file that says false brings the card back on the next stream
    settings_from_text(&s, "[vr]\nfirst_run_shown = false\n", &info);
    CHECK(s.first_run_shown == 0);
    memset(&info, 0, sizeof info);
    settings_from_text(&s, "[vr]\npad_card = sometimes\n", &info);
    CHECK(s.pad_card == PADCARD_ON && info.bad == 1);
}

// Native (lane wave2-lightgun-gyro): the lightgun policy and the gamepad's gyro
static void test_lightgun_and_gyro(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    // defaults: the lightgun follows the Gun model with recoil and no reload; no gyro, always on
    CHECK(s.lightgun == LIGHTGUN_AUTO && s.lightgun_reload == 0 && s.lightgun_recoil == 1);
    CHECK(s.pad_gyro == PAD_GYRO_OFF && s.pad_gyro_ratchet == PAD_GYRO_RATCHET_ALWAYS);
    settings_from_text(&s, "[vr]\nlightgun = On\nlightgun_reload = true\nlightgun_recoil = false\n"
                           "pad_gyro = head\npad_gyro_ratchet = stick_touch\n", &info);
    CHECK(s.lightgun == LIGHTGUN_ON && s.lightgun_reload == 1 && s.lightgun_recoil == 0 && info.bad == 0);
    CHECK(s.pad_gyro == PAD_GYRO_HEAD && s.pad_gyro_ratchet == PAD_GYRO_RATCHET_STICK_TOUCH);
    settings_from_text(&s, "[vr]\nlightgun = off\npad_gyro = controller\npad_gyro_ratchet = always\n", &info);
    CHECK(s.lightgun == LIGHTGUN_OFF && s.pad_gyro == PAD_GYRO_CONTROLLER && s.pad_gyro_ratchet == PAD_GYRO_RATCHET_ALWAYS);
    // indices read too, and a word that is not a value leaves the last good one
    settings_from_text(&s, "[vr]\nlightgun = 1\npad_gyro = 2\n", &info);
    CHECK(s.lightgun == LIGHTGUN_ON && s.pad_gyro == PAD_GYRO_HEAD);
    settings_from_text(&s, "[vr]\nlightgun = sometimes\npad_gyro = wrist\n", &info);
    CHECK(s.lightgun == LIGHTGUN_ON && s.pad_gyro == PAD_GYRO_HEAD && info.bad == 2);
    // they are written by name, and not at all while they are at their defaults
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nlightgun = on\n") != NULL);
    CHECK(text != NULL && strstr(text, "\npad_gyro = head\n") != NULL);
    CHECK(text != NULL && strstr(text, "\n#pad_gyro_ratchet = always\n") != NULL);
    free(text);
    // the Frame pad advertises nothing by default: the opt-in is off in a fresh file
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#pad_gyro = off\n") != NULL);
    CHECK(text != NULL && strstr(text, "\n#lightgun = auto\n") != NULL);
    free(text);
}

// Native (lane wave4-headinput, PLAN 4.4): head-look
static void test_head_look(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.head_look == 0 && s.head_look_px_deg == HEAD_AIM_SENSITIVITY_DEFAULT);
    settings_from_text(&s, "[vr]\nhead_look = on\nhead_look_px_deg = 12\n", &info);
    CHECK(s.head_look == 1 && s.head_look_px_deg == 12 && info.bad == 0);
    settings_from_text(&s, "[vr]\nhead_look_px_deg = 500\n", &info);
    CHECK(s.head_look_px_deg == HEAD_AIM_SENSITIVITY_MAX);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nhead_look = true\n") != NULL);
    free(text);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#head_look = false\n") != NULL);
    CHECK(text != NULL && strstr(text, "\n#head_look_px_deg = 8\n") != NULL);
    free(text);
}

// Native (lane wave4-headinput, PLAN 4.5): the head pose to opentrack
static void test_opentrack(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.opentrack == 0 && s.opentrack_host[0] == 0 && s.opentrack_port == 4242);
    settings_from_text(&s, "[vr]\nopentrack = true\nopentrack_host = gaming-pc.local\nopentrack_port = 5555\n", &info);
    CHECK(s.opentrack == 1 && strcmp(s.opentrack_host, "gaming-pc.local") == 0 && s.opentrack_port == 5555 && info.bad == 0);
    settings_from_text(&s, "[vr]\nopentrack_port = 0\n", &info);
    CHECK(s.opentrack_port >= 1 && s.opentrack_port <= 65535);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nopentrack = true\n") != NULL);
    CHECK(text != NULL && strstr(text, "\nopentrack_host = gaming-pc.local\n") != NULL);
    free(text);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#opentrack = false\n") != NULL);
    CHECK(text != NULL && strstr(text, "\n#opentrack_port = 4242\n") != NULL);
    free(text);
}

// Native (lane wave4-headinput, PLAN 6.5): head Point mode
static void test_pointer_source(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER && s.head_dwell_ms == 0);
    settings_from_text(&s, "[vr]\npointer_source = head\nhead_dwell_ms = 800\n", &info);
    CHECK(s.pointer_source == POINTER_SOURCE_HEAD && s.head_dwell_ms == 800 && info.bad == 0);
    settings_from_text(&s, "[vr]\npointer_source = gaze\n", &info);
    CHECK(s.pointer_source == POINTER_SOURCE_GAZE);
    settings_from_text(&s, "[vr]\npointer_source = nose\n", &info);
    CHECK(s.pointer_source == POINTER_SOURCE_GAZE && info.bad == 1);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\npointer_source = gaze\n") != NULL);
    CHECK(text != NULL && strstr(text, "\nhead_dwell_ms = 800\n") != NULL);
    free(text);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#pointer_source = controller\n") != NULL);
    CHECK(text != NULL && strstr(text, "\n#head_dwell_ms = 0\n") != NULL);
    free(text);
}

// Native (lane headinput-finish): head Point mode and its dwell are an accessibility choice and never
// turn on by themselves. Only the two keys themselves turn them on: the defaults, a config.ini
// without them, every other setting moved off its default (many times over, as the round trip does),
// an unreadable value and the launcher's numbers all leave the pointer on the controllers and the
// dwell off, and settings_clamp never makes them.
// Native (lane a11y-2): the head and eye pointer's dot size, percent: 100 by default, held to 50..300,
// through config.ini
static void test_assist_dot_size(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.assist_dot_size == 100);
    const SettingDesc* d = settings_find("assist_dot_size");
    CHECK(d != NULL && settings_is_default(&s, d));
    settings_from_text(&s, "[vr]\nassist_dot_size = 175\n", &info);
    CHECK(s.assist_dot_size == 175);
    settings_from_text(&s, "[vr]\nassist_dot_size = 900\n", &info);
    CHECK(s.assist_dot_size == 300);
    settings_from_text(&s, "[vr]\nassist_dot_size = 10\n", &info);
    CHECK(s.assist_dot_size == 50);
    s.assist_dot_size = 225;
    char* text = settings_to_text(&s);
    Settings back;
    settings_defaults(&back);
    settings_from_text(&back, text ? text : "", &info);
    CHECK(back.assist_dot_size == 225);
    free(text);
}

// Native (lane radial-dwell): the dwell's style, simple unless the file says radial
static void test_assist_dwell_style(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.assist_dwell_style == DWELL_STYLE_SIMPLE);
    const SettingDesc* d = settings_find("assist_dwell_style");
    CHECK(d != NULL && settings_is_default(&s, d));
    settings_from_text(&s, "[vr]\nassist_dwell_style = radial\n", &info);
    CHECK(s.assist_dwell_style == DWELL_STYLE_RADIAL);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "assist_dwell_style = radial") != NULL);
    free(text);
    settings_from_text(&s, "[vr]\nassist_dwell_style = simple\n", &info);
    CHECK(s.assist_dwell_style == DWELL_STYLE_SIMPLE);
    // nothing else in the file turns it on: every other key at its most
    settings_from_text(&s, "[vr]\npointer_source = head\nhead_dwell_ms = 600\nassist_dot_size = 300\n"
                           "assist_headset_button = true\n", &info);
    CHECK(s.assist_dwell_style == DWELL_STYLE_SIMPLE);
}

static void test_head_point_never_by_itself(void) {
    Settings s;
    SettingsLoadInfo info;
    const SettingDesc* src = settings_find("pointer_source");
    const SettingDesc* dwell = settings_find("head_dwell_ms");
    CHECK(src != NULL && dwell != NULL);
    if (src == NULL || dwell == NULL) {
        return;
    }
    settings_defaults(&s);
    CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER && s.head_dwell_ms == 0);
    CHECK(settings_is_default(&s, src) && settings_is_default(&s, dwell));
    // an empty file, and one with everything but the two
    settings_from_text(&s, "", &info);
    CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER && s.head_dwell_ms == 0);
    settings_from_text(&s, "[vr]\ngaze = true\nhead_aim = true\nhead_look = true\nmouse_mode = relative\n"
                           "hand_tracking = true\npointer = false\nlightgun = on\n", &info);
    CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER && s.head_dwell_ms == 0);
    // every other setting moved at random, many times: the two stay as they were
    int n;
    const SettingDesc* t = settings_table(&n);
    for (unsigned seed = 1; seed <= 64; seed++) {
        settings_defaults(&s);
        srand(seed);
        for (int i = 0; i < n; i++) {
            const SettingDesc* d = &t[i];
            if (d == src || d == dwell) {
                continue;
            }
            if (d->type == SET_STR) {
                settings_set_str(&s, d, "head"); // every text setting says "head"
            }
            else {
                int span = d->max - d->min + 1;
                settings_set(&s, d, d->min + (span > 1 ? rand() % span : 0));
            }
        }
        settings_clamp(&s);
        CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER && s.head_dwell_ms == 0);
        // and through the file and back
        char* text = settings_to_text(&s);
        Settings back;
        settings_defaults(&back);
        settings_from_text(&back, text ? text : "", &info);
        CHECK(back.pointer_source == POINTER_SOURCE_CONTROLLER && back.head_dwell_ms == 0);
        CHECK(text != NULL && strstr(text, "\n#pointer_source = controller\n") != NULL
              && strstr(text, "\n#head_dwell_ms = 0\n") != NULL);
        free(text);
    }
    // a value that cannot be read leaves the default
    settings_defaults(&s);
    settings_from_text(&s, "[vr]\npointer_source = nose\nhead_dwell_ms = soon\n", &info);
    CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER && s.head_dwell_ms == 0 && info.bad == 2);
    // the dwell's number alone does nothing to the pointer
    settings_from_text(&s, "[vr]\nhead_dwell_ms = 800\n", &info);
    CHECK(s.pointer_source == POINTER_SOURCE_CONTROLLER);
}

// Native (lane headinput-finish, PLAN 4b.10): mouse_mode and back_as_guide
static void test_mouse_mode_back_as_guide(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.mouse_mode == MOUSE_MODE_ABSOLUTE && s.back_as_guide == 0);
    settings_from_text(&s, "[vr]\nmouse_mode = relative\nback_as_guide = true\n", &info);
    CHECK(s.mouse_mode == MOUSE_MODE_RELATIVE && s.back_as_guide == 1 && info.bad == 0);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nmouse_mode = relative\n") != NULL);
    CHECK(text != NULL && strstr(text, "\nback_as_guide = true\n") != NULL);
    free(text);
    settings_from_text(&s, "[vr]\nmouse_mode = sideways\n", &info);
    CHECK(s.mouse_mode == MOUSE_MODE_RELATIVE && info.bad == 1);
    settings_from_text(&s, "[vr]\nmouse_mode = absolute\nback_as_guide = false\n", &info);
    CHECK(s.mouse_mode == MOUSE_MODE_ABSOLUTE && s.back_as_guide == 0);
    settings_defaults(&s);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#mouse_mode = absolute\n") != NULL);
    CHECK(text != NULL && strstr(text, "\n#back_as_guide = false\n") != NULL);
    free(text);
}

// Native (1.6.0): each controller's own tuning
static void test_pad_tune(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.pad_deadzone_left == -1 && s.pad_deadzone_right == -1 && s.pad_trigger_left == 0 && s.pad_trigger_right == 0);
    CHECK(s.pad_curve_left == 0 && s.pad_curve_right == 0 && s.pad_rumble_left == 100 && s.pad_rumble_right == 100);
    settings_from_text(&s, "[vr]\npad_deadzone_left = 12\npad_deadzone_right = 0\npad_trigger_right = 40\n"
                       "pad_curve_left = precise\npad_curve_right = fast\npad_rumble_left = 25\n", &info);
    CHECK(info.bad == 0 && s.pad_deadzone_left == 12 && s.pad_deadzone_right == 0 && s.pad_trigger_right == 40);
    CHECK(s.pad_curve_left == 1 && s.pad_curve_right == 2 && s.pad_rumble_left == 25 && s.pad_rumble_right == 100);
    settings_from_text(&s, "[vr]\npad_deadzone_left = 99\npad_deadzone_right = -9\npad_trigger_left = 100\npad_rumble_left = -5\n", &info);
    CHECK(s.pad_deadzone_left == 30 && s.pad_deadzone_right == -1 && s.pad_trigger_left == 90 && s.pad_rumble_left == 0);
}

// Native (1.6.0): the controller's turn as the mouse
static void test_gyro_mouse(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.gyro_mouse == 0 && s.gyro_mouse_speed == 100);
    settings_from_text(&s, "[vr]\ngyro_mouse = trigger\ngyro_mouse_speed = 5\n", &info);
    CHECK(s.gyro_mouse == 2 && s.gyro_mouse_speed == 10 && info.bad == 0);
    settings_from_text(&s, "[vr]\ngyro_mouse = on\ngyro_mouse_speed = 1000\n", &info);
    CHECK(s.gyro_mouse == 1 && s.gyro_mouse_speed == 400);
}

// Native (lane mouse-160)
static void test_reverse_scroll(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.reverse_scroll_mouse == 0 && s.reverse_scroll_sticks == 0 && s.swap_mouse_buttons == 0);
    settings_from_text(&s, "[vr]\nreverse_scroll_mouse = true\n", &info);
    CHECK(s.reverse_scroll_mouse == 1 && s.reverse_scroll_sticks == 0 && info.bad == 0 && info.unknown == 0);
    settings_from_text(&s, "[vr]\nreverse_scroll_sticks = true\n", &info);
    CHECK(s.reverse_scroll_sticks == 1 && info.bad == 0 && info.unknown == 0 && s.swap_mouse_buttons == 0);
    settings_from_text(&s, "[vr]\nswap_mouse_buttons = true\n", &info);
    CHECK(s.swap_mouse_buttons == 1 && info.bad == 0 && info.unknown == 0);
}

// Native (1.6.0): the mouse's speed
static void test_pad_trackpad(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_from_text(&s, "", &info);
    CHECK(s.pad_trackpad == 0);
    settings_from_text(&s, "[vr]\npad_trackpad = mouse\n", &info);
    CHECK(s.pad_trackpad == 1 && info.bad == 0);
    settings_from_text(&s, "[vr]\npad_trackpad = gamepad\n", &info);
    CHECK(s.pad_trackpad == 0 && info.bad == 0);
}

static void test_mouse_speed(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.mouse_speed == 100);
    settings_from_text(&s, "[vr]\nmouse_speed = 250\n", &info);
    CHECK(s.mouse_speed == 250 && info.bad == 0);
    settings_from_text(&s, "[vr]\nmouse_speed = 5\n", &info);
    CHECK(s.mouse_speed == 25);
    settings_from_text(&s, "[vr]\nmouse_speed = 900\n", &info);
    CHECK(s.mouse_speed == 400);
}

static void test_network_path(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    settings_from_text(&s, "[stream]\nnetwork_path = adapter\n", &info);
    CHECK(s.network_path == 2);
    settings_from_text(&s, "[stream]\nnetwork_path = Home\n", &info);
    CHECK(s.network_path == 1);
    settings_from_text(&s, "[stream]\nnetwork_path = USB\n", &info);   // Native (lane wave4c-usb)
    CHECK(s.network_path == 3);
    settings_from_text(&s, "[stream]\nnetwork_path = home\n", &info);
    CHECK(s.network_path == 1);
    settings_from_text(&s, "[stream]\nnetwork_path = ethernet\n", &info);   // not a value: the last good one stays
    CHECK(s.network_path == 1 && info.bad == 1);
    settings_defaults(&s);
    CHECK(s.network_path == 0);
    s.network_path = 2;
    char* text = settings_to_text(&s);
    CHECK(text && strstr(text, "network_path = adapter"));
    free(text);
    s.network_path = 3;
    text = settings_to_text(&s);
    CHECK(text && strstr(text, "network_path = usb"));
    free(text);
}

static void test_session_limits(void) {
    // Native (lane wave3-session): the headset-off and idle disconnects
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.doff_disconnect == 60 && s.idle_disconnect == 0);   // a minute, and no idle limit
    CHECK(settings_find("stream.doff_disconnect") != NULL && settings_find("idle_disconnect") != NULL);
    settings_from_text(&s, "[stream]\ndoff_disconnect = 0\nidle_disconnect = 30\n", &info);
    CHECK(s.doff_disconnect == 0 && s.idle_disconnect == 30 && info.applied == 2 && info.bad == 0);
    settings_from_text(&s, "[stream]\ndoff_disconnect = 999999\nidle_disconnect = -4\n", &info);   // held to the range
    CHECK(s.doff_disconnect == 3600 && s.idle_disconnect == 0);
    settings_from_text(&s, "[stream]\ndoff_disconnect = soon\n", &info);   // not a number: the last good one stays
    CHECK(s.doff_disconnect == 3600 && info.bad == 1);
    settings_defaults(&s);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#doff_disconnect = 60\n") != NULL && strstr(text, "\n#idle_disconnect = 0\n") != NULL);
    free(text);
    s.doff_disconnect = 15;
    s.idle_disconnect = 45;
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\ndoff_disconnect = 15\n") != NULL && strstr(text, "\nidle_disconnect = 45\n") != NULL);
    free(text);
}

static void test_path_bitrates(void) {
    // Native (lane wave4b-abr): one start bitrate per network path, 0 = the launcher's
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.bitrate_wifi == 0 && s.bitrate_adapter == 0 && s.bitrate_wired == 0 && s.bitrate_usb == 0);
    CHECK(settings_find("stream.bitrate_wifi") != NULL && settings_find("bitrate_adapter") != NULL);
    CHECK(settings_find("bitrate_wired") != NULL && settings_find("bitrate_usb") != NULL);
    settings_from_text(&s, "[stream]\nbitrate_wifi = 60000\nbitrate_adapter = 150000\nbitrate_wired = 250000\nbitrate_usb = 500000\n", &info);
    CHECK(s.bitrate_wifi == 60000 && s.bitrate_adapter == 150000 && s.bitrate_wired == 250000 && s.bitrate_usb == 500000);
    CHECK(info.applied == 4 && info.bad == 0);
    int ov[4];
    settings_abr_overrides(&s, ov);
    CHECK(ov[0] == 60000 && ov[1] == 150000 && ov[2] == 250000 && ov[3] == 500000);   // xr_abr.h's order
    settings_from_text(&s, "[stream]\nbitrate_wifi = 99999999\nbitrate_usb = -3\nbitrate_adapter = 120\n", &info);   // held to the range
    CHECK(s.bitrate_wifi == MLXR_BITRATE_MAX_KBPS && s.bitrate_usb == 0 && s.bitrate_adapter == 500);
    settings_from_text(&s, "[stream]\nbitrate_wired = fast\n", &info);   // not a number: the last good one stays
    CHECK(s.bitrate_wired == 250000 && info.bad == 1);
    settings_defaults(&s);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#bitrate_wifi = 0\n") != NULL && strstr(text, "\n#bitrate_usb = 0\n") != NULL);
    free(text);
    s.bitrate_wifi = 60000;
    s.bitrate_wired = 300000;
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nbitrate_wifi = 60000\n") != NULL && strstr(text, "\nbitrate_wired = 300000\n") != NULL);
    free(text);
}

// Native (lane wave1-burst): [stream] rfi_idr_ms, the cap on the client's own IDR frame requests
static void test_rfi_idr_ms(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.rfi_idr_ms == 500);
    CHECK(settings_find("stream.rfi_idr_ms") != NULL && settings_find("rfi_idr_ms") != NULL);
    settings_from_text(&s, "[stream]\nrfi_idr_ms = 0\n", &info);   // 0: no cap
    CHECK(s.rfi_idr_ms == 0 && info.applied == 1 && info.bad == 0);
    settings_from_text(&s, "[stream]\nrfi_idr_ms = 90000\n", &info);   // held to the range
    CHECK(s.rfi_idr_ms == 5000);
    settings_from_text(&s, "[stream]\nrfi_idr_ms = -1\n", &info);
    CHECK(s.rfi_idr_ms == 0);
    settings_defaults(&s);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#rfi_idr_ms = 500\n") != NULL);
    free(text);
    s.rfi_idr_ms = 1000;
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nrfi_idr_ms = 1000\n") != NULL);
    free(text);
}

// Native (lane wave1-failover): [stream] failover (off by default) and failover_burst_ms
static void test_failover(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.failover == 0 && s.failover_burst_ms == 3000);
    CHECK(settings_find("stream.failover") != NULL && settings_find("failover_burst_ms") != NULL);
    settings_from_text(&s, "[stream]\nfailover = on\nfailover_burst_ms = 5000\n", &info);
    CHECK(s.failover == 1 && s.failover_burst_ms == 5000 && info.applied == 2 && info.bad == 0);
    settings_from_text(&s, "[stream]\nfailover = OFF\n", &info);
    CHECK(s.failover == 0);
    settings_from_text(&s, "[stream]\nfailover = maybe\n", &info);   // not a value: the last good one stays
    CHECK(s.failover == 0 && info.bad == 1);
    settings_from_text(&s, "[stream]\nfailover_burst_ms = 50\n", &info);   // held to 500..9000
    CHECK(s.failover_burst_ms == 500);
    settings_from_text(&s, "[stream]\nfailover_burst_ms = 60000\n", &info);
    CHECK(s.failover_burst_ms == 9000);
    settings_defaults(&s);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#failover = off\n") != NULL && strstr(text, "\n#failover_burst_ms = 3000\n") != NULL);
    free(text);
    s.failover = 1;
    s.failover_burst_ms = 2000;
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nfailover = on\n") != NULL && strstr(text, "\nfailover_burst_ms = 2000\n") != NULL);
    free(text);
}

static void test_tolerant(void) {
    Settings s;
    settings_defaults(&s);
    SettingsLoadInfo info;
    const char* junk =
        "\xEF\xBB\xBF# a BOM and then a file written by hand\r\n"
        "[Stream]\r\n"
        "HOST =  192.168.1.10  \r\n"
        "app=\"Desktop\"\r\n"
        "; a semicolon comment\r\n"
        "[nonsense]\r\n"
        "foo = 1\r\n"
        "[vr]\r\n"
        "this line has no equals sign\r\n"
        "bar = 2\r\n"
        "pointer_sleep = maybe\r\n"          // not a bool
        "head_aim_sensitivity = 7.5\r\n"     // not an int
        "head_aim = true\r\n"
        "= no key\r\n"
        "[unterminated\r\n"
        "hand_tracking = 1\r\n"
        "gamepad_toggle = sticks\r\n"
        "pad_grip = stick_clicks\r\n"
        "rumble_mix = split\r\n"
        "rumble_intensity = 250\r\n"
        "head_locked = true\r\n"             // belongs to [display], in the wrong section: still read
        "\x01\x02\x03 binary = 7\r\n";
    settings_from_text(&s, junk, &info);
    CHECK(strcmp(s.host, "192.168.1.10") == 0);
    CHECK(strcmp(s.app, "Desktop") == 0);
    CHECK(s.head_aim == 1 && s.hand_tracking == 1 && s.gamepad_toggle == PAD_SHORTCUT_STICKS);
    CHECK(s.head_locked == 1);
    CHECK(s.pad_grip == PAD_GRIP_STICK_CLICKS);
    CHECK(s.rumble_mix == PAD_RUMBLE_MIX_SPLIT && s.rumble_intensity == 100);   // 250 clamps to 100
    CHECK(s.pointer_sleep == 1 && s.head_aim_sensitivity == 8);   // unreadable values leave the default
    CHECK(info.unknown >= 3);
    CHECK(info.bad >= 4);
    // nothing but noise
    Settings n2;
    settings_defaults(&n2);
    Settings ref;
    settings_defaults(&ref);
    settings_from_text(&n2, "", NULL);
    CHECK(settings_equal(&n2, &ref));
    settings_from_text(&n2, NULL, NULL);
    CHECK(settings_equal(&n2, &ref));
    char noise[2000];
    srand(7);
    for (int i = 0; i < (int)sizeof noise - 1; i++) noise[i] = (char)(rand() % 255 + 1);
    noise[sizeof noise - 1] = 0;
    settings_from_text(&n2, noise, &info);
    int cnt;
    const SettingDesc* t = settings_table(&cnt);
    for (int i = 0; i < cnt; i++) {   // whatever happened, the struct is valid
        if (t[i].type == SET_STR) CHECK(strlen(settings_get_str(&n2, &t[i])) < t[i].scap);
        else CHECK(settings_get(&n2, &t[i]) >= t[i].min && settings_get(&n2, &t[i]) <= t[i].max);
    }
    // a very long line, a long string value, a value with control characters
    char* longline = malloc(5000);
    memset(longline, 'a', 4999);
    longline[4999] = 0;
    char* text = malloc(6000);
    snprintf(text, 6000, "[stream]\nhost = %s\napp = tab\there\nfps = 72\n", longline);
    Settings l;
    settings_defaults(&l);
    settings_from_text(&l, text, NULL);
    CHECK(strlen(l.host) < UI_STR_MAX);
    CHECK(strchr(l.app, '\t') == NULL);
    free(longline);
    free(text);
    // later lines win; strings keep '#' inside values
    Settings d;
    settings_defaults(&d);
    settings_from_text(&d, "[stream]\nfps = 30\nfps = 120\nhost = my#pc\n", NULL);
    CHECK(settings_fps_value(&d) == 120 && strcmp(d.host, "my#pc") == 0);
    // Native (lane refresh): 144 is a choice, nothing above it
    settings_from_text(&d, "[stream]\nfps = 144\n", NULL);
    CHECK(settings_fps_value(&d) == 144);
}

static void test_files(void) {
    char tmpl[] = "/tmp/mlxr-ui-test-XXXXXX";
    char* dir = mkdtemp(tmpl);
    CHECK(dir != NULL);
    if (!dir) return;
    char path[512], sub[512];
    // MLXR_CONFIG_DIR picks the directory
    snprintf(sub, sizeof sub, "%s/a/b", dir);
    setenv("MLXR_CONFIG_DIR", sub, 1);
    char buf[600];
    CHECK(strcmp(settings_default_path(buf, sizeof buf), strcat(strcpy(path, sub), "/config.ini")) == 0);
    Settings s, back;
    settings_defaults(&s);
    settings_defaults(&back);
    SettingsLoadInfo info;
    CHECK(settings_load(&back, NULL, &info) == 1);    // no file yet: defaults stay
    CHECK(settings_equal(&s, &back));
    make_nondefault(&s, 99);
    CHECK(settings_save(&s, NULL) == 0);              // creates a/b
    struct stat st;
    CHECK(stat(path, &st) == 0 && st.st_size > 2000);
    char tmpfile[600];
    snprintf(tmpfile, sizeof tmpfile, "%s.tmp", path);
    CHECK(stat(tmpfile, &st) != 0);                   // renamed into place, nothing left behind
    CHECK(settings_load(&back, NULL, &info) == 0);
    CHECK(settings_equal(&s, &back));
    // saving over an existing file
    s.stats = !s.stats;
    CHECK(settings_save(&s, path) == 0);
    settings_defaults(&back);
    CHECK(settings_load(&back, path, NULL) == 0 && settings_equal(&s, &back));
    // HOME is the fallback
    unsetenv("MLXR_CONFIG_DIR");
    setenv("HOME", "/home/someone", 1);
    CHECK(strcmp(settings_default_path(buf, sizeof buf), "/home/someone/.config/moonlight-xr/config.ini") == 0);
    // unwritable
    CHECK(settings_save(&s, "/proc/nope/config.ini") < 0);
    CHECK(settings_load(&back, "/nonexistent/dir/config.ini", NULL) == 1);
    // cleanup
    unlink(path);
    snprintf(tmpfile, sizeof tmpfile, "%s/a/b", dir);
    rmdir(tmpfile);
    snprintf(tmpfile, sizeof tmpfile, "%s/a", dir);
    rmdir(tmpfile);
    rmdir(dir);
}

static void test_sliders(void) {
    Settings s;
    settings_defaults(&s);
    for (int row = 0; row < COG_SCREEN_TRACK_ROWS; row++) {
        for (int i = 0; i <= 10; i++) {
            float t = (float)i / 10.0f;
            settings_set_screen_slider(&s, row, t);
            float back = settings_screen_slider(&s, row);
            CHECK(back >= 0.0f && back <= 1.0f);
            // within a stored unit of where it was put, except across the level snap
            if (!((row == COG_SLIDER_TILT || row == COG_SLIDER_ROTATE) && i == 5)) CHECK_NEAR(back, t, 0.02);
        }
    }
    // level snaps: a touch off the middle of tilt or rotate is exactly level
    settings_set_screen_slider(&s, COG_SLIDER_TILT, 0.5f + 0.01f);
    CHECK(s.screen_tilt_deg == 0);
    settings_set_screen_slider(&s, COG_SLIDER_ROTATE, 0.5f - 0.02f);
    CHECK(s.screen_rotate_deg == 0);
    settings_set_screen_slider(&s, COG_SLIDER_TILT, 0.5f + 0.1f);
    CHECK(s.screen_tilt_deg == 8);
    // ends map to the upstream ranges
    settings_set_screen_slider(&s, COG_SLIDER_DISTANCE, 0.0f);
    CHECK(s.screen_distance_cm == 20);
    settings_set_screen_slider(&s, COG_SLIDER_DISTANCE, 1.0f);
    CHECK(s.screen_distance_cm == 800);
    settings_set_screen_slider(&s, COG_SLIDER_SIZE, 0.0f);
    CHECK(s.screen_width_cm == 80);
    settings_set_screen_slider(&s, COG_SLIDER_HEIGHT, 1.0f);
    CHECK(s.screen_height_cm == 200);
    settings_set_screen_slider(&s, 99, 0.5f);   // not a row: nothing happens
    settings_reset_screen(&s);
    CHECK(s.screen_distance_cm == 300 && s.screen_width_cm == 300 && s.screen_tilt_deg == 0);
    s.separation = 9;
    s.convergence = 70;
    settings_reset_3d(&s);
    CHECK(s.separation == -1 && s.convergence == -1);
    s.picture_gamma = 150;
    settings_reset_picture(&s);
    CHECK(s.picture_gamma == 100 && settings_picture_value(&s, PICTURE_GAMMA) == 100);
    CHECK(settings_picture_ptr(&s, 7) == NULL);

    // the options' cells from the settings and the session
    settings_defaults(&s);
    SessionToggles t;
    session_from_settings(&s, &t);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_SHARPEN) == 1);   // native: normal
    CHECK(settings_option_cell(&s, &t, COG_OPTION_SUPERSAMPLE) == 1);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_STATS) == 0);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_GAMEPAD) == 0);   // every session starts as the pointer
    CHECK(settings_option_cell(&s, &t, COG_OPTION_RAY) == 2);   // native: ray with its dot
    {
        // native: the ray row's three cells, none / dot / ray
        int ray = -1, dot = -1;
        settings_pointer_from_cell(0, &ray, &dot);
        CHECK(ray == 0 && dot == 0);
        settings_pointer_from_cell(1, &ray, &dot);
        CHECK(ray == 0 && dot == 1);
        settings_pointer_from_cell(2, &ray, &dot);
        CHECK(ray == 1 && dot == 1);
        for (int c = 0; c < 3; c++) {
            settings_pointer_from_cell(c, &ray, &dot);
            CHECK(settings_pointer_cell(ray, dot) == c);
        }
        CHECK(settings_pointer_cell(1, 0) == 2);
        t.ray = 0;
        CHECK(settings_option_cell(&s, &t, COG_OPTION_RAY) == 1);
        s.pointer_dot = 0;
        CHECK(settings_option_cell(&s, &t, COG_OPTION_RAY) == 0);
        s.pointer_dot = 1;
        t.ray = 1;
    }
    CHECK(settings_option_cell(&s, &t, COG_OPTION_AMBILIGHT) == 0 && settings_option_cell(&s, &t, COG_OPTION_ROOM_LIGHT) == 1);
    CHECK(settings_option_cell(&s, &t, 99) == -1);
    t.pad_mode = 1;
    CHECK(settings_option_cell(&s, &t, COG_OPTION_GAMEPAD) == 1);
    CHECK(t.stereo_on == 1);   // the 3D on by default, as upstream
    s.depth_source = 1;   // off
    session_from_settings(&s, &t);
    CHECK(t.stereo_on == 0);
}

// The Frame's left menu button is its View button: no hint or toast says "menu"
// for the gamepad-mode chord
static void test_shortcut_wording(void) {
    const char* hint = ui_str(UIS_SHORTCUT_MENU_GRIP);
    const char* back = ui_str(UIS_TOAST_BACK_MENU_GRIP);
    CHECK(strcmp(hint, "Shortcut: left View + grip") == 0);
    CHECK(strstr(back, "left View") != NULL && strstr(back, "left grip") != NULL);
    CHECK(strstr(hint, "menu") == NULL && strstr(back, "menu") == NULL);
}

// The two input rows say what they do: Mode is pointer or gamepad, Show
// controllers is whether the models are drawn (the old "Controllers" and
// "Controller model" sat side by side and read as the same thing)
static void test_input_row_wording(void) {
    CHECK(strcmp(ui_str(UIS_ROW_MODE), "Mode") == 0);
    CHECK(strcmp(ui_str(UIS_ROW_SHOW_CONTROLLERS), "Show controllers") == 0);
    CHECK(strcmp(ui_str(UIS_POINTER), "Pointer") == 0 && strcmp(ui_str(UIS_GAMEPAD), "Gamepad") == 0);
    CHECK(strcmp(ui_str(UIS_ROW_MODE), ui_str(UIS_ROW_SHOW_CONTROLLERS)) != 0);
    CHECK(strstr(ui_str(UIS_ROW_MODE), "Controller") == NULL);
}

// Native (lane wave3-hud): the Stats overlay's style, and `stats = hud` as stats on in that style
static void test_stats_style(void) {
    Settings s;
    settings_defaults(&s);
    CHECK(s.stats == 0 && s.stats_style == 0);
    CHECK(geti(&s, "stats_style") == 0);
    settings_from_text(&s, "[display]\nstats = hud\n", NULL);
    CHECK(s.stats == 1 && s.stats_style == 1);
    settings_from_text(&s, "[display]\nstats = lite\n", NULL);
    CHECK(s.stats == 1 && s.stats_style == 2);
    settings_from_text(&s, "[display]\nstats = full\n", NULL);
    CHECK(s.stats == 1 && s.stats_style == 0);
    // the plain forms are as they were
    settings_from_text(&s, "[display]\nstats = false\nstats_style = hud\n", NULL);
    CHECK(s.stats == 0 && s.stats_style == 1);
    settings_from_text(&s, "[display]\nstats = true\n", NULL);
    CHECK(s.stats == 1 && s.stats_style == 1);   // the style stays as it was set
    settings_from_text(&s, "[display]\nstats_style = lite\n", NULL);
    CHECK(s.stats_style == 2);
    SettingsLoadInfo info;
    settings_from_text(&s, "[display]\nstats_style = nonsense\n", &info);
    CHECK(info.bad == 1 && s.stats_style == 2);
    // `hud` means nothing to the other on/off keys
    settings_from_text(&s, "[display]\nglow = hud\n", &info);
    CHECK(info.bad == 1);
    // the file keeps both and reads them back
    s.stats = 1;
    s.stats_style = 1;
    char* text = settings_to_text(&s);
    Settings back;
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.stats == 1 && back.stats_style == 1);
    CHECK(strstr(text, "\nstats_style = hud\n") != NULL);
    free(text);
    // the cog's Stats row (1.3.4) shows Off, or the style
    SessionToggles t;
    session_from_settings(&s, &t);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_STATS) == 1 + s.stats_style && s.stats_style == 1);
    // native (lane stats-view): the graphs, where the stats go and the side of the wrist. 1.5.0 has no "graphs":
    // it counts it bad, as "nonsense" above, and keeps Full; the two new keys it does not know it passes over
    settings_defaults(&s);
    CHECK(s.stats_position == 0 && s.stats_wrist_side == 0);
    settings_from_text(&s, "[display]\nstats = graphs\nstats_position = both\nstats_wrist_side = inside\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0);
    CHECK(s.stats == 1 && s.stats_style == 3 && s.stats_position == 3 && s.stats_wrist_side == 1);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_STATS) == 4 && settings_option_cell(&s, &t, COG_OPTION_STATS_POS) == 3);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.stats_style == 3 && back.stats_position == 3 && back.stats_wrist_side == 1);
    CHECK(strstr(text, "\nstats_style = graphs\n") != NULL && strstr(text, "\nstats_position = both\n") != NULL);
    free(text);
    settings_from_text(&s, "[display]\nstats_position = belt\n", &info);
    CHECK(info.bad == 1 && s.stats_position == 3);
    static const char* const WHERE[] = { "front", "left", "right", "both", "wrist" };   // (wrist is written back as left)
    for (int i = 0; i < 5; i++) {
        char line[64];
        snprintf(line, sizeof line, "[display]\nstats_position = %s\n", WHERE[i]);
        settings_from_text(&s, line, &info);
        CHECK(info.bad == 0 && s.stats_position == (i < 4 ? i : 1));
        text = settings_to_text(&s);
        snprintf(line, sizeof line, "stats_position = %s\n", WHERE[i < 4 ? i : 1]);
        CHECK(strstr(text, line) != NULL);
        free(text);
    }
    // native (lane diag-160): the streams kept, on unless switched off
    settings_defaults(&s);
    CHECK(s.session_history == 1);
    settings_from_text(&s, "[display]\nsession_history = false\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.session_history == 0);
    text = settings_to_text(&s);
    CHECK(strstr(text, "\nsession_history = false\n") != NULL);
    free(text);
    // native (lane deck-160): the PC Keys sheet's place
    settings_defaults(&s);
    CHECK(s.pc_keys_position == 0 && settings_option_cell(&s, &t, COG_OPTION_PC_KEYS_POS) == 0);
    settings_from_text(&s, "[vr]\npc_keys_position = wrist\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.pc_keys_position == 1);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_PC_KEYS_POS) == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.pc_keys_position == 1 && strstr(text, "\npc_keys_position = wrist\n") != NULL);
    free(text);
    settings_from_text(&s, "[vr]\npc_keys_position = belt\n", &info);
    CHECK(info.bad == 1 && s.pc_keys_position == 1);
    // native (lane motionaim-160): motion aim, off, and its speed
    settings_defaults(&s);
    CHECK(s.motion_aim == 0 && s.motion_aim_speed == 100 && settings_option_cell(&s, &t, COG_OPTION_MOTION_AIM) == 0);
    settings_from_text(&s, "[vr]\nmotion_aim = true\nmotion_aim_speed = 250\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.motion_aim == 1 && s.motion_aim_speed == 250);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_MOTION_AIM) == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.motion_aim == 1 && back.motion_aim_speed == 250);
    free(text);
    // native (lane pckeys-160): left open, and the other wrist
    CHECK(s.pc_keys_wrist == 0);
    settings_from_text(&s, "[vr]\npc_keys_position = floating\npc_keys_wrist = right\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.pc_keys_position == 2 && s.pc_keys_wrist == 1);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_PC_KEYS_POS) == 2);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.pc_keys_position == 2 && back.pc_keys_wrist == 1);
    free(text);
    // native (lane hosttext-160): how accented letters reach the PC, as text until chosen
    settings_defaults(&s);
    CHECK(s.accent_keys == 0);
    settings_from_text(&s, "[vr]\naccent_keys = compose\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.accent_keys == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.accent_keys == 1 && strstr(text, "\naccent_keys = compose\n") != NULL);
    free(text);
    settings_from_text(&s, "[vr]\naccent_keys = dead\n", &info);
    CHECK(info.bad == 1);
    // native (1.6.0): the keyboards' letters as text, off until chosen
    settings_defaults(&s);
    CHECK(s.type_text == 0);
    settings_from_text(&s, "[vr]\ntype_text = true\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.type_text == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.type_text == 1);
    free(text);
    // native (lane steamkb-160): what types to the PC, the headset's keyboard
    settings_defaults(&s);
    CHECK(s.keyboard == 0 && settings_option_cell(&s, &t, COG_OPTION_KEYBOARD) == 0);
    settings_from_text(&s, "[vr]\nkeyboard = steam\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.keyboard == 1 && settings_option_cell(&s, &t, COG_OPTION_KEYBOARD) == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.keyboard == 1);
    free(text);
    settings_from_text(&s, "[vr]\nkeyboard = full_keyboard\n", &info);
    CHECK(info.bad == 0 && s.keyboard == 2 && settings_option_cell(&s, &t, COG_OPTION_KEYBOARD) == 2);
    settings_from_text(&s, "[vr]\nkeyboard = piano\n", &info);
    CHECK(info.bad == 1 && s.keyboard == 2);
    // native (lane detect-160): the SBS 3D notice, off to begin with
    settings_defaults(&s);
    CHECK(!s.pair_notice);
    settings_from_text(&s, "[3d]\npair_notice = true\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.pair_notice == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.pair_notice == 1);
    free(text);
    // and Picture shape: as sent, one it knows by its name, and one it does not left as sent
    settings_defaults(&s);
    CHECK(s.screen_shape == PICTURE_SHAPE_SENT);
    settings_from_text(&s, "[screen]\nshape = 16:10\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.screen_shape == PICTURE_SHAPE_16_10);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.screen_shape == PICTURE_SHAPE_16_10);
    free(text);
    settings_defaults(&s);
    settings_from_text(&s, "[screen]\nshape = 5:4\n", &info);
    CHECK(info.bad == 1 && s.screen_shape == PICTURE_SHAPE_SENT);
    // native (lane depth3d-160): Steady depth, Swap eyes and Lighter rooms under load, all off to begin with
    settings_defaults(&s);
    CHECK(!s.steady_depth && !s.swap_eyes && !s.env_res_auto && !s.eye_swap);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_STEADY_DEPTH) == 0 && settings_option_cell(&s, &t, COG_OPTION_SWAP_EYES) == 0
          && settings_option_cell(&s, &t, COG_OPTION_LIGHTER_ROOMS) == 0);
    settings_from_text(&s, "[3d]\nsteady_depth = true\nswap_eyes = true\n[vr]\nenv_res_auto = true\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.swap_eyes == 1 && !s.eye_swap);   // the old [debug] key is its own
    CHECK(settings_option_cell(&s, &t, COG_OPTION_STEADY_DEPTH) == 1 && settings_option_cell(&s, &t, COG_OPTION_SWAP_EYES) == 1
          && settings_option_cell(&s, &t, COG_OPTION_LIGHTER_ROOMS) == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(settings_equal(&back, &s));
    free(text);
    // native (lane onehand-160): which controller points
    settings_defaults(&s);
    CHECK(s.point_hand == 0 && settings_option_cell(&s, &t, COG_OPTION_POINT_HAND) == 0);
    settings_from_text(&s, "[vr]\npoint_hand = left\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.point_hand == 2 && settings_option_cell(&s, &t, COG_OPTION_POINT_HAND) == 2);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.point_hand == 2);
    free(text);
    settings_from_text(&s, "[vr]\npoint_hand = both\n", &info);
    CHECK(info.bad == 1 && s.point_hand == 2);
    // native (lane pass-160): the passthrough window and where it was left
    settings_defaults(&s);
    CHECK(!s.passthrough_window && s.passthrough_window_place[0] == 0 && settings_option_cell(&s, &t, COG_OPTION_PASSWIN) == 0);
    settings_from_text(&s, "[vr]\npassthrough_window = true\npassthrough_window_place = 120 -450 -550 -300 -393 0 750\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.passthrough_window && settings_option_cell(&s, &t, COG_OPTION_PASSWIN) == 1);
    CHECK(strcmp(s.passthrough_window_place, "120 -450 -550 -300 -393 0 750") == 0 && !s.passthrough && s.environment == 0);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(settings_equal(&back, &s));
    free(text);
    // native (lane ft-aim): what the controllers start a stream as
    settings_defaults(&s);
    CHECK(s.controllers_start == 0);
    settings_from_text(&s, "[vr]\ncontrollers_start = gamepad\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.controllers_start == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.controllers_start == 1 && strstr(text, "\ncontrollers_start = gamepad\n") != NULL);
    free(text);
    settings_from_text(&s, "[vr]\ncontrollers_start = motion\n", &info);
    CHECK(info.bad == 1 && s.controllers_start == 1);
    // native (lane ft-aim): the controller motion aim aims with
    settings_defaults(&s);
    CHECK(s.motion_aim_hand == 0);
    settings_from_text(&s, "[vr]\nmotion_aim_hand = left\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.motion_aim_hand == 1);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.motion_aim_hand == 1);
    free(text);
    // native (lane ft-aim): a stick as the mouse
    CHECK(s.stick_mouse_speed == 1200);
    settings_from_text(&s, "[vr]\nstick_mouse_speed = 2500\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0 && s.stick_mouse_speed == 2500);
    // native (lane ft-aim): its tuning
    settings_defaults(&s);
    CHECK(s.motion_aim_vertical == 100 && s.motion_aim_accel == 0 && s.motion_aim_deadzone == 1);
    settings_from_text(&s, "[vr]\nmotion_aim_vertical = 60\nmotion_aim_accel = 150\nmotion_aim_deadzone = 0\n", &info);
    CHECK(info.bad == 0 && info.unknown == 0);
    text = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, text, NULL);
    CHECK(back.motion_aim_vertical == 60 && back.motion_aim_accel == 150 && back.motion_aim_deadzone == 0);
    free(text);
}

// The Head locked row's third cell, the leash, the per app switch and the
// angular-size lock
static void test_follow_and_lock_settings(void) {
    Settings s;
    settings_defaults(&s);
    CHECK(geti(&s, "head_follow") == 0 && geti(&s, "follow_leash_deg") == 25);
    CHECK(geti(&s, "per_app") == 1 && geti(&s, "angular_lock") == 1);
    CHECK(FOLLOW_LEASH_DEFAULT_DEG == 25);
    CHECK(settings_head_lock_cell(&s) == 0);
    CHECK(settings_option_cell(&s, &(SessionToggles){ 0 }, COG_OPTION_HEAD_LOCK) == 0);
    s.head_follow = 1;
    CHECK(settings_option_cell(&s, &(SessionToggles){ 0 }, COG_OPTION_HEAD_LOCK) == 2);
    s.head_locked = 1;
    // locked wins, and the clamp drops the follow
    settings_clamp(&s);
    CHECK(s.head_follow == 0 && settings_head_lock_cell(&s) == 1);
    // the leash is held to its lane
    settings_set(&s, settings_find("follow_leash_deg"), 5);
    CHECK(s.follow_leash_deg == FOLLOW_LEASH_MIN_DEG);
    settings_set(&s, settings_find("follow_leash_deg"), 500);
    CHECK(s.follow_leash_deg == FOLLOW_LEASH_MAX_DEG);
    CHECK(COG_HEAD_LOCK_CELLS == 3);
}

static AppLayout layout_of(int distance, int width, int stereo) {
    Settings s;
    settings_defaults(&s);
    s.screen_distance_cm = distance;
    s.screen_width_cm = width;
    s.stereo = stereo;
    AppLayout l;
    settings_layout_snapshot(&s, &l);
    return l;
}

// The names that key a layout, and the layouts kept in the file
static void test_layouts(void) {
    // the hash: stable, case blind, told apart by either name, none without an app
    unsigned a = settings_app_hash("Desk PC", "Desktop");
    CHECK(a != 0);
    CHECK(a == settings_app_hash("desk pc", "DESKTOP"));
    CHECK(a != settings_app_hash("Desk PC", "Steam Big Picture"));
    CHECK(a != settings_app_hash("Other PC", "Desktop"));
    CHECK(settings_app_hash("Desk PC", "") == 0 && settings_app_hash("Desk PC", NULL) == 0);
    CHECK(settings_app_hash(NULL, "Desktop") != 0);
    // "ab"+"c" is not "a"+"bc"
    CHECK(settings_app_hash("ab", "c") != settings_app_hash("a", "bc"));

    Settings s;
    settings_defaults(&s);
    CHECK(s.layout_count == 0 && settings_layout_find(&s, a) == NULL);
    AppLayout l1 = layout_of(120, 160, 0);
    CHECK(settings_layout_store(&s, a, &l1) == 1);
    CHECK(s.layout_count == 1 && settings_layout_find(&s, a) != NULL);
    CHECK(settings_layout_find(&s, a)->hash == a);
    // the same again changes nothing, a different one replaces it
    CHECK(settings_layout_store(&s, a, &l1) == 0);
    AppLayout l2 = layout_of(400, 500, 1);
    CHECK(settings_layout_store(&s, a, &l2) == 1 && s.layout_count == 1);
    CHECK(settings_layout_find(&s, a)->distance_cm == 400 && settings_layout_find(&s, a)->stereo == 1);
    CHECK(settings_layout_store(&s, 0, &l2) == 0);

    // it is a section of the file with the settings' own keys, and comes back
    unsigned b = settings_app_hash("Desk PC", "Cyberpunk 2077");
    CHECK(settings_layout_store(&s, b, &l1) == 1);
    char* text = settings_to_text(&s);
    char want[64];
    snprintf(want, sizeof want, "[screen.%08x]", a);
    CHECK(strstr(text, want) != NULL);
    CHECK(strstr(text, "distance_cm = 400") != NULL);
    // every active line outside the sections is still the defaults' commented ones
    Settings back;
    settings_defaults(&back);
    SettingsLoadInfo info;
    settings_from_text(&back, text, &info);
    CHECK(info.unknown == 0 && info.bad == 0);
    CHECK(settings_equal(&s, &back));
    CHECK(back.layout_count == 2);
    CHECK(settings_layout_find(&back, b)->width_cm == 160);
    // and none of it reached the settings in force
    Settings d;
    settings_defaults(&d);
    CHECK(back.screen_distance_cm == d.screen_distance_cm && back.stereo == d.stereo);
    // saving it again is the same file
    char* again = settings_to_text(&back);
    CHECK(strcmp(text, again) == 0);
    free(again);
    free(text);

    // a section with some keys: the rest are the defaults'; a bad hash, an
    // unknown key and a bad value are counted and change nothing in force
    Settings t;
    settings_defaults(&t);
    settings_from_text(&t,
        "[screen.00000abc]\n"
        "distance_cm = 333\n"
        "bogus = 1\n"
        "width_cm = wide\n"
        "head_locked = yes\n"
        "[screen.nothex]\n"
        "distance_cm = 111\n"
        "[screen.00000def]\n"
        "distance_cm = 99999\n"
        "[screen]\n"
        "tilt_deg = 7\n", &info);
    CHECK(t.layout_count == 2);
    const AppLayout* abc = settings_layout_find(&t, 0xabc);
    CHECK(abc != NULL && abc->distance_cm == 333 && abc->width_cm == d.screen_width_cm && abc->head_locked == 1);
    CHECK(info.unknown >= 2 && info.bad == 1 && info.clamped == 1);
    CHECK(settings_layout_find(&t, 0xdef)->distance_cm == 800);
    CHECK(t.screen_distance_cm == d.screen_distance_cm && t.screen_tilt_deg == 7);

    // apply puts one in force, snapshot reads it back
    Settings u;
    settings_defaults(&u);
    settings_layout_apply(&u, abc);
    CHECK(u.screen_distance_cm == 333 && u.head_locked == 1 && u.head_follow == 0);
    AppLayout snap;
    settings_layout_snapshot(&u, &snap);
    CHECK(settings_layout_same(&snap, abc));
    CHECK(!settings_layout_same(&snap, &l1));

    // forgetting
    CHECK(settings_layout_forget(&t, 0xabc) == 1 && t.layout_count == 1);
    CHECK(settings_layout_forget(&t, 0xabc) == 0 && settings_layout_forget(&t, 0) == 0);
    CHECK(settings_layout_find(&t, 0xabc) == NULL && settings_layout_find(&t, 0xdef) != NULL);

    // the file holds APP_LAYOUT_MAX and drops the oldest
    Settings full;
    settings_defaults(&full);
    for (unsigned i = 1; i <= APP_LAYOUT_MAX + 5; i++) {
        AppLayout l = layout_of(100 + (int)i, 200, 0);
        CHECK(settings_layout_store(&full, 0x1000 + i, &l) == 1);
    }
    CHECK(full.layout_count == APP_LAYOUT_MAX);
    CHECK(settings_layout_find(&full, 0x1001) == NULL && settings_layout_find(&full, 0x1005) == NULL);
    CHECK(settings_layout_find(&full, 0x1006) != NULL);
    CHECK(settings_layout_find(&full, 0x1000 + APP_LAYOUT_MAX + 5) != NULL);
    // a replaced one moves to the newest end
    AppLayout l3 = layout_of(555, 200, 0);
    CHECK(settings_layout_store(&full, 0x1006, &l3) == 1);
    CHECK(full.layouts[APP_LAYOUT_MAX - 1].hash == 0x1006);
    char* big = settings_to_text(&full);
    Settings bigBack;
    settings_defaults(&bigBack);
    settings_from_text(&bigBack, big, &info);
    CHECK(settings_equal(&full, &bigBack) && info.unknown == 0 && info.bad == 0);
    free(big);

    // out of range values in a layout are held to the setting's range, on load and on store
    AppLayout wild = layout_of(100, 200, 0);
    wild.distance_cm = 100000;
    wild.separation = -50;
    wild.head_locked = 1;
    wild.head_follow = 1;
    Settings w;
    settings_defaults(&w);
    CHECK(settings_layout_store(&w, 7, &wild) == 1);
    CHECK(settings_layout_find(&w, 7)->distance_cm == 800 && settings_layout_find(&w, 7)->separation == -1);
    CHECK(settings_layout_find(&w, 7)->head_follow == 0);
}

// Native (lane perapp-160): an app's own look ([screen] per_app_look): an overlay, only of what changed in the app
static int look_int(const Settings* s, unsigned hash, const char* key) {
    int v = -999;
    return settings_look_value(settings_look_find(s, hash), key, &v) ? v : -999;
}

static void test_looks(void) {
    const char* const* keys;
    int n = settings_look_keys(&keys);
    CHECK(n > 0 && n <= APP_LOOK_KEYS_MAX);
    for (int i = 0; i < n; i++) {
        const SettingDesc* d = settings_find(keys[i]);
        CHECK(d != NULL && d->type != SET_STR);
        // a look holds them as shorts, and names them without the section
        CHECK(d->min >= -32768 && d->max <= 32767);
        for (int j = 0; j < i; j++) CHECK(strcmp(settings_find(keys[j])->key, d->key) != 0);
    }

    // Off, as it comes: nothing is in force and nothing is kept
    Settings s, was;
    settings_defaults(&s);
    CHECK(!s.per_app_look && !settings_look_wanted(&s));
    was = s;
    CHECK(settings_look_begin(&s, 0xa1) == 0 && s.look_app == 0);
    s.picture_gamma = 150;
    CHECK(settings_look_keep(&s) == 0 && s.look_count == 0);
    char* plain = settings_to_text(&s);
    CHECK(strstr(plain, "\n[screen.look.") == NULL && strstr(plain, "\npicture_gamma = 150\n") != NULL);
    free(plain);
    // and it takes Remember per app
    s = was;
    s.per_app_look = 1;
    s.per_app = 0;
    CHECK(!settings_look_wanted(&s) && settings_look_begin(&s, 0xa1) == 0 && s.look_app == 0);
    s.per_app = 1;

    // An app with none has the general settings; what changes is its own, and the file's own keys stay general
    s.glow = 1;
    s.picture_gamma = 120;
    CHECK(settings_look_begin(&s, 0xa1) == 0 && s.look_app == 0xa1);
    CHECK(settings_look_keep(&s) == 0 && s.look_count == 0);
    s.picture_gamma = 80;
    s.environment = 4;
    s.passthrough = 0;
    s.stereo_source = STEREO_SOURCE_TB;
    s.swap_eyes = 1;   // native (lane depth3d-160)
    s.screen_shape = PICTURE_SHAPE_21_9;   // native (lane detect-160)
    s.screen_split = 3;   // native (1.6.0)
    s.depth_source = DEPTH_SOURCE_LIGHT;
    s.separation = 13;
    s.edge_sharpness = 50;   // not a look's: everywhere
    CHECK(settings_look_keep(&s) == 1 && settings_look_keep(&s) == 0);
    CHECK(s.look_count == 1 && look_int(&s, 0xa1, "vr.picture_gamma") == 80 && look_int(&s, 0xa1, "vr.environment") == 4);
    CHECK(look_int(&s, 0xa1, "display.glow") == -999 && look_int(&s, 0xa1, "3d.edge_sharpness") == -999);
    CHECK(look_int(&s, 0xa1, "3d.convergence") == -999 && look_int(&s, 0xa1, "3d.swap_eyes") == 1);
    CHECK(look_int(&s, 0xa1, "screen.split") == 3 && strcmp(keys[n - 1], "screen.split") == 0);   // new ones go last
    char* text = settings_to_text(&s);
    char* at = strstr(text, "\n[screen.look.000000a1]\n");
    CHECK(at != NULL);
    if (at) {
        CHECK(strstr(at, "\npicture_gamma = 80\n") && strstr(at, "\nstereo_source = top-bottom\n") && strstr(at, "\nseparation = 13\n"));
        CHECK(strstr(at, "\ndepth_source = zipdepth-light\n") && !strstr(at, "\nglow = "));
        CHECK(strstr(at, "\nshape = 21:9\n") != NULL);
        CHECK(strstr(at, "\nsplit = wide-centre\n"));
    }
    Settings back;
    SettingsLoadInfo info;
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    CHECK(info.unknown == 0 && info.bad == 0 && back.look_app == 0);
    CHECK(back.picture_gamma == 120 && back.environment == was.environment && back.stereo_source == was.stereo_source);
    CHECK(back.screen_split == 0);
    CHECK(back.depth_source == was.depth_source && back.separation == was.separation && back.edge_sharpness == 50);
    CHECK(back.look_count == 1 && memcmp(&back.looks[0], &s.looks[0], sizeof(AppLook)) == 0);
    CHECK(back.screen_shape == PICTURE_SHAPE_SENT);
    CHECK(settings_layout_find(&back, 0xa1) == NULL);   // no layout for having a look
    // a start with it: the app's own, and written again nothing has moved
    CHECK(settings_look_begin(&back, 0xa1) == 1 && back.picture_gamma == 80 && back.stereo_source == STEREO_SOURCE_TB && back.screen_split == 3);
    CHECK(back.depth_source == DEPTH_SOURCE_LIGHT && back.glow == 1);
    CHECK(settings_look_keep(&back) == 0);
    char* again = settings_to_text(&back);
    CHECK(strcmp(text, again) == 0);
    free(again);

    // Another app, then the first again, then none
    CHECK(settings_look_begin(&s, 0xb2) == 1 && s.picture_gamma == 120 && s.environment == was.environment);
    s.glow_level = 80;
    CHECK(settings_look_keep(&s) == 1 && s.look_count == 2);
    CHECK(settings_look_begin(&s, 0xa1) == 1 && s.picture_gamma == 80 && s.glow_level == was.glow_level);
    // changed and not saved yet as the next app comes: still kept
    s.picture_saturation = 60;
    settings_look_begin(&s, 0);
    CHECK(s.look_app == 0 && s.picture_saturation == was.picture_saturation && look_int(&s, 0xa1, "picture_saturation") == 60);
    // the general setting moves on, and only the app without its own follows
    s.picture_gamma = 140;
    settings_look_begin(&s, 0xb2);
    CHECK(s.picture_gamma == 140 && s.glow_level == 80);
    settings_look_begin(&s, 0xa1);
    CHECK(s.picture_gamma == 80);

    // Forget: the general settings at once, and a change after it is the app's again
    CHECK(settings_look_forget(&s, 0xa1) == 1 && s.look_app == 0xa1 && s.picture_gamma == 140 && s.look_count == 1);
    CHECK(settings_look_keep(&s) == 0 && settings_look_forget(&s, 0xa1) == 0);
    s.picture_gamma = 90;
    CHECK(settings_look_keep(&s) == 1 && look_int(&s, 0xa1, "vr.picture_gamma") == 90 && look_int(&s, 0xa1, "vr.environment") == -999);

    // The switch off: general, the looks kept in the file and not used
    s.per_app_look = 0;
    CHECK(settings_look_begin(&s, 0xa1) == 1 && s.look_app == 0 && s.picture_gamma == 140 && s.look_count == 2);
    s.picture_gamma = 130;
    CHECK(settings_look_keep(&s) == 0 && look_int(&s, 0xa1, "vr.picture_gamma") == 90);
    char* off = settings_to_text(&s);
    CHECK(strstr(off, "\npicture_gamma = 130\n") && strstr(off, "[screen.look.000000a1]\n"));
    free(off);
    free(text);

    // The depth is in the layout too: with a look in force the layout neither has it nor sets it
    settings_defaults(&s);
    s.separation = 5;
    AppLayout l = layout_of(120, 160, 1);
    l.separation = 14;
    CHECK(settings_layout_store(&s, 0xa1, &l) == 1);
    s.per_app_look = 1;
    settings_look_begin(&s, 0xa1);
    s.separation = 9;
    settings_look_keep(&s);
    AppLayout snap;
    settings_layout_snapshot(&s, &snap);
    CHECK(snap.separation == 5);
    settings_layout_apply(&s, settings_layout_find(&s, 0xa1));
    CHECK(s.separation == 9 && s.screen_distance_cm == 120);
    snap.distance_cm = 200;
    CHECK(settings_layout_store(&s, 0xa1, &snap) == 1);
    CHECK(settings_layout_find(&s, 0xa1)->separation == 14 && settings_layout_find(&s, 0xa1)->distance_cm == 200);

    // The oldest goes past APP_LOOK_MAX, and one that changes is the newest
    settings_defaults(&s);
    s.per_app_look = 1;
    for (int i = 1; i <= APP_LOOK_MAX; i++) {
        settings_look_begin(&s, 0x100 + (unsigned)i);
        s.picture_contrast = 60 + i;
        settings_look_keep(&s);
    }
    settings_look_begin(&s, 0x101);
    s.picture_contrast = 140;
    settings_look_keep(&s);
    settings_look_begin(&s, 0x500);
    s.picture_contrast = 141;
    settings_look_keep(&s);
    CHECK(s.look_count == APP_LOOK_MAX && settings_look_find(&s, 0x102) == NULL);
    CHECK(look_int(&s, 0x101, "picture_contrast") == 140 && look_int(&s, 0x500, "picture_contrast") == 141);
    settings_look_begin(&s, 0);
    char* big = settings_to_text(&s);
    settings_defaults(&back);
    settings_from_text(&back, big, &info);
    CHECK(settings_equal(&s, &back) && info.bad == 0 && info.unknown == 0);
    free(big);
}

// Native (lane perapp-160): what a hand or a damaged file left in a look is passed over, the rest of the file read
static void test_looks_damaged(void) {
    Settings s, d;
    settings_defaults(&d);
    settings_defaults(&s);
    SettingsLoadInfo info;
    settings_from_text(&s,
        "[screen.look.zz]\nglow = true\npicture_gamma = 150\n"          // no hash
        "[screen.look.]\nglow = true\n"
        "[screen.look.123456789]\nglow = true\n"                        // too long for one
        "[screen.look.0]\nglow = true\n"
        "[look.12]\n"
        "[screen.look.12]\n"
        "picture_gamma = wide\nglow = perhaps\ncodec = av1\nnonsense = 3\nstereo_source = sideways\n= 4\nedge_fade\n"
        "[SCREEN.LOOK.0000AB12]\n"
        "picture_gamma = 99999\nglow_level = 63\nseparation = -40\nenvironment = synthwave\nroom_5_seat = 1\ncrop_left = 10\n"
        "[vr]\npicture_contrast = 90\n", &info);
    CHECK(s.picture_contrast == 90 && s.glow == d.glow && s.picture_gamma == d.picture_gamma && s.codec == d.codec);
    CHECK(s.look_count == 1 && settings_look_find(&s, 0x12) == NULL && s.layout_count == 0);
    CHECK(info.bad >= 3 && info.unknown >= 5);
    s.per_app_look = 1;
    CHECK(settings_look_begin(&s, 0xab12) == 1);
    CHECK(s.picture_gamma == settings_find("picture_gamma")->max && s.glow_level == 65 && s.room[1].seat == 1 && s.screen_crop_left == 10);
    CHECK(s.separation == settings_find("3d.separation")->min);
    CHECK(settings_look_keep(&s) == 0);   // held to its steps is not a change
    // more of them than there is room for: the last ones
    settings_defaults(&s);
    char text[64 * 64], *p = text;
    for (int i = 1; i <= 50; i++) p += sprintf(p, "[screen.look.%x]\nedge_fade = %d\n", i, i);
    settings_from_text(&s, text, &info);
    CHECK(s.look_count == APP_LOOK_MAX && settings_look_find(&s, 18) == NULL && look_int(&s, 50, "edge_fade") == 50);
}

// Native (lane perapp-160): a stream profile (launcher/src/mlxrprofiles.cpp) has written its values into config.ini for
// the stream and takes back those it finds as it left them: a save in the stream must leave them so
static void test_looks_profile(void) {
    Settings s;
    settings_defaults(&s);
    // general gamma 110 is the file's; the profile's 3D, over it
    settings_from_text(&s, "[screen]\nper_app_look = true\n[vr]\npicture_gamma = 110\n[3d]\nseparation = 12\nconvergence = 70\nstereo_source = sbs\n"
                           "[screen.look.a1]\nseparation = 6\npicture_gamma = 130\n", NULL);
    settings_look_begin(&s, 0xa1);
    // the app's own, the profile's where it has none
    CHECK(s.separation == 6 && s.convergence == 70 && s.stereo_source == STEREO_SOURCE_SBS && s.picture_gamma == 130);
    s.convergence = 55;
    s.stereo_source = STEREO_SOURCE_DEPTH;
    settings_look_keep(&s);
    char* text = settings_to_text(&s);
    char* look = strstr(text, "\n[screen.look.000000a1]\n");
    CHECK(look != NULL);
    if (look) {
        CHECK(strstr(look, "\nconvergence = 55\n") && strstr(look, "\nseparation = 6\n") && strstr(look, "\nstereo_source = depth\n"));
        *look = 0;
        CHECK(strstr(text, "\nseparation = 12\n") && strstr(text, "\nconvergence = 70\n") && strstr(text, "\nstereo_source = sbs\n"));
        CHECK(strstr(text, "\npicture_gamma = 110\n"));
    }
    free(text);
}

// Native (lane aspect-ratio): config.ini's width_cm stays the picture's real width, which versions before 1.3.3
// read and write; size_cm (the Size, a 16:9 picture's width at the same height) sits beside it. A start reads the
// file at the picture it streams (start), a save writes it (save); an older version reads width_cm and writes it
// back without the new keys (older).
static void start(Settings* s, const char* text, int w, int h) {
    settings_defaults(s);
    settings_from_text(s, text, NULL);
    settings_screen_picture(s, w, h);
}
static char* older(const char* text, int* width) {
    Settings o;
    settings_defaults(&o);
    settings_from_text(&o, text, NULL);   // never settings_screen_picture: the widths are as they are
    o.screen_size_cm = o.screen_back_size_cm = 0;
    o.screen_size_shape[0] = 0;
    for (int i = 0; i < o.layout_count; i++) o.layouts[i].size_cm = 0;
    if (width) *width = o.screen_width_cm;
    return settings_to_text(&o);
}
static int file_int(const char* text, const char* key) {
    Settings f;
    settings_defaults(&f);
    settings_from_text(&f, text, NULL);
    return geti(&f, key);
}

static void test_screen_size_versions(void) {
    const double k219 = (3440.0 * 9.0) / (1440.0 * 16.0);   // layoutAspectWidthScale(3440, 1440)
    // a 1.3.2 file: a 21:9 screen 200 cm wide, a Bring here spot 240 cm wide, a kept app layout 300 cm wide
    const char* v132 = "[stream]\nresolution = 3440x1440\n[screen]\nwidth_cm = 200\nback_distance_cm = 150\n"
                       "back_width_cm = 240\n[screen.0000abcd]\ndistance_cm = 150\nwidth_cm = 300\n";
    Settings s;
    start(&s, v132, 3440, 1440);
    CHECK(s.screen_width_cm == 149);   // the Size: 200 / 1.344
    CHECK(fabs(s.screen_width_cm * k219 - 200.0) < 1.0);   // the screen the headset shows: still 200 cm
    CHECK(fabs(s.screen_back_width_cm * k219 - 240.0) < 1.0);
    CHECK(s.layout_count == 1 && fabs(s.layouts[0].width_cm * k219 - 300.0) < 1.0);
    // 1.3.3 saves: the real widths exactly as they were, the sizes beside them
    char* t133 = settings_to_text(&s);
    CHECK(file_int(t133, "width_cm") == 200 && file_int(t133, "back_width_cm") == 240);
    CHECK(file_int(t133, "size_cm") == 149 && strstr(t133, "size_shape = 3440x1440") != NULL);
    CHECK(strstr(t133, "\nwidth_cm = 300\n") != NULL && strstr(t133, "\nsize_cm = 223\n") != NULL);   // the layout
    // back to 1.3.2 (a regression), which drops the new keys, then forward again: the same screen
    int seen = 0;
    char* t132 = older(t133, &seen);
    CHECK(seen == 200 && strstr(t132, "\nsize_cm = ") == NULL && strstr(t132, "\nsize_shape = ") == NULL);
    Settings again;
    start(&again, t132, 3440, 1440);
    CHECK(again.screen_width_cm == s.screen_width_cm && again.screen_back_width_cm == s.screen_back_width_cm);
    CHECK(again.layout_count == 1 && again.layouts[0].width_cm == s.layouts[0].width_cm);
    char* t133b = settings_to_text(&again);
    CHECK(file_int(t133b, "width_cm") == 200 && file_int(t133b, "back_width_cm") == 240);
    // and round that loop a few more times: nothing creeps
    for (int round = 0; round < 4; round++) {
        char* o = older(t133b, NULL);
        start(&again, o, 3440, 1440);
        free(o);
        free(t133b);
        t133b = settings_to_text(&again);
    }
    CHECK(again.screen_width_cm == 149 && file_int(t133b, "width_cm") == 200 && file_int(t133b, "back_width_cm") == 240);
    free(t133b);
    // 1.3.3 read again with its own keys: the Size as saved
    start(&again, t133, 3440, 1440);
    CHECK(again.screen_width_cm == 149 && again.layouts[0].width_cm == s.layouts[0].width_cm);
    // the older version changed the width (to 260 cm): honoured, whatever size_cm said
    {
        Settings o;
        settings_defaults(&o);
        settings_from_text(&o, t133, NULL);
        o.screen_width_cm = 260;
        char* edited = settings_to_text(&o);   // as the launcher's Screen size row or a hand edit leaves it
        start(&again, edited, 3440, 1440);
        CHECK(fabs(again.screen_width_cm * k219 - 260.0) < 1.0);
        free(edited);
        char* o2 = older(t133, NULL);
        Settings p;
        settings_defaults(&p);
        settings_from_text(&p, o2, NULL);
        p.screen_width_cm = 260;
        free(o2);
        o2 = settings_to_text(&p);
        start(&again, o2, 3440, 1440);
        CHECK(fabs(again.screen_width_cm * k219 - 260.0) < 1.0);
        free(o2);
    }
    // a new aspect (16:9 to 21:9 in the launcher) keeps the screen's height: the Size stays, the width grows
    start(&again, "[screen]\nwidth_cm = 300\n", 2560, 1440);
    char* t169 = settings_to_text(&again);
    start(&again, t169, 3440, 1440);
    CHECK(again.screen_width_cm == 300);
    char* t219 = settings_to_text(&again);
    CHECK(file_int(t219, "width_cm") == 403 && file_int(t219, "size_cm") == 300);
    free(t169);
    free(t219);
    // a Size changed in the headset: the real width follows it
    start(&again, t133, 3440, 1440);
    again.screen_width_cm = 200;
    char* moved = settings_to_text(&again);
    CHECK(file_int(moved, "width_cm") == 269 && file_int(moved, "size_cm") == 200);
    free(moved);
    // the picture changing shape on the way (a full-size pair's eye): the real width follows the picture shown
    start(&again, t133, 3440, 1440);
    settings_screen_picture_now(&again, 1720, 1440);
    moved = settings_to_text(&again);
    CHECK(file_int(moved, "width_cm") == (int)lround(149 * (1720.0 * 9.0) / (1440.0 * 16.0)));
    free(moved);
    free(t132);
    free(t133);
    // 16:9: the width is the Size, unchanged both ways
    start(&s, "[screen]\nwidth_cm = 200\n[screen.00001234]\nwidth_cm = 321\n", 2560, 1440);
    CHECK(s.screen_width_cm == 200 && s.screen_back_width_cm == 0 && s.layouts[0].width_cm == 321);
    char* t = settings_to_text(&s);
    CHECK(file_int(t, "width_cm") == 200 && file_int(t, "size_cm") == 200 && file_int(t, "back_width_cm") == 0);
    char* o = older(t, NULL);
    start(&s, o, 1920, 1080);
    CHECK(s.screen_width_cm == 200 && s.layouts[0].width_cm == 321);
    free(t);
    free(o);
    // 32:9: the real width written stays in width_cm's 80..800 cm, what older versions read
    start(&s, "[screen]\nwidth_cm = 120\n", 3840, 1080);
    CHECK(s.screen_width_cm == settings_find("screen.width_cm")->min);   // 60 cm is under the Size's 80
    t = settings_to_text(&s);
    CHECK(file_int(t, "width_cm") == 160);
    free(t);
    s.screen_width_cm = 500;   // 10 m wide at 32:9, set without settings_clamp
    t = settings_to_text(&s);   // written as the 8 m width_cm can say: Size 400
    CHECK(file_int(t, "width_cm") == 800 && file_int(t, "size_cm") == 400);
    start(&s, t, 3840, 1080);   // and back: the same 8 m
    CHECK(s.screen_width_cm == 400);
    free(t);
    // 4:3 is narrower: 150 cm shows a 200 cm Size
    start(&s, "[screen]\nwidth_cm = 150\n", 1600, 1200);
    CHECK(s.screen_width_cm == 200);
    // before settings_screen_picture (the launcher, mlxr-settings-dump): the widths go in and out as they are
    Settings raw;
    settings_defaults(&raw);
    settings_from_text(&raw, "[screen]\nwidth_cm = 200\nsize_cm = 149\nsize_shape = 3440x1440\n", NULL);
    CHECK(raw.screen_width_cm == 200 && raw.screen_size_cm == 149);
    t = settings_to_text(&raw);
    CHECK(file_int(t, "width_cm") == 200 && file_int(t, "size_cm") == 149 && strstr(t, "size_shape = 3440x1440") != NULL);
    free(t);
}

// Native (lane aspect-ratio): the 1.3.3 dev build's first headset runs at 21:9 3440x1440, near the 8 m cap. A
// grab handed the real width back as the Size, so the app's layout and the screen were saved as size_cm 800 beside
// width_cm 800 and the next start showed 10.75 m. The settings side of it, and the file it left healing itself.
static void test_screen_size_at_the_cap(void) {
    const double k219 = (3440.0 * 9.0) / (1440.0 * 16.0);
    unsigned app = 0xc2ea1e91u;
    // 1.3.2's file: 8 m wide, kept for the app at 8 m too
    const char* v132 = "[stream]\nresolution = 3440x1440\n[screen]\ndistance_cm = 477\nwidth_cm = 800\n"
                       "[screen.c2ea1e91]\ndistance_cm = 477\nwidth_cm = 800\n";
    Settings s;
    start(&s, v132, 3440, 1440);   // config: screen 800 cm wide at 3440x1440, Size 595 cm
    CHECK(s.screen_width_cm == 595 && settings_layout_find(&s, app)->width_cm == 595);
    // the layout put back for the app: the Size, 595
    settings_layout_apply(&s, settings_layout_find(&s, app));
    CHECK(s.screen_width_cm == 595);
    // a move saved (the Size, as the grab now hands it back) and kept for the app
    s.screen_distance_cm = 480;
    AppLayout now;
    settings_layout_snapshot(&s, &now);
    CHECK(settings_layout_store(&s, app, &now) == 1);
    char* t = settings_to_text(&s);
    CHECK(file_int(t, "width_cm") == 800 && file_int(t, "size_cm") == 595);
    CHECK(strstr(t, "[screen.c2ea1e91]") && strstr(strstr(t, "[screen.c2ea1e91]"), "\nwidth_cm = 800\n"));
    CHECK(strstr(strstr(t, "[screen.c2ea1e91]"), "\nsize_cm = 595\n"));
    // the next start: still 8 m, not 10.75
    start(&s, t, 3440, 1440);
    CHECK(s.screen_width_cm == 595 && settings_layout_find(&s, app)->width_cm == 595);
    CHECK(fabs(s.screen_width_cm * k219 - 800.0) < 1.0);
    free(t);
    // the file those runs left (size_cm 800 beside width_cm 800 at 3440x1440, in the screen and the app's
    // layout): 800 x 1.34 is past what width_cm says, so the Size is worked out from width_cm again, 8 m
    const char* broken = "[stream]\nresolution = 3440x1440\n[screen]\nwidth_cm = 800\nsize_cm = 800\n"
                         "size_shape = 3440x1440\nback_distance_cm = 300\nback_width_cm = 138\nback_size_cm = 103\n"
                         "[screen.c2ea1e91]\ndistance_cm = 557\nwidth_cm = 800\nsize_cm = 800\n"
                         "[screen.00000001]\nwidth_cm = 160\nsize_cm = 119\n";
    start(&s, broken, 3440, 1440);
    CHECK(s.screen_width_cm == 595 && settings_layout_find(&s, app)->width_cm == 595);
    CHECK(s.screen_back_width_cm == 103 && settings_layout_find(&s, 1)->width_cm == 119);   // these agreed
    t = settings_to_text(&s);
    CHECK(file_int(t, "width_cm") == 800 && file_int(t, "size_cm") == 595 && file_int(t, "back_width_cm") == 138);
    free(t);
    // 1.3.2 and 1.3.3 taking turns with the app's layout at the cap: 8 m every time
    start(&s, v132, 3440, 1440);
    t = settings_to_text(&s);
    for (int round = 0; round < 3; round++) {
        char* o = older(t, NULL);
        free(t);
        start(&s, o, 3440, 1440);
        free(o);
        CHECK(s.screen_width_cm == 595 && settings_layout_find(&s, app)->width_cm == 595);
        t = settings_to_text(&s);
        CHECK(file_int(t, "width_cm") == 800);
        CHECK(strstr(strstr(t, "[screen.c2ea1e91]"), "\nwidth_cm = 800\n") != NULL);
    }
    free(t);
}

// Native (lane aspect-ratio): the screen is never wider than 8 m, what width_cm can say, at any shape, so a start
// shows the screen the file says and the next start shows the same one. The 1.3.3 candidate trusted a Size 800 saved
// at 16:9 at 21:9 (10.75 m), saved size_cm 800 beside width_cm 800, and the start after that showed 8 m.
static void test_screen_size_held(void) {
    static const int SHAPES[][2] = { { 1600, 1200 }, { 2560, 1440 }, { 1920, 1200 }, { 3440, 1440 }, { 5120, 1440 } };
    const int nShapes = (int)(sizeof SHAPES / sizeof SHAPES[0]);
    const double k219 = (3440.0 * 9.0) / (1440.0 * 16.0);
    unsigned app = 0xc2ea1e91u;
    // the owner's logs: Size 800 saved at 2560x1440 (screen, Bring here's spot, the app's layout), two starts at
    // 3440x1440: 8.00 m both times, and the second finds size_cm agreeing with width_cm (no Size worked out)
    const char* at169 = "[screen]\nwidth_cm = 800\nsize_cm = 800\nsize_shape = 2560x1440\nback_distance_cm = 300\n"
                        "back_width_cm = 800\nback_size_cm = 800\n[screen.c2ea1e91]\nwidth_cm = 800\nsize_cm = 800\n";
    Settings s;
    settings_defaults(&s);
    settings_from_text(&s, at169, NULL);
    CHECK(settings_screen_picture(&s, 3440, 1440) == 0);
    CHECK(s.screen_width_cm == 595 && s.screen_back_width_cm == 595 && settings_layout_find(&s, app)->width_cm == 595);
    CHECK(lround(s.screen_width_cm * k219) == 800);   // 8.00 m, not 10.75
    char* t1 = settings_to_text(&s);
    CHECK(file_int(t1, "width_cm") == 800 && file_int(t1, "size_cm") == 595 && file_int(t1, "back_width_cm") == 800);
    CHECK(strstr(strstr(t1, "[screen.c2ea1e91]"), "\nwidth_cm = 800\n") != NULL);
    CHECK(strstr(strstr(t1, "[screen.c2ea1e91]"), "\nsize_cm = 595\n") != NULL);
    settings_defaults(&s);
    settings_from_text(&s, t1, NULL);
    CHECK(settings_screen_picture(&s, 3440, 1440) == 0);
    CHECK(s.screen_width_cm == 595 && s.screen_back_width_cm == 595 && settings_layout_find(&s, app)->width_cm == 595);
    char* t2 = settings_to_text(&s);
    CHECK(strcmp(t1, t2) == 0);   // and the file the same
    free(t2);
    // 1.3.2 reads width_cm: 8 m, the screen this version showed
    int seen = 0;
    char* t132 = older(t1, &seen);
    CHECK(seen == 800);
    free(t132);
    free(t1);

    // Every Size saved at every shape (the file this version writes, and the candidate's, which wrote any Size
    // beside width_cm held to 80..800 cm), started at every shape: the screen is at most 8 m and at least 80 cm
    // wide, the Size at most floor(800 / k), and every start after it, and 1.3.2 taking turns, shows the same
    static const int SIZES[] = { 80, 100, 107, 120, 300, 400, 450, 451, 500, 595, 596, 700, 800 };
    for (int a = 0; a < nShapes; a++) {
        for (int b = 0; b < nShapes; b++) {
            for (int z = 0; z < (int)(sizeof SIZES / sizeof SIZES[0]); z++) {
                int sw = SHAPES[a][0], sh = SHAPES[a][1], nw = SHAPES[b][0], nh = SHAPES[b][1];
                double kSaved = ((double)sw * 9.0) / ((double)sh * 16.0), k = ((double)nw * 9.0) / ((double)nh * 16.0);
                long w = lround(SIZES[z] * kSaved);
                char file[160];
                snprintf(file, sizeof file, "[screen]\nwidth_cm = %ld\nsize_cm = %d\nsize_shape = %dx%d\n",
                         w < 80 ? 80 : (w > 800 ? 800 : w), SIZES[z], sw, sh);
                start(&s, file, nw, nh);
                int size = s.screen_width_cm;
                long real = lround(size * k);
                CHECK(real >= 80 && real <= 800);
                CHECK(size >= 80 && size <= 800 && size <= (int)floor(800.0 / k + 1e-9));
                char* t = settings_to_text(&s);
                int width = file_int(t, "width_cm");
                CHECK(labs(width - real) <= 1 && file_int(t, "size_cm") == size);
                Settings again;
                int expect = size;
                for (int round = 0; round < 3; round++) {
                    start(&again, t, nw, nh);   // this version again: the Size as saved
                    CHECK(again.screen_width_cm == expect);
                    char* t2b = settings_to_text(&again);
                    CHECK(file_int(t2b, "width_cm") == width && file_int(t2b, "size_cm") == expect);
                    char* o = older(t2b, &seen);   // and 1.3.2 in between, which reads the same width_cm
                    CHECK(seen == width);
                    // the Size from width_cm alone (a centimetre either way at 4:3), the same screen, and no creep
                    start(&again, o, nw, nh);
                    CHECK(labs(lround(again.screen_width_cm * k) - real) <= 1);
                    if (round > 0) CHECK(again.screen_width_cm == expect);
                    expect = again.screen_width_cm;
                    free(o);
                    free(t);
                    t = settings_to_text(&again);
                    free(t2b);
                    CHECK(file_int(t, "width_cm") == width);
                }
                free(t);
                // a normal Size is the same at every shape; 4:3 leaves even 800 alone (6 m); 32:9 holds past 400
                if (sw == 2560 && SIZES[z] == 300) CHECK(size == 300);
                if (sw == 2560 && nw == 1600 && SIZES[z] == 800) CHECK(size == 800 && real == 600);
                if (sw == 2560 && nw == 5120 && SIZES[z] > 450) CHECK(size == 400 && real == 800);
                if (sw == 2560 && nw == 3440 && SIZES[z] >= 595) CHECK(size == 595 && real == 800);
            }
        }
    }

    // In the session: the Size row, a Size handed back by a grab, and the picture changing shape on the way
    settings_defaults(&s);
    settings_screen_picture(&s, 3440, 1440);
    settings_set_screen_slider(&s, COG_SLIDER_SIZE, 1.0f);
    CHECK(s.screen_width_cm == 595);
    s.screen_width_cm = 800;   // as a grab hands it back before settings_clamp
    settings_clamp(&s);
    CHECK(s.screen_width_cm == 595);
    settings_defaults(&s);
    settings_from_text(&s, "[screen]\nwidth_cm = 800\n[screen.c2ea1e91]\nwidth_cm = 300\n", NULL);
    settings_screen_picture(&s, 2560, 1440);
    CHECK(s.screen_width_cm == 800);
    settings_screen_picture_now(&s, 5120, 1440);   // the stream turned 32:9
    CHECK(s.screen_width_cm == 400 && settings_layout_find(&s, app)->width_cm == 300);
    char* t = settings_to_text(&s);
    CHECK(file_int(t, "width_cm") == 800 && file_int(t, "size_cm") == 400);
    CHECK(strstr(strstr(t, "[screen.c2ea1e91]"), "\nwidth_cm = 600\n") != NULL);
    free(t);
    // A save with a full-size 3840x1080 pair up: at one eye's 1920x1080 a 6 m screen stays (the whole frame is 32:9,
    // where the most is 4 m)
    settings_defaults(&s);
    settings_from_text(&s, "[screen]\nwidth_cm = 600\n", NULL);
    settings_screen_picture(&s, 1920, 1080);
    int ew, eh;
    sbsPictureSize(STEREO_SOURCE_SBS, 1, 3840, 1080, &ew, &eh);
    settings_screen_picture_now(&s, ew, eh);
    CHECK(s.screen_width_cm == 600);
    settings_screen_picture_now(&s, 3840, 1080);
    CHECK(s.screen_width_cm == 400);
}

// Native (lane wave3-visual): Background dim, the void's colour, 3D Eye Balance and (issue #7) Glow spread
static void test_surroundings(void) {
    Settings s;
    settings_defaults(&s);
    CHECK(geti(&s, "background_dim") == 0 && s.bg_dim == BG_DIM_DEFAULT);
    CHECK(strcmp(gets(&s, "void_color"), "#000000") == 0);
    CHECK(geti(&s, "eye_balance") == 0 && s.eye_balance == EYE_BALANCE_DEFAULT);
    // where each lives in the file
    CHECK(strcmp(settings_find("background_dim")->section, "vr") == 0);
    CHECK(strcmp(settings_find("void_color")->section, "vr") == 0);
    CHECK(strcmp(settings_find("eye_balance")->section, "3d") == 0);
    // their ranges
    CHECK(settings_find("background_dim")->min == 0 && settings_find("background_dim")->max == 100);
    CHECK(settings_find("eye_balance")->min == -100 && settings_find("eye_balance")->max == 100);

    // out of range values are pulled in, on load as through the setter
    settings_from_text(&s, "[vr]\nbackground_dim = 250\n[3d]\neye_balance = -400\n", NULL);
    CHECK(s.bg_dim == 100 && s.eye_balance == -100);
    settings_from_text(&s, "[vr]\nbackground_dim = -3\n[3d]\neye_balance = 33\n", NULL);
    CHECK(s.bg_dim == 0 && s.eye_balance == 33);

    // Native (issue #7): Glow spread. The glow has one look now: an older version's glow_feather, and the pre-releases'
    // glow_behind and glow_bezel, are skipped whatever they say, take nothing else in the file with them, and are
    // not written again (a version that has glow_feather then reads its default, off)
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.glow_spread == GLOW_SPREAD_DEFAULT && s.glow == 0);
    settings_from_text(&s, "[display]\nglow = true\nglow_feather = wide\nglow_behind = backlight\nglow_spread = 400\n"
                           "glow_bezel = 2\nglow_level = 70\n", &info);
    CHECK(info.bad == 0 && s.glow == 1 && s.glow_level == 70 && s.glow_spread == GLOW_SPREAD_MAX);
    char* kept = settings_to_text(&s);
    CHECK(strstr(kept, "glow_feather") == NULL && strstr(kept, "glow_behind") == NULL && strstr(kept, "glow_bezel") == NULL);
    CHECK(strstr(kept, "\nglow = true\n") != NULL && strstr(kept, "\nglow_spread = 100\n") != NULL);
    free(kept);
    Settings same = s;
    settings_from_text(&same, "[display]\nglow_feather = huge\nglow_behind = sharp\nglow_bezel = -3\n", &info);
    CHECK(info.bad == 0 && same.glow == 1 && same.glow_level == 70);
    settings_reset_room(&s);
    CHECK(s.glow_spread == GLOW_SPREAD_DEFAULT && s.glow == 1);

    // through the file and back, as typed
    settings_defaults(&s);
    s.bg_dim = 35;
    s.eye_balance = -60;
    settings_set_str(&s, settings_find("void_color"), "#1a2b3c");
    char* text = settings_to_text(&s);
    CHECK(strstr(text, "\nbackground_dim = 35\n") != NULL);
    CHECK(strstr(text, "\neye_balance = -60\n") != NULL);
    CHECK(strstr(text, "\nvoid_color = #1a2b3c\n") != NULL);
    Settings back;
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    free(text);
    CHECK(settings_equal(&s, &back) && info.bad == 0 && info.unknown == 0);
    CHECK(strcmp(gets(&back, "void_color"), "#1a2b3c") == 0);

    // the colour: with or without the hash, short or long, any case
    float rgb[3] = { 0.5f, 0.5f, 0.5f };
    CHECK(settings_parse_hex_rgb("#ff8000", rgb) == 1);
    CHECK(rgb[0] == 1.0f && rgb[1] > 0.50f && rgb[1] < 0.51f && rgb[2] == 0.0f);
    CHECK(settings_parse_hex_rgb("00FF00", rgb) == 1 && rgb[0] == 0.0f && rgb[1] == 1.0f && rgb[2] == 0.0f);
    CHECK(settings_parse_hex_rgb("  #f00  ", rgb) == 1 && rgb[0] == 1.0f && rgb[1] == 0.0f && rgb[2] == 0.0f);
    CHECK(settings_parse_hex_rgb("abc", rgb) == 1 && rgb[0] > 0.66f && rgb[0] < 0.67f && rgb[2] > 0.79f && rgb[2] < 0.81f);
    // not colours: nothing touched
    rgb[0] = 0.25f; rgb[1] = 0.5f; rgb[2] = 0.75f;
    CHECK(settings_parse_hex_rgb("", rgb) == 0);
    CHECK(settings_parse_hex_rgb("#", rgb) == 0);
    CHECK(settings_parse_hex_rgb("#12345", rgb) == 0);
    CHECK(settings_parse_hex_rgb("#1234567", rgb) == 0);
    CHECK(settings_parse_hex_rgb("#12345678", rgb) == 0);
    CHECK(settings_parse_hex_rgb("#gg0000", rgb) == 0);
    CHECK(settings_parse_hex_rgb("red", rgb) == 0);
    CHECK(settings_parse_hex_rgb(NULL, rgb) == 0);
    CHECK(rgb[0] == 0.25f && rgb[1] == 0.5f && rgb[2] == 0.75f);
    // a bad colour in the file is black, and the default is too
    settings_set_str(&s, settings_find("void_color"), "mauve");
    CHECK(settings_void_rgb(&s, rgb) == 0 && rgb[0] == 0.0f && rgb[1] == 0.0f && rgb[2] == 0.0f);
    settings_defaults(&s);
    rgb[0] = 1.0f;
    CHECK(settings_void_rgb(&s, rgb) == 1 && rgb[0] == 0.0f && rgb[1] == 0.0f && rgb[2] == 0.0f);

    // the Picture tab's Reset takes the colour rows, the Room tab's the surroundings (1.3.4), and
    // neither the void's colour
    s.bg_dim = 80;
    s.glow_spread = 75;
    s.picture_gamma = 150;
    settings_set_str(&s, settings_find("void_color"), "#102030");
    s.glow_level = 80;
    Settings room = s;
    settings_reset_picture(&s);
    CHECK(s.bg_dim == 80 && s.glow_spread == 75 && s.glow_level == 80 && s.picture_gamma == 100);
    settings_reset_room(&room);
    CHECK(room.bg_dim == BG_DIM_DEFAULT && room.glow_spread == GLOW_SPREAD_DEFAULT
          && room.glow_level == GLOW_LEVEL_DEFAULT && room.picture_gamma == 150);
    settings_reset_room(&s);
    CHECK(strcmp(gets(&s, "void_color"), "#102030") == 0);
    s.eye_balance = 40;
    settings_reset_3d(&s);
    CHECK(s.eye_balance == 40);   // the 3D tab's reset is the depth pair's
}

// Native (1.3.4): Foveated rendering. Only a choice somebody made is written: auto (never chosen) stays
// commented out so a later version's default reaches it, an explicit on stays on whatever that default
// becomes. MLXR_FDM_LAYER, when set, wins over the setting.
static void test_foveated(void) {
    Settings s;
    settings_defaults(&s);
    SettingsLoadInfo info;
    CHECK(s.foveated == FOVEATED_AUTO && settings_foveated_on(&s) == FOVEATED_AUTO_IS_ON);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#foveated = auto\n") != NULL);
    free(text);
    s.foveated = FOVEATED_ON;
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nfoveated = on\n") != NULL);
    free(text);
    s.foveated = FOVEATED_OFF;
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nfoveated = off\n") != NULL);
    Settings back;
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    CHECK(back.foveated == FOVEATED_OFF && !settings_foveated_on(&back) && info.bad == 0 && info.unknown == 0);
    free(text);
    // a file of an older version has no such key: auto
    settings_defaults(&back);
    settings_from_text(&back, "[display]\nglow = true\n", &info);
    CHECK(back.foveated == FOVEATED_AUTO && info.unknown == 0);
    settings_from_text(&back, "[display]\nfoveated = sometimes\n", &info);
    CHECK(back.foveated == FOVEATED_AUTO && info.bad == 1);
    // the layer: the setting, unless MLXR_FDM_LAYER is set
    const char* why = NULL;
    settings_defaults(&s);
    CHECK(settings_fdm_layer_off(&s, NULL, &why) == 1 && strcmp(why, "[display] foveated auto") == 0);   // auto is Off
    s.foveated = FOVEATED_ON;
    CHECK(settings_fdm_layer_off(&s, NULL, &why) == 0 && strcmp(why, "[display] foveated") == 0);
    CHECK(settings_fdm_layer_off(&s, "0", &why) == 1 && strcmp(why, "MLXR_FDM_LAYER") == 0);
    s.foveated = FOVEATED_OFF;
    CHECK(settings_fdm_layer_off(&s, NULL, &why) == 1 && strcmp(why, "[display] foveated") == 0);
    CHECK(settings_fdm_layer_off(&s, "", NULL) == 1);
    CHECK(settings_fdm_layer_off(&s, "1", &why) == 0 && strcmp(why, "MLXR_FDM_LAYER") == 0);
    // the Picture tab's row: Off 0, On 1, as every other row; auto shows Off
    SessionToggles t;
    session_from_settings(&s, &t);
    CHECK(settings_option_cell(&s, &t, COG_OPTION_FOVEATED) == 0);
    s.foveated = FOVEATED_AUTO;
    CHECK(settings_option_cell(&s, &t, COG_OPTION_FOVEATED) == 0);
    s.foveated = FOVEATED_ON;
    CHECK(settings_option_cell(&s, &t, COG_OPTION_FOVEATED) == 1);
    CHECK(settings_find("display.foveated") != NULL && settings_find("foveated") != NULL);
}

// Native (lane laser-mouse): Mouse switching, on unless somebody turned it off; missing or unreadable is on
// Native (lane steam-controller): off unless the file says tracked or gyro
static void test_steam_controller(void) {
    Settings s;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.steam_controller_pointer == SC_POINTER_OFF);
    settings_from_text(&s, "[vr]\nsteam_controller_pointer = gyro\n", &info);
    CHECK(s.steam_controller_pointer == SC_POINTER_GYRO && info.bad == 0 && info.unknown == 0);
    settings_from_text(&s, "[vr]\nsteam_controller_pointer = tracked\n", &info);
    CHECK(s.steam_controller_pointer == SC_POINTER_TRACKED && info.bad == 0);
    settings_defaults(&s);
    settings_from_text(&s, "[vr]\nsteam_controller_pointer = laser\n", &info);
    CHECK(s.steam_controller_pointer == SC_POINTER_OFF && info.bad == 1);
}

static void test_mouse_switching(void) {
    Settings s, back;
    SettingsLoadInfo info;
    SessionToggles t;
    settings_defaults(&s);
    session_from_settings(&s, &t);
    CHECK(s.mouse_switching == 1 && settings_option_cell(&s, &t, COG_OPTION_MOUSE_SWITCH) == 1);
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#mouse_switching = true\n") != NULL);
    free(text);
    s.mouse_switching = 0;
    CHECK(settings_option_cell(&s, &t, COG_OPTION_MOUSE_SWITCH) == 0);
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nmouse_switching = false\n") != NULL);
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    CHECK(back.mouse_switching == 0 && info.bad == 0 && info.unknown == 0);
    free(text);
    settings_defaults(&back);
    settings_from_text(&back, "[vr]\nmouse_mode = relative\n", &info);
    CHECK(back.mouse_switching == 1);
    settings_from_text(&back, "[vr]\nmouse_switching = sometimes\n", &info);
    CHECK(back.mouse_switching == 1 && info.bad == 1);
    settings_from_text(&back, "[vr]\nmouse_switching = off\n", &info);
    CHECK(back.mouse_switching == 0 && info.bad == 0);
    CHECK(settings_find("vr.mouse_switching") != NULL);
}

// Native (lane laser-mouse): config.keep.ini. 1.3.3 and 1.3.4 save config.ini from their own table, so
// mouse_switching is gone from it after they save; the copy beside it gives it back, and config.ini wins
// whenever it has a line for the key, set or commented out
static char* without_lines(const char* text, const char* what) {   // what an older version's save writes
    char* out = malloc(strlen(text) + 1);
    size_t o = 0;
    for (const char* p = text; *p;) {
        const char* eol = strchr(p, '\n');
        size_t n = eol ? (size_t)(eol - p) + 1 : strlen(p);
        int drop = 0;
        for (size_t i = 0; i + strlen(what) <= n && !drop; i++) drop = strncmp(p + i, what, strlen(what)) == 0;
        if (!drop) { memcpy(out + o, p, n); o += n; }
        p += n;
    }
    out[o] = 0;
    return out;
}
static void test_keep_file(void) {
    char buf[600];
    CHECK(strcmp(settings_keep_path("/a/b/config.ini", buf, sizeof buf), "/a/b/config.keep.ini") == 0);
    CHECK(strcmp(settings_keep_path("config.ini", buf, sizeof buf), "config.keep.ini") == 0);
    CHECK(strcmp(settings_keep_path("/a/myconfig.ini", buf, sizeof buf), "/a/myconfig.ini.keep") == 0);
    Settings s, back;
    settings_defaults(&s);
    CHECK(!settings_keep_needed(&s));
    s.mouse_switching = 0;
    CHECK(settings_keep_needed(&s));
    char* keep = settings_keep_to_text(&s);
    CHECK(keep != NULL && strstr(keep, "\n[vr]\nmouse_switching = false\n") != NULL);
    char* text = settings_to_text(&s);
    // an older version's save: no line for the key at all, so the keep file's value comes back
    char* old = without_lines(text, "mouse_switching");
    CHECK(strstr(old, "mouse_switching") == NULL && strstr(old, "[vr]") != NULL);
    settings_defaults(&back);
    settings_from_text(&back, old, NULL);
    CHECK(back.mouse_switching == 1);
    CHECK(settings_keep_from_text(&back, old, keep) == 1 && back.mouse_switching == 0);
    // config.ini set: it wins over the keep file. (1.4.0: these texts have no line for cpu_all_cores, the other kept
    // key, so the keep file's copy of it, at its default, is taken too: one more each; lane hdr10: and [stream]
    // ten_bit, hdr, hdr_white, hdr_black and hdr_saturation, five more; lane flatfix2: [network] hotspot_off; lane vrrate: [display] vr_rate_restart; [stream] microphone)
    settings_defaults(&back);
    settings_from_text(&back, "[vr]\nmouse_switching = true\n", NULL);
    CHECK(settings_keep_from_text(&back, "[vr]\nmouse_switching = true\n", keep) == 9 && back.mouse_switching == 1);
    // commented out at its default (the user turned it back on in 1.4.0): config.ini wins too
    settings_defaults(&back);
    CHECK(settings_keep_from_text(&back, "[vr]\n#mouse_switching = true\n", keep) == 9 && back.mouse_switching == 1);
    CHECK(settings_keep_from_text(&back, "[vr]\n  ;  MOUSE_SWITCHING= true\n", keep) == 9 && back.mouse_switching == 1);
    // a doc line that only names it in its text is no line for it
    CHECK(settings_keep_from_text(&back, "[vr]\n# mouse_switching: off pins the mouse\n", keep) == 10 && back.mouse_switching == 0);
    CHECK(back.cpu_all_cores == 1);
    // nothing to take: no keep file, an empty one, a bad value, the key in the wrong section
    settings_defaults(&back);
    CHECK(settings_keep_from_text(&back, old, NULL) == 0 && back.mouse_switching == 1);
    CHECK(settings_keep_from_text(&back, old, "") == 0 && back.mouse_switching == 1);
    CHECK(settings_keep_from_text(&back, old, "[vr]\nmouse_switching = sometimes\n") == 0 && back.mouse_switching == 1);
    CHECK(settings_keep_from_text(&back, old, "[stream]\nmouse_switching = false\n") == 0 && back.mouse_switching == 1);
    CHECK(settings_keep_from_text(&back, old, "[vr]\n#mouse_switching = false\n") == 0 && back.mouse_switching == 1);
    free(keep);
    free(text);

    // The files: 1.4.0 saves (both written), an older version saves config.ini (the line gone, the keep
    // file untouched), 1.4.0 reads both back
    char tmpl[] = "/tmp/mlxr-keep-test-XXXXXX";
    char* dir = mkdtemp(tmpl);
    CHECK(dir != NULL);
    if (!dir) { free(old); return; }
    char path[512], kp[600];
    snprintf(path, sizeof path, "%s/config.ini", dir);
    settings_keep_path(path, kp, sizeof kp);
    struct stat st;
    CHECK(settings_save(&s, path) == 0 && stat(kp, &st) == 0);
    char ktmp[700];
    snprintf(ktmp, sizeof ktmp, "%s.tmp", kp);
    CHECK(stat(ktmp, &st) != 0);
    FILE* f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f) { fputs(old, f); fclose(f); }
    SettingsLoadInfo info;
    settings_defaults(&back);
    CHECK(settings_load(&back, path, &info) == 0 && back.mouse_switching == 0 && info.kept == 1);
    // and saved again by 1.4.0, config.ini has it once more
    CHECK(settings_save(&back, path) == 0);
    settings_defaults(&back);
    CHECK(settings_load(&back, path, &info) == 0 && back.mouse_switching == 0 && info.kept == 0);
    // turned back on: the keep file goes, and an older version's save leaves it on
    back.mouse_switching = 1;
    CHECK(settings_save(&back, path) == 0 && stat(kp, &st) != 0);
    settings_defaults(&back);
    back.mouse_switching = 0;
    settings_defaults(&back);
    CHECK(settings_load(&back, path, &info) == 0 && back.mouse_switching == 1 && info.kept == 0);
    // a keep file that cannot be written does not fail the save
    CHECK(mkdir(kp, 0755) == 0);
    CHECK(settings_save(&s, path) == 0);
    rmdir(kp);
    unlink(ktmp);
    unlink(path);
    rmdir(dir);
    free(old);
}

// Native (1.4.0): Use all CPU cores, on unless somebody turned it off; missing or unreadable is on; an Off choice is
// kept in config.keep.ini over an older version's save of config.ini
static void test_cpu_all_cores(void) {
    Settings s, back;
    SettingsLoadInfo info;
    SessionToggles t;
    settings_defaults(&s);
    session_from_settings(&s, &t);
    CHECK(s.cpu_all_cores == 1 && settings_option_cell(&s, &t, COG_OPTION_CPU_CORES) == 1);
    CHECK(!settings_keep_needed(&s));
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#cpu_all_cores = true\n") != NULL);
    free(text);
    s.cpu_all_cores = 0;
    CHECK(settings_option_cell(&s, &t, COG_OPTION_CPU_CORES) == 0 && settings_keep_needed(&s));
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\ncpu_all_cores = false\n") != NULL);
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    CHECK(back.cpu_all_cores == 0 && info.bad == 0 && info.unknown == 0);
    char* keep = settings_keep_to_text(&s);
    CHECK(keep != NULL && strstr(keep, "\n[display]\ncpu_all_cores = false\n") != NULL);
    // an older version's save: no line for it at all, so the keep file's Off comes back; a line in config.ini wins
    char* old = without_lines(text, "cpu_all_cores");
    CHECK(strstr(old, "cpu_all_cores") == NULL);
    settings_defaults(&back);
    settings_from_text(&back, old, NULL);
    CHECK(back.cpu_all_cores == 1);
    CHECK(settings_keep_from_text(&back, old, keep) >= 1 && back.cpu_all_cores == 0);
    settings_defaults(&back);
    CHECK(settings_keep_from_text(&back, "[display]\n#cpu_all_cores = true\n", keep) >= 0 && back.cpu_all_cores == 1);
    free(old);
    free(keep);
    free(text);
    settings_defaults(&back);
    settings_from_text(&back, "[display]\nfoveated = on\n", &info);
    CHECK(back.cpu_all_cores == 1);
    settings_from_text(&back, "[display]\ncpu_all_cores = sometimes\n", &info);
    CHECK(back.cpu_all_cores == 1 && info.bad == 1);
    settings_from_text(&back, "[display]\ncpu_all_cores = off\n", &info);
    CHECK(back.cpu_all_cores == 0 && info.bad == 0);
    CHECK(settings_find("display.cpu_all_cores") != NULL);
}

// Native (lane flatfix2): [network] hotspot_off, on by default, kept beside config.ini for 1.3.3 / 1.3.4 saves
static void test_hotspot_off(void) {
    Settings s, back;
    settings_defaults(&s);
    CHECK(s.hotspot_off == 1 && !settings_keep_needed(&s));
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n[network]\n") != NULL && strstr(text, "\n#hotspot_off = true\n") != NULL);
    free(text);
    s.hotspot_off = 0;
    CHECK(settings_keep_needed(&s));
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nhotspot_off = false\n") != NULL);
    settings_defaults(&back);
    SettingsLoadInfo info;
    settings_from_text(&back, text, &info);
    CHECK(back.hotspot_off == 0 && info.bad == 0 && info.unknown == 0);
    char* keep = settings_keep_to_text(&s);
    CHECK(keep != NULL && strstr(keep, "\n[network]\nhotspot_off = false\n") != NULL);
    char* old = without_lines(text, "hotspot_off");
    settings_defaults(&back);
    settings_from_text(&back, old, NULL);
    CHECK(back.hotspot_off == 1);
    CHECK(settings_keep_from_text(&back, old, keep) >= 1 && back.hotspot_off == 0);
    CHECK(settings_find("network.hotspot_off") != NULL);
    free(old);
    free(keep);
    free(text);
}

// Native (lane hdr10): [stream] ten_bit and hdr, off by default, kept beside config.ini for 1.3.3 / 1.3.4 saves
static void test_ten_bit_keys(void) {
    Settings s, back;
    SettingsLoadInfo info;
    settings_defaults(&s);
    CHECK(s.ten_bit == 0 && s.hdr == 0 && !settings_keep_needed(&s));
    char* text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\n#ten_bit = false\n") != NULL && strstr(text, "\n#hdr = false\n") != NULL &&
          strstr(text, "\n#hdr_white = 0\n") != NULL && strstr(text, "\n#hdr_black = 0\n") != NULL &&
          strstr(text, "\n#hdr_saturation = 100\n") != NULL);
    free(text);
    s.ten_bit = 1;
    s.hdr = 1;
    s.hdr_white = 300;
    s.hdr_black = -2;
    s.hdr_saturation = 120;
    CHECK(settings_keep_needed(&s));
    text = settings_to_text(&s);
    CHECK(text != NULL && strstr(text, "\nten_bit = true\n") != NULL && strstr(text, "\nhdr = true\n") != NULL &&
          strstr(text, "\nhdr_white = 300\n") != NULL && strstr(text, "\nhdr_black = -2\n") != NULL);
    settings_defaults(&back);
    settings_from_text(&back, text, &info);
    CHECK(back.ten_bit == 1 && back.hdr == 1 && back.hdr_white == 300 && back.hdr_black == -2 && back.hdr_saturation == 120 &&
          info.bad == 0 && info.unknown == 0);
    char* keep = settings_keep_to_text(&s);
    CHECK(keep != NULL &&
          strstr(keep, "\n[stream]\nten_bit = true\nhdr = true\nhdr_white = 300\nhdr_black = -2\nhdr_saturation = 120\n") != NULL);
    // an older version's save drops both lines: the keep file brings them back
    char* old1 = without_lines(text, "ten_bit");
    char* old2 = without_lines(old1, "hdr =");
    char* old3 = without_lines(old2, "hdr_white =");
    char* old4 = without_lines(old3, "hdr_black =");
    char* old = without_lines(old4, "hdr_saturation =");
    settings_defaults(&back);
    settings_from_text(&back, old, NULL);
    CHECK(back.ten_bit == 0 && back.hdr == 0);
    CHECK(settings_keep_from_text(&back, old, keep) >= 5 && back.ten_bit == 1 && back.hdr == 1 && back.hdr_white == 300 &&
          back.hdr_black == -2 && back.hdr_saturation == 120);
    free(old1);
    free(old2);
    free(old3);
    free(old4);
    free(old);
    free(keep);
    free(text);
    CHECK(settings_find("stream.ten_bit") != NULL && settings_find("stream.hdr") != NULL &&
          settings_find("stream.hdr_white") != NULL && settings_find("stream.hdr_black") != NULL &&
          settings_find("stream.hdr_saturation") != NULL);
}

int main(void) {
    test_ten_bit_keys();
    test_hotspot_off();
    test_aspect_ratio();
    test_surroundings();
    test_follow_and_lock_settings();
    test_layouts();
    test_looks();
    test_looks_damaged();
    test_looks_profile();
    test_screen_size_versions();
    test_screen_size_at_the_cap();
    test_screen_size_held();
    test_defaults();
    test_stats_style();
    test_shortcut_wording();
    test_input_row_wording();
    test_table_covers_readme();
    test_round_trip();
    test_defaults_commented_out();
    test_clamping();
    test_network_path();
    test_session_limits();
    test_path_bitrates();
    test_rfi_idr_ms();
    test_failover();
    test_tolerant();
    test_removed_keys();
    test_bitrate_ceiling();
    test_notices();
    test_click_and_scroll();
    test_cards_settings();
    test_lightgun_and_gyro();
    test_head_look();
    test_opentrack();
    test_pointer_source();
    test_head_point_never_by_itself();
    test_assist_dot_size();
    test_assist_dwell_style();
    test_mouse_mode_back_as_guide();
    test_mouse_speed();
    test_reverse_scroll();
    test_pad_trackpad();
    test_pad_tune();
    test_gyro_mouse();
    test_controller_model();
    test_cog_tab();
    test_stereo_source();
    test_depth_source_default();
    test_foveated();
    test_mouse_switching();
    test_steam_controller();
    test_cpu_all_cores();
    test_keep_file();
    test_files();
    test_sliders();
    return checksDone("ui_settings");
}
