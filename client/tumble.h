// A copy that rolls on the ground stays with its player; no game (anim_test.exe checks it). The game side is animsync.h
// (stanceRemote).
//
// Why (Freeroam, 2026-12-26, 0.4.0-beta.2): a player jumped out of a car at 48 m/s and slid for 4.3 s. Their copy was given
// that speed once, went its own way, and was put back at its pose once a second. Being put there takes its speed and ends its
// ragdoll: it stood up and was knocked out again three times while its player rolled, up to 24 m from it.
// - While its player goes fast, a copy that is a little off is pulled along by its speed. Its limbs stay the game's.
// - Too far for that it is put there, with its player's speed so that it rolls on with them.
// - Its player nearly still: as before, put there past the caller's distance.
//
// And it stays on the ground (Freeroam, 2026-12-26, two players, 74 falls). One who lies says a height up to 0.9 m under the
// one they stand at. A copy that still stood was put at that height, so with its legs in the ground, and knocked out there:
// 6 of the 42 put there fell through the map, 6 to 67 m down, and came back only once their get-up was over, 2 to 4 s later.
// None of the 32 that were not put there did.
// - A copy is put no lower than it stands (standZ). What it drops from there is what it falls anyway.
// - One that is under its player all the same, lying or getting up, is put back at once (Sunk).
//
// And it gets up beside its player (the same session): 41 of 74 copies began to get up more than 1 m from their player, over
// 1.8 m for a quarter of all, and played it there for up to 5.6 s, since a copy under 2.5 m off was left where it lay and one that
// got up was not moved at all. Its player stood beside themself.
// - Its player nearly still, one that lies is drawn to them, slowly and for a moment (Roll::nearer).
// - One that gets up glides the rest while it does (Glide).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace tumble {

constexpr float kFastMps = 3.0f;      // its player still slides or flies
constexpr float kOffM = 0.6f;         // less is left to the game
constexpr float kPull = 4.0f;         // of what it is off, taken back per second
constexpr float kPullTopMps = 12.0f;  // ...and never faster than this
constexpr float kFarM = 8.0f;         // put there
constexpr uint64_t kSteerMs = 50;     // a push at most this often: the limbs move by themselves in between
constexpr uint64_t kPlaceMs = 1000;

enum class Do : uint8_t { LEAVE, STEER, PLACE };

struct Roll {
    uint64_t steeredAt = 0, placedAt = 0;
    uint64_t slowSince = 0;
    uint32_t steers = 0, places = 0;
    float worstM = 0;
    void start(uint64_t now) {
        *this = Roll{};
        placedAt = now;  // it was put at its pose as it went down
    }
    static bool fast(const float player[3]) { return std::hypot(std::hypot(player[0], player[1]), player[2]) > kFastMps; }
    // Once a frame while the copy lies and its player is fast. off: the copy less its pose. `vel` is for STEER and PLACE.
    Do step(const float off[3], const float player[3], uint64_t now, float vel[3]) {
        const float all = std::hypot(std::hypot(off[0], off[1]), off[2]);
        if (!std::isfinite(all) || !std::isfinite(player[0] + player[1] + player[2])) return Do::LEAVE;
        worstM = std::max(worstM, all);
        if (all > kFarM && now - placedAt >= kPlaceMs) {
            for (int i = 0; i < 3; ++i) vel[i] = player[i];
            placedAt = steeredAt = now;
            ++places;
            return Do::PLACE;
        }
        if (all < kOffM || now - steeredAt < kSteerMs) return Do::LEAVE;
        const float pull = std::min(all * kPull, kPullTopMps) / all;
        for (int i = 0; i < 3; ++i) vel[i] = player[i] - off[i] * pull;
        steeredAt = now;
        ++steers;
        slowSince = 0;
        return Do::STEER;
    }
    // The same while its player is nearly still. Not for long: something may stand between the two.
    static constexpr float kNearerMps = 3.0f;
    static constexpr uint64_t kNearerMs = 1500;
    bool nearer(const float off[3], uint64_t now, float vel[3]) {
        const float all = std::hypot(std::hypot(off[0], off[1]), off[2]);
        if (!std::isfinite(all)) return false;
        if (!slowSince) slowSince = now;
        if (now - slowSince > kNearerMs || all < kOffM || now - steeredAt < kSteerMs) return false;
        const float pull = std::min(all * kPull, kNearerMps) / all;
        for (int i = 0; i < 3; ++i) vel[i] = -off[i] * pull;
        steeredAt = now;
        return true;
    }
};

constexpr float kStandM = 0.95f;   // a ped's own position over the ground it stands on (0.94 in the logs)
constexpr float kUnderM = 0.5f;    // a pose this far under the ground found is still taken for one on it (a slope)
constexpr float kProbeM = 0.6f;    // the ground is looked for from this far over the pose
// The height to put a copy at for its player's height, over the ground found there.
inline float standZ(float poseZ, bool haveGround, float groundZ) {
    if (!haveGround || !std::isfinite(groundZ)) return poseZ;
    const float up = poseZ - groundZ;
    return up > -kUnderM && up < kStandM ? groundZ + kStandM : poseZ;
}

// A copy that lies or gets up, further under its player than one who lies is under one who stands.
constexpr float kSunkM = 1.6f;
constexpr float kFallsMps = 3.0f;  // its player falls too: it is on its way
constexpr uint64_t kSunkMs = 500;
struct Sunk {
    uint64_t at = 0;
    bool due(float copyZ, float poseZ, float playerUpMps, uint64_t now) {
        if (!std::isfinite(copyZ) || !std::isfinite(poseZ) || poseZ - copyZ < kSunkM || playerUpMps < -kFallsMps) return false;
        if (at && now - at < kSunkMs) return false;
        at = now;
        return true;
    }
};

// A copy that gets up, moved along the ground to its player who stands: 2.7 m in about a second.
struct Glide {
    static constexpr float kStillMps = 1.0f;  // its player walks off: that is GetUp's and UpCut's (anim.h)
    static constexpr float kNearM = 0.05f, kLevelM = 1.0f;
    uint64_t at = 0;
    float wentM = 0;
    // Each frame. offM: how far over the ground, offZ: up or down. How far to move it now (m).
    float step(float offM, float offZ, float playerMps, uint64_t now) {
        const float dt = at && now > at && now - at < 100 ? static_cast<float>(now - at) / 1000.0f : 0.016f;
        at = now;
        if (!std::isfinite(offM + offZ + playerMps) || playerMps > kStillMps || offM < kNearM || offM > kFarM || std::fabs(offZ) > kLevelM) return 0;
        const float go = std::min(offM, std::min(4.0f * offM, 1.0f + offM) * dt);
        wentM += go;
        return go;
    }
};

}  // namespace tumble
