// Every value the native renderer and the Java side have to agree on: the
// protocol of the per frame input array, the ids of the settings the panel
// reports, and the size and layout of every sheet of art Java draws and this
// side hit tests. The build turns this file into XrShared.java, so a value
// changed here moves both sides together and nothing has to be kept in step
// by hand.
//
// Only plain integer and float constants, and expressions over ones defined
// above them, since that is all the generator reads. No casts, no macros with
// arguments, and nothing that only means something in C.

#ifndef XR_SHARED_H
#define XR_SHARED_H

// Levels of the file log
#define FILE_LOG_OFF 0
#define FILE_LOG_BASIC 1
#define FILE_LOG_VERBOSE 2

// Return codes for waitBeginFrame
#define FRAME_EXIT   -1
#define FRAME_IDLE    0
#define FRAME_RENDER  1

// Where the session stands for the hold a removed headset gets: focused, gone
// to stopping or idle after a first focus, or anything else
#define PRESENCE_OTHER   0
#define PRESENCE_FOCUSED 1
#define PRESENCE_AWAY    2

// Synthetic depth patterns for the stereo test path
#define DEPTH_MODE_OFF   0
#define DEPTH_MODE_FLAT  1
#define DEPTH_MODE_RAMP  2
#define DEPTH_MODE_BLOB  3
// Tints each eye instead of warping, so eye routing can be checked by
// closing one eye rather than by judging depth
#define DEPTH_MODE_EYETEST 4
// Draws a synthetic bar through the warp and reads back where it landed in
// each eye, so the shift direction is measured rather than eyeballed
#define DEPTH_MODE_SHIFTTEST 5
// Real depth from the ZipDepth model, run on ncnn
#define DEPTH_MODE_MODEL 6
// Native (PLAN 4.3): the host renders the stereo pair itself, side by side or
// top and bottom in the one video frame. Each eye is given its half and none
// of the depth passes run.
#define DEPTH_MODE_SBS 7

// Native (PLAN 4.3): where the 3D comes from, the [3d] stereo_source setting
// and the 3D tab's 3D source row in this order: the depth model (or the test
// pattern depth_source names), a side by side frame (left eye in the left
// half), or a top and bottom one (left eye in the top half)
#define STEREO_SOURCE_DEPTH 0
#define STEREO_SOURCE_SBS 1
#define STEREO_SOURCE_TB 2
#define STEREO_SOURCE_COUNT 3
// How far the convergence track moves each eye's half sideways at either
// end, as a fraction of the eye's picture width; the middle is the pair as
// the host drew it
#define SBS_SHIFT_MAX 0.02f

// The depth map is the size of the model input it is made from: 512x288
// for ZipDepth Full and EdgePad, 352x192 for ZipDepth Light. The default is what a size
// out of range falls back to, and the maxima are the largest map any route
// runs at.
#define DEPTH_TEX_SIZE_DEFAULT 256
#define DEPTH_TEX_W_MAX 512
#define DEPTH_TEX_H_MAX 288

// Sets of depth staging a capture travels in: the readback, the model input
// it is turned into and the output the model writes. Two, so one capture can
// be read back and the last map uploaded while the model runs the other.
#define DEPTH_PAIRS 2

// How many depth maps a second the model may make, the setting's range and
// its starting points: 20 is what every third frame of a 60 fps stream gave,
// 12 every sixth of a Gen 1 headset's 72
#define DEPTH_RATE_MIN 5
#define DEPTH_RATE_MAX 45
#define DEPTH_RATE_DEFAULT 20
#define DEPTH_RATE_GEN1 12

// Native (lane wave5-depth, PLAN 5.1): the Edge setting, [3d] edge_sharpness,
// 0..100. 0 is upstream's edges exactly (the upsample's colour match at sigma
// 0.25 and no snap); higher tightens the colour match and snaps the depth to
// the nearer side of a silhouette (depthEdgeParams in xr_depthmap.h)
#define EDGE_SHARPNESS_MIN 0
#define EDGE_SHARPNESS_MAX 100
#define EDGE_SHARPNESS_DEFAULT 0

// Native (lane wave5-depth, PLAN 5.4): [3d] motion_reset, percent of the
// guide's luma a depth texel's colour may change by between two maps before
// its average over time starts again there; 0, the default, never (the
// average as upstream has it)
#define MOTION_RESET_MIN 0
#define MOTION_RESET_MAX 50
#define MOTION_RESET_DEFAULT 0

// Native (lane wave5-depth, PLAN 5.6): upstream's depth scale preference
// (vrDepthScale, percent: the local detail's gain around the overall shape)
// as [3d] depth_scale, and the overall shape's own gain toward the screen
// plane, which upstream fixes at 100, as [3d] depth_global. Both 100, the
// defaults, leave the map as the model made it (the remap is skipped)
#define DEPTH_SCALE_MIN 0
#define DEPTH_SCALE_MAX 200
#define DEPTH_SCALE_DEFAULT 100

// Native (lane wave5-depth, PLAN 5.5): [debug] depth_threads, the depth
// model's threads counting the depth thread itself. 3 on the Frame
// (docs/dev/reports/depth.md, measured on the old LiteRT CPU path): 33.4 maps
// a second unlimited against 27 for 2, about 7 ms less a map (the report's
// summary says up to 10 ms of latency), for another core; at the held 20 a
// second the model took 37 ms against 38. MLXR_DEPTH_THREADS still wins.
#define DEPTH_THREADS_MIN 1
#define DEPTH_THREADS_MAX 4
#define DEPTH_THREADS_DEFAULT 2

// Enough for a dozen lines of stats without being big enough to matter
#define OVERLAY_WIDTH 768
#define OVERLAY_HEIGHT 512

// The sheet the launch splash shows: the logo over the app's name, drawn once
// per number of the logo's wedges open, none to all six, one under the other,
// so ticking the wedges is a different rectangle of the same image rather than
// an upload. The rows sit on nothing. Under the last, clear of it, is a square
// of the ground with its glow, which the quad that covers the view is cut
// from, less an inset all round so filtering never reaches past it, so the
// two fade as one.
#define SPLASH_WEDGES 6
#define SPLASH_ROWS (SPLASH_WEDGES + 1)
#define SPLASH_TEX_W 384
#define SPLASH_ROW_H 256
#define SPLASH_GROUND_PX 256
#define SPLASH_GROUND_INSET 8
#define SPLASH_TEX_H (SPLASH_ROW_H * SPLASH_ROWS + 8 + SPLASH_GROUND_PX)
// Both locked to the head, in metres: the ground wider than any view, and the
// sheet a little in front of it at the size that gives a row 0.3 m
#define SPLASH_GROUND_M 6.0f
#define SPLASH_GROUND_DISTANCE_M 1.5f
#define SPLASH_SHEET_W_M 0.45f
#define SPLASH_SHEET_DISTANCE_M 1.45f

// The toast, a short notice hung off the eyes for a few seconds: one sheet,
// drawn in Java whenever what it says changes. What a notice is about, which
// the native side raises and Java turns into words. The rate's number is its
// Hz, and a message of Java's own is a slot in Java's list of them.
#define TOAST_TEX_W 1024
#define TOAST_TEX_H 160
#define TOAST_RATE 0
#define TOAST_HANDS_LOCKED 1
#define TOAST_HANDS_UNLOCKED 2
#define TOAST_3D_OFF 3
#define TOAST_3D_ON 4
#define TOAST_TEXT 5
#define TOAST_TEXT_SLOTS 4
#define TOAST_HEAD_AIM_OFF 6
#define TOAST_HEAD_AIM_ON 7
#define TOAST_GAMEPAD_MODE 8
#define TOAST_POINTER_MODE 9
// Native (1.3.4): Foveated rendering changed on the Picture tab mid-stream; arg 1 adds the line that
// it applies from the next stream (the choice differs from what this stream started with)
#define TOAST_FOVEATED_OFF 10
#define TOAST_FOVEATED_ON 11
#define TOAST_MOTION_AIM 12   // native (lane motionaim-160)
// Native: which notices the toast says (config.ini notices). All is every one;
// Important leaves out the ones that only report something that already
// happened (the display rate, the 3D going on or off) and keeps mode changes
// and messages (errors and warnings); Off says nothing.
#define NOTICES_ALL 0
#define NOTICES_IMPORTANT 1
#define NOTICES_OFF 2
// Native (lane wave2-bind-wire): the thumbstick's wheel speed (config.ini
// scroll_speed), percent of the 7.5 notches a second it always scrolled at
#define SCROLL_SPEED_MIN 25
#define SCROLL_SPEED_MAX 400
#define SCROLL_SPEED_DEFAULT 100
// Native (lane wave2-bind-wire): how much the cursor is held still around a
// click (config.ini click_steadiness, the Controls tab's Click steadiness row).
// Off sends the aim as it is; Normal is what every session had: the press
// sent where the aim was before the pull jolted it, and the double-click wait
// (24 px, 500 ms); Steady adds the click hold (8 px), the cursor kept still
// from the first touch of the trigger. The MLXR_ variables still override
// each part.
#define CLICK_STEADY_OFF 0
#define CLICK_STEADY_NORMAL 1
#define CLICK_STEADY_STEADY 2

