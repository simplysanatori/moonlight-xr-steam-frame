// The strings table: every word the panels draw, English only for v1, keyed
// by the upstream resource name (app/src/main/res/values/strings.xml) so a
// translation can be added later as a second table of the same ids. New
// native-only strings (PC and app lists) are marked "native" in strings.c.
// GPLv3.
#ifndef UI_STRINGS_H
#define UI_STRINGS_H

#include <stddef.h>

#define UI_STRINGS(X) \
    /* settings panel tabs and rows (vr_panel_*) */ \
    X(TAB_SCREEN, "vr_panel_tab_screen", "Screen") \
    X(TAB_3D, "vr_panel_3d", "3D") \
    X(TAB_PICTURE, "vr_panel_tab_picture", "Picture") \
    X(TAB_ABOUT, "vr_panel_tab_about", "About") \
    X(TAB_ROOM, "vr_panel_tab_room", "Room") \
    X(TAB_CONTROLS, "native_tab_controls", "Controls") \
    X(ROW_DISTANCE, "vr_panel_distance", "Distance") \
    X(ROW_HEIGHT, "vr_panel_height", "Height") \
    X(ROW_TILT, "vr_panel_tilt", "Tilt") \
    X(ROW_ROTATE, "vr_panel_rotate", "Rotate") \
    X(ROW_CURVE, "vr_panel_curve", "Curve") \
    X(ROW_SIZE, "vr_panel_size", "Size") \
    X(ROW_AIM_SENSITIVITY, "vr_panel_aim_sensitivity", "Aim sensitivity") \
    X(ROW_AIM_DEAD_ZONE, "vr_panel_aim_dead_zone", "Aim dead zone") \
    X(NEEDS_HEAD_LOCK, "vr_panel_needs_head_lock", "needs Head locked") \
    X(NOT_IN_ROOM, "vr_panel_not_in_room", "not in a room") \
    X(ONLY_IN_ROOM, "native_only_in_room", "only in a room") \
    X(SET_BY_ROOM, "native_set_by_room", "set by the room") \
    X(SET_BY_GUN, "native_set_by_gun", "set by the Gun") \
    X(RESET, "vr_panel_reset", "Reset") \
    X(ROW_BRIGHTNESS, "vr_panel_brightness", "Brightness") \
    X(ROW_ROOM_BRIGHTNESS, "native_room_brightness", "Room brightness") \
    X(ROW_GLOW, "vr_panel_glow", "Glow") \
    X(ROW_SCREEN_LIGHT, "vr_panel_screen_light", "Screen light") \
    X(ROW_LIGHT_LEVEL, "vr_panel_light_level", "Light level") \
    X(ROW_SEAT, "native_row_seat", "Seat") \
    X(SEAT_FRONT, "native_seat_front", "Front") \
    X(SEAT_BACK, "native_seat_back", "Back") \
    X(SEAT_LEFT, "native_seat_left", "Left") \
    X(SEAT_MIDDLE, "native_seat_middle", "Middle") \
    X(SEAT_RIGHT, "native_seat_right", "Right") \
    X(OFF, "vr_panel_off", "Off") \
    X(ON, "vr_panel_on", "On") \
    X(FIXED_SIZE, "vr_panel_fixed_size", "This room's screen is a fixed size") \
    X(ROW_SHARPEN, "vr_panel_sharpen", "Sharpen") \
    X(ROW_SUPERSAMPLE, "vr_panel_supersample", "Supersample") \
    X(ROW_STATS, "vr_panel_stats", "Stats") \
    X(ROW_HEAD_LOCKED, "vr_panel_head_locked", "Head locked") \
    X(ROW_HEAD_AIM, "vr_panel_head_aim", "Head aim") \
    X(ROW_MODE, "vr_panel_controllers", "Mode") \
    X(ROW_POINTER_SLEEP, "vr_panel_pointer_sleep", "Pointer sleep") \
    X(ROW_RAY, "vr_panel_ray", "Ray") \
    X(ROW_SHOW_CONTROLLERS, "vr_panel_controller_model", "Show controllers") \
    X(ROW_CLICK_SOUND, "vr_panel_click_sound", "Click sound") \
    X(NORMAL, "vr_panel_normal", "Normal") \
    X(QUALITY, "vr_panel_quality", "Quality") \
    X(POINTER, "vr_panel_pointer", "Pointer") \
    X(GAMEPAD, "vr_panel_gamepad", "Gamepad") \
    X(ROW_GLOW_LEVEL, "vr_panel_glow_level", "Glow level") \
    X(ROW_NOTICES, "vr_panel_notices", "Notices") \
    /* native (1.3.4): the Picture tab's Foveated rendering row (approved text) */ \
    X(ROW_FOVEATED, "native_row_foveated", "Foveated rendering") \
    /* native (lane laser-mouse): the Controls tab's Mouse switching row (PROPOSED text) */ \
    X(ROW_MOUSE_SWITCH, "native_row_mouse_switch", "Mouse switching") \
    X(ROW_CLICK_STEADY, "vr_panel_click_steadiness", "Click steadiness") \
    X(ROW_MOUSE_MODE, "native_mouse_mode", "Mouse mode") \
    X(MOUSE_ABSOLUTE, "native_mouse_absolute", "Absolute") \
    X(MOUSE_RELATIVE, "native_mouse_relative", "Relative") \
    X(ROW_SCROLL_SPEED, "native_scroll_speed", "Scroll speed") \
    /* native (lane flatvr-140): the Picture tab's flat window rows (PROPOSED text) */ \
    X(ROW_START_IN, "native_row_start_in", "Start streams in") \
    X(START_LAST_USED, "native_start_last_used", "Last used") \
    X(START_VR, "native_start_vr", "VR") \
    X(START_FLAT, "native_start_flat", "Flat") \
    X(ROW_FLAT_WINDOW, "native_row_flat_window", "Flat window") \
    /* native (1.4.0): the Picture tab's Use all CPU cores row (PROPOSED text) */ \
    X(ROW_CPU_CORES, "native_row_cpu_cores", "Use all CPU cores") \
    /* native (lane flatfix2): the Picture tab's Wireless Adapter hotspot row */ \
    X(ROW_HOTSPOT, "native_row_hotspot", "Pause Wireless Adapter hotspot") \
    /* native (lane vrrate): the Screen tab's Match rate in VR row */ \
    X(ROW_VR_RATE, "native_row_vr_rate", "Match rate in VR") \
    /* native (lane perapp-160): the Screen tab's Look per app row, under Remember per app (PROPOSED text) */ \
    X(ROW_PER_APP_LOOK, "native_row_per_app_look", "Look per app") \
    /* native (lane screens-160): the Picture tab's Split screen row and why it, or a row it stands in for, is greyed (PROPOSED text) */ \
    X(ROW_SPLIT, "native_row_split", "Split screen") \
    X(SPLIT_TWO, "native_split_two", "Two") \
    X(SPLIT_THREE, "native_split_three", "Three") \
    X(SPLIT_WIDE, "native_split_wide", "Wide centre") \
    X(NOT_WITH_3D, "native_not_with_3d", "not with 3D on") \
    X(NOT_WITH_HEAD_LOCK, "native_not_with_head_lock", "not with Head locked") \
    X(NOT_ZOOMED, "native_not_zoomed", "not while zoomed in") \
    X(NOT_WITH_SPLIT, "native_not_with_split", "not with Split screen") \
    /* native (lane hdr10): the Picture tab's 10-bit video and HDR rows and HDR's own three (PROPOSED text) */ \
    X(ROW_TEN_BIT, "native_row_ten_bit", "10-bit video") \
    X(ROW_HDR, "native_row_hdr", "HDR") \
    X(ROW_HDR_WHITE, "native_row_hdr_white", "HDR brightness") \
    X(ROW_HDR_BLACK, "native_row_hdr_black", "Black level") \
    X(ROW_HDR_SATURATION, "native_row_hdr_saturation", "HDR saturation") \
    X(HDR_WHITE_AUTO, "native_hdr_white_auto", "Auto") \
    X(UNIT_NITS, "native_unit_nits", "nits") \
    X(STATS_FULL, "native_stats_full", "Full") \
    X(STATS_COMPACT, "native_stats_compact", "Compact") \
    X(STATS_MINIMAL, "native_stats_minimal", "Minimal") \
    /* native (lane stats-view): the Stats row's graphs and the Stats position row (PROPOSED text) */ \
    X(STATS_GRAPHS, "native_stats_graphs", "Graphs") \
    X(ROW_STATS_POS, "native_row_stats_position", "Stats position") \
    X(STATS_FRONT, "native_stats_front", "In front") \
    X(STATS_LEFT, "native_stats_left", "Left wrist") \
    X(STATS_RIGHT, "native_stats_right", "Right wrist") \
    X(STATS_BOTH, "native_stats_both", "Both wrists") \
    /* native (lane deck-160): the PC Keys position row (PROPOSED text) */ \
    X(STATS_WRIST, "native_stats_wrist", "On wrist") \
    X(ROW_PC_KEYS_POS, "native_row_pc_keys_position", "PC Keys position") \
    X(PC_KEYS_PANEL, "native_pc_keys_panel", "Panel") \
    X(PC_KEYS_FLOATING, "native_pc_keys_floating", "Floating") \
    /* native (lane motionaim-160): the Motion aim rows, whose name is the mode's notice too (PROPOSED text) */ \
    X(ROW_MOTION_AIM, "native_row_motion_aim", "Motion aim") \
    X(ROW_MOTION_SPEED, "native_row_motion_aim_speed", "Motion aim speed") \
    /* native (lane steamkb-160): the Keyboard row, why it is greyed, and the notice (PROPOSED text) */ \
    X(ROW_KEYBOARD, "native_row_keyboard", "Keyboard") \
    X(KEYBOARD_OURS, "native_keyboard_moonlight", "Moonlight XR") \
    X(KEYBOARD_STEAM, "native_keyboard_steam", "Steam") \
    X(KEYBOARD_FULLKB, "native_keyboard_full_keyboard", "Full Keyboard") \
    X(NEEDS_STEAMVR, "native_needs_steamvr", "needs SteamVR") \
    X(NEEDS_CONTROLLERS, "native_needs_controllers", "needs the controllers to point") \
    X(NATIVE_STEAMKB_FAILED, "native_steam_keyboard_failed", "Steam\'s keyboard didn\'t open") \
    X(NATIVE_STEAMKB_FAILED_MORE, "native_steam_keyboard_failed_more", "The Moonlight XR keyboard opens instead.") \
    X(NATIVE_FULLKB_MISSING, "native_full_keyboard_missing", "Full Keyboard isn\'t installed") \
    X(NATIVE_FULLKB_MISSING_MORE, "native_full_keyboard_missing_more", "Install it first, then choose it again.") \
    X(NATIVE_FULLKB_FAILED, "native_full_keyboard_failed", "Full Keyboard didn\'t open") \
    X(NATIVE_FULLKB_STEAM_MORE, "native_full_keyboard_steam_more", "Steam\'s keyboard opened instead. Is Full Keyboard running?") \
    X(ROW_WRIST_GLANCE, "native_row_wrist_glance", "Wrist glance") \
    X(NATIVE_PLAYED_MIN, "native_played_min", "%d min") \
    X(NATIVE_PLAYED_HOURS, "native_played_hours", "%d h %02d min") \
    /* native (lane onehand-160): the Pointing controller row (PROPOSED text) */ \
    X(ROW_POINT_HAND, "native_row_point_hand", "Pointing controller") \
    X(POINT_EITHER, "native_point_either", "Either") \
    X(POINT_RIGHT, "native_point_right", "Right") \
    X(POINT_LEFT, "native_point_left", "Left") \
    X(STEADY, "vr_panel_steady", "Steady") \
    X(NOTICE_CELL_ALL, "vr_panel_notices_all", "All") \
    X(NOTICE_CELL_IMPORTANT, "vr_panel_notices_important", "Important") \
    X(SHORTCUT_MENU_GRIP, "vr_panel_shortcut_menu_grip", "Shortcut: left View + grip") \
    X(SHORTCUT_STICKS, "vr_panel_shortcut_sticks", "Shortcut: both thumbsticks") \
    X(SHORTCUT_TRIGGERS_GRIPS, "vr_panel_shortcut_triggers_grips", "Shortcut: triggers + grips") \
    X(ROW_PRESET, "vr_panel_preset", "Preset")     X(PRESET_DESK, "native_preset_desk", "Desk")     X(PRESET_COUCH, "native_preset_couch", "Couch")     X(PRESET_CINEMA, "native_preset_cinema", "Cinema")     X(BRING_HERE, "native_bring_here", "Bring here")     X(ROW_PER_APP, "native_per_app", "Remember per app")     X(FORGET, "native_forget", "Forget")     X(ROW_ANGULAR_LOCK, "native_angular_lock", "Angular-size lock")     X(FOLLOW, "native_follow", "Follow") \
    X(COMFORT, "vr_panel_comfort", "Comfort") \
    X(BALANCED, "vr_panel_balanced", "Balanced") \
    X(STRONG, "vr_panel_strong", "Strong") \
    X(ROW_DEPTH, "vr_panel_depth", "Depth") \
    X(ROW_CONVERGENCE, "vr_panel_convergence", "Convergence") \
    X(THREE_D_OFF_IN_SETTINGS, "vr_panel_3d_off_in_settings", "3D is off in settings") \
    X(ROW_CONTRAST, "vr_panel_contrast", "Contrast") \
    X(ROW_GAMMA, "vr_panel_gamma", "Gamma") \
    X(ROW_SATURATION, "vr_panel_saturation", "Saturation") \
    X(ROW_BACKGROUND, "native_background", "Background dim") \
    X(ROW_GLOW_SPREAD, "native_glow_spread", "Glow spread") \
    X(VERSION, "vr_panel_version", "Version %s, commit %s") \
    X(VERSION_NO_COMMIT, "vr_panel_version_no_commit", "Version %s") \
    X(LOG_FILE, "vr_panel_log_file", "Log file: %s") \
    X(LOG_FILE_OFF, "vr_panel_log_file_off", "Log file: off") \
    X(ABOUT_BUILT_BY, "vr_panel_built_by", "Built by simplysanatori") \
    X(ABOUT_BASED_ON, "vr_panel_based_on", "Based on Moonlight XR by Sean Gilleece and Moonlight") \
    X(REPORT_SENDS, "vr_panel_report_sends", "Save a problem or a feature idea as a zip for a GitHub issue") \
    X(ROOMS, "vr_panel_rooms", "Rooms") \
    /* environments */ \
    X(ENV_PASSTHROUGH, "vr_environment_passthrough", "Passthrough") \
    X(ENV_VOID, "vr_environment_void", "Black void") \
    X(ENV_HOME_THEATER, "vr_environment_home_theater", "Home Theater") \
    X(ENV_GRAND_CINEMA, "vr_environment_grand_cinema", "Grand Cinema") \
    X(ENV_SYNTHWAVE, "vr_environment_synthwave", "Synthwave") \
    /* keyboard */ \
    X(KEY_SHIFT, "vr_key_shift", "Shift") \
    X(KEY_SPACE, "vr_key_space", "space") \
    X(KEY_ENTER, "vr_key_enter", "Enter") \
    X(KEY_HIDE, "vr_key_hide", "Hide") \
    X(KEY_CTRL, "vr_key_ctrl", "Ctrl") \
    X(KEY_ALT, "vr_key_alt", "Alt") \
    X(KEY_WIN, "vr_key_win", "Win") \
    X(NATIVE_KEY_FULL, "native_key_full", "Full") \
    X(NATIVE_KEY_COMPACT, "native_key_compact", "Compact") \
    /* exit prompt, hints, sheets */ \
    X(EXIT_QUESTION, "vr_exit_question", "Exit the stream?") \
    X(EXIT, "vr_exit", "Exit") \
    X(EXIT_QUIT_APP, "vr_exit_quit_app", "Quit App") \
    X(EXIT_DISCONNECT, "vr_exit_disconnect", "Disconnect") \
    X(EXIT_DISCONNECT_HINT, "vr_exit_disconnect_hint", "Disconnect leaves the app running on the PC") \
    X(NATIVE_EXIT_SWITCH_FLAT, "native_exit_switch_flat", "Switch to Flat") \
    X(CANCEL, "cancel", "Cancel") \
    X(OK, "ok", "OK") \
    X(HAND_HINT_TITLE, "vr_hand_hint_title", "Hand tracking is on.") \
    X(HAND_HINT_BODY, "vr_hand_hint_body", "Pinch your thumb and index finger three times quickly to lock your hands out, so a stray pinch does not click; the same triple pinch unlocks them.") \
    X(HAND_HINT_NEVER, "vr_hand_hint_never", "Don't show this again") \
    X(KOFI_TITLE, "vr_kofi_title", "Support simplysanatori on Ko-fi") \
    X(KOFI_CLOSE, "vr_kofi_close", "Not now") \
    X(KOFI_OPEN, "vr_kofi_open", "Open page") \
    /* the PC Keys sheet (the Host sheet, PLAN 4b.1) */ \
    X(HOST_TITLE, "native_host_title", "PC Keys") \
    X(HOST_SEND_KEYS, "native_host_send_keys", "Send keys…") \
    X(HOST_SEND_KEYS_HINT, "native_host_send_keys_hint", "type a combo") \
    X(HOST_SEND_KEYS_SHORT, "native_host_send_keys_short", "Send keys") \
    X(HOST_CLOSE, "native_host_close", "Close") \
    X(HOST_CONFIRM_Q, "native_host_confirm_q", "Send %s to the PC?") \
    X(HOST_CONFIRM_SEND, "native_host_confirm_send", "Send") \
    X(HOST_HINT_ESC, "native_host_hint_esc", "Escape") \
    X(HOST_HINT_WIN, "native_host_hint_win", "Start menu") \
    X(HOST_HINT_DESKTOP, "native_host_hint_desktop", "Show desktop") \
    X(HOST_HINT_FULLSCREEN, "native_host_hint_fullscreen", "Full screen") \
    X(HOST_HINT_SWITCHER, "native_host_hint_switcher", "App switcher") \
    X(HOST_HINT_STEAM, "native_host_hint_steam", "Steam overlay") \
    X(HOST_HINT_GAMEBAR, "native_host_hint_gamebar", "Game bar") \
    X(HOST_HINT_MOVE, "native_host_hint_move", "Move window") \
    X(HOST_HINT_PASTE, "native_host_hint_paste", "Paste") \
    X(HOST_HINT_TASKMGR, "native_host_hint_taskmgr", "Task manager") \
    X(HOST_HINT_CLOSE_WINDOW, "native_host_hint_close_window", "Close window") \
    /* the Host sheet's PC page (lane wave4-apollo, PLAN 4.6, 4b.4, 4b.5) */ \
    X(HOST_PAGE_PC, "native_host_page_pc", "Clipboard, commands") \
    X(HOST_PAGE_BACK, "native_host_page_back", "Back") \
    X(HOST_PC_TITLE, "native_host_pc_title", "PC clipboard, commands") \
    X(HOST_PASTE, "native_host_paste", "Paste from PC") \
    X(HOST_COPY, "native_host_copy", "Send text to PC") \
    X(HOST_CONFIRM_RUN_Q, "native_host_confirm_run_q", "Run %s on the PC?") \
    X(HOST_CONFIRM_RUN, "native_host_confirm_run", "Run") \
    X(HOST_PC_NOT_APOLLO, "native_host_pc_not_apollo", "Commands and the PC clipboard need Apollo") \
    X(HOST_PC_NO_PERMISSION, "native_host_pc_no_permission", "Allow server commands for this client in Apollo") \
    X(HOST_PC_NO_COMMANDS, "native_host_pc_no_commands", "No server commands are set up in Apollo") \
    X(HOST_COMPOSE_PROMPT, "native_host_compose_prompt", "Type, Enter sends") \
    /* editing the macros on it (lane pckeys-160) */ \
    X(HOST_EDIT, "native_host_edit", "Edit macros") \
    X(HOST_EDIT_ADD, "native_host_edit_add", "Add") \
    X(HOST_EDIT_RENAME, "native_host_edit_rename", "Rename") \
    X(HOST_EDIT_LEFT, "native_host_edit_left", "Move left") \
    X(HOST_EDIT_RIGHT, "native_host_edit_right", "Move right") \
    X(HOST_EDIT_REMOVE, "native_host_edit_remove", "Remove") \
    X(HOST_EDIT_HOLD, "native_host_edit_hold", "Hold") \
    X(HOST_EDIT_HINT, "native_host_edit_hint", "Pick a macro to change it") \
    X(HOST_APP, "native_host_app", "App") \
    X(HOST_EDIT_ONLY, "native_host_edit_only", "Only for %s") \
    X(HOST_EDIT_REMOVE_Q, "native_host_edit_remove_q", "Remove %s?") \
    X(HOST_EDIT_KEYS, "native_host_edit_keys", "Press its keys") \
    X(HOST_EDIT_NAME, "native_host_edit_name", "Name, Enter saves") \
    X(HOST_EDIT_FAILED, "native_host_edit_failed", "macros.ini could not be saved") \
    X(REPORT_TITLE, "title_bug_report", "Report a Problem") \
    X(REPORT_NOTE_LABEL, "bug_report_message_hint", "What happened?") \
    X(REPORT_NOTE_HINT, "vr_report_note_hint", "What were you doing when it went wrong?") \
    X(REPORT_GOES, "vr_report_sends", "Save keeps your note in ~/Games/MoonlightXRNative/reports. Save and zip also makes a masked zip there to attach to a GitHub issue. Nothing is sent from the headset.") \
    X(REPORT_SEND, "bug_report_send_direct", "Save") \
    X(NATIVE_REPORT_ZIP, "native_report_zip", "Save and zip") \
    X(NATIVE_REPORT_ZIP_DONE, "native_report_zip_done", "Report zip saved") \
    X(NATIVE_REPORT_ZIP_FAIL, "native_report_zip_fail", "Report zip failed") \
    X(NATIVE_REPORT_ZIP_BUSY, "native_report_zip_busy", "Report zip in progress") \
    /* native (lane sentry-reports): the sheet's tabs, the crash offer, Send and See What's Sent */ \
    X(REPORT_TAB_PROBLEM, "native_report_tab_problem", "Report a Problem") \
    X(REPORT_TAB_FEATURE, "native_report_tab_feature", "Suggest a Feature") \
    X(REPORT_FEATURE_LABEL, "native_report_feature_label", "What should Moonlight XR do?") \
    X(REPORT_FEATURE_HINT, "native_report_feature_hint", "One idea, in a sentence or two") \
    X(REPORT_CRASH_LABEL, "native_report_crash_label", "What you did, what you expected, what happened") \
    X(REPORT_CRASH_CRASHED, "native_report_crash_crashed", "Moonlight XR Crashed") \
    X(REPORT_CRASH_OOM, "native_report_crash_oom", "Moonlight XR Ran Out of Memory") \
    X(REPORT_CRASH_STOPPED, "native_report_crash_stopped", "Moonlight XR Was Stopped") \
    X(REPORT_CRASH_UNEXPECTED, "native_report_crash_unexpected", "Moonlight XR Closed Unexpectedly") \
    X(REPORT_CRASH_GPU, "native_report_crash_gpu", "Graphics Driver Stopped Responding") \
    X(REPORT_DONT_SEND, "native_report_dont_send", "Don't Send") \
    X(REPORT_CLOSE, "native_report_close", "Close") \
    X(REPORT_SAVE_CRASH, "native_report_save_crash", "Save") \
    X(REPORT_UPLOAD, "native_report_upload", "Send") \
    X(REPORT_SEE, "native_report_see", "See What's Sent") \
    X(REPORT_BACK, "native_report_back", "Back") \
    X(REPORT_GOES_SEND, "native_report_goes_send", "Send shares your note, the main settings and the last lines of the logs with the developer, masked. Save keeps your note on the headset; Save and zip also makes a masked zip.") \
    X(REPORT_GOES_FEATURE, "native_report_goes_feature", "Save keeps your words in ~/Games/MoonlightXRNative/reports. Nothing is sent from the headset.") \
    X(REPORT_GOES_FEATURE_SEND, "native_report_goes_feature_send", "Send shares your words, the app version and the SteamOS and SteamVR versions with the developer, nothing else. Save keeps them on the headset.") \
    X(REPORT_GOES_CRASH, "native_report_goes_crash", "Save keeps a masked zip of the crash in ~/Games/MoonlightXRNative/reports to attach to a GitHub issue.") \
    X(REPORT_GOES_CRASH_SEND, "native_report_goes_crash_send", "Send shares the crash, the main settings and the last lines of the logs with the developer, masked. Save keeps a masked zip on the headset.") \
    X(REPORT_PREVIEW_LABEL, "native_report_preview_label", "What's Sent: Page %d of %d") \
    X(REPORT_PREVIEW_LOGS, "native_report_preview_logs", "Also sent, masked: the last %d lines of %s and %d of vrtiming.log. A copy is in ~/Games/MoonlightXRNative/reports/outgoing.") \
    X(REPORT_PREVIEW_NOTHING, "native_report_preview_nothing", "Nothing else is sent. A copy is in ~/Games/MoonlightXRNative/reports/outgoing.") \
    X(REPORT_PREPARING, "native_report_preparing", "Preparing report…") \
    X(REPORT_SENDING, "native_report_sending", "Sending…") \
    X(REPORT_SENT, "native_report_sent", "Report sent. Thank you! Reference: %s") \
    X(REPORT_NOT_SENT, "native_report_not_sent", "No connection. Report saved, send it from About later.") \
    X(REPORT_SAVED, "native_report_saved", "Report saved") \
    X(REPORT_NOT_SAVED, "native_report_not_saved", "Report not saved") \
    X(REPORT_FEATURE_SENT, "native_report_feature_sent", "Suggestion sent. Thank you! Reference: %s") \
    X(REPORT_FEATURE_SAVED, "native_report_feature_saved", "Suggestion saved") \
    X(REPORT_SENDS_SEND, "native_report_sends_send", "Send a problem or a feature idea to the developer") \
    X(REPORT_SEND_TIMEOUT, "native_report_send_timeout", "Sentry did not answer. Report saved, try again later.") \
    X(REPORT_SEND_LIMITED, "native_report_send_limited", "Too many reports right now. Report saved, try again in %d minutes.") \
    X(REPORT_SEND_REJECTED, "native_report_send_rejected", "Report not accepted. Saved as a zip for a GitHub issue.") \
    X(REPORT_SEND_ALREADY, "native_report_send_already", "Already sent. Reference: %s") \
    X(REPORT_SEND_QUEUE, "native_report_send_queue", "Send Saved Reports (%d)") \
    X(REPORT_NO_NAMES, "native_report_no_names", "Don't type names or addresses.") \
    X(REPORT_NO_DSN, "native_report_no_dsn", "This build cannot send. Save makes a zip for a GitHub issue.") \
    X(REPORT_CONSENT, "native_report_consent", "Reports are sent only when you press Send. PC names, addresses, your user name and Wi-Fi names are masked. No account, no tracking.") \
    X(REPORT_CRASH_COUNT, "native_report_crash_count", "Crashed %d times since %s") \
    X(REPORT_CRASH_XR, "native_report_crash_xr", "SteamVR Stopped or Restarted") \
    X(REPORT_CRASH_DECODER, "native_report_crash_decoder", "Video Decoder Stopped") \
    X(REPORT_CRASH_FROZE, "native_report_crash_froze", "Moonlight XR Stopped Responding") \
    X(REPORT_HINT_CRASHED, "native_report_hint_crashed", "Something went wrong in Moonlight XR.") \
    X(REPORT_HINT_OOM, "native_report_hint_oom", "The headset ran low on memory. Close other apps and try again.") \
    X(REPORT_HINT_GPU, "native_report_hint_gpu", "Start the stream again. If it repeats, lower the resolution.") \
    X(REPORT_HINT_XR, "native_report_hint_xr", "Moonlight XR closed with it. Start the stream again.") \
    X(REPORT_HINT_DECODER, "native_report_hint_decoder", "Start the stream again. If it repeats, try another video codec.") \
    X(REPORT_HINT_FROZE, "native_report_hint_froze", "It was closed after it froze.") \
    X(REPORT_HINT_STOPPED, "native_report_hint_stopped", "SteamOS or Steam closed it.") \
    X(REPORT_HINT_UNEXPECTED, "native_report_hint_unexpected", "No cause was recorded.") \
    X(REPORT_AREA, "native_report_area", "Area") \
    X(REPORT_AREA_STREAMING, "native_report_area_streaming", "Streaming") \
    X(REPORT_AREA_DISPLAY, "native_report_area_display", "Display") \
    X(REPORT_AREA_CONTROLS, "native_report_area_controls", "Controls") \
    X(REPORT_AREA_AUDIO, "native_report_area_audio", "Audio") \
    X(REPORT_AREA_LAUNCHER, "native_report_area_launcher", "Launcher") \
    X(REPORT_AREA_OTHER, "native_report_area_other", "Other") \
    X(REPORT_DURING, "native_report_during", "Happened During") \
    X(REPORT_DURING_STREAM, "native_report_during_stream", "Stream") \
    X(REPORT_DURING_MENU, "native_report_during_menu", "Menu") \
    X(REPORT_DURING_START, "native_report_during_start", "Start") \
    X(NATIVE_SLOW_CONN, "native_slow_conn", "Slow connection") \
    /* toasts */ \
    X(TOAST_RATE, "vr_toast_rate", "Display %d Hz") \
    X(TOAST_HANDS_LOCKED, "vr_toast_hands_locked", "Hands locked") \
    X(TOAST_HANDS_UNLOCKED, "vr_toast_hands_unlocked", "Hands unlocked") \
    X(TOAST_3D_OFF, "vr_toast_3d_off", "3D off") \
    X(TOAST_3D_ON, "vr_toast_3d_on", "3D on") \
    X(TOAST_HEAD_AIM_ON, "vr_toast_head_aim_on", "Head aim on") \
    X(TOAST_HEAD_AIM_ON_MORE, "vr_toast_head_aim_on_more", "Turning your head moves the mouse") \
    X(TOAST_HEAD_AIM_OFF, "vr_toast_head_aim_off", "Head aim off") \
    X(TOAST_GAMEPAD_MODE, "vr_toast_gamepad_mode", "Gamepad mode") \
    X(TOAST_BACK_MENU_GRIP, "vr_toast_gamepad_back_menu_grip", "Hold left View + left grip for the pointer") \
    X(TOAST_BACK_STICKS, "vr_toast_gamepad_back_sticks", "Press both thumbsticks to go back to the pointer") \
    X(TOAST_BACK_TRIGGERS_GRIPS, "vr_toast_gamepad_back_triggers_grips", "Squeeze both triggers and both grips to go back to the pointer") \
    X(TOAST_POINTER_MODE, "vr_toast_pointer_mode", "Pointer mode") \
    X(TOAST_FOVEATED_OFF, "native_toast_foveated_off", "Foveated rendering off") \
    X(TOAST_FOVEATED_ON, "native_toast_foveated_on", "Foveated rendering on") \
    X(TOAST_FOVEATED_MORE, "native_toast_foveated_more", "Applies from your next stream: Exit and start it again") \
    X(BATTERY, "vr_battery", "Battery %d%%") \
    /* PC list and app list (upstream: pcview_*, applist_*) */ \
    X(PC_ONLINE, "pcview_menu_header_online", "Online") \
    X(PC_OFFLINE, "pcview_menu_header_offline", "Offline") \
    X(PC_REFRESHING, "pcview_menu_header_unknown", "Refreshing") \
    X(PC_PAIR, "pcview_menu_pair_pc", "Pair with PC") \
    X(PC_VIEW_APPS, "pcview_menu_app_list", "View All Apps") \
    X(PC_ADD, "title_add_pc", "Add PC Manually") \
    X(APP_RESUME, "applist_menu_resume", "Resume Session") \
    X(APP_QUIT, "applist_menu_quit", "Quit Session") \
    X(APP_LIST_TITLE, "applist_refresh_title", "App List") \
    X(APP_REFRESHING, "applist_refresh_msg", "Refreshing apps…") \
    X(APP_ERROR, "applist_refresh_error_msg", "Failed to get app list") \
    X(APP_CONNECTING, "applist_connect_msg", "Connecting to PC…") \
    /* native only: no upstream key, written for this port */ \
    X(NATIVE_PC_LIST_TITLE, "native_pc_list_title", "Computers") \
    X(NATIVE_PC_NOT_PAIRED, "native_pc_not_paired", "Not paired") \
    X(NATIVE_PC_PAIRED, "native_pc_paired", "Paired") \
    X(NATIVE_PC_RUNNING, "native_pc_running", "Running") \
    X(NATIVE_PC_NONE, "native_pc_none", "No PCs found. Is Sunshine or Apollo running?") \
    X(NATIVE_APP_NONE, "native_app_none", "This PC has no apps.") \
    X(NATIVE_BACK, "native_back", "Back") \
    X(NATIVE_PAGE_UP, "native_page_up", "Previous page") \
    X(NATIVE_PAGE_DOWN, "native_page_down", "Next page") \
    X(NATIVE_PAGE_OF, "native_page_of", "%d / %d") \
    X(NATIVE_APP_RUNNING, "native_app_running", "Running") \
    X(NATIVE_3D_LATER, "native_3d_later", "3D comes with the depth model in a later update") \
    X(NATIVE_3D_NO_MODEL, "native_3d_no_model", "3D: Depth model not installed") \
    X(NATIVE_3D_FAILED, "native_3d_failed", "3D off: Depth model failed to load") \
    X(NATIVE_3D_LOADING, "native_3d_loading", "3D: Loading depth model") \
    X(NATIVE_TILE_LATER, "native_tile_later", "Later") \
    X(NATIVE_DOT, "native_dot", "Dot") \
    X(NATIVE_RAY, "native_ray", "Ray") \
    X(MODEL_FRAME, "native_model_frame", "Frame") \
    X(MODEL_GUN, "native_model_gun", "Gun") \
    X(ROW_3D_SOURCE, "native_3d_source", "3D source") \
    X(SOURCE_SBS, "native_3d_source_sbs", "SBS") \
    X(SOURCE_TB, "native_3d_source_tb", "Top-bottom") \
    X(SBS_NO_DEPTH, "native_3d_sbs_no_depth", "the PC draws the depth") \
    /* native (1.3.3, issue #6): the 3D tab's Depth model row (approved text; Light and Full as 1.4.0 had them) */ \
    X(ROW_DEPTH_MODEL, "native_row_depth_model", "Depth model") \
    X(DEPTH_LIGHT, "native_depth_light", "ZipDepth Light") \
    X(DEPTH_FULL, "native_depth_full", "ZipDepth Full") \
    X(DEPTH_EDGEPAD, "native_depth_edgepad", "EdgePad") \
    X(I_UNDERSTAND, "native_i_understand", "I Understand") \
    /* native (1.3.4): the passthrough questions and Show controllers' note (approved text), English in every */ \
    /* language for now */ \
    X(PT_CONTROLLERS_TITLE, "native_pt_controllers_title", "Controllers in Passthrough?") \
    X(PT_CONTROLLERS_BODY, "native_pt_controllers_body", "You can already see your controllers. Drawing them too adds GPU load and can cause stutter or glitches.") \
    X(PT_GLOW_TITLE, "native_pt_glow_title", "Glow in Passthrough?") \
    X(PT_GLOW_BODY, "native_pt_glow_body", "Glow with passthrough adds GPU load and can cause ghosting, stutter or glitches.") \
    X(OFF_IN_PASSTHROUGH, "native_off_in_passthrough", "off in passthrough") \
    X(ROW_EDGE, "native_row_edge", "Edge")     X(ROW_DEPTH_DETAIL, "native_row_depth_detail", "Depth detail")     X(ROW_DEPTH_SHAPE, "native_row_depth_shape", "Depth shape")     X(ROW_MOTION_RESET, "native_row_motion_reset", "Motion reset")     X(ROW_EYE_BALANCE, "native_row_eye_balance", "Eye balance") \
    /* native (lane depth3d-160): the 3D tab's Steady depth and Swap eyes, why the second is greyed, and the Room tab's (PROPOSED text) */ \
    X(ROW_STEADY_DEPTH, "native_row_steady_depth", "Steady depth") \
    X(ROW_SWAP_EYES, "native_row_swap_eyes", "Swap eyes") \
    X(ONLY_FOR_PAIR, "native_only_for_pair", "only with SBS or Top-bottom") \
    X(ROW_LIGHTER_ROOMS, "native_row_lighter_rooms", "Lighter rooms under load") \
    /* native (lane pass-160): the Passthrough window row and why it is greyed (PROPOSED text) */ \
    X(ROW_PASSWIN, "native_row_passthrough_window", "Passthrough window") \
    X(PASSTHROUGH_IS_ON, "native_passthrough_is_on", "passthrough is already on") \
    X(NO_PASSTHROUGH, "native_no_passthrough", "no passthrough on this headset") \
    X(NATIVE_EXIT_APP, "native_exit_app", "Quit Moonlight XR for Frame?") \
    X(NATIVE_PAIR_LATER, "native_pair_later", "Pair with mlxr-cli") \
    X(NATIVE_NOT_PAIRED, "native_not_paired", "%s is not paired: Pair with mlxr-cli") \
    X(NATIVE_OFFLINE_WAKE, "native_offline_wake", "%s is offline: Sending Wake-on-LAN") \
    X(NATIVE_STARTING, "native_starting", "Starting %s") \
    X(NATIVE_STREAM_FAILED, "native_stream_failed", "Stream failed to start") \
    X(NATIVE_STREAM_ENDED, "native_stream_ended", "Stream ended") \
    X(NATIVE_QUITTING, "native_quitting", "Ending the session on %s") \
    X(NATIVE_DISCONNECTED, "native_disconnected", "Disconnected: Start+Select+L1+R1") \
    X(NATIVE_DISCONNECTED_KEYS, "native_disconnected_keys", "Disconnected: Ctrl+Alt+Shift+Q") \
    X(NATIVE_DISCONNECTED_BAR, "native_disconnected_bar", "Disconnected: App still running on PC") \
    X(NATIVE_RECONNECTING, "native_reconnecting", "Connection lost, reconnecting (%d/%d)…") \
    X(NATIVE_SPLASH_CONNECTING, "native_splash_connecting", "Connecting to %s…") \
    X(NATIVE_SPLASH_CONNECTING_NOPC, "native_splash_connecting_nopc", "Connecting…") \
    X(NATIVE_SPLASH_RECONNECTING, "native_splash_reconnecting", "Reconnecting…") \
    X(NATIVE_DISCONNECTED_DOFF, "native_disconnected_doff", "Disconnected (headset off): App still running on PC") \
    X(NATIVE_DISCONNECTED_IDLE, "native_disconnected_idle", "Disconnected (idle): App still running on PC") \
    /* the first-run controls card (PLAN 3.9) */ \
    X(FIRSTRUN_TITLE, "native_firstrun_title", "Controls at a glance") \
    X(FIRSTRUN_BAR_L, "native_firstrun_bar_l", "Bar") \
    X(FIRSTRUN_BAR, "native_firstrun_bar", "Point under the screen to show it") \
    X(FIRSTRUN_COG_L, "native_firstrun_cog_l", "Cog") \
    X(FIRSTRUN_COG, "native_firstrun_cog", "Right Menu button: settings") \
    X(FIRSTRUN_KB_L, "native_firstrun_kb_l", "Keyboard") \
    X(FIRSTRUN_KB, "native_firstrun_kb", "Y button, or the bar's keyboard button") \
    X(FIRSTRUN_PAD_L, "native_firstrun_pad_l", "Gamepad") \
    X(FIRSTRUN_PAD_MENU_GRIP, "native_firstrun_pad_menu_grip", "Hold left View + left grip: gamepad mode") \
    X(FIRSTRUN_PAD_STICKS, "native_firstrun_pad_sticks", "Press both thumbsticks: gamepad mode") \
    X(FIRSTRUN_PAD_TRIGGERS_GRIPS, "native_firstrun_pad_triggers_grips", "Squeeze triggers + grips: gamepad mode") \
    X(FIRSTRUN_HOST_L, "native_firstrun_host_l", "PC Keys") \
    X(FIRSTRUN_HOST, "native_firstrun_host", "The bar's PC Keys button: Esc, Win, macros") \
    X(FIRSTRUN_KEYS_L, "native_firstrun_keys_l", "Keys") \
    X(FIRSTRUN_KEYS, "native_firstrun_keys", "Ctrl+Alt+Shift+Q on a keyboard: disconnect") \
    X(FIRSTRUN_MOUSE_L, "native_firstrun_mouse_l", "Pad") \
    X(FIRSTRUN_MOUSE, "native_firstrun_mouse", "Hold %s on a gamepad: the PC's mouse") \
    X(FIRSTRUN_MOUSE_BOTH, "native_firstrun_mouse_both", "Hold %s and %s on a gamepad: the PC's mouse") \
    X(FIRSTRUN_MOUSE_OFF, "native_firstrun_mouse_off", "Gamepad as the PC's mouse is off (pad_mouse_chord)") \
    /* the pad card (PLAN 2b.6) */ \
    X(PADCARD_XBOX, "native_padcard_xbox", "Xbox gamepad") \
    X(PADCARD_PLAYSTATION, "native_padcard_playstation", "PlayStation gamepad") \
    X(PADCARD_NINTENDO, "native_padcard_nintendo", "Nintendo gamepad") \
    X(PADCARD_STEAM, "native_padcard_steam", "Steam controller") \
    X(PADCARD_GENERIC, "native_padcard_generic", "Gamepad") \
    X(PADCARD_GYRO, "native_padcard_gyro", "Gyro") \
    X(PADCARD_TOUCHPAD, "native_padcard_touchpad", "Touchpad") \
    X(PADCARD_HINT, "native_padcard_hint", "Press any button, stick or trigger") \
    X(PADCARD_START_MENU, "native_padcard_start_menu", "Menu") \
    X(PADCARD_START_OPTIONS, "native_padcard_start_options", "Options") \
    X(PADCARD_START_PLUS, "native_padcard_start_plus", "+") \
    X(PADCARD_START_GENERIC, "native_padcard_start_generic", "Start") \
    X(PADCARD_BACK_VIEW, "native_padcard_back_view", "View") \
    X(PADCARD_BACK_CREATE, "native_padcard_back_create", "Create") \
    X(PADCARD_BACK_MINUS, "native_padcard_back_minus", "-") \
    X(PADCARD_BACK_GENERIC, "native_padcard_back_generic", "Back") \
    /* native (lane a11y-tab): the Accessibility tab */ \
    X(TAB_ACCESS, "native_tab_access", "Accessibility") \
    X(ROW_POINTER_SOURCE, "native_row_pointer_source", "Pointer") \
    X(CELL_CONTROLLER, "native_cell_controller", "Controller") \
    X(CELL_HEAD, "native_cell_head", "Head") \
    X(CELL_EYES, "native_cell_eyes", "Eyes") \
    X(ROW_DWELL, "native_row_dwell", "Dwell click") \
    X(DWELL_06, "native_dwell_06", "0.6 s") \
    X(DWELL_09, "native_dwell_09", "0.9 s") \
    X(DWELL_12, "native_dwell_12", "1.2 s") \
    X(DWELL_15, "native_dwell_15", "1.5 s") \
    X(NEEDS_HEAD_POINTER, "native_needs_head_pointer", "needs the Head or Eyes pointer") \
    X(EYES_READY, "native_eyes_ready", "Eye tracking: Available") \
    X(EYES_WAITING, "native_eyes_waiting", "Eye tracking: No gaze data") \
    X(EYES_UNAVAILABLE, "native_eyes_unavailable", "Eye tracking: Not enabled in SteamVR") \
    X(ACCESS_HELP, "native_access_help", "Head: The dot follows the middle of your view, and either trigger clicks. Dwell click: Hold the dot still to click. To point with the controllers again, pick Controller or hold right Menu and right grip.") \
    X(ACCESS_HELP_EYES, "native_access_help_eyes", "Eyes: Turn on SteamVR Settings > General > Eye Tracking, then restart the app.") \
    /* native (lane a11y-2): the Accessibility tab's Dot size, its footer's descriptions, the eye line */ \
    X(ROW_DOT_SIZE, "native_row_dot_size", "Dot size") \
    X(ACCESS_DESC_POINTER, "native_access_desc_pointer", "What moves the pointer: a controller, your head or your eyes. Eyes is experimental and jitters. Hold right Menu and right grip to point with the controllers again.") \
    X(ACCESS_DESC_DWELL, "native_access_desc_dwell", "Hold the dot still this long to click.") \
    X(ACCESS_DESC_DOT, "native_access_desc_dot", "How big the dot is when you point with your head or eyes.") \
    X(ACCESS_DESC_NONE, "native_access_desc_none", "Point at a setting to see what it does.") \
    X(EYES_NO_ACTION, "native_eyes_no_action", "Eye tracking: Setup failed") \
    /* native (lane a11y-2): the headset button (a future feature since lane a11y-final; its toast is kept with its code) */ \
    X(AUX_RETURNED, "native_aux_returned", "Headset button returned to SteamVR for 15 s") \
    X(ROW_DWELL_STYLE, "native_row_dwell_style", "Dwell click style") \
    X(CELL_DWELL_SIMPLE, "native_cell_dwell_simple", "Simple") \
    X(CELL_DWELL_RADIAL, "native_cell_dwell_radial", "Radial menu") \
    X(ACCESS_DESC_DWELL_STYLE, "native_access_desc_dwell_style", "Radial menu: near the end of the dwell, look left for double click, down to drag, right for right click.") \
    /* native (lane a11y-final): Eyes marked experimental, and the right hand's way back to the controllers */ \
    X(CELL_EYES_EXPERIMENTAL, "native_cell_eyes_experimental", "experimental") \
    X(TOAST_POINTER_BACK, "native_toast_pointer_back", "Pointer: Controller") \
    /* native (lane eye-calibration): the Accessibility tab's Eye calibration row, and its run's label */ \
    X(ROW_EYE_CAL, "native_row_eye_cal", "Eye calibration") \
    X(CELL_EYE_CAL_START, "native_cell_eye_cal_start", "Start") \
    X(EYE_CAL_NONE, "native_eye_cal_none", "Not calibrated") \
    X(EYE_CAL_DONE, "native_eye_cal_done", "Calibrated: %.1f° average") \
    X(EYE_CAL_FAIL_FEW, "native_eye_cal_fail_few", "Failed: Too few steady dots") \
    X(EYE_CAL_FAIL_GAIN, "native_eye_cal_fail_gain", "Failed: No improvement") \
    X(EYE_CAL_FAIL_EXTREME, "native_eye_cal_fail_extreme", "Failed: Correction too large") \
    X(ACCESS_DESC_EYE_CAL, "native_access_desc_eye_cal", "Corrects where the eyes point. Look at each of the 12 dots in turn.") \
    X(EYE_CAL_LOOK, "native_eye_cal_look", "Look at the dot") \
    X(EYE_CAL_PROGRESS, "native_eye_cal_progress", "%d / %d") \
    X(EYE_CAL_CANCEL, "native_eye_cal_cancel", "B: Cancel") \
    /* native (lane aspect-ratio): a 32:9 picture split as an SBS pair */ \
    X(SBS_WIDE, "native_toast_sbs_wide", "32:9 picture shown as SBS 3D") \
    X(SBS_WIDE_MORE, "native_toast_sbs_wide_more", "3D source is SBS. For a 2D picture, set 3D source to Depth model.") \
    /* native (lane detect-160): a 2D picture that looks like a pair; %s is SBS or Top-bottom */ \
    X(PAIR_NOTICE, "native_toast_pair", "This picture looks like %s 3D") \
    X(PAIR_NOTICE_BAR, "native_toast_pair_bar", "To see it in 3D, hold the bar's 3D button and pick %s.") \
    X(PAIR_NOTICE_TAB, "native_toast_pair_tab", "To see it in 3D, set 3D source to %s on the 3D tab.") \
    X(PAIR_NOTICE_FULL, "native_toast_pair_full", "On the Settings page, turn on 3D, set 3D source to %s and turn on Full-size SBS.") \
    X(PAIR_NOTICE_HALF, "native_toast_pair_half", "On the Settings page, turn on 3D, set 3D source to %s and turn off Full-size SBS.") \
    /* native (lane streaming-160): the lower bitrate offer */ \
    X(NATIVE_LOWER_TITLE, "native_lower_title", "Try again at a lower bitrate?") \
    X(NATIVE_LOWER_BODY, "native_lower_body", "%d Mbps, for this stream only") \
    X(NATIVE_LOWER_TRY, "native_lower_try", "Try") \
    X(NATIVE_LOWER_CLOSE, "native_lower_close", "Close") \
    X(NATIVE_LOWER_TRYING, "native_lower_trying", "Reconnecting at %d Mbps…") \
    /* native (lane kana-160): the Japanese keyboard without Anthy on the headset */ \
    X(NATIVE_KANA_NO_CONVERT, "native_kana_no_convert", "No kanji conversion on this headset") \
    /* native (lane mouse-160): Send Saved Reports with only ones that can't be read (PROPOSED text) */ \
    X(NATIVE_REPORT_SEND_UNREADABLE, "native_report_send_unreadable", "Nothing was sent. The saved report can't be read.")

