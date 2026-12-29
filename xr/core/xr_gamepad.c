// Gamepad mode, see xr_gamepad.h
#include <math.h>

#include "xr_gamepad.h"

int padGripDown(float value, int was) {
    return was ? value > PAD_GRIP_OFF : value >= PAD_GRIP_ON;
}

static float clampUnit(float v) {
    return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
}

void padStick(float x, float y, float deadzone, int* outX, int* outY) {
    x = clampUnit(x);
    y = clampUnit(y);
    if (!(sqrtf(x * x + y * y) > deadzone)) {   // not a number is a stick at rest
        *outX = 0;
        *outY = 0;
        return;
    }
    // Toward zero, as the Java cast to short does for a real pad
    *outX = (int)(x * (float)PAD_STICK_FULL);
    *outY = (int)(y * (float)PAD_STICK_FULL);
}

int padTrigger(float value) {
    if (!(value > PAD_TRIGGER_DEADZONE)) {
        return 0;
    }
    if (value > 1.0f) {
        value = 1.0f;
    }
    return (int)(value * (float)PAD_TRIGGER_FULL);
}

float padDeadzoneFromPercent(int percent) {
    if (percent < 1) {
        percent = 1;
    }
    if (percent > 100) {
        percent = 100;
    }
    return (float)percent / 100.0f;
}

int padDeadzonePercentFromLauncher(int launcherPercent) {
    if (launcherPercent <= 0) {
        return (int)(PAD_STICK_DEADZONE_DEFAULT * 100.0f + 0.5f);
    }
    return launcherPercent > PAD_STICK_DEADZONE_LAUNCHER_MAX ? PAD_STICK_DEADZONE_LAUNCHER_MAX
                                                            : launcherPercent;
}

int padGripModeClamp(int mode) {
    return mode >= PAD_GRIP_BUMPERS && mode <= PAD_GRIP_STICK_CLICKS ? mode : PAD_GRIP_BUMPERS;
}

void padMap(const PadHand* left, const PadHand* right, const int gripDown[2], int startOk,
            float stickDeadzone, PadState* out) {
    padMapGrips(left, right, gripDown, startOk, stickDeadzone, PAD_GRIP_BUMPERS, out);
}

void padMapGrips(const PadHand* left, const PadHand* right, const int gripDown[2], int startOk,
                 float stickDeadzone, int gripMode, PadState* out) {
    int buttons = 0;
    if (right->lower) {
        buttons |= PAD_A;
    }
    if (right->upper) {
        buttons |= PAD_B;
    }
    if (left->frame) {
        // The Frame's left controller is the pad's left half: d-pad and Back
        if (left->dpadUp) {
            buttons |= PAD_UP;
        }
        if (left->lower) {
            buttons |= PAD_DOWN;
        }
        if (left->dpadLeft) {
            buttons |= PAD_LEFT;
        }
        if (left->upper) {
            buttons |= PAD_RIGHT;
        }
        if (left->bumper) {
            buttons |= PAD_LB;
        }
    }
    else {
        if (left->lower) {
            buttons |= PAD_X;
        }
        if (left->upper) {
            buttons |= PAD_Y;
        }
    }
    if (right->frame) {
        if (right->faceX) {
            buttons |= PAD_X;
        }
        if (right->faceY) {
            buttons |= PAD_Y;
        }
        if (right->bumper) {
            buttons |= PAD_RB;
        }
        if (right->start) {
            buttons |= PAD_START;
        }
    }
    if (gripMode == PAD_GRIP_BUMPERS) {
        if (gripDown[0]) {
            buttons |= PAD_LB;
        }
        if (gripDown[1]) {
            buttons |= PAD_RB;
        }
    }
    else if (gripMode == PAD_GRIP_STICK_CLICKS) {
        if (gripDown[0]) {
            buttons |= PAD_LS_CLICK;
        }
        if (gripDown[1]) {
            buttons |= PAD_RS_CLICK;
        }
    }
    if (left->stickClick) {
        buttons |= PAD_LS_CLICK;
    }
    if (right->stickClick) {
        buttons |= PAD_RS_CLICK;
    }
    if (left->menu && startOk) {
        buttons |= left->frame ? PAD_BACK : PAD_START;
    }
    out->buttons = buttons;
    out->leftTrigger = padTrigger(left->trigger);
    out->rightTrigger = padTrigger(right->trigger);
    padStick(left->stickX, left->stickY, stickDeadzone, &out->leftX, &out->leftY);
    padStick(right->stickX, right->stickY, stickDeadzone, &out->rightX, &out->rightY);
}

