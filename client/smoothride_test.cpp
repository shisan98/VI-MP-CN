// smoothride_test: the car we ride in as a passenger (smoothride.h), no game.
//
// A drive made up here, seen from its passenger's seat: 30 poses a second, each stamped up to 4 ms off as in real games,
// 130 ms on the way. The copy is a simple body that keeps its turn for a while, as a car on its tyres does.
#include "smoothride.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace smoothride;

struct At {
    float pos[3], heading, rate;
};
// Straight, a bend that tightens to 0.9 rad/s, and the other way round, at 25 m/s.
static std::vector<At> drive() {
    std::vector<At> d;
    double x = 0, y = 0, h = 0;
    for (int ms = 0; ms < 12000; ++ms) {
        const double t = ms / 1000.0;
        const double w = t < 2 ? 0 : 0.9 * std::sin((t - 2) * 0.9);
        d.push_back({{static_cast<float>(x), static_cast<float>(y), 5.0f}, static_cast<float>(std::remainder(h, 6.2831853)), static_cast<float>(w)});
        h += w / 1000;
        x += -std::sin(h) * 25 / 1000;
        y += std::cos(h) * 25 / 1000;
    }
    return d;
}

static void testAround() {
    // A steady bend, its poses unevenly spaced: the bend itself, in place, speed and turn.
    Fix f[7];
    const float at[7] = {-0.104f, -0.071f, -0.03f, 0.001f, 0.036f, 0.064f, 0.1f};
    for (int i = 0; i < 7; ++i) {
        const float a = 3.1f + 0.6f * at[i], r = 20.0f / 0.6f;
        f[i].dt = at[i];
        f[i].heading = std::remainder(a, interp::kTwoPi);  // passes from pi to -pi on the way
        f[i].pos[0] = -4000 + r * std::cos(a);
        f[i].pos[1] = 5000 + r * std::sin(a);
        f[i].pos[2] = 7;
    }
    Out o;
    assert(around(f, 7, o));
    const float r = 20.0f / 0.6f;
    assert(std::hypot(o.pos[0] - (-4000 + r * std::cos(3.1f)), o.pos[1] - (5000 + r * std::sin(3.1f))) < 0.01f);
    assert(std::fabs(std::hypot(o.vel[0], o.vel[1]) - 20) < 0.1f && std::fabs(o.vel[2]) < 0.01f);
    assert(std::fabs(std::remainder(o.heading - 3.1f, interp::kTwoPi)) < 0.001f && std::fabs(o.rate - 0.6f) < 0.01f);

    // Too few, or only on one side: not from here.
    assert(!around(f, 3, o));
    for (Fix& x : f) x.dt -= 0.2f;
    assert(!around(f, 7, o));
}

static void testEase() {
    Ease e;
    assert(e.at(5000, 4700) == 5000);  // not riding: the present
    uint32_t last = 0;
    for (int i = 0; i < 180; ++i) {  // 3 s at 60 frames a second
        const uint32_t now = 100000 + i * 1000 / 60, t = e.at(now, now - 300);
        if (i) assert(t > last && t - last <= 21 + 1);  // time always runs on, never fast
        last = t;
        e.step(true, 1 / 60.f);
    }
    assert(e.w == 1.0f && e.at(5000, 4700) == 4700);
    for (int i = 0; i < 180; ++i) e.step(false, 1 / 60.f);
    assert(e.w == 0.0f);
    e.step(true, 5.0f);  // a stall is not seconds of ease
    assert(e.w < 0.06f);
    assert(Ease{1.0f}.at(100, 0xFFFFFFF0u) == 0xFFFFFFF0u);  // the clock wraps
    assert(Ease{1.0f}.at(5000, 5100) == 5000);
}

static void testTurn() {
    // 5 degrees off as it begins: no step, and gone after a moment, while its driver turns on.
    Turn t;
    float now[3] = {0.02f, 0.0f, 0.4f}, want[3] = {0.0f, 0.0f, 0.4f - 0.087f}, out[3], prev = now[2];
    t.start(now, want, 0);
    for (int i = 0; i < 60; ++i) {
        want[2] += 0.5f / 60;
        t.step(want, 1 / 60.f, out);
        assert(std::fabs(out[2] - prev) < 0.02f);
        prev = out[2];
    }
    assert(t.settled() && std::fabs(out[2] - want[2]) < 0.005f);
    // Across the back of the circle: the short way.
    float a[3] = {0, 0, 3.13f}, b[3] = {0, 0, -3.13f};
    t.start(a, b, 0);
    assert(std::fabs(t.off[2]) < 0.03f);
    // Nose straight up: as its pilot's, at once.
    float up[3] = {1.4f, 0, 0};
    t.start(a, up, 0);
    t.step(up, 1 / 60.f, out);
    assert(out[0] == up[0] && out[1] == up[1] && out[2] == up[2]);
}