// Slots in the float array handed back to Java each frame
#define IN_HIT      0
#define IN_U        1
#define IN_V        2
#define IN_BUTTONS  3
// Native (lane wave2-bind-wire): the host wheel this frame in 120ths of a
// notch (it was whole notches), up positive; IN_HSCROLL is the sideways one
#define IN_SCROLL   4
#define IN_POINTER  5
#define IN_POSE_DIRTY 6
// Which setting the panel just changed, or -1. Zero is a real id, so this one
// has to be said explicitly rather than left at the memset.
#define IN_SETTING  7
// x y z, then the orientation quaternion, then width, cylinder radius and the
// curvature the panel asked for, POSE_VALUES in all
#define IN_POSE     8
#define POSE_VALUES 10
// The cell just chosen in the environment grid, or -1
#define IN_PICKER_PICK 18
#define IN_SETTING_VALUE 19
// The key the in world keyboard just typed, or -1. Unicode with the shift
// already applied, plus the four control codes below 32.
#define IN_KEY      20
// Set to EXIT_SLOT_QUIT the frame the exit prompt's Exit (Quit app) is pressed,
// or to EXIT_SLOT_DISCONNECT for native's Disconnect (leave, the app keeps
// running on the PC). Nothing else is meaningful here, so a zeroed slot says
// nothing happened.
#define IN_EXIT     21
#define EXIT_SLOT_QUIT 1
#define EXIT_SLOT_DISCONNECT 2
// Native (lane flatvr-140): the prompt's Switch to Flat (the stream goes on in the flat window)
#define EXIT_SLOT_FLAT 3
// How far the head has turned from the screen, radians, positive to the left.
// 0 with the screen locked to the head. The virtual surround turns its
// speakers by it. Written every frame, carried over when the head is lost.
#define IN_HEAD_YAW 22
// Which room a room's own setting belongs to, as the picker cell showing it,
// or -1 with no room up. Every frame, since each room keeps its own values.
#define IN_SETTING_ROOM 23
// What is said beside the tracks of the Room, Picture, Screen or Controls tab.
// First which of them it is for, one of the READOUT_ values, or -1 while none
// is up, then a value for each (cogReadouts).
#define IN_READOUT  24
#define READOUT_VALUES 6
#define READOUT_ROOM 0
#define READOUT_PICTURE 1
#define READOUT_SCREEN 2
#define READOUT_CONTROLS 3
// 1 while the 3D is on, and 0 once the bar or the 3D tab has switched it off
// for the rest of the session, or in a session started without it. Every
// frame, since it says whether the model is to be fed.
#define IN_STEREO   (IN_READOUT + READOUT_VALUES)
// A notice for the toast to say, the frame it goes up: one of the TOAST_
// kinds, or -1 for none, and its number
#define IN_TOAST    (IN_STEREO + 1)
#define IN_TOAST_ARG (IN_TOAST + 1)
// 1 on the frame a press landed on a panel's cell, button, key or track, so
// Java can tick
#define IN_CLICK    (IN_TOAST_ARG + 1)
// The cell in force on each of the option rows, in COG_OPTION_ order, or -1
// for a row the tab showing does not have, or one greyed where it can do
// nothing. Every frame. As many as COG_OPTION_COUNT below, which the native
// side checks when it builds.
#define IN_MARKS    (IN_CLICK + 1)
#define MARK_VALUES 37
// 1 while the settings panel is up, fading out included, so Java keeps the
// clock line over it up to the minute
#define IN_COG_OPEN (IN_MARKS + MARK_VALUES)
// The keyboard's modifiers, KB_MOD_ bits: those held down with this frame's
// key, then those lit on the keyboard now, every frame, which Java holds down
// on the host for as long as they stay lit. Last the sheet showing, or -1
// with the keyboard put away, which Java redraws when the lit ones change.
#define IN_KEY_MODS (IN_COG_OPEN + 1)
#define IN_KB_MODS  (IN_KEY_MODS + 1)
#define IN_KB_SHEET (IN_KB_MODS + 1)
// The report sheet: what a press on it did this frame, one of the REPORT_
// zones or REPORT_OPENED, or -1, and every frame the zone under the ray, or
// -1 while the sheet is down. While it is up the keyboard types into it
// rather than to the host.
#define IN_REPORT   (IN_KB_SHEET + 1)
#define IN_REPORT_ZONE (IN_REPORT + 1)
// 1 while head aim is on and can act: switched on, with the screen locked to
// the head and no room up. Every frame. Paused for a panel it still reads 1,
// since the controller's pointer stays relative.
#define IN_HEAD_AIM (IN_REPORT_ZONE + 1)
// Whole pixels to move the host's mouse by this frame, right and down
// positive: the head's turn while head aim is on, plus the controller's
// pointer nudging it, since in that mode the ray moves the cursor by how far
// its point moved rather than to it. 0 and 0 for none.
#define IN_MOUSE_DX (IN_HEAD_AIM + 1)
#define IN_MOUSE_DY (IN_MOUSE_DX + 1)
// Gamepad mode's pad: 1 while it is plugged in on the host, which is gamepad
// mode with a controller in either hand, else 0. Then what it reads, every
// frame: PAD_ bits, each trigger 0 to 255 and each stick -32766 to 32766,
// right and up positive, all at rest while a panel is up or the session is
// not focused.
#define IN_PAD      (IN_MOUSE_DY + 1)
#define IN_PAD_BUTTONS (IN_PAD + 1)
#define IN_PAD_LT   (IN_PAD_BUTTONS + 1)
#define IN_PAD_RT   (IN_PAD_LT + 1)
#define IN_PAD_LX   (IN_PAD_RT + 1)
#define IN_PAD_LY   (IN_PAD_LX + 1)
#define IN_PAD_RX   (IN_PAD_LY + 1)
#define IN_PAD_RY   (IN_PAD_RX + 1)
// Set to 1 the frame the hand lock hint is put away with "Don't show this
// again", which Java stores so later sessions skip it. 0 otherwise.
#define IN_HINT     (IN_PAD_RY + 1)
#define IN_HSCROLL  (IN_HINT + 1)
#define IN_SLOTS    (IN_HSCROLL + 1)

// Gamepad mode's buttons, in the bits Moonlight's controller packet carries
// them in, which are ControllerPacket's flags: the four face buttons, the
// bumpers, the stick clicks and Start, which is everything two controllers
// have for an app. Touch-style controllers have no Back, guide button or
// d-pad; the Steam Frame's controllers do, so those bits are here for them.
#define PAD_UP      0x0001
#define PAD_DOWN    0x0002
#define PAD_LEFT    0x0004
#define PAD_RIGHT   0x0008
#define PAD_START   0x0010
#define PAD_BACK    0x0020
#define PAD_LS_CLICK 0x0040
#define PAD_RS_CLICK 0x0080
#define PAD_LB      0x0100
#define PAD_RB      0x0200
#define PAD_A       0x1000
#define PAD_B       0x2000
#define PAD_X       0x4000
#define PAD_Y       0x8000
// The Xbox (guide) button: not on either controller, so it is only ever made by
// the View and Menu chord (xr_gamepad's PadGuide) and is not in PAD_BUTTONS
#define PAD_GUIDE   0x0400
#define PAD_BUTTONS (PAD_UP + PAD_DOWN + PAD_LEFT + PAD_RIGHT + PAD_BACK + PAD_START + PAD_LS_CLICK + PAD_RS_CLICK + PAD_LB + PAD_RB + PAD_A + PAD_B + PAD_X + PAD_Y)

