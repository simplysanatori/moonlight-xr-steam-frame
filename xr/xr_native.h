// Moonlight XR Native: what the native host adds to the ported renderer
// modules: the settings that only exist here, the rows that come in later
// milestones, the launcher list, the UI atlas and the panel art. GPLv3.
#ifndef XR_NATIVE_H
#define XR_NATIVE_H

#include "xr_renderer.h"
#include "settings.h"
#include "panels.h"
#include "xr_abr.h"

// Native setting ids past upstream's SETTING_ ones (xr_shared.h), handed back
// in IN_SETTING the same way
#define SETTING_POINTER_DOT 24
// Which notices the toast says, NOTICES_ALL 0, IMPORTANT 1 or OFF 2
#define SETTING_NOTICES 25
// The cog's tab, COG_TAB_*: the next session opens the cog on it
#define SETTING_COG_TAB 26
// Screen tab: remember the layout per PC and app, Off 0 or On 1; forget the
// one remembered for the app now streaming; the angular-size lock, Off 0 or 1
#define SETTING_PER_APP 27
#define SETTING_FORGET_LAYOUT 28
#define SETTING_ANGULAR_LOCK 29
// Native (lane wave2-bind-wire): how still the cursor is held around a click,
// CLICK_STEADY_OFF 0, NORMAL 1 or STEADY 2
#define SETTING_CLICK_STEADY 30
// Native (PLAN 4.3): the 3D tab's 3D source, STEREO_SOURCE_DEPTH 0, SBS 1 or TB 2
#define SETTING_STEREO_SOURCE 31
// Native (lane wave3-tidy): the 3D tab's depth model rows, each the value its
// config.ini key is stored in: Edge ([3d] edge_sharpness, 0..100), Depth
// detail (depth_scale), Depth shape (depth_global), Motion reset
// (motion_reset) and Eye balance (eye_balance, -100..100)
#define SETTING_EDGE 32
#define SETTING_DEPTH_DETAIL 33
#define SETTING_DEPTH_SHAPE 34
#define SETTING_MOTION_RESET 35
#define SETTING_EYE_BALANCE 36
// Native (1.3.3): the 3D tab's Depth model row, [vr] depth_source as stored
// (DEPTH_SOURCE_FULL 0, DEPTH_SOURCE_LIGHT 7, DEPTH_SOURCE_EDGEPAD 8)
#define SETTING_DEPTH_SOURCE 37
// Native (1.3.4): the Picture tab's Foveated rendering row, its cell (0 Off, 1 On), stored as [display]
// foveated on or off
#define SETTING_FOVEATED 38
// Native (1.3.4): I Understand on a passthrough sheet: [vr] passthrough_controllers_ok, and
// passthrough_glow_ok with the glow itself turned on (value 1; 0 takes the key back)
#define SETTING_PT_CONTROLLERS_OK 39
#define SETTING_PT_GLOW_OK 48
// Native (lane a11y-tab): the Accessibility tab's rows, each the value its [vr] key is stored in:
// pointer_source (POINTER_SOURCE_*), head_dwell_ms (0 off) and (lane a11y-2) assist_dot_size
// (percent) and assist_headset_button, and (lane radial-dwell) assist_dwell_style
// (DWELL_STYLE_*). Only a press or a drag on the tab hands these back. (38 and 39 are 1.3.4's above;
// 40 is xr_shared.h's Background.)
#define SETTING_POINTER_SOURCE 42
#define SETTING_HEAD_DWELL 43
#define SETTING_ASSIST_DOT_SIZE 44
#define SETTING_ASSIST_HEADSET_BUTTON 45
#define SETTING_ASSIST_DWELL_STYLE 46
// Native (lane eye-calibration): [vr] eye_calibration, from the context's calibration (value 1, a run's
// result) or emptied (value 0, the row's Reset)
#define SETTING_EYE_CAL 47
// Native (1.3.4): the Controls tab's Mouse mode (MOUSE_MODE_*) and Scroll speed (percent), [vr]
// mouse_mode and scroll_speed, and the Room tab's Reset (bg_dim, glow_level and glow_spread)
#define SETTING_MOUSE_MODE 50
#define SETTING_SCROLL_SPEED 51
#define SETTING_RESET_ROOM 52
// Native (lane laser-mouse): the Controls tab's Mouse switching row, its cell (0 Off, 1 On)
#define SETTING_MOUSE_SWITCH 53
// Native (lane flatvr-140): the Picture tab's Start streams in and Flat window (flatvr.ini, app/main.c)
#define SETTING_FLATVR_START 54
#define SETTING_FLAT_WINDOW 55
// Native (1.4.0): the Picture tab's Use all CPU cores row, its cell (0 Off, 1 On), [display] cpu_all_cores; the
// hook (XrAppHooks.cpuCores) applies it to the process's threads at once
#define SETTING_CPU_CORES 56
// Native (lane hdr10): the Picture tab's 10-bit video and HDR rows (cells 0 Off, 1 On) and HDR's tracks: HDR
// brightness (paper white nits, 0 Auto), Black level (-5..5), HDR saturation (percent): [stream] ten_bit, hdr,
// hdr_white, hdr_black, hdr_saturation
#define SETTING_TEN_BIT 70
#define SETTING_HDR 71
#define SETTING_HDR_WHITE 72
#define SETTING_HDR_BLACK 73
#define SETTING_HDR_SATURATION 74
// Native (lane flatfix2): the Picture tab's adapter hotspot row, its cell (0 Off, 1 On), [network] hotspot_off
#define SETTING_HOTSPOT 75
// Native (lane vrrate): the Screen tab's Match rate in VR row, its cell (0 Off, 1 On), [display] vr_rate_restart
#define SETTING_VR_RATE 76
#define SETTING_ROOM_SEAT 77   // native (lane seat-rows): the room showing's seat row, 0 its own
// Native (lane stats-view): the Picture tab's Stats position row, its cell (STATS_POS_), [display] stats_position
#define SETTING_STATS_POS 78
// Native (lane deck-160): the Controls tab's PC Keys position row, its cell (PC_KEYS_), [vr] pc_keys_position
#define SETTING_PC_KEYS_POS 79
// Native (lane screens-160): the Picture tab's Split screen row, its cell (SPLIT_), [screen] split
#define SETTING_SPLIT 80
// Native (lane motionaim-160): the Controls tab's Motion aim row, its cell (0 Off, 1 On), and Motion aim speed
// (percent), [vr] motion_aim and motion_aim_speed
#define SETTING_MOTION_AIM 81
#define SETTING_MOTION_AIM_SPEED 82
// Native (lane perapp-160): [screen] per_app_look
#define SETTING_PER_APP_LOOK 83
// Native (lane steamkb-160): the Controls tab's Keyboard row, its cell (KEYBOARD_), [vr] keyboard
#define SETTING_KEYBOARD 84
#define SETTING_WRIST_GLANCE 85   // native (lane wristglance-160)
// Native (lane depth3d-160): the 3D tab's Steady depth and Swap eyes, [3d] steady_depth and swap_eyes, and the Room
// tab's Lighter rooms under load, [vr] env_res_auto: 0 Off, 1 On
#define SETTING_STEADY_DEPTH 86
#define SETTING_SWAP_EYES 87
#define SETTING_LIGHTER_ROOMS 88
// Native (lane onehand-160): the Controls tab's Pointing controller, [vr] point_hand (POINT_HAND_)
#define SETTING_POINT_HAND 89
#define SETTING_PASSWIN 90   // native (lane pass-160): the Room tab's Passthrough window, [vr] passthrough_window: 0 Off, 1 On
// Not upstream's: the knob's name for xr_display.c's log lines
#define PROP_REFRESH "the refresh knob"

