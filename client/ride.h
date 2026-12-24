// Standing on something that moves (F17, X6): a player on a pickup's bed, a car's roof or a boat's deck. A car is drawn
// in the present and a player on foot a little in the past (their poses wait for the late ones), so at 20 m/s the copy
// was metres behind the car it stands on. While a player rides, its game says on what and where on it: node RIDE, on the
// player. The others hold the copy there, on the car as they see it.
// No game here: ridesync.h reads and moves the peds, ride_test.exe checks this. docs/PROTOCOL.md, node 28.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ride {

constexpr uint8_t NODE_RIDE = 28;

// Where on it: metres to its right, ahead and up from its middle, and the heading less its own (radians).
struct Spot {
    float off[3] = {};
    float turn = 0;
};
struct Node {
    uint16_t net = 0;  // the vehicle; 0: on nothing that moves
    Spot at;
};

inline std::vector<uint8_t> write(const Node& n) {
    std::vector<uint8_t> b(n.net ? 18 : 2);
    std::memcpy(b.data(), &n.net, 2);
    if (n.net) {
        std::memcpy(b.data() + 2, n.at.off, 12);
        std::memcpy(b.data() + 14, &n.at.turn, 4);
    }
    return b;
}
// false: not a RIDE node. Bytes after it, from a newer sender, are ignored.
inline bool read(const std::vector<uint8_t>& b, Node& n) {
    n = Node{};
    if (b.size() < 2) return false;
    std::memcpy(&n.net, b.data(), 2);
    if (!n.net) return true;
    if (b.size() < 18) return false;
    std::memcpy(n.at.off, b.data() + 2, 12);
    std::memcpy(&n.at.turn, b.data() + 14, 4);
    for (float c : n.at.off)
        if (!std::isfinite(c) || std::fabs(c) > 40.f) return false;
    return std::isfinite(n.at.turn);
}

inline float turnTo(float from, float to) { return std::remainder(to - from, 6.28318530718f); }

struct Params {
    uint32_t lookMs = 100;
    // To start: something this fast, that takes along a ped who stands or walks. Who walks or runs beside a car does
    // not keep their place on it, or is not standing.
    float fast = 3.5f;       // m/s
    float keepsPlace = 1.2f; // m/s over it
    float side = 3.0f, along = 8.0f, low = 0.6f, high = 5.0f;  // where on it, from its middle (m)
    uint32_t startMs = 300;
    // To go on: the same thing, not far off it, until it stands for a while.
    float room = 1.0f;       // m more than to start
    float leaps = 5.0f;      // m/s over it: jumped or thrown off
    uint32_t leapMs = 200;
    float stands = 0.5f;     // m/s
    uint32_t standsMs = 1000;
    // What is told: a move or a turn on it, five times a second at most.
    float moveM = 0.10f, turnRad = 0.15f;
    uint32_t sayMs = 200;
    // The copy goes to a new spot in about this time, and is put there from farther off than `jumpM`.
    float easeMs = 150.f, jumpM = 3.0f;
};

// One thing near us that others have too, as our game has it now.
struct Look {
    uint16_t net = 0;  // 0: nothing near
    Spot at;
    float speed = 0;
};

inline bool within(const Params& k, const Spot& s, float room) {
    return std::fabs(s.off[0]) <= k.side + room && std::fabs(s.off[1]) <= k.along + room && s.off[2] >= k.low - room &&
           s.off[2] <= k.high + room;
}
// The nearest to standing on its middle: which of the things near is looked at.
inline float away(const Params& k, const Spot& s) { return std::hypot(s.off[0] / k.side, s.off[1] / k.along); }

struct Ours {
    uint16_t on = 0;  // what we ride, as told
    Spot said;
    uint64_t saidAt = 0;

    uint16_t by = 0;    // what was looked at last, where, and since when it takes us along
    Spot was;
    uint64_t at = 0, since = 0, leapSince = 0, standSince = 0;

    // `can`: alive, on foot, not falling, jumping, swimming or climbing. `calm`: standing or walking.
    // True: `n` goes to the others.
    bool step(const Params& k, const Look& l, bool can, bool calm, uint64_t now, Node& n) {
        const bool same = l.net && l.net == by && now > at;
        const float dt = same ? static_cast<float>(now - at) / 1000.f : 0.f;
        const float over = same ? std::hypot(l.at.off[0] - was.off[0], l.at.off[1] - was.off[1], l.at.off[2] - was.off[2]) / dt : 0.f;
        by = l.net;
        was = l.at;
        at = now;
        if (on) {
            leapSince = over > k.leaps ? (leapSince ? leapSince : now) : 0;
            standSince = l.speed < k.stands ? (standSince ? standSince : now) : 0;
            const bool off = !can || l.net != on || !within(k, l.at, k.room) || (leapSince && now - leapSince >= k.leapMs) ||
                             (standSince && now - standSince >= k.standsMs);
            if (off) {
                const uint64_t seen = at;
                *this = Ours{};
                by = l.net, was = l.at, at = seen;
                n = Node{};
                return true;
            }
            const float moved = std::hypot(l.at.off[0] - said.off[0], l.at.off[1] - said.off[1], l.at.off[2] - said.off[2]);
            if (now - saidAt < k.sayMs || (moved < k.moveM && std::fabs(turnTo(said.turn, l.at.turn)) < k.turnRad)) return false;
        } else {
            const bool rides = same && can && calm && l.speed >= k.fast && over <= k.keepsPlace && within(k, l.at, 0.f);
            if (!rides) {
                since = 0;
                return false;
            }
            if (!since) since = now;
            if (now - since < k.startMs) return false;
            on = l.net;
        }
        said = l.at;
        saidAt = now;
        n.net = on;
        n.at = said;
        return true;
    }
};

// Where the copy is held on it: it eases to each new spot.
struct Copy {
    Spot at;
    bool placed = false;

    // `now`: where the copy is on it when it is first held.
    void start(const Params& k, const Spot& here, const Spot& to) {
        const float d = std::hypot(to.off[0] - here.off[0], to.off[1] - here.off[1], to.off[2] - here.off[2]);
        at = d <= k.jumpM ? here : to;
        placed = true;
    }
    // True: it moved, and has to be put again.
    bool step(const Params& k, const Spot& to, float dtMs) {
        const float d = std::hypot(to.off[0] - at.off[0], to.off[1] - at.off[1], to.off[2] - at.off[2]);
        const float t = turnTo(at.turn, to.turn);
        if (d < 0.005f && std::fabs(t) < 0.01f) return false;
        const float f = d > k.jumpM ? 1.f : 1.f - std::exp(-std::max(0.f, dtMs) / k.easeMs);
        for (int i = 0; i < 3; ++i) at.off[i] += (to.off[i] - at.off[i]) * f;
        at.turn += t * f;
        return true;
    }
};

}  // namespace ride
