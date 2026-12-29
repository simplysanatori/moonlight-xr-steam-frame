// The plain geometry of what hangs around the picture: which handle a point
// is over, where the bar's row hangs, and the stand in screen a room measures
// its panels against, with the arithmetic behind the settings panel's tracks
// and presets.
// Nothing in here touches GL, OpenXR beyond its plain value types, or the
// context, so it can be built and checked on a desktop as well as on the
// headset.

#ifndef XR_LAYOUT_H
#define XR_LAYOUT_H

#include "xr_math.h"
#include "xr_shared.h"

// What the ray is over. Handles only show while hovered, which is how spatial
// panels usually behave: nothing visible until you go looking for it.
#define HOVER_NONE   0
#define HOVER_SCREEN 1
#define HOVER_BAR    2
#define HOVER_CORNER 3
#define HOVER_ENVBUTTON 4
#define HOVER_PICKER    5
// Nothing under the ray, but close enough to the screen to keep drawing it
#define HOVER_HALO      6
#define HOVER_HINT      7
#define HOVER_COGBUTTON 8
#define HOVER_COGPANEL  9
#define HOVER_KBBUTTON  10
#define HOVER_KBPANEL   11
#define HOVER_EXITBUTTON 12
#define HOVER_EXITPROMPT 13
#define HOVER_STEREOBUTTON 14
#define HOVER_REPORT    15
#define HOVER_RAYBUTTON 16
#define HOVER_AIMBUTTON 17
#define HOVER_PADBUTTON 18
#define HOVER_KOFI      19
// Native (owner's request): the keyboard's own move bar, under the keyboard
#define HOVER_KBBAR     20
// Native (owner's request): the stats window, where nothing else is behind it
#define HOVER_STATS     21
// Native (lane wave2-bind-wire): the bar's Host button and the Host sheet
#define HOVER_HOSTBUTTON 22
#define HOVER_HOST      23
// Native (lane bar-glare): the bar's Bring here button
#define HOVER_HEREBUTTON 24
// Native: the menu the 3D button opens when it is held
#define HOVER_STEREOPICK 25
// Native (lane deck-160): the PC Keys sheet on the left wrist
#define HOVER_WRISTKEYS 26
// Native (lane diag-160): the keys under the Graphs stats
#define HOVER_STATSKEYS 27
// Native (lane pass-160): the passthrough window, a grip takes it
#define HOVER_PASSWIN 28
// How far past each edge that reaches, as a fraction of the screen
#define HALO_FRAC 0.5f

// Handle art, one small swapchain each so there is no atlas offset convention
// to get wrong
#define BAR_TEX_W 256
#define BAR_TEX_H 24
#define CORNER_TEX_W 64
#define CORNER_TEX_H 64

// All as a fraction of screen width, so the handles keep their proportions as
// the screen is resized
#define BAR_WIDTH_FRAC  0.14f
// Height follows the art rather than being picked separately. The two used to
// disagree by 2.5x, which stretched the rounded ends into a slab.
#define BAR_HEIGHT_FRAC (BAR_WIDTH_FRAC * (float)BAR_TEX_H / (float)BAR_TEX_W)
#define BAR_GAP_FRAC    0.035f
#define CORNER_FRAC     0.075f
// Hover zones are bigger than the art, since aiming at a thin bar is fussy
#define HOVER_MARGIN 1.7f
#define CORNER_HOVER 1.5f
// Native (lane beam-streak): and no further into the picture than this much of a bracket (1.8 cm on
// the 3 m picture, 15 px of a 2560 x 1440 desktop): the zone used to reach a quarter bracket in (48
// px), the size of the Start button, and the trigger now takes hold of a corner instead of clicking
#define CORNER_INSIDE 0.08f
// Native (lane looks-160): how far along each edge a rounded corner's arc stands in from the square one, of its radius
#define CORNER_ARC_IN 0.29289322f
// The bar is small on purpose, so its hover zone is proportionally wider
#define BAR_HOVER 2.0f

// The screen the panels hang against inside a room: the size and distance the
// picture starts at outside one, straight ahead of the seat at eye level. A
// room hangs its own picture on a wall metres off and as wide as the wall, so
// measuring the panels against that gave them a different size and distance in
// every room, and shrank them along with the picture. The bar keeps the size
// it has on this screen but hangs under the room's picture (see BarFrame).
#define STAND_IN_WIDTH_M 3.0f
#define STAND_IN_DISTANCE_M 3.0f

