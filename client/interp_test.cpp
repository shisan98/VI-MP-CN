// interp_test: interp.h, no game. The basis (ends, tangents, the fallbacks), then a recorded walk and drive
// (testdata/rec-larp1.csv, our own poses at ~16 Hz in Larp 1): every other pose is left out and drawn from its
// neighbours, straight and on the curve, and compared with where it really was. The curve must not be worse.
//   interp_test [testdata/rec-larp1.csv]
#include "interp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}
static bool near3(const float a[3], const float b[3], float eps) {
    for (int k = 0; k < 3; ++k)
        if (std::fabs(a[k] - b[k]) > eps) return false;
    return true;
}

struct Row {
    double t;
    float pos[3], vel[3];
    float heading;
    int flags;
};

static std::vector<Row> load(const char* path) {
    std::vector<Row> rows;
    std::ifstream f(path);
    std::string line;
    std::getline(f, line);
    while (std::getline(f, line)) {
        Row r{};
        std::stringstream ss(line);
        std::string c[10];
        for (auto& x : c) std::getline(ss, x, ',');
        r.t = std::atof(c[0].c_str());
        for (int i = 0; i < 3; ++i) r.pos[i] = static_cast<float>(std::atof(c[1 + i].c_str()));
        for (int i = 0; i < 3; ++i) r.vel[i] = static_cast<float>(std::atof(c[5 + i].c_str()));
        r.heading = static_cast<float>(std::atof(c[4].c_str()));
        r.flags = std::atoi(c[8].c_str());
        rows.push_back(r);
    }
    return rows;
}