// The shortcut on the controllers that switches between the pointer and the
// pad, in the order the 2D setting lists them: the left menu button held with
// the left grip, both stick clicks, or both triggers with both grips
#define PAD_SHORTCUT_MENU_GRIP 0
#define PAD_SHORTCUT_STICKS 1
#define PAD_SHORTCUT_TRIGGERS_GRIPS 2

// How the host's two rumble motors reach the two controllers, in the order the
// rumble_mix setting lists them: both controllers get the stronger motor, or
// the low frequency motor drives the left and the high the right (as a real
// pad has them). Either way each trigger motor adds to its own side.
#define PAD_RUMBLE_MIX_BOTH 0
#define PAD_RUMBLE_MIX_SPLIT 1
// The scale on every level the host asks for, whole percent
#define PAD_RUMBLE_INTENSITY_DEFAULT 100

// What the grips are in gamepad mode, in the order the pad_grip setting lists
// them: the bumpers (as ever), nothing, or the stick clicks
#define PAD_GRIP_BUMPERS 0
#define PAD_GRIP_NONE 1
#define PAD_GRIP_STICK_CLICKS 2

// Which controller model is drawn, in the order the controller_model setting lists them. 1 is
// what an old file's "true" meant, so those files keep the Frame's controllers: none, the Steam
// Frame's own (converted at install), the bundled pistol, or the user's own files in the config
// folder's models/ (docs/CUSTOM_MODELS.md). Native (lane fix-polish): the bundled generic
// controller that was 2 is gone; a file's "generic" reads as the Frame's, and so do the old
// numbers, which ui/settings.c maps (2 generic, 3 gun, 4 custom then).
#define CONTROLLER_MODEL_OFF 0
#define CONTROLLER_MODEL_FRAME 1
#define CONTROLLER_MODEL_GUN 2
#define CONTROLLER_MODEL_CUSTOM 3
#define CONTROLLER_MODEL_COUNT 4

// Settings the panel can hand back to Java to be applied and stored
#define SETTING_SHARPEN 0
// The Picture tab's Stats row, its cell: 0 off (the style stays), 1 Full, 2
// Compact, 3 Minimal, stored as stats and stats_style
#define SETTING_STATS   1
#define SETTING_SEPARATION 2
#define SETTING_CONVERGENCE 3
#define SETTING_RESET_3D 4
#define SETTING_AMBILIGHT 5
#define SETTING_AMBI_LEVEL 6
#define SETTING_ROOM_LIGHT 7
#define SETTING_HEAD_LOCK 8
#define SETTING_SUPERSAMPLE 9
// A room's own values, stored under that room's id (IN_SETTING_ROOM)
#define SETTING_ROOM_BRIGHTNESS 10
#define SETTING_ROOM_GLOW 11
#define SETTING_ROOM_LIGHT_LEVEL 12
#define SETTING_ROOM_SCREEN 13
// Whether a still controller's pointer pauses, Off 0 or On 1
#define SETTING_POINTER_SLEEP 14
// Whether a press on the panels ticks, Off 0 or On 1
#define SETTING_CLICK_SOUND 15
// The picture grade's four values in their whole units, one id each in the
// PICTURE_ order, and all four back to the picture as streamed
#define SETTING_PICTURE_BRIGHTNESS 16
#define SETTING_PICTURE_CONTRAST 17
#define SETTING_PICTURE_GAMMA 18
#define SETTING_PICTURE_SATURATION 19
#define SETTING_RESET_PICTURE 20
// Whether the bundled controller model is drawn at each hand, Off 0 or On 1
#define SETTING_CONTROLLER_MODEL 21
// Head aim's pixels a degree and its dead zone in degrees a second, in the
// HEAD_AIM_ lanes below
#define SETTING_HEAD_AIM_SENSITIVITY 22
#define SETTING_HEAD_AIM_DEADZONE 23
// Native (lane wave3-visual): the Room tab's Background dim in whole
// percent. Numbered clear of the ids the neighbouring lanes add.
#define SETTING_BG_DIM 40
// Native (issue #7): the glow's reach, in percent
#define SETTING_GLOW_SPREAD 49
// The Head locked row's three cells: Off 0, On 1 and Follow 2 (the screen
// stays where it is until the head turns past the leash, then eases after the
// gaze). SETTING_HEAD_LOCK takes the cell.

// The lanes a room's own rows move along, in the units the preferences
// hold. Brightness is the room's own in hundredths of the room as baked, from
// near black to a little over half as bright again. The light off the picture
// is in hundredths of the gain the room's row gives it, and starts three
// quarters of the way along its lane. The size is whole percent of the room's
// screen anchor, from a quarter of it to all of it.
#define ROOM_BRIGHTNESS_MIN 5
#define ROOM_BRIGHTNESS_MAX 165
#define ROOM_LIGHT_MIN 0
#define ROOM_LIGHT_MAX 200
#define ROOM_LIGHT_DEFAULT 150
#define ROOM_SCREEN_MIN 25
#define ROOM_SCREEN_MAX 100

// Where each baked room starts on those rows, which the room table in
// xr_room.c is built from and the preferences take their defaults from, so a
// room is retuned in one place. Glow and resizable are 1 or 0. The light level
// starts at ROOM_LIGHT_DEFAULT in every room.
#define ROOM_THEATER_BRIGHTNESS 37
#define ROOM_THEATER_SCREEN 80
#define ROOM_THEATER_GLOW 0
#define ROOM_THEATER_RESIZABLE 1
#define ROOM_GRAND_CINEMA_BRIGHTNESS 21
#define ROOM_GRAND_CINEMA_SCREEN 100
#define ROOM_GRAND_CINEMA_GLOW 0
#define ROOM_GRAND_CINEMA_RESIZABLE 0
#define ROOM_SYNTHWAVE_BRIGHTNESS 53
#define ROOM_SYNTHWAVE_SCREEN 100
#define ROOM_SYNTHWAVE_GLOW 0
#define ROOM_SYNTHWAVE_RESIZABLE 1

// The picture grade, in the whole units its preferences hold, one set for
// every room and session. Brightness is hundredths of full scale added after
// the contrast, contrast is percent of gain about mid grey, gamma is in
// hundredths, and saturation is percent of the picture's own. Each default is
// the picture as streamed, where the grade does nothing at all.
#define PICTURE_BRIGHTNESS_MIN -50
#define PICTURE_BRIGHTNESS_MAX 50
#define PICTURE_BRIGHTNESS_DEFAULT 0
#define PICTURE_CONTRAST_MIN 50
#define PICTURE_CONTRAST_MAX 150
#define PICTURE_CONTRAST_DEFAULT 100
#define PICTURE_GAMMA_MIN 50
#define PICTURE_GAMMA_MAX 200
#define PICTURE_GAMMA_DEFAULT 100
#define PICTURE_SATURATION_MIN 0
#define PICTURE_SATURATION_MAX 200
#define PICTURE_SATURATION_DEFAULT 100
// The four in the order the Picture tab draws them, its first rows, which is
// also the order they travel in wherever they go together
#define PICTURE_BRIGHTNESS 0
#define PICTURE_CONTRAST 1
#define PICTURE_GAMMA 2
#define PICTURE_SATURATION 3
#define PICTURE_VALUES 4
// Background dim, whole percent of the environment taken away: 0 leaves the
// room, the cameras or the void as they are, 100 is black. The track moves in
// five percent steps.
#define BG_DIM_MIN 0
#define BG_DIM_MAX 100
#define BG_DIM_DEFAULT 0
#define BG_DIM_STEP 5

// Native (issue #7): the glow, light of the picture's edge colours round a picture that keeps its edges,
// as a backlit television has (xr_glow.h). Glow spread, how far it reaches, percent of its most.
// Glow level, percent in five percent steps
#define GLOW_LEVEL_DEFAULT 50
#define GLOW_SPREAD_MIN 10
#define GLOW_SPREAD_MAX 100
#define GLOW_SPREAD_DEFAULT 50
#define GLOW_SPREAD_STEP 5

// 3D Eye Balance, in whole percent: how the depth's disparity is shared by the
// two eyes. 0 splits it evenly (the left eye shifts one separation one way,
// the right eye one separation the other); +100 puts all of it in the left eye
// and leaves the right eye's picture as streamed, -100 the other way round.
// The total between the eyes is the same at every balance. Config only: the 3D
// tab has no row for it yet.
#define EYE_BALANCE_MIN -100
#define EYE_BALANCE_MAX 100
#define EYE_BALANCE_DEFAULT 0