// ---- [screen] split (xr_split.c; native, lane screens-160) ----
// The screen in force: the single one, or the split's selected one. How many of the picture's columns it shows, its
// height, and the width the furniture is sized by (a 16:9 screen's of its height, where it is narrower)
int xrScreenPictureWidth(const XrCtx* ctx);
float xrScreenHeight(const XrCtx* ctx);
float xrScreenFrameWidth(const XrCtx* ctx);
// The same for the stats window: a split's screens as they start, so sizing one of them does not size it too
float xrStatsFrameWidth(const XrCtx* ctx);
// Once a frame, after the input and before the picture is drawn: the split up where it can be, and the single screen back
// where it cannot. xrSplitWhy: what keeps it off, a COG_DEAD_ value, COG_LIVE for nothing.
void xrSplitStep(XrCtx* ctx);
int xrSplitWhy(XrCtx* ctx);
const char* splitName(int mode);
// The single screen back in the context for as long as something works on it, and the split over it again
int xrSplitHold(XrCtx* ctx);
void xrSplitRelease(XrCtx* ctx, int mode);
// The i-th screen as drawn; the one a ray (in the screens' space) lands on, front one first, -1 for none
void xrSplitPlace(const XrCtx* ctx, int i, SplitPlace* place);
int xrSplitHit(const XrCtx* ctx, XrPosef aim, float* u, float* v);
int xrSplitSelected(const XrCtx* ctx);
void xrSplitSelect(XrCtx* ctx, int i);
// Native (lane splitcurve-160): the i-th screen's curve in force, the most curved one's (over SPLIT_FLAT, they are all
// drawn in the curved picture's projection layer), and the selected one's set, with the radius it has at its distance: until
// the user has moved one, the screens are re-placed round it so none covers another
float xrSplitCurve(const XrCtx* ctx, int i);
float xrSplitMostCurved(const XrCtx* ctx);
void xrSplitBend(XrCtx* ctx, float curve);
// The frame a screen's bar hangs in: as wide as a 16:9 screen's of its height where it is narrower, on its bend
void xrSplitBar(const SplitPlace* at, BarFrame* bar);
// The k-th screen from the back as mlxr_pass_panel draws it, and its part of the image (x0, y0, w, h)
void xrSplitSurface(const XrCtx* ctx, int k, SplitPlace* at, float uv[4]);
void xrSplitRecentre(XrCtx* ctx, float yaw);
void xrSplitReset(XrCtx* ctx);
// The way the picture faces, the middle of a split
XrQuaternionf xrSplitFacing(const XrCtx* ctx);
// 1 with a split up: the placement that was to be saved is the arrangement's
int xrSplitMoved(XrCtx* ctx);
void xrSplitFromSettings(XrCtx* ctx, const Settings* s);
int xrSplitSave(XrCtx* ctx, Settings* s);

// ---- the passthrough window, lane pass-160 (xr_passwin.c) -------------------
void xrPassWinFromSettings(XrCtx* ctx, const Settings* s);
int xrPassWinSave(XrCtx* ctx, Settings* s);
// Whether it shows now, in whichever layer, and why its row can do nothing (COG_LIVE, COG_DEAD_)
int xrPassWinShows(XrCtx* ctx);
int xrPassWinWhy(const XrCtx* ctx);
void xrPassWinSet(XrCtx* ctx, int on);
// Turned about the seat as the screen is when it is brought round to a heading of yaw radians (before the screen is),
// so it stays beside it, on or off, and not at all in a room; and back to where it starts, at the size it starts at
// (the Room tab's Reset)
void xrPassWinRecentre(XrCtx* ctx, float yaw);
float xrPassWinHeading(const XrCtx* ctx);   // the head's, in the local space
void xrPassWinReset(XrCtx* ctx);

// The curve the panel or the preference asks for (xr_ui.c): what is stored,
// whether or not the launcher's flat list has the picture's place now
float xrCurveSetting(XrCtx* ctx);

