// See settings.h. GPLv3.
#include "settings.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "xr_layout.h"
#include "xr_shared.h"
#include "xr_cards.h"
#include "xr_lightgun.h"
#include "xr_opentrack.h"
#include "xr_dwell.h"
#include "xr_access.h"
#include "xr_radial.h"
#include "xr_headaim.h"
#include "xr_onehand.h"   // native (lane onehand-160)
#include "xr_gamepad.h"
#include "xr_gyromouse.h"
#include "xr_motionaim.h"
#include "xr_padgyro.h"
#include "xr_padmouse.h"
#include "xr_scroll.h"   // native (lane ft-aim): STICK_MOUSE_SPEED_
#include "xr_steamctl.h"
#include "ui_strings.h"
#include "ui_strings_i18n.inc"   // UI_I18N_LANGS only (the tables are ui_strings.c's)

// Where the tilt and rotate tracks clip to level, in radians (xr_renderer.h:
// COG_TILT_SNAP, COG_ROLL_SNAP)
#define COG_TILT_SNAP_RAD 0.0388f
#define COG_ROLL_SNAP_RAD 0.0873f

// Native (lane aspect-ratio): the six 16:9 sizes first, in the order a number in an older file means, then
// the other shapes' real monitor sizes, then custom. SETTINGS_RESOLUTION_PRESETS has the same order.
#define RES_LEGACY_COUNT 6
#define RES_PRESETS(X) \
    X(SETTINGS_ASPECT_16_9, 640, 360, "360p") X(SETTINGS_ASPECT_16_9, 854, 480, "480p") \
    X(SETTINGS_ASPECT_16_9, 1280, 720, "720p") X(SETTINGS_ASPECT_16_9, 1920, 1080, "1080p") \
    X(SETTINGS_ASPECT_16_9, 2560, 1440, "1440p") X(SETTINGS_ASPECT_16_9, 3840, 2160, "4K") \
    X(SETTINGS_ASPECT_4_3, 640, 480, "480p") X(SETTINGS_ASPECT_4_3, 800, 600, "600p") \
    X(SETTINGS_ASPECT_4_3, 1024, 768, "768p") X(SETTINGS_ASPECT_4_3, 1280, 960, "960p") \
    X(SETTINGS_ASPECT_4_3, 1600, 1200, "1200p") X(SETTINGS_ASPECT_4_3, 2048, 1536, "1536p") \
    X(SETTINGS_ASPECT_16_10, 1280, 800, "800p") X(SETTINGS_ASPECT_16_10, 1440, 900, "900p") \
    X(SETTINGS_ASPECT_16_10, 1680, 1050, "1050p") X(SETTINGS_ASPECT_16_10, 1920, 1200, "1200p") \
    X(SETTINGS_ASPECT_16_10, 2560, 1600, "1600p") X(SETTINGS_ASPECT_16_10, 3840, 2400, "2400p") \
    X(SETTINGS_ASPECT_21_9, 2560, 1080, "1080p") X(SETTINGS_ASPECT_21_9, 3440, 1440, "1440p") \
    X(SETTINGS_ASPECT_21_9, 3840, 1600, "1600p") X(SETTINGS_ASPECT_21_9, 5120, 2160, "2160p") \
    X(SETTINGS_ASPECT_32_9, 3840, 1080, "1080p") X(SETTINGS_ASPECT_32_9, 5120, 1440, "1440p") \
    X(SETTINGS_ASPECT_32_9, 7680, 2160, "2160p")
#define RES_NAME(a, w, h, l) #w "x" #h,
#define RES_ENTRY(a, w, h, l) { a, w, h, l },
const char* const SETTINGS_RESOLUTIONS[] = { RES_PRESETS(RES_NAME) "custom" };
const int SETTINGS_RESOLUTION_COUNT = (int)(sizeof(SETTINGS_RESOLUTIONS) / sizeof(SETTINGS_RESOLUTIONS[0]));
const int SETTINGS_RESOLUTION_CUSTOM = (int)(sizeof(SETTINGS_RESOLUTIONS) / sizeof(SETTINGS_RESOLUTIONS[0])) - 1;
const SettingsResolution SETTINGS_RESOLUTION_PRESETS[] = { RES_PRESETS(RES_ENTRY) };
#define RES_PRESET_COUNT ((int)(sizeof(SETTINGS_RESOLUTION_PRESETS) / sizeof(SETTINGS_RESOLUTION_PRESETS[0])))
_Static_assert(sizeof(SETTINGS_RESOLUTIONS) / sizeof(SETTINGS_RESOLUTIONS[0]) == RES_PRESET_COUNT + 1, "one name per preset, then custom");
// Native (lane screens-160): [screen] split, xr_split.h SPLIT_*
static const char* const SPLIT_NAMES[] = { "off", "two", "three", "wide-centre" };
// Native (lane detect-160): [screen] shape, xr_layout.h PICTURE_SHAPE_*
static const char* const SHAPE_NAMES[] = { "auto", "4:3", "16:10", "16:9", "21:9", "32:9" };
_Static_assert(sizeof(SHAPE_NAMES) / sizeof(SHAPE_NAMES[0]) == PICTURE_SHAPE_COUNT, "shape names follow PICTURE_SHAPE_");
// [stream] aspect: SETTINGS_ASPECT_*
static const char* const ASPECT_NAMES[] = { "4:3", "16:9", "16:10", "21:9", "32:9" };
_Static_assert(sizeof(ASPECT_NAMES) / sizeof(ASPECT_NAMES[0]) == SETTINGS_ASPECT_COUNT, "aspect names follow SETTINGS_ASPECT_");
// Native (lane refresh): 144, the Frame's fastest display rate, added at the end
const int SETTINGS_FPS[] = { 30, 60, 72, 90, 120, 144 };
const int SETTINGS_FPS_COUNT = 6;

static const char* const FPS_NAMES[] = { "30", "60", "72", "90", "120", "144" };
static const char* const CODEC_NAMES[] = { "auto", "av1", "hevc", "h264" };
static const char* const NETWORK_NAMES[] = { "auto", "home", "adapter", "usb" };
static const char* const FAILOVER_NAMES[] = { "off", "on" };
static const char* const TOGGLE_NAMES[] = { "menu_grip", "sticks", "triggers_grips" };
static const char* const AIMHAND_NAMES[] = { "right", "left" };   // native (lane ft-aim)
_Static_assert(sizeof(AIMHAND_NAMES) / sizeof(AIMHAND_NAMES[0]) == MOTION_AIM_HAND_COUNT, "motion_aim_hand names follow MOTION_AIM_HAND_");
static const char* const PADSTART_NAMES[] = { "pointer", "gamepad" };   // native (lane ft-aim)
_Static_assert(sizeof(PADSTART_NAMES) / sizeof(PADSTART_NAMES[0]) == PAD_START_COUNT, "controllers_start names follow PAD_START_");
static const char* const RUMBLEMIX_NAMES[] = { "both", "split" };
static const char* const PADGRIP_NAMES[] = { "bumpers", "none", "stick_clicks" };
static const char* const PADCURVE_NAMES[] = { "linear", "precise", "fast" };
_Static_assert(sizeof(PADCURVE_NAMES) / sizeof(PADCURVE_NAMES[0]) == PAD_CURVE_COUNT, "pad_curve names follow PAD_CURVE_");
static const char* const GYROMOUSE_NAMES[] = { "off", "on", "trigger" };
_Static_assert(sizeof(GYROMOUSE_NAMES) / sizeof(GYROMOUSE_NAMES[0]) == GYRO_MOUSE_COUNT, "gyro_mouse names follow GYRO_MOUSE_");
static const char* const PADTRACKPAD_NAMES[] = { "gamepad", "mouse" }; // PAD_TRACKPAD_ (input/trackpad.h)
static const char* const PADMOUSECHORD_NAMES[] = { "start_hold", "start_back", "off" };
static const char* const PADMOUSESCROLL_NAMES[] = { "right", "left", "none" };
static const char* const PADARB_NAMES[] = { "pointer", "also_gamepad", "sleep" };
static const char* const PADCARD_NAMES[] = { "auto", "on", "off" };
_Static_assert(sizeof(PADCARD_NAMES) / sizeof(PADCARD_NAMES[0]) == PADCARD_MODES, "pad_card names follow PADCARD_");
// Native (lane wave2-lightgun-gyro): LIGHTGUN_ and PAD_GYRO_ in xr_lightgun.h and xr_padgyro.h
// Native (lane wave4-headinput): POINTER_SOURCE_ in xr_dwell.h
static const char* const POINTER_SOURCE_NAMES[] = { "controller", "head", "gaze" };
_Static_assert(sizeof(POINTER_SOURCE_NAMES) / sizeof(POINTER_SOURCE_NAMES[0]) == POINTER_SOURCE_COUNT, "pointer_source names follow POINTER_SOURCE_");
// Native (lane headinput-finish): MOUSE_MODE_ in xr_headaim.h
// Native (lane radial-dwell): [vr] assist_dwell_style
static const char* const DWELL_STYLE_NAMES[] = { "simple", "radial" };
_Static_assert(sizeof(DWELL_STYLE_NAMES) / sizeof(DWELL_STYLE_NAMES[0]) == DWELL_STYLE_COUNT, "assist_dwell_style names follow DWELL_STYLE_");

static const char* const STEAMCTL_NAMES[] = { "off", "tracked", "gyro" };
_Static_assert(sizeof(STEAMCTL_NAMES) / sizeof(STEAMCTL_NAMES[0]) == SC_POINTER_COUNT, "steam_controller_pointer names follow SC_POINTER_");
static const char* const POINT_HAND_NAMES[] = { "either", "right", "left" };   // native (lane onehand-160)
_Static_assert(sizeof(POINT_HAND_NAMES) / sizeof(POINT_HAND_NAMES[0]) == POINT_HAND_COUNT, "point_hand names follow POINT_HAND_");
static const char* const MOUSE_MODE_NAMES[] = { "absolute", "relative" };
_Static_assert(sizeof(MOUSE_MODE_NAMES) / sizeof(MOUSE_MODE_NAMES[0]) == MOUSE_MODE_COUNT, "mouse_mode names follow MOUSE_MODE_");
static const char* const LIGHTGUN_NAMES[] = { "auto", "on", "off" };
_Static_assert(sizeof(LIGHTGUN_NAMES) / sizeof(LIGHTGUN_NAMES[0]) == LIGHTGUN_COUNT, "lightgun names follow LIGHTGUN_");
static const char* const PADGYRO_NAMES[] = { "off", "controller", "head" };
_Static_assert(sizeof(PADGYRO_NAMES) / sizeof(PADGYRO_NAMES[0]) == PAD_GYRO_COUNT, "pad_gyro names follow PAD_GYRO_");
static const char* const PADGYRO_RATCHET_NAMES[] = { "always", "stick_touch" };
_Static_assert(sizeof(PADGYRO_RATCHET_NAMES) / sizeof(PADGYRO_RATCHET_NAMES[0]) == PAD_GYRO_RATCHET_COUNT, "pad_gyro_ratchet names follow PAD_GYRO_RATCHET_");
static const char* const ENV_NAMES[] = { "auto", "passthrough", "void", "home_theater",
                                         "grand_cinema", "synthwave" };
static const int ENV_IDS[] = { ENV_ID_NONE, ENV_ID_PASSTHROUGH, ENV_ID_VOID, ENV_ID_HOME_THEATER,
                               ENV_ID_GRAND_CINEMA, ENV_ID_SYNTHWAVE };
static const char* const DEPTH_NAMES[] = { "zipdepth", "off", "flat", "ramp", "blob",
                                           "eyetest", "shifttest", "zipdepth-light", "edgepad" };
_Static_assert(DEPTH_SOURCE_LIGHT == 7, "zipdepth-light is DEPTH_NAMES[7]");
_Static_assert(DEPTH_SOURCE_EDGEPAD == 8, "edgepad is DEPTH_NAMES[8]");
// Legacy numeric depth_source indices, 1.4.0's: 0 zipdepth, 1 midas (-> zipdepth), 2 off,
// 3..7 test patterns, 8 zipdepth-int8 (-> zipdepth-light).
static const int DEPTH_OLD_INDEX[] = { DEPTH_SOURCE_FULL, DEPTH_SOURCE_FULL, 1, 2, 3, 4, 5, 6, DEPTH_SOURCE_LIGHT };
// STEREO_SOURCE_*
static const char* const SOURCE3D_NAMES[] = { "depth", "sbs", "top-bottom" };
_Static_assert(sizeof(SOURCE3D_NAMES) / sizeof(SOURCE3D_NAMES[0]) == STEREO_SOURCE_COUNT, "stereo_source names follow STEREO_SOURCE_");
static const char* const ENVRES_NAMES[] = { "low", "standard", "high", "ultra" };
static const char* const NOTICES_NAMES[] = { "all", "important", "off" };
static const char* const STEADY_NAMES[] = { "off", "normal", "steady" };
static const char* const LOG_NAMES[] = { "off", "basic", "verbose" };
static const char* const KBLAYOUT_NAMES[] = { "compact", "full" };
static const char* const COGTAB_NAMES[] = { "screen", "display", "3d", "picture", "accessibility", "about" };
_Static_assert(sizeof(COGTAB_NAMES) / sizeof(COGTAB_NAMES[0]) == COG_FILE_TABS, "the file's tab names (xr_layout.h cogTabToFile)");
static const char* const ACCENT_KEYS_NAMES[] = { "text", "compose" };   // native (lane hosttext-160)
static const char* const KEYMAP_NAMES[] = { "qwerty", "azerty", "qwertz", "russian", "ukrainian", "korean", "japanese" };
static const char* const STATS_STYLE_NAMES[] = { "full", "hud", "lite", "graphs" };
static const char* const STATS_POS_NAMES[] = { "front", "left", "right", "both" };   // native (lane stats-view)
static const char* const STATS_WRIST_NAMES[] = { "back", "inside" };
static const char* const PC_KEYS_POS_NAMES[] = { "panel", "wrist", "floating" };   // native (lane deck-160)
static const char* const PC_KEYS_WRIST_NAMES[] = { "left", "right" };   // native (lane pckeys-160)
static const char* const KEYBOARD_NAMES[] = { "moonlight", "steam", "full_keyboard" };   // native (lane steamkb-160)
// [ui] language: auto, then ui_strings.h's languages in their order (English first)
#define LANG_NAME(ident, code, name, script) code,
static const char* const LANGUAGE_NAMES[] = { "auto", "en", UI_I18N_LANGS(LANG_NAME) };
#undef LANG_NAME
static const char* const SHARP_NAMES[] = { "off", "normal", "quality" };
// Native (1.3.4): FOVEATED_*
static const char* const FOVEATED_NAMES[] = { "auto", "on", "off" };
// CONTROLLER_MODEL_*: 1 is what the old on/off switch's true meant
static const char* const MODEL_NAMES[] = { "off", "frame", "gun", "custom" };
// Native (lane fix-polish): the numbers controller_model had before the generic controller went:
// 0 off, 1 frame, 2 generic (now the Frame's), 3 gun, 4 custom. A file that says a number means these.
static const int MODEL_OLD_INDEX[] = { CONTROLLER_MODEL_OFF, CONTROLLER_MODEL_FRAME, CONTROLLER_MODEL_FRAME,
                                       CONTROLLER_MODEL_GUN, CONTROLLER_MODEL_CUSTOM };
_Static_assert(sizeof(MODEL_NAMES) / sizeof(MODEL_NAMES[0]) == CONTROLLER_MODEL_COUNT, "controller_model names follow CONTROLLER_MODEL_");

#define NAMES(a) (a), (int)(sizeof(a) / sizeof((a)[0]))
#define NONAMES NULL, 0
#define F(f) offsetof(Settings, f)

#define DB(sec, key, field, def, doc) { sec, key, SET_BOOL, F(field), 0, 1, def, NONAMES, NULL, 0, doc }
#define DI(sec, key, field, lo, hi, def, doc) { sec, key, SET_INT, F(field), lo, hi, def, NONAMES, NULL, 0, doc }
#define DE(sec, key, field, names, def, doc) { sec, key, SET_ENUM, F(field), 0, (int)(sizeof(names) / sizeof((names)[0])) - 1, def, NAMES(names), NULL, 0, doc }
#define DS(sec, key, field, sdef, doc) { sec, key, SET_STR, F(field), 0, 0, 0, NONAMES, sdef, sizeof(((Settings*)0)->field), doc }