void padTuneInit(PadTune* t) {
    for (int h = 0; h < 2; h++) {
        t->zone[h] = PAD_ZONE_SHARED;
        t->trigger[h] = 0;
        t->curve[h] = PAD_CURVE_LINEAR;
        t->rumble[h] = 100;
    }
}

static int held(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

void padTuneClamp(PadTune* t) {
    for (int h = 0; h < 2; h++) {
        t->zone[h] = held(t->zone[h], PAD_ZONE_SHARED, PAD_ZONE_MAX);
        t->trigger[h] = held(t->trigger[h], 0, PAD_TRIGGER_START_MAX);
        if (t->curve[h] < 0 || t->curve[h] >= PAD_CURVE_COUNT) {
            t->curve[h] = PAD_CURVE_LINEAR;
        }
        t->rumble[h] = held(t->rumble[h], 0, 100);
    }
}

void padStickTuned(const PadTune* t, int hand, float x, float y, float deadzone, int* outX, int* outY) {
    if (t->zone[hand] != PAD_ZONE_SHARED) {
        deadzone = (float)t->zone[hand] / 100.0f;
    }
    if (t->curve[hand] == PAD_CURVE_LINEAR) {
        padStick(x, y, deadzone, outX, outY);
        return;
    }
    x = clampUnit(x);
    y = clampUnit(y);
    float r = sqrtf(x * x + y * y);
    if (r <= deadzone) {
        *outX = 0;
        *outY = 0;
        return;
    }
    // The way it points is kept, how far is bent
    float tilt = r < 1.0f ? r : 1.0f;
    float scale = t->curve[hand] == PAD_CURVE_PRECISE ? tilt : 2.0f - tilt;
    padStick(x * scale, y * scale, 0.0f, outX, outY);
}

int padTriggerTuned(const PadTune* t, int hand, float value) {
    if (t->trigger[hand] > 0 && !(value > (float)t->trigger[hand] / 100.0f)) {
        return 0;
    }
    return padTrigger(value);
}

void padMapTuned(const PadTune* t, const PadHand* left, const PadHand* right, const int gripDown[2],
                 int startOk, float stickDeadzone, int gripMode, PadState* out) {
    padMapGrips(left, right, gripDown, startOk, stickDeadzone, gripMode, out);
    out->leftTrigger = padTriggerTuned(t, 0, left->trigger);
    out->rightTrigger = padTriggerTuned(t, 1, right->trigger);
    padStickTuned(t, 0, left->stickX, left->stickY, stickDeadzone, &out->leftX, &out->leftY);
    padStickTuned(t, 1, right->stickX, right->stickY, stickDeadzone, &out->rightX, &out->rightY);
}

void padRest(PadState* s) {
    s->buttons = 0;
    s->leftTrigger = 0;
    s->rightTrigger = 0;
    s->leftX = 0;
    s->leftY = 0;
    s->rightX = 0;
    s->rightY = 0;
}

int padAtRest(const PadState* s) {
    return s->buttons == 0 && s->leftTrigger == 0 && s->rightTrigger == 0 && s->leftX == 0
            && s->leftY == 0 && s->rightX == 0 && s->rightY == 0;
}

int padSame(const PadState* a, const PadState* b) {
    return a->buttons == b->buttons && a->leftTrigger == b->leftTrigger
            && a->rightTrigger == b->rightTrigger && a->leftX == b->leftX
            && a->leftY == b->leftY && a->rightX == b->rightX && a->rightY == b->rightY;
}

int padHeldIn(const PadState* s) {
    int held = s->buttons;
    if (s->leftTrigger != 0) {
        held |= PAD_HELD_LT;
    }
    if (s->rightTrigger != 0) {
        held |= PAD_HELD_RT;
    }
    if (s->leftX != 0 || s->leftY != 0) {
        held |= PAD_HELD_LS;
    }
    if (s->rightX != 0 || s->rightY != 0) {
        held |= PAD_HELD_RS;
    }
    return held;
}

void padHoldBack(int* held, PadState* s) {
    // Let go of since, so free again
    *held &= padHeldIn(s);
    s->buttons &= ~*held;
    if (*held & PAD_HELD_LT) {
        s->leftTrigger = 0;
    }
    if (*held & PAD_HELD_RT) {
        s->rightTrigger = 0;
    }
    if (*held & PAD_HELD_LS) {
        s->leftX = 0;
        s->leftY = 0;
    }
    if (*held & PAD_HELD_RS) {
        s->rightX = 0;
        s->rightY = 0;
    }
}

void padToggleReset(PadToggle* t) {
    t->holding = 0;
    t->sinceNs = 0;
    t->fired = 0;
    t->menuTaken = 0;
}

int padToggleStep(PadToggle* t, int menu, int grip, int64_t nowNs, int* startOk) {
    int fire = 0;
    if (menu && grip) {
        t->menuTaken = 1;
        if (!t->holding) {
            t->holding = 1;
            t->sinceNs = nowNs;
        }
        if (!t->fired && nowNs - t->sinceNs >= PAD_TOGGLE_HOLD_NS) {
            t->fired = 1;
            fire = 1;
        }
    }
    else {
        // Either let go starts the next hold afresh
        t->holding = 0;
        t->fired = 0;
    }
    if (!menu) {
        t->menuTaken = 0;
    }
    *startOk = !t->menuTaken;
    return fire;
}

int padStartStep(PadStart* s, int setting, int motion, int64_t stream, int ready, int padMode) {
    s->ours &= padMode != 0;
    if (stream == 0) {
        int back = s->ours;
        s->ours = 0;
        return back ? -1 : 0;
    }
    if (s->over == stream || setting != PAD_START_GAMEPAD || motion || padMode) {
        s->over = stream;
        return 0;
    }
    if (!ready) {
        return 0;
    }
    s->over = stream;
    s->ours = 1;
    return 1;
}

int64_t padStartKept(const PadStart* s, int padMode) {
    return padMode ? 0 : s->over;
}

void padGuideReset(PadGuide* g) {
    g->state = PAD_GUIDE_IDLE;
    g->sinceNs = 0;
}

int padGuideStep(PadGuide* g, PadState* s, int64_t nowNs) {
    int startBack = PAD_START | PAD_BACK;
    int down = s->buttons & startBack;
    int both = down == startBack;
    int bumper = (s->buttons & (PAD_LB | PAD_RB)) != 0;
    int fired = 0;
    switch (g->state) {
        case PAD_GUIDE_IDLE:
            if (both && !bumper) {
                g->state = PAD_GUIDE_HOLDING;
                g->sinceNs = nowNs;
            }
            break;
        case PAD_GUIDE_HOLDING:
            if (!both || bumper) {
                g->state = down != 0 ? PAD_GUIDE_YIELDED : PAD_GUIDE_IDLE;
            }
            else if (nowNs - g->sinceNs >= PAD_GUIDE_HOLD_NS) {
                g->state = PAD_GUIDE_TAKEN;
                fired = 1;
            }
            break;
        case PAD_GUIDE_TAKEN:
            if (bumper) {
                g->state = PAD_GUIDE_YIELDED;
            }
            else if (down == 0) {
                g->state = PAD_GUIDE_IDLE;
            }
            break;
        default:
            if (down == 0) {
                g->state = PAD_GUIDE_IDLE;
            }
            break;
    }
    if (g->state == PAD_GUIDE_TAKEN) {
        s->buttons &= ~startBack;
        if (both) {
            s->buttons |= PAD_GUIDE;
        }
    }
    return fired;
}

int padBackAsGuide(PadState* s) {
    if ((s->buttons & PAD_BACK) == 0 || (s->buttons & PAD_START) != 0) {
        return 0;
    }
    s->buttons = (s->buttons & ~PAD_BACK) | PAD_GUIDE;
    return 1;
}

int padChordParts(int shortcut) {
    if (shortcut == PAD_SHORTCUT_STICKS) {
        return PAD_PART_LS | PAD_PART_RS;
    }
    if (shortcut == PAD_SHORTCUT_TRIGGERS_GRIPS) {
        return PAD_PART_LT | PAD_PART_RT | PAD_PART_LG | PAD_PART_RG;
    }
    return 0;
}

void padChordReset(PadChord* c, int parts) {
    c->parts = parts;
    c->stirred = 0;
    c->pressed = 0;
    c->forming = 0;
    c->startNs = 0;
    c->allDown = 0;
    c->allNs = 0;
    c->pending = 0;
    for (int i = 0; i < PAD_PART_COUNT; i++) {
        c->peak[i] = 0.0f;
    }
    c->taken = 0;
    c->spent = 1;
    c->held = 0;
    c->replay = 0;
}

// Part i's reading off the two controllers, a click as 0 or 1
static float partValue(const PadHand* left, const PadHand* right, int i) {
    switch (i) {
        case 0: return left->stickClick ? 1.0f : 0.0f;
        case 1: return right->stickClick ? 1.0f : 0.0f;
        case 2: return left->trigger;
        case 3: return right->trigger;
        case 4: return left->grip;
        default: return right->grip;
    }
}

int padChordStep(PadChord* c, const PadHand* left, const PadHand* right, int64_t nowNs) {
    float value[PAD_PART_COUNT];
    int stirred = 0;
    int pressed = 0;
    for (int i = 0; i < PAD_PART_COUNT; i++) {
        int bit = 1 << i;
        value[i] = partValue(left, right, i);
        int was = (c->pressed & bit) != 0;
        int down = i < 2 ? value[i] > 0.5f : padGripDown(value[i], was);
        if (down) {
            pressed |= bit;
        }
        // A trigger reaches the host well before it counts as pressed
        if (down || (i >= 2 && i < 4 && value[i] > PAD_TRIGGER_DEADZONE)) {
            stirred |= bit;
        }
    }
    stirred &= c->parts;
    pressed &= c->parts;
    int restBefore = c->stirred == 0;
    c->stirred = stirred;
    c->pressed = pressed;
    c->replay = 0;
    c->taken &= stirred;
    if (c->parts == 0) {
        c->held = 0;
        return PAD_CHORD_NOTHING;
    }

    int event = PAD_CHORD_NOTHING;
    if (!c->forming && !c->spent && restBefore && stirred != 0) {
        c->forming = 1;
        c->startNs = nowNs;
        c->allDown = 0;
        c->pending = 0;
        for (int i = 0; i < PAD_PART_COUNT; i++) {
            c->peak[i] = 0.0f;
        }
        event = PAD_CHORD_FORMING;
    }
    if (c->forming) {
        c->pending |= stirred;
        for (int i = 0; i < PAD_PART_COUNT; i++) {
            if ((stirred & (1 << i)) && value[i] > c->peak[i]) {
                c->peak[i] = value[i];
            }
        }
        int all = pressed == c->parts;
        if (all && !c->allDown && nowNs - c->startNs <= PAD_CHORD_WINDOW_NS) {
            c->allDown = 1;
            c->allNs = nowNs;
        }
        if ((c->pending & ~stirred) != 0 || (c->allDown && !all)
                || (!c->allDown && nowNs - c->startNs > PAD_CHORD_WINDOW_NS)) {
            // Given up: what was let go meanwhile is a tap, the rest goes on
            c->replay = c->pending & ~stirred;
            c->pending = 0;
            c->forming = 0;
            event = PAD_CHORD_ABANDONED;
        }
        else if (c->allDown && nowNs - c->allNs >= PAD_CHORD_HOLD_NS) {
            c->taken = stirred;
            c->pending = 0;
            c->forming = 0;
            c->spent = 1;
            event = PAD_CHORD_FIRED;
        }
    }
    else if (c->spent && stirred == 0) {
        c->spent = 0;
    }
    c->held = c->pending | c->taken;
    return event;
}

static int partIndex(int part) {
    for (int i = 0; i < PAD_PART_COUNT; i++) {
        if (part == (1 << i)) {
            return i;
        }
    }
    return -1;
}

float padChordSeen(const PadChord* c, int part, float raw) {
    if (c->replay & part) {
        int i = partIndex(part);
        return i >= 0 ? c->peak[i] : raw;
    }
    if (c->held & part) {
        return 0.0f;
    }
    return raw;
}

void padChordApply(const PadChord* c, const PadHand* left, const PadHand* right,
                   PadHand* outLeft, PadHand* outRight) {
    *outLeft = *left;
    *outRight = *right;
    outLeft->stickClick = padChordSeen(c, PAD_PART_LS, left->stickClick ? 1.0f : 0.0f) > 0.5f;
    outRight->stickClick = padChordSeen(c, PAD_PART_RS, right->stickClick ? 1.0f : 0.0f) > 0.5f;
    outLeft->trigger = padChordSeen(c, PAD_PART_LT, left->trigger);
    outRight->trigger = padChordSeen(c, PAD_PART_RT, right->trigger);
    outLeft->grip = padChordSeen(c, PAD_PART_LG, left->grip);
    outRight->grip = padChordSeen(c, PAD_PART_RG, right->grip);
    if (c->held & PAD_PART_LS) {
        outLeft->stickX = 0.0f;
        outLeft->stickY = 0.0f;
    }
    if (c->held & PAD_PART_RS) {
        outRight->stickX = 0.0f;
        outRight->stickY = 0.0f;
    }
}

float padRumbleAmplitude(int motor) {
    return (float)(motor & 0xffff) / 65535.0f;
}

int padRumbleMixClamp(int mix) {
    return mix == PAD_RUMBLE_MIX_SPLIT ? PAD_RUMBLE_MIX_SPLIT : PAD_RUMBLE_MIX_BOTH;
}

int padRumbleIntensityClamp(int percent) {
    return percent < 0 ? 0 : (percent > 100 ? 100 : percent);
}

static float maxf(float a, float b) {
    return a > b ? a : b;
}

void padRumbleMix(int mix, int intensityPercent, int lowMotor, int highMotor, int leftTrigger,
                  int rightTrigger, float want[2]) {
    float low = padRumbleAmplitude(lowMotor);
    float high = padRumbleAmplitude(highMotor);
    if (padRumbleMixClamp(mix) == PAD_RUMBLE_MIX_SPLIT) {
        want[0] = low;
        want[1] = high;
    }
    else {
        want[0] = maxf(low, high);
        want[1] = want[0];
    }
    want[0] = maxf(want[0], padRumbleAmplitude(leftTrigger));
    want[1] = maxf(want[1], padRumbleAmplitude(rightTrigger));
    float scale = (float)padRumbleIntensityClamp(intensityPercent) / 100.0f;
    for (int h = 0; h < 2; h++) {
        want[h] *= scale;
        if (want[h] > 1.0f) {
            want[h] = 1.0f;
        }
    }
}

void padRumbleReset(PadRumble* r) {
    for (int h = 0; h < 2; h++) {
        r->want[h] = 0.0f;
        r->given[h] = 0.0f;
        r->givenNs[h] = 0;
    }
    r->fresh = 0;
}

void padRumbleAsk(PadRumble* r, int lowMotor, int highMotor) {
    r->want[0] = padRumbleAmplitude(lowMotor);
    r->want[1] = padRumbleAmplitude(highMotor);
    r->fresh = 1;
}

void padRumbleAskMix(PadRumble* r, int mix, int intensityPercent, int lowMotor, int highMotor,
                     int leftTrigger, int rightTrigger) {
    padRumbleMix(mix, intensityPercent, lowMotor, highMotor, leftTrigger, rightTrigger, r->want);
    r->fresh = 1;
}

void padRumbleStep(PadRumble* r, const int live[2], int64_t nowNs, int action[2], float amp[2]) {
    for (int h = 0; h < 2; h++) {
        float target = live[h] ? r->want[h] : 0.0f;
        action[h] = PAD_RUMBLE_KEEP;
        amp[h] = target;
        if (target <= 0.0f) {
            if (r->given[h] > 0.0f) {
                action[h] = PAD_RUMBLE_STOP;
                r->given[h] = 0.0f;
            }
            continue;
        }
        if (r->fresh || r->given[h] != target || nowNs - r->givenNs[h] >= PAD_RUMBLE_REARM_NS) {
            action[h] = PAD_RUMBLE_APPLY;
            r->given[h] = target;
            r->givenNs[h] = nowNs;
        }
    }
    r->fresh = 0;
}
