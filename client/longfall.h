// A copy that falls keeps to its player's height; no game (taskgate_test.exe checks it). The game side is vimp.cpp
// (fallFollow).
//
// Why (Freeroam, 2026-12-25, 0.3.10-beta.2): two players were put 800 m up by a script. One of them hung there for 6 s
// before falling, but their copy fell at once, by itself. A falling ped takes no order (taskgate.h), and all that was
// still looked at was how far off it was across, which stays 0 in a fall: the copy was 356 m under its player, lay on the
// ground long before them, and the other one was 154 m off. The rule that puts a copy back when it falls 3 m off
// (stanceRemote) comes after that gate, so it never ran while the copy fell.
// - A small fall is the game's: a step, a jump down. Nothing is touched within kLowM under, kHighM over and kSideM beside.
// - Past that the copy keeps falling, with its animation, at its player's speed and a pull to its place. Moving a falling
//   ped each frame ends its fall instead (anim.h, ChuteOpen).
// - Too far for that it is put at its place, with its player's speed so that it falls on with them.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace longfall {

constexpr float kLowM = 1.0f, kHighM = 2.5f, kSideM = 2.0f;
constexpr float kPull = 3.0f;         // of what it is off, taken back per second
constexpr float kFarM = 8.0f;         // put there at once
constexpr uint64_t kPlaceMs = 250;    // at most this often
constexpr float kTopMps = 90.0f;      // no fall is faster: a bad speed is cut to it
constexpr float kLandedMps = 1.0f;    // its player falls no more

enum class Do : uint8_t { LEAVE, STEER, PLACE };

struct Fall {
    bool on = false;
    uint64_t placedAt = 0;

    // Once a frame while the copy falls. off: the copy less its pose. `vel` is what it is to go at, for STEER and PLACE.
    Do step(const float off[3], const float player[3], uint64_t now, float vel[3]) {
        const float side = std::hypot(off[0], off[1]), all = std::hypot(side, off[2]);
        if (!std::isfinite(all) || !std::isfinite(player[0] + player[1] + player[2])) return Do::LEAVE;
        // Its player is down and it is a little over them: the game lands it.
        const bool lands = std::fabs(player[2]) < kLandedMps && off[2] > 0.3f && off[2] < kHighM && side < kSideM;
        if (lands) on = false;
        else if (off[2] < -kLowM || off[2] > kHighM || side > kSideM) on = true;
        if (!on) return Do::LEAVE;
        const bool tooFar = all > kFarM;
        if (tooFar && placedAt && now - placedAt < kPlaceMs) return Do::LEAVE;
        for (int i = 0; i < 3; ++i)
            vel[i] = std::clamp(player[i] - (tooFar ? 0.0f : off[i] * kPull), -kTopMps, kTopMps);
        if (tooFar) placedAt = now;
        return tooFar ? Do::PLACE : Do::STEER;
    }
    void over() { on = false; }
};

}  // namespace longfall