// Head aim, in the whole units its preferences hold: how far the mouse moves
// for a degree the head turns, in pixels, and how slowly the head can turn,
// in degrees a second, before nothing is sent, which swallows tracking
// jitter while the head is held still
#define HEAD_AIM_SENSITIVITY_MIN 1
#define HEAD_AIM_SENSITIVITY_MAX 30
#define HEAD_AIM_SENSITIVITY_DEFAULT 8
#define HEAD_AIM_DEADZONE_MIN 0
#define HEAD_AIM_DEADZONE_MAX 20
#define HEAD_AIM_DEADZONE_DEFAULT 2

// Follow mode (the Head locked row's third cell): the screen stays in the
// world until the head has turned this far from it, in degrees, in yaw or in
// pitch, then eases after the gaze
#define FOLLOW_LEASH_MIN_DEG 10
#define FOLLOW_LEASH_MAX_DEG 60
#define FOLLOW_LEASH_DEFAULT_DEG 25

// Which Environment Res tier the room draws at
#define ENV_RES_LOW 0
#define ENV_RES_STANDARD 1
#define ENV_RES_HIGH 2
#define ENV_RES_ULTRA 3

// Environment picker. A grid of thumbnails drawn in Java and shown as one
// quad, with the hover and selection marks as separate outline quads so
// pointing around the grid never costs an upload. One band: a header strip
// carrying its name, then a row of cells under it.
#define PICKER_COLS 5
#define PICKER_ROWS 1
#define PICKER_CELLS (PICKER_COLS * PICKER_ROWS)
#define PICKER_HEADER_PX 40
#define PICKER_CELL_PX 256
// Follows the cell, so the columns always divide the texture exactly and a
// cell stays square however many of them there are
#define PICKER_TEX_W (PICKER_CELL_PX * PICKER_COLS)
#define PICKER_BAND_PX (PICKER_HEADER_PX + PICKER_CELL_PX)
#define PICKER_TEX_H (PICKER_BAND_PX * PICKER_ROWS)
// The cells of the grid, in the order they are drawn, and how many of them
// there are. A cell is a place in the grid and nothing more: what gets saved
// is the stable id it maps to.
#define ENV_CELL_PASSTHROUGH 0
#define ENV_CELL_VOID 1
#define ENV_CELL_HOME_THEATER 2
#define ENV_CELL_GRAND_CINEMA 3
#define ENV_CELL_SYNTHWAVE 4
#define ENV_CELL_COUNT 5

// The buttons under the bar are all drawn at this size
#define BUTTON_TEX 128

// Settings panel. Same shape as the picker: the art is drawn in Java and shown
// on one quad, the thumbs are separate little quads so dragging one never costs
// an upload.
#define COG_TEX_W 1024
#define COG_TEX_H 912

// Where the tabs, rows and tracks sit in the panel texture, as fractions of it
#define COG_TRACK_L 0.42f
#define COG_TRACK_R 0.93f
// A step button at each end of every track, a press on one moving the value
// a step that way. Each is this wide inside the track's ends, its hit zone
// reaching a little further out, and the run the thumb travels stops this far
// in from each end, so a thumb at either end of it clears the button.
#define COG_CHEVRON_W 0.036f
#define COG_CHEVRON_REACH 0.02f
#define COG_RUN_INSET 0.075f
#define COG_RUN_L (COG_TRACK_L + COG_RUN_INSET)
#define COG_RUN_R (COG_TRACK_R - COG_RUN_INSET)
// Anything above this is the tab bar, split evenly between the tabs
#define COG_TAB_BAR_B 0.11f
#define COG_RESET_L 0.35f
#define COG_RESET_R 0.65f
// Clear of the last row of every tab that has the button
#define COG_RESET_T 0.905f
#define COG_RESET_B 0.975f

// The tabs. Native (1.3.4): seven that never change name; a room greys the
// rows it sets itself and the Room tab greys its own outside one.
#define COG_TAB_SCREEN   0
#define COG_TAB_ROOM     1
#define COG_TAB_PICTURE  2
#define COG_TAB_3D       3
#define COG_TAB_CONTROLS 4
#define COG_TAB_ACCESS   5
#define COG_TAB_ABOUT    6
#define COG_TAB_COUNT    7
// Native (lane a11y-tab): the tab bar's slots are not even any more. Each tab's
// slot starts at COG_TAB_EDGE_<n> (fractions of the panel's width; the last
// ends at 1), Accessibility getting the room its name needs. xr_layout.h's
// cogTabAt and cogTabLeft read them.
#define COG_TAB_EDGE_1 0.139f
#define COG_TAB_EDGE_2 0.264f
#define COG_TAB_EDGE_3 0.407f
#define COG_TAB_EDGE_4 0.485f
#define COG_TAB_EDGE_5 0.649f
#define COG_TAB_EDGE_6 0.870f

// Native (lane a11y-tab, a11y-2): Accessibility tab rows: what points
// (Controller, Head and Eyes; Eyes dimmed only where the runtime does not
// offer eye gaze), the dwell click (Off and four times), the size of the head
// and eye pointer's dot (a track of 25 % steps); lane radial-dwell put the
// dwell's style (Simple, Radial menu) under the dwell's row, and lane
// a11y-final took the headset button's row out (a future feature) and moved
// what is under the rows up into its room. Under them a line says
// whether eye tracking reaches the app and a few short lines say how to use
// it and how to turn it off; the footer under those says what the row under
// the pointer does.
#define COG_ACCESS_ROW_POINTER 0
#define COG_ACCESS_ROW_DWELL 1
#define COG_ACCESS_ROW_STYLE 2
#define COG_ACCESS_ROW_DOT 3
// Native (lane eye-calibration): Start and Reset of the eye calibration, live only while eye gaze
// reaches the app (the row shows the eye tracking line's text otherwise), with the calibration's
// state under the row's name
#define COG_ACCESS_ROW_EYECAL 4
#define COG_ACCESS_ROW_COUNT 5
// Controller, Head, Eyes (POINTER_SOURCE_ order)
#define COG_ACCESS_POINTER_CELLS 3
// Off, 0.6 s, 0.9 s, 1.2 s, 1.5 s (xr/core/xr_access.h accessDwellMs)
#define COG_ACCESS_DWELL_CELLS 5
// Simple, Radial menu (xr_radial.h DWELL_STYLE_)
#define COG_ACCESS_STYLE_CELLS 2
// Start, Reset
#define COG_ACCESS_EYECAL_CELLS 2
#define COG_ACCESS_EYECAL_START 0
#define COG_ACCESS_EYECAL_RESET 1
#define COG_ACCESS_ROW_V0 0.165f
#define COG_ACCESS_ROW_STEP 0.070f
#define COG_ACCESS_ROW_HALF 0.035f
#define COG_ACCESS_CELL_HALF 0.027f
// The eye tracking line, the instructions under the rows, and the footer
// (its rule, then the description's first baseline; up to three lines).
// Native (lane eye-calibration): a row further down, under the calibration's
#define COG_ACCESS_STATUS_V 0.555f
#define COG_ACCESS_HELP_T 0.615f
#define COG_ACCESS_FOOTER_RULE 0.8f
#define COG_ACCESS_FOOTER_T 0.845f

