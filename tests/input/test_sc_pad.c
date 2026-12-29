// The Steam Controller between the pad thread and the frame loop (sc_pad.h): what the PC gets of it as a
// pointer and as a gamepad, itself and Steam Input's copy, its sensors to a direction. New in this fork.
#include <string.h>

#include "Limelight.h"
#include "check.h"
#include "sc_pad.h"

#define MS 1000000LL
static ScPad s;
static int64_t t;

static PadOutPacket pressed(int buttons, int rt) {
    PadOutPacket pk;
    memset(&pk, 0, sizeof(pk));
    pk.buttonFlags = buttons;
    pk.rightTrigger = (unsigned char)rt;
    return pk;
}
static PadOutPacket host(int id, PadOutPacket pk) {
    scpState(&s, id, &pk);
    return pk;
}
static int gate(int wanted, int able, PadOutPacket* point) {
    int pointer;
    t += 11 * MS;
    scpGate(&s, wanted, able, t, point, &pointer);
    return pointer;
}
static void sensors(int id, float yawRate, float seconds, uint64_t* us) {
    for (int i = 0; i < (int)(seconds / 0.004f); i++) {
        *us += 4000;
        t += 4 * MS;
        scpSensor(&s, id, 1, 0.0f, yawRate, 0.0f, *us, t);
        scpSensor(&s, id, 0, 0.0f, SC_GRAVITY, 0.0f, *us, t);
    }
}

static void testPresses(void) {
    scpInit(&s);
    t = 1000 * MS;
    PadOutPacket point;
    // Another pad is never touched
    scpAdd(&s, 1, 0x045e, 0x0b12, 0);
    scpAdd(&s, 2, 0x28de, 0x1304, 1);
    CHECK(host(1, pressed(A_FLAG, 200)).buttonFlags == A_FLAG);
    CHECK(host(2, pressed(A_FLAG, 200)).buttonFlags == A_FLAG);
    CHECK(!scpSilent(&s, 1) && !scpSilent(&s, 2));
    // The pointer takes it with A and the trigger down: the PC lets go, and neither is a click
    CHECK(gate(1, 1, &point) == 1);
    CHECK(scpSilent(&s, 2) && !scpSilent(&s, 1) && !scpSilent(&s, 9)); // its touchpads with it
    CHECK(scpTakeChanged(&s) == 1 && scpTakeChanged(&s) == 0);
    CHECK(point.buttonFlags == 0 && point.rightTrigger == 0);
    PadOutPacket h = host(2, pressed(A_FLAG, 200));
    CHECK(h.buttonFlags == 0 && h.rightTrigger == 0);
    CHECK(host(1, pressed(A_FLAG, 200)).rightTrigger == 200);
    // Let go and pulled again: a click, and nothing for the PC's game
    host(2, pressed(0, 0));
    gate(1, 1, &point);
    h = host(2, pressed(0, 255));
    gate(1, 1, &point);
    CHECK(point.rightTrigger == 255 && h.rightTrigger == 0);
    // Gamepad mode with the trigger still pulled: not a shot until it is let go
    CHECK(gate(0, 1, &point) == 0 && scpTakeChanged(&s) == 1);
    CHECK(point.rightTrigger == 0 && !scpSilent(&s, 2));
    h = host(2, pressed(B_FLAG, 255));
    CHECK(h.rightTrigger == 0 && h.buttonFlags == B_FLAG);
    host(2, pressed(0, 0));
    CHECK(host(2, pressed(0, 255)).rightTrigger == 255);
    // Sticks too
    PadOutPacket st = pressed(0, 0);
    st.leftStickY = 30000;
    host(2, st);
    gate(1, 1, &point);
    CHECK(point.leftStickY == 0);
    CHECK(host(2, st).leftStickY == 0);
    scpRemove(&s, 2);
    ScPadView v;
    scpView(&s, t, &v);
    CHECK(!v.present && v.held == 0);
}

static void testCopies(void) {
    scpInit(&s);
    PadOutPacket point;
    // Steam Input's copy under the controller's own ids, and one under its virtual pad's
    scpAdd(&s, 1, 0x28de, 0x1302, 1);
    scpAdd(&s, 2, 0x28de, 0x1302, 0);
    scpAdd(&s, 3, 0x28de, 0x11ff, 0);
    CHECK(gate(1, 1, &point) == 1);
    CHECK(host(1, pressed(A_FLAG, 0)).buttonFlags == 0);
    CHECK(host(2, pressed(A_FLAG, 0)).buttonFlags == 0);
    CHECK(host(3, pressed(A_FLAG, 0)).buttonFlags == 0);
    CHECK(scpSilent(&s, 1) && scpSilent(&s, 2) && scpSilent(&s, 3));
    // Steam Input took the pad over: only the copy moves, and the pointer reads that
    host(1, pressed(0, 0));
    host(2, pressed(0, 0));
    host(3, pressed(0, 0));
    gate(1, 1, &point);
    host(2, pressed(0, 180));
    gate(1, 1, &point);
    CHECK(point.rightTrigger == 180);
    // With another pad there the virtual one may be its copy: it goes on to the PC
    scpAdd(&s, 4, 0x045e, 0x0b12, 0);
    CHECK(host(3, pressed(A_FLAG, 0)).buttonFlags == A_FLAG);
    CHECK(host(2, pressed(A_FLAG, 0)).buttonFlags == 0);
    CHECK(scpSilent(&s, 2) && !scpSilent(&s, 3));
    // A virtual pad alone is nobody's Steam Controller
    scpInit(&s);
    scpAdd(&s, 3, 0x28de, 0x11ff, 0);
    ScPadView v;
    scpView(&s, t, &v);
    CHECK(!v.present);
    CHECK(host(3, pressed(A_FLAG, 0)).buttonFlags == A_FLAG);
}

static void testSensors(void) {
    scpInit(&s);
    t = 5000 * MS;
    uint64_t us = 77;
    ScPadView v;
    scpAdd(&s, 1, 0x28de, 0x1303, 1);
    scpAdd(&s, 2, 0x28de, 0x1302, 0);
    // Nobody asked: not on, not read, and the PC's own to have
    CHECK(!scpWantsSensors(&s, 1));
    CHECK(scpSensor(&s, 1, 1, 0.0f, 0.0f, 0.0f, 1, t) == 0);
    scpWant(&s, 1);
    CHECK(scpTakeChanged(&s) == 1);
    CHECK(scpWantsSensors(&s, 1) && !scpWantsSensors(&s, 2));
    scpView(&s, t, &v);
    CHECK(v.present && v.sensors && !v.fresh);
    sensors(1, 0.0f, 1.0f, &us);
    sensors(1, 1.0f, 0.5f, &us);
    scpView(&s, t, &v);
    CHECK(v.fresh);
    Vec3 ahead = { 0.0f, 0.0f, -1.0f };
    CHECK_NEAR(scYawOf(quatRotate(v.q, ahead)), 0.5, 0.01);
    // The PC has no motion of it while it points
    PadOutPacket point;
    gate(1, v.fresh, &point);
    CHECK(scpSensor(&s, 1, 1, 0.0f, 0.0f, 0.0f, us + 4000, t) == 1);
    // Gone quiet
    t += SC_PAD_FRESH_NS + 20 * MS;
    scpView(&s, t, &v);
    CHECK(!v.fresh);
    scpWant(&s, 0);
    CHECK(!scpWantsSensors(&s, 1));
    scpView(&s, t, &v);
    CHECK(!v.fresh);
}

int main(void) {
    testPresses();
    testCopies();
    testSensors();
    return checksDone("sc_pad");
}