// ---- placement, the lane that remembers it (xr_place.c) -------------------
// Once a frame, after the input pass and before the layers: the screen follows
// the head if it is told to, keeps its size in the view while it is pushed or
// pulled, and the layout is kept per PC and app. Works on the settings the
// session saves. Returns 1 when they changed and want saving.
int xrLayoutFrame(XrCtx* ctx, Settings* s, int64_t nowNs);
// The PC and app now streaming, as the names the layout is keyed by (the
// worker thread calls this when a stream starts). NULL or empty app: none.
void xrSetStreamIdentity(const char* host, const char* app);
// Native (lane perapp-160): the stream is over (or did not start) and the app goes on, so the general settings are in
// force again; any thread
void xrStreamIdentityEnd(void);
// The app's look (settings_look_begin) in force before the first frame: the names the flat window or a fresh process
// handed over, or, for the headset taking over a stream that runs, the ones set. Nothing without either.
void xrLookStart(Settings* s);
// What a look holds, from the settings into the context, as the panels' own presses put it there
void xrLookIntoContext(XrCtx* ctx, const Settings* s);
// Native (lane wave6-splash): the PC's name as set above ("" before any stream)
void xrStreamIdentityHost(char* out, size_t cap);
// Native (lane diag-160): the two as one number (diagStreamKey), 0 with no app
uint64_t xrStreamIdentityKey(void);
// "Bring here": the screen comes to where the head looks, the same size and
// as far from the head as it was. This is what the app:bringhere binding and
// the Screen tab's button call. Returns 1 when the screen moved (not in a
// room, not head locked, a head pose to go by).
int xrBringScreenHere(XrCtx* ctx);
// Native (lane bar-glare): whether Bring here can act at all, the screen in
// the world and no room up. The bar's Bring here button shows only then.
int xrBringHereCanAct(XrCtx* ctx);
// The bar's Bring here button, a switch between the Screen tab's Desk and
// Cinema presets: anywhere but Desk it remembers the placement and applies
// Desk as the Desk cell does; at Desk it puts the remembered placement back
// exactly, or applies Cinema as the Cinema cell does when none is remembered
// (xr/core/xr_layout.h bringSwitchNext). Nothing follows the head. Says
// BRING_TO_DESK, BRING_BACK or BRING_TO_CINEMA, or -1 when nothing moved
// (head locked, a room, no placement yet).
int xrBringHereToggle(XrCtx* ctx);
// The remembered placement, into and out of the settings ([screen] back_*,
// the placement's own keys; back_width_cm 0 none)
void xrBringBackToSettings(XrCtx* ctx, Settings* s);
void xrBringBackFromSettings(XrCtx* ctx, const Settings* s);

// ---- zoom and pan (xr_zoom.c, PLAN 4b.6) ------------------------------------
// The step the app:zoomin, app:zoomout and app:zoomreset bindings take: +1 the
// next zoom rung up, -1 down, 0 back to the whole picture. Zooming is aimed:
// the picture point under the controller's pointer stays under it. Returns 1
// when the zoom or the pan moved. The change is kept (and put in the app's
// layout) by xrLayoutFrame.
int xrZoomStep(XrCtx* ctx, int dir);
// Native (lane picture-160): the settings' crop, edge fade and corners into the context, every frame (xrLayoutFrame): the
// next picture drawn takes them (xrPictureShape), and a still one is drawn again
void xrPictureEdgesFrom(XrCtx* ctx, const Settings* s);
// (xrZoomRect and xrZoomPointer, the part shown and the pointer through it, are in xr_renderer.h)
// The settings -> the context (a layout put in force), the context -> the
// settings, and the sync xrLayoutFrame runs (1 when it changed the settings)
void xrZoomFromSettings(XrCtx* ctx, const Settings* s);
void xrZoomToSettings(const XrCtx* ctx, Settings* s);
int xrZoomSync(XrCtx* ctx, Settings* s);

// ---- the Accessibility tab (xr_assist.c, lane a11y-tab, a11y-2) ---------------
// What its eye tracking line says (ACCESS_EYES_*, xr/core/xr_access.h) from what the session found
int xrAccessEyes(const XrCtx* ctx);
// The cells a row of it has (the pointer row always all three; its Eyes cell takes a press only
// where the runtime offers eye gaze), whether a row can act (the dwell click and the dot size need
// the head or the eyes pointing), and a press on a cell: applied now and handed back in IN_SETTING
// to be stored. Only a press here changes these settings.
int cogAccessCells(XrCtx* ctx, int row);
int cogAccessCellLive(XrCtx* ctx, int row, int cell);
int cogAccessRowLive(XrCtx* ctx, int row);
void cogApplyAccessCell(XrCtx* ctx, int row, int cell, float* out);
// The Dot size track: where its thumb is (0 to 1), a point on it applied (25 % steps), and the
// value handed back when a drag or a step ends
float cogAccessSliderValue(XrCtx* ctx, int row);
void cogApplyAccessSlider(XrCtx* ctx, int row, float t);
void cogAccessDragEnded(XrCtx* ctx, int row, float* out);
// The row the footer describes: the one the pointer is on this frame, live or greyed, or -1
int xrAccessHoverRow(const XrCtx* ctx);
// The scale the pointer's dot is drawn at (assist_dot_size with the head or the eyes pointing)
float xrAssistDotScale(const XrCtx* ctx);
// Native (lane a11y-final): the right hand's way back to the controllers, from pointer mode's
// bindings frame. down is the controls down this frame (XR_BIND_BIT of XR_BIND_SRC_*): the right
// Menu button is kept out of it while it may be the chord's (and put back as a one frame press when
// it was only a tap), and the right Menu and grip held for POINTER_BACK_HOLD_NS set the pointer to
// the controllers, saved (out's IN_SETTING, on the first frame it is free) and said in a toast. A
// reset forgets a press under way (a Menu already down is no press until it is let go).
void xrPointerBackStep(XrCtx* ctx, uint64_t* down, int64_t now, float* out);
void xrPointerBackReset(XrCtx* ctx);
// Native (lane a11y-final): the Eyes pointer's ray (q, the gaze's orientation this frame; dt the
// frame's seconds) turned to its steadied direction (xr_access.h gazeSteadyStep). The head pointer's
// filters' reset forgets it too.
XrQuaternionf xrEyesSteady(XrCtx* ctx, XrQuaternionf q, float dt);

