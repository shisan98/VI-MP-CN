// The stun gun (C17), with no game: stun_test.exe checks it. The game side is combatsync.h.
//
// A HIT already carries its weapon, so nothing new goes on the wire:
// - The shooter: a discharge may take no health from a copy, or a point (under combat::kMinDrop), and was then never
//   told. Fire tells, once per shot, that ours reached a player's copy: a HIT of 1 damage with the stun gun's hash,
//   unless the usual HIT (damage of 2 or more) went for that shot. An older victim's game loses that 1 health.
// - The victim: Down puts our own ped down for kDownMs when a HURT comes with the stun gun, unless this game's own damage
//   did it already. Not again while down, nor kSpareMs after: nobody is kept on the ground. The others see it by the
//   ragdoll our animation state already tells.
#pragma once
#include <cmath>
#include <cstdint>

#include "speclists.h"

namespace stun {

constexpr uint32_t kStunGun = speclists::itemOf("weaponspec_special_stungun_default");
constexpr float kReachM = 15.0f;    // a copy farther than this from us is not reached
constexpr float kOnLineM = 0.6f;    // its middle this close to the shot's line: hit
constexpr float kTallM = 0.6f;     // ... give or take this in height: the head or the legs are hit as well
constexpr float kNearLineM = 3.0f;  // ... or this close and the game says it is being stunned
constexpr float kPastM = 1.0f;      // it may stand this much past the point aimed at (a wall in front stops the shot)
constexpr uint64_t kWaitMs = 250;   // the usual HIT for this shot has gone by then (combat::kHitSumMs, and a margin); both: one fall
constexpr uint64_t kDownMs = 4000;
constexpr uint64_t kSpareMs = 3000;
constexpr uint64_t kLetGameMs = 150;  // the game's own reaction to the damage shows by then

inline bool isStunGun(uint64_t weapon) { return static_cast<uint32_t>(weapon) == kStunGun; }

// How far a ped with its middle at `at` is from the line from `from` to `to`, or -1: behind, out of reach or past the point aimed at.
inline float offLine(const float from[3], const float to[3], const float at[3]) {
    float d[3], v[3], len = 0, t = 0, reach = 0, off = 0;
    for (int i = 0; i < 3; ++i) {
        d[i] = to[i] - from[i];
        v[i] = at[i] - from[i];
        len += d[i] * d[i];
        reach += v[i] * v[i];
    }
    len = std::sqrt(len);
    if (!std::isfinite(len) || !std::isfinite(reach) || len < 0.01f || reach > kReachM * kReachM) return -1;
    for (int i = 0; i < 3; ++i) t += v[i] * d[i] / len;
    if (t < 0 || t > len + kPastM) return -1;
    for (int i = 0; i < 3; ++i) {
        float p = std::fabs(v[i] - d[i] / len * t);
        if (i == 2) p = p > kTallM ? p - kTallM : 0;
        off += p * p;
    }
    return std::sqrt(off);
}

// Our shots with the stun gun at one copy.
struct Fire {
    uint64_t shotAt = 0;  // the shot being judged (0: none)
    bool onLine = false, stunnedBefore = false, stunned = false, told = false;

    // We fired it: `off` is offLine for the copy, `isStunned` what the game says of the copy at that moment.
    void shot(float off, bool isStunned, uint64_t now) {
        if (shotAt || off < 0 || off > kNearLineM) return;
        *this = Fire{};
        shotAt = now ? now : 1;
        onLine = off <= kOnLineM;
        stunnedBefore = isStunned;
    }
    // Each frame. `hitTold`: a HIT with its damage went to its player this frame. True: tell its player now.
    bool step(bool isStunned, bool hitTold, uint64_t now) {
        if (!shotAt) return false;
        told = told || hitTold;
        stunned = stunned || (isStunned && !stunnedBefore);
        if (now - shotAt < kWaitMs) return false;
        bool tell = !told && (onLine || stunned);
        *this = Fire{};
        return tell;
    }
};

enum class Do { None, PutDown, GetUp };

// Our own ped, stunned by another player.
struct Down {
    uint64_t hitAt = 0;    // a stun waits for the game's own reaction (0: none)
    uint64_t downAt = 0;   // we put it down (0: not)
    uint64_t spareTo = 0;  // no stun is taken before this
    uint32_t left = 0;     // stuns the game played by itself

    // A HURT with the stun gun; whether it counts.
    bool hit(uint64_t now) {
        if (hitAt || downAt || now < spareTo) return false;
        hitAt = now ? now : 1;
        return true;
    }
    // Each frame. `able`: alive, on foot, the ped the stun was for. `isDown`: the game has it stunned or in a ragdoll.
    Do step(bool able, bool isDown, uint64_t now) {
        if (hitAt) {
            if (!able) {
                hitAt = 0;
            } else if (isDown) {
                hitAt = 0;
                ++left;
                spareTo = now + kDownMs + kSpareMs;
            } else if (now - hitAt >= kLetGameMs) {
                hitAt = 0;
                downAt = now ? now : 1;
                return Do::PutDown;
            }
            return Do::None;
        }
        if (downAt && (!able || now - downAt >= kDownMs)) {
            downAt = 0;
            spareTo = now + kSpareMs;
            return able ? Do::GetUp : Do::None;
        }
        return Do::None;
    }
};

}  // namespace stun
