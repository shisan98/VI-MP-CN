// What a server script tells a player's own game to do with its player, or with a vehicle it runs: SetEntityCoords, SetEntityHeading,
// FreezeEntityPosition, SetPlayerWantedLevel, ClearPlayerWantedLevel, GiveWeaponToPed, RemoveWeaponFromPed,
// RemoveAllPedWeapons and SetPedArmour, called on the server. Only the player's game
// can do them, so the server sends them there. The decisions only, with no game (playerorder_test.exe); the game side is
// playerorders.h.
//
// It travels as a script event (KIND_EVENT) named kEvent, which the server's own Lua sends (server/src/prelude.lua): a
// msgpack array of one string, `u8 what` and its data, little endian. A client that does not know it has no handler of
// that name, and does nothing.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace playerorder {

constexpr const char* kEvent = "__vimp_internal:player";

enum What : uint8_t {
    kCoords = 1,   // f32 x, y, z
    kHeading = 2,  // f32, as SetEntityHeading takes it
    kFreeze = 3,   // u8
    kStars = 4,    // u8, 0 to 5: 0 clears them
    kCarCoords = 5,   // u16 the vehicle's net id, f32 x, y, z
    kCarHeading = 6,  // u16 the vehicle's net id, f32
    kGive = 7,        // u32 the weapon item's hash, u16 rounds
    kTake = 8,        // u32 the weapon item's hash, 0: every weapon
    kArmour = 9,      // u8, 0 to 100
};

constexpr float kMapEdge = 20000.0f;  // m: nothing is farther from the middle of the map
constexpr int kMaxStars = 5;
constexpr float kFar = 150.0f;          // m: a move longer than this waits for the ground there
constexpr uint64_t kGroundMs = 1500;    // that wait: the player is held still, and the ground asked for
constexpr uint64_t kStarsEveryMs = 500; // between two tries at the stars
constexpr uint64_t kWeaponsEveryMs = 500;   // between two tries while our player has no inventory yet
constexpr uint64_t kWeaponsForMs = 60000;   // then the order is given up
constexpr size_t kMaxWeapons = 64;          // orders kept waiting
constexpr int kMaxRounds = 9999, kMaxArmour = 100;
constexpr uint64_t kStarsForMs = 5000;  // then it is given up

struct Order {
    uint8_t what = 0;
    float v[3] = {0, 0, 0};  // kCoords, or kHeading in the first
    int n = 0;               // kFreeze, kStars, kArmour; the rounds of kGive
    uint32_t item = 0;       // kGive, kTake
    uint16_t net = 0;        // kCarCoords, kCarHeading
};

// The string in the event's arguments: a msgpack array of one str or bin of less than 256 bytes.
inline std::optional<std::string> payload(const std::string& args) {
    const auto b = [&](size_t i) { return static_cast<uint8_t>(args[i]); };
    if (args.size() < 2 || b(0) != 0x91) return {};
    size_t at = 2, len = 0;
    if ((b(1) & 0xe0) == 0xa0) len = b(1) & 0x1f;
    else if ((b(1) == 0xd9 || b(1) == 0xc4) && args.size() > 2) len = b(2), at = 3;
    else return {};
    if (args.size() != at + len) return {};
    return args.substr(at);
}

