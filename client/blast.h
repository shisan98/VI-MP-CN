// Another player's explosion throws our own ped (X8), with no game: blast_test.exe checks it. The game side is
// combatsync.h, and boom.h shows the explosion.
//
// Whoever sees an explosion made for another game's is explosion proof meanwhile (boomshield.h), so it neither hurt nor
// moved them. The harm comes as a HURT the server let through, from the player whose explosion it was: a HURT that
// comes just after an explosion of theirs near us is that explosion's, and throws us away from it, the harder the more
// it hurt. No HURT (PvP off, a passive player, one's own team), no throw. The others see it by the ragdoll and the
// speed our animation state and poses already tell.
//
// Cars need none of this: our own are left unprotected when the server says the explosion may harm us
// (EXPLOSION_HARMS), and the game itself throws and dents them.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace blast {

constexpr uint8_t kHarms = 2;       // EVENT_EXPLOSION's flags, bit 1, from the server: its player may harm us
constexpr uint64_t kPairMs = 1000;  // the HURT comes this soon: the harm shows 140 to 220 ms after the blast, a HIT sums a while
constexpr float kReachM = 12.0f;
constexpr int kMinDamage = 15;      // less than this is a graze, or the burning after it
constexpr float kBaseMps = 3.0f, kPerDamage = 0.05f, kMaxMps = 9.0f, kUp = 0.5f;
constexpr uint64_t kDownMs = 1800;

struct Shown {
    uint16_t from;
    float p[3];
    uint64_t t;
};

struct Blasts {
    std::vector<Shown> shown;

    void add(uint16_t from, const float p[3], uint64_t now) {
        shown.erase(std::remove_if(shown.begin(), shown.end(), [&](const Shown& s) { return now - s.t > kPairMs; }), shown.end());
        if (shown.size() < 32) shown.push_back({from, {p[0], p[1], p[2]}, now});
    }
    // A HURT of `damage` by player `from`, with us at `me`: whether an explosion of theirs did it, and the speed it
    // gives us. Each explosion throws us once.
    bool hurt(uint16_t from, int damage, const float me[3], uint64_t now, float vel[3]) {
        if (damage < kMinDamage) return false;
        auto best = shown.end();
        float bestD = kReachM;
        for (auto s = shown.begin(); s != shown.end(); ++s) {
            if (s->from != from || now - s->t > kPairMs) continue;
            const float dx = me[0] - s->p[0], dy = me[1] - s->p[1], dz = me[2] - s->p[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d <= bestD) best = s, bestD = d;
        }
        if (best == shown.end()) return false;
        const float dx = me[0] - best->p[0], dy = me[1] - best->p[1], flat = std::sqrt(dx * dx + dy * dy);
        const float speed = std::min(kMaxMps, kBaseMps + kPerDamage * static_cast<float>(damage));
        vel[0] = flat > 0.1f ? dx / flat * speed : 0.f;  // right on top of it: straight up
        vel[1] = flat > 0.1f ? dy / flat * speed : 0.f;
        vel[2] = speed * kUp;
        shown.erase(best);
        return true;
    }
};

// Our own ped, thrown: down for kDownMs, then up again.
struct Down {
    uint64_t at = 0;  // 0: not down

    void start(uint64_t now) { at = now ? now : 1; }
    // Each frame: true once, when it is to get up. `able`: alive, on foot, the ped that was thrown.
    bool up(bool able, uint64_t now) {
        if (!at || (able && now - at < kDownMs)) return false;
        at = 0;
        return able;
    }
};

}  // namespace blast
