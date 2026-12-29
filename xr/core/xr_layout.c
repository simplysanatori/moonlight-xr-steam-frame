// Which handle a point is over, the stand in screen the panels hang against
// in a room, where the bar's row hangs under the picture, and the settings
// panel's tracks and presets. No GL and no context, so the host tests reach
// all of it.
#include <stdlib.h>
#include <string.h>

#include "xr_access.h"
#include "xr_layout.h"
#include "xr_motionaim.h"
#include "xr_shared.h"

// Native (lane bar-glare): whether a point on a frame that size, u and v
// across it from the top left, is inside the bar's row: from the outer edge of
// the leftmost button's zone to that of the rightmost, and from the frame's
// bottom edge down as far as the buttons' zones reach
int barRowHolds(float u, float v, float width, float height) {
    float left = 0.0f, right = 0.0f, below = 0.0f;
    for (int slot = 0; slot < BAR_SLOTS; slot++) {
        Vec3 local;
        float side;
        barSlotPlacement(slot, width, height, &local, &side);
        float half = side * HOVER_MARGIN * 0.5f;
        if (local.x - half < left) left = local.x - half;
        if (local.x + half > right) right = local.x + half;
        if (half - local.y > below) below = half - local.y;
    }
    float x = (u - 0.5f) * width;
    float y = (0.5f - v) * height;
    return x > left && x < right && y < -height * 0.5f && -y < below;
}

int warpEyesFit(int eyes, int own, int chainWidth, int pictureWidth) {
    return !own && chainWidth < eyes * pictureWidth ? 1 : eyes;
}

int cornerCutOff(float u, float v, float width, float height, float radius, int* corner) {
    if (radius <= 0.0f || u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
        return 0;
    }
    int right = u > 0.5f, bottom = v > 0.5f;
    float x = radius - (right ? 1.0f - u : u) * width, y = radius - (bottom ? 1.0f - v : v) * height;
    if (x <= 0.0f || y <= 0.0f || x * x + y * y <= radius * radius) {
        return 0;
    }
    *corner = (bottom ? 2 : 0) + right;
    return 1;
}

int hoverTest(float u, float v, float width, float height, float cornerSide, int* corner) {
    if (cornerSide > 0.0f) {
        // Centred where the bracket is drawn, which is a half bracket outside
        // the corner in both axes, with the same reach each way as before
        float reachM = cornerSide * CORNER_HOVER * 0.5f;
        float cu = reachM / width;
        float cv = reachM / height;
        float outU = cornerSide * 0.5f / width;
        float outV = cornerSide * 0.5f / height;

        // Native (lane beam-streak): over the picture only CORNER_INSIDE of a bracket
        float inU = cornerSide * CORNER_INSIDE / width;
        float inV = cornerSide * CORNER_INSIDE / height;
        int left = fabsf(u + outU) < cu && u < inU;
        int right = fabsf(u - (1.0f + outU)) < cu && u > 1.0f - inU;
        int top = fabsf(v + outV) < cv && v < inV;
        int bottom = fabsf(v - (1.0f + outV)) < cv && v > 1.0f - inV;
        if ((left || right) && (top || bottom)) {
            *corner = (top ? 0 : 2) + (right ? 1 : 0);
            return HOVER_CORNER;
        }
    }

    if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
        return HOVER_SCREEN;
    }

    // The move bar sits under the bottom edge, so v runs past 1 here
    float barU = BAR_WIDTH_FRAC * BAR_HOVER * 0.5f;
    float reach = (BAR_GAP_FRAC + BAR_HEIGHT_FRAC * 3.0f) * width / height;
    if (v > 1.0f && v < 1.0f + reach && fabsf(u - 0.5f) < barU) {
        return HOVER_BAR;
    }
    // Native (lane bar-glare): and so is the rest of its row, end to end and
    // as deep as the buttons reach, where no button claims it: under the pill,
    // under and between the buttons, a hidden button's place. That was the
    // picture's margin, which counts as merely near something, and an awake
    // controller in the other hand with its ray on the picture took the
    // pointer from the one aimed along the bar: its beam ran across the
    // middle of the picture, the bar hid and the PC's cursor jumped.
    if (v > 1.0f && barRowHolds(u, v, width, height)) {
        return HOVER_BAR;
    }

    // Beyond the picture the ray still draws out to a margin, so it does not
    // blink out on the way to the handles underneath
    if (u > -HALO_FRAC && u < 1.0f + HALO_FRAC && v > -HALO_FRAC && v < 1.0f + HALO_FRAC) {
        return HOVER_HALO;
    }

    return HOVER_NONE;
}

// Straight ahead at eye level, facing back at the seat the way the picture
// faces the viewer, which is the pose the screen starts at outside a room
XrPosef standInPose(void) {
    XrPosef pose;
    memset(&pose, 0, sizeof(pose));
    pose.orientation.w = 1.0f;
    pose.position.z = -STAND_IN_DISTANCE_M;
    return pose;
}

// How far the middle of the bar is from the seat on the stand in, for a
// picture of that shape
static float standInBarDistance(float aspect) {
    float drop = STAND_IN_WIDTH_M * (aspect * 0.5f + BAR_DROP_FRAC);
    return sqrtf(STAND_IN_DISTANCE_M * STAND_IN_DISTANCE_M + drop * drop);
}

// The bar's row hangs a share of the frame's width under the edge, so its
// distance, and with it the width wanted, moves a little with the width. Each
// round moves it a twentieth as far as the last, so four leave nothing over.
float barFrameWidth(Vec3 bottomMid, Vec3 down, float aspect) {
    float perMetre = STAND_IN_WIDTH_M / standInBarDistance(aspect);
    float width = perMetre * sqrtf(vecDot(bottomMid, bottomMid));
    for (int i = 0; i < 4; i++) {
        float drop = BAR_DROP_FRAC * width;
        Vec3 bar = { bottomMid.x + down.x * drop, bottomMid.y + down.y * drop,
                     bottomMid.z + down.z * drop };
        width = perMetre * sqrtf(vecDot(bar, bar));
    }
    return width;
}

BarFrame roomBarFrame(XrPosef picture, float pictureHeight, float aspect) {
    Vec3 downLocal = { 0.0f, -1.0f, 0.0f };
    Vec3 down = quatRotate(picture.orientation, downLocal);
    float half = pictureHeight * 0.5f;
    Vec3 bottomMid = { picture.position.x + down.x * half, picture.position.y + down.y * half,
                       picture.position.z + down.z * half };

    BarFrame frame;
    memset(&frame, 0, sizeof(frame));
    frame.width = barFrameWidth(bottomMid, down, aspect);
    frame.height = frame.width * aspect;
    // Up from the picture's bottom edge by half its own height, in the
    // picture's plane, so the two bottom edges are one
    float up = frame.height * 0.5f;
    frame.pose.orientation = picture.orientation;
    frame.pose.position.x = bottomMid.x - down.x * up;
    frame.pose.position.y = bottomMid.y - down.y * up;
    frame.pose.position.z = bottomMid.z - down.z * up;
    return frame;
}

// Out from the middle in the order the buttons are added, the pill between
// the first pair: the picker and the cog, then the exit and keyboard
// buttons, then gamepad mode and the ray, then head aim and the 3D, and on
// the right past the 3D the Host sheet's. Bring here takes head aim's place
// on the left (lane bar-glare), the two never showing together.
void barSlotPlacement(int slot, float width, float height, Vec3* outLocal, float* outSide) {
    static const int OUT[BAR_SLOTS] = { 0, 0, 1, 1, 2, 3, 2, 3, 4, 3 };
    static const int LEFT[BAR_SLOTS] = { 1, 0, 0, 1, 1, 1, 0, 0, 0, 1 };
    if (slot < 0 || slot >= BAR_SLOTS) {
        slot = BAR_SLOT_ENV;
    }
    float side = width * (slot == BAR_SLOT_ENV ? ENV_BUTTON_FRAC : COG_BUTTON_FRAC);
    float gap = width * ENV_GAP_FRAC;
    float x = width * BAR_WIDTH_FRAC * 0.5f + gap + side * 0.5f + OUT[slot] * (side + gap);
    outLocal->x = LEFT[slot] ? -x : x;
    outLocal->y = -(height * 0.5f + width * BAR_DROP_FRAC);
    outLocal->z = 0.005f;
    *outSide = side;
}

