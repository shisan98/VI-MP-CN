// The car we ride in as a passenger (V7), drawn smoothly.
//
// Another player's car is drawn in the present: carried past its newest pose along a guessed bend, put right as each pose
// comes, and turned by 2 degrees at once when its heading is off by that much. From outside that is close to where it
// really is. From its seat every correction turns the whole screen: on a real ride of 145 s its angles were written at
// once in 15 % of the frames of a bend (68 % in the hard ones), and the point it follows moved 19 times a second.
//
// A passenger needs no guess. So while we ride:
//  - the cars are drawn a moment in the past, where their poses are known (Ease): the way the driver really went;
//  - our car's place and heading come from the poses before and after that moment together (around), so that the
//    unevenness of single poses does not shake it;
//  - its angles are never written in steps: it is turned by small pushes, or its error is let out over a moment (Turn).
// No game in here: smoothride_test.cpp checks it.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "interp.h"

namespace smoothride {

constexpr uint32_t kBehindMs = 50;   // further back than people are drawn, for poses on both sides of the moment
constexpr float kEaseS = 2.0f;       // from the present to the past and back: time runs a little slower, or faster
constexpr float kHalfS = 0.11f;      // the poses used: this far to each side
constexpr float kLetOut = 12.0f;     // 1/s: an angle's error is let out as by a spring this quick, some 0.4 s
constexpr float kHardest = 0.17f;    // the hardest push (interp::turnImpulse)
// A car seen from outside is drawn in the present: its heading is a guess that each pose puts right, up to this in a hard
// bend. Followed by pushes it takes a moment, at a step it jumps.
constexpr float kSoftNearErr = 9.0f / 57.29578f;
constexpr float kSoftImpulseErr = 6.0f / 57.29578f;  // past this small pushes are too slow

// How much of the way back in time the cars are drawn. 0: the present.
struct Ease {
    float w = 0;
    void step(bool riding, float dtS) {
        const float d = std::clamp(dtS, 0.0f, 0.1f) / kEaseS;
        w = std::clamp(w + (riding ? d : -d), 0.0f, 1.0f);
    }
    // `present` and `known`: ms on the shared clock.
    uint32_t at(uint32_t present, uint32_t known) const {
        const int32_t back = static_cast<int32_t>(present - known);
        if (w <= 0.0f || back <= 0) return present;
        const float s = w * w * (3.0f - 2.0f * w);
        return present - static_cast<uint32_t>(std::lround(s * static_cast<float>(back)));
    }
};

struct Fix {
    float dt = 0;  // s from the moment asked for (before it: under 0)
    float pos[3] = {}, heading = 0;
};
struct Out {
    float pos[3] = {}, vel[3] = {}, heading = 0, rate = 0;
};

// The place, velocity, heading and turning at the moment, from the poses around it: a parabola through them, the
// near ones counting most, so that none makes a step as it comes in or goes out. `f` in any order.
// false (out untouched): too few, or not on both sides.
inline bool around(const Fix* f, size_t n, Out& out) {
    double s[5] = {}, y[4][3] = {};
    size_t used = 0;
    bool before = false, after = false;
    size_t ref = n;
    for (size_t i = 0; i < n; ++i)
        if (std::fabs(f[i].dt) < kHalfS && (ref == n || std::fabs(f[i].dt) < std::fabs(f[ref].dt))) ref = i;
    if (ref == n) return false;
    for (size_t i = 0; i < n; ++i) {
        const double x = f[i].dt / kHalfS;
        if (!(std::fabs(x) < 1.0)) continue;
        ++used;
        before |= x <= 0;
        after |= x >= 0;
        const double k = (1 - x * x) * (1 - x * x);
        const double v[4] = {double(f[i].pos[0]) - f[ref].pos[0], double(f[i].pos[1]) - f[ref].pos[1],
                             double(f[i].pos[2]) - f[ref].pos[2], std::remainder(f[i].heading - f[ref].heading, interp::kTwoPi)};
        double p = k;
        for (int e = 0; e < 5; ++e, p *= x) {
            s[e] += p;
            if (e < 3)
                for (int c = 0; c < 4; ++c) y[c][e] += p * v[c];
        }
    }
    if (used < 4 || !before || !after) return false;
    // The normal equations of a + b x + c x^2.
    const double a00 = s[0], a01 = s[1], a02 = s[2], a11 = s[2], a12 = s[3], a22 = s[4];
    const double m00 = a11 * a22 - a12 * a12, m01 = a02 * a12 - a01 * a22, m02 = a01 * a12 - a02 * a11;
    const double det = a00 * m00 + a01 * m01 + a02 * m02;
    if (!(det > 1e-5 * s[0] * s[0] * s[0])) return false;
    const double m11 = a00 * a22 - a02 * a02, m12 = a01 * a02 - a00 * a12;
    double at[4], going[4];
    for (int c = 0; c < 4; ++c) {
        at[c] = (m00 * y[c][0] + m01 * y[c][1] + m02 * y[c][2]) / det;
        going[c] = (m01 * y[c][0] + m11 * y[c][1] + m12 * y[c][2]) / det / kHalfS;
        if (!std::isfinite(at[c]) || !std::isfinite(going[c])) return false;
    }
    for (int c = 0; c < 3; ++c) {
        out.pos[c] = static_cast<float>(f[ref].pos[c] + at[c]);
        out.vel[c] = static_cast<float>(going[c]);
    }
    out.heading = f[ref].heading + static_cast<float>(at[3]);
    out.rate = static_cast<float>(going[3]);
    return true;
}

// What a push has learnt of the car, kept from frame to frame.
struct Body {
    float turns = 0;  // how fast it turns by itself (rad/s, filtered)
    float more = 0;   // the push it needs over the usual one: a heavy car, or one whose tyres take the turn away
    bool hardest = false;  // the last push was the hardest there is
    bool weak = false;     // and it was not enough: in a bend this car's angles are written instead
    void restart() { turns = more = 0, hardest = false; }
};

// The push that turns a car on its wheels as its driver's turns: interp::turnImpulse, also on a straight, and stronger
// while the car stays behind. false: not by a push.
inline bool push(float yaw, float previous, float target, float rate, float dtS, Body& body, float& impulse,
                 float mostOff = kSoftImpulseErr) {
    float& filtered = body.turns;
    if (!(dtS > 0.0f && dtS <= 0.055f) || !(std::fabs(rate) <= interp::kMaxTurnRate)) {
        body.restart();
        return false;
    }
    const float actual = std::remainder(yaw - previous, interp::kTwoPi) / dtS;
    if (!(std::fabs(actual) < 4.0f)) {
        body.restart();
        return false;
    }
    filtered += (actual - filtered) * (dtS / (dtS + 0.022f));
    const float error = std::remainder(target - yaw, interp::kTwoPi);
    if (!(std::fabs(error) < mostOff)) {
        body.weak |= body.hardest;
        return false;
    }
    body.more = std::clamp(body.more + 12.0f * error * dtS, -0.6f, 0.6f);
    const float change = 0.55f * (rate - filtered) + 5.6f * error + body.more;
    impulse = std::clamp(std::min(45.0f * dtS, 1.3f) * change, -kHardest, kHardest);
    body.hardest = std::fabs(impulse) >= kHardest;
    if (std::fabs(impulse) < 0.0025f) impulse = 0.0f;
    return true;
}

// Angles written every frame: the driver's, plus what the copy was off when this began, let out over a moment. Not
// the game's own answer plus a step: what the car does by itself between two frames is not known.
struct Turn {
    bool on = false;
    float off[3] = {}, offRate[3] = {};
    // `yawRate`: how much faster it turned than its driver as this began, so that its turning goes on from there.
    void start(const float now[3], const float target[3], float yawRate) {
        on = true;
        for (int i = 0; i < 3; ++i) off[i] = std::remainder(now[i] - target[i], interp::kTwoPi), offRate[i] = 0.0f;
        offRate[2] = std::isfinite(yawRate) ? std::clamp(yawRate, -2.0f, 2.0f) : 0.0f;
    }
    void step(const float target[3], float dtS, float out[3]) {
        const float t = std::max(dtS, 0.0f), fade = std::exp(-kLetOut * t);
        for (int i = 0; i < 3; ++i) {
            const float c = offRate[i] + kLetOut * off[i];
            off[i] = (off[i] + c * t) * fade;
            offRate[i] = (offRate[i] - kLetOut * c * t) * fade;
            // Nose straight up or down, the three angles turn over at once: nothing to let out there.
            if (std::fabs(target[0]) > 1.0f) off[i] = offRate[i] = 0.0f;
            out[i] = target[i] + off[i];
        }
    }
    bool settled() const { return std::fabs(off[0]) < 0.01f && std::fabs(off[1]) < 0.01f && std::fabs(off[2]) < 0.01f; }
    // Back to pushes: not in the middle of a bend they were too weak for. `rate`: its driver's turn (rad/s).
    bool over(const Body& body, float rate) const { return settled() && (!body.weak || std::fabs(rate) < 0.1f); }
};

}  // namespace smoothride