// Screen tab rows, in the order they are drawn: the six that place the
// screen, which the reset button under them puts back, then four rows of
// cells: the presets with "bring here", the head lock, remembering the layout
// per app, and the angular-size lock. A room places the picture itself, so in
// one Size is the share of the room's screen it takes (where the room lets it
// be sized) and the rows that act on nothing there are greyed.
#define COG_SLIDER_DISTANCE 0
#define COG_SLIDER_HEIGHT   1
#define COG_SLIDER_TILT     2
#define COG_SLIDER_ROTATE   3
#define COG_SLIDER_CURVE    4
#define COG_SLIDER_SIZE     5
#define COG_SLIDER_COUNT    6
// The rows past the tracks are cells. Preset: Desk, Couch, Cinema and a press
// that brings the screen to where you are looking. Head locked: Off, On,
// Follow. Per app: Off, On and a press that forgets what was remembered for
// the app now streaming. Lock: Off, On.
#define COG_SCREEN_ROW_PRESET 6
#define COG_SCREEN_ROW_HEAD_LOCK 7
#define COG_SCREEN_ROW_PER_APP 8
// Native (lane perapp-160): Look per app (Off, On), [screen] per_app_look: the picture, glow, room and 3D of an app are
// its own too. Greyed while Remember per app is off, live in a room.
#define COG_SCREEN_ROW_PER_APP_LOOK 9
#define COG_SCREEN_ROW_LOCK 10
// Native (lane vrrate): Match rate in VR (Off, On), [display] vr_rate_restart: after a switch from Flat to VR the
// stream starts again at VR's rate when that is faster and the picked rate allows it. Live in a room too.
#define COG_SCREEN_ROW_VR_RATE 11
#define COG_SCREEN_TRACK_ROWS 6
#define COG_SCREEN_ROW_COUNT 12
#define COG_SCREEN_PRESET_CELLS 4
#define COG_SCREEN_PER_APP_CELLS 3
#define COG_SCREEN_LOCK_CELLS 2
// The preset row's cells: three presets, then the bring-here press
#define COG_SCREEN_CELL_BRING 3
// The per app row's cells: the switch's two, then the forget press
#define COG_SCREEN_CELL_FORGET 2
// Twelve rows over the reset button. The last row's band ends at 0.89, clear of the button.
#define COG_SCREEN_ROW_V0 0.152f
#define COG_SCREEN_ROW_STEP 0.064f
#define COG_SCREEN_ROW_HALF 0.032f
#define COG_SCREEN_CELL_HALF 0.027f

// Room tab rows, in the order they are drawn: what is around the picture. The
// first four everywhere (the reset button covers Background dim, Glow level
// and Glow spread); the rest only in a room, greyed outside one, but the
// passthrough window's. Glow is
// the room's own switch in a room and one for the void and passthrough; the
// brightness and the light's level are the room's own, the screen light's
// switch every room's.
#define COG_ROOM_ROW_BG_DIM 0
#define COG_ROOM_ROW_GLOW 1
#define COG_ROOM_ROW_GLOW_LEVEL 2
#define COG_ROOM_ROW_GLOW_SPREAD 3
#define COG_ROOM_ROW_BRIGHTNESS 4
#define COG_ROOM_ROW_LIGHT 5
#define COG_ROOM_ROW_LIGHT_LEVEL 6
// Native (lane seat-rows): where in the room you sit, live in a room with more
// than one row of seats, greyed elsewhere
#define COG_ROOM_ROW_SEAT 7
// Native (lane depth3d-160): [vr] env_res_auto, every room's
#define COG_ROOM_ROW_LIGHTER 8
// Native (lane pass-160): [vr] passthrough_window, everywhere but in the passthrough environment
#define COG_ROOM_ROW_PASSWIN 9
// Ten rows over the reset button. The last row's band ends at 0.899, clear of the button.
#define COG_ROOM_ROW_COUNT 10
#define COG_ROOM_ROW_V0 0.151f
#define COG_ROOM_ROW_STEP 0.0787f
#define COG_ROOM_ROW_HALF 0.0393f
#define COG_ROOM_CELL_HALF 0.031f
// The seat row's cells
#define COG_SEAT_CELLS 2
#define COG_SEAT_CELL_FRONT 0
#define COG_SEAT_CELL_BACK 1
// native (lane sofa-seat): and on Home Theater's sofa
#define COG_SEAT_SIDE_CELLS 3
#define COG_SEAT_CELL_LEFT 0
#define COG_SEAT_CELL_MIDDLE 1
#define COG_SEAT_CELL_RIGHT 2
// The value beside a track: where it sits on the panel, as fractions of it,
// and how wide it is, in the panel's texels
#define COG_READOUT_TEX_W 96
#define COG_READOUT_L 0.26f

// 3D tab rows, in the order they are drawn. Only values that take effect the
// moment they move belong here. The switch the bar's 3D button also works,
// which only pauses a session that started with 3D; where the 3D comes from
// (the depth model, SBS, Top-bottom), live in every session, which switches
// between the model and a host-rendered pair at once; which depth model,
// ZipDepth Light, ZipDepth Full or EdgePad (config.ini depth_source
// zipdepth-light, zipdepth or edgepad, all fp16 on the GPU; the model restarts with the one chosen,
// no question first); a row of preset cells over the depth
// and convergence tracks; then the depth model's own five tracks, which act on
// the next depth map; then Steady depth, the depth model's too ([3d]
// steady_depth), and Swap eyes ([3d] swap_eyes), a host-rendered pair's. With
// such a pair only the switch, the source, Swap eyes and the convergence track
// act (which moves the two halves apart or together).
#define COG_ROW3D_SWITCH 0
#define COG_ROW3D_SOURCE 1
#define COG_ROW3D_MODEL 2
#define COG_ROW3D_PRESET 3
#define COG_ROW3D_SEPARATION 4
#define COG_ROW3D_CONVERGENCE 5
#define COG_ROW3D_EDGE 6
#define COG_ROW3D_DETAIL 7
#define COG_ROW3D_SHAPE 8
#define COG_ROW3D_MOTION 9
#define COG_ROW3D_BALANCE 10
#define COG_ROW3D_STEADY 11   // native (lane depth3d-160)
#define COG_ROW3D_SWAP 12
#define COG_ROW3D_COUNT 13
#define COG_MODEL_LIGHT 0
#define COG_MODEL_FULL 1
#define COG_MODEL_EDGEPAD 2
#define COG_MODEL_CELLS 3
// Steps along those tracks, in the units their preferences are stored in:
// Edge in 25s over 0..100, Depth detail and Depth shape in 10s over 0..200,
// Motion reset in 5s over 0..50, Eye balance in 10s over -100..100
#define COG_EDGE_STEP 25
#define COG_EDGE_STEPS ((EDGE_SHARPNESS_MAX - EDGE_SHARPNESS_MIN) / COG_EDGE_STEP)
#define COG_DEPTH_STEP 10
#define COG_DEPTH_STEPS ((DEPTH_SCALE_MAX - DEPTH_SCALE_MIN) / COG_DEPTH_STEP)
#define COG_MOTION_STEP 5
#define COG_MOTION_STEPS ((MOTION_RESET_MAX - MOTION_RESET_MIN) / COG_MOTION_STEP)
#define COG_BALANCE_STEP 10
#define COG_BALANCE_STEPS ((EYE_BALANCE_MAX - EYE_BALANCE_MIN) / COG_BALANCE_STEP)
// Thirteen rows over the reset button. The last row's band ends at 0.903,
// clear of the button.
#define COG_3D_ROW_V0 0.1405f
#define COG_3D_ROW_STEP 0.061f
#define COG_3D_ROW_HALF 0.0304f
#define COG_3D_CELL_HALF 0.0245f
#define COG_STEREO_CELLS 2
#define COG_SOURCE_CELLS STEREO_SOURCE_COUNT
// The presets, in the order their cells are drawn. Each is a separation on the
// depth track: Balanced is the running model's default, and Comfort and Strong
// are this many steps of the track under and over it, kept on the track.
#define COG_PRESET_COMFORT 0
#define COG_PRESET_BALANCED 1
#define COG_PRESET_STRONG 2
#define COG_PRESET_CELLS 3
#define COG_PRESET_STEPS 3
// Right hand end of the separation track, as a fraction of frame width. Three
// times the 0.5 percent that phase 6 measured as the useful maximum: past
// there depth stops growing and only the strain does, so the far end of the
// track is drawn marked rather than left off.
#define COG_SEP_MAX 0.015f
// Steps along that track, so a dragged value lands exactly on one of the
// tenths of a percent the preference is stored in
#define COG_SEP_STEPS 15

// About tab: the app and its version, and no rows, only buttons: the one
// that opens the Ko-fi sheet over the two that put the panel away for the
// report sheet (Report a Problem, Suggest a Feature, side by side), and Send
// Saved Reports under them while reports wait. Where they sit on the panel.
#define COG_KOFI_L 0.25f
#define COG_KOFI_R 0.75f
#define COG_KOFI_T 0.42f
#define COG_KOFI_B 0.52f
#define COG_REPORT_L 0.08f
#define COG_REPORT_R 0.49f
#define COG_REPORT_T 0.58f
#define COG_REPORT_B 0.68f
// Native (lane sentry-reports, 1.4.0)
#define COG_FEATURE_L 0.51f
#define COG_FEATURE_R 0.92f
#define COG_FEATURE_T COG_REPORT_T
#define COG_FEATURE_B COG_REPORT_B
#define COG_QUEUE_L 0.25f
#define COG_QUEUE_R 0.75f
#define COG_QUEUE_T 0.72f
#define COG_QUEUE_B 0.80f