int barSlotHit(int slot, float u, float v, float width, float height) {
    Vec3 local;
    float side;
    barSlotPlacement(slot, width, height, &local, &side);
    float cu = 0.5f + local.x / width;
    float cv = 0.5f - local.y / height;
    float halfU = side * HOVER_MARGIN * 0.5f / width;
    float halfV = side * HOVER_MARGIN * 0.5f / height;
    return fabsf(u - cu) < halfU && fabsf(v - cv) < halfV;
}

_Static_assert(BTN_CELLS <= BTN_ATLAS_COLS * BTN_ATLAS_ROWS, "a cell for every button face");

int buttonCellOrigin(int cell, int* outX, int* outY) {
    if (cell < 0 || cell >= BTN_CELLS) {
        *outX = 0;
        *outY = 0;
        return 0;
    }
    *outX = (cell % BTN_ATLAS_COLS) * BUTTON_TEX;
    *outY = (cell / BTN_ATLAS_COLS) * BUTTON_TEX;
    return 1;
}

int cog3dRowLive(int stereoOk, int source, int row) {
    if (row == COG_ROW3D_SOURCE) {
        return 1;
    }
    if (!stereoOk) {
        return 0;
    }
    if (source != STEREO_SOURCE_DEPTH) {
        // A pair the PC drew has no depth model behind it: the preset, the
        // depth track and the six depth-model rows (Edge, Depth detail,
        // Depth shape, Motion reset, Eye balance, Steady depth) have nothing
        // to set
        return row == COG_ROW3D_CONVERGENCE || row == COG_ROW3D_SWITCH || row == COG_ROW3D_SWAP;
    }
    return row != COG_ROW3D_SWAP;
}

int sbsEyeHalf(int eye, int swap) {
    int e = eye == 1 ? 1 : 0;
    return swap ? 1 - e : e;
}

void sbsPictureSize(int source, int full, int frameW, int frameH, int* w, int* h) {
    *w = frameW;
    *h = frameH;
    if (!full) {
        return;
    }
    if (source == STEREO_SOURCE_TB) {
        *h = frameH / 2 > 0 ? frameH / 2 : 1;
    }
    else {
        *w = frameW / 2 > 0 ? frameW / 2 : 1;
    }
}

void pictureShownSize(int shape, int source, int full, int whole, int frameW, int frameH, int* w, int* h) {
    int eyeW = frameW, eyeH = frameH;
    if (source != STEREO_SOURCE_DEPTH) sbsPictureSize(source, full, frameW, frameH, &eyeW, &eyeH);
    *w = whole ? frameW : eyeW;
    *h = whole ? frameH : eyeH;
    // 21:9 screens are 64:27 or a little wider (3440x1440, 3840x1600)
    static const double SHAPES[PICTURE_SHAPE_COUNT] = { 0.0, 4.0 / 3.0, 16.0 / 10.0, 16.0 / 9.0, 64.0 / 27.0, 32.0 / 9.0 };
    if (shape <= PICTURE_SHAPE_SENT || shape >= PICTURE_SHAPE_COUNT || eyeW <= 0 || eyeH <= 0) {
        return;
    }
    double k = SHAPES[shape] * eyeH / eyeW;
    if (fabs(k - 1.0) < 0.02) {
        return;   // in that shape already, as such sizes are rounded
    }
    double across = k > 1.0 ? k : 1.0, down = k > 1.0 ? 1.0 : 1.0 / k;
    double held = fmin(1.0, sqrt(2.0 / (across * down)));
    held = fmin(held, fmax(1.0, (double)PICTURE_SHAPE_WIDEST / frameW) / across);
    *w = (int)lround(*w * across * held);
    *h = (int)lround(*h * down * held);
}

void sbsPointerUv(int source, float* u, float* v) {
    if (source == STEREO_SOURCE_TB) {
        *v *= 0.5f;
    }
    else if (source == STEREO_SOURCE_SBS) {
        *u *= 0.5f;
    }
}

int pairShownSource(int stereoMode, int source, int eyes) {
    return stereoMode == DEPTH_MODE_SBS && eyes == 2 ? source : STEREO_SOURCE_DEPTH;
}

void sbsHalfRect(int source, int half, int frameW, int frameH, int rect[4]) {
    int h = half == 1 ? 1 : 0;
    if (source == STEREO_SOURCE_TB) {
        int eh = frameH / 2;
        rect[0] = 0;
        rect[1] = h * eh;
        rect[2] = frameW;
        rect[3] = eh;
    }
    else {
        int ew = frameW / 2;
        rect[0] = h * ew;
        rect[1] = 0;
        rect[2] = ew;
        rect[3] = frameH;
    }
}