// more rows than any room has; rooms/room_logic clamps to the room's own
#define ROOM_SEAT_SETTING_MAX 16
#define ROOMF(n, env) \
    DI("rooms", "room_" #env "_brightness", room[n].brightness, ROOM_BRIGHTNESS_MIN, ROOM_BRIGHTNESS_MAX, 0, "Room tab: brightness in hundredths of the room as baked (room_brightness_" #env ")"), \
    DB("rooms", "room_" #env "_glow", room[n].glow, 0, "Room tab: glow on (room_glow_" #env ")"), \
    DI("rooms", "room_" #env "_light", room[n].light, ROOM_LIGHT_MIN, ROOM_LIGHT_MAX, ROOM_LIGHT_DEFAULT, "Room tab: light level in hundredths (room_light_" #env ")"), \
    DI("rooms", "room_" #env "_screen", room[n].screen, ROOM_SCREEN_MIN, ROOM_SCREEN_MAX, 100, "Screen tab's Size in a room: picture size, percent of the room's screen (room_screen_" #env ")"), \
    DI("rooms", "room_" #env "_seat", room[n].seat, 0, ROOM_SEAT_SETTING_MAX, 0, "Room tab: seat row from the front, 0 the room's own seat; past the back row is the back row (native). Home Theater: 1 left, 2 right, 0 the middle")

static const SettingDesc TABLE[] = {
    // stream
    DS("stream", "host", host, "", "address of the host PC last used"),
    DS("stream", "app", app, "", "name of the host app last launched (empty: ask)"),
    DE("stream", "aspect", aspect, ASPECT_NAMES, SETTINGS_ASPECT_16_9, "native: Aspect ratio, the shape of the resolution list (4:3 Standard, 16:9 Widescreen, 16:10, 21:9 Ultrawide, 32:9 Super Ultrawide); a preset resolution sets it to its own"),
    DE("stream", "resolution", resolution, SETTINGS_RESOLUTIONS, 4, "list_resolution; 1440p on a headset, 4K is one entry away. Any width x height reads: a preset when it is one, else custom; a number is one of the first six (older files)"),
    DI("stream", "custom_width", custom_width, 256, 8192, 2560, "native: the Custom resolution's width, with resolution = custom"),
    DI("stream", "custom_height", custom_height, 256, 8192, 1440, "native: the Custom resolution's height, with resolution = custom"),
    DE("stream", "fps", fps, FPS_NAMES, 3, "list_fps; the stream never goes above the display's rate (SteamVR's per-app setting: 72, 90, 120 or 144)"),
    DI("stream", "bitrate_kbps", bitrate_kbps, 0, MLXR_BITRATE_MAX_KBPS, 0, "seekbar_bitrate_kbps; 0 follows resolution and frame rate, else 500..500000 (the flat launcher's custom bitrate goes to 500 Mbps)"),
    DE("stream", "codec", codec, CODEC_NAMES, 0, "list_video_format: auto, av1, hevc, h264"),
    DB("stream", "virtual_surround", virtual_surround, 0, "checkbox_vr_virtual_surround: place stereo, 5.1 and 7.1 speakers around you, held to the screen as you turn"),
    DB("stream", "microphone", microphone, 0, "native: send the headset microphone to the PC (Artemis/Apollo negotiated Opus stream into Steam Streaming Microphone)"),
    DE("stream", "network_path", network_path, NETWORK_NAMES, 0, "native: which link reaches the PC: auto (probe all), home (Wi-Fi), adapter (Steam Frame Wireless Adapter) or usb (a USB cable between the headset and the PC); the --network flag and MLXR_NETWORK override it"),
    DB("stream", "vpn_only_away", vpn_only_away, 1, "native: true = a VPN address of the PC (100.64.0.0/10, fd7a:115c:a1e0::/48, an address reached through a VPN interface such as wg0 or tun0) is used only when the PC answers on none of its direct addresses (away from home); false = whichever address scores best"),
    DI("stream", "doff_disconnect", doff_disconnect, 0, 3600, 60, "native: seconds with the headset off before the stream is disconnected, leaving the host's app running; 0 never. The sound mutes and the input is let go the moment it comes off, and putting it back on within the time carries on"),
    DI("stream", "idle_disconnect", idle_disconnect, 0, 1440, 0, "native: minutes without any input (controllers, hands, keyboard, mouse, pads) before the stream is disconnected, leaving the host's app running; 0 never"),
    DI("stream", "bitrate_wifi", bitrate_wifi, 0, MLXR_BITRATE_MAX_KBPS, 0, "native: start bitrate in kbps when the stream goes over Wi-Fi; 0 uses the launcher's bitrate, else 500..500000 (a stream's bitrate cannot change once it runs, so this is chosen at the start, for the path Automatic or the Network connection setting picked)"),
    DI("stream", "bitrate_adapter", bitrate_adapter, 0, MLXR_BITRATE_MAX_KBPS, 0, "native: the same for the Steam Frame Wireless Adapter; 0 uses the launcher's bitrate"),
    DI("stream", "bitrate_wired", bitrate_wired, 0, MLXR_BITRATE_MAX_KBPS, 0, "native: the same for a wired network (the headset's ethernet); 0 uses the launcher's bitrate"),
    DI("stream", "bitrate_usb", bitrate_usb, 0, MLXR_BITRATE_MAX_KBPS, 0, "native: the same for the USB cable; 0 uses the launcher's bitrate"),
    DI("stream", "rfi_idr_ms", rfi_idr_ms, 0, 5000, 500, "native: after lost video, the headset asks the PC for a full (IDR) frame at most once in this many ms; a full frame is large, and asked for again while the Wi-Fi is still losing packets it makes the stall longer. 0 no limit"),
    DE("stream", "failover", failover, FAILOVER_NAMES, 0, "native: on = when the video keeps losing packets on the link it started on, move the stream to another link that measured clearly better at its start (never to one that was not there, at most once in 5 minutes, only when network_path is auto). Off by default: it is not measured on the Frame yet"),
    DI("stream", "failover_burst_ms", failover_burst_ms, 500, 9000, 3000, "native: with failover on, how many ms of lost video within 10 s make the stream leave its link (3000)"),
    DB("stream", "ten_bit", ten_bit, 0, "native: true = ask the PC for 10-bit video (HEVC Main10, and AV1 Main10 where AV1 is offered): less banding in dark gradients, dithered to the screen's 8 bits. Only with hardware decoding on a headset whose GPU passed the 10-bit check; read at the stream's start, and the GPU part at the app's start. A PC whose display is in HDR sends HDR then, which is tone mapped. MLXR_TEN_BIT=0, 1 or 2 overrides this and hdr"),
    DB("stream", "hdr", hdr, 0, "native: true = 10-bit video and ask the PC for HDR too (hdrMode=1 at launch: Apollo and Vibepollo switch their display to HDR); HDR is tone mapped to the headset's SDR screen (BT.2390, after FramePlayerX)"),
    DI("stream", "hdr_white", hdr_white, 0, HDR_WHITE_MAX, HDR_WHITE_AUTO, "native: Picture tab HDR brightness: paper white in nits as games use it, 80 to 480, higher brighter (200 is the reference); 0 Auto: the PC's SDR white is measured from the picture (the level a Windows HDR desktop draws SDR content at) and shown where 200 nits is. At once"),
    DI("stream", "hdr_black", hdr_black, HDR_BLACK_MIN, HDR_BLACK_MAX, 0, "native: Picture tab Black level for HDR: -50 crushes shadows, +50 lifts them (a smooth toe, -5 to +5 gentle), black and white stay. At once"),
    DI("stream", "hdr_saturation", hdr_saturation, HDR_SATURATION_MIN, HDR_SATURATION_MAX, HDR_SATURATION_DEFAULT, "native: Picture tab HDR saturation, percent (0 to 150), keeping hue (after the gamut compression). At once"),
    DB("stream", "reconnect_longer", reconnect_longer, 0, "native: true = after a lost connection, keep trying to reconnect for about a minute (eight tries, the gaps growing) before the stream ends; false = two tries, within ten seconds"),
    DB("stream", "reconnect_wake", reconnect_wake, 0, "native: true = with reconnect_longer, send the PC a Wake-on-LAN packet once, after the first try it does not answer"),
    DB("stream", "lower_bitrate_offer", lower_bitrate_offer, 1, "native: true = when a dropped stream cannot be reconnected and the PC still runs the app, offer one more try at half the bitrate (not under 10 Mbps), for that stream only; nothing is saved"),
    // network (native, lane flatfix2)
    DB("network", "hotspot_off", hotspot_off, 1, "native: Picture tab Wi-Fi adapter hotspot off while streaming: when a stream goes over a Wi-Fi network and nothing is connected to the Frame's hotspot (the Steam Frame Wireless Adapter's), it is turned off for the stream and back on when the stream ends; it shares the Wi-Fi radio and makes the picture stall"),
    // TODO(PLAN 6.4): auto_desktop (open the host's Desktop app without the app list) comes
    // back when something reads it. Dropped with vr_mode, check_updates, language,
    // doff_grace, audio_config and frame_pacing (the last two the launcher passes as
    // flags), which were written with descriptions and read by nothing; old files that
    // still carry them load fine (unknown keys are ignored and counted).
    // vr
    DB("vr", "pointer", pointer, 1, "checkbox_vr_pointer: controllers as a mouse (false leaves only the gamepad switch live)"),
    DB("vr", "pointer_sleep", pointer_sleep, 1, "checkbox_vr_pointer_sleep: pause the pointer when the controller is still"),
    DB("vr", "show_ray", show_ray, 1, "checkbox_vr_show_ray: show the controller ray"),
    DB("vr", "pointer_dot", pointer_dot, 1, "native: the dot where the ray lands (the host draws its own cursor into the video, which the Moonlight protocol cannot hide)"),
    DE("vr", "keyboard_layout", keyboard_layout, KBLAYOUT_NAMES, 0, "native: the headset keyboard, compact (Moonlight XR's) or full (tenkeyless); the key on each keyboard flips it"),
    DE("vr", "keyboard_keymap", keyboard_keymap, KEYMAP_NAMES, 0, "native: what the headset keyboard's keys say, qwerty, azerty (French), qwertz (German), russian, ukrainian or korean; the keys send the US keyboard's positions, so the PC must be on the matching Windows layout. japanese types kana and converts to kanji on the headset, and sends text"),
    DI("vr", "keyboard_hold_ms", keyboard_hold_ms, 200, 1500, 500, "native: milliseconds a Shift, Ctrl, Alt or Win key is held on the full keyboard to lock it down (a tap lights it for the next key)"),
    DB("vr", "type_text", type_text, 0, "native: the headset keyboards' letters, digits and punctuation go to the PC as text, so its keyboard layout does not matter: true, or false as key codes. For Windows: most apps on a Linux PC do not take text, nor do games, sign-in screens or an input method. Never in Flat, or with Ctrl, Alt or Win, a relative mouse, or accent_keys = compose on QWERTY"),
    DE("vr", "accent_keys", accent_keys, ACCENT_KEYS_NAMES, 0, "native: how the Compact keyboard's accented letters and symbols reach the PC with keyboard_keymap = qwerty: text (for Windows; most Linux apps do not take it) or compose (as keys, for a Linux PC on the US layout whose Compose key is Shift+Caps Lock, as Omarchy's is, or Caps Lock, XKB's compose:caps)"),
    DE("vr", "controller_model", controller_model, MODEL_NAMES, 0, "checkbox_vr_controller_model: which controller is drawn in each hand; custom reads your own files from the models folder beside this file (true reads as frame, false as off; generic, which earlier versions drew, as frame)"),
    DB("vr", "head_aim", head_aim, 0, "checkbox_vr_head_aim: head aims the mouse (screen head locked, outside a room)"),
    DI("vr", "head_aim_sensitivity", head_aim_sensitivity, HEAD_AIM_SENSITIVITY_MIN, HEAD_AIM_SENSITIVITY_MAX, HEAD_AIM_SENSITIVITY_DEFAULT, "seekbar_vr_head_aim_sensitivity: pixels per degree"),
    DI("vr", "head_aim_deadzone", head_aim_deadzone, HEAD_AIM_DEADZONE_MIN, HEAD_AIM_DEADZONE_MAX, HEAD_AIM_DEADZONE_DEFAULT, "seekbar_vr_head_aim_deadzone: degrees per second"),
    DE("vr", "gamepad_toggle", gamepad_toggle, TOGGLE_NAMES, 0, "list_vr_gamepad_toggle: menu_grip, sticks, triggers_grips"),
    DB("vr", "flip_face_buttons", flip_face_buttons, 0, "checkbox_flip_face_buttons: swap A/B and X/Y on the gamepad"),
    DE("vr", "rumble_mix", rumble_mix, RUMBLEMIX_NAMES, 0, "native: the host's rumble on the controllers in gamepad mode: both (each hand gets the stronger motor) or split (low frequency motor left, high frequency motor right)"),
    DI("vr", "rumble_intensity", rumble_intensity, 0, 100, 100, "native: percent, the scale on the host's rumble on the controllers in gamepad mode"),
    DE("vr", "pad_grip", pad_grip, PADGRIP_NAMES, 0, "native: what the grips are in gamepad mode: bumpers (LB and RB, as the bumpers), none, or stick_clicks (LS and RS)"),
    DE("vr", "pad_mouse_chord", pad_mouse_chord, PADMOUSECHORD_NAMES, 0, "native: what turns a physical gamepad into the PC's mouse (stick moves the pointer, A/B/X click, LB/RB back/forward, Y the VR keyboard, d-pad arrows): start_hold (hold Start for a second), start_back (hold Start and Back) or off; the same chord gives the pad back"),
    DE("vr", "pad_mouse_scroll", pad_mouse_scroll, PADMOUSESCROLL_NAMES, 0, "native: the stick that scrolls while a gamepad is a mouse: right (the left stick points), left (the right stick points) or none"),
    DE("vr", "pad_arbitration", pad_arbitration, PADARB_NAMES, 0, "native: when a physical gamepad is used while the Frame controllers are the gamepad: pointer (the controllers' pad is taken off the PC and they point again; gamepad mode off and on brings it back), also_gamepad (the PC sees both pads) or sleep (as pointer, and the controllers' pointer rests while the gamepad is in use)"),
    DE("vr", "pad_gyro", pad_gyro, PADGYRO_NAMES, PAD_GYRO_OFF, "native: gyro for the PC from the headset: off (the controllers' gamepad has no motion), controller (the right controller's turn, the left one's when the right is not tracked) or head (your head's turn), sent as a PlayStation pad's gyroscope and accelerometer so the PC emulates a DualShock 4 and Steam Input can use it; gamepad mode only, read when gamepad mode turns on"),
    DE("vr", "pad_gyro_ratchet", pad_gyro_ratchet, PADGYRO_RATCHET_NAMES, PAD_GYRO_RATCHET_ALWAYS, "native: when pad_gyro sends motion: always, or stick_touch (only while the right thumb touches the right stick; falls back to always where the controller's touch sensor is not read)"),
    DB("vr", "click_sound", click_sound, 1, "checkbox_vr_click_sound"),
    DE("vr", "notices", notices, NOTICES_NAMES, 0, "native: the toast notices (upstream #42): all, important (leaves out the display rate and 3D on/off; keeps mode changes and errors) or off"),
    DE("vr", "click_steadiness", click_steadiness, STEADY_NAMES, CLICK_STEADY_NORMAL, "native: Controls tab Click steadiness, how still the cursor is held around a click: off (the aim as it is, for lightgun games), normal (the press sent from before the pull jolted the aim, and the double-click wait) or steady (and the cursor held from the first touch of the trigger); the MLXR_PRESS_STABILISE, MLXR_DOUBLE_CLICK_PX/_MS and MLXR_CLICK_HOLD_PX variables still override each part"),
    DE("vr", "lightgun", lightgun, LIGHTGUN_NAMES, LIGHTGUN_AUTO, "native: the lightgun pointer policy: auto (on while the controller model is the gun), on or off. On: pointer sleep, the double-click wait, press stabilising and the click hold are off, the trigger grabs the screen and the keyboard by their bars only (the grip anywhere it can), and a shot pulses the controller"),
    DB("vr", "lightgun_reload", lightgun_reload, 0, "native: with the lightgun policy on, a trigger pulled off the picture is a right click for as long as it is held (reload)"),
    DB("vr", "lightgun_recoil", lightgun_recoil, 1, "native: with the lightgun policy on, a short strong pulse in the controller on every shot"),
    // Native (lane wave4-headinput, PLAN 4.4): head-look
    DB("vr", "head_look", head_look, 0, "native: experimental head-look: in pointer mode with the screen locked to the head or a room up, the head's turn moves the PC's mouse like a game's look control (for first-person games streamed in SBS); hold a grip bound to nothing, or a control bound to app:lookhold, to pause it; head_aim wins where both could act"),
    DI("vr", "head_look_px_deg", head_look_px_deg, HEAD_AIM_SENSITIVITY_MIN, HEAD_AIM_SENSITIVITY_MAX, HEAD_AIM_SENSITIVITY_DEFAULT, "native: head-look's mouse pixels a degree of head turn; the dead zone is head_aim_deadzone"),
    // Native (lane wave4-headinput, PLAN 4.5): the head pose to opentrack
    DB("vr", "opentrack", opentrack, 0, "native: while streaming, send the head pose to opentrack on the PC every frame as its UDP packet (x, y, z in cm, yaw, pitch, roll in degrees); in opentrack pick the input \"UDP over network\" on the same port"),
    DS("vr", "opentrack_host", opentrack_host, "", "native: where the opentrack packets go, an address or a name; empty sends them to the PC of the current stream"),
    // Native (lane wave4-headinput, PLAN 6.5): head Point mode
    DE("vr", "pointer_source", pointer_source, POINTER_SOURCE_NAMES, POINTER_SOURCE_CONTROLLER, "native: what points (the cog's Accessibility tab sets it too): controller (the controllers' rays, and the eyes when gaze is on), head (the head's own ray, smoothed, with either controller's trigger as the click; for accessibility) or gaze (the Accessibility tab's Eyes: the head pointer driven by the eyes while SteamVR gives eye gaze, the head's ray while they are lost). The app asks the runtime for eye gaze whenever it offers it"),
    DI("vr", "head_dwell_ms", head_dwell_ms, 0, DWELL_MS_MAX, 0, "native: with pointer_source = head or gaze, resting the dot this long on one spot clicks it (400 to 2000 ms; the Accessibility tab offers 600, 900, 1200 and 1500); 0 is off"),
    // Native (lane a11y-2): the Accessibility tab's Dot size
    DI("vr", "assist_dot_size", assist_dot_size, ACCESS_DOT_MIN, ACCESS_DOT_MAX, ACCESS_DOT_DEFAULT, "native: with pointer_source = head or gaze, the size of the dot (and of its dwell ring) in percent of its usual size, 50 to 300 (the Accessibility tab's Dot size slider steps by 25); 100 is the usual size"),
    // Native (lane radial-dwell): the Accessibility tab's Dwell click style
    DE("vr", "assist_dwell_style", assist_dwell_style, DWELL_STYLE_NAMES, DWELL_STYLE_SIMPLE, "native: with pointer_source = head or gaze and a dwell click on, what a dwell on the picture does: simple (a left click) or radial (near the end of the dwell a small menu opens round the dot: look left for a double click, down to drag, right for a right click, keep still for a left click, look well away to cancel; every click lands where the dwell started). Our own menus always get a plain click"),
    // Native (lane eye-calibration): the Accessibility tab's Eye calibration, written by its run
    DS("vr", "eye_calibration", eye_calibration, "", "native: the eye gaze correction the Accessibility tab's Eye calibration measured (version 1: \"1 a\" and three numbers for the yaw and three for the pitch, or \"1 q\" and six each, then the average and largest error after and before, in degrees); empty for none, which Reset on the tab sets. A value out of bounds is ignored"),
    DB("vr", "assist_headset_button", assist_headset_button, 0, "native: kept for a future version (the headset's side button clicking for the head and eye pointer); read and written as before, but the client does not act on it in 1.1.0"),
    DS("vr", "assist_click_path", assist_click_path, "", "native: kept for a future version (an OpenXR button that clicks for the head and eye pointer, as \"<interaction profile> <input path>\"); the client does not act on it in 1.1.0"),
    // Native (lane headinput-finish, PLAN 4b.10)
    DE("vr", "mouse_mode", mouse_mode, MOUSE_MODE_NAMES, MOUSE_MODE_ABSOLUTE, "native: how the pointer moves the PC's mouse: absolute (the cursor goes where the ray lands, Moonlight's remote desktop mouse) or relative (the ray's movement goes as mouse motion, for games that capture the mouse)"),
    DB("vr", "mouse_switching", mouse_switching, 1, "native: Controls tab Mouse switching: holding a physical mouse's middle button for 3 seconds switches it between the PC and the free pointer, which reaches the headset's panels; off, the mouse is always the PC's"),
    // Native (lane steam-controller): no row of its own
    DE("vr", "steam_controller_pointer", steam_controller_pointer, STEAMCTL_NAMES, SC_POINTER_OFF, "native: the 2026 Steam Controller as a pointer in pointer mode (in gamepad mode it is a gamepad): off (default), tracked (only while Controller Utils tracks it with the headset's cameras) or gyro (as tracked, and otherwise pointed with its own gyroscope: View puts the ray where you look, L4 and R4 held switch gamepad mode)"),
    DB("vr", "back_as_guide", back_as_guide, 0, "native: in gamepad mode the Frame controllers' Back (View) button is the Guide (Xbox) button; with Start held it stays Back, so the Start and Back chords work as ever"),
    DI("vr", "opentrack_port", opentrack_port, OPENTRACK_PORT_MIN, OPENTRACK_PORT_MAX, OPENTRACK_PORT_DEFAULT, "native: opentrack's UDP port, the one its UDP over network input listens on (4242 is its default)"),
    DI("vr", "scroll_speed", scroll_speed, SCROLL_SPEED_MIN, SCROLL_SPEED_MAX, SCROLL_SPEED_DEFAULT, "native: how fast a thumbstick scrolls, percent (100 is 7.5 notches a second at full tilt); the wheel is smooth, and the stick's sideways tilt scrolls sideways"),
    DB("vr", "gaze", gaze, 0, "checkbox_vr_gaze: look to point (native default off: with it on a controller takes the pointer back only on a press)"),
    DB("vr", "hand_tracking", hand_tracking, 0, "checkbox_vr_hand_tracking (native default off until checked on the Frame)"),
    DB("vr", "passthrough", passthrough, 0, "checkbox_vr_passthrough"),
    DB("vr", "passthrough_controllers_ok", passthrough_controllers_ok, 0, "native: I Understand on \"Controllers in Passthrough?\": Show controllers draws its model in passthrough too (off until then: you can already see your controllers)"),
    DB("vr", "passthrough_glow_ok", passthrough_glow_ok, 0, "native: I Understand on \"Glow in Passthrough?\": the glow is drawn in passthrough too (off there until then; the void and the rooms always have it)"),
    DE("vr", "environment", environment, ENV_NAMES, 0, "list_vr_environment: auto = black void, or passthrough with passthrough on"),
    // Native (1.3.3, issue #6; ncnn): ZipDepth Full (zipdepth) by default, fp16 on the GPU; ZipDepth Light
    // (zipdepth-light) is the same model on a smaller map. A default is written commented out, so a file that
    // never chose a model takes the new default.
    DE("vr", "depth_source", depth_source, DEPTH_NAMES, DEPTH_SOURCE_DEFAULT, "list_vr_depth_source: Realtime 3D mode (zipdepth ZipDepth Full, the default; zipdepth-light ZipDepth Light, a smaller depth map, less GPU work and lag, coarser depth edges; edgepad EdgePad, slightly sharper depth edges; off streams flat; flat, ramp, blob, eyetest, shifttest are test patterns)"),
    DI("vr", "background_dim", bg_dim, BG_DIM_MIN, BG_DIM_MAX, BG_DIM_DEFAULT, "native: Room tab Background dim, percent the room, the passthrough cameras or the void are dimmed (a black layer over passthrough, the room's lighting turned down, the void colour darkened); 0 leaves them as they are"),
    DS("vr", "void_color", void_color, "#000000", "native: the colour of the void environment, #rrggbb; black by default. Dimmed by background_dim"),
    DE("vr", "env_res", env_res, ENVRES_NAMES, 1, "list_vr_env_res: Environment Res, how sharp the rooms are drawn: low (half the headset's recommended eye size), standard, high or ultra (the runtime's largest); read when the rooms are built at the start of a stream"),
    DB("vr", "env_res_auto", env_res_auto, 0, "native: lighter rooms under load: true draws the 3D rooms at three quarters of their width and height while frames run long, and full again once they hold; the picture keeps its resolution (MLXR_ROOM_REDUCED=1 keeps them reduced)"),
    DB("vr", "hand_hint_seen", hand_hint_seen, 0, "the hand lock hint was put away for good"),
    DB("vr", "first_run_shown", first_run_shown, 0, "native: the first-run controls card has been shown (it comes up once, on the first stream; set to false to see it again)"),
    DE("vr", "pad_card", pad_card, PADCARD_NAMES, PADCARD_AUTO, "native: the gamepad card, a schematic of the Bluetooth or USB gamepad in use that lights up as you press it, held in your lap: auto (up while a gamepad is in use, gone 4 seconds after the last input), on (up while a gamepad counts as in use) or off"),
    DI("vr", "picture_brightness", picture_brightness, PICTURE_BRIGHTNESS_MIN, PICTURE_BRIGHTNESS_MAX, PICTURE_BRIGHTNESS_DEFAULT, "seekbar_vr_picture_brightness: -50..50"),
    DI("vr", "picture_contrast", picture_contrast, PICTURE_CONTRAST_MIN, PICTURE_CONTRAST_MAX, PICTURE_CONTRAST_DEFAULT, "seekbar_vr_picture_contrast: percent, 50..150"),
    DI("vr", "picture_gamma", picture_gamma, PICTURE_GAMMA_MIN, PICTURE_GAMMA_MAX, PICTURE_GAMMA_DEFAULT, "seekbar_vr_picture_gamma: hundredths, 50..200"),
    DI("vr", "picture_saturation", picture_saturation, PICTURE_SATURATION_MIN, PICTURE_SATURATION_MAX, PICTURE_SATURATION_DEFAULT, "seekbar_vr_picture_saturation: percent, 0..200"),
    // Native (1.6.0)
    DI("vr", "mouse_speed", mouse_speed, MOUSE_SPEED_MIN, MOUSE_SPEED_MAX, MOUSE_SPEED_DEFAULT, "native: percent, how fast the ray moves the PC's mouse with mouse_mode = relative (100 follows the ray's point across the picture)"),
    DI("vr", "pad_deadzone_left", pad_deadzone_left, PAD_ZONE_SHARED, PAD_ZONE_MAX, PAD_ZONE_SHARED, "native: percent, the left stick's dead zone in gamepad mode; -1 uses the launcher's Adjust analog stick dead zone"),
    DI("vr", "pad_deadzone_right", pad_deadzone_right, PAD_ZONE_SHARED, PAD_ZONE_MAX, PAD_ZONE_SHARED, "native: percent, the right stick's dead zone in gamepad mode; -1 uses the launcher's Adjust analog stick dead zone"),
    DI("vr", "pad_trigger_left", pad_trigger_left, 0, PAD_TRIGGER_START_MAX, 0, "native: percent the left trigger is pulled before it counts in gamepad mode; 0 to 13 all start at 13"),
    DI("vr", "pad_trigger_right", pad_trigger_right, 0, PAD_TRIGGER_START_MAX, 0, "native: percent the right trigger is pulled before it counts in gamepad mode; 0 to 13 all start at 13"),
    DE("vr", "pad_curve_left", pad_curve_left, PADCURVE_NAMES, PAD_CURVE_LINEAR, "native: how the left stick answers in gamepad mode: linear, precise (less for a small tilt) or fast (more for a small tilt)"),
    DE("vr", "pad_curve_right", pad_curve_right, PADCURVE_NAMES, PAD_CURVE_LINEAR, "native: how the right stick answers in gamepad mode: linear, precise (less for a small tilt) or fast (more for a small tilt)"),
    DI("vr", "pad_rumble_left", pad_rumble_left, 0, 100, 100, "native: percent, the left controller's share of the PC's rumble, on top of rumble_intensity"),
    DI("vr", "pad_rumble_right", pad_rumble_right, 0, 100, 100, "native: percent, the right controller's share of the PC's rumble, on top of rumble_intensity"),
    DE("vr", "gyro_mouse", gyro_mouse, GYROMOUSE_NAMES, GYRO_MOUSE_OFF, "native: in gamepad mode, turning the right controller moves the PC's mouse: off, on or trigger (only while the left trigger is held). It starts once every control is let go. pad_gyro_ratchet = stick_touch pauses it while the right thumb is off the stick, and pad_gyro is off while this is on"),
    DI("vr", "gyro_mouse_speed", gyro_mouse_speed, GYRO_MOUSE_SPEED_MIN, GYRO_MOUSE_SPEED_MAX, GYRO_MOUSE_SPEED_DEFAULT, "native: percent, how far gyro_mouse moves the mouse (100 is 10 pixels a degree)"),
    DE("vr", "pad_trackpad", pad_trackpad, PADTRACKPAD_NAMES, 0, "native: what a gamepad's trackpad does: gamepad (the PC gets it as part of the gamepad) or mouse (it moves, clicks and scrolls the PC's mouse like a laptop's trackpad, and the PC gets no trackpad from it; on a Steam Controller this is the right pad)"),
    DE("vr", "pc_keys_position", pc_keys_position, PC_KEYS_POS_NAMES, 0, "native: Controls tab PC Keys position: panel (the sheet the bar opens), wrist (on a controller too, up while that wrist faces you, pressed with the other controller's ray) or floating (the bar's button leaves it open beside the picture; a grip moves it)"),
    DE("vr", "pc_keys_wrist", pc_keys_wrist, PC_KEYS_WRIST_NAMES, 0, "native: with pc_keys_position = wrist, which wrist: left or right"),
    // Native (lane motionaim-160)
    DB("vr", "motion_aim", motion_aim, 0, "native: Controls tab Motion aim: turning the right controller (or the left, motion_aim_hand) moves the PC's mouse and the buttons press keys (bindings.ini [motion]). A session starts in it, and the gamepad mode shortcut goes between it and the pointer"),
    DI("vr", "motion_aim_speed", motion_aim_speed, MOTION_AIM_SPEED_MIN, MOTION_AIM_SPEED_MAX, MOTION_AIM_SPEED_DEFAULT, "native: percent, how far motion_aim moves the mouse (100 is 10 pixels a degree)"),
    DE("vr", "keyboard", keyboard, KEYBOARD_NAMES, 0, "native: Controls tab Keyboard: what the keyboard button opens for typing to the PC, moonlight (this app's), steam (Steam's) or full_keyboard (the Full Keyboard app, when it is installed). The last two need SteamVR and a controller to point with; this app's is used otherwise"),   // native (lane steamkb-160)
    DB("vr", "wrist_glance", wrist_glance, 0, "native: Controls tab Wrist glance: the time, the headset battery and how long this stream has been played, on a wrist whose palm side faces you (a controller's or, with hand_tracking, a bare hand's)"),   // native (lane wristglance-160)
    DE("vr", "point_hand", point_hand, POINT_HAND_NAMES, POINT_HAND_EITHER, "native: Controls tab Pointing controller: either (both point, the same mouse), right or left (only that one has a ray and moves the PC's mouse, and the other one's buttons are keys, bindings.ini [onehand])"),   // native (lane onehand-160)
    // Native (lane pass-160)
    DB("vr", "passthrough_window", passthrough_window, 0, "native: Room tab Passthrough window: an opening onto the real world in the void or a room, low in front of you until it is moved, so a keyboard on the desk can be seen. Not in the passthrough environment, which is all real world already"),
    DS("vr", "passthrough_window_place", passthrough_window_place, "", "native: where that window was left: x y z in millimetres from the seat, yaw tilt rotate in tenths of a degree, width in millimetres, 200 to 3000 (empty: low in front of you). A line that does not read whole is ignored"),
    // Native (lane ft-aim)
    DE("vr", "controllers_start", controllers_start, PADSTART_NAMES, PAD_START_POINTER, "native: what the controllers are once a stream is up: pointer or gamepad (gamepad mode, as the gamepad_toggle shortcut turns it on). With motion_aim on this does nothing: a session starts in motion aim"),
    DE("vr", "motion_aim_hand", motion_aim_hand, AIMHAND_NAMES, MOTION_AIM_HAND_RIGHT, "native: the controller motion aim aims with, right or left. With left, [motion]'s defaults change sides (not View, Menu or a line of your own in bindings.ini)"),
    DI("vr", "motion_aim_vertical", motion_aim_vertical, MOTION_AIM_VERTICAL_MIN, MOTION_AIM_VERTICAL_MAX, MOTION_AIM_VERTICAL_DEFAULT, "native: percent of motion_aim_speed that up and down has"),
    DI("vr", "motion_aim_accel", motion_aim_accel, 0, MOTION_AIM_ACCEL_MAX, MOTION_AIM_ACCEL_DEFAULT, "native: percent more speed on a fast turn: none up to 30 degrees a second, all of it from 240; not while app:aimfine is held"),
    DI("vr", "motion_aim_deadzone", motion_aim_deadzone, 0, MOTION_AIM_DEADZONE_MAX, MOTION_AIM_DEADZONE_DEFAULT, "native: degrees a second motion aim's turn has to pass before the mouse moves"),
    DI("vr", "stick_mouse_speed", stick_mouse_speed, STICK_MOUSE_SPEED_MIN, STICK_MOUSE_SPEED_MAX, STICK_MOUSE_SPEED_DEFAULT, "native: pixels a second the PC's mouse moves with a thumbstick bound to stick:mouse all the way over"),
    // Native (lane mouse-160): the launcher's rows alone
    DB("vr", "reverse_scroll_mouse", reverse_scroll_mouse, 0, "native: a physical mouse scrolls the other way round, its sideways wheel too, and so does a gamepad's trackpad with pad_trackpad = mouse"),
    DB("vr", "reverse_scroll_sticks", reverse_scroll_sticks, 0, "native: the thumbsticks scroll the other way round: the controllers' (stick:scroll in bindings.ini) and, while a gamepad is a mouse, its own. wheel:up and wheel:down keep their direction"),
    DB("vr", "swap_mouse_buttons", swap_mouse_buttons, 0, "native: a physical mouse's left button is the right one and its right button the left one, on the PC and in the headset's menus"),
    // debug
    DI("debug", "depth_rate", depth_rate, DEPTH_RATE_MIN, DEPTH_RATE_MAX, DEPTH_RATE_DEFAULT, "seekbar_vr_inference_cadence: the most depth maps made per second (the 3D picture follows the video; fewer saves the CPU)"),
    DI("debug", "depth_threads", depth_threads, DEPTH_THREADS_MIN, DEPTH_THREADS_MAX, DEPTH_THREADS_DEFAULT, "native: the CPU threads the depth model runs on in 3D, 1..4; 2 as Moonlight XR runs it, 3 makes each depth map a few milliseconds sooner (up to about 10) for another core's worth of CPU (the MLXR_DEPTH_THREADS variable overrides it); read when the model starts"),
    DB("debug", "depth_debug", depth_debug, 0, "checkbox_vr_depth_debug: show the depth map in place of the picture"),
    DB("debug", "eye_swap", eye_swap, 0, "checkbox_vr_eye_swap: swap the left and right eye of the 3D picture (for a wrong-way test pattern)"),
    DE("debug", "file_log", file_log, LOG_NAMES, 1, "list_vr_file_log: off, basic (warnings and errors), verbose"),
    DB("debug", "perf_log", perf_log, 0, "native: write perf-<stamp>.csv (a row every 5 s, next to vrtiming.log) all through every stream, whether the stats are on or not"),
    // the Picture, Room and Screen tabs
    DB("display", "head_locked", head_locked, 0, "Screen tab: head locked screen (checkbox_vr_head_locked)"),
    DB("display", "head_follow", head_follow, 0, "native: Screen tab, Head locked row's Follow cell: the screen stays in the world until the head turns past the leash, then eases after the gaze (head_locked wins when both are on)"),
    DI("display", "follow_leash_deg", follow_leash_deg, FOLLOW_LEASH_MIN_DEG, FOLLOW_LEASH_MAX_DEG, FOLLOW_LEASH_DEFAULT_DEG, "native: Follow mode's leash, degrees of head yaw or pitch away from the screen before it eases after the gaze"),
    DI("display", "zoom", zoom, 100, 400, 100, "native (PLAN 4b.6): zoom percent, 100 shows the whole picture and 400 a quarter of it across and down, filling the screen. The binding actions app:zoomin, app:zoomout and app:zoomreset step it, aimed at the controller's pointer. Remembered per PC and app with the layout (Remember per app)"),
    DI("display", "zoom_x", zoom_x, 0, 100, 50, "native (PLAN 4b.6): where the zoomed part is centred across the picture, percent (0 the left edge, 100 the right); held where the part still fits"),
    DI("display", "zoom_y", zoom_y, 0, 100, 50, "native (PLAN 4b.6): where the zoomed part is centred down the picture, percent (0 the top edge, 100 the bottom)"),
    DE("display", "sharpening", sharpening, SHARP_NAMES, 1, "Picture tab: sharpen (list_vr_sharpening; native default normal, the owner's choice after the 1.1.0 headset run, upstream quality)"),
    DE("display", "supersampling", supersampling, SHARP_NAMES, 1, "Picture tab: supersample (list_vr_supersampling; native default normal, the owner's choice, upstream off; never used with the 3D on)"),
    DB("display", "picture_filter", picture_filter, 1, "native: sharper small text on the curved or 3D picture (MLXR_PICTURE_FILTER)"),
    DB("display", "chroma_from_luma", chroma_from_luma, 1, "native: sharper coloured text, colour fitted to the luma (MLXR_CHROMA_FROM_LUMA)"),
    DB("display", "stats", stats, 0, "Picture tab: show performance stats (true, false, or hud / lite to switch them on in the Compact / Minimal style)"),
    DE("display", "stats_style", stats_style, STATS_STYLE_NAMES, 0, "native: what the stats show: full (every line the session writes), hud (latency, network, decode and rate in a few lines), lite (speed, latency, decode, loss and fps on one line) or graphs (the frame time, GPU, CPU, GPU memory and heat as lines); with stats on, a perf-<stamp>.csv next to vrtiming.log gets a row every 5 s"),
    DE("display", "stats_position", stats_position, STATS_POS_NAMES, 0, "native: Picture tab Stats position: front (the corner of the picture, or where a grip left it), or left, right or both (on that controller, or each, up while it faces you)"),
    DE("display", "stats_wrist_side", stats_wrist_side, STATS_WRIST_NAMES, 0, "native: with stats_position = left, right or both, the side of the wrist: back (as a watch) or inside (the palm side)"),
    DB("display", "session_history", session_history, 1, "native: when a stream ends, a line about it in session-history.txt next to this file (its date, length, mode, frame rates, loss and heat; no PC name or address), the last eight for each PC and app, for the Graphs stats' History"),
    DB("display", "glow", glow, 0, "Room tab: glow (checkbox_vr_ambilight; native default off, the owner's choice, upstream on)"),
    DI("display", "glow_level", glow_level, 0, 100, GLOW_LEVEL_DEFAULT, "Room tab: glow level, percent in 5 percent steps (seekbar_vr_ambilight_level)"),
    DI("display", "glow_spread", glow_spread, GLOW_SPREAD_MIN, GLOW_SPREAD_MAX, GLOW_SPREAD_DEFAULT, "native: Room tab Glow spread, how far the glow reaches, percent of its most (about half the screen's longer side)"),
    DE("display", "foveated", foveated, FOVEATED_NAMES, FOVEATED_AUTO, "native: Foveated rendering: on (Valve's fdm_injection layer: full detail in the middle of your view, less at the edges) or off; auto is off in this version. From the next stream; MLXR_FDM_LAYER=0 turns it off whatever this says"),
    DB("display", "cpu_all_cores", cpu_all_cores, 1, "native: Picture tab Use all CPU cores: SteamOS starts apps on some of the CPUs only (CPUs 0-4 of the Frame's 8); on, the client's threads use every online CPU, off they keep the session's. The headset's row applies at once; MLXR_CPU_AFFINITY=keep or all overrides it"),
    DB("display", "vr_rate_restart", vr_rate_restart, 1, "native: Screen tab Match rate in VR: a stream switched from the flat window to VR, when VR's display runs faster than the stream and the picked rate allows more, is started again at VR's rate (the PC's app resumed, never quit), once a switch; only on a PC and app seen keeping the app when the client left (a PC not seen yet, or seen ending it, is not restarted)"),
    DB("display", "screen_light", screen_light, 1, "Room tab: screen light in rooms (checkbox_vr_room_light)"),
    DE("display", "cog_tab", cog_tab, COGTAB_NAMES, 0, "native: the tab the cog opens on, the one it was last left on: screen (Room is kept as this), display (Controls is kept as this; opens Picture), 3d, picture, accessibility or about"),
    // 3d
    DI("3d", "separation", separation, -1, COG_SEP_STEPS, -1, "seekbar_vr_separation: tenths of a percent of frame width; -1 is the depth model's own (ZipDepth 6)"),
    DI("3d", "convergence", convergence, -1, 100, -1, "seekbar_vr_convergence: percent; -1 is the depth model's own (50)"),
    DB("3d", "stereo", stereo, 1, "native: the 3D switch (bar button, 3D tab) as it was last left; on to begin with, as upstream started every session"),
    DI("3d", "eye_balance", eye_balance, EYE_BALANCE_MIN, EYE_BALANCE_MAX, EYE_BALANCE_DEFAULT, "native: 3D Eye Balance, percent. How the depth shift is shared by the eyes: 0 evenly, +100 all in the left eye (the right eye keeps the picture as streamed), -100 all in the right. The total between the eyes does not change"),
    DE("3d", "stereo_source", stereo_source, SOURCE3D_NAMES, STEREO_SOURCE_DEPTH, "native: the 3D tab's 3D source: depth (the depth model makes the 3D from a 2D stream), sbs (the PC renders a side by side pair, left eye in the left half: a 3D film, a game's own SBS mode, ReShade SuperDepth3D) or top-bottom (left eye in the top half); with sbs and top-bottom no depth model runs, the convergence track moves the halves apart or together, and swap_eyes swaps them"),
    DB("3d", "sbs_full", sbs_full, 0, "native: an sbs or top-bottom stream carries a full size picture per eye (3840x1080 for two 1920x1080 eyes, shown 16:9); false: half size, each eye squeezed to half the width or height (1920x1080 for both eyes, stretched back to 16:9)"),
    DI("3d", "edge_sharpness", edge_sharpness, EDGE_SHARPNESS_MIN, EDGE_SHARPNESS_MAX, EDGE_SHARPNESS_DEFAULT, "native: Edge, how closely the 3D's depth keeps to the edges in the picture, 0..100; 0 is Moonlight XR's own soft edges, higher keeps hair and thin outlines on their own depth (the upsample's colour match tightens from 0.25 to 0.10 and the snap to the nearer side rises from off to full)"),
    DI("3d", "depth_scale", depth_scale, DEPTH_SCALE_MIN, DEPTH_SCALE_MAX, DEPTH_SCALE_DEFAULT, "seekbar_vr_depth_scale: Depth detail, percent; the depth between neighbouring things (a face in front of a wall, the folds of a coat) scaled around the picture's overall shape. 100 is the depth as the model makes it, higher pops the detail out more"),
    DI("3d", "depth_global", depth_global, DEPTH_SCALE_MIN, DEPTH_SCALE_MAX, DEPTH_SCALE_DEFAULT, "native: Depth shape, percent; the picture's overall depth (near at the bottom, far at the top) scaled around the screen plane. 100 is as the model makes it, lower flattens the whole toward the screen while depth_scale keeps the detail"),
    DI("3d", "motion_reset", motion_reset, MOTION_RESET_MIN, MOTION_RESET_MAX, MOTION_RESET_DEFAULT, "native: Motion reset, percent the picture's brightness at a spot may change by between two depth maps before the depth there stops being averaged with the old ones, so a moving edge leaves no trail of its old depth; 0 never (the smoothing as it always was), about 10 for fast scenes"),
    DB("3d", "steady_depth", steady_depth, 0, "Moonlight XR's Stabilise depth: small flickers in the depth of still surfaces are smoothed over more depth maps; a clear change in depth goes through at once"),
    DB("3d", "ipd_aware", ipd_aware, 0, "native: 3D that follows your IPD, read from the headset as its dial has it: the depth model's strength is scaled by it (as set at 63 mm), and the furthest things are kept from being further apart on the screen than your eyes are, at its size and zoom, for the depth model and for a PC's pair moved apart by the convergence track; false: the 3D is the same for everyone"),
    DB("3d", "swap_eyes", swap_eyes, 0, "native: the 3D tab's Swap eyes, for an sbs or top-bottom pair with the right eye first (right eye in the left or the top half); the depth model's 3D does not use it"),
    DB("3d", "pair_notice", pair_notice, 0, "native (lane detect-160): a notice, once a stream, when the picture looks like side by side or top-bottom 3D while the 3D is off and 3D source is the depth model; it never changes the 3D source itself. Not in a stream whose 3D source a tag in the app's name, a settings profile or you have set"),
    // screen
    DI("screen", "distance_cm", screen_distance_cm, 20, 800, 300, "Screen tab: distance in centimetres"),
    DI("screen", "height_cm", screen_height_cm, -200, 200, 0, "Screen tab: height of the centre above eye level, centimetres"),
    DI("screen", "azimuth_deg", screen_azimuth_deg, -180, 180, 0, "direction the picture sits in, degrees to the left of straight ahead"),
    DI("screen", "tilt_deg", screen_tilt_deg, -40, 40, 0, "Screen tab: tilt, degrees"),
    DI("screen", "rotate_deg", screen_rotate_deg, -90, 90, 0, "Screen tab: rotate, degrees clockwise"),
    DI("screen", "curve", screen_curve, 0, 100, 0, "Screen tab: curve, percent (seekbar_vr_curvature)"),
    DI("screen", "width_cm", screen_width_cm, 80, 800, 300, "Screen tab: size, picture width in centimetres (seekbar_vr_screen_size); native (lane aspect-ratio): the picture's real width, as older versions read it; size_cm keeps the Size"),
    DI("screen", "size_cm", screen_size_cm, 0, 800, 0, "native (lane aspect-ratio): the Screen tab's Size, the width of a 16:9 picture of the same height (a wider picture keeps the height and is wider); used while width_cm still agrees with it at size_shape's picture, else worked out from width_cm (0 none)"),
    DS("screen", "size_shape", screen_size_shape, "", "native (lane aspect-ratio): the picture width_cm and size_cm were written for, WIDTHxHEIGHT (empty none)"),
    // The bar's Bring here switch: the placement the screen had before a press took it to the Desk preset, which
    // the next press puts back (the screen's own keys above, prefixed back_). Old files with far_distance_cm and
    // far_width_cm (the switch before 1.1.0) load: the two are unknown keys now, dropped on the next save.
    DI("screen", "back_distance_cm", screen_back_distance_cm, 0, 800, 0, "native: the bar's Bring here switch, the placement it goes back to from Desk: distance in centimetres (0 none remembered)"),
    DI("screen", "back_height_cm", screen_back_height_cm, -200, 200, 0, "native: the same placement's height above eye level, centimetres"),
    DI("screen", "back_azimuth_deg", screen_back_azimuth_deg, -180, 180, 0, "native: the same placement's direction, degrees to the left of straight ahead"),
    DI("screen", "back_tilt_deg", screen_back_tilt_deg, -40, 40, 0, "native: the same placement's tilt, degrees"),
    DI("screen", "back_rotate_deg", screen_back_rotate_deg, -90, 90, 0, "native: the same placement's rotate, degrees clockwise"),
    DI("screen", "back_curve", screen_back_curve, 0, 100, 0, "native: the same placement's curve, percent"),
    DI("screen", "back_width_cm", screen_back_width_cm, 0, 800, 0, "native: the same placement's width, centimetres (0 none remembered: the switch goes to the Cinema preset from Desk)"),
    DI("screen", "back_size_cm", screen_back_size_cm, 0, 800, 0, "native (lane aspect-ratio): the same placement's Size, as size_cm is to width_cm (0 none)"),
    DB("screen", "per_app", per_app, 1, "native: Screen tab, Remember per app: each PC and app keeps its own placement, head lock and 3D state in a [screen.<hash>] section; an app with none starts from the settings in force"),
    DB("screen", "per_app_look", per_app_look, 0, "native: Screen tab, Look per app: with per_app on, each PC and app also keeps the picture values, glow, crop, edge fade, split, room, seat, 3D source, depth model, depth and convergence changed while it streams, in a [screen.look.<hash>] section; an app with none uses the settings here"),
    DB("screen", "angular_lock", angular_lock, 1, "native: Screen tab, Angular-size lock: pushing or pulling the held screen with the thumbsticks resizes it to look the same size"),
    DI("screen", "crop_left", screen_crop_left, 0, 25, 0, "native (lane picture-160): percent cut off the left edge of the PC's picture, of each eye's half with a PC's 3D pair; what is left fills the screen, which takes its shape"),
    DI("screen", "crop_right", screen_crop_right, 0, 25, 0, "native: the same off the right edge, percent"),
    DI("screen", "crop_top", screen_crop_top, 0, 25, 0, "native: the same off the top edge, percent (black bars in a film)"),
    DI("screen", "crop_bottom", screen_crop_bottom, 0, 25, 0, "native: the same off the bottom edge, percent"),
    DI("screen", "edge_fade", screen_edge_fade, 0, 100, 0, "native (lane picture-160): the picture's edges fade into what is behind it, percent: at 100 the fades of two sides meet in the middle of the short side"),
    DI("screen", "corner_radius", screen_corner_radius, 0, 25, 0, "native (lane looks-160): the picture's corners rounded off, the radius in percent of its short side; with Split screen, of each screen's"),
    DE("screen", "shape", screen_shape, SHAPE_NAMES, PICTURE_SHAPE_SENT, "native (lane detect-160): the shape the picture is stretched to, for a PC that sends it squeezed (an old 4:3 game over a whole 16:9 frame); auto leaves it as sent. With a PC's 3D pair it is one eye's. The crop comes after"),
    DE("screen", "split", screen_split, SPLIT_NAMES, 0, "native (lane screens-160): Picture tab Split screen: a wide picture shown as separate screens, each moved and sized on its own: two halves, three thirds, or wide-centre, the middle half with a quarter on each side. The crop comes first. For 2D in the void or in passthrough: with the 3D on, in a room, with Head locked on or Follow, or zoomed in, the single screen shows, and the split comes back after"),
    DS("screen", "split_two", split_two, "", "native: where the two screens are, left to right, ';' between them: x y z in millimetres from the seat, yaw tilt rotate in tenths of a degree, height in millimetres, and for a curved screen its curve in percent and its radius in millimetres; or auto while none has been moved: the heading in tenths of a degree, then each screen's curve in percent (empty: flat, side by side round the seat). A line that does not read whole is ignored"),
    DS("screen", "split_three", split_three, "", "native: the same for three"),
    DS("screen", "split_wide", split_wide, "", "native: the same for wide-centre"),
    // ui (lane wave6-i18n)
    DE("ui", "language", language, LANGUAGE_NAMES, 0, "native: the headset's menus, keyboard and notices in a language: auto (the system's, from LC_ALL, LC_MESSAGES or LANG; English when it has no translation), en, or one of the codes listed; read when the app starts, so a change takes effect at the next start. Chinese, Japanese and Korean need the headset's Noto Sans CJK fonts, else English. The flat launcher has its own Language setting"),
    // rooms
    ROOMF(0, 4),
    ROOMF(1, 5),
    ROOMF(2, 6),
};
#define TABLE_COUNT ((int)(sizeof(TABLE) / sizeof(TABLE[0])))

const SettingDesc* settings_table(int* count) {
    if (count) *count = TABLE_COUNT;
    return TABLE;
}

static int streq_ci(const char* a, const char* b) {
    for (; *a && *b; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    }
    return *a == *b;
}

const SettingDesc* settings_find(const char* name) {
    const char* dot = strchr(name, '.');
    for (int i = 0; i < TABLE_COUNT; i++) {
        if (dot) {
            size_t sl = (size_t)(dot - name);
            if (strlen(TABLE[i].section) == sl && strncasecmp(TABLE[i].section, name, sl) == 0 &&
                streq_ci(TABLE[i].key, dot + 1)) {
                return &TABLE[i];
            }
        } else if (streq_ci(TABLE[i].key, name)) {
            return &TABLE[i];
        }
    }
    return NULL;
}

// ---- room defaults -----------------------------------------------------------------

static const int ROOM_DEF_BRIGHTNESS[ROOM_COUNT] = { ROOM_THEATER_BRIGHTNESS,
                                                    ROOM_GRAND_CINEMA_BRIGHTNESS,
                                                    ROOM_SYNTHWAVE_BRIGHTNESS };
static const int ROOM_DEF_GLOW[ROOM_COUNT] = { ROOM_THEATER_GLOW, ROOM_GRAND_CINEMA_GLOW,
                                               ROOM_SYNTHWAVE_GLOW };
static const int ROOM_DEF_SCREEN[ROOM_COUNT] = { ROOM_THEATER_SCREEN, ROOM_GRAND_CINEMA_SCREEN,
                                                 ROOM_SYNTHWAVE_SCREEN };
static const int ROOM_RESIZABLE[ROOM_COUNT] = { ROOM_THEATER_RESIZABLE, ROOM_GRAND_CINEMA_RESIZABLE,
                                                ROOM_SYNTHWAVE_RESIZABLE };

int settings_room_index(int env_id) {
    return env_id == ENV_ID_HOME_THEATER ? 0 : env_id == ENV_ID_GRAND_CINEMA ? 1
         : env_id == ENV_ID_SYNTHWAVE ? 2 : -1;
}

int settings_room_resizable(int env_id) {
    int i = settings_room_index(env_id);
    return i >= 0 && ROOM_RESIZABLE[i];
}

// native (lane seat-rows): rooms/room_logic roomSeatRows by env id (tests/ui holds the two together)
int settings_room_seat_rows(int env_id) {
    static const int ROWS[ROOM_COUNT] = { 2, 2, 0 };
    int i = settings_room_index(env_id);
    return i >= 0 ? ROWS[i] : 0;
}

// the default of a room field (the table's def column holds a placeholder for
// the ones that differ per room)
static int default_of(const SettingDesc* d) {
    if (d->type == SET_INT || d->type == SET_BOOL) {
        if (strncmp(d->key, "room_", 5) == 0) {
            int env = atoi(d->key + 5);
            int r = settings_room_index(env);
            if (r >= 0) {
                if (strstr(d->key, "_brightness")) return ROOM_DEF_BRIGHTNESS[r];
                if (strstr(d->key, "_glow")) return ROOM_DEF_GLOW[r];
                if (strstr(d->key, "_screen")) return ROOM_DEF_SCREEN[r];
            }
        }
    }
    return d->def;
}

// ---- field access ----------------------------------------------------------------------

static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static void layout_clamp(AppLayout* l);
static void sizes_held(Settings* s);
static int look_index(const SettingDesc* d);

int settings_get(const Settings* s, const SettingDesc* d) {
    return *(const int*)((const char*)s + d->offset);
}

void settings_set(Settings* s, const SettingDesc* d, int value) {
    *(int*)((char*)s + d->offset) = clamp_int(value, d->min, d->max);
}

const char* settings_get_str(const Settings* s, const SettingDesc* d) {
    return (const char*)s + d->offset;
}

void settings_set_str(Settings* s, const SettingDesc* d, const char* v) {
    char* dst = (char*)s + d->offset;
    size_t n = 0;
    while (v && *v && isspace((unsigned char)*v)) v++;   // the file form cannot carry edge spaces
    for (; v && v[n] && n + 1 < d->scap; n++) {
        unsigned char c = (unsigned char)v[n];
        dst[n] = c < 0x20 ? ' ' : (char)c;   // one line, no control characters
    }
    while (n > 0 && dst[n - 1] == ' ') n--;
    dst[n] = 0;
}

int settings_is_default(const Settings* s, const SettingDesc* d) {
    if (d->type == SET_STR) return strcmp(settings_get_str(s, d), d->sdef) == 0;
    return settings_get(s, d) == default_of(d);
}

void settings_defaults(Settings* s) {
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < TABLE_COUNT; i++) {
        const SettingDesc* d = &TABLE[i];
        if (d->type == SET_STR) settings_set_str(s, d, d->sdef);
        else *(int*)((char*)s + d->offset) = default_of(d);
    }
    s->flatvr_window = 1;   // native (lane flatvr-140): flatvr.ini's default
}

void settings_clamp(Settings* s) {
    for (int i = 0; i < TABLE_COUNT; i++) {
        const SettingDesc* d = &TABLE[i];
        if (d->type == SET_STR) {
            ((char*)s + d->offset)[d->scap - 1] = 0;
        } else {
            settings_set(s, d, settings_get(s, d));
        }
    }
    // a bitrate is 0 (follow resolution and rate) or 500..MLXR_BITRATE_MAX_KBPS kbps
    if (s->bitrate_kbps > 0 && s->bitrate_kbps < 500) s->bitrate_kbps = 500;
    // the same for each path's start bitrate (native, lane wave4b-abr)
    int* const pathRates[] = { &s->bitrate_wifi, &s->bitrate_adapter, &s->bitrate_wired, &s->bitrate_usb };
    for (int i = 0; i < 4; i++) {
        if (*pathRates[i] > 0 && *pathRates[i] < 500) *pathRates[i] = 500;
    }
    // glow level moves in five percent steps
    s->glow_level = (s->glow_level + 2) / 5 * 5;
    for (int r = 0; r < ROOM_COUNT; r++) {
        if (!ROOM_RESIZABLE[r]) s->room[r].screen = ROOM_SCREEN_MAX;
    }
    // locked to the head wins over following it
    if (s->head_locked) s->head_follow = 0;
    // Native (lane aspect-ratio): a preset's aspect is its own; a custom size that is a preset is that preset
    if (s->resolution == SETTINGS_RESOLUTION_CUSTOM) {
        int p = settings_resolution_find(s->custom_width, s->custom_height);
        if (p >= 0) s->resolution = p;
    }
    if (s->resolution != SETTINGS_RESOLUTION_CUSTOM) s->aspect = SETTINGS_RESOLUTION_PRESETS[s->resolution].aspect;
    s->layout_count = clamp_int(s->layout_count, 0, APP_LAYOUT_MAX);
    for (int i = 0; i < s->layout_count; i++) layout_clamp(&s->layouts[i]);
    s->look_count = clamp_int(s->look_count, 0, APP_LOOK_MAX);
    // Native (lane aspect-ratio): once the picture is known, each Size is one width_cm can say at it
    sizes_held(s);
}

int settings_equal(const Settings* a, const Settings* b) {
    for (int i = 0; i < TABLE_COUNT; i++) {
        const SettingDesc* d = &TABLE[i];
        if (d->type == SET_STR) {
            if (strcmp(settings_get_str(a, d), settings_get_str(b, d)) != 0) return 0;
        } else if (settings_get(a, d) != settings_get(b, d)) {
            return 0;
        }
    }
    if (a->layout_count != b->layout_count || a->look_count != b->look_count) return 0;
    if (memcmp(a->looks, b->looks, sizeof(AppLook) * (size_t)clamp_int(a->look_count, 0, APP_LOOK_MAX)) != 0) return 0;
    return memcmp(a->layouts, b->layouts, sizeof(AppLayout) * (size_t)clamp_int(a->layout_count, 0, APP_LAYOUT_MAX)) == 0;
}

// ---- per PC and app layouts -----------------------------------------------------------------
// One [screen.<hash>] section each. The keys are the settings' own, found by
// their section and name so the range and kind of each is the table's.

typedef struct {
    const char* key;
    size_t offset;          // into AppLayout
    const char* setting;    // the Settings field it remembers, "section.key"
} LayoutKey;

#define LK(k, g) { #k, offsetof(AppLayout, k), g }
static const LayoutKey LAYOUT_KEYS[] = {
    LK(distance_cm, "screen.distance_cm"), LK(height_cm, "screen.height_cm"),
    LK(azimuth_deg, "screen.azimuth_deg"), LK(tilt_deg, "screen.tilt_deg"),
    LK(rotate_deg, "screen.rotate_deg"), LK(curve, "screen.curve"), LK(width_cm, "screen.width_cm"),
    LK(head_locked, "display.head_locked"), LK(head_follow, "display.head_follow"),
    LK(stereo, "3d.stereo"), LK(separation, "3d.separation"), LK(convergence, "3d.convergence"),
    LK(zoom, "display.zoom"), LK(zoom_x, "display.zoom_x"), LK(zoom_y, "display.zoom_y"),
};
#define LAYOUT_KEY_COUNT ((int)(sizeof(LAYOUT_KEYS) / sizeof(LAYOUT_KEYS[0])))

static const SettingDesc* layout_desc(int i) {
    static const SettingDesc* cache[sizeof(LAYOUT_KEYS) / sizeof(LAYOUT_KEYS[0])];
    if (!cache[i]) cache[i] = settings_find(LAYOUT_KEYS[i].setting);
    return cache[i];
}

// Native (lane perapp-160): the LOOK_KEYS index of a layout's key, -1 for one no look holds
static int layout_look(int i) {
    static signed char cache[sizeof(LAYOUT_KEYS) / sizeof(LAYOUT_KEYS[0])];   // index + 2, 0 not looked up yet
    if (!cache[i]) cache[i] = (signed char)(look_index(layout_desc(i)) + 2);
    return cache[i] - 2;
}

static int* layout_field(AppLayout* l, int i) { return (int*)((char*)l + LAYOUT_KEYS[i].offset); }
static const int* layout_cfield(const AppLayout* l, int i) { return (const int*)((const char*)l + LAYOUT_KEYS[i].offset); }

static void layout_clamp(AppLayout* l) {
    for (int i = 0; i < LAYOUT_KEY_COUNT; i++) {
        const SettingDesc* d = layout_desc(i);
        *layout_field(l, i) = clamp_int(*layout_field(l, i), d->min, d->max);
    }
    if (l->head_locked) l->head_follow = 0;
}

unsigned settings_app_hash(const char* host, const char* app) {
    if (!app || !*app) return 0;
    unsigned h = 2166136261u;   // FNV-1a over the names, lower case, a newline between
    for (const char* p = host ? host : ""; *p; p++) {
        h = (h ^ (unsigned)tolower((unsigned char)*p)) * 16777619u;
    }
    h = (h ^ (unsigned)'\n') * 16777619u;
    for (const char* p = app; *p; p++) {
        h = (h ^ (unsigned)tolower((unsigned char)*p)) * 16777619u;
    }
    return h ? h : 1u;
}

const AppLayout* settings_layout_find(const Settings* s, unsigned hash) {
    if (!hash) return NULL;
    for (int i = 0; i < s->layout_count && i < APP_LAYOUT_MAX; i++) {
        if (s->layouts[i].hash == hash) return &s->layouts[i];
    }
    return NULL;
}

void settings_layout_snapshot(const Settings* s, AppLayout* out) {
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < LAYOUT_KEY_COUNT; i++) {
        // native (lane perapp-160): what the app's look holds is the look's to keep, not the layout's
        int look = s->look_app ? layout_look(i) : -1;
        *layout_field(out, i) = look >= 0 ? s->look_general[look] : settings_get(s, layout_desc(i));
    }
    layout_clamp(out);
}

void settings_layout_apply(Settings* s, const AppLayout* l) {
    for (int i = 0; i < LAYOUT_KEY_COUNT; i++) {
        if (s->look_app && layout_look(i) >= 0) continue;   // native (lane perapp-160)
        settings_set(s, layout_desc(i), *layout_cfield(l, i));
    }
    settings_clamp(s);
}

int settings_layout_same(const AppLayout* a, const AppLayout* b) {
    for (int i = 0; i < LAYOUT_KEY_COUNT; i++) {
        if (*layout_cfield(a, i) != *layout_cfield(b, i)) return 0;
    }
    return 1;
}

static void layout_remove_at(Settings* s, int at) {
    for (int i = at; i + 1 < s->layout_count; i++) s->layouts[i] = s->layouts[i + 1];
    s->layout_count--;
    memset(&s->layouts[s->layout_count], 0, sizeof(AppLayout));
}

// A slot at the end for a hash, the oldest dropped to make room
static AppLayout* layout_add(Settings* s, unsigned hash) {
    if (s->layout_count >= APP_LAYOUT_MAX) layout_remove_at(s, 0);
    AppLayout* l = &s->layouts[s->layout_count++];
    memset(l, 0, sizeof(*l));
    l->hash = hash;
    return l;
}

int settings_layout_store(Settings* s, unsigned hash, const AppLayout* l) {
    if (!hash) return 0;
    AppLayout copy = *l;
    copy.hash = hash;
    layout_clamp(&copy);
    for (int i = 0; i < s->layout_count && i < APP_LAYOUT_MAX; i++) {
        if (s->layouts[i].hash != hash) continue;
        // native (lane perapp-160): kept as they were for when per_app_look is off again
        for (int k = 0; k < LAYOUT_KEY_COUNT && s->look_app; k++) {
            if (layout_look(k) >= 0) *layout_field(&copy, k) = *layout_cfield(&s->layouts[i], k);
        }
        if (settings_layout_same(&s->layouts[i], &copy)) return 0;
        layout_remove_at(s, i);
        break;
    }
    *layout_add(s, hash) = copy;
    return 1;
}

int settings_layout_forget(Settings* s, unsigned hash) {
    for (int i = 0; i < s->layout_count && i < APP_LAYOUT_MAX; i++) {
        if (s->layouts[i].hash == hash && hash) {
            layout_remove_at(s, i);
            return 1;
        }
    }
    return 0;
}

// ---- per PC and app looks (native, lane perapp-160) ----------------------------------------------------
// What an app keeps of its own with per_app_look on. This list is the one place: a setting added here is kept, put
// back, read and written with the rest (xr_place.c lookIntoContext is what shows one that the context has a copy of).
// The key's name is what the section has, so no two may share it.
static const char* const LOOK_KEYS[] = {
    "vr.picture_brightness", "vr.picture_contrast", "vr.picture_gamma", "vr.picture_saturation",
    "display.glow", "display.glow_level", "display.glow_spread",
    "screen.crop_left", "screen.crop_right", "screen.crop_top", "screen.crop_bottom", "screen.edge_fade", "screen.corner_radius",
    "screen.shape",
    "vr.environment", "vr.passthrough",   // the picker sets both
    "rooms.room_4_seat", "rooms.room_5_seat", "rooms.room_6_seat",
    "rooms.room_4_glow", "rooms.room_5_glow", "rooms.room_6_glow",   // the Glow row in a room
    "3d.stereo_source", "vr.depth_source", "3d.separation", "3d.convergence",
    "3d.swap_eyes",
    "screen.split",   // which split; where its screens stand is for every app
};
#define LOOK_KEY_COUNT ((int)(sizeof(LOOK_KEYS) / sizeof(LOOK_KEYS[0])))
_Static_assert(sizeof(LOOK_KEYS) / sizeof(LOOK_KEYS[0]) <= APP_LOOK_KEYS_MAX, "a look has a bit and a value for each key");

static const SettingDesc* look_desc(int i) {
    static const SettingDesc* cache[sizeof(LOOK_KEYS) / sizeof(LOOK_KEYS[0])];
    if (!cache[i]) cache[i] = settings_find(LOOK_KEYS[i]);
    return cache[i];
}

static int look_index(const SettingDesc* d) {
    for (int i = 0; i < LOOK_KEY_COUNT; i++) {
        if (look_desc(i) == d) return i;
    }
    return -1;
}

int settings_look_keys(const char* const** keys) {
    if (keys) *keys = LOOK_KEYS;
    return LOOK_KEY_COUNT;
}

int settings_look_wanted(const Settings* s) { return s->per_app && s->per_app_look; }

const AppLook* settings_look_find(const Settings* s, unsigned hash) {
    for (int i = 0; hash && i < s->look_count && i < APP_LOOK_MAX; i++) {
        if (s->looks[i].hash == hash) return &s->looks[i];
    }
    return NULL;
}

int settings_look_value(const AppLook* l, const char* key, int* value) {
    int i = look_index(settings_find(key));
    if (!l || i < 0 || !(l->has & (1u << i))) return 0;
    if (value) *value = l->v[i];
    return 1;
}

static void look_remove_at(Settings* s, int at) {
    for (int i = at; i + 1 < s->look_count; i++) s->looks[i] = s->looks[i + 1];
    s->look_count--;
    memset(&s->looks[s->look_count], 0, sizeof(AppLook));
}

// An app's look moved to the end, the last to be dropped, or a new one there
static AppLook* look_slot(Settings* s, unsigned hash) {
    AppLook l = { .hash = hash };
    for (int i = 0; i < s->look_count; i++) {
        if (s->looks[i].hash != hash) continue;
        l = s->looks[i];
        look_remove_at(s, i);
        break;
    }
    if (s->look_count >= APP_LOOK_MAX) look_remove_at(s, 0);
    s->looks[s->look_count] = l;
    return &s->looks[s->look_count++];
}

// The general values, with l's over them (NULL none), in force. 1 when a setting changed.
static int look_into(Settings* s, const AppLook* l) {
    int changed = 0;
    for (int i = 0; i < LOOK_KEY_COUNT; i++) {
        const SettingDesc* d = look_desc(i);
        int was = settings_get(s, d);
        settings_set(s, d, l && (l->has & (1u << i)) ? l->v[i] : s->look_general[i]);
        changed |= settings_get(s, d) != was;
    }
    return changed;
}

static int look_show(Settings* s, const AppLook* l) {
    int changed = look_into(s, l);
    settings_clamp(s);
    for (int i = 0; i < LOOK_KEY_COUNT; i++) s->look_seen[i] = (short)settings_get(s, look_desc(i));
    return changed;
}

int settings_look_begin(Settings* s, unsigned hash) {
    if (!settings_look_wanted(s)) hash = 0;
    if (hash == s->look_app) return 0;
    int changed = 0;
    if (s->look_app) {
        settings_look_keep(s);
        changed = look_show(s, NULL);
    }
    s->look_app = hash;
    if (hash) {
        for (int i = 0; i < LOOK_KEY_COUNT; i++) s->look_general[i] = (short)settings_get(s, look_desc(i));
        changed |= look_show(s, settings_look_find(s, hash));
    }
    return changed;
}

int settings_look_keep(Settings* s) {
    AppLook* l = NULL;
    for (int i = 0; s->look_app && i < LOOK_KEY_COUNT; i++) {
        int v = settings_get(s, look_desc(i));
        if (v == s->look_seen[i]) continue;
        if (!l) l = look_slot(s, s->look_app);
        l->has |= 1u << i;
        l->v[i] = s->look_seen[i] = (short)v;
    }
    return l != NULL;
}

int settings_look_forget(Settings* s, unsigned hash) {
    int changed = 0;
    for (int i = 0; hash && i < s->look_count; i++) {
        if (s->looks[i].hash != hash) continue;
        look_remove_at(s, i);
        changed = 1;
        break;
    }
    if (hash && hash == s->look_app) changed |= look_show(s, NULL);
    return changed;
}

int settings_head_lock_cell(const Settings* s) {
    return s->head_locked ? 1 : (s->head_follow ? 2 : 0);
}

// "screen.<hex>", the section of one remembered layout. 0 when it is not one.
static unsigned layout_section_hash(const char* section) {
    if (strncasecmp(section, "screen.", 7) != 0 || !section[7]) return 0;
    char* end;
    unsigned long v = strtoul(section + 7, &end, 16);
    return *end || v == 0 || v > 0xFFFFFFFFul ? 0 : (unsigned)v;
}

// "screen.look.<hex>", the section of one app's look, 0 when it is not one. Named so that a version without looks takes
// it for a layout's section it cannot read and leaves its keys alone.
static unsigned look_section_hash(const char* section) {
    if (strncasecmp(section, "screen.look.", 12) != 0 || !isxdigit((unsigned char)section[12])) return 0;
    char* end;
    unsigned long v = strtoul(section + 12, &end, 16);
    return *end || v > 0xFFFFFFFFul ? 0 : (unsigned)v;
}

// ---- text form -------------------------------------------------------------------------

typedef struct { char* p; size_t len, cap; } Buf;

static void buf_add(Buf* b, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char tmp[1024];
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof tmp) n = (int)sizeof tmp - 1;
    if (b->len + (size_t)n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        while (nc < b->len + (size_t)n + 1) nc *= 2;
        char* np = realloc(b->p, nc);
        if (!np) return;
        b->p = np;
        b->cap = nc;
    }
    memcpy(b->p + b->len, tmp, (size_t)n);
    b->len += (size_t)n;
    b->p[b->len] = 0;
}

static void value_text(const Settings* s, const SettingDesc* d, char* out, size_t cap) {
    switch (d->type) {
    case SET_BOOL: snprintf(out, cap, "%s", settings_get(s, d) ? "true" : "false"); break;
    case SET_INT: snprintf(out, cap, "%d", settings_get(s, d)); break;
    case SET_ENUM: {
        int v = clamp_int(settings_get(s, d), 0, d->nnames - 1);
        snprintf(out, cap, "%s", d->names[v]);
        break;
    }
    case SET_STR: snprintf(out, cap, "%s", settings_get_str(s, d)); break;
    }
}

static void range_note(const SettingDesc* d, char* out, size_t cap) {
    out[0] = 0;
    if (d->type == SET_INT) {
        snprintf(out, cap, " [%d..%d]", d->min, d->max);
    } else if (d->type == SET_ENUM) {
        size_t n = 0;
        n += (size_t)snprintf(out + n, cap - n, " [");
        for (int i = 0; i < d->nnames && n < cap; i++) {
            n += (size_t)snprintf(out + n, cap - n, "%s%s", i ? " | " : "", d->names[i]);
        }
        if (n < cap) snprintf(out + n, cap - n, "]");
    } else if (d->type == SET_BOOL) {
        snprintf(out, cap, " [true | false]");
    }
}

static Settings* screen_widths_out(const Settings* s);

char* settings_to_text(const Settings* s) {
    // native (lane aspect-ratio): with the sizes in force, the copy that has the real widths (settings_screen_picture)
    Settings* real = screen_widths_out(s);
    if (real) s = real;
    // native (lane perapp-160): with an app's look in force, the general values it stands over
    if (s->look_app) {
        if (!real) {
            real = malloc(sizeof *real);
            if (!real) return NULL;
            *real = *s;
            s = real;
        }
        look_into(real, NULL);
    }
    Buf b = { 0 };
    buf_add(&b, "# Moonlight XR Native settings.\n"
                "#\n"
                "# Every setting is listed. A line that starts with '#' is at its default and\n"
                "# is ignored, so a default that changes in a later version reaches this file.\n"
                "# To change a setting remove the '#' and edit the value; set it back to the\n"
                "# default (or comment it out again) to follow the program's default.\n"
                "# Unknown keys are ignored and are dropped the next time the program saves.\n");
    Settings defaults;
    settings_defaults(&defaults);
    const char* section = "";
    for (int i = 0; i < TABLE_COUNT; i++) {
        const SettingDesc* d = &TABLE[i];
        if (strcmp(section, d->section) != 0) {
            buf_add(&b, "\n[%s]\n", d->section);
            section = d->section;
        }
        char val[256], def[256], range[512];
        _Static_assert(sizeof s->split_two <= sizeof val && sizeof s->split_three <= sizeof val
                       && sizeof s->split_wide <= sizeof val, "the longest texts fit");
        value_text(s, d, val, sizeof val);
        value_text(&defaults, d, def, sizeof def);
        range_note(d, range, sizeof range);
        buf_add(&b, "# %s%s (default %s)\n", d->doc, range, def[0] ? def : "empty");
        buf_add(&b, "%s%s = %s\n", settings_is_default(s, d) ? "#" : "", d->key, val);
    }
    for (int n = 0; n < s->layout_count && n < APP_LAYOUT_MAX; n++) {
        const AppLayout* l = &s->layouts[n];
        buf_add(&b, "\n[screen.%08x]\n", l->hash);
        if (n == 0) {
            buf_add(&b, "# Remembered layouts, one section for each PC and app (Remember per app on the Screen\n"
                        "# tab). The name is a hash of the PC's and the app's names. The keys are the\n"
                        "# settings' own: screen placement, head lock, the 3D state and the zoom. Delete a section\n"
                        "# to forget the app, or use Forget on the Screen tab while it streams.\n");
        }
        for (int i = 0; i < LAYOUT_KEY_COUNT; i++) {
            const SettingDesc* d = layout_desc(i);
            int v = *layout_cfield(l, i);
            if (d->type == SET_BOOL) buf_add(&b, "%s = %s\n", LAYOUT_KEYS[i].key, v ? "true" : "false");
            else buf_add(&b, "%s = %d\n", LAYOUT_KEYS[i].key, v);
        }
        if (l->size_cm > 0) buf_add(&b, "size_cm = %d\n", l->size_cm);   // native (lane aspect-ratio)
    }
    // native (lane perapp-160)
    Settings* scratch = s->look_count > 0 ? malloc(sizeof *scratch) : NULL;
    if (scratch) *scratch = *s;
    for (int n = 0; scratch && n < s->look_count && n < APP_LOOK_MAX; n++) {
        const AppLook* l = &s->looks[n];
        buf_add(&b, "\n[screen.look.%08x]\n", l->hash);
        if (n == 0) {
            buf_add(&b, "# An app's own look (Look per app on the Screen tab), one section for each PC and app, named\n"
                        "# as the layouts are: only the settings changed in that app. The others are the ones above.\n");
        }
        for (int i = 0; i < LOOK_KEY_COUNT; i++) {
            if (!(l->has & (1u << i))) continue;
            char val[UI_STR_MAX + 8];
            settings_set(scratch, look_desc(i), l->v[i]);
            value_text(scratch, look_desc(i), val, sizeof val);
            buf_add(&b, "%s = %s\n", look_desc(i)->key, val);
        }
    }
    free(scratch);
    free(real);
    return b.p ? b.p : strdup("");
}

static char* trim(char* s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char* e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) e--;
    *e = 0;
    return s;
}

static int parse_bool(const char* v, int* out) {
    static const char* const T[] = { "true", "on", "yes", "1", "y" };
    static const char* const F[] = { "false", "off", "no", "0", "n" };
    for (size_t i = 0; i < 5; i++) {
        if (streq_ci(v, T[i])) { *out = 1; return 1; }
        if (streq_ci(v, F[i])) { *out = 0; return 1; }
    }
    return 0;
}

static int apply_value(Settings* s, const SettingDesc* d, const char* v, SettingsLoadInfo* info) {
    if (d->type == SET_STR) {
        settings_set_str(s, d, v);
        return 1;
    }
    int x = 0;
    if (d->type == SET_BOOL && strcmp(d->key, "stats") == 0 && (streq_ci(v, "hud") || streq_ci(v, "lite") || streq_ci(v, "full") || streq_ci(v, "graphs"))) {
        // native: `stats = hud` is stats on, in the HUD style
        s->stats = 1;
        s->stats_style = streq_ci(v, "hud") ? 1 : streq_ci(v, "lite") ? 2 : streq_ci(v, "graphs") ? 3 : 0;
        return 1;
    }
    if (d->type == SET_BOOL) {
        if (!parse_bool(v, &x)) return 0;
    } else if (d->type == SET_ENUM) {
        int found = -1;
        for (int i = 0; i < d->nnames; i++) {
            if (streq_ci(v, d->names[i])) { found = i; break; }
        }
        if (found < 0 && d->names == SETTINGS_RESOLUTIONS) {
            // Native (lane aspect-ratio): any width x height (a size a hand or an older version wrote that is no
            // preset) is a custom size, in the aspect nearest its shape; a number is one of the six sizes the
            // list had before, nothing past them
            int rw = 0, rh = 0, used = 0;
            char* end;
            long n = strtol(v, &end, 10);
            if (sscanf(v, "%d%*[xX]%d%n", &rw, &rh, &used) == 2 && v[used] == 0) {
                if (rw < 256 || rh < 256 || rw > 8192 || rh > 8192) return 0;
                settings_set_resolution_size(s, rw, rh);
                if (s->resolution == SETTINGS_RESOLUTION_CUSTOM) s->aspect = settings_aspect_nearest(rw, rh);
                return 1;
            }
            if (end == v || *end || n < 0 || n >= RES_LEGACY_COUNT) return 0;
            found = (int)n;
        }
        if (found < 0 && d->names == LANGUAGE_NAMES && ui_lang_find(v) >= 0) {
            // pt_BR as the locale spells it, for pt-BR
            found = 1 + ui_lang_find(v);
        }
        if (found < 0 && d->names == STATS_POS_NAMES && streq_ci(v, "wrist")) found = 1;   // 1.6.0's own builds before Right wrist
        if (found < 0) {
            char* end;
            long n = strtol(v, &end, 10);
            int b = 0;
            if (strcmp(d->key, "controller_model") == 0 && parse_bool(v, &b)) {
                // Native: the key was a switch (true/false) before it was a kind
                found = b ? CONTROLLER_MODEL_FRAME : CONTROLLER_MODEL_OFF;
            } else if (strcmp(d->key, "controller_model") == 0 && (streq_ci(v, "generic")
                       || (end != v && !*end && n >= 0 && n < (long)(sizeof(MODEL_OLD_INDEX) / sizeof(MODEL_OLD_INDEX[0]))))) {
                // Native (lane fix-polish): the generic controller is gone, its name reads as the
                // Frame's, and a number is the kind it was before
                found = streq_ci(v, "generic") ? CONTROLLER_MODEL_FRAME : MODEL_OLD_INDEX[n];
            } else if (strcmp(d->key, "depth_source") == 0 && (streq_ci(v, "midas") || streq_ci(v, "zipdepth-int8")
                       || (end != v && !*end && n >= 0 && n < (long)(sizeof(DEPTH_OLD_INDEX) / sizeof(DEPTH_OLD_INDEX[0]))))) {
                // Legacy depth_source names and indices: midas loads as zipdepth, 1.4.0's ZipDepth Light
                // (zipdepth-int8) as zipdepth-light, and numeric indices keep 1.4.0's meaning.
                found = streq_ci(v, "midas") ? DEPTH_SOURCE_FULL : streq_ci(v, "zipdepth-int8") ? DEPTH_SOURCE_LIGHT
                      : DEPTH_OLD_INDEX[n];
            } else {
                if (end == v || *end || n < 0 || n >= d->nnames) return 0;
                found = (int)n;
            }
        }
        x = found;
    } else {
        char* end;
        errno = 0;
        long n = strtol(v, &end, 10);
        if (end == v || *end) {
            // a trailing unit or fraction ("8 px", "1.5") is not a number we know
            return 0;
        }
        if (errno == ERANGE || n > 1000000000L || n < -1000000000L) n = n < 0 ? d->min : d->max;
        if (n < d->min || n > d->max) {
            if (info) info->clamped++;
        }
        x = (int)n;
    }
    settings_set(s, d, x);
    return 1;
}

void settings_from_text(Settings* s, const char* text, SettingsLoadInfo* info) {
    SettingsLoadInfo local = { 0 };
    if (!info) info = &local;
    memset(info, 0, sizeof(*info));
    char section[64] = "";
    AppLayout* layout = NULL;   // the slot a [screen.<hash>] section fills
    int in_layout = 0;
    unsigned look = 0;   // native (lane perapp-160): the app a [screen.look.<hash>] section is
    if (!text) return;
    if (strncmp(text, "\xEF\xBB\xBF", 3) == 0) text += 3;   // a byte order mark from an editor
    const char* p = text;
    while (p && *p) {
        const char* eol = strchr(p, '\n');
        size_t n = eol ? (size_t)(eol - p) : strlen(p);
        char line[1024];
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = eol ? eol + 1 : NULL;
        char* l = trim(line);
        if (!*l || *l == '#' || *l == ';') continue;
        if (*l == '[') {
            char* close = strchr(l, ']');
            if (!close) { info->bad++; continue; }
            *close = 0;
            snprintf(section, sizeof section, "%s", trim(l + 1));
            layout = NULL;
            in_layout = strncasecmp(section, "screen.", 7) == 0 && section[7];
            look = look_section_hash(section);
            if (in_layout && !look) {
                unsigned hash = layout_section_hash(section);
                if (hash) {
                    layout = (AppLayout*)settings_layout_find(s, hash);
                    if (!layout) {
                        Settings dflt;
                        settings_defaults(&dflt);
                        layout = layout_add(s, hash);
                        AppLayout base;
                        settings_layout_snapshot(&dflt, &base);
                        base.hash = hash;
                        *layout = base;
                    }
                }
            }
            continue;
        }
        char* eq = strchr(l, '=');
        if (!eq) { info->bad++; continue; }
        *eq = 0;
        char* key = trim(l);
        char* val = trim(eq + 1);
        size_t vl = strlen(val);
        if (vl >= 2 && val[0] == '"' && val[vl - 1] == '"') { val[vl - 1] = 0; val++; }
        if (look) {
            // native (lane perapp-160): one of an app's own, read as the setting itself is
            int li = -1;
            for (int i = 0; i < LOOK_KEY_COUNT && li < 0; i++) {
                if (streq_ci(look_desc(i)->key, key)) li = i;
            }
            if (li < 0) { info->unknown++; continue; }
            Settings one;
            if (!apply_value(&one, look_desc(li), val, info)) { info->bad++; continue; }
            AppLook* al = (AppLook*)settings_look_find(s, look);
            if (!al) al = look_slot(s, look);
            al->has |= 1u << li;
            al->v[li] = (short)settings_get(&one, look_desc(li));
            info->applied++;
            continue;
        }
        if (in_layout) {
            // a remembered layout's key: never one of the settings in force
            int found = -1;
            for (int i = 0; i < LAYOUT_KEY_COUNT && found < 0; i++) {
                if (layout && streq_ci(LAYOUT_KEYS[i].key, key)) found = i;
            }
            if (found < 0 && layout && streq_ci(key, "size_cm")) {
                // native (lane aspect-ratio): the layout's Size beside its real width_cm (settings_screen_picture)
                char* end;
                long n = strtol(val, &end, 10);
                if (end == val || *end) { info->bad++; continue; }
                layout->size_cm = clamp_int(n < 0 ? 0 : n > 800 ? 800 : (int)n, 0, 800);
                info->applied++;
                continue;
            }
            if (found < 0) { info->unknown++; continue; }
            const SettingDesc* ld = layout_desc(found);
            int x = 0;
            if (ld->type == SET_BOOL) {
                if (!parse_bool(val, &x)) { info->bad++; continue; }
            } else {
                char* end;
                errno = 0;
                long n = strtol(val, &end, 10);
                if (end == val || *end) { info->bad++; continue; }
                if (errno == ERANGE || n > 1000000000L || n < -1000000000L) n = n < 0 ? ld->min : ld->max;
                if (n < ld->min || n > ld->max) info->clamped++;
                x = (int)n;
            }
            *layout_field(layout, found) = clamp_int(x, ld->min, ld->max);
            info->applied++;
            continue;
        }
        const SettingDesc* d = NULL;
        for (int i = 0; i < TABLE_COUNT && !d; i++) {
            if (streq_ci(TABLE[i].section, section) && streq_ci(TABLE[i].key, key)) d = &TABLE[i];
        }
        if (!d) d = settings_find(key);   // moved to another section: still the same setting
        // native (lane wave6-i18n): [ui] language is new; the [stream] language old files may
        // carry was a dead key with other values ("default"), so it stays unknown
        if (d && d->names == LANGUAGE_NAMES && !streq_ci(section, "ui")) d = NULL;
        if (!d) { info->unknown++; continue; }
        if (apply_value(s, d, val, info)) info->applied++;
        else info->bad++;
    }
    settings_clamp(s);
}

// ---- files ---------------------------------------------------------------------------------

const char* settings_default_path(char* buf, size_t cap) {
    const char* dir = getenv("MLXR_CONFIG_DIR");
    if (dir && *dir) {
        snprintf(buf, cap, "%s/config.ini", dir);
        return buf;
    }
    const char* home = getenv("HOME");
    snprintf(buf, cap, "%s/.config/moonlight-xr/config.ini", home && *home ? home : ".");
    return buf;
}

static int mkdir_p(const char* path) {
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char* c = tmp + 1; *c; c++) {
        if (*c == '/') {
            *c = 0;
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -errno;
            *c = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -errno;
    return 0;
}

// The whole file as a string (malloc'd), or NULL with errno set (ENOENT for no file)
static char* read_text_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    char* text = NULL;
    size_t len = 0, cap = 0;
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0) {
        if (len + got + 1 > cap) {
            cap = (len + got + 1) * 2;
            char* nt = realloc(text, cap);
            if (!nt) { free(text); fclose(f); errno = ENOMEM; return NULL; }
            text = nt;
        }
        memcpy(text + len, chunk, got);
        len += got;
    }
    int err = ferror(f);
    fclose(f);
    if (err) { free(text); errno = EIO; return NULL; }
    if (!text) text = strdup("");
    else text[len] = 0;
    return text;
}

