/* Moonlight XR Native (lane streamtest-160): put in front of moonlight-common-c's RtpvAddPacket at build time
 * (stream/CMakeLists.txt). Counts the video packets that arrive and, from their sequence numbers, how many were
 * sent: common-c's own counters say what a frame was meant to hold, not what the network lost. Off (one test per
 * packet) except in the stream test. One thread adds (the video receive thread), another reads. GPLv3. */
static int mlxrCountOn;
static int mlxrCountSeen;
static uint16_t mlxrCountHighest;
static uint64_t mlxrCountExpected, mlxrCountReceived;

void mlxrVideoPacketCount(int on) {
    __atomic_store_n(&mlxrCountOn, 0, __ATOMIC_RELEASE);
    mlxrCountSeen = 0;
    __atomic_store_n(&mlxrCountExpected, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&mlxrCountReceived, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&mlxrCountOn, on ? 1 : 0, __ATOMIC_RELEASE);
}

void mlxrVideoPacketCounts(uint64_t* expected, uint64_t* received) {
    *expected = __atomic_load_n(&mlxrCountExpected, __ATOMIC_RELAXED);
    *received = __atomic_load_n(&mlxrCountReceived, __ATOMIC_RELAXED);
}

static void mlxrCountPacket(uint16_t seq) {
    if (!mlxrCountSeen) {
        mlxrCountSeen = 1;
        mlxrCountHighest = (uint16_t)(seq - 1);
    }
    /* a late packet is behind the highest: received, and already expected */
    uint16_t ahead = (uint16_t)(seq - mlxrCountHighest);
    if (ahead != 0 && ahead < 0x8000) {
        mlxrCountHighest = seq;
        __atomic_fetch_add(&mlxrCountExpected, ahead, __ATOMIC_RELAXED);
    }
    __atomic_fetch_add(&mlxrCountReceived, 1, __ATOMIC_RELAXED);
}