static float clampUnit(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

void zoomRect(int pct, int cxPct, int cyPct, float rect[4]) {
    if (pct < ZOOM_MIN_PCT) pct = ZOOM_MIN_PCT;
    if (pct > ZOOM_MAX_PCT) pct = ZOOM_MAX_PCT;
    float s = 100.0f / (float)pct;
    float cx = clampUnit((float)cxPct, ZOOM_PAN_MIN, ZOOM_PAN_MAX) * 0.01f;
    float cy = clampUnit((float)cyPct, ZOOM_PAN_MIN, ZOOM_PAN_MAX) * 0.01f;
    rect[0] = clampUnit(cx - 0.5f * s, 0.0f, 1.0f - s);
    rect[1] = clampUnit(cy - 0.5f * s, 0.0f, 1.0f - s);
    rect[2] = s;
    rect[3] = s;
}

int zoomStepPct(int pct, int dir) {
    static const int RUNGS[] = { 100, 125, 150, 175, 200, 250, 300, 350, 400 };
    const int n = (int)(sizeof(RUNGS) / sizeof(RUNGS[0]));
    if (dir == 0) {
        return ZOOM_MIN_PCT;
    }
    if (dir > 0) {
        for (int i = 0; i < n; i++) {
            if (RUNGS[i] > pct) return RUNGS[i];
        }
        return RUNGS[n - 1];
    }
    for (int i = n - 1; i >= 0; i--) {
        if (RUNGS[i] < pct) return RUNGS[i];
    }
    return RUNGS[0];
}

void zoomPointerUv(const float rect[4], float* u, float* v) {
    *u = rect[0] + *u * rect[2];
    *v = rect[1] + *v * rect[3];
}

void zoomScreenUv(const float rect[4], float* u, float* v) {
    *u = (*u - rect[0]) / rect[2];
    *v = (*v - rect[1]) / rect[3];
}

// One axis of the above: the centre (whole percent) that puts the picture
// point at p under the screen point at hit, for a part s of the picture wide.
// A part that would touch or pass an edge is stored as the edge's own centre
// (0 or 100), which holds it exactly there; the rest are rounded.
static int anchorAxis(float p, float hit, float s) {
    if (s >= 1.0f) {
        return ZOOM_PAN_DEFAULT;
    }
    float x0 = p - hit * s;
    if (x0 <= 1e-4f) {
        return ZOOM_PAN_MIN;
    }
    if (x0 >= 1.0f - s - 1e-4f) {
        return ZOOM_PAN_MAX;
    }
    return (int)floorf((x0 + 0.5f * s) * 100.0f + 0.5f);
}

void zoomAnchorCentre(int oldPct, int oldCx, int oldCy, int newPct, float hitU, float hitV, int* newCx, int* newCy) {
    float was[4];
    zoomRect(oldPct, oldCx, oldCy, was);
    float s = 100.0f / (float)(newPct < ZOOM_MIN_PCT ? ZOOM_MIN_PCT : (newPct > ZOOM_MAX_PCT ? ZOOM_MAX_PCT : newPct));
    *newCx = anchorAxis(was[0] + hitU * was[2], hitU, s);
    *newCy = anchorAxis(was[1] + hitV * was[3], hitV, s);
}

void videoShownRect(int source, const float* zoom, float out[4]) {
    float pic[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    if (source == STEREO_SOURCE_SBS) {
        pic[2] = 0.5f;
    }
    else if (source == STEREO_SOURCE_TB) {
        pic[3] = 0.5f;
    }
    if (zoom == NULL) {
        memcpy(out, pic, sizeof(pic));
        return;
    }
    out[0] = pic[0] + zoom[0] * pic[2];
    out[1] = pic[1] + zoom[1] * pic[3];
    out[2] = zoom[2] * pic[2];
    out[3] = zoom[3] * pic[3];
}

void pictureCropPx(int w, int h, const int pct[4], int px[4]) {
    int cut[4];
    for (int i = 0; i < 4; i++) {
        int p = pct[i] < 0 ? 0 : (pct[i] > PICTURE_CROP_MAX ? PICTURE_CROP_MAX : pct[i]);
        cut[i] = ((i < 2 ? w : h) * p + 50) / 100;
    }
    px[0] = cut[0];
    px[1] = cut[2];
    px[2] = w - cut[0] - cut[1] > 0 ? w - cut[0] - cut[1] : 1;
    px[3] = h - cut[2] - cut[3] > 0 ? h - cut[2] - cut[3] : 1;
}

void pictureCropZoom(const float crop[4], const float zoom[4], float part[4]) {
    for (int i = 0; i < 2; i++) {
        part[i] = crop[i] + zoom[i] * crop[i + 2];
        part[i + 2] = zoom[i + 2] * crop[i + 2];
    }
}

void pictureCropDraw(const float crop[4], const float zoom[4], float draw[4]) {
    for (int i = 0; i < 2; i++) {
        draw[i] = crop[i] * (1.0f - zoom[i + 2]) + zoom[i] * crop[i + 2];
        draw[i + 2] = zoom[i + 2];
    }
}

void videoGlowRect(const float shown[4], const float crop[4], float out[4]) {
    float x0 = shown[0] > crop[0] ? shown[0] : crop[0];
    float y0 = shown[1] > crop[1] ? shown[1] : crop[1];
    float x1 = shown[0] + shown[2] < crop[0] + crop[2] ? shown[0] + shown[2] : crop[0] + crop[2];
    float y1 = shown[1] + shown[3] < crop[1] + crop[3] ? shown[1] + shown[3] : crop[1] + crop[3];
    // Under a texel of the 32 square sample is nothing to average
    if (x1 - x0 < 1.0f / 32.0f || y1 - y0 < 1.0f / 32.0f) {
        memcpy(out, shown, 4 * sizeof(float));
        return;
    }
    out[0] = x0;
    out[1] = y0;
    out[2] = x1 - x0;
    out[3] = y1 - y0;
}

int ambiBarDetectApplies(int detectSetting, int stereoMode) {
    return detectSetting && stereoMode != DEPTH_MODE_SBS;
}

int barStereoCell(int source, int on) {
    if (!on) {
        return BTN_CELL_STEREO;
    }
    return source == STEREO_SOURCE_SBS ? BTN_CELL_STEREO_SBS
            : source == STEREO_SOURCE_TB ? BTN_CELL_STEREO_TB : BTN_CELL_STEREO + 1;
}

int stereoPickRowAt(float u, float v) {
    float x = u * STEREO_PICK_TEX_W, y = v * STEREO_PICK_TEX_H - STEREO_PICK_PAD;
    if (x < STEREO_PICK_PAD || x > STEREO_PICK_TEX_W - STEREO_PICK_PAD || y < 0.0f
            || y >= STEREO_PICK_ROWS * STEREO_PICK_ROW_H) {
        return -1;
    }
    return (int)(y / STEREO_PICK_ROW_H);
}

int buttonCellPut(unsigned char* atlas, int cell, const unsigned char* face) {
    int x, y;
    if (atlas == NULL || face == NULL || !buttonCellOrigin(cell, &x, &y)) {
        return 0;
    }
    const size_t row = (size_t)BUTTON_TEX * 4;
    for (int r = 0; r < BUTTON_TEX; r++) {
        unsigned char* dst = atlas + ((size_t)(y + BUTTON_TEX - 1 - r) * BTN_ATLAS_W + x) * 4;
        memcpy(dst, face + row * r, row);
    }
    return 1;
}

// Snapped to whole units, so the thumb shows exactly what gets written when
// the drag ends, and never off either end
int laneUnits(float t, int min, int max) {
    if (t < 0.0f) {
        t = 0.0f;
    }
    if (t > 1.0f) {
        t = 1.0f;
    }
    return min + (int)roundf(t * (float)(max - min));
}

float lanePlace(int units, int min, int max) {
    if (max <= min) {
        return 0.0f;
    }
    float t = (float)(units - min) / (float)(max - min);
    return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

// The readout is where the thumb sits rather than the value itself: a
// brightness running past what the room was baked at reading over a hundred
// percent is more confusing than useful
int lanePercent(int units, int min, int max) {
    return (int)roundf(lanePlace(units, min, max) * 100.0f);
}

// Rounded rather than cut, so a value that went through a float comes back
// to the unit it started as. Not held to the track: the debug property can
// ask for more than the track shows.
int separationUnits(float separation) {
    return (int)roundf(separation * 1000.0f);
}

float separationOf(int units) {
    return units * 0.001f;
}

int bgDimClamp(int percent) {
    int steps = (percent + BG_DIM_STEP / 2) / BG_DIM_STEP;
    if (percent < 0) {
        steps = 0;
    }
    int units = steps * BG_DIM_STEP;
    return units < BG_DIM_MIN ? BG_DIM_MIN : (units > BG_DIM_MAX ? BG_DIM_MAX : units);
}

float bgDimKeep(int percent) {
    int p = percent < BG_DIM_MIN ? BG_DIM_MIN : (percent > BG_DIM_MAX ? BG_DIM_MAX : percent);
    return 1.0f - (float)p / 100.0f;
}

float srgbToLinear(float c) {
    c = c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c);
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

int backdropFor(int mode, int dimPercent, const float voidColor[3], float out[4]) {
    float keep = bgDimKeep(dimPercent);
    if (mode == BACKDROP_PASSTHROUGH) {
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = 1.0f - keep;
        return 1;
    }
    if (mode == BACKDROP_VOID) {
        for (int i = 0; i < 3; i++) {
            float c = voidColor != NULL ? voidColor[i] : 0.0f;
            out[i] = (c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c)) * keep;
        }
        out[3] = 1.0f;
        return out[0] > 0.0f || out[1] > 0.0f || out[2] > 0.0f;
    }
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    return 0;
}

float eyeBalanceOf(int percent) {
    int p = percent < EYE_BALANCE_MIN ? EYE_BALANCE_MIN : (percent > EYE_BALANCE_MAX ? EYE_BALANCE_MAX : percent);
    return (float)p / 100.0f;
}

void eyeShares(float balance, float* left, float* right) {
    float b = balance < -1.0f ? -1.0f : (balance > 1.0f ? 1.0f : balance);
    *left = 1.0f + b;
    *right = 1.0f - b;
}

float eyeShareReach(float balance) {
    float b = balance < 0.0f ? -balance : balance;
    return 1.0f + (b > 1.0f ? 1.0f : b);
}

int cogPresetAt(int units, const int presets[COG_PRESET_CELLS]) {
    static const int order[COG_PRESET_CELLS] = {
        COG_PRESET_BALANCED, COG_PRESET_COMFORT, COG_PRESET_STRONG
    };
    for (int i = 0; i < COG_PRESET_CELLS; i++) {
        if (presets[order[i]] == units) {
            return order[i];
        }
    }
    return -1;
}

int roomScreenClamp(int percent, int resizable) {
    if (!resizable || percent > ROOM_SCREEN_MAX) {
        return ROOM_SCREEN_MAX;
    }
    return percent < ROOM_SCREEN_MIN ? ROOM_SCREEN_MIN : percent;
}

// Whole percent, so a drag moves in the steps the size row does and what the
// picture shows is what gets written when the hand lets go. A reach at or
// behind the centre is held a little in front of it, the way the free resize
// holds its scale.
int roomResizePercent(int startPercent, float startReach, float reach) {
    if (startReach < 0.05f) {
        startReach = 0.05f;
    }
    if (reach < 0.05f) {
        reach = 0.05f;
    }
    float wanted = (float)startPercent * reach / startReach;
    if (wanted < (float)ROOM_SCREEN_MIN) {
        return ROOM_SCREEN_MIN;
    }
    if (wanted > (float)ROOM_SCREEN_MAX) {
        return ROOM_SCREEN_MAX;
    }
    return (int)roundf(wanted);
}

float roomCornerSide(float distance) {
    return CORNER_FRAC * STAND_IN_WIDTH_M * distance / STAND_IN_DISTANCE_M;
}

// ---- the settings panel's rows ----

#define TRACK(steps) { (steps), 0, -1 }
#define CELLS(n) { 0, (n), -1 }
#define OPTION(o, n) { 0, (n), (o) }

// Tenths of a metre out, five centimetres up, two and a half degrees of tilt
// and six of roll, which both step clear of the snap to level either side of
// it, a twentieth of the curve, tenths of a metre wide (in a room whole
// percent of the room's screen, xr_ui.c cogStepTrack)
static const CogRow SCREEN_ROWS[COG_SCREEN_ROW_COUNT] = {
    [COG_SLIDER_DISTANCE] = TRACK(78),
    [COG_SLIDER_HEIGHT] = TRACK(80),
    [COG_SLIDER_TILT] = TRACK(32),
    [COG_SLIDER_ROTATE] = TRACK(30),
    [COG_SLIDER_CURVE] = TRACK(20),
    [COG_SLIDER_SIZE] = TRACK(72),
    [COG_SCREEN_ROW_PRESET] = CELLS(COG_SCREEN_PRESET_CELLS),
    [COG_SCREEN_ROW_HEAD_LOCK] = OPTION(COG_OPTION_HEAD_LOCK, COG_HEAD_LOCK_CELLS),
    [COG_SCREEN_ROW_PER_APP] = CELLS(COG_SCREEN_PER_APP_CELLS),
    [COG_SCREEN_ROW_PER_APP_LOOK] = OPTION(COG_OPTION_PER_APP_LOOK, COG_PER_APP_LOOK_CELLS),   // native (lane perapp-160)
    [COG_SCREEN_ROW_LOCK] = CELLS(COG_SCREEN_LOCK_CELLS),
    [COG_SCREEN_ROW_VR_RATE] = OPTION(COG_OPTION_VR_RATE, COG_VR_RATE_CELLS),   // native (lane vrrate)
};

// The lanes in five unit steps
static const CogRow ROOM_ROWS[COG_ROOM_ROW_COUNT] = {
    [COG_ROOM_ROW_BG_DIM] = TRACK((BG_DIM_MAX - BG_DIM_MIN) / BG_DIM_STEP),
    [COG_ROOM_ROW_GLOW] = OPTION(COG_OPTION_AMBILIGHT, COG_AMBI_CELLS),
    [COG_ROOM_ROW_GLOW_LEVEL] = TRACK(20),
    [COG_ROOM_ROW_GLOW_SPREAD] = TRACK((GLOW_SPREAD_MAX - GLOW_SPREAD_MIN) / GLOW_SPREAD_STEP),
    [COG_ROOM_ROW_BRIGHTNESS] = TRACK((ROOM_BRIGHTNESS_MAX - ROOM_BRIGHTNESS_MIN) / 5),
    [COG_ROOM_ROW_LIGHT] = OPTION(COG_OPTION_ROOM_LIGHT, COG_ROOM_LIGHT_CELLS),
    [COG_ROOM_ROW_LIGHT_LEVEL] = TRACK((ROOM_LIGHT_MAX - ROOM_LIGHT_MIN) / 5),
    [COG_ROOM_ROW_SEAT] = OPTION(COG_OPTION_SEAT, COG_SEAT_CELLS),
    [COG_ROOM_ROW_LIGHTER] = OPTION(COG_OPTION_LIGHTER_ROOMS, COG_LIGHTER_ROOMS_CELLS),   // native (lane depth3d-160)
    [COG_ROOM_ROW_PASSWIN] = OPTION(COG_OPTION_PASSWIN, COG_PASSWIN_CELLS),   // native (lane pass-160)
};

// The picture's in whole units, the ones each value is kept in and its readout
// shows
static const CogRow DISPLAY_ROWS[COG_PICTURE_ROW_COUNT] = {
    [PICTURE_BRIGHTNESS] = TRACK(PICTURE_BRIGHTNESS_MAX - PICTURE_BRIGHTNESS_MIN),
    [PICTURE_CONTRAST] = TRACK(PICTURE_CONTRAST_MAX - PICTURE_CONTRAST_MIN),
    [PICTURE_GAMMA] = TRACK(PICTURE_GAMMA_MAX - PICTURE_GAMMA_MIN),
    [PICTURE_SATURATION] = TRACK(PICTURE_SATURATION_MAX - PICTURE_SATURATION_MIN),
    [COG_PICTURE_ROW_SHARPEN] = OPTION(COG_OPTION_SHARPEN, COG_SHARPEN_CELLS),
    [COG_PICTURE_ROW_SUPERSAMPLE] = OPTION(COG_OPTION_SUPERSAMPLE, COG_SUPERSAMPLE_CELLS),
    [COG_PICTURE_ROW_FOVEATED] = OPTION(COG_OPTION_FOVEATED, COG_FOVEATED_CELLS),
    [COG_PICTURE_ROW_STATS] = OPTION(COG_OPTION_STATS, COG_STATS_CELLS),
    [COG_PICTURE_ROW_STATS_POS] = OPTION(COG_OPTION_STATS_POS, COG_STATS_POS_CELLS),   // native (lane stats-view)
    [COG_PICTURE_ROW_NOTICES] = OPTION(COG_OPTION_NOTICES, COG_NOTICES_CELLS),
    [COG_PICTURE_ROW_START_IN] = OPTION(COG_OPTION_START_IN, COG_START_IN_CELLS),
    [COG_PICTURE_ROW_FLAT_WINDOW] = OPTION(COG_OPTION_FLAT_WINDOW, COG_FLAT_WINDOW_CELLS),
    [COG_PICTURE_ROW_TEN_BIT] = OPTION(COG_OPTION_TEN_BIT, COG_TEN_BIT_CELLS),   // native (lane hdr10)
    [COG_PICTURE_ROW_HDR] = OPTION(COG_OPTION_HDR, COG_HDR_CELLS),
    [COG_PICTURE_ROW_HDR_WHITE] = TRACK(COG_HDR_WHITE_UNIT_MAX - COG_HDR_WHITE_UNIT_AUTO),
    [COG_PICTURE_ROW_HDR_BLACK] = TRACK(COG_HDR_BLACK_UNIT_MAX - COG_HDR_BLACK_UNIT_MIN),
    [COG_PICTURE_ROW_HDR_SATURATION] = TRACK(COG_HDR_SAT_UNIT_MAX - COG_HDR_SAT_UNIT_MIN),
    [COG_PICTURE_ROW_HOTSPOT] = OPTION(COG_OPTION_HOTSPOT, COG_HOTSPOT_CELLS),   // native (lane flatfix2)
    [COG_PICTURE_ROW_SPLIT] = OPTION(COG_OPTION_SPLIT, COG_SPLIT_CELLS),   // native (lane screens-160)
    [COG_PICTURE_ROW_CPU_CORES] = OPTION(COG_OPTION_CPU_CORES, COG_CPU_CORES_CELLS),
};

// The tenths of a percent the depth is kept in, whole percent of convergence,
// then the depth model's five in the steps they are stored in
static const CogRow DEPTH_ROWS[COG_ROW3D_COUNT] = {
    [COG_ROW3D_SWITCH] = CELLS(COG_STEREO_CELLS),
    [COG_ROW3D_SOURCE] = CELLS(COG_SOURCE_CELLS),
    [COG_ROW3D_MODEL] = CELLS(COG_MODEL_CELLS),
    [COG_ROW3D_PRESET] = CELLS(COG_PRESET_CELLS),
    [COG_ROW3D_SEPARATION] = TRACK(COG_SEP_STEPS),
    [COG_ROW3D_CONVERGENCE] = TRACK(100),
    [COG_ROW3D_EDGE] = TRACK(COG_EDGE_STEPS),
    [COG_ROW3D_DETAIL] = TRACK(COG_DEPTH_STEPS),
    [COG_ROW3D_SHAPE] = TRACK(COG_DEPTH_STEPS),
    [COG_ROW3D_MOTION] = TRACK(COG_MOTION_STEPS),
    [COG_ROW3D_BALANCE] = TRACK(COG_BALANCE_STEPS),
    [COG_ROW3D_STEADY] = OPTION(COG_OPTION_STEADY_DEPTH, COG_STEADY_DEPTH_CELLS),   // native (lane depth3d-160)
    [COG_ROW3D_SWAP] = OPTION(COG_OPTION_SWAP_EYES, COG_SWAP_EYES_CELLS),
};

static const CogRow CONTROLS_ROWS[COG_CONTROLS_ROW_COUNT] = {
    [COG_CONTROLS_ROW_MODE] = OPTION(COG_OPTION_GAMEPAD, COG_GAMEPAD_CELLS),
    [COG_CONTROLS_ROW_MOUSE_MODE] = OPTION(COG_OPTION_MOUSE_MODE, COG_MOUSE_MODE_CELLS),
    [COG_CONTROLS_ROW_MODELS] = OPTION(COG_OPTION_CONTROLLERS, COG_CONTROLLERS_CELLS),
    [COG_CONTROLS_ROW_RAY] = OPTION(COG_OPTION_RAY, COG_RAY_CELLS),
    [COG_CONTROLS_ROW_SLEEP] = OPTION(COG_OPTION_POINTER_SLEEP, COG_POINTER_SLEEP_CELLS),
    [COG_CONTROLS_ROW_STEADY] = OPTION(COG_OPTION_CLICK_STEADY, COG_CLICK_STEADY_CELLS),
    [COG_CONTROLS_ROW_CLICK_SOUND] = OPTION(COG_OPTION_CLICK_SOUND, COG_CLICK_SOUND_CELLS),
    [COG_CONTROLS_ROW_SCROLL] = TRACK(COG_SCROLL_STEPS),
    [COG_CONTROLS_ROW_MOUSE_SWITCH] = OPTION(COG_OPTION_MOUSE_SWITCH, COG_MOUSE_SWITCH_CELLS),
    [COG_CONTROLS_ROW_PC_KEYS] = OPTION(COG_OPTION_PC_KEYS_POS, COG_PC_KEYS_POS_CELLS),   // native (lane deck-160)
    [COG_CONTROLS_ROW_HEAD_AIM] = OPTION(COG_OPTION_HEAD_AIM, COG_HEAD_AIM_CELLS),
    [COG_CONTROLS_ROW_AIM_SENSITIVITY] = TRACK(HEAD_AIM_SENSITIVITY_MAX - HEAD_AIM_SENSITIVITY_MIN),
    [COG_CONTROLS_ROW_AIM_DEADZONE] = TRACK(HEAD_AIM_DEADZONE_MAX - HEAD_AIM_DEADZONE_MIN),
    [COG_CONTROLS_ROW_MOTION_AIM] = OPTION(COG_OPTION_MOTION_AIM, COG_MOTION_AIM_CELLS),   // native (lane motionaim-160)
    [COG_CONTROLS_ROW_MOTION_SPEED] = TRACK((MOTION_AIM_SPEED_MAX - MOTION_AIM_SPEED_MIN) / MOTION_AIM_SPEED_STEP),
    [COG_CONTROLS_ROW_KEYBOARD] = OPTION(COG_OPTION_KEYBOARD, COG_KEYBOARD_CELLS),   // native (lane steamkb-160)
    [COG_CONTROLS_ROW_WRIST_GLANCE] = OPTION(COG_OPTION_WRIST_GLANCE, COG_WRIST_GLANCE_CELLS),   // native (lane wristglance-160)
    [COG_CONTROLS_ROW_POINT_HAND] = OPTION(COG_OPTION_POINT_HAND, COG_POINT_HAND_CELLS),   // native (lane onehand-160)
};

// Native (lane a11y-tab, a11y-2, eye-calibration)
static const CogRow ACCESS_ROWS[COG_ACCESS_ROW_COUNT] = {
    [COG_ACCESS_ROW_POINTER] = CELLS(COG_ACCESS_POINTER_CELLS),
    [COG_ACCESS_ROW_DWELL] = CELLS(COG_ACCESS_DWELL_CELLS),
    [COG_ACCESS_ROW_STYLE] = CELLS(COG_ACCESS_STYLE_CELLS),
    [COG_ACCESS_ROW_DOT] = TRACK((ACCESS_DOT_MAX - ACCESS_DOT_MIN) / ACCESS_DOT_STEP),
    [COG_ACCESS_ROW_EYECAL] = CELLS(COG_ACCESS_EYECAL_CELLS),
};

// A tab: its rows and where they sit. The thumb is a fraction of the panel's
// height, smaller where the rows sit closer than a full size thumb, so two at
// the same place on neighbouring rows stay apart.
typedef struct CogTab {
    const CogRow* rows;
    int count;
    float v0, step, half, cellHalf, thumb;
    int reset;
} CogTab;

static const CogTab TABS[COG_TAB_COUNT] = {
    [COG_TAB_SCREEN] = { SCREEN_ROWS, COG_SCREEN_ROW_COUNT, COG_SCREEN_ROW_V0, COG_SCREEN_ROW_STEP, COG_SCREEN_ROW_HALF,
                         COG_SCREEN_CELL_HALF, 0.052f, 1 },   // lane perapp-160: twelve rows
    [COG_TAB_ROOM] = { ROOM_ROWS, COG_ROOM_ROW_COUNT, COG_ROOM_ROW_V0, COG_ROOM_ROW_STEP, COG_ROOM_ROW_HALF,
                       COG_ROOM_CELL_HALF, 0.07f, 1 },
    [COG_TAB_PICTURE] = { DISPLAY_ROWS, COG_PICTURE_ROW_COUNT, COG_PICTURE_ROW_V0, COG_PICTURE_ROW_STEP,
                          COG_PICTURE_ROW_HALF, COG_PICTURE_CELL_HALF, 0.038f, 1 },   // expanded panel: twenty rows
    [COG_TAB_3D] = { DEPTH_ROWS, COG_ROW3D_COUNT, COG_3D_ROW_V0, COG_3D_ROW_STEP, COG_3D_ROW_HALF, COG_3D_CELL_HALF,
                     0.052f, 1 },   // lane depth3d-160: thirteen rows
    [COG_TAB_CONTROLS] = { CONTROLS_ROWS, COG_CONTROLS_ROW_COUNT, COG_CONTROLS_ROW_V0, COG_CONTROLS_ROW_STEP,
                           COG_CONTROLS_ROW_HALF, COG_CONTROLS_CELL_HALF, 0.046f, 0 },
    [COG_TAB_ACCESS] = { ACCESS_ROWS, COG_ACCESS_ROW_COUNT, COG_ACCESS_ROW_V0, COG_ACCESS_ROW_STEP, COG_ACCESS_ROW_HALF,
                         COG_ACCESS_CELL_HALF, 0.056f, 0 },
    [COG_TAB_ABOUT] = { NULL, 0, 0.2f, 0.1f, 0.05f, 0.045f, 0.06f, 0 },
};

static const CogTab* tabOf(int tab) {
    return &TABS[tab >= 0 && tab < COG_TAB_COUNT ? tab : COG_TAB_ABOUT];
}

int cogTabRowCount(int tab) {
    return tabOf(tab)->count;
}

const CogRow* cogRowOf(int tab, int row) {
    const CogTab* t = tabOf(tab);
    return row >= 0 && row < t->count ? &t->rows[row] : NULL;
}

int cogRowIsTrack(int tab, int row) {
    const CogRow* r = cogRowOf(tab, row);
    return r != NULL && r->steps > 0;
}

int cogRowCells(int tab, int row) {
    const CogRow* r = cogRowOf(tab, row);
    return r != NULL ? r->cells : 0;
}

int cogTrackSteps(int tab, int row) {
    const CogRow* r = cogRowOf(tab, row);
    return r != NULL ? r->steps : 0;
}

int cogRowOption(int tab, int row) {
    const CogRow* r = cogRowOf(tab, row);
    return r != NULL ? r->option : -1;
}

int cogOptionRow(int option, int* tab, int* row) {
    for (int t = 0; option >= 0 && t < COG_TAB_COUNT; t++) {
        for (int r = 0; r < TABS[t].count; r++) {
            if (TABS[t].rows[r].option == option) {
                *tab = t;
                *row = r;
                return 1;
            }
        }
    }
    return 0;
}

int cogOptionCells(int option) {
    int tab, row;
    return cogOptionRow(option, &tab, &row) ? TABS[tab].rows[row].cells : 0;
}

int cogSeatCells(int sides) {
    return sides ? COG_SEAT_SIDE_CELLS : COG_SEAT_CELLS;
}

int cogSeatCellOf(int sides, int seat) {
    if (!sides) return seat == 1 ? COG_SEAT_CELL_FRONT : COG_SEAT_CELL_BACK;
    return seat <= 0 ? COG_SEAT_CELL_MIDDLE : seat == 1 ? COG_SEAT_CELL_LEFT : COG_SEAT_CELL_RIGHT;
}

int cogSeatOfCell(int sides, int cell) {
    if (!sides) return cell == COG_SEAT_CELL_FRONT ? 1 : 0;
    return cell == COG_SEAT_CELL_LEFT ? 1 : cell == COG_SEAT_CELL_RIGHT ? 2 : 0;
}

int cogSplitWhy(const CogState* state) {
    return state->inRoom ? COG_DEAD_NOT_IN_ROOM : state->headLocked || state->headFollow ? COG_DEAD_BY_HEAD
            : state->threeDOn ? COG_DEAD_BY_3D : state->zoomed ? COG_DEAD_BY_ZOOM : COG_LIVE;
}

int cogRowWhy(const CogState* state, int tab, int row) {
    if (cogRowOf(tab, row) == NULL) {
        return COG_DEAD_NO_ROW;
    }
    if (tab == COG_TAB_SCREEN) {
        // Native (lane perapp-160): part of Remember per app, and as live as it in a room
        if (row == COG_SCREEN_ROW_PER_APP_LOOK) return state->perAppOff ? COG_DEAD_GREYED : COG_LIVE;
        // A room places and sizes the picture itself, whatever the rows say:
        // what is remembered per app still counts there, and the size is the
        // share of the room's screen, where the room was not built around it
        if (state->inRoom) {
            // native (lane vrrate): Match rate in VR is the stream's, not the placement's
            return row == COG_SCREEN_ROW_PER_APP || row == COG_SCREEN_ROW_VR_RATE
                    || (row == COG_SLIDER_SIZE && state->roomResizable) ? COG_LIVE : COG_DEAD_BY_ROOM;
        }
        // Native (lane screens-160): the presets place the single screen
        if (state->split && cogSplitWhy(state) == COG_LIVE && row == COG_SCREEN_ROW_PRESET) {
            return COG_DEAD_BY_SPLIT;
        }
        return row == COG_SLIDER_CURVE && !state->curveOk ? COG_DEAD_NO_CURVE : COG_LIVE;
    }
    if (tab == COG_TAB_PICTURE) {
        // Native (1.4.0): Use all CPU cores, only where the session left out some of the CPUs
        if (row == COG_PICTURE_ROW_CPU_CORES && state->cpuAllAlready) return COG_DEAD_HIDDEN;
        // Native (lane hdr10): HDR is 10-bit too (10-bit video greyed, On); HDR brightness only with HDR
        if (row == COG_PICTURE_ROW_TEN_BIT && state->hdrOn) return COG_DEAD_GREYED;
        if (row == COG_PICTURE_ROW_SPLIT) return cogSplitWhy(state);   // native (lane screens-160)
        if (row >= COG_PICTURE_ROW_HDR_WHITE && row <= COG_PICTURE_ROW_HDR_SATURATION && !state->hdrOn) return COG_DEAD_GREYED;
        return COG_LIVE;
    }
    if (tab == COG_TAB_ROOM) {
        if (row == COG_ROOM_ROW_PASSWIN) return state->passWinWhy;   // native (lane pass-160)
        // Native (lane seat-rows): a choice of rows only where the room has one
        if (row == COG_ROOM_ROW_SEAT && state->inRoom) return state->seatRows > 1 ? COG_LIVE : COG_DEAD_GREYED;
        return row >= COG_ROOM_ROW_BRIGHTNESS && !state->inRoom ? COG_DEAD_ONLY_IN_ROOM : COG_LIVE;
    }
    if (tab == COG_TAB_3D) {
        return cog3dRowLive(state->stereoOk, state->stereoSource, row) ? COG_LIVE
                : !state->stereoOk ? COG_DEAD_NO_3D : row == COG_ROW3D_SWAP ? COG_DEAD_NEEDS_PAIR : COG_DEAD_NO_DEPTH;
    }
    if (tab == COG_TAB_CONTROLS) {
        if (row >= COG_CONTROLS_ROW_HEAD_AIM && row <= COG_CONTROLS_ROW_AIM_DEADZONE) {
            return state->inRoom ? COG_DEAD_NOT_IN_ROOM : state->headLocked ? COG_LIVE : COG_DEAD_HEAD_LOCK;
        }
        if (state->gun && (row == COG_CONTROLS_ROW_SLEEP || row == COG_CONTROLS_ROW_STEADY)) {
            return COG_DEAD_BY_GUN;
        }
        if (row == COG_CONTROLS_ROW_KEYBOARD) return state->steamKbWhy;   // native (lane steamkb-160)
    }
    return COG_LIVE;
}

int cogTabHasReset(int tab) {
    return tabOf(tab)->reset;
}

// The Screen tab's in a room is for the room's Size, so it is dead in a room
// whose size is its own: the placement waiting behind a room is not there to
// be seen
int cogResetLive(const CogState* state, int tab) {
    return cogTabHasReset(tab) && (tab != COG_TAB_SCREEN || !state->inRoom || state->roomResizable);
}

// The file's names in order: screen, display, 3d, picture, accessibility, about

int cogTabFromFile(int fileTab) {
    static const int TAB_OF[COG_FILE_TABS] = {
        COG_TAB_SCREEN, COG_TAB_PICTURE, COG_TAB_3D, COG_TAB_PICTURE, COG_TAB_ACCESS, COG_TAB_ABOUT
    };
    return fileTab >= 0 && fileTab < COG_FILE_TABS ? TAB_OF[fileTab] : COG_TAB_SCREEN;
}

int cogTabToFile(int tab) {
    static const int FILE_OF[COG_TAB_COUNT] = { 0, 0, 3, 2, 1, 4, 5 };
    return tab >= 0 && tab < COG_TAB_COUNT ? FILE_OF[tab] : 0;
}

const int SCROLL_STEP_PERCENT[COG_SCROLL_STEPS + 1] = { 50, 75, 100, 150, 200, 300 };

float scrollTrackPlace(int percent) {
    if (percent <= SCROLL_STEP_PERCENT[0]) {
        return 0.0f;
    }
    for (int i = 1; i <= COG_SCROLL_STEPS; i++) {
        int lo = SCROLL_STEP_PERCENT[i - 1], hi = SCROLL_STEP_PERCENT[i];
        if (percent <= hi) {
            return ((float)(i - 1) + (float)(percent - lo) / (float)(hi - lo)) / (float)COG_SCROLL_STEPS;
        }
    }
    return 1.0f;
}

int scrollTrackPercent(float t) {
    int i = (int)lroundf(t * (float)COG_SCROLL_STEPS);
    return SCROLL_STEP_PERCENT[i < 0 ? 0 : i > COG_SCROLL_STEPS ? COG_SCROLL_STEPS : i];
}

int scrollTrackStep(int percent, int dir) {
    if (dir > 0) {
        for (int i = 0; i <= COG_SCROLL_STEPS; i++) {
            if (SCROLL_STEP_PERCENT[i] > percent) {
                return SCROLL_STEP_PERCENT[i];
            }
        }
        return percent;
    }
    for (int i = COG_SCROLL_STEPS; i >= 0; i--) {
        if (SCROLL_STEP_PERCENT[i] < percent) {
            return SCROLL_STEP_PERCENT[i];
        }
    }
    return percent;
}

float cogRowV(int tab, int row) {
    return tabOf(tab)->v0 + (float)row * tabOf(tab)->step;
}

float cogRowHalf(int tab) {
    return tabOf(tab)->half;
}

float cogCellHalf(int tab) {
    return tabOf(tab)->cellHalf;
}

// Native (lane a11y-tab): the tab bar's slots
static const float TAB_EDGES[COG_TAB_COUNT + 1] = {
    0.0f, COG_TAB_EDGE_1, COG_TAB_EDGE_2, COG_TAB_EDGE_3, COG_TAB_EDGE_4, COG_TAB_EDGE_5, COG_TAB_EDGE_6, 1.0f
};

int cogTabAt(float pu) {
    for (int t = 0; t < COG_TAB_COUNT - 1; t++) {
        if (pu < TAB_EDGES[t + 1]) {
            return t;
        }
    }
    return COG_TAB_COUNT - 1;
}

float cogTabLeft(int tab) {
    return tab <= 0 ? 0.0f : tab >= COG_TAB_COUNT ? 1.0f : TAB_EDGES[tab];
}

float cogTabRight(int tab) {
    return tab < 0 ? 0.0f : tab >= COG_TAB_COUNT - 1 ? 1.0f : TAB_EDGES[tab + 1];
}

float cogThumbSize(int tab) {
    return tabOf(tab)->thumb;
}

int cogTrackPart(float pu) {
    if (pu >= COG_TRACK_L - COG_CHEVRON_REACH && pu <= COG_TRACK_L + COG_CHEVRON_W) {
        return TRACK_PART_DOWN;
    }
    if (pu >= COG_TRACK_R - COG_CHEVRON_W && pu <= COG_TRACK_R + COG_CHEVRON_REACH) {
        return TRACK_PART_UP;
    }
    if (pu > COG_TRACK_L + COG_CHEVRON_W && pu < COG_TRACK_R - COG_CHEVRON_W) {
        return TRACK_PART_RUN;
    }
    return TRACK_PART_NONE;
}

float cogRunPlace(float pu) {
    float t = (pu - COG_RUN_L) / (COG_RUN_R - COG_RUN_L);
    return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

float cogRunU(float t) {
    return COG_RUN_L + t * (COG_RUN_R - COG_RUN_L);
}

// A thousandth of a step either way is still that step, since a place read
// back from a pose or a float is rarely exactly on one
int cogStepIndex(float t, int steps, int dir) {
    if (steps <= 0) {
        return 0;
    }
    float at = t * (float)steps;
    int step = dir > 0 ? (int)floorf(at + 0.001f) + 1 : (int)ceilf(at - 0.001f) - 1;
    return step < 0 ? 0 : (step > steps ? steps : step);
}

int cogReportButtonAt(float pu, float pv) {
    return pu >= COG_REPORT_L && pu <= COG_REPORT_R && pv >= COG_REPORT_T && pv <= COG_REPORT_B;
}

int cogKofiButtonAt(float pu, float pv) {
    return pu >= COG_KOFI_L && pu <= COG_KOFI_R && pv >= COG_KOFI_T && pv <= COG_KOFI_B;
}

int cogFeatureButtonAt(float pu, float pv) {
    return pu >= COG_FEATURE_L && pu <= COG_FEATURE_R && pv >= COG_FEATURE_T && pv <= COG_FEATURE_B;
}

int cogQueueButtonAt(float pu, float pv) {
    return pu >= COG_QUEUE_L && pu <= COG_QUEUE_R && pv >= COG_QUEUE_T && pv <= COG_QUEUE_B;
}

int reportChips(int kind) {
    return kind == REPORT_KIND_FEATURE ? REPORT_AREA_CHIPS : kind == REPORT_KIND_PROBLEM ? REPORT_DURING_CHIPS : 0;
}

// the row's words ("Area", "Happened During") take the left of it
float reportChipStart(int kind) { return kind == REPORT_KIND_FEATURE ? 0.15f : 0.30f; }

void reportChipSpan(int kind, int i, float* l, float* r) {
    int n = reportChips(kind);
    const float gap = 0.01f, start = reportChipStart(kind);
    float w = n > 0 ? (REPORT_FIELD_R - start - (float)(n - 1) * gap) / (float)n : 0.0f;
    *l = start + (float)i * (w + gap);
    *r = *l + w;
}

// The note field across the sheet, then the three buttons side by side under it. Everything else on it is words.
int reportZone(float u, float v) {
    if (v >= REPORT_BTN_T && v <= REPORT_BTN_B) {
        if (u >= REPORT_CANCEL_L && u <= REPORT_CANCEL_R) {
            return REPORT_ZONE_CANCEL;
        }
        if (u >= REPORT_SEND_L && u <= REPORT_SEND_R) {
            return REPORT_ZONE_SEND;
        }
        if (u >= REPORT_ZIP_L && u <= REPORT_ZIP_R) {
            return REPORT_ZONE_ZIP;
        }
        return REPORT_ZONE_NONE;
    }
    if (u < REPORT_FIELD_L || u > REPORT_FIELD_R) {
        return REPORT_ZONE_NONE;
    }
    if (v >= REPORT_NOTE_T && v <= REPORT_NOTE_B) {
        return REPORT_ZONE_NOTE;
    }
    return REPORT_ZONE_NONE;
}

int reportButtons(int kind, int face, int canSend, int zones[REPORT_BUTTONS_MAX]) {
    int n = 0;
    if (face == REPORT_FACE_BUSY) {
        return 0;
    }
    zones[n++] = REPORT_ZONE_CANCEL;   // Cancel, or Don't Send
    if (face == REPORT_FACE_CONSENT) {
        zones[n++] = REPORT_ZONE_UPLOAD;   // the first Send's screen: Cancel and Send
        return n;
    }
    if (kind == REPORT_KIND_CRASH) {
        zones[n++] = REPORT_ZONE_ZIP;   // Save: the masked crash report's zip
    }
    else if (kind == REPORT_KIND_PROBLEM && !canSend) {
        zones[n++] = REPORT_ZONE_ZIP;   // 1.4.0: a build that cannot send has one Save, the zip (with the note)
    }
    else {
        zones[n++] = REPORT_ZONE_SEND;  // Save: the note (a suggestion's zip)
        if (kind == REPORT_KIND_PROBLEM) {
            zones[n++] = REPORT_ZONE_ZIP;   // Save and zip
        }
    }
    if (canSend) {
        zones[n++] = REPORT_ZONE_UPLOAD;
    }
    return n;
}

void reportButtonSpan(int n, int i, float* l, float* r) {
    if (n >= 4) {
        const float w = (REPORT_FIELD_R - REPORT_FIELD_L - 3 * 0.02f) / 4.0f;
        *l = REPORT_FIELD_L + (float)i * (w + 0.02f);
        *r = *l + w;
        return;
    }
    static const float L[3] = { REPORT_CANCEL_L, REPORT_SEND_L, REPORT_ZIP_L };
    static const float R[3] = { REPORT_CANCEL_R, REPORT_SEND_R, REPORT_ZIP_R };
    int k = i < 0 ? 0 : i > 2 ? 2 : i;
    *l = L[k];
    *r = R[k];
}

int reportZoneFor(float u, float v, int kind, int face, int canSend) {
    if (face == REPORT_FACE_BUSY) {
        return REPORT_ZONE_NONE;
    }
    if (face == REPORT_FACE_CONSENT) {
        // the screen's words are nothing; only its two buttons
    }
    else if (kind != REPORT_KIND_CRASH && v >= REPORT_TAB_T && v <= REPORT_TAB_B && u >= REPORT_FIELD_L && u <= REPORT_FIELD_R) {
        return u < REPORT_TAB_MID ? REPORT_ZONE_TAB_PROBLEM : REPORT_ZONE_TAB_FEATURE;
    }
    else if (canSend && v >= REPORT_SEE_T && v <= REPORT_SEE_B && u >= REPORT_SEE_L && u <= REPORT_SEE_R) {
        return REPORT_ZONE_SEE;
    }
    else if (face == REPORT_FACE_COMPOSE && v >= REPORT_CHIP_T && v <= REPORT_CHIP_B) {
        for (int i = 0; i < reportChips(kind); i++) {
            float l, r;
            reportChipSpan(kind, i, &l, &r);
            if (u >= l && u <= r) {
                return REPORT_ZONE_CHIP + i;
            }
        }
        return REPORT_ZONE_NONE;
    }
    if (v >= REPORT_BTN_T && v <= REPORT_BTN_B) {
        int zones[REPORT_BUTTONS_MAX];
        int n = reportButtons(kind, face, canSend, zones);
        for (int i = 0; i < n; i++) {
            float l, r;
            reportButtonSpan(n, i, &l, &r);
            if (u >= l && u <= r) {
                return zones[i];
            }
        }
        return REPORT_ZONE_NONE;
    }
    if (face != REPORT_FACE_CONSENT && u >= REPORT_FIELD_L && u <= REPORT_FIELD_R && v >= REPORT_NOTE_T
            && v <= (face == REPORT_FACE_PREVIEW ? REPORT_PREVIEW_B : REPORT_NOTE_B)) {
        return REPORT_ZONE_NOTE;
    }
    return REPORT_ZONE_NONE;
}

// The two buttons along the bottom. The code and the words are nothing.
int kofiSheetZone(float u, float v) {
    if (v < KOFI_BTN_T || v > KOFI_BTN_B) {
        return KOFI_ZONE_NONE;
    }
    if (u >= KOFI_CLOSE_L && u <= KOFI_CLOSE_R) {
        return KOFI_ZONE_CLOSE;
    }
    return u >= KOFI_OPEN_L && u <= KOFI_OPEN_R ? KOFI_ZONE_OPEN : KOFI_ZONE_NONE;
}

// The two buttons side by side along the bottom. The words over them are
// nothing.
int handHintZone(float u, float v) {
    if (v < HINT_BTN_T || v > HINT_BTN_B) {
        return HINT_ZONE_NONE;
    }
    if (u >= HINT_OK_L && u <= HINT_OK_R) {
        return HINT_ZONE_OK;
    }
    if (u >= HINT_NEVER_L && u <= HINT_NEVER_R) {
        return HINT_ZONE_NEVER;
    }
    return HINT_ZONE_NONE;
}

// ---- screen presets, bringing the screen here, lazy follow ----------------------------

// Desk is an arm's length or so with a monitor's worth of width, Couch a
// living room screen, Cinema the far wall of a theatre
LayoutPreset layoutPresetOf(int preset) {
    static const LayoutPreset PRESETS[LAYOUT_PRESETS] = {
        { 120, 160 }, { 250, 260 }, { 400, 500 }
    };
    if (preset < 0 || preset >= LAYOUT_PRESETS) {
        preset = LAYOUT_PRESET_COUCH;
    }
    return PRESETS[preset];
}

int layoutPresetAt(int distanceCm, int widthCm) {
    for (int i = 0; i < LAYOUT_PRESETS; i++) {
        LayoutPreset p = layoutPresetOf(i);
        if (abs(distanceCm - p.distanceCm) <= 2 && abs(widthCm - p.widthCm) <= 2) {
            return i;
        }
    }
    return -1;
}

Vec3 layoutGazeDir(XrQuaternionf head) {
    Vec3 forward = { 0.0f, 0.0f, -1.0f };
    Vec3 g = quatRotate(head, forward);
    float len = sqrtf(vecDot(g, g));
    if (len < 1e-4f) {
        return forward;
    }
    g.x /= len;
    g.y /= len;
    g.z /= len;
    float limit = sinf(LAYOUT_GAZE_PITCH_MAX_DEG * (float)M_PI / 180.0f);
    if (fabsf(g.y) > limit) {
        // Keep the heading, flatten the pitch to the limit
        float flat = sqrtf(g.x * g.x + g.z * g.z);
        float want = sqrtf(1.0f - limit * limit);
        float y = g.y > 0.0f ? limit : -limit;
        if (flat < 1e-4f) {
            g.x = 0.0f;
            g.z = -want;
        }
        else {
            g.x *= want / flat;
            g.z *= want / flat;
        }
        g.y = y;
    }
    return g;
}

XrQuaternionf layoutFaceHead(XrQuaternionf orientation, Vec3 screenPos, Vec3 headPos) {
    Vec3 back = { 0.0f, 0.0f, 1.0f };
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    float hx = headPos.x - screenPos.x;
    float hz = headPos.z - screenPos.z;
    // Directly over or under the head there is no way to face it that is not
    // noise
    if (hx * hx + hz * hz <= 0.0025f) {
        return orientation;
    }
    Vec3 fwd = quatRotate(orientation, back);
    float yaw = atan2f(fwd.x, fwd.z);
    float want = atan2f(hx, hz);
    return quatNorm(quatMul(axisAngleQuat(up, want - yaw), orientation));
}

XrPosef layoutScreenAlong(XrPosef screen, Vec3 headPos, Vec3 dir) {
    Vec3 d = { screen.position.x - headPos.x, screen.position.y - headPos.y,
               screen.position.z - headPos.z };
    float dist = sqrtf(vecDot(d, d));
    // No nearer than a screen can be pushed
    if (dist < 0.3f) {
        dist = 0.3f;
    }
    XrPosef out = screen;
    out.position.x = headPos.x + dir.x * dist;
    out.position.y = headPos.y + dir.y * dist;
    out.position.z = headPos.z + dir.z * dist;
    Vec3 at = { out.position.x, out.position.y, out.position.z };
    out.orientation = layoutFaceHead(screen.orientation, at, headPos);
    return out;
}

XrPosef layoutBringHere(XrPosef screen, XrPosef head) {
    Vec3 hp = { head.position.x, head.position.y, head.position.z };
    return layoutScreenAlong(screen, hp, layoutGazeDir(head.orientation));
}

int bringSwitchNext(int presetNow, int backValid) {
    if (presetNow != LAYOUT_PRESET_DESK) {
        return BRING_TO_DESK;
    }
    return backValid ? BRING_BACK : BRING_TO_CINEMA;
}

void followReset(FollowState* st) {
    memset(st, 0, sizeof(*st));
}

static float dirPitch(Vec3 d) {
    float y = d.y < -1.0f ? -1.0f : (d.y > 1.0f ? 1.0f : d.y);
    return asinf(y);
}

static float wrapPi(float a) {
    while (a > (float)M_PI) {
        a -= 2.0f * (float)M_PI;
    }
    while (a <= -(float)M_PI) {
        a += 2.0f * (float)M_PI;
    }
    return a;
}

int followOutsideLeash(Vec3 screenDir, Vec3 gazeDir, float leashRad) {
    float pa = dirPitch(screenDir), pb = dirPitch(gazeDir);
    if (fabsf(pa - pb) > leashRad) {
        return 1;
    }
    // Near straight up or down the heading means nothing
    if (fabsf(pa) < 1.4f && fabsf(pb) < 1.4f) {
        float ya = atan2f(-screenDir.x, -screenDir.z);
        float yb = atan2f(-gazeDir.x, -gazeDir.z);
        if (fabsf(wrapPi(ya - yb)) > leashRad) {
            return 1;
        }
    }
    return 0;
}

// Along the great circle from a to b, t of the way
static Vec3 dirSlerp(Vec3 a, Vec3 b, float t) {
    float dot = vecDot(a, b);
    dot = dot < -1.0f ? -1.0f : (dot > 1.0f ? 1.0f : dot);
    float omega = acosf(dot);
    Vec3 out;
    if (omega < 1e-4f) {
        out = b;
    }
    else if (omega > (float)M_PI - 1e-3f) {
        // Straight behind: turn about the vertical, the way a head would
        Vec3 up = { 0.0f, 1.0f, 0.0f };
        out = quatRotate(axisAngleQuat(up, t * (float)M_PI), a);
    }
    else {
        float s = sinf(omega);
        float ka = sinf((1.0f - t) * omega) / s;
        float kb = sinf(t * omega) / s;
        out.x = a.x * ka + b.x * kb;
        out.y = a.y * ka + b.y * kb;
        out.z = a.z * ka + b.z * kb;
    }
    return vecNorm(out);
}

Vec3 followStep(FollowState* st, Vec3 screenDir, Vec3 gazeDir, float dt, float leashRad) {
    if (!st->easing) {
        if (!followOutsideLeash(screenDir, gazeDir, leashRad)) {
            return screenDir;
        }
        st->easing = 1;
        st->t = 0.0f;
        st->from = screenDir;
        st->to = gazeDir;
    }
    else {
        // The gaze has moved on since the ease began: chase it from here
        float dot = vecDot(st->to, gazeDir);
        dot = dot < -1.0f ? -1.0f : (dot > 1.0f ? 1.0f : dot);
        if (acosf(dot) > leashRad * 0.5f) {
            st->from = screenDir;
            st->to = gazeDir;
            st->t = 0.0f;
        }
    }
    if (dt > 0.0f) {
        st->t += dt / FOLLOW_EASE_SEC;
    }
    if (st->t >= 1.0f) {
        st->easing = 0;
        st->t = 0.0f;
        return st->to;
    }
    // Slow out of the start and into the end, so it does not lurch
    float e = st->t * st->t * (3.0f - 2.0f * st->t);
    return dirSlerp(st->from, st->to, e);
}

float layoutAngularWidth(float width, float distFrom, float distNow, float minWidth, float maxWidth) {
    if (distFrom < 0.01f || distNow < 0.01f) {
        return width;
    }
    float w = width * distNow / distFrom;
    return w < minWidth ? minWidth : (w > maxWidth ? maxWidth : w);
}

float layoutAspectWidthScale(int pictureWidth, int pictureHeight) {
    if (pictureWidth <= 0 || pictureHeight <= 0) {
        return 1.0f;
    }
    // in whole numbers first, so an exact 16:9 picture is exactly 1 and leaves every width as it was
    return (float)(((double)pictureWidth * 9.0) / ((double)pictureHeight * 16.0));
}

float layoutAspectWidthHeld(float width, float k, float minSize, float maxSize) {
    float lo = minSize * (k > 1.0f ? k : 1.0f), hi = maxSize * (k < 1.0f ? k : 1.0f);
    return width < lo ? lo : (width > hi ? hi : width);
}

int sbsSplitsWidePicture(int source, int full, int frameWidth, int frameHeight) {
    // 31:9 and wider: 32:9 with room for a size rounded to a multiple of 8 or 16
    return source == STEREO_SOURCE_SBS && full && frameHeight > 0 && (long)frameWidth * 9 >= (long)frameHeight * 31;
}