// Bytes after the ones known are a newer server's.
inline std::optional<Order> decode(const std::string& args) {
    const auto p = payload(args);
    if (!p || p->empty()) return {};
    Order o;
    o.what = static_cast<uint8_t>((*p)[0]);
    const bool car = o.what == kCarCoords || o.what == kCarHeading;
    const size_t head = car ? 3 : 1;
    if (p->size() < head) return {};
    if (car) o.net = static_cast<uint16_t>(static_cast<uint8_t>((*p)[1]) | static_cast<uint8_t>((*p)[2]) << 8);
    const auto number = [&](int i) {
        std::memcpy(&o.v[i], p->data() + head + 4 * i, 4);
        return std::isfinite(o.v[i]);
    };
    switch (o.what) {
    case kCoords:
    case kCarCoords:
        if (p->size() < head + 12) return {};
        for (int i = 0; i < 3; ++i)
            if (!number(i) || std::fabs(o.v[i]) > kMapEdge) return {};
        return o;
    case kHeading:
    case kCarHeading:
        if (p->size() < head + 4 || !number(0)) return {};
        return o;
    case kFreeze:
    case kStars:
        if (p->size() < 2) return {};
        o.n = static_cast<uint8_t>((*p)[1]);
        if (o.what == kFreeze) o.n = o.n != 0;
        else if (o.n > kMaxStars) o.n = kMaxStars;
        return o;
    case kArmour:
        if (p->size() < 2) return {};
        o.n = std::min<int>(static_cast<uint8_t>((*p)[1]), kMaxArmour);
        return o;
    case kGive:
    case kTake:
        if (p->size() < (o.what == kGive ? 7u : 5u)) return {};
        std::memcpy(&o.item, p->data() + 1, 4);
        if (o.what == kTake) return o;
        if (!o.item) return {};
        o.n = static_cast<uint8_t>((*p)[5]) | static_cast<uint8_t>((*p)[6]) << 8;
        o.n = std::min(o.n, kMaxRounds);
        return o;
    default: return {};
    }
}

// The weapons a script gave or took, done in the order they came. A script may ask as soon as the player joins, before
// there is a player with an inventory: they wait for it.
struct Weapons {
    std::deque<std::pair<Order, uint64_t>> waiting;  // with when it is given up
    uint64_t next = 0;

    // false: too many wait already.
    bool ask(const Order& o, uint64_t now) {
        if (waiting.size() >= kMaxWeapons) return false;
        waiting.push_back({o, now + kWeaponsForMs});
        return true;
    }
    // The orders to do now. `ready`: our player has an inventory; asked only when an order waits.
    template <class Ready> std::vector<Order> step(Ready ready, uint64_t now) {
        std::vector<Order> out;
        if (waiting.empty() || now < next) return out;
        if (ready()) {
            for (auto& w : waiting) out.push_back(w.first);
            waiting.clear();
            return out;
        }
        next = now + kWeaponsEveryMs;
        while (!waiting.empty() && now >= waiting.front().second) waiting.pop_front();
        return out;
    }
};

// The stars asked for. The game raises them to a level at once, and has no way down but to clear them, which it does a
// moment later: so down is a clear, and then a raise once they are gone.
struct Stars {
    enum Do : uint8_t { kNothing, kClear, kRaise };
    int want = -1;  // -1: nothing asked
    uint64_t until = 0, next = 0;

    void ask(int n, uint64_t now) { want = n, until = now + kStarsForMs, next = now; }
    // Called each frame with the stars the game shows now.
    Do step(int have, uint64_t now) {
        if (want < 0) return kNothing;
        if (have == want || now >= until) {
            want = -1;
            return kNothing;
        }
        if (now < next) return kNothing;
        next = now + kStarsEveryMs;
        return have > want ? kClear : kRaise;
    }
};

// The player held still: by a script's order, until another; and for a moment after a long move.
struct Hold {
    bool asked = false;
    uint64_t groundUntil = 0;
    bool held = false;  // what the game was last told

    // 1: hold it now, 0: let it go, -1: as it is. `again`: a new body, which knows nothing of it.
    int step(uint64_t now, bool again = false) {
        const bool want = asked || now < groundUntil;
        if (want == held && !(again && want)) return -1;
        held = want;
        return want ? 1 : 0;
    }
};

// A vehicle of ours a script moved far, held still at its new place while the ground there loads. Where we are not near
// it no ground loads, so it is held until we are, or until it is no longer ours: another player's or the server's.
struct CarHold {
    uint16_t net = 0;
    float at[3] = {0, 0, 0};
    uint64_t until = 0;

    bool over(bool ours, float metres, uint64_t now) const { return !ours || (now >= until && metres <= kFar); }
};

}  // namespace playerorder