// ---- the eye calibration (xr_assist.c, lane eye-calibration) ------------------------------------
// The calibration in force from config.ini's [vr] eye_calibration (a text that is not one, or out of
// bounds, is none, and logged)
void xrEyeCalFromSettings(XrCtx* ctx, const char* text);
// Whether a run is up (the cog's panel shows its label, the dot is drawn on the picture, the pointer
// presses nothing), and the dot's number in it (1 to EYECAL_DOTS, 0 with none up)
int xrEyeCalUp(const XrCtx* ctx);
int xrEyeCalStep(const XrCtx* ctx);
// A run started (the row's Start), or stopped with nothing kept (B, Menu, the panel closed, focus lost)
void xrEyeCalStart(XrCtx* ctx);
void xrEyeCalCancel(XrCtx* ctx, const char* why);
// One frame of a run: gazeOk with the gaze's and the dot's yaw and pitch in the head's frame (degrees).
// At the run's end the fit is put in force and handed back to be stored (out's IN_SETTING, on the
// first frame it is free), or the old one kept and the row says why.
void xrEyeCalFrame(XrCtx* ctx, int64_t now, int gazeOk, float gazeYaw, float gazePitch, float dotYaw,
                   float dotPitch, float* out);
// The result or the reset still to be handed back, on a frame the setting slot is free
void xrEyeCalSave(XrCtx* ctx, float* out);
// The dot shown now: its point on the picture's plane (in the picture's space, a little in front of
// it) and its size across in metres from the head at headPos; 0 with no run up
int xrEyeCalDotPoint(const XrCtx* ctx, Vec3 headPos, int64_t now, Vec3* point, float* size);
// The gaze's orientation (local space, at this frame's head orientation headQ) corrected by the
// calibration in force, in the head's frame; as it is with none
XrQuaternionf xrEyeCalCorrect(const XrCtx* ctx, XrQuaternionf headQ, XrQuaternionf gazeQ);
// A direction in the head's frame (head orientation headQ) as yaw and pitch, degrees
void xrEyeCalHeadAngles(XrQuaternionf headQ, Vec3 dir, float* yaw, float* pitch);

// ---- clicks for the head and eye pointer (xr_auxbutton.c, lane a11y-2) -------------------------
// Once a frame before the input pass: the headset's side button (found, grabbed from SteamVR while
// on, focused and streaming with the head or the eyes pointing; given back otherwise and for 15 s
// after a 3 s hold), its gestures, and this frame's mouse buttons from them (xrAssistFrame)
void xrAuxButtonFrame(XrCtx* ctx, int64_t now, int focused, int streaming);
// Gives the button back now (the session ending)
void xrAuxButtonRelease(XrCtx* ctx, const char* why);
// Looks for the button's device and says in auxState what was found (the tab greys its row)
void xrAuxButtonLook(XrCtx* ctx);
// An action (ASSIST_*) at the dot, from the button or the radial menu; xrAssistFrame works out
// the frame's buttons from what is playing (the input pass reads assistButtons, assistPress)
void xrAssistAction(XrCtx* ctx, int action, int64_t now);
// Native (lane radial-dwell): the same, said where it goes: ui 1 our menus (a double or right click
// there is one press), 0 the picture
void xrAssistActionAt(XrCtx* ctx, int action, int64_t now, int ui);
void xrAssistFrame(XrCtx* ctx, int64_t now);

// ---- the dwell click's radial menu (xr_dwellmenu.c, lane radial-dwell) ---------------------------
// One frame of the head or eye pointer's dwell, from the input pass's updateDwell: valid and aimed
// as radialStep takes them (xr/core/xr_radial.h), x, y the pointer's direction in degrees as the
// dwell has always had it (yaw to the left, pitch up), onPicture the dot is on the picture, u, v
// where on it, at that point in the space. Plays the menu's choices itself (through
// xrAssistActionAt, on the picture) and lets a drag it holds go on the next dwell; returns
// DWELL_CLICK only for a plain click, which the caller plays as it always has.
int xrDwellMenuStep(XrCtx* ctx, int valid, int aimed, float x, float y, int64_t now, int onPicture, float u,
                    float v, XrVector3f at);
// Forgets the dwell's menu, its circle and its fade, and lets go a drag it holds (the pointer
// unwatched or changed, the dwell off)
void xrDwellMenuReset(XrCtx* ctx);
// Where the host's cursor is held (the dwell's start, while the menu is up and while its click
// plays): 1 and *u, *v, or 0 to leave them
int xrDwellMenuHostPoint(const XrCtx* ctx, int64_t now, float* u, float* v);
// The held point to the host when the dot is off the picture (the menu may take it there)
void xrDwellMenuSendHeld(XrCtx* ctx, int hand, int64_t now, float* out);
// Once a frame before the input pass: a drag the menu holds is let go when the pointing stops
void xrDwellMenuWatch(XrCtx* ctx, int64_t now, int focused, int streaming);
// What the pointer's layers show for it: the dot's quad (a frame of the circle, the hollow dot of a
// held drag: rect w 0 for the plain dot) at dotSide times the dot's side, and a quad at the dwell's
// start (the menu, menuHalfDeg round it as seen from the head, or a drag's mark, markSide times the
// dot's side). Returns 1 when any of it is up, so the dot shows with the Dot switch off too.
typedef struct {
    UiRectPx dot;
    float dotSide;
    UiRectPx mark;
    XrVector3f markAt;
    float menuHalfDeg;
    float markSide;
} XrDwellArt;
int xrDwellMenuArt(const XrCtx* ctx, XrDwellArt* art);
// The frames' places in the atlas (ATLAS_DWELL_*), and their art, drawn once with the rest of the
// code drawn art (xrDrawCodeArt)
UiRectPx xrDwellRingRect(int frame);
UiRectPx xrDwellHollowRect(int frame);
UiRectPx xrDwellMenuRect(int frame);
void xrDrawDwellArt(uint8_t* atlas);
// The OpenXR button of assist_click_path: its action made before the bindings are suggested,
// added to a profile's first suggestion where the profile is the app's own (returns the new count),
// suggested on its own where it is not, and read after each sync
void xrAssistClickCreate(XrCtx* ctx);
uint32_t xrAssistClickBind(XrCtx* ctx, const char* profile, XrActionSuggestedBinding* b, uint32_t n, uint32_t cap);
void xrAssistClickSuggestAlone(XrCtx* ctx);
void xrAssistClickRead(XrCtx* ctx, int64_t now);
// Once a frame from the input pass, after the gaze is read: notes the first tracked gaze pose of the
// session (the eye line says available from then) and logs, once a session, that it came, or after
// 10 s focused without one, the action's state and the pose's flags
void xrGazeWatch(XrCtx* ctx, int64_t nowNs, int focused, int actionActive);

