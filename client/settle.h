// A copy that walks the last of the way to where its player stands gets there and stops, before it is turned the way its player
// faces: pure decisions, no game calls (settle_test.exe).
//
// The log of a game with two players (Freeroam, 2026-12-26): in half of the seconds one of them stood still, and nobody fought,
// their copy walked about, 1 to 3 m off. One stood by a car for 25 s: its copy left the spot and came back every 2 s,
// always the same way (-157 to -162 degrees from it). follow.h calls a copy within 0.6 m of a still player standing, and one that
// stands is turned to its player's heading. But the order that walked it there still ran: the game walks a ped the way it
// faces, so it was turned away from the spot and walked on past it, until it was 0.6 m off and got the next order.
// So one that is within reach is left to its order until it is there, then stopped, and only then turned.
#pragma once
#include <cmath>
#include <cstdint>

namespace settle {

constexpr float kThereM = 0.3f;        // there: about the way a walking ped takes to stop
constexpr float kGrewM = 0.05f;        // ...or past it: this much further than it has been
constexpr float kStillMps = 0.3f;      // slower than this it does not walk
constexpr uint64_t kNeverLeftMs = 600; // it has not walked for this long: its order is not awaited (gait.h, kDeadOrderMs)
constexpr uint64_t kMostMs = 1500;     // and never longer than this

struct Settle {
    bool on = false;       // on its way: not turned
    uint64_t at = 0;       // since when
    uint64_t walkedAt = 0; // when it last walked
    float least = 0;       // the nearest it has been

    void begin(float offM, uint64_t now) {
        on = true;
        at = walkedAt = now;
        least = offM;
    }
    // Its player moves, it aims, jumps or is told something else.
    void end() { on = false; }
    // One frame. true: its order is to end now (once).
    bool stops(float offM, float ownMps, uint64_t now) {
        if (!on) return false;
        if (ownMps >= kStillMps) walkedAt = now;
        const bool there = !std::isfinite(offM) || offM <= kThereM || offM > least + kGrewM;
        if (offM < least) least = offM;
        if (!there && now - walkedAt < kNeverLeftMs && now - at < kMostMs) return false;
        on = false;
        return true;
    }
};

// An aiming copy told to walk to the spot its player stands at: the same order again only once the last one has had its time to
// set it off. Given with each of follow.h's (5 a second), it began again each time: 16 orders in 3.4 s, 0.3 to 1.3 m/s
// and up to 3.3 m off (the same game).
constexpr uint64_t kAimAgainMs = 1300;  // gait.h, kSetOffMs
constexpr float kAimMovedM = 0.3f;
inline bool aimWalkAgain(bool given, uint64_t sinceMs, float goalMovedM) { return !given || sinceMs >= kAimAgainMs || !(goalMovedM < kAimMovedM); }

}  // namespace settle