// The buttons along the bar, square, the bar's own pill between the
// environment and cog buttons, and the gap between neighbours, all as
// fractions of the width of the frame the bar is laid out in
#define ENV_BUTTON_FRAC 0.048f
#define ENV_GAP_FRAC 0.02f
#define COG_BUTTON_FRAC 0.048f
// How far under the frame's bottom edge the middle of the bar's row is
#define BAR_DROP_FRAC (BAR_GAP_FRAC + BAR_HEIGHT_FRAC * 0.5f)

// The buttons in the bar's row, numbered for the placement below
#define BAR_SLOT_ENV    0
#define BAR_SLOT_COG    1
#define BAR_SLOT_KB     2
#define BAR_SLOT_EXIT   3
#define BAR_SLOT_PAD    4
#define BAR_SLOT_AIM    5
#define BAR_SLOT_RAY    6
#define BAR_SLOT_STEREO 7
// Native (lane wave2-bind-wire): the Host sheet's, outermost on the right
#define BAR_SLOT_HOST   8
// Native (lane bar-glare): Bring here, outermost on the left. It shares head
// aim's place: head aim shows only with the screen on the head and Bring here
// only with it in the world, so the two never show together.
#define BAR_SLOT_HERE   9
#define BAR_SLOTS       10

// The rectangle the bar and its buttons are laid out in: the picture's shape,
// its bottom edge on the bottom edge of the picture as drawn and centred on
// it, in the picture's own plane. Outside a room that is the picture itself,
// curved with it when it is. In a room it is as wide as makes the bar look
// the size it does on the stand in, wherever the room hangs the picture and
// however small it is, and flat, since a room's picture is.
typedef struct {
    XrPosef pose;
    float width;
    float height;
    float radius;
    int curved;
} BarFrame;

// That frame under a room's picture, whose centre is at picture and whose
// height is pictureHeight, for a picture of that shape, height over width.
// Distances are from the seat, which is the origin of the space it is in.
BarFrame roomBarFrame(XrPosef picture, float pictureHeight, float aspect);

// How wide that frame is for a bar row hanging from bottomMid, the middle of
// the picture's bottom edge, with down the picture's own down: whatever makes
// the bar's width over its distance from the seat what it is on the stand in
float barFrameWidth(Vec3 bottomMid, Vec3 down, float aspect);

// Where a button's middle sits in a frame that wide and high, in the frame's
// own flat coordinates from its centre, and how big it is
void barSlotPlacement(int slot, float width, float height, Vec3* outLocal, float* outSide);

// Whether a point on that frame, u and v across it from the top left, is on
// a button, which reaches a little further than it draws
int barSlotHit(int slot, float u, float v, float width, float height);

// Native (lane bar-glare): whether it is anywhere in the bar's row, from the
// outer edge of the leftmost button's zone to the rightmost's and from the
// frame's bottom edge as deep as the buttons' zones reach. hoverTest gives all
// of that no button claims to the move bar's zone, so the row is one target.
int barRowHolds(float u, float v, float width, float height);

// Every face of every button along the bar shares one texture, a strip of
// BUTTON_TEX cells side by side, so the row costs one swapchain rather than
// one a face. One row, so a cell is picked by its x offset alone and never
// depends on which corner a runtime counts an image rect's y from. A switch
// has its off face in its cell and its on face in the next.
#define BTN_CELL_KB     0
#define BTN_CELL_COG    1
#define BTN_CELL_ENV    2
#define BTN_CELL_EXIT   3
#define BTN_CELL_STEREO 4
#define BTN_CELL_RAY    6
#define BTN_CELL_AIM    8
#define BTN_CELL_PAD    10
#define BTN_CELL_HOST   12
// Native (PLAN 4.3): the 3D button's on face with a host-rendered pair, which
// says SBS or TB in place of 3D (its off face is the 3D button's own)
#define BTN_CELL_STEREO_SBS 13
#define BTN_CELL_STEREO_TB  14
// Native (lane bar-glare): Bring here
#define BTN_CELL_HERE   15
#define BTN_CELLS       16
#define BTN_ATLAS_COLS  16
#define BTN_ATLAS_ROWS  1
#define BTN_ATLAS_W     (BTN_ATLAS_COLS * BUTTON_TEX)
#define BTN_ATLAS_H     (BTN_ATLAS_ROWS * BUTTON_TEX)

