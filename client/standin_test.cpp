// standin_test: what is said of our player while our game stands still (standin.h), no game.
#include <cstdio>
#include <vector>

#include "standin.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(c)) {                                                    \
            ++g_failed;                                                \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); \
        }                                                              \
    } while (0)

using namespace standin;

struct Said {
    uint16_t net;
    Kept k;
};

static std::vector<Said> at(Keeper& s, uint64_t now) {
    std::vector<Said> out;
    s.step(now, [&](uint16_t net, const Kept& k) { out.push_back({net, k}); });
    return out;
}

static Kept walking(uint64_t now, uint32_t t) {
    Kept k;
    k.pose.pos[0] = 12;
    k.pose.heading = 1.5f;
    k.pose.vel[1] = 5;
    k.pose.flags = 0x20 | 2;
    k.t = t;
    k.sentAt = now;
    return k;
}

int main() {
    Keeper s;
    CHECK(at(s, 5000).empty());  // before the first pass

    s.pass(10000, 7);
    s.sent(7, walking(10000, 500));
    Kept car = walking(10000, 500);
    car.hasEpoch = true;
    car.epoch = 9;
    car.pose.hasSpin = true;
    car.pose.spin[2] = 1;
    s.sent(40, car);
    CHECK(at(s, 11000).empty());  // a short stall: nothing

    // It stands: both are said where they were, still, at the moment they are said.
    std::vector<Said> v = at(s, 12000);
    CHECK(v.size() == 2);
    if (v.size() == 2) {
        CHECK(v[0].net == 7 && v[0].k.t == 2500 && v[0].k.pose.pos[0] == 12 && v[0].k.pose.heading == 1.5f);
        CHECK(v[0].k.pose.vel[1] == 0 && v[0].k.pose.flags == 0x20);
        CHECK(v[1].net == 40 && v[1].k.hasEpoch && v[1].k.epoch == 9 && v[1].k.pose.spin[2] == 0);
    }
    v = at(s, 13000);
    CHECK(v.size() == 2 && v[0].k.t == 3500);  // later each time, or the others would drop it

    // The pass runs again: the stop is told once, and nothing more is said.
    Stood st = s.pass(13500, 7);
    CHECK(st.ms == 3500 && st.sent == 4);
    CHECK(at(s, 13600).empty());
    CHECK(s.pass(13600, 7).sent == 0);

    // The pass runs but had stopped sending our pose: a stop now says nothing.
    s.pass(15000, 7);
    CHECK(at(s, 20000).empty());

    // Out of the server, or in as someone else: what was kept is of before.
    s.sent(7, walking(15000, 900));
    s.clear();
    CHECK(at(s, 20000).empty());
    s.sent(7, walking(15000, 900));
    s.pass(15100, 8);
    CHECK(at(s, 20000).empty());
    s.sent(8, walking(15100, 900));
    s.pass(15200, -1);
    CHECK(at(s, 20000).empty());

    // The people and the traffic we share are sent less often: one sent 2 s before the stop is still said.
    s.pass(40000, 7);
    Kept person = walking(38000, 700);
    s.sent(50, person);
    person.fresh = kCrowdFreshMs;
    s.sent(51, person);
    v = at(s, 42000);
    CHECK(v.size() == 1 && v[0].net == 51 && v[0].k.t == 4700 && v[0].k.pose.flags == 0x20);
    // And those long gone do not pile up.
    s.pass(50000, 7);
    for (uint16_t n = 0; n < 300; ++n) s.sent(static_cast<uint16_t>(1000 + n), walking(50000 + 20 * n, 1));
    s.pass(56000, 7);
    CHECK(at(s, 58000).size() <= kPruneAt);
    s.clear();

    // The shared clock wraps.
    s.pass(60000, 7);
    s.sent(7, walking(60000, 0xFFFFFF00u));
    v = at(s, 62000);
    CHECK(v.size() == 1 && v[0].k.t == 0xFFFFFF00u + 2000u);

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
