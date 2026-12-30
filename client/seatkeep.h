// A copy stays in its seat for as long as its player does (K1, D14). In a 40-minute log (26-12) a rider's copy came off
// its motorbike on bumps over 40 times, up to 10 m behind it, and each time it was put back only a second later, often to
// come off again; and a driver's copy got out of a burning car 11 times while its player sat in it. Pure: no game.
#pragma once
#include <cstdint>

namespace seatkeep {

struct Params {
    uint64_t soonMs = 200;   // a copy that sat there and came off is put back this long after it was last put, not after 1 s
    int soon = 5;            // this many times in a row; then once a second, as ever
    uint64_t calmMs = 1500;  // sat this long: the count begins again
    uint64_t exitMs = 100;   // getting out for this long, by itself: put back before it is out
    uint64_t exitAgainMs = 700;
};

struct Keep {
    uint16_t car = 0;
    int8_t seat = 0;
    uint64_t satAt = 0;    // sits there since; 0: does not
    uint64_t putAt = 0;    // last put back by these rules
    uint64_t exitAt = 0;   // getting out since; 0: is not
    bool sat = false;      // it has sat in this seat
    int inRow = 0;
    int cameOff = 0;       // for the log

    void at(uint16_t c, int8_t s) {
        if (c == car && s == seat) return;
        *this = Keep{};
        car = c, seat = s;
    }
    // It sits there this frame. `exiting`: it is getting out, and nobody told it to or pulls it. True: put it back.
    bool sits(const Params& k, uint64_t now, bool exiting) {
        if (!satAt) satAt = now;
        sat = true;
        if (now - satAt >= k.calmMs) inRow = 0;
        if (!exiting) {
            exitAt = 0;
            return false;
        }
        if (!exitAt) exitAt = now;
        if (now - exitAt < k.exitMs || (putAt && now - putAt < k.exitAgainMs)) return false;
        putAt = now;
        return true;
    }
    // It does not sit there, the seat is free, and it was last put there at `triedAt` (by whatever rule). True: put it now.
    bool off(const Params& k, uint64_t now, uint64_t triedAt) {
        if (satAt) ++cameOff;
        satAt = exitAt = 0;
        if (!sat || inRow >= k.soon || now - triedAt < k.soonMs) return false;
        ++inRow;
        putAt = now;
        return true;
    }
    // Whether what it does is cleared before it is put: the first time did not hold.
    bool hard() const { return inRow > 1; }
};

}  // namespace seatkeep