// Where a cell starts in that texture, in texels from its first column and
// its first row as uploaded, which is the image rect's offset. 0 for a cell
// past the strip.
int buttonCellOrigin(int cell, int* outX, int* outY);

// The 3D button's face: its off face, or the on face for the 3D source in
// force (STEREO_SOURCE_*: Depth shows 3D, SBS and Top-bottom their own)
int barStereoCell(int source, int on);
// The 3D button's menu: its row at a height v of it (a STEREO_SOURCE_* or STEREO_PICK_OFF), -1 on its edge
int stereoPickRowAt(float u, float v);

// Writes one face, BUTTON_TEX square RGBA rows running top down the way a
// Bitmap does, into its cell of a copy of the whole texture kept in upload
// order. Flipped on the way, so it shows the right way up. 0 for a cell past
// the strip, which writes nothing.
int buttonCellPut(unsigned char* atlas, int cell, const unsigned char* face);

// Which affordance a point on a screen of that size is over, u and v across
// it from the top left. cornerSide is how big the corner brackets are drawn,
// in metres, and 0 where there are none, which lets the ray fall through to
// what is behind them. Corners are numbered 0 top left, 1 top right, 2 bottom
// left, 3 bottom right.
int hoverTest(float u, float v, float width, float height, float cornerSide, int* corner);
// Native (lane looks-160): whether a point of the picture is where a rounded corner (radius metres) shows nothing of
// it, and which corner (0 top left, 1 top right, 2 bottom left, 3 bottom right)
int cornerCutOff(float u, float v, float width, float height, float radius, int* corner);

// Native: how many of a picture's eyes a warp can draw where it goes: an image an eye of the app's own (own), or side by
// side in the video swapchain, which with a split may be one picture wide
int warpEyesFit(int eyes, int own, int chainWidth, int pictureWidth);

// Where the stand in screen hangs, square to the seat
XrPosef standInPose(void);

// The Room tab's lanes. A place along a track, 0 at the left end and 1 at the
// right, turned into the whole units the preference is stored in, and back,
// and the percent of the lane drawn beside it.
int laneUnits(float t, int min, int max);
float lanePlace(int units, int min, int max);
int lanePercent(int units, int min, int max);

// The settings panel's rows, one table for what is drawn, what takes a press
// and what a press sets. A row is a track to drag (steps, the places along it:
// each the unit its value is kept in or a sensible share of a value kept as a
// float) or a row of cells to press; option is the COG_OPTION_ its cells set,
// or -1 for a row with a setting of its own.
typedef struct CogRow {
    int steps;
    int cells;
    int option;
} CogRow;
int cogTabRowCount(int tab);
const CogRow* cogRowOf(int tab, int row);   // NULL for no such row
int cogRowIsTrack(int tab, int row);
int cogRowCells(int tab, int row);          // 0 for a track
int cogTrackSteps(int tab, int row);        // 0 for a row of cells
int cogRowOption(int tab, int row);         // COG_OPTION_*, or -1
// Where an option's row is, 0 when no tab has it
int cogOptionRow(int option, int* tab, int* row);
int cogOptionCells(int option);
// Native (lane sofa-seat): the Seat row's cells and what each stores (settings room_<env>_seat): Front, Back, or
// on a sofa Left, Middle, Right, Middle being the room's own seat
int cogSeatCells(int sides);
int cogSeatCellOf(int sides, int seat);
int cogSeatOfCell(int sides, int cell);

