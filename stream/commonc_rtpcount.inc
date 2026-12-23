/* Moonlight XR Native (lane streamtest-160): put in front of moonlight-common-c's RtpvAddPacket at build time
 * (stream/CMakeLists.txt). Counts the video packets that arrive and, from their sequence numbers, how many were
 * sent: common-c's own counters say what a frame was meant to hold, not what the network lost. Off (one test per
 * packet) except in the stream test. One thread adds (the video receive thread), another reads. GPLv3. */
static int mlxrCountOn;
static int mlxrCountSeen;
static uint16_t mlxrCountHighest;
#define MLXR_COUNT_WINDOW 1024      /* a packet later than this many counts as lost */
static uint64_t mlxrCountCame[MLXR_COUNT_WINDOW / 64];   /* a bit for each that came, by its number's low bits */
static uint64_t mlxrCountExpected, mlxrCountReceived;

void mlxrVideoPacketCount(int on) {
    __atomic_store_n(&mlxrCountOn, 0, __ATOMIC_RELEASE);
    mlxrCountSeen = 0;
    memset(mlxrCountCame, 0, sizeof(mlxrCountCame));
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
    /* a late packet is behind the highest: received, and already expected. One that came twice counts once, or it
     * would hide a lost one (after Moonlight XR's rtp_gaps.h) */
    uint16_t ahead = (uint16_t)(seq - mlxrCountHighest);
    if (ahead != 0 && ahead < 0x8000) {
        for (int i = 0; i < ahead && i < MLXR_COUNT_WINDOW; i++) {
            uint16_t at = (uint16_t)(seq - i) % MLXR_COUNT_WINDOW;
            mlxrCountCame[at / 64] &= ~((uint64_t)1 << at % 64);
        }
        mlxrCountHighest = seq;
        __atomic_fetch_add(&mlxrCountExpected, ahead, __ATOMIC_RELAXED);
    }
    uint16_t behind = (uint16_t)(mlxrCountHighest - seq);
    uint16_t at = seq % MLXR_COUNT_WINDOW;
    if (behind >= MLXR_COUNT_WINDOW || behind >= __atomic_load_n(&mlxrCountExpected, __ATOMIC_RELAXED)
            || (mlxrCountCame[at / 64] >> at % 64 & 1)) {
        return;
    }
    mlxrCountCame[at / 64] |= (uint64_t)1 << at % 64;
    __atomic_fetch_add(&mlxrCountReceived, 1, __ATOMIC_RELAXED);
}