// The worst change of its turning between two frames (rad/s) and the most its heading is off (rad).
static void testRide(float bodyGain, float bodyHold) {
    const std::vector<At> d = drive();
    struct Pose {
        int stamp;
        At at;
    };
    std::vector<Pose> poses;
    unsigned seed = 7;
    for (int ms = 0; ms < 12000; ms += 33) {
        seed = seed * 1103515245u + 12345u;
        poses.push_back({ms + static_cast<int>(seed >> 16 & 7) - 4, d[ms]});
    }
    const float dt = 1 / 60.f;
    float yaw = 0, prev = 0, rate = 0, worst = 0, lastShown = 0, off = 0;
    int written = 0, frames = 0;
    Body body;
    Turn turn;
    for (int i = 60; i < 11 * 60; ++i, ++frames) {
        const int now = i * 1000 / 60, at = now - 220;
        Fix f[24];
        size_t n = 0;
        for (const Pose& p : poses)
            if (p.stamp + 130 <= now && std::abs(p.stamp - at) < 200 && n < 24) {
                f[n].dt = (p.stamp - at) / 1000.f;
                f[n].heading = p.at.heading;
                std::memcpy(f[n].pos, p.at.pos, sizeof f[n].pos);
                ++n;
            }
        Out o;
        assert(around(f, n, o));
        assert(std::hypot(o.pos[0] - d[at].pos[0], o.pos[1] - d[at].pos[1]) < 0.12f);  // 4 ms at 25 m/s
        yaw += rate * dt;
        rate *= std::exp(-dt / bodyHold);
        float amount = 0;
        const bool can = push(yaw, prev, o.heading, o.rate, dt, body, amount);
        if (!turn.on && can) {
            rate += bodyGain * amount;
        } else {
            const float shown[3] = {0, 0, yaw}, want[3] = {0, 0, o.heading};
            float out[3];
            if (!turn.on) turn.start(shown, want, std::remainder(yaw - prev, interp::kTwoPi) / dt - o.rate);
            turn.step(want, dt, out);
            yaw = out[2];
            rate = 0;  // a rotation write may stop it
            ++written;
            body.restart();
            if (turn.over(body, o.rate)) turn.on = false;
        }
        const float shownRate = std::remainder(yaw - prev, interp::kTwoPi) / dt;
        if (i > 61) worst = std::max(worst, std::fabs(shownRate - lastShown));
        off = std::max(off, std::fabs(std::remainder(yaw - d[at].heading, interp::kTwoPi)));
        lastShown = shownRate;
        prev = yaw;
    }
    std::printf("body %.1f, %.2f s: its turning changes by at most %.1f deg/s between frames, heading at most %.1f deg off, written %d of %d\n",
                bodyGain, bodyHold, worst * 57.3f, off * 57.3f, written, frames);
    // A step of 2 degrees, as before, is 120 deg/s. The car that answers half as much and loses its turn at once is the
    // one pushes cannot turn: its angles are written through the bend.
    const bool hard = bodyGain < 1 && bodyHold < 0.2f;
    assert(worst * 57.3f < (hard ? 40 : 10));
    assert(off * 57.3f < (hard ? 7 : 2));
    assert(hard == (written > 0));
}

// A car seen from outside, in the present: each pose puts its guessed heading right, by up to 7 degrees here. It gets
// there by pushes, without a step.
static void testNear() {
    const float dt = 1 / 60.f;
    float yaw = 0, prev = 0, rate = 0, worst = 0, last = 0, target = 0;
    Body body;
    for (int i = 0; i < 600; ++i) {
        if (i % 60 == 30) target += (i / 60 % 2 ? 7.0f : -7.0f) / 57.29578f;
        yaw += rate * dt;
        rate *= std::exp(-dt / 0.25f);
        float amount = 0;
        assert(push(yaw, prev, target, 0, dt, body, amount, kSoftNearErr));
        rate += amount;
        const float shown = (yaw - prev) / dt;
        worst = std::max(worst, std::fabs(shown - last));
        last = shown;
        prev = yaw;
        if (i % 60 == 29) assert(std::fabs(target - yaw) < 1.0f / 57.29578f);  // half a second later it is there
    }
    std::printf("a guess put right by 7 deg each second: its turning changes by at most %.1f deg/s between frames\n", worst * 57.3f);
    assert(worst * 57.3f < 12);  // at a step: 420
    float amount = 0;
    assert(!push(0, 0, 7.0f / 57.29578f, 0, dt, body, amount));  // the car we ride in is written sooner
}

int main() {
    testAround();
    testEase();
    testTurn();
    testNear();
    for (float gain : {1.0f, 0.5f, 2.0f})
        for (float hold : {0.25f, 0.1f, 1.0f}) testRide(gain, hold);
    std::puts("smoothride: ok");
}