// What decides whether a row can do anything, filled from the session for the
// hit test and from the view for the drawing
typedef struct CogState {
    int headLocked;     // the screen locked to the head (Off or Follow are not)
    int inRoom;         // a room is up
    int roomResizable;  // and lets its picture be sized
    int curveOk;        // the runtime has a layer that curves
    int seatRows;       // native (lane seat-rows): rows of seats in the room up, 0 with none
    int seatSides;      // native (lane sofa-seat): they are left and right, the room's own between them
    int stereoOk;       // the stream has a stereo mode
    int stereoSource;   // STEREO_SOURCE_*
    int gun;            // the light gun's policy sets the pointer
    int cpuAllAlready;  // native (1.4.0): the session gave the client every CPU (Use all CPU cores is hidden)
    int hdrOn;          // native (lane hdr10): HDR is on (10-bit video greyed On; the PC's SDR brightness live)
    // Native (lane screens-160): what else keeps [screen] split from showing, and whether it does
    int headFollow;     // Head locked is on Follow
    int threeDOn;       // the 3D is on, with a stereo mode to show it
    int zoomed;         // the picture is zoomed past 100 %
    int split;          // [screen] split is not off
    int perAppOff;      // native (lane perapp-160): Remember per app is off
    int steamKbWhy;     // native (lane steamkb-160): COG_LIVE, or why Steam's keyboard can't be chosen (COG_DEAD_)
    int passWinWhy;     // native (lane pass-160): the same for the passthrough window
} CogState;
// Why a row can do nothing. COG_LIVE for one that can, and for every row of
// the Accessibility tab, which has rules of its own (xr_access.h).
#define COG_LIVE 0
#define COG_DEAD_NO_CURVE 1     // nothing to curve with
#define COG_DEAD_HEAD_LOCK 2    // needs the screen locked to the head
#define COG_DEAD_NOT_IN_ROOM 3  // not in a room
#define COG_DEAD_ONLY_IN_ROOM 4
#define COG_DEAD_BY_ROOM 5      // the room sets it
#define COG_DEAD_BY_GUN 6       // the light gun sets it
#define COG_DEAD_NO_3D 7        // the stream has no stereo mode
#define COG_DEAD_NO_DEPTH 8     // the PC draws the pair
#define COG_DEAD_NO_ROW 9
#define COG_DEAD_HIDDEN 10      // native (1.4.0): not drawn at all (Use all CPU cores with every CPU given)
#define COG_DEAD_GREYED 11      // native (lane hdr10): drawn greyed with its cells and their mark, no reason line
// Native (lane screens-160): [screen] split is for the flat 2D picture in the void or in passthrough
#define COG_DEAD_BY_3D 12       // not with the 3D on
#define COG_DEAD_BY_HEAD 13     // not with Head locked on, or on Follow
#define COG_DEAD_BY_ZOOM 14     // not zoomed in
#define COG_DEAD_BY_SPLIT 15    // not while the split shows
// Native (lane steamkb-160): Steam's keyboard
#define COG_DEAD_NO_STEAMVR 16  // the runtime is another one, or its OpenVR can't be had
#define COG_DEAD_KB_HEAD 18     // the head or the eyes point, and only ours can be typed on with them
#define COG_DEAD_NEEDS_PAIR 19  // native (lane depth3d-160): only for a pair the PC drew
// Native (lane pass-160): the passthrough window
#define COG_DEAD_ALL_PASSTHROUGH 20  // the passthrough environment is up
#define COG_DEAD_NO_PASSTHROUGH 21   // the runtime has none
int cogRowWhy(const CogState* state, int tab, int row);
// What keeps the split from showing, whatever its mode: COG_LIVE for nothing
int cogSplitWhy(const CogState* state);
// The tabs with a reset button, and whether a press on it does anything here
int cogTabHasReset(int tab);
int cogResetLive(const CogState* state, int tab);

// Native (1.3.4): the tab config.ini keeps and the panel's own. The file keeps
// the six names it always had, so an older release opens on a real tab: Room
// is written as screen and Controls as display, the tab its rows were on.
// display opens Picture, which has that tab's other rows.
#define COG_FILE_TABS 6
int cogTabFromFile(int fileTab);
int cogTabToFile(int tab);

// Native (1.3.4): the wheel speed's places along the Controls tab's track, the
// flat Settings page's own (percent). Where a speed's thumb sits (0..1, held
// to the ends), the nearest place to a point along it, and the place a step
// button goes to, which past either end is the speed it was.
extern const int SCROLL_STEP_PERCENT[COG_SCROLL_STEPS + 1];
float scrollTrackPlace(int percent);
int scrollTrackPercent(float t);
int scrollTrackStep(int percent, int dir);

// Where a row sits down the settings panel, as a fraction of its height, how
// far either side of that the row's hit band reaches, and how tall a row of
// cells is drawn, half of it. tab is one of the COG_TAB_ values.
float cogRowV(int tab, int row);
float cogRowHalf(int tab);
float cogCellHalf(int tab);

// How big a track's thumb is drawn, as a fraction of the panel's height,
// before it grows under the ray
float cogThumbSize(int tab);