int settings_load(Settings* s, const char* path, SettingsLoadInfo* info) {
    char def[1024];
    if (!path) path = settings_default_path(def, sizeof def);
    char* text = read_text_file(path);
    if (!text) return errno == ENOENT ? 1 : -1;
    settings_from_text(s, text, info);
    // native (lane laser-mouse): what an older version's save left out of config.ini
    char kp[1100];
    char* keep = read_text_file(settings_keep_path(path, kp, sizeof kp));
    if (keep) {
        int kept = settings_keep_from_text(s, text, keep);
        if (info) info->kept = kept;
        free(keep);
    }
    free(text);
    return 0;
}

int settings_save(const Settings* s, const char* path) {
    char def[1024];
    if (!path) path = settings_default_path(def, sizeof def);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char* slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = 0;
        int r = mkdir_p(dir);
        if (r) return r;
    }
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    char* text = settings_to_text(s);
    if (!text) return -ENOMEM;
    FILE* f = fopen(tmp, "wb");
    if (!f) { free(text); return -errno; }
    size_t n = strlen(text);
    int ok = fwrite(text, 1, n, f) == n;
    ok = (fclose(f) == 0) && ok;
    free(text);
    if (!ok) { unlink(tmp); return -EIO; }
    if (rename(tmp, path) != 0) { int e = errno; unlink(tmp); return -e; }
    // native (lane laser-mouse): and config.keep.ini beside it, while one of its keys is away from its
    // default (at the default there is nothing an older version's save could lose, and no file is left).
    // config.ini is what counts, so a keep file that cannot be written does not fail the save: a step back
    // to an older version would then lose the keys config.ini alone has, as it did before.
    char kp[1100], ktmp[1200];
    settings_keep_path(path, kp, sizeof kp);
    if (!settings_keep_needed(s)) {
        unlink(kp);
        return 0;
    }
    snprintf(ktmp, sizeof ktmp, "%s.tmp", kp);
    char* keep = settings_keep_to_text(s);
    FILE* kf = keep ? fopen(ktmp, "wb") : NULL;
    if (kf) {
        size_t kn = strlen(keep);
        int kok = fwrite(keep, 1, kn, kf) == kn;
        kok = (fclose(kf) == 0) && kok;
        if (!kok || rename(ktmp, kp) != 0) unlink(ktmp);
    }
    free(keep);
    return 0;
}

