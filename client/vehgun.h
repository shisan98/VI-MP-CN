// The guns of a vehicle: a plane's cannon, a helicopter's minigun, an armed car's. The decisions only, no game
// (burst_test.exe checks them); the game side is combatsync.h and boom.h.
//
// A SHOOT told no weapon but the one in its player's hand, and its point is some 40 m ahead of them. A pilot holds none,
// so a jet's cannon was a pistol's bullet out of the pilot's hand, towards a point the jet had flown past when it was
// drawn (120 m/s: 24 m in 200 ms). So after its count a SHOOT from a vehicle's own weapon says which one, and which way
// it fires as seen from the vehicle: its copy fires that weapon from its own guns, wherever it is by then.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace vehgun {

constexpr std::size_t kAt = 13, kSize = 23;  // after f32 x, y, z and u8 count: u32 weapon, i16 x, y, z (x 32767)
constexpr float kFarM = 200.0f;              // a shot goes to a point this far along its way

struct Shot {
    uint32_t weapon = 0;          // 0: none, a shot from the hand
    float dir[3] = {0, 1, 0};     // x right, y ahead, z up of the vehicle, length 1
};

// The way to `local`, a point seen from the vehicle. False: too near to have one, or not a point.
inline bool wayTo(const float local[3], float dir[3]) {
    const float n = std::sqrt(local[0] * local[0] + local[1] * local[1] + local[2] * local[2]);
    if (!std::isfinite(n) || n < 1.0f) return false;
    for (int i = 0; i < 3; ++i) dir[i] = local[i] / n;
    return true;
}

// Put after what a SHOOT has now (13 bytes); one of another size is left as it is.
inline void put(std::vector<uint8_t>& d, const Shot& s) {
    if (d.size() != kAt || !s.weapon) return;
    d.resize(kSize);
    std::memcpy(d.data() + kAt, &s.weapon, 4);
    for (int i = 0; i < 3; ++i) {
        const float v = s.dir[i] < -1.0f ? -1.0f : s.dir[i] > 1.0f ? 1.0f : s.dir[i];
        const int16_t q = static_cast<int16_t>(std::lround(v * 32767.0f));
        std::memcpy(d.data() + kAt + 4 + i * 2, &q, 2);
    }
}

// weapon 0: an older game's, or a shot from the hand.
inline Shot take(const std::vector<uint8_t>& d) {
    Shot s;
    if (d.size() < kSize) return s;
    float way[3];
    for (int i = 0; i < 3; ++i) {
        int16_t q = 0;
        std::memcpy(&q, d.data() + kAt + 4 + i * 2, 2);
        way[i] = static_cast<float>(q) / 32767.0f;
    }
    const float n = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    if (n < 0.5f) return s;
    for (int i = 0; i < 3; ++i) s.dir[i] = way[i] / n;
    std::memcpy(&s.weapon, d.data() + kAt, 4);
    return s;
}

// The bones a vehicle's guns fire from, as the game names them (joaat of weapon_1a to weapon_4d; docs/ENGINE-ADDRESSES.md):
// four sets, the first its first weapon's.
constexpr int kSets = 4, kInSet = 4;
constexpr uint32_t kBones[kSets][kInSet] = {
    {0xA9D52DFE, 0x5228FEA3, 0x1BEA9227, 0xD69D878E},
    {0x822B623F, 0x4BCD7584, 0x3DA8593A, 0x95448879},
    {0xC55E16F3, 0x2A066046, 0x59C5BFC4, 0x0E6FA919},
    {0xF20DECFE, 0x9B974012, 0x8D66A3B1, 0x372E7742},
};
// Which of them this shot leaves: those of the first set it has any of, one after another. -1: it has none.
// has: bit set * kInSet + place.
inline int barrel(uint32_t has, uint32_t shot) {
    for (int set = 0; set < kSets; ++set) {
        const uint32_t here = has >> (set * kInSet) & ((1u << kInSet) - 1);
        if (!here) continue;
        int n = 0;
        for (int i = 0; i < kInSet; ++i) n += here >> i & 1;
        int want = static_cast<int>(shot % static_cast<uint32_t>(n));
        for (int i = 0; i < kInSet; ++i)
            if ((here >> i & 1) && want-- == 0) return set * kInSet + i;
    }
    return -1;
}

// Rounds that blow up. Fired here again they would blow up here too, and be told as an explosion of ours. An explosion
// beside the way of such a shot is not ours to tell, and that weapon is shown with a plain bullet from then on (its
// player's game tells its explosions).
struct Rounds {
    static constexpr float kNearM = 6.0f;
    static constexpr uint64_t kForMs = 1500;
    struct Way { float from[3], to[3]; uint64_t at = 0; uint32_t weapon = 0; };
    Way ways[32] = {};
    uint32_t next = 0;
    uint32_t blowUp[8] = {};
    uint32_t known = 0;

    bool explosive(uint32_t weapon) const {
        for (uint32_t i = 0; i < known && i < 8; ++i)
            if (blowUp[i] == weapon) return true;
        return false;
    }
    void fired(const float from[3], const float to[3], uint32_t weapon, uint64_t now) {
        Way& w = ways[next++ % 32];
        for (int i = 0; i < 3; ++i) w.from[i] = from[i], w.to[i] = to[i];
        w.at = now;
        w.weapon = weapon;
    }
    // The weapon whose round made the explosion at p, 0: none of them.
    uint32_t made(const float p[3], uint64_t now) {
        for (Way& w : ways) {
            if (!w.weapon || now - w.at > kForMs) continue;
            float along = 0, len = 0, off = 0;
            for (int i = 0; i < 3; ++i) {
                const float d = w.to[i] - w.from[i];
                along += (p[i] - w.from[i]) * d;
                len += d * d;
            }
            float t = len > 0 ? along / len : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            for (int i = 0; i < 3; ++i) {
                const float d = p[i] - (w.from[i] + (w.to[i] - w.from[i]) * t);
                off += d * d;
            }
            if (off > kNearM * kNearM) continue;
            if (!explosive(w.weapon) && known < 8) blowUp[known++] = w.weapon;
            return w.weapon;
        }
        return 0;
    }
};

}  // namespace vehgun