// Which part of a track's row a point across the panel is on: the button at
// the left end that steps down, the one at the right that steps up, the run
// between them where a press jumps the thumb, or none of it
#define TRACK_PART_NONE 0
#define TRACK_PART_RUN 1
#define TRACK_PART_DOWN 2
#define TRACK_PART_UP 3
int cogTrackPart(float pu);

// A place along the run, 0 at its left end and 1 at its right, from a point
// across the panel and back
float cogRunPlace(float pu);
float cogRunU(float t);

// The step a press of a step button lands on, for a track of that many
// steps with the thumb at t: the next whole step that way, so a thumb a drag
// left between two goes to the nearer one in that direction. Held to the
// track's ends.
int cogStepIndex(float t, int steps, int dir);

// Whether a point on the settings panel is on the About tab's report button,
// or its Ko-fi button
int cogReportButtonAt(float pu, float pv);
// Native (lane a11y-tab): the tab bar's slots (COG_TAB_EDGE_*): the tab under a point across the
// panel (0..1; outside goes to the nearest end), and where a tab's slot starts and ends
int cogTabAt(float pu);
float cogTabLeft(int tab);
float cogTabRight(int tab);
int cogKofiButtonAt(float pu, float pv);
// Native (lane sentry-reports, 1.4.0): the About tab's Suggest a Feature, and Send Saved Reports (only
// there while reports wait)
int cogFeatureButtonAt(float pu, float pv);
int cogQueueButtonAt(float pu, float pv);

// Which part of the report sheet a point on it is over, one of the
// REPORT_ZONE_ values, u and v across the sheet from its top left
int reportZone(float u, float v);
// Native (lane sentry-reports): the sheet's buttons for a kind (REPORT_KIND_), a face (REPORT_FACE_) and
// whether the build can send, left to right as REPORT_ZONE_ values; the count (0 while busy). Four take
// the narrow slots, fewer the three wide ones (Cancel, Save, Save and zip of old).
int reportButtons(int kind, int face, int canSend, int zones[REPORT_BUTTONS_MAX]);
// The i-th of n buttons' left and right edges
void reportButtonSpan(int n, int i, float* l, float* r);
// reportZone for that sheet: the tabs (not for a Crash), See What's Sent (when it can send), the field
// and the buttons
int reportZoneFor(float u, float v, int kind, int face, int canSend);
// Native (lane sentry-reports, 1.4.0): a kind's chips (Suggest a Feature: Area; Report a Problem:
// Happened During; a Crash none), where the row's words end, and the i-th chip's edges
int reportChips(int kind);
float reportChipStart(int kind);
void reportChipSpan(int kind, int i, float* l, float* r);

// Which of the hand lock hint's two buttons a point on it is over, one of the
// HINT_ZONE_ values, u and v across the sheet from its top left
int handHintZone(float u, float v);

// Whether a point on the Ko-fi sheet is on its Close button, one of the
// KOFI_ZONE_ values, u and v across the sheet from its top left
int kofiSheetZone(float u, float v);

// The 3D tab's depth track. A separation, as a fraction of frame width, in the
// tenths of a percent the preference stores, which is also the step the track
// moves in, and back.
int separationUnits(float separation);
float separationOf(int units);

// Native (lane wave3-visual). The Room tab's Background dim: a percent held
// to its lane and its five percent steps, and the share of the environment's
// light that is left of it (1 at 0 percent, 0 at 100).
int bgDimClamp(int percent);
float bgDimKeep(int percent);
// 3D Eye Balance. The percent the preference stores as -1..1, and the share of
// one separation each eye is shifted by: left 1 + b, right 1 - b, so an even
// 0 is a whole separation each way, +1 is two in the left eye and none in the
// right, -1 the other way round, and the two always add up to two. The reach
// is the larger of the two, which the warp's search window is sized for.
// What lies behind everything else in the views, for the layer that holds it
// (a 16x16 image in a projection layer of its own, or the clear of the
// picture's). mode is BACKDROP_PASSTHROUGH, the cameras showing through, for
// which it is black at the dim's share of alpha, or BACKDROP_VOID, which is
// the void's colour taken down by the dim and opaque. Fills out with sRGB red,
// green, blue and alpha and returns 1 when a layer is wanted: not in a room
// (BACKDROP_NONE, which dims through the room's own shader), and not for a
// black void, which is what the runtime shows with nothing there.
#define BACKDROP_NONE 0
#define BACKDROP_PASSTHROUGH 1
#define BACKDROP_VOID 2
int backdropFor(int mode, int dimPercent, const float voidColor[3], float out[4]);
// One sRGB channel as the linear value a render target of an _SRGB format is
// cleared with to hold it
float srgbToLinear(float c);