// ---- config.keep.ini (native, lane laser-mouse) ----------------------------------------------

// The keys older versions drop from config.ini that are kept beside it: 1.3.3 and 1.3.4 save
// config.ini from their own table and leave out every key they do not know. Only choices worth
// carrying over a step back and forward are listed; a key added here must be one those versions
// never had, or its value there (the one config.ini keeps) would be overruled.
static const struct { const char* section; const char* key; } KEEP_KEYS[] = {
    { "vr", "mouse_switching" },
    { "display", "cpu_all_cores" },   // native (1.4.0)
    { "network", "hotspot_off" },     // native (lane flatfix2)
    { "display", "vr_rate_restart" }, // native (lane vrrate)
    { "stream", "ten_bit" },          // native (lane hdr10)
    { "stream", "hdr" },              // native (lane hdr10)
    { "stream", "hdr_white" },        // native (lane hdr10)
    { "stream", "hdr_black" },        // native (lane hdr10)
    { "stream", "hdr_saturation" },   // native (lane hdr10)
    { "stream", "microphone" },       // native: Artemis/Apollo mic passthrough
};
#define KEEP_COUNT ((int)(sizeof KEEP_KEYS / sizeof KEEP_KEYS[0]))

static const SettingDesc* keep_desc(int i) {
    for (int t = 0; t < TABLE_COUNT; t++) {
        if (streq_ci(TABLE[t].section, KEEP_KEYS[i].section) && streq_ci(TABLE[t].key, KEEP_KEYS[i].key)) return &TABLE[t];
    }
    return NULL;
}

