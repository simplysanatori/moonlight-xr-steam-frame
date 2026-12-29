// Native (lane steam-controller): see sc_pad.h. GPLv3.
#include "sc_pad.h"

#include <stdlib.h>
#include <string.h>

// A stick out of this is held (the default dead zone is 7 percent)
#define STICK_HELD 6000
#define TRIGGER_HELD 25
#define BUTTONS 0x00ffffff

static ScPad gPad = { .lock = PTHREAD_MUTEX_INITIALIZER, .orient = { .q = { 0.0f, 0.0f, 0.0f, 1.0f } }, .orientId = -1 };

ScPad* scPadGlobal(void) { return &gPad; }

void scpInit(ScPad* s) {
    memset(s, 0, sizeof(*s));
    pthread_mutex_init(&s->lock, NULL);
    scOrientReset(&s->orient);
    s->orientId = -1;
}

int scPacketHeld(const PadOutPacket* pk) {
    int held = pk->buttonFlags & BUTTONS;
    if (pk->leftTrigger > TRIGGER_HELD) held |= SC_HELD_LT;
    if (pk->rightTrigger > TRIGGER_HELD) held |= SC_HELD_RT;
    if (abs(pk->leftStickX) > STICK_HELD || abs(pk->leftStickY) > STICK_HELD) held |= SC_HELD_LS;
    if (abs(pk->rightStickX) > STICK_HELD || abs(pk->rightStickY) > STICK_HELD) held |= SC_HELD_RS;
    return held;
}

void scPacketDrop(PadOutPacket* pk, int held) {
    pk->buttonFlags &= ~(held & BUTTONS);
    if (held & SC_HELD_LT) pk->leftTrigger = 0;
    if (held & SC_HELD_RT) pk->rightTrigger = 0;
    if (held & SC_HELD_LS) pk->leftStickX = pk->leftStickY = 0;
    if (held & SC_HELD_RS) pk->rightStickX = pk->rightStickY = 0;
}

static ScPadDevice* find(ScPad* s, int id) {
    for (int i = 0; i < SC_PAD_MAX; i++)
        if (s->dev[i].used && s->dev[i].id == id) return &s->dev[i];
    return NULL;
}

// Whether a device is a Steam Controller to us: itself, or a copy that can be of nothing else (lock held)
static int ours(const ScPad* s, const ScPadDevice* d) {
    if (!d->copy) return 1;
    if (s->others > 0) return 0;
    for (int i = 0; i < SC_PAD_MAX; i++)
        if (s->dev[i].used && !s->dev[i].copy) return 1;
    return 0;
}

static int heldNow(const ScPad* s) {
    int held = 0;
    for (int i = 0; i < SC_PAD_MAX; i++)
        if (s->dev[i].used && ours(s, &s->dev[i])) held |= scPacketHeld(&s->dev[i].pk);
    return held;
}

void scpAdd(ScPad* s, int id, unsigned vendor, unsigned product, int sensors) {
    int copy = vendor == 0x28de && product == 0x11ff;
    pthread_mutex_lock(&s->lock);
    if (!copy && !scIsSteamController(vendor, product)) {
        s->others++;
    }
    else {
        for (int i = 0; i < SC_PAD_MAX; i++) {
            if (s->dev[i].used) continue;
            memset(&s->dev[i], 0, sizeof(s->dev[i]));
            s->dev[i].id = id;
            s->dev[i].used = 1;
            s->dev[i].copy = copy;
            s->dev[i].sensors = sensors && !copy;
            break;
        }
    }
    pthread_mutex_unlock(&s->lock);
}

void scpRemove(ScPad* s, int id) {
    pthread_mutex_lock(&s->lock);
    ScPadDevice* d = find(s, id);
    if (d) {
        d->used = 0;
        if (s->orientId == id) {
            s->orientId = -1;
            s->haveGyro = s->haveAccel = 0;
            s->gyroNs = 0;
        }
    }
    else if (s->others > 0) {
        s->others--;
    }
    pthread_mutex_unlock(&s->lock);
}

void scpState(ScPad* s, int id, PadOutPacket* pk) {
    pthread_mutex_lock(&s->lock);
    ScPadDevice* d = find(s, id);
    if (d) {
        d->pk = *pk;
        if (ours(s, d)) {
            if (s->gate.pointer) {
                memset(pk, 0, sizeof(*pk));
            }
            else {
                scPacketDrop(pk, scGateHostKeeps(&s->gate, heldNow(s)));
            }
        }
    }
    pthread_mutex_unlock(&s->lock);
}

