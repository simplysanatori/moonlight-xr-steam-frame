// The stream test's packet counter (stream/commonc_rtpcount.inc): lost, late and doubled packets. GPLv3.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../stream/commonc_rtpcount.inc"

static int bad;

static void run(const char* what, const uint16_t* seq, int n, uint64_t expected, uint64_t received) {
    uint64_t e, r;
    mlxrVideoPacketCount(1);
    for (int i = 0; i < n; i++) mlxrCountPacket(seq[i]);
    mlxrVideoPacketCounts(&e, &r);
    int ok = e == expected && r == received;
    printf("%s %s: %llu of %llu, want %llu of %llu\n", ok ? "ok  " : "FAIL", what, (unsigned long long)r,
           (unsigned long long)e, (unsigned long long)received, (unsigned long long)expected);
    bad += !ok;
}
#define RUN(what, e, r, ...) do { const uint16_t s[] = { __VA_ARGS__ }; \
    run(what, s, (int)(sizeof(s) / sizeof(s[0])), e, r); } while (0)

int main(void) {
    RUN("in order", 4, 4, 10, 11, 12, 13);
    RUN("one lost", 4, 3, 10, 11, 13);
    RUN("a late one", 4, 4, 10, 12, 11, 13);
    RUN("a double does not hide a loss", 4, 3, 10, 11, 11, 13);
    RUN("a late one twice", 4, 4, 10, 12, 11, 11, 13);
    RUN("the first one twice", 2, 2, 10, 10, 11);
    RUN("older than the first", 2, 2, 10, 9, 11);
    RUN("round the end of the numbers", 4, 4, 65534, 65535, 0, 1);
    RUN("a hole of 100", 102, 2, 10, 111);
    // every tenth packet 100 places late, over the end of the numbers, and one that never comes
    static uint16_t late[2200];
    int n = 0;
    for (int i = 0; i < 2000; i++) {
        if (i % 10 != 0 && i != 777) late[n++] = (uint16_t)(64000 + i);
        if (i >= 100 && (i - 100) % 10 == 0) late[n++] = (uint16_t)(64000 + i - 100);
    }
    // the first ten late ones of the end are still on their way: 1900 to 1990; and packet 0 came before the count began
    run("late by 100", late, n, 1999, 1999 - 10 - 1);
    return bad != 0;
}