int settings_keep_needed(const Settings* s) {
    for (int i = 0; i < KEEP_COUNT; i++) {
        const SettingDesc* d = keep_desc(i);
        if (d && !settings_is_default(s, d)) return 1;
    }
    return 0;
}

const char* settings_keep_path(const char* configPath, char* buf, size_t cap) {
    char def[1024];
    if (!configPath) configPath = settings_default_path(def, sizeof def);
    size_t n = strlen(configPath);
    static const char INI[] = "config.ini";
    size_t in = sizeof INI - 1;
    if (n >= in && strcmp(configPath + n - in, INI) == 0 && (n == in || configPath[n - in - 1] == '/')) {
        snprintf(buf, cap, "%.*sconfig.keep.ini", (int)(n - in), configPath);
    }
    else {
        snprintf(buf, cap, "%s.keep", configPath);
    }
    return buf;
}

char* settings_keep_to_text(const Settings* s) {
    Buf b = { 0 };
    buf_add(&b, "# Moonlight XR Native: a copy of the settings in config.ini that versions before 1.4.0 do\n"
                "# not know. Those versions leave them out of config.ini when they save it, so after going\n"
                "# back to one and forward again they are taken from here. config.ini wins whenever it has\n"
                "# a line for the key (set, or commented out at its default). Written with config.ini.\n");
    const char* section = "";
    for (int i = 0; i < KEEP_COUNT; i++) {
        const SettingDesc* d = keep_desc(i);
        if (!d) continue;
        if (strcmp(section, d->section) != 0) {
            buf_add(&b, "\n[%s]\n", d->section);
            section = d->section;
        }
        char val[UI_STR_MAX + 8];
        value_text(s, d, val, sizeof val);
        buf_add(&b, "%s = %s\n", d->key, val);
    }
    return b.p ? b.p : strdup("");
}

