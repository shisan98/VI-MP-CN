// The petrol in a vehicle's tank (D18), with no game: fuel_test.exe checks it. The game side is fuelsync.h.
//
// Each game burned its own copy's petrol, so a car one player ran dry was full again for the next driver. Now the owner
// of a vehicle says how full its tank is: NODE_FUEL (31, on a vehicle: u16, 0 empty .. 65535 full; the server passes it on
// as any node, an older client ignores it). The others keep their copy's tank there, so whoever drives it next starts
// with what was left. A vehicle with no tank says nothing.
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

namespace fuel {

constexpr uint8_t NODE_FUEL = 31;
constexpr uint64_t kLookMs = 1000;   // each vehicle's tank is looked at this often, so it is said once a second at most
constexpr float kSayStep = 0.01f;    // said when it moved this much of a tank ...
constexpr float kSayFine = 0.001f;   // ... or this much, once it has been kSettleMs since the last time
constexpr uint64_t kSettleMs = 10000;
constexpr float kSame = 0.002f;      // a copy's tank this near what was said is left alone
constexpr int kTries = 5;            // a tank that does not take what was said is left to the game after this many

inline uint16_t pack(float full) {
    if (!(full > 0.0f)) return 0;
    return full >= 1.0f ? 65535 : static_cast<uint16_t>(std::lround(full * 65535.0f));
}
inline float unpack(uint16_t v) { return v / 65535.0f; }
inline std::vector<uint8_t> write(uint16_t v) { return {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)}; }
inline bool read(const std::vector<uint8_t>& d, uint16_t& v) {
    if (d.size() < 2) return false;
    v = static_cast<uint16_t>(d[0] | d[1] << 8);
    return true;
}

enum class Do { None, Say, Fill };  // Fill: set our vehicle's tank to what was said

// One vehicle shared with us or by us.
struct Tank {
    bool have = false;    // someone said how full it is (we or its owner)
    uint16_t said = 0;
    uint64_t saidAt = 0;
    uint64_t entity = 0;  // our game's vehicle it was last seen as
    bool taken = false;   // that vehicle has had what was said since: what differs now happened here
    int tries = 0;

    void heard(uint16_t v, uint64_t now) {
        if (!have || v != said) taken = false, tries = 0;
        have = true;
        said = v;
        saidAt = now;
    }
    // A look at it: `ours`, we are its owner; `full`, its tank in our game (0..1).
    Do step(uint64_t veh, bool ours, float full, uint64_t now) {
        if (veh != entity) entity = veh, taken = false, tries = 0;
        if (!have) {
            if (!ours) return Do::None;
            return say(full, now);
        }
        const float off = std::fabs(full - unpack(said));
        // Both an empty tank and a drop left in it stop or run an engine: never "near enough".
        const bool same = off <= kSame && (said == 0) == (pack(full) == 0);
        if (!taken || !ours) {
            if (same) {
                taken = true;
                tries = 0;
                return Do::None;
            }
            if (tries < kTries) {
                ++tries;
                return Do::Fill;
            }
            if (!ours) return Do::None;
            taken = true;  // it does not take it: ours to say from here on
        }
        const bool edge = (said == 0) != (pack(full) == 0);
        if (off >= kSayStep || (edge && off > 0.0f) || (off >= kSayFine && now - saidAt >= kSettleMs)) return say(full, now);
        return Do::None;
    }

private:
    Do say(float full, uint64_t now) {
        have = taken = true;
        said = pack(full);
        saidAt = now;
        return Do::Say;
    }
};

}  // namespace fuel
