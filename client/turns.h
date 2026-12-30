// How a copy on foot follows its player round a turn: pure rules, no game calls (tests in gait_test.cpp).
//
// Measured in the game with 12 bots that repeated the poses of a real player's walk, 23-12. Told to go the other way, the
// game turns a walking ped with its own pivot 0.25 s later when the order's pace is a brisk one (1.6), 0.95 s later under
// 1.55. A copy was told up to 0.3 s late (orders were weighed every 200 ms, from the pose drawn 0.1 s behind the newest),
// and it left the pivot at 3 to 4 m/s whatever pace was held, for over a second: up to 1.7 m past a player who walked at
// 1.4 m/s, and further off at the next turn (3.4 m at most, 5 m in turns made on the spot).
#pragma once
#include "gait.h"

#include <cmath>

namespace turns {

// Its player's newest pose goes another way than the one drawn (over 20 degrees): the copy goes by the newest.
inline bool newestLeads(const float drawn[2], const float newest[2]) {
    const float d = std::hypot(drawn[0], drawn[1]), n = std::hypot(newest[0], newest[1]);
    return n > 0.5f && d > 0.1f && (drawn[0] * newest[0] + drawn[1] * newest[1]) / (d * n) < 0.94f;
}

// ...or than the copy's order (over 25 degrees): a new order is weighed in this frame, not at the next of its turns.
constexpr uint64_t kOrderRestMs = 60;
inline bool leavesOrder(const float order[2], const float newest[2], uint64_t orderAgeMs) {
    const float n = std::hypot(newest[0], newest[1]);
    return orderAgeMs >= kOrderRestMs && n > 0.5f && (order[0] * newest[0] + order[1] * newest[1]) / n < 0.9f;
}

// Where a copy is to go, and how fast: its player's velocity and 0.6 m/s for each metre it is off, whichever way. The
// gap to the side counts too: round a bend a copy was 2.5 m to the side at its player's own pace, and stayed there.
struct Way {
    float dir[2] = {0.0f, 0.0f};
    float mps = 0.0f;    // 0: its player stands, there is no way
    bool bends = false;  // the way is another than its player's
};
constexpr float kCloseGain = 0.6f, kSlowest = 0.35f;
inline Way wayTo(const float off[2], const float vel[2]) {
    Way w;
    const float v = std::hypot(vel[0], vel[1]);
    if (!(v > 0.5f)) return w;
    const float x = vel[0] + kCloseGain * off[0], y = vel[1] + kCloseGain * off[1], l = std::hypot(x, y);
    const float cap = v < gait::kRunMps ? gait::kWalkCatchFar * v : 1.4f * v + 1.0f;
    w.mps = std::fmin(std::fmax(l, kSlowest * v), cap);
    w.dir[0] = vel[0] / v;
    w.dir[1] = vel[1] / v;
    if (l > kSlowest * v) {
        w.dir[0] = x / l;
        w.dir[1] = y / l;
        w.bends = (x * vel[0] + y * vel[1]) / (l * v) < 0.985f;
    }
    return w;
}

// Its player turned back while the copy is still short of the corner: it walks on and turns there. Turned at once it
// comes out of the pivot level with its player, at twice the pace, and passes them.
constexpr float kPivotS = 0.4f, kCoastS = 0.25f, kLeaveGapM = 0.8f;
inline bool shortOfCorner(const float order[2], const float off[2], const float newest[2], float ownMps) {
    const float n = std::hypot(newest[0], newest[1]);
    if (!(n > 0.5f) || !(ownMps > 0.5f)) return false;
    const float x = newest[0] / n, y = newest[1] / n;
    if (x * order[0] + y * order[1] >= -0.17f) return false;  // no turn back
    return off[0] * x + off[1] * y + kPivotS * n + kCoastS * ownMps < kLeaveGapM;
}

// The most a walking copy goes at, this far behind (m, ahead: under 0): there in about a second.
inline float walkLimit(float mps, float behindM) {
    return std::fmin(std::fmax(mps + (behindM > 0.0f ? 1.0f : 0.8f) * behindM, kSlowest * mps), 2.2f * mps + 0.4f);
}

// What is left of the velocity of a copy that goes over its limit: 1 leaves it. The pace held does not slow it, its
// velocity does. (Not a run's: written on a running copy it changed nothing, 21-12.) One that goes back is about to turn.
constexpr float kOverMps = 0.3f, kKeepMps = 0.5f;
inline float slowTo(float ownMps, float limitMps, bool goesBack) {
    if (goesBack || !(ownMps > limitMps + kOverMps)) return 1.0f;
    return std::fmin(1.0f, std::fmax(limitMps, kKeepMps) / ownMps);
}

// A player who raises a weapon out of a run stands within 0.1 s. The game lets a copy run on for over a second under any
// aim order, and a velocity written on it does nothing: 3 to 4 m past (every one of 8 stops, a real player's run played by
// bots, 25-12). Its tasks are cleared at once instead, when it goes that much faster than its player goes that way and it
// still has to go.
constexpr float kAimCloseGain = 5.0f, kAimOverMps = 1.0f;
constexpr uint64_t kAimStopRestMs = 700;
inline bool aimStops(const float own[2], const float newest[2], const float off[2]) {
    const float o = std::hypot(own[0], own[1]);
    if (!(o > gait::kStartRunMps)) return false;
    const float x = own[0] / o, y = own[1] / o;
    return o > std::fmax(0.0f, newest[0] * x + newest[1] * y) + kAimCloseGain * std::fmax(0.0f, off[0] * x + off[1] * y) + kAimOverMps;
}

}  // namespace turns