// Whether a config.ini text has a line for key, active or commented out, in any section (a key
// that moved section is still the same setting, as settings_from_text reads it)
static int text_names_key(const char* text, const char* key) {
    size_t kl = strlen(key);
    for (const char* p = text; p && *p;) {
        const char* eol = strchr(p, '\n');
        const char* l = p;
        p = eol ? eol + 1 : NULL;
        while (*l == ' ' || *l == '\t') l++;
        while (*l == '#' || *l == ';' || *l == ' ' || *l == '\t') l++;
        if (strncasecmp(l, key, kl) != 0) continue;
        l += kl;
        while (*l == ' ' || *l == '\t') l++;
        if (*l == '=') return 1;
    }
    return 0;
}

int settings_keep_from_text(Settings* s, const char* configText, const char* keepText) {
    if (!keepText) return 0;
    int kept = 0;
    for (int i = 0; i < KEEP_COUNT; i++) {
        if (configText && text_names_key(configText, KEEP_KEYS[i].key)) continue;
        // the keep file's own line for it, through the same reader as config.ini (one key at a time)
        char one[UI_STR_MAX + 160];
        char section[64] = "";
        for (const char* p = keepText; p && *p;) {
            const char* eol = strchr(p, '\n');
            size_t n = eol ? (size_t)(eol - p) : strlen(p);
            char line[UI_STR_MAX + 128];
            if (n >= sizeof line) n = sizeof line - 1;
            memcpy(line, p, n);
            line[n] = 0;
            p = eol ? eol + 1 : NULL;
            char* l = trim(line);
            if (*l == '[') {
                char* close = strchr(l, ']');
                if (close) { *close = 0; snprintf(section, sizeof section, "%s", trim(l + 1)); }
                continue;
            }
            if (!*l || *l == '#' || *l == ';' || !streq_ci(section, KEEP_KEYS[i].section)) continue;
            char* eq = strchr(l, '=');
            if (!eq) continue;
            *eq = 0;
            if (!streq_ci(trim(l), KEEP_KEYS[i].key)) continue;
            snprintf(one, sizeof one, "[%s]\n%s = %s\n", KEEP_KEYS[i].section, KEEP_KEYS[i].key, trim(eq + 1));
            SettingsLoadInfo li;
            settings_from_text(s, one, &li);
            kept += li.applied > 0;
            break;
        }
    }
    return kept;
}