typedef enum {
#define X(id, key, en) UIS_##id,
    UI_STRINGS(X)
#undef X
    UIS_COUNT
} UiStr;

// English text for an id ("" for one out of range). Never NULL.
const char* ui_str(UiStr id);
// The upstream resource name an id maps to
const char* ui_str_key(UiStr id);

// ---- languages (PLAN 6.1; docs/dev/i18n.md) ---------------------------------------------------
// Language 0 is English, the table above; the others are ui_strings_i18n.inc, generated from
// upstream's translations by tools/ui/gen_strings.py. A string a language has no text for is
// the English one. ui_str answers in the language set with ui_str_set_lang (English until then).
typedef enum {
    UI_SCRIPT_LATIN = 0,   // Latin, Latin Extended: the bundled Noto Sans
    UI_SCRIPT_CYRILLIC,    // the bundled Noto Sans
    UI_SCRIPT_GREEK,       // the bundled Noto Sans
    UI_SCRIPT_CJK_JA,      // the rest need a system font (text.h ui_font_find_cjk)
    UI_SCRIPT_CJK_KO,
    UI_SCRIPT_CJK_SC,
    UI_SCRIPT_CJK_TC
} UiScript;

int ui_lang_count(void);                 // English included
const char* ui_lang_code(int lang);      // "en", "de", "pt-BR", ... ("" out of range)
const char* ui_lang_name(int lang);      // in its own language: "Deutsch"
int ui_lang_script(int lang);            // UiScript
// A setting code ("de", "pt-BR"; case and '-' or '_' do not matter), or -1
int ui_lang_find(const char* code);
// A POSIX locale ("de_DE.UTF-8", "pt_BR", "zh_HK", "C") to a language; 0 (English) when none fits
int ui_lang_from_locale(const char* locale);
// The locale of the process's environment: LC_ALL, else LC_MESSAGES, else LANG
int ui_lang_from_env(void);
// The text of an id in a language, English where it has none (never NULL)
const char* ui_str_lang(int lang, UiStr id);
// 1 when the language has its own text for the id (0 for English and for a fallback)
int ui_str_translated(int lang, UiStr id);
void ui_str_set_lang(int lang);          // out of range means English
int ui_str_lang_current(void);
// What the app does once at start: sets the language and, for Chinese, Japanese and Korean, gives
// the shared font (text.h ui_font_default) the system's Noto Sans CJK as its fallback, found under
// $MLXR_SYSTEM_FONT_DIR or /usr/share/fonts. Without it, or when it lacks a glyph the language's
// strings use, the language is English. Returns the language set; msg gets a line for the log.
int ui_lang_start(int lang, char* msg, size_t cap);

#endif