// Picture tab rows, in the order they are drawn: the four PICTURE_ values,
// each a track with a tick at the picture as streamed, which the reset button
// puts back (live in every session and every room, since the grade only
// changes colours), then rows of cells
#define COG_PICTURE_ROW_SHARPEN 4
#define COG_PICTURE_ROW_SUPERSAMPLE 5
#define COG_PICTURE_ROW_FOVEATED 6
#define COG_PICTURE_ROW_STATS 7
// Native (lane stats-view): Stats position (In front, Left wrist, Right wrist, Both wrists)
#define COG_PICTURE_ROW_STATS_POS 8
#define COG_PICTURE_ROW_NOTICES 9
// Native (lane flatvr-140): where a stream opens and the flat window's switch
#define COG_PICTURE_ROW_START_IN 10
#define COG_PICTURE_ROW_FLAT_WINDOW 11
// Native (lane hdr10): 10-bit video and HDR (Off, On; from the app's next start; 10-bit greyed On while HDR is on),
// then HDR's three tracks, at once, greyed while HDR is off: HDR brightness (Auto, then paper white 80 to 480 nits
// in 5s, the notches exact), Black level (-50 to +50 in 5s) and HDR saturation (0 to 150 %, in 5s)
#define COG_PICTURE_ROW_TEN_BIT 12
#define COG_PICTURE_ROW_HDR 13
#define COG_PICTURE_ROW_HDR_WHITE 14
#define COG_PICTURE_ROW_HDR_BLACK 15
#define COG_PICTURE_ROW_HDR_SATURATION 16
#define COG_HDR_WHITE_UNIT_AUTO 15   // HDR brightness's units: 15 Auto, 16..96 x 5 nits
#define COG_HDR_WHITE_UNIT_MAX 96
#define COG_HDR_BLACK_UNIT_MIN (-10) // Black level's: -10..10 x 5
#define COG_HDR_BLACK_UNIT_MAX 10
#define COG_HDR_SAT_UNIT_MIN 0       // HDR saturation's: 0..30 x 5 %
#define COG_HDR_SAT_UNIT_MAX 30
// Native (lane flatfix2): the Wi-Fi adapter hotspot off while streaming (Off, On; [network] hotspot_off, from the
// next stream)
#define COG_PICTURE_ROW_HOTSPOT 17
// Native (lane screens-160): Split screen (Off, Two, Three, Wide centre; [screen] split, at once)
#define COG_PICTURE_ROW_SPLIT 18
// Native (1.4.0): Use all CPU cores, last so that where it is hidden (the session gave every CPU) it leaves no gap
#define COG_PICTURE_ROW_CPU_CORES 19
#define COG_PICTURE_ROW_COUNT 20
// Twenty rows over the reset button on the expanded 1024x912 panel (~36 px/row). The last row's band ends at 0.9000.
#define COG_PICTURE_ROW_V0 0.1355f
#define COG_PICTURE_ROW_STEP 0.0392f
#define COG_PICTURE_ROW_HALF 0.0195f
#define COG_PICTURE_CELL_HALF 0.0170f

// Controls tab rows, in the order they are drawn: Mode (Pointer or Gamepad,
// what the controllers are, the bar's button for the session), what the ray
// sends (Mouse mode), which controller model is drawn, the ray (the saved half
// of the bar's button), the pointer's own rows, the wheel's speed, (lane
// laser-mouse) whether a physical mouse's held middle button frees it, then
// head aim's three (the bar's button for the session, and its two tracks),
// which only act with the screen locked to the head outside a room. Pointer
// sleep and Click steadiness are greyed while the light gun sets them.
#define COG_CONTROLS_ROW_MODE 0
#define COG_CONTROLS_ROW_MOUSE_MODE 1
#define COG_CONTROLS_ROW_MODELS 2
#define COG_CONTROLS_ROW_RAY 3
#define COG_CONTROLS_ROW_SLEEP 4
#define COG_CONTROLS_ROW_STEADY 5
#define COG_CONTROLS_ROW_CLICK_SOUND 6
#define COG_CONTROLS_ROW_SCROLL 7
#define COG_CONTROLS_ROW_MOUSE_SWITCH 8
// Native (lane deck-160): PC Keys position (Panel, On wrist)
#define COG_CONTROLS_ROW_PC_KEYS 9
#define COG_CONTROLS_ROW_HEAD_AIM 10
#define COG_CONTROLS_ROW_AIM_SENSITIVITY 11
#define COG_CONTROLS_ROW_AIM_DEADZONE 12
// Native (lane motionaim-160): Motion aim (Off, On; the mode at once, and the one a stream starts in) and its speed
#define COG_CONTROLS_ROW_MOTION_AIM 13
#define COG_CONTROLS_ROW_MOTION_SPEED 14
// Native (lane steamkb-160): the keyboard for typing to the PC (Headset, Steam)
#define COG_CONTROLS_ROW_KEYBOARD 15
#define COG_CONTROLS_ROW_WRIST_GLANCE 16   // native (lane wristglance-160)
// Native (lane onehand-160): Pointing controller (Either, Right, Left)
#define COG_CONTROLS_ROW_POINT_HAND 17
#define COG_CONTROLS_ROW_COUNT 18
// Eighteen rows and no reset button: the last band ends at 0.9684.
#define COG_CONTROLS_ROW_V0 0.1390f
#define COG_CONTROLS_ROW_STEP 0.0474f
#define COG_CONTROLS_ROW_HALF 0.0236f
#define COG_CONTROLS_CELL_HALF 0.0205f
// The scroll speed's places along its track, the flat Settings page's own
// (percent: 50, 75, 100, 150, 200, 300, xr_layout.h scrollStepPercent)
#define COG_SCROLL_STEPS 5