// ---- the environments (xr_prefs.c) ----------------------------------------
// The picker's cell for a stored environment id (ENV_ID_*), and the
// environment key's value for a cell (1 passthrough, 2 void, 3..5 the rooms)
int xrCellForEnvironment(int env);
int xrEnvironmentSetting(int cell);

// ---- settings <-> context (xr_prefs.c) ---------------------------------------
// The headset UI's language ([ui] language) and the keyboard map's letters, once per process: the first call decides.
// xrApplySettings calls it; the flat window does too, since a stream that starts there hasn't run that yet
void xrLanguageStart(const Settings* s);
// The context's state as config.ini holds it (the Settings the panels draw
// from). Only fields the context owns are written; the rest are left.
void xrSettingsFromCtx(XrCtx* ctx, Settings* s);
// The context's state from config.ini, before the first frame: everything the
// JNI setters and nativeInit's arguments carried upstream
void xrApplySettings(XrCtx* ctx, const Settings* s);
// A setting the input pass handed back (IN_SETTING, IN_SETTING_VALUE) written
// into s, which the caller saves. Returns 1 if s changed.
int xrStoreSetting(XrCtx* ctx, Settings* s, int setting, int value);
// The screen placement (IN_POSE) into s's [screen] keys and back
void xrPoseToSettings(const float* pose, float curve, Settings* s);
void xrPoseFromSettings(const Settings* s, float* pose);
// The distance and width the Screen tab's reset goes back to (upstream: the
// 2D settings' sliders; native: config.ini's defaults)
void xrDefaultPlacement(float* distance, float* width, float* curvature);

// ---- the first-run card and the pad card (xr_padcard.c) -------------------------
// First_run_shown and pad_card from config.ini, before the first frame
void xrCardsApplySettings(XrCtx* ctx, const Settings* s);
// Once a frame, after the input pass and before the panels and layers: steps the first-run
// card's life and reads the pad in use. Returns 1 once, the frame the first-run card comes up:
// the caller writes first_run_shown = true into config.ini.
int xrCardsFrame(XrCtx* ctx, int64_t now);
// Where each stands: the first-run card in front of the picture's middle, the pad card in the lap
// (PADCARD_DOWN_M under the eyes and PADCARD_FWD_M ahead along the heading), and their sizes
XrPosef firstRunPose(XrCtx* ctx, float* outWidth, float* outHeight);
XrPosef padCardPose(XrCtx* ctx, float* outWidth, float* outHeight);

// ---- the launcher list (xr_panels.c) ------------------------------------------
// A point on the picture (u, v from its top left) on the list standing in its
// place: the list's own uv, 0 when off the list
int launcherListUv(XrCtx* ctx, float u, float v, float* lu, float* lv);
// The list's hit under a point of the list (its last drawing's hits), or -1
int xrPanelsLauncherHit(XrCtx* ctx, float lu, float lv);

// ---- the UI atlas (xr_assets.c) ---------------------------------------------------
// Slots past lane U's panels (UiPanelId), in free corners of the same atlas
enum {
    ATLAS_BEAM = UI_PANEL_COUNT,
    ATLAS_DOT,
    ATLAS_OUTLINE,
    ATLAS_CORNER,
    ATLAS_HANDLE,
    ATLAS_OVERLAY,
    ATLAS_BEAM_FAINT,
    ATLAS_SPLASH,
    // Native (lane radial-dwell): the dwell's circle round the dot (DWELL_ART_PX frames: the sweep,
    // its fades, the hollow dot and a drag's mark), the sweep round a hollow dot, and the radial
    // menu's frames (DWELL_MENU_PX) over three free corners (xr_dwellmenu.c xrDwellMenuRect)
    ATLAS_DWELL_RING,
    ATLAS_DWELL_HOLLOW,
    ATLAS_DWELL_MENU_A,
    ATLAS_DWELL_MENU_B,
    ATLAS_DWELL_MENU_C,
    // Native (lane stats-view): the frame graph of the Graphs stats, a strip INSIDE the overlay's slot, so it
    // is redrawn and uploaded on its own and the one quad shows both. After the overlay in this list: landing
    // together, the strip goes over it.
    ATLAS_STATS_STRIP,
    ATLAS_SLOTS
};
#define DWELL_ART_PX 64
#define DWELL_MENU_PX 160
// Native: 416 x 400, the whole free corner under the clock strip (x 1632..2048,
// y 1840..2240), so the longest stats line wraps rather than being cut off
#define ATLAS_OVERLAY_W 416
#define ATLAS_OVERLAY_H 400
// Native: the resting beam shown over the bar with the ray off, a short strip
// of the beam's art at a third of its strength, stretched along the beam
// (x 1280..1344, y 2496..2536, under the beam's own slot)
#define ATLAS_BEAM_FAINT_H 40
// Native (lane wave6-splash): the logo and its line (xr_splash.c), in the free
// corner right of the keyboard (x 1408..2048, y 3072..3432)
#define ATLAS_SPLASH_W 640
#define ATLAS_SPLASH_H 360
#define BEAM_FAINT_LEVEL 0.30f
UiRectPx xrAtlasRect(int slot);
// The CPU copy the panels draw into (RGBA8 premultiplied, UI_ATLAS_W wide)
uint8_t* xrAtlasPixels(XrCtx* ctx);
// A slot was redrawn: its pixels are copied into the staging buffer and go up
// into each swapchain image as that is next used. Frame loop only, after the
// last frame's fence (the staging buffer is the copies' source)
void xrAtlasTouch(XrCtx* ctx, int slot);
// Native (1.3.4): the wait xrAtlasTouch makes (the GPU's last copy out of the staging buffer, which with
// two frames in flight may still be running; with one it is over), on its own. Frame loop only.
void xrAtlasWaitCopies(XrCtx* ctx);
// Native (lane stats-view): whether the GPU may still be reading a copy, so a touch now would wait for it
int xrAtlasCopying(XrCtx* ctx);
XrSwapchain xrAtlasSwapchain(XrCtx* ctx);
// Created with the session (format R8G8B8A8_SRGB, upstream's SRGB8_ALPHA8:
// the panels' bytes go in as they are and the compositor decodes them)
int xrAtlasCreate(XrCtx* ctx);
void xrAtlasDestroy(XrCtx* ctx);
// Records the copies of every slot changed since the image about to be shown
// last had them, in a command buffer the caller submits before the release.
// Acquires, waits and fills *acquired; returns 0 when nothing is due (no
// acquire), 1 when the caller must submit and then release, -1 on failure.
int xrAtlasRecord(XrCtx* ctx, VkCommandBuffer cmd, int* acquired);
void xrAtlasRelease(XrCtx* ctx);
// The art drawn in code (xr_assets.c buildHandleArt and uploadPointerArt):
// the beam, the dot, the hover ring, the corner bracket and the move pill
void xrDrawCodeArt(uint8_t* atlas);
// Headless use (the snapshot tool, tests): an atlas in plain memory
int xrAtlasCreateCpu(XrCtx* ctx);