int scpSensor(ScPad* s, int id, int gyro, float x, float y, float z, uint64_t us, int64_t now) {
    pthread_mutex_lock(&s->lock);
    ScPadDevice* d = find(s, id);
    int keep = d && s->gate.pointer;
    if (d && d->sensors && s->want) {
        Vec3 v = { x, y, z };
        if (s->orientId != id && (s->orientId < 0 || now - s->gyroNs > SC_PAD_FRESH_NS)) {
            // Another pad (or the first): its bias is its own
            memset(&s->orient, 0, sizeof(s->orient));
            scOrientReset(&s->orient);
            s->orientId = id;
            s->haveGyro = s->haveAccel = 0;
        }
        if (s->orientId == id && !gyro) {
            s->accel = v;
            s->haveAccel = 1;
        }
        else if (s->orientId == id && s->haveAccel) {
            // The accelerometer's of the report before: four milliseconds, for a pull that takes a second
            float dt = s->haveGyro ? (float)((double)(int64_t)(us - s->gyroUs) * 1e-6) : 0.0f;
            scOrientStep(&s->orient, v, s->accel, dt);
            s->gyroUs = us;
            s->haveGyro = 1;
            s->gyroNs = now;
            s->samples++;
        }
    }
    pthread_mutex_unlock(&s->lock);
    return keep;
}

int scpSilent(ScPad* s, int id) {
    pthread_mutex_lock(&s->lock);
    ScPadDevice* d = find(s, id);
    int silent = d && s->gate.pointer && ours(s, d);
    pthread_mutex_unlock(&s->lock);
    return silent;
}

int scpWantsSensors(ScPad* s, int id) {
    pthread_mutex_lock(&s->lock);
    ScPadDevice* d = find(s, id);
    int want = d && d->sensors && s->want;
    pthread_mutex_unlock(&s->lock);
    return want;
}

int scpTakeChanged(ScPad* s) {
    pthread_mutex_lock(&s->lock);
    int c = s->changed;
    s->changed = 0;
    pthread_mutex_unlock(&s->lock);
    return c;
}

// The state the pointer reads: the pad's own, or its copy's while that is what moves (Steam Input takes a
// pad over by silencing it) (lock held)
static void merged(const ScPad* s, PadOutPacket* pk) {
    memset(pk, 0, sizeof(*pk));
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < SC_PAD_MAX; i++) {
            const ScPadDevice* d = &s->dev[i];
            if (d->used && ours(s, d) && (d->sensors != 0) == (pass == 0) && scPacketHeld(pk) == 0) *pk = d->pk;
        }
    }
}

void scpView(ScPad* s, int64_t now, ScPadView* out) {
    memset(out, 0, sizeof(*out));
    pthread_mutex_lock(&s->lock);
    for (int i = 0; i < SC_PAD_MAX; i++) {
        if (s->dev[i].used && !s->dev[i].copy) {
            out->present = 1;
            out->sensors |= s->dev[i].sensors;
        }
    }
    merged(s, &out->pk);
    out->held = heldNow(s);
    out->fresh = s->want && s->orient.valid && s->gyroNs != 0 && now - s->gyroNs < SC_PAD_FRESH_NS;
    out->q = s->orient.q;
    out->samples = s->samples;
    pthread_mutex_unlock(&s->lock);
}

void scpWant(ScPad* s, int on) {
    pthread_mutex_lock(&s->lock);
    if (s->want != on) {
        s->want = on;
        s->changed = 1;   // the pad thread switches the sensors
        if (!on) {
            scOrientReset(&s->orient);
            s->haveGyro = 0;
            s->gyroNs = 0;
        }
    }
    pthread_mutex_unlock(&s->lock);
}

int scpGate(ScPad* s, int wanted, int able, int64_t now, PadOutPacket* point, int* pointer) {
    pthread_mutex_lock(&s->lock);
    int held = heldNow(s);
    int turned = scGateStep(&s->gate, wanted, able, held, now);
    s->changed |= turned;
    merged(s, point);
    scPacketDrop(point, scGatePointKeeps(&s->gate, held));
    *pointer = s->gate.pointer;
    pthread_mutex_unlock(&s->lock);
    return turned;
}