float eyeBalanceOf(int percent);
void eyeShares(float balance, float* left, float* right);
float eyeShareReach(float balance);

// Which preset a separation in those units is, as its cell, or -1 when it is
// none of them. The three are in cell order. Balanced is tried first, so a
// default near an end that clamps another preset onto it still reads as
// Balanced.
int cogPresetAt(int units, const int presets[COG_PRESET_CELLS]);

// Native (PLAN 4.3): whether a 3D tab row can act. The 3D source row always
// can; the others need a stereo mode (stereoOk); and with a host-rendered pair
// (source not STEREO_SOURCE_DEPTH) the preset, the depth track and the depth
// model's six (Edge, Depth detail, Depth shape, Motion reset, Eye balance,
// Steady depth) have no depth to set, so only the convergence track, Swap eyes
// and the switch act. Swap eyes is for such a pair alone.
int cog3dRowLive(int stereoOk, int source, int row);

// Native (PLAN 4.3): the host-rendered pair's plain arithmetic, apart from the
// session so a desktop test can hold it. The eye shown for each view: eye 0 the
// left (or top) half, eye 1 the right (or bottom), and with eye_swap on the
// halves exchanged (0 and 1 only; anything else is eye 0).
int sbsEyeHalf(int eye, int swap);
// What one eye sees of a decoded frame of frameW x frameH: the whole frame for
// a half size pair (stretched back to the frame's shape), one eye's half for a
// full size one (side by side halves the width, top-bottom the height).
void sbsPictureSize(int source, int full, int frameW, int frameH, int* w, int* h);
// Native (lane detect-160): [screen] shape, the shape a squeezed picture is shown in (Moonlight XR's aspect override):
// as the PC sends it, or one of these
enum { PICTURE_SHAPE_SENT = 0, PICTURE_SHAPE_4_3, PICTURE_SHAPE_16_10, PICTURE_SHAPE_16_9, PICTURE_SHAPE_21_9,
       PICTURE_SHAPE_32_9, PICTURE_SHAPE_COUNT };
// The size a decoded frame of frameW x frameH is drawn and shown at, the one place every shape comes from: what one
// eye sees of it (sbsPictureSize, the whole frame with STEREO_SOURCE_DEPTH), or with whole a pair as it is with its 3D
// off, in the shape asked for. The shape is one eye's, and a pair shown whole is stretched as much. The side that
// grows does, so no pixel of the stream is lost, up to twice the frame's pixels and PICTURE_SHAPE_WIDEST across.
#define PICTURE_SHAPE_WIDEST 5120
void pictureShownSize(int shape, int source, int full, int whole, int frameW, int frameH, int* w, int* h);
// A point on the picture (0..1 each way) onto the left (top) eye's half of the
// frame, where the PC's pointer lives
void sbsPointerUv(int source, float* u, float* v);
// Native (lane picture-160): the source whose halves the picture on the screen is made of. A pair drawn for both
// eyes is one half each; with the 3D off the whole frame is the picture, the PC's desktop as it is (Moonlight XR's
// videoInputAspect and videoInputMatrix, for eyes other than 2), so there is no half: STEREO_SOURCE_DEPTH.
int pairShownSource(int stereoMode, int source, int eyes);
// The pixel rectangle of an eye's half in the decoded frame (x, y, w, h)
void sbsHalfRect(int source, int half, int frameW, int frameH, int rect[4]);
// Whether the letterbox detector runs and its crop applies: not on a
// host-rendered pair (stereoMode DEPTH_MODE_SBS), whose seam is no letterbox
int ambiBarDetectApplies(int detectSetting, int stereoMode);