// ---- the panel art (xr_panels.c) ---------------------------------------------------
typedef struct XrLauncherView {
    int mode;                  // LAUNCHER_PCS / LAUNCHER_APPS
    const UiPcItem* pcs;
    int pcCount;
    const char* pcName;
    const UiAppItem* apps;
    int appCount;
    int page;
    int loading, failed;
} XrLauncherView;
// Builds what each panel shows from the context and the live settings, and
// redraws into the atlas the ones whose inputs changed since their last drawing
// (native: in worker mode, lands the worker's finished drawings and hands it
// the new ones; frame loop only, after the frame's fence)
void xrPanelsUpdate(XrCtx* ctx, const Settings* live, const XrLauncherView* launcher,
                    const char* statsText, const char* clockText, int64_t now);
int xrPanelsCreate(XrCtx* ctx);
void xrPanelsDestroy(XrCtx* ctx);
// The hit regions of the launcher list's last drawing
const UiHits* xrPanelsLauncherHits(XrCtx* ctx);
// The view the cog panel was last drawn from (tests)
const UiView* xrPanelsLastView(XrCtx* ctx);

// Panel drawings since the last call and their average cost (the stats line)
void xrPanelsStats(XrCtx* ctx, int* draws, double* ms);
// Native: the longest wait, since the last call, from a panel's change to its
// drawing landing in the atlas (worker mode; 0 when drawn inline)
double xrPanelsWorstWaitMs(XrCtx* ctx);
// Native: draw the panels on a worker thread from now on (swapchain atlas:
// the session). Without it every drawing happens inside xrPanelsUpdate.
int xrPanelsSetAsync(XrCtx* ctx);
// Native: wait for the worker's drawings and land them (tests)
void xrPanelsFlush(XrCtx* ctx);
// The report form, the toast's words and the app's own notices
void xrPanelsReportKey(XrCtx* ctx, int code);
void xrPanelsReportEvent(XrCtx* ctx, int event, const char* reportDir);
void xrPanelsToast(XrCtx* ctx, int kind, int arg);
// Native (lane wave6-splash): the splash's art (xr_splash.c) drawn into ATLAS_SPLASH: the words, a key that names
// them, the fade step (1..SPLASH_STEPS) and the alpha (0..255) it is drawn at
void xrPanelsSplash(XrCtx* ctx, const char* line, unsigned key, int step, int alpha);
void xrPanelsNotice(XrCtx* ctx, const char* text);
// Native (lane wave3-hud): the same with a quieter second line (a path is cut from the middle)
void xrPanelsNoticeMore(XrCtx* ctx, const char* text, const char* more);
// Native (1.3.3 final): the same, staying up showNs (the heat warnings)
void xrPanelsNoticeLong(XrCtx* ctx, const char* text, const char* more, int64_t showNs);
// Native (lane wave3-hud): the finished Save and zip run, if one ended, said on the toast and in the log (frame loop)
void xrPanelsReportPoll(XrCtx* ctx);

// ---- compositor timing (xr_metrics.c, XR_META_performance_metrics)
void xrMetricsProbe(XrCtx* ctx);   // after the instance: the entry points; clears metricsSupported if missing
void xrMetricsStart(XrCtx* ctx);   // once the session runs: lists the counters and switches them on
void xrMetricsStop(XrCtx* ctx);
int xrMetricsSample(XrCtx* ctx, MlxrCompositorMetrics* out);   // 1 when the runtime gave a reading

// ---- the layers (xr_layers.c) ---------------------------------------------------------
// Everything a frame carries, assembled in draw order (upstream's
// nativeEndFrame without the video draw, which the host does first)
typedef struct XrFrameIn {
    float distance, quadWidth, curvature;   // the preferences' placement
    int headLocked;
    int eyeSwap;
    int passthrough;
    // The curved picture's projection layer, when the host drew one
    const XrCompositionLayerProjection* curved;
    // M5: the supersampled picture's swapchain and size, standing in for the
    // picture's own, when the host drew one
    XrSwapchain picture;
    int pictureW, pictureH;
} XrFrameIn;
#define XR_FRAME_MAX_LAYERS 24
typedef struct XrFrameOut {
    const XrCompositionLayerBaseHeader* order[XR_FRAME_MAX_LAYERS];
    uint32_t count;
    XrEnvironmentBlendMode blend;
} XrFrameOut;
// Fills out with the frame's layers; the storage lives in ctx until the next
// call. Steps the fades, the placement and the toast as upstream did.
void xrBuildLayers(XrCtx* ctx, const XrFrameIn* in, XrFrameOut* out);
// Native (lane hover-line): the last step before xrEndFrame, after xrSplashLayers: a quad that takes over
// another's place among the frame's quads goes in small until SteamVR can no longer mix the two
// (xr_settle.h). May add a few of the last frame's quads, small, within the layer limit.
void xrSettleLayers(XrCtx* ctx, XrFrameOut* out);
// Native (issue #5): the A/B switch xrBuildLayers reads (MLXR_HOLD_PLACES), said once at the start; and the layers
// handed over since the last call
void xrLayerSwitchesSay(void);
void xrLayerStatsLine(char* buf, int len);
// The pose and size the picture goes up at this frame (after updatePlacement)
void xrPictureView(XrCtx* ctx, XrPosef* pose, float* width, float* height, XrSpace* space);