// The option rows: settings picked from a row of cells. The numbers say which
// setting, not where its row is (xr_layout.h cogRowOption says which tab and
// row). Head aim's and the gamepad's are the bar's buttons for the session, so
// they are not stored.
#define COG_OPTION_SHARPEN 0
#define COG_OPTION_SUPERSAMPLE 1
#define COG_OPTION_STATS   2
#define COG_OPTION_HEAD_LOCK 3
#define COG_OPTION_HEAD_AIM 4
#define COG_OPTION_GAMEPAD 5
#define COG_OPTION_CONTROLLERS 6
#define COG_OPTION_RAY 7
#define COG_OPTION_POINTER_SLEEP 8
// Native (lane wave2-bind-wire): how still the cursor is held around a click
// (Off, Normal, Steady: the CLICK_STEADY_ levels), with the other input rows
#define COG_OPTION_CLICK_STEADY 9
#define COG_OPTION_CLICK_SOUND 10
#define COG_OPTION_AMBILIGHT 11
#define COG_OPTION_ROOM_LIGHT 12
// Native: which notices the toast says (All, Important, Off)
#define COG_OPTION_NOTICES 13
// Native (1.3.4): Foveated rendering (Off, On), [display] foveated, from the next stream
#define COG_OPTION_FOVEATED 14
// Native (1.3.4): Mouse mode (Absolute, Relative), [vr] mouse_mode, at once
#define COG_OPTION_MOUSE_MODE 15
// Native (lane laser-mouse): Mouse switching (Off, On), [vr] mouse_switching, at once
#define COG_OPTION_MOUSE_SWITCH 16
// Native (lane flatvr-140): Start streams in (Last used, VR, Flat) and Flat window (Off, On), flatvr.ini's
// start_mode and flat_window (not config.ini: app/main.c keeps them), from the next stream
#define COG_OPTION_START_IN 17
#define COG_OPTION_FLAT_WINDOW 18
// Native (1.4.0): Use all CPU cores (Off, On), [display] cpu_all_cores, at once (app/cpu_cores.h). Shown only where
// the session left out some of the CPUs
#define COG_OPTION_CPU_CORES 19
// Native (lane hdr10): 10-bit video and HDR (Off, On): [stream] ten_bit and hdr, from the app's next start
#define COG_OPTION_TEN_BIT 20
#define COG_OPTION_HDR 21
// Native (lane flatfix2): the Wi-Fi adapter hotspot off while streaming (Off, On): [network] hotspot_off
#define COG_OPTION_HOTSPOT 22
// Native (lane vrrate): Match rate in VR (Off, On), [display] vr_rate_restart, from the next switch to VR
#define COG_OPTION_VR_RATE 23
#define COG_OPTION_SEAT    24   // native (lane seat-rows)
// Native (lane stats-view): Stats position (the STATS_POS_ values, xr_statswrist.h), [display] stats_position, at once
#define COG_OPTION_STATS_POS 25
// Native (lane deck-160): PC Keys position (Panel, On wrist), [vr] pc_keys_position, at once
#define COG_OPTION_PC_KEYS_POS 26
// Native (lane screens-160): Split screen (the SPLIT_ modes, xr_split.h), [screen] split, at once
#define COG_OPTION_SPLIT 27
// Native (lane motionaim-160): Motion aim (Off, On), [vr] motion_aim, at once
#define COG_OPTION_MOTION_AIM 28
// Native (lane perapp-160): the Screen tab's Look per app row, SETTING_PER_APP_LOOK: Off, On
#define COG_OPTION_PER_APP_LOOK 29
// Native (lane steamkb-160): Keyboard (Headset, Steam), [vr] keyboard, at once
#define COG_OPTION_KEYBOARD 30
#define COG_OPTION_WRIST_GLANCE 31   // native (lane wristglance-160): Off, On
// Native (lane depth3d-160): the 3D tab's Steady depth and Swap eyes, the Room tab's Lighter rooms under load: Off, On
#define COG_OPTION_STEADY_DEPTH 32
#define COG_OPTION_SWAP_EYES 33
#define COG_OPTION_LIGHTER_ROOMS 34
// Native (lane onehand-160): Pointing controller (Either, Right, Left), [vr] point_hand, at once
#define COG_OPTION_POINT_HAND 35
#define COG_OPTION_PASSWIN 36   // native (lane pass-160): Passthrough window: Off, On
#define COG_OPTION_COUNT   37
#define COG_SHARPEN_CELLS 3
#define COG_SUPERSAMPLE_CELLS 3
// Off, then the stats window's styles: Full, Compact, Minimal, Graphs (stats_style full, hud, lite, graphs)
#define COG_STATS_CELLS   5
#define COG_STATS_POS_CELLS 4
#define COG_MOUSE_MODE_CELLS 2
// Off, On and Follow
#define COG_HEAD_LOCK_CELLS 3
#define COG_HEAD_AIM_CELLS 2
#define COG_GAMEPAD_CELLS 2
#define COG_POINTER_SLEEP_CELLS 2
#define COG_CLICK_STEADY_CELLS 3
// Native (M4): three cells, off / the dot alone / the ray with its dot (the
// owner asked to be able to hide the dot); upstream has two, off and on
#define COG_RAY_CELLS 3
// Show controllers: Off, Frame, Gun. Custom (a model of the user's own) is the fourth kind and
// has no cell here: the config file and the launcher's page pick it
#define COG_CONTROLLERS_CELLS 3
#define COG_CLICK_SOUND_CELLS 2
#define COG_AMBI_CELLS    2
#define COG_ROOM_LIGHT_CELLS 2
#define COG_NOTICES_CELLS 3
#define COG_FOVEATED_CELLS 2
#define COG_MOUSE_SWITCH_CELLS 2
#define COG_START_IN_CELLS 3
#define COG_FLAT_WINDOW_CELLS 2
#define COG_CPU_CORES_CELLS 2
#define COG_TEN_BIT_CELLS 2
#define COG_HOTSPOT_CELLS 2   // native (lane flatfix2): Off, On
#define COG_HDR_CELLS 2
#define COG_VR_RATE_CELLS 2
#define COG_PER_APP_LOOK_CELLS 2   // native (lane perapp-160): Off, On
#define COG_MOTION_AIM_CELLS 2
#define COG_PC_KEYS_POS_CELLS 3
#define COG_KEYBOARD_CELLS 3
#define COG_WRIST_GLANCE_CELLS 2
#define COG_STEADY_DEPTH_CELLS 2
#define COG_SWAP_EYES_CELLS 2
#define COG_LIGHTER_ROOMS_CELLS 2
#define COG_PASSWIN_CELLS 2
#define COG_POINT_HAND_CELLS 3
#define COG_SPLIT_CELLS 4     // native (lane screens-160): Off, Two, Three, Wide centre
// The time and the battery on a strip just over the panel's top edge, drawn
// (ui/panel_misc.c) when the minute or the battery moves. 3/8 of the panel's
// width (xr_layers.c scales it with the panel).
#define COG_CLOCK_TEX_W 384
#define COG_CLOCK_TEX_H 48

// In world keyboard, for the login boxes and chat windows that turn up mid
// stream. One sheet of art per state, drawn in Java like the other panels, and
// the layout arrives with it: the native side is handed rectangles and codes
// and knows nothing else about what the keys say. The fourth sheet, reached
// from the symbols, has the keys that type nothing: Esc, the F keys, the
// arrows and the rest, and the Ctrl, Alt and Win that stay held until the
// next key goes with them.
#define KB_TEX_W 1120
// Native: the main block of keys is laid out in the first 448 rows
// (KB_MAIN_TEX_H, as it always was) and the media keys row sits under it, so
// the panel is KB_TEX_H tall (PLAN 3.11)
#define KB_MAIN_TEX_H 448
#define KB_TEX_H 512
#define KB_STATE_LOWER   0
#define KB_STATE_UPPER   1
#define KB_STATE_SYMBOLS 2
#define KB_STATE_FN      3
#define KB_STATE_COUNT   4
// Codes under zero change the keyboard instead of typing, and 0 is a blank
// with no key on it. Everything from 8 up to KB_CODE_VK is sent on as it
// stands, and a Windows virtual key code added to KB_CODE_VK is sent as that
// key. Native: KB_CODE_SVK + vk is that key with Shift held round it, and
// KB_CODE_SVKL the same for a key that is a letter on the layout showing (the
// Shift sheet then lasts for one key, as it does over A..Z). The French and
// German keyboards need them: a digit is Shift + the number row key, and the
// key that makes an M is where the US keyboard has its semicolon.
#define KB_CODE_SHIFT   -2
#define KB_CODE_SYMBOLS -3
#define KB_CODE_HIDE    -4
#define KB_CODE_FN      -5
#define KB_CODE_CTRL    -6
#define KB_CODE_ALT     -7
#define KB_CODE_WIN     -8
#define KB_CODE_VK      65536
#define KB_CODE_SVK     98304
#define KB_CODE_SVKL    106496
// The modifier bits, the same as the host protocol's own
#define KB_MOD_CTRL 2
#define KB_MOD_ALT  4
#define KB_MOD_WIN  8