// ---- zoom and pan (PLAN 4b.6) -----------------------------------------------------------
// A part of the picture fills the screen. The zoom is a whole percent (100 the
// whole picture), the pan the centre of what is shown, in whole percent of the
// picture across and down; a centre too near an edge is held where the part
// still fits. The part is a rectangle {x0, y0, w, h} in the picture's own uv
// (the screen's uv before the zoom, 0..1 each way), always the picture's shape.
// The picture is the whole frame, or with a host-rendered pair one eye's half
// of it, so the zoom is inside the half and the same rectangle serves a flat
// frame, either eye and the glow.
#define ZOOM_MIN_PCT 100
#define ZOOM_MAX_PCT 400
#define ZOOM_PAN_MIN 0
#define ZOOM_PAN_MAX 100
#define ZOOM_PAN_DEFAULT 50
// The part shown at a zoom and a centre, in picture uv
void zoomRect(int pct, int cxPct, int cyPct, float rect[4]);
// The rungs the zoom in and zoom out actions step through (100, 125, 150, 175,
// 200, 250, 300, 350, 400): the next rung above pct for dir > 0, below for
// dir < 0, 100 for 0. Stays on the end it reaches.
int zoomStepPct(int pct, int dir);
// A point of the screen (uv 0..1) onto the picture, through the part shown
void zoomPointerUv(const float rect[4], float* u, float* v);
// And back: where a picture point lies on the screen (outside 0..1 when the part
// shown does not hold it)
void zoomScreenUv(const float rect[4], float* u, float* v);
// The centre (whole percent) that zooming from oldPct to newPct leaves the
// picture point under the screen point (hitU, hitV) where it was, held where
// the part still fits. Pass 0.5, 0.5 to zoom about the middle of the view.
void zoomAnchorCentre(int oldPct, int oldCx, int oldCy, int newPct, float hitU, float hitV, int* newCx, int* newCy);
// What the screen shows of the decoded frame, in frame uv: the picture (the
// whole frame, or the left or top half for a host-rendered pair, source
// STEREO_SOURCE_SBS or TB; anything else is the whole frame) narrowed by the
// zoom's rect (NULL: not zoomed)
void videoShownRect(int source, const float* zoom, float out[4]);
// The same narrowed to the content inside the letterbox bars the detector found
// (crop: x0, y0, w, h in frame uv). Where nothing of the shown part is inside,
// the shown part itself.
void videoGlowRect(const float shown[4], const float crop[4], float out[4]);

// ---- the picture's crop (native, lane picture-160) ----------------------------------------
// A share cut off each edge of the picture (one eye's half with a pair), in whole percent, 0 to PICTURE_CROP_MAX,
// left, right, top, bottom. What is left fills the screen, which takes its shape, and the zoom is inside it.
#define PICTURE_CROP_MAX 25
// What is left of a w x h picture, in whole pixels: x, y, w, h
void pictureCropPx(int w, int h, const int pct[4], int px[4]);
// The part of the picture on the screen, through the zoom's rect inside the crop's, both x0, y0, w, h in uv
void pictureCropZoom(const float crop[4], const float zoom[4], float part[4]);
// The rect to draw the whole picture through, so that the crop's part of what is drawn is that part: the drawing
// stays the picture's size, and the crop is only where it is read from
void pictureCropDraw(const float crop[4], const float zoom[4], float draw[4]);

// How much of a room's screen the picture hangs at, in whole percent: inside
// the size row's lane where the room may be resized, and all of it where not
int roomScreenClamp(int percent, int resizable);

// Where a corner drag in a room leaves the picture: the size it started at,
// scaled by how far along the half diagonal the ray now reaches against how
// far it reached when the grab began, in the same whole percent and the same
// lane. Against the start rather than the corner, so taking hold of a bracket
// that hangs well outside a small picture does not throw the picture out to
// the ray.
int roomResizePercent(int startPercent, float startReach, float reach);

// ---- screen presets, bringing the screen here, lazy follow ----------------------------
// The Screen tab's presets: how far the screen is from the seat and how wide
// it is, in centimetres. Only those two: it stays in the direction it sits in
// (so its height scales with its distance, as the Distance track does), and
// its tilt, roll and curve stay as they were set.
#define LAYOUT_PRESET_DESK 0
#define LAYOUT_PRESET_COUCH 1
#define LAYOUT_PRESET_CINEMA 2
#define LAYOUT_PRESETS 3
typedef struct {
    int distanceCm;
    int widthCm;
} LayoutPreset;
LayoutPreset layoutPresetOf(int preset);

// Which preset a distance and width are, or -1: a centimetre or two either
// way still counts, since both went through a float on the way to the file
int layoutPresetAt(int distanceCm, int widthCm);