// The curved picture as mlxr_pass_panel draws it (xr_layers.c): its size and
// bend (radius 0 when flat), and one eye's mvp (GL conventions, model = the
// picture's pose)
void xrCurveShape(XrCtx* ctx, float* width, float* height, float* radius);
// Whether the picture is curved (outside a room) this frame
int xrPictureCurved(XrCtx* ctx);
// Whether the picture goes up through the app's own projection layer (the
// curved picture's path): curved, or with the 3D on flat too, since SteamVR
// shows no quad layer seen by one eye only (XR_EYE_VISIBILITY_LEFT/RIGHT)
int xrPictureProjected(XrCtx* ctx);
// Native (lane detect-160), xr_fit.c: ctx->fit for the screen as it is, seen from an eye's view in the picture's own
// space (xrPictureView), and its line for the Full stats or, with advice, the Graphs ("" with nothing to say)
void xrFitLook(XrCtx* ctx, const struct Settings* s, const XrView* view);
void xrFitText(const XrCtx* ctx, int advice, char* buf, size_t cap);
// Whether the picture's swapchain is one picture wide with a stereo mode too: the 3D has images of its own
int xrChainWhole(const XrCtx* ctx);
void xrCurveMvp(XrFovf fov, XrPosef eye, XrPosef surface, float* mvp);
// Native (lane eye-swapchains): one view of a projection layer showing the
// whole eyeW x eyeH image of that eye's own swapchain
void xrProjectionEye(XrCompositionLayerProjectionView* out, const XrView* view, XrSwapchain chain, int eyeW,
                     int eyeH);
// Native (lane eye-swapchains): 1 when the layer's two views name two
// different swapchains and neither eye's rect reaches past SteamVR's 3458
// (STEAMVR_TEXTURE_MAX), which it would downsample every frame
int xrProjectionEyesOwn(const XrCompositionLayerProjection* layer);

// ---- for the tests (xr_input.c) ----------------------------------------------
// What one ray in the local space lands on through the frame's hover pass
// (HOVER_*), and where on the plane that claimed it
int xrHoverAt(XrCtx* ctx, XrPosef aim, float* outU, float* outV, int* outCorner);
// One frame of the right hand's grab: trigger and grip 0 or 1, the thumbstick's
// tilt north positive; returns what the ray was over
int xrGrabStepAt(XrCtx* ctx, XrPosef aim, int trigger, int grip, float stickY);
// Native (lane grab-pull): the same with the whole thumbstick, x east positive
int xrGrabStepStick(XrCtx* ctx, XrPosef aim, int trigger, int grip, XrVector2f stick);
// Native (owner's request): and the left hand's stick too (the other hand's,
// which turns and tips what the right one holds)
int xrGrabStepSticks(XrCtx* ctx, XrPosef aim, int trigger, int grip, XrVector2f left,
                     XrVector2f stick);