// ---- a car drawn in the present against one drawn behind it (vimp.cpp carTime), no game ----
// A drive scripted through a straight, a long bend, hard braking, a sharp turn and a pull away. Its driver sends a pose
// every 50 ms (its velocity and its spin, measured since its pose before); each one comes `lat` ms later plus up to
// `jit` ms. Every 16 ms the receiver works out the point its copy follows, the old way and the new, and how far that is
// from where the car really is at that moment, and how far that point jumps when a pose comes (what the error blend
// eases in). The copy's physics and its pull add their own lag to both; this is the point it follows.
struct SimPose {
    double t;
    float pos[3], vel[3], heading, spin;
};
struct SimCar {
    double t = 0;
    float pos[3] = {0, 0, 0}, heading = 0, speed = 30;
};
static void simStep(SimCar& c, double dt) {
    double t = c.t;
    float w = 0, a = 0;
    if (t >= 2 && t < 5) w = 0.4f;                 // a long bend
    else if (t >= 6 && t < 8) a = -8;              // hard braking, 30 -> 14 m/s
    else if (t >= 8 && t < 10) w = -0.8f;          // a sharp turn the other way
    else if (t >= 10 && t < 12) a = 4;             // pulling away
    c.speed += a * static_cast<float>(dt);
    c.heading += w * static_cast<float>(dt);
    c.pos[0] += -std::sin(c.heading) * c.speed * static_cast<float>(dt);
    c.pos[1] += std::cos(c.heading) * c.speed * static_cast<float>(dt);
    c.t += dt;
}
static void simVel(const SimCar& c, float v[3]) {
    v[0] = -std::sin(c.heading) * c.speed;
    v[1] = std::cos(c.heading) * c.speed;
    v[2] = 0;
}
// The point at time t from the poses known (sorted): on the curve between two, or carried on past the newest
// (turning: carryOn as the new way, straight for at most 250 ms as the old one).
static void simPoint(const std::vector<SimPose>& known, double t, bool present, bool turn, float out[3]) {
    const SimPose& last = known.back();
    if (t >= last.t) {
        float dt = static_cast<float>((t - last.t) / 1000.0), v[3];
        if (present) {
            interp::carryOn(last.pos, last.vel, turn ? last.spin : 0.0f, dt, 0.3f, out, v);
        } else {
            if (dt > 0.25f) dt = 0.25f;
            for (int k = 0; k < 3; ++k) out[k] = last.pos[k] + last.vel[k] * dt;
        }
        return;
    }
    for (size_t i = known.size() - 1; i > 0; --i) {
        const SimPose &a = known[i - 1], &b = known[i];
        if (t >= a.t) {
            float span = static_cast<float>((b.t - a.t) / 1000.0), f = static_cast<float>((t - a.t) / (b.t - a.t)), v[3];
            if (!interp::hermite(a.pos, a.vel, b.pos, b.vel, span, f, out, v))
                for (int k = 0; k < 3; ++k) out[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * f;
            return;
        }
    }
    for (int k = 0; k < 3; ++k) out[k] = known.front().pos[k];
}
struct SimResult {
    double meanOff = 0, worstOff = 0, meanJump = 0, worstJump = 0;
};
// way 0: the old (80 ms past the shown time, at most 60 past the newest pose), 1: the present, straight past the
// newest pose, 2: the present, turning at its spin.
static SimResult simulate(int lat, int jit, int way) {
    std::vector<SimCar> truth;  // every ms
    SimCar c;
    for (int i = 0; i <= 13000; ++i) {
        truth.push_back(c);
        simStep(c, 0.001);
    }
    std::vector<SimPose> sent;
    std::vector<double> arrives;
    unsigned seed = 12345u;
    for (int ms = 0; ms <= 13000; ms += 50) {
        const SimCar& s = truth[ms];
        SimPose p{};
        p.t = ms;
        for (int k = 0; k < 3; ++k) p.pos[k] = s.pos[k];
        simVel(s, p.vel);
        p.heading = s.heading;
        p.spin = ms >= 50 ? (s.heading - truth[ms - 50].heading) / 0.05f : 0.0f;
        sent.push_back(p);
        seed = seed * 1103515245u + 12345u;
        arrives.push_back(ms + lat + static_cast<double>((seed >> 16) % (jit + 1)));
    }
    int delay = lat + jit + 50;  // what the adaptive delay settles at: the poses' lateness and one interval
    if (delay < 70) delay = 70;
    SimResult r;
    int n = 0, jumps = 0;
    float prev[3] = {}, prevVel[3] = {};
    bool have = false;
    size_t knownN = 0;
    for (double now = 1000; now <= 12000; now += 16) {
        size_t before = knownN;
        std::vector<SimPose> known;
        for (size_t i = 0; i < sent.size(); ++i)
            if (arrives[i] <= now) known.push_back(sent[i]);
        std::sort(known.begin(), known.end(), [](const SimPose& a, const SimPose& b) { return a.t < b.t; });
        knownN = known.size();
        double rt = now - delay, t;
        if (way == 0) t = std::max(rt, std::min(rt + 80, known.back().t + 60));
        else t = std::max(rt, std::min(now, known.back().t + 300));
        float pt[3];
        simPoint(known, t, way != 0, way == 2, pt);
        const SimCar& real = truth[static_cast<size_t>(now)];
        double off = std::hypot(pt[0] - real.pos[0], pt[1] - real.pos[1]);
        r.meanOff += off;
        r.worstOff = std::max(r.worstOff, off);
        ++n;
        // The jump: where it is against where its motion since last frame would have put it, on frames a pose came.
        if (have && knownN != before) {
            double j = std::hypot(pt[0] - (prev[0] + prevVel[0] * 0.016f), pt[1] - (prev[1] + prevVel[1] * 0.016f));
            r.meanJump += j;
            r.worstJump = std::max(r.worstJump, j);
            ++jumps;
        }
        // Its motion: from the truth's speed and heading at that time (near enough for the point it follows).
        const SimCar& at = truth[static_cast<size_t>(std::max(0.0, std::min(t, 13000.0)))];
        for (int k = 0; k < 3; ++k) prev[k] = pt[k];
        simVel(at, prevVel);
        have = true;
    }
    r.meanOff /= n;
    r.meanJump /= jumps ? jumps : 1;
    return r;
}

int main(int argc, char** argv) {
    {
        float at[3] = {3.0f, -2.0f, 6.0f}, v[3] = {4.0f, 2.0f, -1.0f};
        float p[3], w[3], next[3], nextV[3];
        interp::pedCarry(at, v, 0.05f, 0.15f, p, w);
        check(std::fabs(p[0] - 3.2f) < 1e-5f && w[0] == 4.0f, "ped carries normally before braking");
        interp::pedCarry(at, v, 0.11f, 0.15f, p, w);
        interp::pedCarry(at, v, 0.1101f, 0.15f, next, nextV);
        check(w[0] < v[0] && std::fabs((next[0] - p[0]) / 0.0001f - w[0]) < 0.01f,
              "ped velocity is the derivative of position while braking");
        interp::pedCarry(at, v, 0.15f, 0.15f, p, w);
        interp::pedCarry(at, v, 0.8f, 0.15f, next, nextV);
        check(near3(p, next, 1e-5f) && w[0] == 0 && w[1] == 0 && w[2] == 0 &&
              nextV[0] == 0 && p[0] < at[0] + v[0] * 0.15f, "ped stops at a bounded point and stays there");
        interp::pedCarry(at, v, 0.1f, 0.0f, p, w);
        check(near3(p, at, 1e-5f) && w[0] == 0, "zero prediction does not move");
        check(interp::playerFlags(0x21, 0x06, 0.99f, 99, 100) == 0x22,
              "the next gait does not also release the current vehicle or start a jump");
        check(interp::playerFlags(0x21, 0x06, 1.0f, 100, 100) == 0x06,
              "discrete changes take place at the second sample");
        check(interp::playerFlags(0x21, 0x06, 0.99f, UINT32_MAX, 1) == 0x22 &&
              interp::playerFlags(0x21, 0x06, 1.0f, 1, 1) == 0x06,
              "discrete timing handles the shared clock wrapping");
    }
    // The ends and a straight, steady move: the curve is the line.
    {
        float p0[3] = {0, 0, 0}, p1[3] = {1, 0, 0}, v[3] = {10, 0, 0}, pos[3], vel[3];
        check(interp::hermite(p0, v, p1, v, 0.1f, 0.0f, pos, vel) && near3(pos, p0, 1e-5f), "f=0 is the first pose");
        check(interp::hermite(p0, v, p1, v, 0.1f, 1.0f, pos, vel) && near3(pos, p1, 1e-5f), "f=1 is the second pose");
        float mid[3] = {0.5f, 0, 0};
        check(interp::hermite(p0, v, p1, v, 0.1f, 0.5f, pos, vel) && near3(pos, mid, 1e-5f) && near3(vel, v, 1e-3f),
              "a steady move: the middle of the line, at its speed");
    }
    // A turn: going east, then north. The curve bulges toward the corner the poses went round.
    {
        float p0[3] = {0, 0, 0}, p1[3] = {1, 1, 0}, v0[3] = {10, 0, 0}, v1[3] = {0, 10, 0}, pos[3], vel[3];
        check(interp::hermite(p0, v0, p1, v1, 0.141f, 0.5f, pos, vel) && pos[0] > 0.5f && pos[1] < 0.5f,
              "a turn: the middle is on the corner's side of the straight line");
    }
    // A velocity that does not fit: the straight way instead.
    {
        float p0[3] = {0, 0, 0}, p1[3] = {1, 0, 0}, v0[3] = {0, 80, 0}, v1[3] = {10, 0, 0}, sec[3] = {10, 0, 0}, m[3];
        interp::tangent(v0, sec, m);
        check(near3(m, sec, 1e-6f), "a spike in the sent velocity: the tangent is the straight way");
        float pos[3], vel[3];
        check(interp::hermite(p0, v0, p1, v1, 0.1f, 0.5f, pos, vel) && std::fabs(pos[1]) < 1e-4f,
              "a spike does not throw the copy sideways");
        float nan[3] = {NAN, 0, 0};
        interp::tangent(nan, sec, m);
        check(near3(m, sec, 1e-6f), "a velocity that is not a number: the straight way");
    }
    // Spans not drawn as a curve.
    {
        float p0[3] = {0, 0, 0}, far[3] = {20, 0, 0}, p1[3] = {1, 0, 0}, v[3] = {1, 0, 0}, pos[3], vel[3];
        check(!interp::hermite(p0, v, far, v, 0.1f, 0.5f, pos, vel), "a teleport: straight");
        check(!interp::hermite(p0, v, p1, v, 1.0f, 0.5f, pos, vel), "a span of 1 s (poses lost): straight");
        check(!interp::hermite(p0, v, p1, v, 0.0f, 0.5f, pos, vel), "a span of 0: straight");
    }

    // Recorded vehicle heading and GET_ENTITY_ROTATION (order 2), in radians.
    {
        auto checkYaw = [](float heading, float pitch, float roll, float z) {
            const float yaw = interp::bikeYaw(heading, pitch, roll);
            check(std::fabs(std::remainder(yaw - z, interp::kTwoPi)) < 1e-5f, "a leaning vehicle keeps its Euler yaw");
        };
        checkYaw(0.630719721f, 0.078047961f, -0.866616726f, 0.882669389f);
        checkYaw(3.85597873f, -0.0387905464f, 0.81760788f, -2.22342587f);
        checkYaw(3.88920403f, 0.00453444477f, -0.404117048f, -2.35107231f);
        checkYaw(5.60012007f, -0.0376819856f, -0.108774848f, -0.688080907f);
        check(interp::bikeYaw(5.0f, 0, 0) == 5.0f, "a level vehicle keeps its heading");
        for (float sign : {-1.0f, 1.0f}) {
            float h = sign * 0.01f;
            float yaw = interp::bikeYaw(h, 0.1f, 0.4f);
            check(std::fabs(interp::bikeYaw(h + interp::kTwoPi, 0.1f, 0.4f) - interp::kTwoPi - yaw) < 1e-5f,
                  "equivalent headings stay one turn apart");
            check(interp::bikeYaw(h, sign * 1.25f, 0.4f) == h && interp::bikeYaw(h, 0.1f, sign * 1.57f) == h,
                  "keep heading near a vertical pitch or roll");
            check(std::fabs(interp::bikeYaw(h, 0.1f, sign * 1.24999f) - h) < 1e-4f,
                  "the yaw correction fades out before the fallback");
        }
    }

    // The same at any tilt: a player's jet in the air (pitch, roll, heading, Z angle as its game gave them, 2026-12-25).
    {
        const float jet[][4] = {{-0.225f, 2.806f, 1.572f, -1.572f}, {0.023f, -2.385f, 1.669f, -1.643f}, {0.653f, 2.053f, 1.448f, -1.492f},
                                {0.278f, 2.606f, 1.767f, -1.742f},  {-0.412f, 1.913f, 1.892f, -1.711f}, {-0.117f, -2.915f, 4.958f, 1.331f},
                                {0.845f, 2.957f, 4.992f, 1.189f},   {-0.01f, -3.029f, 1.965f, -1.962f}, {0.006f, 3.094f, 1.978f, -1.978f}};
        for (const auto& j : jet) {
            const float yaw = interp::yawOf(j[2], j[0], j[1], nullptr);
            check(std::fabs(std::remainder(yaw - j[3], interp::kTwoPi)) < 0.015f, "a jet's Z angle from its heading");
            check(std::fabs(std::remainder(interp::headingOf(j[3], j[0], j[1]) - j[2], interp::kTwoPi)) < 0.01f, "and back");
        }
        check(interp::yawOf(5.0f, 0, 0, nullptr) == 5.0f, "a level vehicle keeps its heading");
        check(std::isfinite(interp::yawOf(1.0f, 0.2f, NAN, nullptr)) && std::isfinite(interp::yawOf(1.0f, 1.5707963f, 1.5707963f, nullptr)),
              "always a number");
        // A jet that turns while it rolls all the way round, its nose 4 degrees off its way, its angles rounded as a
        // snapshot rounds them: how far off its Z angle is, with the heading written as before and now.
        float worst = 0.0f, was = 0.0f;
        for (int i = 0; i < 720; ++i) {
            const float z = 0.7f * i / 40.0f, pitch = 0.3f * std::sin(i / 60.0f), roll = std::remainder(i / 57.29578f * 2.0f, interp::kTwoPi);
            const float way = z + 0.07f, vel[3] = {-120.0f * std::sin(way), 120.0f * std::cos(way), 0.0f};
            const float p = std::round(pitch * 100) / 100, r = std::round(roll * 100) / 100;
            const float h = std::round(interp::headingOf(z, pitch, roll) * 57.29578f / 0.3f) * 0.3f / 57.29578f;
            worst = std::max(worst, std::fabs(std::remainder(interp::yawOf(h, p, r, vel) - z, interp::kTwoPi)));
            was = std::max(was, std::fabs(std::remainder(h - z, interp::kTwoPi)));
        }
        std::printf("  a jet that rolls round as it turns: Z angle at most %.2f rad off (its heading %.2f)\n", worst, was);
        check(worst < 0.16f && was > 3.0f, "a rolling jet's nose stays on its way");
        // Standing on its side, still: there is no way to go by; the heading's own answer.
        const float still[3] = {0, 0, 0};
        check(std::fabs(std::remainder(interp::yawOf(interp::headingOf(1.0f, 0.1f, 1.3f), 0.1f, 1.3f, still) - 1.0f, interp::kTwoPi)) < 1e-3f,
              "a still car on its side keeps its own angle");
    }

    constexpr float deg = 1.0f / 57.29578f;
    check(!interp::carAngleOff(0.0f, 2.0f * deg), "allow exactly two degrees");
    for (float sign : {-1.0f, 1.0f}) {
        check(interp::carAngleOff(0.0f, sign * 6.0f * deg), "a six-degree tilt exceeds the tolerance");
        check(!interp::carAngleOff(sign * -50.4f * deg, sign * 310.0f * deg), "same heading across a turn");
        check(interp::carAngleOff(sign * -47.0f * deg, sign * 310.0f * deg), "three degrees across a turn");
    }

    for (float sign : {-1.0f, 1.0f}) {
        auto lean = [sign](float roll, float prev, float target, uint64_t frame) {
            return sign * interp::bikeLean(sign * roll, sign * prev, sign * target, frame);
        };
        check(lean(.72f, .72f, .8f, 20) == .72f, "leave a settled lean alone");
        check(lean(0, 3.14f, .6f, 30) == 0 && lean(.4f, -.3f, .7f, 20) == .4f, "never undo a recovery");
        check(lean(0, 0, .7f, 0) == 0 && lean(0, 0, .7f, 101) == 0, "ignore lost timing");
        const float eased = sign * interp::bikeLean(sign * .2f, sign * .4f, sign * .8f, 20, .5f);
        check(std::fabs(eased - .435f) < 1e-6f, "a weaker assist does not erase the previous bank");
        const float ahead = sign * interp::bikeLean(sign * .55f, sign * .4f, sign * .8f, 20, .5f);
        check(ahead == .55f, "keep natural motion faster than the reduced step");
        check(sign * interp::bikeLean(sign * .2f, sign * .4f, sign * .8f, 20, 0.f) == .4f &&
              sign * interp::bikeLean(sign * .55f, sign * .4f, sign * .8f, 20, 0.f) == .55f &&
              sign * interp::bikeLean(sign * .5f, sign * .6f, sign * .1f, 20, 0.f) == .5f,
              "at the limit, hold a previous bank only between the local lean and the target");
        check(std::fabs(sign * interp::bikeLean(sign * .2f, sign * .7f, sign * .4f, 20, 0.f) - .308f) < 1e-6f,
              "release a previous bank past the target even when no new step is available");
        const float resumed = sign * interp::bikeLean(sign * .2f, sign * .4f, sign * .8f, 20, .5f,
                                                       interp::bikeTiltRate(sign * 1.f));
        check(std::fabs(resumed - .423f) < 1e-6f, "limit the first lean step after suspension travel");
        const float quick = lean(-.2f, -.2f, .4f, 20);
        const float slow = lean(-.2f, -.2f, .4f, 40);
        check(-.2f < quick && quick < slow && slow < 0, "ease into a reversal at either frame rate");
        // A single step into a bend writes much less bank than the rider sent.
        const float h = interp::kTwoPi / 8;
        const float bank = interp::bikeLean(0, 0, sign * .7f, 16);
        const float pitch = interp::bikePitch(0, sign * .12f, sign, 16);
        const float z = interp::bikeYaw(h, pitch, bank);
        const float heading = std::atan2(std::sin(z) * std::cos(bank) + std::cos(z) * std::sin(pitch) * std::sin(bank),
                                         std::cos(z) * std::cos(pitch));
        check(std::fabs(heading - h) < 1e-5f, "preserve heading through a partial lean and pitch step");
        float estimate = 0;
        auto push = interp::turnImpulse(0, 0, sign * .1f, sign, 60, estimate, true);
        check(push && *push * sign > 0 && std::fabs(*push) <= .17f, "help a bike through a tight turn");
        check(!interp::turnImpulse(0, 0, sign * .15f, sign, 30, estimate, true) &&
              !interp::turnImpulse(0, 0, sign * .1f, sign, 71, estimate, true), "skip a lost turn or long frame");
    }
    check(interp::wakeFraction(4, 30, 25, true) < .23f && interp::wakeFraction(4, 30, 25) == 1,
          "a distant bike can wake without jumping several metres");

    check(std::fabs(interp::wakeFraction(1.0f, 20, 25, true) - 0.625f) < 1e-5f &&
          interp::wakeFraction(0.5f, 20, 25, true) == 1, "only make up what a bike missed");

    check(interp::bikeCompressed(.08f, .12f, interp::kTwoPi - .03f) &&
          !interp::bikeCompressed(.02f, .12f, .03f) && !interp::bikeCompressed(-.2f, .12f, .03f) &&
          !interp::bikeCompressed(.08f, -.27f, .02f) && !interp::bikeCompressed(.08f, .1f, -.08f),
          "give low bikes room to settle but keep correcting large turns or banks");
    // A compressed bike in a long bend. Its own physics takes 2.5 degrees off a bank just written and 4.4 off one it was
    // left with (recorded in the game). The bank shown must settle, not fall and be put back.
    for (float sign : {-1.0f, 1.0f}) {
        const float target = sign * 41.4f * deg;
        float shown = sign * 29.0f * deg, prev = shown, least = 1e9f, most = -1e9f;
        bool held = false;
        for (int i = 0; i < 120; ++i) {
            const bool low = interp::bikeCompressed(.2f, shown - target, .01f);
            const float rate = held ? interp::bikeTiltRate(0) : 0.0035f;
            const float bank = interp::bikeBank(shown, prev, target, 17, 1.f, rate, low);
            const bool write = std::fabs(bank - shown) > 0.015f;
            held = low;
            prev = write ? bank : shown;
            shown = prev - sign * (write ? 2.5f : 4.4f) * deg;
            if (i < 60) continue;
            least = std::min(least, std::fabs(shown));
            most = std::max(most, std::fabs(shown));
        }
        check(most - least < 0.5f * deg && least > 24.0f * deg, "a compressed bike holds its bank through a bend");
        // The rider straightens: the copy is left to come up by itself.
        const float up = interp::bikeBank(sign * .4f, sign * .45f, sign * .2f, 17, 1.f, 0.0035f, true);
        check(sign * up == .4f, "a held bank does not keep a bike down");
    }
    for (int end : {1, 120, 300, 450}) {
        float prev = 1.f;
        bool decreasing = true;
        for (int t = 0; t <= end; ++t) {
            const float w = interp::bikeAssist(t, end, .3f, true);
            decreasing &= w >= 0.f && w <= prev;
            prev = w;
        }
        check(decreasing && prev == 0.f, "the bike assist fades through the prediction window");
    }
    check(interp::bikeAssist(150, 300, .5f, false) == 1.f && interp::bikeAssist(225, 300, .5f, true) == .5f &&
          interp::bikeAssist(299, 300, .5f, true) > 0.f && interp::bikeAssist(300, 450, .5f, true) == 0.f &&
          interp::bikeAssist(-1, 300, .5f, true) == 0.f && interp::bikeAssist(0, 0, .5f, true) == 0.f &&
          interp::bikeAssist(90, 120, .5f, true) == .5f, "respect shorter limits and stop at 300 ms");
    check(interp::bikeAssist(10, 300, 1.2f, false) == 0.f && interp::bikeAssist(10, 300, 1.2f, true) == 1.f &&
          std::fabs(interp::bikeAssist(10, 300, 1.8f, true) - .5f) < 1e-6f &&
          interp::bikeAssist(10, 300, 2.4f, true) == 0.f, "only soften the gap limit on the wheels");
    check(interp::bikeBlend(-.5f, .5f, 1) == .5f && interp::bikeBlend(-.5f, .5f, 0) == -.5f &&
          interp::bikeBlend(-.5f, .5f, .5f) == 0, "return to the local tilt");
    check(interp::bikeExtraRise(5.f, .7f) && !interp::bikeExtraRise(5.f, 4.f) &&
          !interp::bikeExtraRise(1.f, -1.5f) && !interp::bikeExtraRise(2.5f, 1.f),
          "leave a shared climb and a descent alone");
    check(interp::bikeTilt(.2f, 2, 0) == .2f && interp::bikeTilt(.2f, 2, 100) == .2f &&
          interp::bikeTilt(.2f, -4, 20) == .2f, "ignore stale poses and spins");
    for (float sign : {-1.0f, 1.0f}) {
        check(std::fabs(interp::bikeTilt(0, sign, 80) - sign * .02f) < 1e-5f &&
              interp::bikeTilt(0, sign * 3, 50) == sign * .1f &&
              std::fabs(interp::bikeTilt(0, sign * 3, 75) - sign * .05f) < 1e-5f,
              "fade the bounded tilt prediction after 50 ms");
        const float last = interp::bikeTilt(sign * .2f, sign * 2, 99);
        check(std::fabs(last - interp::bikeTilt(sign * .2f, sign * 2, 100)) < .00201f,
              "no tilt step when the prediction expires");
        check(std::fabs(interp::bikePitch(0, sign * .4f, 0, 25) - sign * .04f) < 1e-5f &&
              std::fabs(interp::bikePitch(0, sign * .4f, sign * 3, 25) - sign * .075f) < 1e-5f,
              "ease pitch without losing a fast lift or landing");
    }
    check(interp::bikePitch(.1f, .12f, 1, 25) == .1f && interp::bikePitch(0, .4f, 1, 101) == 0 &&
          std::fabs(interp::bikePitch(0, .04f, 1, 40) - .005f) < 1e-6f &&
          std::fabs(interp::bikePitch(.3f, .2f, 2, 33) - .235f) < 1e-6f,
          "leave suspension travel in both directions even when the frame allows a larger step");
    check(interp::bikeRise(-1, .2f, .2f, 2.4f) == 2.5f && interp::bikeRise(3, .2f, .2f, 1) == 3,
          "follow an actual rise without slowing a faster one");
    check(interp::bikeRise(0, 0, .2f, 1) == 0 && interp::bikeRise(0, .2f, .02f, 1) == 0 &&
          interp::bikeRise(0, .2f, .2f, -1) == 0, "no rise for a flat pitch, a small gap or a descent");
    check(interp::bikeOverspeed(61 * 30, 30) && !interp::bikeOverspeed(35 * 30, 30) &&
          !interp::bikeOverspeed(-61 * 30, 30) && !interp::bikeOverspeed(8 * 4, 4), "ignore ordinary wake speed");

    check(interp::bikeFall(-6, 0, .025f) == -1 && interp::bikeFall(-.3f, 0, .025f) == -.3f,
          "a supported bike stops accumulating gravity");
    check(interp::bikeFall(-2, -.05f, .025f) == -2 && interp::bikeFall(1, .01f, .025f) == 1,
          "leave an actual fall or rise alone");
    check(interp::bikeFall(-2, 0, 0) == -2 && interp::bikeFall(-2, 0, .2f) == -2, "ignore a lost frame");

    // A bend and a straight under braking both need a faster response while the pose is fresh.
    for (float rate : {-0.5f, 0.0f, 0.5f}) {
        auto pull = [rate](float gap, int age, uint64_t frame) {
            return interp::bendPull(2.0f, gap, rate, frame, age, rate == 0.0f);
        };
        check(pull(0.1f, 100, 50) == 8 && pull(0.4f, 100, 25) == 4, "cap the closing speed on small gaps");
        check(pull(0.1f, 200, 25) == 8, "still on when the two players are 200 ms apart");
        check(pull(0.1f, 275, 25) == 5 && pull(0.1f, 300, 25) == 2, "fade the extra pull near the end of the prediction");
        check(pull(0.1f, -1, 25) == 2 && pull(0.1f, 70, 0) == 2 && pull(0.1f, 70, 51) == 2,
              "no extra pull in the past or after a long frame");
        bool bounded = true;
        float last = 0;
        for (int i = 0; i <= 1000; ++i) {
            float gap = i * 0.001f, speed = gap * pull(gap, 55, 25);
            bounded &= speed >= last - 1e-6f && speed <= gap * 2 + 1.20001f;
            last = speed;
        }
        check(bounded && pull(0.8f, 55, 25) == 2, "closing speed rises smoothly into the ordinary pull");
    }
    check(interp::bendPull(2, 0.1f, 0, 25, 50) == 2 && interp::bendPull(2, 0.1f, 3.1f, 25, 50, true) == 2,
          "no extra pull on a steady straight or in a spin-out");

    // A copy already turning at the right rate needs no push, even across a full turn.
    for (float sign : {-1.0f, 1.0f}) {
        float rate = 0.5f * sign, yaw = 0.005f * sign, estimate = rate;
        auto turn = [&](float prev, float error, float spin, uint64_t frame) {
            return interp::turnImpulse(yaw, prev, yaw + error, spin, frame, estimate);
        };
        check(turn(-yaw, interp::kTwoPi, rate, 20) == 0.0f, "follow the short arc across the wrap");
        auto correction = turn(-yaw, sign * 0.02f, rate, 20);
        check(correction && *correction * sign > 0 && std::fabs(*correction) < 0.17f, "ease out a small heading error");
        estimate = 0;
        check(turn(yaw, 0, sign * 2, 55) == sign * 0.17f, "bound a large rate correction");
        estimate = sign * 1.5f;
        correction = turn(yaw - sign * 0.03f, 0, rate, 20);
        check(correction && *correction * sign < 0, "slow a copy that turns too fast");
        check(!turn(yaw, sign * 0.071f, rate, 20) && !turn(yaw, 0, sign * 3.1f, 20) && !turn(yaw, 0, 0, 20),
              "use normal rotation for a large error, a spin-out or a straight");
        check(!turn(yaw, 0, rate, 56) && !turn(yaw, 0, rate, 0) && estimate == 0, "skip a slow frame and reset on lost timing");
        check(!turn(yaw + sign * 0.2f, 0, rate, 20) && estimate == 0, "discard an abrupt local rotation");
    }

    check(interp::farToCarry(4, 0, -60) && interp::farToCarry(15, 15, 0), "a car far below us is carried as one far aside");
    check(!interp::farToCarry(4, 0, -5) && !interp::farToCarry(12, 12, 3), "never one next to us");
    // A copy the game leaves standing, its driver going at `speed`, drawn every `frame` ms: how far behind it gets, and
    // how often it is put back (car_snap, 15 m) in 5 s. As in updateRemoteVehicle.
    auto standing = [](float speed, uint64_t frame, int& snaps) {
        float pose = 0, copy = 0, spot = 0, worst = 0;
        uint64_t spotAt = 0;
        bool carried = false;
        snaps = 0;
        for (uint64_t now = frame; now <= 5000; now += frame) {
            pose += speed * frame / 1000.f;
            const float off = pose - copy;
            worst = std::max(worst, off);
            if (carried) {
                copy = spot = pose;
            } else if (off > 15.f) {
                ++snaps;
                copy = spot = pose;
                spotAt = now;
            } else if (std::fabs(copy - spot) <= 0.02f && now - spotAt >= interp::standsMs(speed)) {
                carried = true;
                copy = spot = pose;
            }
        }
        return worst;
    };
    int snaps = 0;
    for (uint64_t frame : {14, 20, 29, 33, 40, 50})
        for (float speed : {5.f, 30.f, 60.f, 90.f, 120.f, 135.f}) {
            const float worst = standing(speed, frame, snaps);
            check(snaps == 0 && worst < std::max(4.f, speed * 0.1f) + 2.f * speed * frame / 1000.f, "a copy that stands is carried before it is put back");
        }
    check(interp::standsMs(0) == 100 && interp::standsMs(30) == 100 && interp::standsMs(120) == 33 && interp::standsMs(400) == 30,
          "100 ms up to 40 m/s, less above");
    check(interp::wakeFraction(0, 1, 25) == 1 && interp::wakeFraction(0.01f, 1, 25) == 1, "never overshoot a short gap");
    check(interp::wakeFraction(1.025f, 1, 25) == 1 && interp::wakeFraction(0.4f, 1, 101) == 1 &&
          interp::wakeFraction(0.4f, 1, 0) == 1, "ordinary recovery for large gaps or missing timing");
    for (float speed : {0.0f, 1.0f, 5.0f, 30.0f}) {
        bool bounded = true;
        for (int ms = 1; ms <= 100; ++ms) {
            float step = interp::wakeFraction(0.65f, speed, ms) * 0.65f;
            float travel = speed * ms * 0.001f;
            bounded &= step >= std::min(0.65f, travel) - 1e-5f && step <= std::min(0.65f, travel + 0.01f) + 1e-5f;
        }
        check(bounded, "wake by this frame's travel plus at most one centimetre");
    }

    // Angles with their spin (a car's pitch, roll and heading).
    {
        float rate = 0;
        float a = interp::hermiteAngle(0.0f, 1.0f, 0.1f, 1.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f && std::fabs(rate - 1.0f) < 1e-3f, "a steady turn: half way, at its rate");
        a = interp::hermiteAngle(3.1f, 0.832f, -3.1f, 0.832f, 0.1f, 0.5f, &rate);
        check(std::fabs(std::remainder(a - 3.14159265f, interp::kTwoPi)) < 1e-3f && std::fabs(rate - 0.832f) < 1e-2f,
              "a turn across pi: the short way round");
        a = interp::hermiteAngle(0.0f, 0.0f, 0.1f, 2.0f, 0.1f, 0.5f, &rate);
        float end = 0;
        interp::hermiteAngle(0.0f, 0.0f, 0.1f, 2.0f, 0.1f, 1.0f, &end);
        check(a < 0.05f && a > 0.0f && std::fabs(end - 2.0f) < 1e-3f, "a turn that starts: slow at first, at the sent rate at the end");
        a = interp::hermiteAngle(0.0f, 50.0f, 0.1f, 1.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f, "a spike in the sent spin: the straight way");
        a = interp::hermiteAngle(0.0f, NAN, 0.1f, 1.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f, "a spin that is not a number: the straight way");
        a = interp::hermiteAngle(0.0f, 20.0f, 2.0f, 20.0f, 0.1f, 0.5f, &rate);
        check(std::fabs(a - 1.0f) < 1e-5f, "an angle put 2 rad away: straight");
        a = interp::hermiteAngle(0.0f, 1.0f, 0.1f, 1.0f, 1.0f, 0.5f, &rate);
        check(std::fabs(a - 0.05f) < 1e-5f, "a span of 1 s: straight");
        check(std::fabs(interp::runOn(0.5f, 1.0f, 0.25f) - 0.75f) < 1e-6f && interp::runOn(0.5f, NAN, 0.25f) == 0.5f &&
                  interp::runOn(0.5f, 1.0f, 0.0f) == 0.5f,
              "past the newest pose: on at its rate");
        float rates[3] = {1, 0, 2}, none[3] = {0, 0, 0}, w[3];
        interp::angularVelocity(0.0f, rates, none, 4.0f, 2.0f, true, w);
        float e0[3] = {1, 0, 2};
        check(near3(w, e0, 1e-5f), "heading north: pitch about x, heading about z");
        interp::angularVelocity(1.5707963f, rates, none, 4.0f, 2.0f, true, w);
        float e1[3] = {0, 1, 2};
        check(near3(w, e1, 1e-5f), "heading west: the car's right is world y, pitch turns about it");
        interp::angularVelocity(1.5707963f, rates, none, 4.0f, 2.0f, false, w);
        check(near3(w, e0, 1e-5f), "local: the rates as they are");
        float off[3] = {0, 0.1f, 10.0f};
        interp::angularVelocity(0.0f, none, off, 4.0f, 2.0f, true, w);
        float e2[3] = {0, 0.4f, 2.0f};
        check(near3(w, e2, 1e-5f), "the pull toward the pose's angles, held within its most");
    }
    // A car past its newest pose: turning at its spin, then braking to a stop.
    {
        float p0[3] = {0, 0, 0}, v[3] = {0, 30, 0}, pos[3], vel[3];
        interp::turnOn(p0, v, 0.0f, 0.2f, pos, vel);
        float e0[3] = {0, 6, 0};
        check(near3(pos, e0, 1e-4f) && near3(vel, v, 1e-4f), "no spin: straight on");
        // One radian left (counter-clockwise) at 30 m/s: on the arc of radius 30 m about (-30, 0).
        interp::turnOn(p0, v, 1.0f, 1.0f, pos, vel);
        float e1[3] = {-30.0f * (1.0f - std::cos(1.0f)), 30.0f * std::sin(1.0f), 0},
              ev1[3] = {-30.0f * std::sin(1.0f), 30.0f * std::cos(1.0f), 0};
        check(near3(pos, e1, 1e-3f) && near3(vel, ev1, 1e-3f), "a radian left: on the arc, turned a radian");
        interp::turnOn(p0, v, NAN, 0.2f, pos, vel);
        check(near3(pos, e0, 1e-4f), "a spin that is not a number: straight");
        interp::turnOn(p0, v, 5.0f, 0.2f, pos, vel);
        check(near3(pos, e0, 1e-4f), "a spin past 3 rad/s (a spin-out): straight");
        interp::turnOn(p0, v, 2.0f, 2.0f, pos, vel);
        float speed = std::hypot(vel[0], vel[1]), turned = std::atan2(-vel[0], vel[1]);
        check(std::fabs(speed - 30.0f) < 1e-3f && std::fabs(turned - interp::kMaxTurn) < 1e-3f,
              "turned no further than kMaxTurn, at its speed");
        float b = interp::carryOn(p0, v, 0.0f, 0.2f, 0.3f, pos, vel);
        check(b == 0.0f && near3(pos, e0, 1e-4f), "within the horizon: carried on, not braking");
        b = interp::carryOn(p0, v, 0.0f, 0.55f, 0.3f, pos, vel);
        // 0.3 s at 30 m/s, then 0.25 s of a 0.5 s stop: 30 * (0.25 - 0.0625) = 5.625 m more, at 15 m/s.
        check(std::fabs(b - 0.5f) < 1e-4f && std::fabs(pos[1] - 14.625f) < 1e-3f && std::fabs(vel[1] - 15.0f) < 1e-3f,
              "past the horizon: braking (half way, at half its speed)");
        interp::carryOn(p0, v, 0.0f, 5.0f, 0.3f, pos, vel);
        check(std::fabs(pos[1] - 16.5f) < 1e-3f && std::fabs(vel[1]) < 1e-6f, "long past it: stopped 7.5 m on, not running on");
    }
    // A driver speeding up or braking: the car is carried on the same way.
    {
        const float o[3] = {0, 0, 0}, v20[3] = {0, 20, 0}, v19[3] = {0, 19.2f, 0}, v0[3] = {0, 0, 0}, left[3] = {-20, 0, 0};
        check(std::fabs(interp::forwardAccel(v20, v19, 0.1f) + 8.0f) < 1e-3f, "braking at 8 m/s2");
        check(interp::forwardAccel(v20, left, 0.1f) == 0.0f, "a bend at a steady speed is no acceleration");
        check(interp::forwardAccel(v20, v0, 0.1f) == -interp::kMaxBraking, "a crash: no more than a car can brake");
        check(interp::forwardAccel(v19, v20, 0.03f) == 0.0f && interp::forwardAccel(v19, v20, 0.5f) == 0.0f,
              "poses too close or too far apart tell nothing");
        float pos[3], vel[3];
        interp::carryOn(o, v20, 0.0f, 0.2f, 0.3f, pos, vel, -8.0f);
        // 20 m/s for 0.2 s less 8 m/s2 fading over 0.4 s: 4 - 0.1333 m, 20 - 1.2 m/s.
        check(std::fabs(pos[1] - 3.8667f) < 1e-3f && std::fabs(vel[1] - 18.8f) < 1e-3f, "braking goes on for a moment, fading");
        const float slow[3] = {0, 1, 0};
        interp::carryOn(o, slow, 0.0f, 0.3f, 0.3f, pos, vel, -10.0f);
        check(vel[1] == 0.0f && pos[1] >= 0.0f && pos[1] < 0.06f, "a car that brakes to a stop does not go back");
        bool forward = true;
        for (float s : {0.6f, 2.0f, 8.0f, 30.0f})
            for (float a : {-10.0f, -3.0f, 8.0f})
                for (int ms = 0; ms <= 300; ms += 10) {
                    const float v[3] = {0, s, 0};
                    float before = pos[1];
                    interp::carryOn(o, v, 0.0f, ms / 1000.0f, 0.3f, pos, vel, a);
                    forward = forward && vel[1] >= 0.0f && (ms == 0 || pos[1] >= before - 1e-5f);
                }
        check(forward, "never backwards, at any speed");
    }
    // A car drawn in the present against behind it, on a scripted drive (simulate).
    {
        std::printf("a scripted drive, the point a remote car follows against where it really is (m):\n");
        std::printf("  %-22s %-22s %-22s %-22s\n", "line", "old (80 / 60 ms)", "present, straight", "present, turning");
        const int lines[3][2] = {{20, 10}, {60, 30}, {120, 60}};
        const char* names[3] = {"LAN (20 + 10 ms)", "near (60 + 30 ms)", "internet (120 + 60 ms)"};
        bool better = true, turnBetter = true, jumpsOk = true;
        for (int l = 0; l < 3; ++l) {
            SimResult o = simulate(lines[l][0], lines[l][1], 0), s = simulate(lines[l][0], lines[l][1], 1),
                      tr = simulate(lines[l][0], lines[l][1], 2);
            std::printf("  %-22s off %.2f (worst %.2f)  off %.2f (worst %.2f)  off %.2f (worst %.2f)\n", names[l], o.meanOff,
                        o.worstOff, s.meanOff, s.worstOff, tr.meanOff, tr.worstOff);
            std::printf("  %-22s jump %.2f (worst %.2f) jump %.2f (worst %.2f) jump %.2f (worst %.2f)\n", "", o.meanJump,
                        o.worstJump, s.meanJump, s.worstJump, tr.meanJump, tr.worstJump);
            better = better && tr.meanOff < o.meanOff * 0.5;
            // Its worst is where a turn ends (the spin sent still turns it for a pose): about the straight way's.
            turnBetter = turnBetter && tr.meanOff <= s.meanOff && tr.worstOff <= s.worstOff * 1.1 + 0.01;
            jumpsOk = jumpsOk && tr.worstJump < 15.0;  // under car_snap: eased in, never put back
        }
        check(better, "drawn in the present, a car is less than half as far from where it really is, on every line");
        check(turnBetter, "turning at its spin past the newest pose is nearer than straight on average, its worst no worse");
        check(jumpsOk, "the steps a new pose makes stay under car_snap (eased in, not put back at once)");
    }

    // steady: a car at 45 m/s whose poses are stamped a few ms off the way it went (a frame is not the game's step), its
    // velocity one frame's way over one frame's time. Where it is drawn 160 ms on must not step at each pose.
    {
        struct Drive { float speed, turn; const char* name; };
        for (const Drive& d : {Drive{45, 0, "a straight"}, Drive{20, 0.5f, "a bend"}}) {
            std::vector<double> stamps;
            std::vector<interp::Fix> way;
            unsigned seed = 7u;
            auto place = [&](double t, float out[3]) {
                const float v[3] = {0, d.speed, 0}, o[3] = {};
                float ov[3];
                interp::turnOn(o, v, d.turn, static_cast<float>(t), out, ov);
            };
            for (int i = 0; i < 80; ++i) {
                seed = seed * 1103515245u + 12345u;
                const double t = i * 0.033, off = (static_cast<int>((seed >> 16) % 13) - 6) / 1000.0;
                interp::Fix f;
                place(t, f.pos);
                f.heading = d.turn * static_cast<float>(t);
                stamps.push_back(t + off);
                if (i) for (int k = 0; k < 3; ++k) f.vel[k] = (f.pos[k] - way.back().pos[k]) / static_cast<float>(stamps[i] - stamps[i - 1]);
                way.push_back(f);
            }
            double was = 0, now = 0, off = 0;
            float before[2][3] = {};
            int n = 0;
            for (int i = 12; i + 1 < 80; ++i) {
                float at[2][3];
                for (int next = 0; next < 2; ++next) {
                    interp::Fix last[8];
                    for (int k = 0; k < 8; ++k) {
                        last[k] = way[i + next - k];
                        last[k].ago = static_cast<float>(stamps[i + next] - stamps[i + next - k]);
                    }
                    const float ms = static_cast<float>(stamps[i + 1] + 0.16 - stamps[i + next]);
                    float p[3], v[3], w = d.turn, ov[3];
                    interp::turnOn(last[0].pos, last[0].vel, d.turn, ms, before[next], ov);
                    check(interp::steady(last, 8, p, v, w), "a steady drive is measured");
                    interp::turnOn(p, v, w, ms, at[next], ov);
                }
                float real[3];
                place(stamps[i + 1] + 0.16, real);
                was += std::hypot(before[1][0] - before[0][0], before[1][1] - before[0][1]);
                now += std::hypot(at[1][0] - at[0][0], at[1][1] - at[0][1]);
                off += std::hypot(at[1][0] - real[0], at[1][1] - real[1]);
                ++n;
            }
            std::printf("%s at %.0f m/s: a new pose moves the car %.2f m on average, %.2f from its newest pose alone; %.2f m off\n", d.name,
                        d.speed, now / n, was / n, off / n);
            check(now < 0.35 * was, "a car's place no longer steps at each pose");
            check(off / n < 0.4, "and is where the car is");
        }
        interp::Fix f[6];
        for (int i = 0; i < 6; ++i) {
            f[i].ago = 0.033f * i;
            f[i].pos[1] = -30.0f * f[i].ago;
            f[i].vel[1] = 30.0f;
        }
        float p[3], v[3], w = 0;
        check(!interp::steady(f, 2, p, v, w), "two poses are too few");
        const float jet[3] = {0, 190, 0}, still[3] = {}, there[3] = {0, 19, 0}, here[3] = {};
        check(interp::hermite(here, jet, there, jet, 0.1f, 0.5f, p, v) && std::fabs(p[1] - 9.5f) < 0.1f, "a jet's 19 m between two poses is its way");
        check(!interp::hermite(here, still, there, jet, 0.1f, 0.5f, p, v), "19 m from a standstill is a teleport");
        f[0].vel[1] = f[1].vel[1] = 0.5f;
        check(!interp::steady(f, 6, p, v, w), "a car that hit a wall is not carried on through it");
        f[0].vel[1] = f[1].vel[1] = 30.0f;
        for (int i = 3; i < 6; ++i) f[i].pos[0] = 500.0f;
        check(interp::steady(f, 6, p, v, w) && std::fabs(v[0]) < 0.01f && std::fabs(v[1] - 30.0f) < 0.1f, "poses from before it was put elsewhere are left out");
        for (int i = 0; i < 6; ++i) f[i].pos[0] = 0, f[i].heading = 2.5f * -f[i].ago;
        check(interp::steady(f, 6, p, v, w) && w <= interp::kGrip / 30.0f + 0.01f, "a slide is not taken for a bend");
    }

    // The recording: every other pose drawn from its neighbours.
    const char* path = argc > 1 ? argv[1] : "testdata/rec-larp1.csv";
    std::vector<Row> rows = load(path);
    if (rows.size() < 100) {
        std::printf("FAIL %s: %zu rows\n", path, rows.size());
        return 1;
    }
    double linSum = 0, herSum = 0, linMax = 0, herMax = 0;
    int n = 0, curved = 0;
    for (size_t i = 1; i + 1 < rows.size(); i += 2) {
        const Row &a = rows[i - 1], &m = rows[i], &b = rows[i + 1];
        float span = static_cast<float>((b.t - a.t) / 1000.0);
        if (!(span > 0)) continue;
        float f = static_cast<float>((m.t - a.t) / (b.t - a.t));
        float lin[3], her[3], vel[3];
        for (int k = 0; k < 3; ++k) lin[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * f;
        bool c = interp::hermite(a.pos, a.vel, b.pos, b.vel, span, f, her, vel);
        if (!c)
            for (int k = 0; k < 3; ++k) her[k] = lin[k];
        curved += c;
        auto err = [&](const float p[3]) {
            float d = 0;
            for (int k = 0; k < 3; ++k) d += (p[k] - m.pos[k]) * (p[k] - m.pos[k]);
            return std::sqrt(d);
        };
        double el = err(lin), eh = err(her);
        linSum += el, herSum += eh;
        linMax = el > linMax ? el : linMax;
        herMax = eh > herMax ? eh : herMax;
        ++n;
    }
    std::printf("recording %s: %d poses drawn from their neighbours (%d on the curve)\n", path, n, curved);
    std::printf("  straight: mean %.3f m, worst %.3f m\n", linSum / n, linMax);
    std::printf("  hermite:  mean %.3f m, worst %.3f m\n", herSum / n, herMax);
    check(n > 500 && curved > n / 2, "most spans of the recording are drawn as a curve");
    check(herSum <= linSum, "the curve is nearer to where the player was than the straight line, on average");
    check(herMax <= linMax * 1.25 + 0.05, "the curve's worst is not much worse than the line's");

    // The car's heading in the recording (driving, flags F_VEHICLE): each spin as its sender measures it (since its
    // pose before, rad/s). Every other heading drawn from its neighbours, and each one guessed 1 pose ahead from the
    // one before (past the newest: a car drawn in the present): with the spin against without.
    {
        auto spinAt = [&](size_t i) {
            double dt = (rows[i].t - rows[i - 1].t) / 1000.0;
            return dt > 0 ? static_cast<float>(std::remainder(rows[i].heading - rows[i - 1].heading, interp::kTwoPi) / dt) : 0.0f;
        };
        auto car = [&](size_t i) { return (rows[i].flags & 32) != 0; };
        double linH = 0, herH = 0, holdH = 0, runH = 0;
        int nh = 0, ne = 0;
        for (size_t i = 2; i + 1 < rows.size(); i += 2) {
            const Row &a = rows[i - 1], &m = rows[i], &b = rows[i + 1];
            if (!car(i - 2) || !car(i - 1) || !car(i) || !car(i + 1)) continue;
            float span = static_cast<float>((b.t - a.t) / 1000.0), f = static_cast<float>((m.t - a.t) / (b.t - a.t));
            float d = std::remainder(b.heading - a.heading, interp::kTwoPi);
            float lin = a.heading + d * f;
            // b's spin is measured from the pose left out (its sender had it); a's from the one before a.
            float her = interp::hermiteAngle(a.heading, spinAt(i - 1), b.heading, spinAt(i + 1), span, f, nullptr);
            linH += std::fabs(std::remainder(lin - m.heading, interp::kTwoPi));
            herH += std::fabs(std::remainder(her - m.heading, interp::kTwoPi));
            ++nh;
        }
        for (size_t i = 2; i + 1 < rows.size(); ++i) {
            if (!car(i - 1) || !car(i) || !car(i + 1)) continue;
            float dt = static_cast<float>((rows[i + 1].t - rows[i].t) / 1000.0);
            holdH += std::fabs(std::remainder(rows[i].heading - rows[i + 1].heading, interp::kTwoPi));
            runH += std::fabs(std::remainder(interp::runOn(rows[i].heading, spinAt(i), dt) - rows[i + 1].heading, interp::kTwoPi));
            ++ne;
        }
        std::printf("  heading between poses (%d driving): straight %.4f rad, with spin %.4f rad\n", nh, linH / (nh ? nh : 1),
                    herH / (nh ? nh : 1));
        std::printf("  heading 1 pose ahead (%d): held %.4f rad, run on at its spin %.4f rad\n", ne, holdH / (ne ? ne : 1),
                    runH / (ne ? ne : 1));
        check(nh >= 30 && ne >= 60, "the recording has a drive (65 poses at the wheel)");
        check(herH <= linH * 1.05, "between poses, the heading with its spin is not worse than the straight line");
        check(runH < holdH, "past the newest pose, running on at its spin is nearer than holding the heading");
    }
    std::printf("%s\n", g_fail ? "SOME CHECKS FAILED" : "all checks passed");
    return g_fail ? 1 : 0;
}