// ---- derived ---------------------------------------------------------------------------------

void settings_resolution(const Settings* s, int* w, int* h) {
    int r = clamp_int(s->resolution, 0, SETTINGS_RESOLUTION_CUSTOM);
    int ww = r == SETTINGS_RESOLUTION_CUSTOM ? clamp_int(s->custom_width, 256, 8192) : SETTINGS_RESOLUTION_PRESETS[r].width;
    int hh = r == SETTINGS_RESOLUTION_CUSTOM ? clamp_int(s->custom_height, 256, 8192) : SETTINGS_RESOLUTION_PRESETS[r].height;
    if (w) *w = ww;
    if (h) *h = hh;
}

// ---- Native (lane aspect-ratio): the Aspect ratio and its lists ------------------------------------------

int settings_resolution_find(int width, int height) {
    for (int i = 0; i < RES_PRESET_COUNT; i++) {
        if (SETTINGS_RESOLUTION_PRESETS[i].width == width && SETTINGS_RESOLUTION_PRESETS[i].height == height) return i;
    }
    return -1;
}

int settings_aspect_nearest(int width, int height) {
    static const double RATIO[SETTINGS_ASPECT_COUNT] = { 4.0 / 3.0, 16.0 / 9.0, 16.0 / 10.0, 21.0 / 9.0, 32.0 / 9.0 };
    if (width <= 0 || height <= 0) return SETTINGS_ASPECT_16_9;
    // compared as log ratios, so 2:1 is as far from 16:9 as 16:9 is from 2:1 the other way
    double r = log((double)width / height);
    int best = SETTINGS_ASPECT_16_9;
    for (int a = 0; a < SETTINGS_ASPECT_COUNT; a++) {
        if (fabs(r - log(RATIO[a])) < fabs(r - log(RATIO[best]))) best = a;
    }
    return best;
}

int settings_aspect_presets(int aspect, int* out, int cap) {
    int n = 0;
    for (int i = 0; i < RES_PRESET_COUNT; i++) {
        if (SETTINGS_RESOLUTION_PRESETS[i].aspect != aspect) continue;
        // smallest first: the table is in that order within each aspect
        if (out && n < cap) out[n] = i;
        n++;
    }
    return n;
}

void settings_set_resolution_size(Settings* s, int width, int height) {
    int p = settings_resolution_find(width, height);
    if (p >= 0) {
        s->resolution = p;
        s->aspect = SETTINGS_RESOLUTION_PRESETS[p].aspect;
        return;
    }
    s->resolution = SETTINGS_RESOLUTION_CUSTOM;
    s->custom_width = clamp_int(width, 256, 8192);
    s->custom_height = clamp_int(height, 256, 8192);
}

void settings_set_aspect(Settings* s, int aspect, int h264) {
    if (aspect < 0 || aspect >= SETTINGS_ASPECT_COUNT || aspect == s->aspect) return;
    int h = 0;
    settings_resolution(s, NULL, &h);
    int list[RES_PRESET_COUNT];
    int n = settings_aspect_presets(aspect, list, RES_PRESET_COUNT);
    int best = -1;
    for (int pass = 0; pass < 2 && best < 0; pass++) {
        for (int i = 0; i < n; i++) {
            const SettingsResolution* r = &SETTINGS_RESOLUTION_PRESETS[list[i]];
            if (pass == 0 && settings_resolution_limit(r->width, r->height, h264) != SETTINGS_SIZE_OK) continue;
            // strictly nearer only: of two as near, the lower one (listed first) stays
            if (best < 0 || abs(r->height - h) < abs(SETTINGS_RESOLUTION_PRESETS[best].height - h)) best = list[i];
        }
    }
    s->aspect = aspect;
    s->resolution = best;
}

// ---- Native (lane aspect-ratio): the Size beside the real width ---------------------------------------------

// layoutAspectWidthScale's sum, in whole numbers first, so an exact 16:9 picture is exactly 1
static double picture_scale(int w, int h) {
    return w > 0 && h > 0 ? ((double)w * 9.0) / ((double)h * 16.0) : 0.0;
}

// A Size's real width at a picture, held to what width_cm takes (older versions read 80..800 cm)
static int real_width(int size, double k) {
    const SettingDesc* d = settings_find("screen.width_cm");
    return clamp_int((int)lround(size * k), d->min, d->max);
}

// A Size held so the real width it makes at a picture k times a 16:9 one's width is one width_cm can say, 80..800
// cm: at most floor(800 / k), at least ceil(80 / k), and in the Size's own 80..800 cm. So a wide picture is at most
// 8 m wide at any Size, the file says the screen a launch shows, and the next launch shows it again.
static int size_held(int size, double k) {
    const SettingDesc* d = settings_find("screen.width_cm");
    if (k > 0.0) size = clamp_int(size, (int)ceil(d->min / k - 1e-9), (int)floor(d->max / k + 1e-9));
    return clamp_int(size, d->min, d->max);
}

// Every Size in force (the screen's, Bring here's, each app's layout) held at the picture they show at
static void sizes_held(Settings* s) {
    double k = picture_scale(s->screen_picture_w, s->screen_picture_h);
    if (k <= 0.0) return;
    s->screen_width_cm = size_held(s->screen_width_cm, k);
    if (s->screen_back_width_cm > 0) s->screen_back_width_cm = size_held(s->screen_back_width_cm, k);
    for (int i = 0; i < s->layout_count && i < APP_LAYOUT_MAX; i++) {
        s->layouts[i].width_cm = size_held(s->layouts[i].width_cm, k);
    }
}

// One width_cm and its size_cm, read, as the Size: size_cm while it agrees with width_cm at the picture they were
// written for (kFile, 0 when none was), else width_cm at the picture now. A size_cm whose real width is past
// width_cm's 80..800 cm agrees with nothing, since width_cm cannot say it (so a file where size_cm was saved as
// the real width, 800 beside 800 at 21:9, heals itself). Either way it is held at the picture now (size_held).
// *seen is the real width when it is the right one at the picture now (written back as it was while the Size
// does not change), else 0.
static int size_of(int width, int size, double kFile, double kNow, int* derived, int* seen) {
    const SettingDesc* d = settings_find("screen.width_cm");
    int out;
    long implied = lround(size * kFile);
    if (size > 0 && kFile > 0.0 && implied >= d->min && implied <= d->max && labs(implied - width) <= 1) {
        out = size_held(size, kNow);
    } else {
        out = size_held((int)lround(width / kNow), kNow);
        (*derived)++;
    }
    *seen = abs(real_width(out, kNow) - width) <= 1 ? width : 0;
    return out;
}

int settings_screen_picture(Settings* s, int pictureWidth, int pictureHeight) {
    double kNow = picture_scale(pictureWidth, pictureHeight);
    if (kNow <= 0.0 || s->screen_picture_w > 0) return 0;
    int fw = 0, fh = 0;
    char tail;
    double kFile = sscanf(s->screen_size_shape, "%dx%d%c", &fw, &fh, &tail) == 2 ? picture_scale(fw, fh) : 0.0;
    int derived = 0;
    s->screen_width_cm = size_of(s->screen_width_cm, s->screen_size_cm, kFile, kNow, &derived, &s->screen_file_width_cm);
    s->screen_size_cm = s->screen_width_cm;
    if (s->screen_back_width_cm > 0) {
        s->screen_back_width_cm = size_of(s->screen_back_width_cm, s->screen_back_size_cm, kFile, kNow, &derived,
                                          &s->screen_back_file_width_cm);
        s->screen_back_size_cm = s->screen_back_width_cm;
    } else {
        s->screen_back_size_cm = s->screen_back_file_width_cm = 0;
    }
    for (int i = 0; i < s->layout_count && i < APP_LAYOUT_MAX; i++) {
        AppLayout* l = &s->layouts[i];
        l->width_cm = size_of(l->width_cm, l->size_cm, kFile, kNow, &derived, &l->file_width_cm);
        l->size_cm = l->width_cm;
    }
    s->screen_picture_w = s->screen_loaded_w = pictureWidth;
    s->screen_picture_h = s->screen_loaded_h = pictureHeight;
    snprintf(s->screen_size_shape, sizeof s->screen_size_shape, "%dx%d", pictureWidth, pictureHeight);
    return derived;
}

void settings_screen_picture_now(Settings* s, int pictureWidth, int pictureHeight) {
    if (s->screen_picture_w <= 0 || pictureWidth <= 0 || pictureHeight <= 0) return;
    s->screen_picture_w = pictureWidth;
    s->screen_picture_h = pictureHeight;
    sizes_held(s);
}

// The real width to write for a Size: the one read while the Size and the picture's shape are as they came in
static int width_out(const Settings* s, int size, int sizeIn, int widthIn, double k) {
    int same = (long)s->screen_picture_w * s->screen_loaded_h == (long)s->screen_loaded_w * s->screen_picture_h;
    return widthIn > 0 && size == sizeIn && same ? widthIn : real_width(size, k);
}

// settings_to_text's copy with the real widths and the sizes beside them, or NULL before settings_screen_picture
static Settings* screen_widths_out(const Settings* s) {
    double k = picture_scale(s->screen_picture_w, s->screen_picture_h);
    if (k <= 0.0) return NULL;
    Settings* o = malloc(sizeof *o);
    if (!o) return NULL;
    *o = *s;
    sizes_held(o);   // a Size set without settings_clamp is still written as one width_cm can say
    int size = o->screen_width_cm;
    o->screen_width_cm = width_out(s, size, s->screen_size_cm, s->screen_file_width_cm, k);
    o->screen_size_cm = size;
    if (s->screen_back_width_cm > 0) {
        size = o->screen_back_width_cm;
        o->screen_back_width_cm = width_out(s, size, s->screen_back_size_cm, s->screen_back_file_width_cm, k);
        o->screen_back_size_cm = size;
    } else {
        o->screen_back_size_cm = 0;
    }
    for (int i = 0; i < s->layout_count && i < APP_LAYOUT_MAX; i++) {
        const AppLayout* l = &s->layouts[i];
        size = o->layouts[i].width_cm;
        o->layouts[i].width_cm = width_out(s, size, l->size_cm, l->file_width_cm, k);
        o->layouts[i].size_cm = size;
    }
    snprintf(o->screen_size_shape, sizeof o->screen_size_shape, "%dx%d", s->screen_picture_w, s->screen_picture_h);
    return o;
}