// Native (owner's request): the sticks as the bindings, the scroll and the pad
// see them (seen), at rest while something is held and after until each is let
// back to the middle (raw); updatePad's, here for the tests
void xrGrabKeepSticks(XrCtx* ctx, const PadHand* raw, PadHand* seen);
// Native (lane ray-glitch): the pointer's part of one input frame at now
// (nanoseconds): the head and the sources read through the seams on the
// context (locateSpace, poseActive, readFloat, readBool, readVec2 and
// pfnLocateHandJoints), the controllers' clocks, the pick of the source that
// points and of the hand whose ray is drawn. What it made of them is left in
// ctx->rayRow, as the recorder writes it (tests/m4/test_replay.c).
void xrPointerStep(XrCtx* ctx, int64_t now, int headLocked);
// Native (lane a11y-tab), for the tests: the same, then the settings panel's part when it is open
// (hover, presses, a dwell's click on it), with what the frame hands back in out
void xrPointerPanelStep(XrCtx* ctx, int64_t now, int headLocked, float* out);
// Native (lane laser-mouse), for the tests: the whole pointer frame as xrUpdateInput has it once the
// controllers are read (the panels, the bindings, the grab, the point, the buttons and the beam)
void xrPointerFrameStep(XrCtx* ctx, int64_t now, int headLocked, float* out);
// Native (lane steam-controller): the Steam Controller's part of an input frame (xr_steam.h), which
// xrUpdateInput runs once the actions are synced; and the tests, ahead of the pad's pass below
void xrSteamInput(XrCtx* ctx, int64_t now, int allowed);
void xrPadStep(XrCtx* ctx);
// Native (lane wave2-lightgun-gyro): for the tests, the buttons part of a pointer frame: the host
// buttons the controllers ask for (VR_BUTTON_ bits, as the bindings leave them), what the ray is over
// (HOVER_*) and whether that is the picture. Returns the buttons that go to the host, which are
// also left in ctx->buttonsDown; a recoil pulse bumps ctx->recoilPulses.
int xrButtonsFrame(XrCtx* ctx, int wanted, int hover, int hit);
// Native (lane wave2-lightgun-gyro): the gamepad's gyro for this frame, as the input pass runs it
// after the pad has gone to the host: plugged says the pad is on the host, live that it is being
// read (no panel up). The sources go through the seams on the context (locateSpace, readBool).
void xrPadGyroFrame(XrCtx* ctx, int plugged, int live, int64_t now);
// Native (lane wave4-headinput, PLAN 4.4): head-look's setting and pixels a degree (held to head aim's
// lane), handed down before the first frame
void xrSetHeadLook(XrCtx* ctx, int on, int pxDeg);
// Native (lane wave4-headinput), for the tests: the head's part of an input frame (head aim and
// head-look), as xrUpdateInput runs it ahead of everything else: IN_HEAD_AIM, IN_MOUSE_DX and DY
// into out. The head goes through the seam on the context (locateSpace).
void xrHeadMouseFrame(XrCtx* ctx, int headLocked, float* out);
// Native (lane wave4-headinput, PLAN 4.5): the opentrack setting, where to ("" or NULL: the PC of the
// current stream) and the UDP port (held to 1..65535)
void xrSetOpentrack(XrCtx* ctx, int on, const char* host, int port);
// Native (lane wave4-headinput, PLAN 4.5): one frame of the opentrack sender, as xrUpdateInput runs
// it every frame: while on and streaming, the head pose in the local space (through the locateSpace
// seam) goes out as opentrack's packet; it never blocks. Public for the tests.
void xrOpentrackFrame(XrCtx* ctx);
// Native (lane wave4-headinput, PLAN 6.5): what points (POINTER_SOURCE_, out of range is the
// controllers) and head Point mode's dwell click time (0 off, else held to 400..2000 ms)
void xrSetPointerSource(XrCtx* ctx, int source, int dwellMs);
// Native (lane wave4-headinput): the eyes this frame: -1 no eye gaze, 0 not usable, 1 usable
// (XR_EXT_eye_gaze_interaction's location flags; one combined pose, no per-eye openness)
int xrGazeValid(const XrCtx* ctx);
// Native (lane headinput-finish, PLAN 4b.10): [vr] mouse_mode, MOUSE_MODE_ABSOLUTE (the cursor goes
// where the ray lands) or MOUSE_MODE_RELATIVE (the ray's movement goes as mouse motion); out of range
// is absolute
void xrSetMouseMode(XrCtx* ctx, int mode);
// Native (lane onehand-160): [vr] point_hand, POINT_HAND_ (xr_onehand.h); out of range is either
void xrSetPointHand(XrCtx* ctx, int setting);
// Native (1.6.0): [vr] mouse_speed, percent of what MOUSE_MODE_RELATIVE sends (MOUSE_SPEED_MIN..MAX)
void xrSetMouseSpeed(XrCtx* ctx, int percent);
// Native (1.6.0): [vr] gyro_mouse (GYRO_MOUSE_) and gyro_mouse_speed. While it is on pad_gyro is off
void xrSetGyroMouse(XrCtx* ctx, int mode, int speed);
// Native (lane motionaim-160): [vr] motion_aim and motion_aim_speed (percent). Turned on it is the mode
// at once, turned off the pointer is. xrMotionAimSet is the mode alone, for the session; 0 for no change.
void xrSetMotionAim(XrCtx* ctx, int setting, int speed);
// Native (lane ft-aim): [vr] motion_aim_hand (MOTION_AIM_HAND_), the controller that aims
void xrSetMotionAimHand(XrCtx* ctx, int hand);
// Native (lane ft-aim): [vr] motion_aim_vertical and motion_aim_accel (percent), motion_aim_deadzone (degrees a second)
void xrSetMotionAimTune(XrCtx* ctx, int vertical, int accel, int deadzone);
int xrMotionAimSet(XrCtx* ctx, int on, const char* from);
// Native (1.6.0): [vr] pad_deadzone_*, pad_trigger_*, pad_curve_* and pad_rumble_*, from the next frame
void xrSetPadTune(XrCtx* ctx, const PadTune* tune);
// The ray's smoothed point on the picture (u, v across it) from hand to the host's slots in out, as
// the input pass hands it on: IN_HIT, IN_U and IN_V, or added to IN_MOUSE_DX and DY under head aim,
// head-look or mouse_mode relative (xr_headaim.h pointerAsMotion). Public for the tests.
void xrPointerToHost(XrCtx* ctx, int hand, float u, float v, float* out);

// ---- Native (lane wave2-bind-wire): bindings.ini (xr_input.c) -------------
// Reads bindings.ini (path NULL: xrBindDefaultPath, which is written with the
// defaults the first time), logs its errors as warnings and what it changes
// in one line, says "bindings.ini: N errors, see log" on the toast when it
// has any, and makes the tables. Returns the number of errors.
int xrBindLoad(XrCtx* ctx, const char* path);
// The host app the stream shows (its name as the app list has it, "" none),
// whose [app "Name"] lines go over the modes'
void xrBindSetApp(XrCtx* ctx, const char* app);
// After the last frame: everything the bindings hold let go, the keys' ups in ctx->bindKeys
void xrBindLetGoAll(XrCtx* ctx);
// For the tests: the bindings' part of a frame as xrUpdateInput runs it, off
// ctx->padSeen, the triggers (triggerDown, triggerSwallowed) and the mode,
// with the ray on the picture. In gamepad mode *pad comes in as padMapGrips
// made it and goes out as the bindings leave it.
void xrBindFrame(XrCtx* ctx, int64_t now, float dt, PadState* pad, float* out);
// The in-world keyboard shown or hidden, as the bar's button does (app:keyboard,
// and a physical pad's Y in mouse mode); from names who asked, for the log
void xrKeyboardToggle(XrCtx* ctx, const char* from);

// ---- the bitrate a stream starts with (xr_prefs.c) --------------------------
// Native (lane wave4b-abr), PLAN 4b.8. The bitrate to start the stream with on the network path in use:
// that path's own setting ([stream] bitrate_wifi, bitrate_adapter, bitrate_wired, bitrate_usb) when it is
// above 0, else launcherKbps. pathKind is mlxr_net_kind_for_address(address of the PC) (backend/netpath.h),
// MLXR_ABR_UNKNOWN (-1) when no path was chosen.
// Native (lane flat-input): the whole decision (xr/core/xr_abr.h mlxr_abr_start): the path's row, else argKbps
// (--bitrate, the flat launcher's Video bitrate), else [stream] bitrate_kbps, else the default for width x height at
// fps; 500 kbps .. 500 Mbps. Logs one line, "stream bitrate: 300000 kbps (300 Mbps) over Wi-Fi, from the flat
// launcher's Video bitrate (--bitrate)"; `why` (may be NULL) gets the "from ..." part for the stream's own start line.
int xrStreamBitrate(const Settings* s, int pathKind, int argKbps, int width, int height, int fps, char* why, size_t whyCap);

// ---- the context's defaults (xr_prefs.c) -----------------------------------
// What upstream's nativeInit set before any setter ran
void xrCtxDefaults(XrCtx* ctx, int videoWidth, int videoHeight, int fps);

#endif