// Report a problem, the sheet the About tab's button opens over the picture
// with the keyboard under it: a note, a line saying
// what goes, and Cancel and Send. Unlike the other panels it is drawn again
// in Java whenever what it shows changes, the words in its fields above all,
// so it is one sheet. Where its parts sit, as fractions of it.
#define REPORT_TEX_W 1024
#define REPORT_TEX_H 640
#define REPORT_FIELD_L 0.05f
#define REPORT_FIELD_R 0.95f
#define REPORT_NOTE_T 0.175f
#define REPORT_NOTE_B 0.50f
// Native (lane sentry-reports, 1.4.0): what is sent (and the word while busy) takes the field and the room
// under it; the line under the field ("Don't type names or addresses.", a suggestion's count) and the chips
#define REPORT_PREVIEW_B 0.645f
#define REPORT_GUARD_Y 0.545f
#define REPORT_CHIP_T 0.572f
#define REPORT_CHIP_B 0.642f
#define REPORT_BTN_T 0.8125f
#define REPORT_BTN_B 0.9375f
#define REPORT_CANCEL_L 0.05f
#define REPORT_CANCEL_R 0.33f
#define REPORT_SEND_L 0.36f
#define REPORT_SEND_R 0.64f
// Native (lane wave3-hud): the third button, Save and zip (the masked bug report)
#define REPORT_ZIP_L 0.67f
#define REPORT_ZIP_R 0.95f
// The parts a press can land on, which is also what IN_REPORT says was
// pressed, and the sheet having just come up
#define REPORT_ZONE_NONE 0
#define REPORT_ZONE_NOTE 1
#define REPORT_ZONE_CANCEL 2
#define REPORT_ZONE_SEND 3
#define REPORT_OPENED 4
#define REPORT_ZONE_ZIP 5
// Native (lane sentry-reports): Report a Problem and Suggest a Feature as two tabs over the sheet, a
// Crash offered on the next start in their place, "See What's Sent" beside the line saying what goes,
// and Send (to the developer) as a fourth button when the build can send (report/report.h). The
// buttons' order and labels follow the kind and the face (reportButtons in xr_layout.h).
#define REPORT_KIND_PROBLEM 0
#define REPORT_KIND_FEATURE 1
#define REPORT_KIND_CRASH 2
#define REPORT_FACE_COMPOSE 0   // the note
#define REPORT_FACE_PREVIEW 1   // what is sent, a page at a time (the field turns the page)
#define REPORT_FACE_BUSY 2      // masking or sending: no buttons
#define REPORT_ZONE_TAB_PROBLEM 6
#define REPORT_ZONE_TAB_FEATURE 7
#define REPORT_ZONE_SEE 8       // See What's Sent, and Back from it
#define REPORT_ZONE_UPLOAD 9    // Send
#define REPORT_TAB_T 0.035f
#define REPORT_TAB_B 0.125f
#define REPORT_TAB_MID 0.50f
#define REPORT_SEE_L 0.64f
#define REPORT_SEE_R 0.95f
#define REPORT_SEE_T 0.665f
#define REPORT_SEE_B 0.765f
#define REPORT_BUTTONS_MAX 4
// Native (lane sentry-reports, 1.4.0): the first Send's one screen (what is masked; Cancel and Send), and
// the chips: Suggest a Feature's Area, Report a Problem's Happened During (zone REPORT_ZONE_CHIP + i)
#define REPORT_FACE_CONSENT 3
#define REPORT_ZONE_CHIP 20
#define REPORT_SEND_SAVED 30    // IN_REPORT: the About tab's Send Saved Reports (no sheet)
#define REPORT_AREA_CHIPS 6
#define REPORT_DURING_CHIPS 3
#define REPORT_CHIPS_MAX 6

// Native: the menu held open from the bar's 3D button: where the 3D comes from, a row for each
// STEREO_SOURCE_* in the 3D tab's order, and Off under them
#define STEREO_PICK_OFF STEREO_SOURCE_COUNT
#define STEREO_PICK_ROWS (STEREO_SOURCE_COUNT + 1)
#define STEREO_PICK_TEX_W 320
#define STEREO_PICK_PAD 12
#define STEREO_PICK_ROW_H 66
#define STEREO_PICK_TEX_H (STEREO_PICK_ROWS * STEREO_PICK_ROW_H + 2 * STEREO_PICK_PAD)

// The button that ends the stream and the prompt it opens. The sheet is drawn
// in Java like the other panels, one per lit button, so hovering one is
// another handle in the layer rather than an upload.
#define EXIT_TEX_W 512
#define EXIT_TEX_H 256
// Which zone of the sheet the ray is on, and the sheet drawn with that zone
// lit, so the two share their numbering
#define EXIT_ZONE_NONE   0
#define EXIT_ZONE_EXIT   1
#define EXIT_ZONE_CANCEL 2
// Native: the middle button of the three-button prompt (Quit app, Disconnect,
// Cancel) a stream gets
#define EXIT_ZONE_DISCONNECT 3
// Native (lane flatvr-140): Switch to Flat, the third of four in a run that can show the flat window
#define EXIT_ZONE_FLAT 4
#define EXIT_ART_COUNT   4
// Where the two buttons sit on the sheet, as fractions of it
#define EXIT_BTN_T 0.56f
#define EXIT_BTN_B 0.86f
#define EXIT_EXIT_L 0.08f
#define EXIT_EXIT_R 0.46f
#define EXIT_CANCEL_L 0.54f
#define EXIT_CANCEL_R 0.92f
// The same three buttons in a row, during a stream: Quit app, Disconnect, Cancel
#define EXIT3_QUIT_L 0.03f
#define EXIT3_QUIT_R 0.33f
#define EXIT3_DISC_L 0.35f
#define EXIT3_DISC_R 0.65f
#define EXIT3_CANCEL_L 0.67f
#define EXIT3_CANCEL_R 0.97f
// Native (lane flatvr-140): four, two by two, when the flat window can take the stream: Quit app and Disconnect over
// Switch to Flat and Cancel (four in a row cut "Switch to Flat" and "Disconnect" short at a readable size). The
// question and the Disconnect line move up for them (EXIT4_QUESTION_V, EXIT4_HINT_V).
#define EXIT4_QUESTION_V 0.17f
#define EXIT4_HINT_V 0.33f
#define EXIT4_ROW1_T 0.45f
#define EXIT4_ROW1_B 0.66f
#define EXIT4_ROW2_T 0.71f
#define EXIT4_ROW2_B 0.92f
#define EXIT4_QUIT_L 0.04f
#define EXIT4_QUIT_R 0.48f
#define EXIT4_QUIT_T EXIT4_ROW1_T
#define EXIT4_QUIT_B EXIT4_ROW1_B
#define EXIT4_DISC_L 0.52f
#define EXIT4_DISC_R 0.96f
#define EXIT4_DISC_T EXIT4_ROW1_T
#define EXIT4_DISC_B EXIT4_ROW1_B
#define EXIT4_FLAT_L EXIT4_QUIT_L
#define EXIT4_FLAT_R EXIT4_QUIT_R
#define EXIT4_FLAT_T EXIT4_ROW2_T
#define EXIT4_FLAT_B EXIT4_ROW2_B
#define EXIT4_CANCEL_L EXIT4_DISC_L
#define EXIT4_CANCEL_R EXIT4_DISC_R
#define EXIT4_CANCEL_T EXIT4_ROW2_T
#define EXIT4_CANCEL_B EXIT4_ROW2_B

// The hand lock hint, the sheet that says once a session how the triple pinch
// locks the hands, the first time they point: its words over OK and "Don't
// show this again", in the exit prompt's style. One sheet, drawn in Java at
// the start of a session that may show it, with the ring over the button
// under the ray a quad of its own. Where the buttons sit, as fractions of it.
#define HINT_TEX_W 1024
#define HINT_TEX_H 448
#define HINT_BTN_T 0.70f
#define HINT_BTN_B 0.88f
#define HINT_OK_L 0.06f
#define HINT_OK_R 0.36f
#define HINT_NEVER_L 0.42f
#define HINT_NEVER_R 0.94f
// Which of its buttons a point is on
#define HINT_ZONE_NONE  0
#define HINT_ZONE_OK    1
#define HINT_ZONE_NEVER 2
// Native (1.3.3): what the hint sheet says, the hand lock hint.
#define HINT_KIND_HANDS 0
// Native (1.3.4): and the passthrough questions, the Controls tab's Show controllers row and Glow's On
// while passthrough is on: "Controllers in Passthrough?" and "Glow in Passthrough?"
#define HINT_KIND_PT_CONTROLLERS 2
#define HINT_KIND_PT_GLOW 3

// The Ko-fi sheet the About tab's button opens, in the exit prompt's style: the title over two
// buttons, Open page and Not now. Drawn once at the start of a session, with the ring over the
// button a quad of its own. Native (lane fix-polish): no QR code and no lines of text any more,
// so the sheet is half its old height. The buttons sit where these say, as fractions of the sheet.
#define KOFI_TEX_W 1024
#define KOFI_TEX_H 256
#define KOFI_TITLE_V 0.30f
#define KOFI_BTN_T 0.52f
#define KOFI_BTN_B 0.84f
// Two buttons side by side under the title: "Open page" (runs Steam's browser on the Frame,
// xr_kofi.c) on the left, "Not now" (KOFI_ZONE_CLOSE) on the right
#define KOFI_OPEN_L  0.20f
#define KOFI_OPEN_R  0.48f
#define KOFI_CLOSE_L 0.52f
#define KOFI_CLOSE_R 0.80f
// Whether a point is on its button
#define KOFI_ZONE_NONE  0
#define KOFI_ZONE_CLOSE 1
#define KOFI_ZONE_OPEN  2

#endif
