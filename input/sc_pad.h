// Native (lane steam-controller): the 2026 Steam Controller between the pad thread (gamepads_sdl.c, which
// reads it) and the frame loop (xr/xr_steam.c, which may point with it). The pad thread hands in the
// controller's state and its sensors; the frame loop takes them out and says whether the controller is the
// pointer, and while it is, what the host gets of it is a pad at rest: no buttons, no motion.
//
// A Steam Controller is seen up to twice: itself (SDL's own driver, with sensors) and Steam Input's
// virtual copy, which SDL may show under the real one's ids. Both are silenced together. GPLv3.
#ifndef MLXR_SC_PAD_H
#define MLXR_SC_PAD_H

#include <pthread.h>
#include <stdint.h>

#include "pad_out.h"
#include "xr_steamctl.h"

#define SC_PAD_MAX 8
// The sensors have gone quiet: nothing to point with
#define SC_PAD_FRESH_NS 300000000LL

typedef struct {
    int id;
    int used;
    int sensors;       // it has a gyroscope and an accelerometer
    int copy;          // Steam Input's virtual pad (28de:11ff), silenced only if it can be nothing else's copy
    PadOutPacket pk;   // as read
} ScPadDevice;

typedef struct {
    pthread_mutex_t lock;
    ScPadDevice dev[SC_PAD_MAX];
    int others;        // pads that are not Steam Controllers nor copies
    int want;          // the frame loop wants the sensors
    ScGate gate;
    int changed;       // the gate changed hands: the states are to be sent again
    ScOrient orient;
    int orientId;
    Vec3 accel;
    int haveAccel;
    uint64_t gyroUs;
    int haveGyro;
    int64_t gyroNs;    // when the last gyroscope sample came, 0 never
    long samples;
} ScPad;

// What the frame loop reads
typedef struct {
    int present;        // a Steam Controller is connected
    int sensors;        // one with sensors is
    int fresh;          // its gyroscope was heard within SC_PAD_FRESH_NS and there is a direction
    XrQuaternionf q;    // the pad in its own level frame (xr_steamctl.h)
    int held;           // flags and SC_HELD_ of everything down on it, as read
    PadOutPacket pk;    // its state, as read
    long samples;
} ScPadView;

void scpInit(ScPad* s);
// Pad thread. vendor and product as the source gives them
void scpAdd(ScPad* s, int id, unsigned vendor, unsigned product, int sensors);
void scpRemove(ScPad* s, int id);
// The pad's state: kept, and what of it the host may have left in *pk
void scpState(ScPad* s, int id, PadOutPacket* pk);
// A sensor's sample, SDL's units and axes, the pad's own clock in microseconds and ours in ns. Returns 1
// when it is not for the host
int scpSensor(ScPad* s, int id, int gyro, float x, float y, float z, uint64_t us, int64_t now);
// Whether nothing of this pad is the host's now: it, or what it is a copy of, is the pointer
int scpSilent(ScPad* s, int id);
// Whether this pad's sensors are to be on for the pointer
int scpWantsSensors(ScPad* s, int id);
// 1 once after the pad changed hands: every state is handed in again
int scpTakeChanged(ScPad* s);

// Frame loop
void scpView(ScPad* s, int64_t now, ScPadView* out);
void scpWant(ScPad* s, int on);
// The gate's step (scGateStep): returns 1 on a change of hands. point: what of the state the pointer may have
int scpGate(ScPad* s, int wanted, int able, int64_t now, PadOutPacket* point, int* pointer);

int scPacketHeld(const PadOutPacket* pk);
void scPacketDrop(PadOutPacket* pk, int held);

// The one the app uses, ready before main
ScPad* scPadGlobal(void);

#endif