int settings_resolution_limit(int width, int height, int h264) {
    if (width > MLXR_DECODE_MAX_WIDTH || height > MLXR_DECODE_MAX_HEIGHT) return SETTINGS_SIZE_DECODER;
    if (h264 && width > MLXR_H264_MAX_WIDTH) return SETTINGS_SIZE_H264_WIDTH;
    return SETTINGS_SIZE_OK;
}

int settings_fps_value(const Settings* s) {
    return SETTINGS_FPS[clamp_int(s->fps, 0, SETTINGS_FPS_COUNT - 1)];
}

// PreferenceConfiguration.getDefaultBitrate
static int moonlight_default_kbps(int width, int height, int fps, int launcher_rule);
int settings_default_bitrate_kbps(int width, int height, int fps) {
    // Owner's measurement on the Frame (main de55376): 1440p needs about 80 Mbps;
    // Moonlight's curve gives 40-49 Mbps there, which smeared fast motion. Native (lane aspect-ratio): every
    // other size at 60 fps and above gets that measured figure scaled by its pixel count (3440x1440 about
    // 107 Mbps, 1080p 45), to 500 kbps, never under Moonlight's curve and at most the curve's own top, 150 Mbps.
    // Above 90 fps the 1440p figure is the flat launcher's rule (lane refresh), scaled the same way.
    int curve = moonlight_default_kbps(width, height, fps, 0);
    if (fps < 60 || width <= 0 || height <= 0) return curve;
    double at1440 = fps <= 90 ? 80000.0 : (double)moonlight_default_kbps(2560, 1440, fps, 1);
    double scaled = at1440 * ((double)width * height) / (2560.0 * 1440.0);
    int kbps = (int)llround(scaled / 500.0) * 500;
    if (kbps > 150000) kbps = 150000;
    return kbps > curve ? kbps : curve;
}

static int moonlight_default_kbps(int width, int height, int fps, int launcher_rule) {
    double frame_rate_factor = (fps <= 60 ? fps : (sqrt(fps / 60.0) * 60.0)) / 30.0;
    static const int pixel_vals[] = { 640 * 360, 854 * 480, 1280 * 720, 1920 * 1080, 2560 * 1440,
                                      3840 * 2160 };
    static const int factor_vals[] = { 1, 2, 5, 10, 20, 40 };
    int pixels = width * height;
    double res_factor;
    int count = 6;
    if (pixels <= pixel_vals[0]) {
        res_factor = factor_vals[0];
    } else if (pixels >= pixel_vals[count - 1]) {
        res_factor = factor_vals[count - 1];
    } else {
        int i = 1;
        while (pixels > pixel_vals[i]) i++;
        if (pixels == pixel_vals[i]) {
            res_factor = factor_vals[i];
        } else {
            res_factor = ((double)(pixels - pixel_vals[i - 1]) / (pixel_vals[i] - pixel_vals[i - 1])) *
                             (factor_vals[i] - factor_vals[i - 1]) + factor_vals[i - 1];
        }
    }
    // Native (lane refresh): above 90 fps at 1440p, the flat launcher's rule (twice Moonlight's
    // curve, to 500 kbps: 113000 at 120, 124000 at 144), so a faster stream never gets less than
    // the 90 fps figure
    if (launcher_rule) {
        int kbps = (int)llround(4.0 * res_factor * frame_rate_factor) * 500;
        return kbps > 150000 ? 150000 : kbps;
    }
    return (int)llround(res_factor * frame_rate_factor) * 1000;
}

int settings_bitrate_kbps(const Settings* s) {
    if (s->bitrate_kbps > 0) return clamp_int(s->bitrate_kbps, 500, MLXR_BITRATE_MAX_KBPS);
    int w, h;
    settings_resolution(s, &w, &h);
    return settings_default_bitrate_kbps(w, h, settings_fps_value(s));
}

void settings_abr_overrides(const Settings* s, int out[4]) {
    out[0] = s->bitrate_wifi;
    out[1] = s->bitrate_adapter;
    out[2] = s->bitrate_wired;
    out[3] = s->bitrate_usb;
}

int settings_environment_id(const Settings* s) {
    int e = ENV_IDS[clamp_int(s->environment, 0, 5)];
    if (e == ENV_ID_NONE) return s->passthrough ? ENV_ID_PASSTHROUGH : ENV_ID_VOID;
    return e;
}

int settings_model_default_separation(const Settings* s) {
    (void)s;
    return 6;   // every model's: ZipDepth Full and Light, EdgePad
}

int settings_separation_units(const Settings* s) {
    return s->separation >= 0 ? s->separation : settings_model_default_separation(s);
}

int settings_convergence_percent(const Settings* s) {
    return s->convergence >= 0 ? s->convergence : 50;
}

// ---- screen sliders -----------------------------------------------------------------------------

static float clamp01(float t) { return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t); }

float settings_screen_slider(const Settings* s, int row) {
    switch (row) {
    case COG_SLIDER_DISTANCE: return clamp01(((float)s->screen_distance_cm / 100.0f - 0.2f) / (8.0f - 0.2f));
    case COG_SLIDER_HEIGHT: return clamp01(((float)s->screen_height_cm / 100.0f + 2.0f) / 4.0f);
    case COG_SLIDER_TILT: return clamp01(((float)s->screen_tilt_deg + 40.0f) / 80.0f);
    case COG_SLIDER_ROTATE: return clamp01(((float)s->screen_rotate_deg + 90.0f) / 180.0f);
    case COG_SLIDER_CURVE: return clamp01((float)s->screen_curve / 100.0f);
    case COG_SLIDER_SIZE: return clamp01(((float)s->screen_width_cm / 100.0f - 0.8f) / (8.0f - 0.8f));
    default: return 0.0f;
    }
}

void settings_set_screen_slider(Settings* s, int row, float t) {
    t = clamp01(t);
    switch (row) {
    case COG_SLIDER_DISTANCE: s->screen_distance_cm = (int)lroundf((0.2f + t * 7.8f) * 100.0f); break;
    case COG_SLIDER_HEIGHT: s->screen_height_cm = (int)lroundf((-2.0f + t * 4.0f) * 100.0f); break;
    case COG_SLIDER_TILT: {
        float deg = -40.0f + t * 80.0f;
        if (fabsf(deg * 0.0174533f) < COG_TILT_SNAP_RAD) deg = 0.0f;
        s->screen_tilt_deg = (int)lroundf(deg);
        break;
    }
    case COG_SLIDER_ROTATE: {
        float deg = -90.0f + t * 180.0f;
        if (fabsf(deg * 0.0174533f) < COG_ROLL_SNAP_RAD) deg = 0.0f;
        s->screen_rotate_deg = (int)lroundf(deg);
        break;
    }
    case COG_SLIDER_CURVE: s->screen_curve = (int)lroundf(t * 100.0f); break;
    case COG_SLIDER_SIZE: s->screen_width_cm = (int)lroundf((0.8f + t * 7.2f) * 100.0f); break;
    default: return;
    }
    settings_clamp(s);
}

void settings_reset_screen(Settings* s) {
    Settings d;
    settings_defaults(&d);
    s->screen_distance_cm = d.screen_distance_cm;
    s->screen_height_cm = d.screen_height_cm;
    s->screen_azimuth_deg = d.screen_azimuth_deg;
    s->screen_tilt_deg = d.screen_tilt_deg;
    s->screen_rotate_deg = d.screen_rotate_deg;
    s->screen_curve = d.screen_curve;
    s->screen_width_cm = d.screen_width_cm;
}

void settings_reset_3d(Settings* s) {
    s->separation = -1;
    s->convergence = -1;
}

void settings_reset_picture(Settings* s) {
    s->picture_brightness = PICTURE_BRIGHTNESS_DEFAULT;
    s->picture_contrast = PICTURE_CONTRAST_DEFAULT;
    s->picture_gamma = PICTURE_GAMMA_DEFAULT;
    s->picture_saturation = PICTURE_SATURATION_DEFAULT;
}

void settings_reset_room(Settings* s) {
    // The void colour has no row
    s->bg_dim = BG_DIM_DEFAULT;
    s->glow_level = GLOW_LEVEL_DEFAULT;
    s->glow_spread = GLOW_SPREAD_DEFAULT;
}

int settings_parse_hex_rgb(const char* text, float rgb[3]) {
    if (!text) return 0;
    while (*text == ' ' || *text == '\t') text++;
    if (*text == '#') text++;
    char digits[8];
    size_t n = 0;
    while (text[n] && n < 7 && isxdigit((unsigned char)text[n])) {
        digits[n] = text[n];
        n++;
    }
    digits[n] = 0;
    const char* rest = text + n;
    while (*rest == ' ' || *rest == '\t' || *rest == '\r' || *rest == '\n') rest++;
    if (*rest || (n != 3 && n != 6)) return 0;
    int v[3];
    for (int i = 0; i < 3; i++) {
        char pair[3];
        if (n == 3) {
            pair[0] = pair[1] = digits[i];
        } else {
            pair[0] = digits[i * 2];
            pair[1] = digits[i * 2 + 1];
        }
        pair[2] = 0;
        v[i] = (int)strtol(pair, NULL, 16);
    }
    for (int i = 0; i < 3; i++) rgb[i] = (float)v[i] / 255.0f;
    return 1;
}

int settings_void_rgb(const Settings* s, float rgb[3]) {
    float out[3];
    if (settings_parse_hex_rgb(s->void_color, out)) {
        memcpy(rgb, out, sizeof(out));
        return 1;
    }
    rgb[0] = rgb[1] = rgb[2] = 0.0f;
    return 0;
}

int* settings_picture_ptr(Settings* s, int row) {
    switch (row) {
    case PICTURE_BRIGHTNESS: return &s->picture_brightness;
    case PICTURE_CONTRAST: return &s->picture_contrast;
    case PICTURE_GAMMA: return &s->picture_gamma;
    case PICTURE_SATURATION: return &s->picture_saturation;
    default: return NULL;
    }
}

int settings_picture_value(const Settings* s, int row) {
    int* p = settings_picture_ptr((Settings*)s, row);
    return p ? *p : 0;
}

// ---- picture tab ------------------------------------------------------------------------------

void session_from_settings(const Settings* s, SessionToggles* t) {
    t->head_aim = s->head_aim;
    t->pad_mode = 0;               // every session starts with the controllers as the pointer (controllers_start: once its picture is up)
    t->ray = s->show_ray;
    t->stereo_on = s->depth_source != 1 && s->stereo;   // "off" (index 1) streams flat; native: the switch is remembered
}

int settings_option_cell(const Settings* s, const SessionToggles* t, int option) {
    switch (option) {
    case COG_OPTION_SHARPEN: return clamp_int(s->sharpening, 0, 2);
    case COG_OPTION_SUPERSAMPLE: return clamp_int(s->supersampling, 0, 2);
    case COG_OPTION_STATS: return s->stats ? 1 + clamp_int(s->stats_style, 0, COG_STATS_CELLS - 2) : 0;
    case COG_OPTION_STATS_POS: return clamp_int(s->stats_position, 0, COG_STATS_POS_CELLS - 1);   // native (lane stats-view)
    case COG_OPTION_MOTION_AIM: return s->motion_aim != 0;   // native (lane motionaim-160)
    case COG_OPTION_WRIST_GLANCE: return s->wrist_glance != 0;   // native (lane wristglance-160)
    case COG_OPTION_KEYBOARD: return clamp_int(s->keyboard, 0, COG_KEYBOARD_CELLS - 1);   // native (lane steamkb-160)
    case COG_OPTION_POINT_HAND: return clamp_int(s->point_hand, 0, COG_POINT_HAND_CELLS - 1);   // native (lane onehand-160)
    case COG_OPTION_PC_KEYS_POS: return clamp_int(s->pc_keys_position, 0, COG_PC_KEYS_POS_CELLS - 1);   // native (lane deck-160)
    case COG_OPTION_STEADY_DEPTH: return s->steady_depth != 0;   // native (lane depth3d-160)
    case COG_OPTION_SWAP_EYES: return s->swap_eyes != 0;
    case COG_OPTION_LIGHTER_ROOMS: return s->env_res_auto != 0;
    case COG_OPTION_PASSWIN: return s->passthrough_window != 0;   // native (lane pass-160)
    case COG_OPTION_MOUSE_MODE: return s->mouse_mode == MOUSE_MODE_RELATIVE;
    case COG_OPTION_HEAD_LOCK: return settings_head_lock_cell(s);
    case COG_OPTION_HEAD_AIM: return t->head_aim;
    case COG_OPTION_GAMEPAD: return t->pad_mode;
    case COG_OPTION_POINTER_SLEEP: return s->pointer_sleep;
    case COG_OPTION_RAY: return settings_pointer_cell(t->ray, s->pointer_dot);
    case COG_OPTION_CONTROLLERS: return s->controller_model;
    case COG_OPTION_CLICK_SOUND: return s->click_sound;
    case COG_OPTION_AMBILIGHT: return s->glow;
    case COG_OPTION_ROOM_LIGHT: return s->screen_light;
    // native (lane seat-rows): per room, so read by the tab's own drawing (ui_cog_option_cell has no room here)
    case COG_OPTION_SEAT: return -1;
    case COG_OPTION_NOTICES: return clamp_int(s->notices, 0, 2);
    case COG_OPTION_CLICK_STEADY: return clamp_int(s->click_steadiness, 0, 2);
    case COG_OPTION_FOVEATED: return settings_foveated_on(s);   // native (1.3.4): auto shows Off
    case COG_OPTION_MOUSE_SWITCH: return s->mouse_switching != 0;   // native (lane laser-mouse): Off, On
    case COG_OPTION_START_IN: return clamp_int(s->flatvr_start, 0, 2);   // native (lane flatvr-140)
    case COG_OPTION_FLAT_WINDOW: return s->flatvr_window != 0;
    case COG_OPTION_CPU_CORES: return s->cpu_all_cores != 0;   // native (1.4.0): Off, On
    case COG_OPTION_HOTSPOT: return s->hotspot_off != 0;   // native (lane flatfix2): Off, On
    case COG_OPTION_VR_RATE: return s->vr_rate_restart != 0;   // native (lane vrrate): Off, On
    case COG_OPTION_SPLIT: return clamp_int(s->screen_split, 0, 3);   // native (lane screens-160)
    case COG_OPTION_PER_APP_LOOK: return s->per_app_look != 0;   // native (lane perapp-160): Off, On
    case COG_OPTION_TEN_BIT: return s->ten_bit || s->hdr;   // native (lane hdr10): Off, On (On while HDR is)
    case COG_OPTION_HDR: return s->hdr != 0;
    default: return -1;
    }
}

int settings_pointer_cell(int ray, int dot) {
    return ray ? 2 : (dot ? 1 : 0);
}

void settings_pointer_from_cell(int cell, int* ray, int* dot) {
    *ray = cell >= 2;
    *dot = cell >= 1;
}

int settings_foveated_on(const Settings* s) {
    return s->foveated == FOVEATED_AUTO ? FOVEATED_AUTO_IS_ON : s->foveated == FOVEATED_ON;
}

int settings_fdm_layer_off(const Settings* s, const char* fdmEnv, const char** why) {
    const char* w;
    int off;
    if (fdmEnv != NULL && fdmEnv[0] != 0) {
        off = fdmEnv[0] == '0';
        w = "MLXR_FDM_LAYER";
    } else {
        off = !settings_foveated_on(s);
        w = s->foveated == FOVEATED_AUTO ? "[display] foveated auto" : "[display] foveated";
    }
    if (why != NULL) *why = w;
    return off;
}

int settings_ui_language(const Settings* s) {
    _Static_assert(sizeof(LANGUAGE_NAMES) / sizeof(LANGUAGE_NAMES[0]) >= 2, "auto and English");
    if (s->language <= 0) return ui_lang_from_env();
    int lang = s->language - 1;
    return lang < ui_lang_count() ? lang : 0;
}

int settings_hdr_white_nits(int hdrWhite) {   // native (lane hdr10)
    return hdrWhite <= 0 ? 0 : clamp_int(hdrWhite, HDR_WHITE_MIN, HDR_WHITE_MAX);
}

float settings_hdr_white_ref(int hdrWhite) {
    int p = settings_hdr_white_nits(hdrWhite);
    return p ? (float)HDR_WHITE_REFERENCE * (float)HDR_WHITE_REFERENCE / (float)p : 0.0f;
}

// Native (lane hdr10): the paper whites games and players offer (research-hdr/6, 7)
static const int HDR_WHITE_NOTCHES[] = { 80, 100, 150, 200, 250, 300, 400 };

int settings_hdr_white_notches(const int** list) {
    *list = HDR_WHITE_NOTCHES;
    return (int)(sizeof HDR_WHITE_NOTCHES / sizeof HDR_WHITE_NOTCHES[0]);
}

int settings_hdr_white_snap(int nits) {
    if (nits <= 0) return 0;
    for (size_t i = 0; i < sizeof HDR_WHITE_NOTCHES / sizeof HDR_WHITE_NOTCHES[0]; i++)
        if (abs(nits - HDR_WHITE_NOTCHES[i]) <= 10) return HDR_WHITE_NOTCHES[i];
    return clamp_int(nits, HDR_WHITE_MIN, HDR_WHITE_MAX);
}