// Native (lane aspect-ratio): the screen's size (the Size row, the presets, [screen] width_cm, the
// placements kept per app) is the width a 16:9 picture of the same height has. A picture of another shape
// keeps that height: it is the size times this wide (21:9 about 1.31, 32:9 2, 4:3 0.75). 1 for no picture.
float layoutAspectWidthScale(int pictureWidth, int pictureHeight);
// Native (lane aspect-ratio): a real width held to what a screen may be at a picture k times a 16:9 one's width:
// its size in minSize..maxSize, and the real width itself too, since config.ini's width_cm (the real width, as
// older versions read it) has the same range. So a wide picture is at most maxSize wide at any size, and every
// launch shows the screen the file says.
float layoutAspectWidthHeld(float width, float k, float minSize, float maxSize);
// Native (lane aspect-ratio): a full-size side by side pair of 16:9 eyes is a 32:9 frame, the Super Ultrawide
// shape, and the 3D source alone decides which it is (nothing guesses from the shape). 1 when the source would
// split a frame of that shape or wider into two eyes, so the app can say how to see it as one 2D picture.
int sbsSplitsWidePicture(int source, int full, int frameWidth, int frameHeight);

// The way the head looks, as a unit vector, held to LAYOUT_GAZE_PITCH_MAX_DEG
// up or down so a glance at the ceiling does not take the screen there
#define LAYOUT_GAZE_PITCH_MAX_DEG 40.0f
Vec3 layoutGazeDir(XrQuaternionf head);

// The screen turned about the vertical to face the head, with its tilt and
// roll kept. Unchanged when it is nearly over or under the head.
XrQuaternionf layoutFaceHead(XrQuaternionf orientation, Vec3 screenPos, Vec3 headPos);

// "Bring here": the screen where the head looks, as far from the head as it
// was, facing it, the same size. Only its pose; the width is not touched.
XrPosef layoutBringHere(XrPosef screen, XrPosef head);

// The bar's Bring here button, a switch between the Screen tab's Desk preset
// and the placement the screen had before it went there. It never follows the
// head or the gaze: Desk and Cinema are applied exactly as the Screen tab's
// cells apply them, and "back" is the placement remembered, as it was. Which
// press comes next is read off the screen: at the Desk preset (the Desk cell
// shows its ring) the press goes back to the remembered placement, or to the
// Cinema preset when none is remembered; anywhere else the press remembers
// where the screen is and goes to Desk. So a move or resize while at Desk that
// takes it off the preset makes the next press remember that new placement.
#define BRING_TO_DESK 0
#define BRING_BACK 1
#define BRING_TO_CINEMA 2
// presetNow is layoutPresetAt of the screen as it is (-1 none); backValid
// whether a placement is remembered
int bringSwitchNext(int presetNow, int backValid);

// Where the screen is when it sits dir from the head, as far from it as it
// was, facing it with its tilt and roll kept
XrPosef layoutScreenAlong(XrPosef screen, Vec3 headPos, Vec3 dir);

// Lazy follow. The screen is world locked until the gaze is more than the
// leash from it in yaw or in pitch; then it eases after the gaze, a slerp over
// FOLLOW_EASE_SEC, and is world locked again where it lands. Directions are
// unit vectors from the head: screenDir to the screen's middle, gazeDir the way
// the head looks.
#define FOLLOW_EASE_SEC 0.6f
typedef struct {
    int easing;     // 1 from the moment the leash breaks until it lands
    float t;        // 0..1 along the ease
    Vec3 from;
    Vec3 to;
} FollowState;
void followReset(FollowState* st);
int followOutsideLeash(Vec3 screenDir, Vec3 gazeDir, float leashRad);
// Where the screen should be this frame, dt seconds on from the last. Not
// moving, it returns screenDir untouched. A gaze that moves on while it eases
// is chased: the ease starts again from where the screen is.
Vec3 followStep(FollowState* st, Vec3 screenDir, Vec3 gazeDir, float dt, float leashRad);

// Angular-size lock: the width that keeps a screen the same size in the view
// after it has been pushed or pulled from distFrom to distNow metres from the
// head, held to the widths a screen may have
float layoutAngularWidth(float width, float distFrom, float distNow, float minWidth, float maxWidth);

// How big a corner bracket on a room's picture is drawn, in metres, for a
// picture that far from the seat: whatever size looks the same as a bracket
// on the stand in screen, so a picture on a far wall or shrunk to a quarter
// still has corners the size of the ones outside a room
float roomCornerSide(float distance);

#endif
