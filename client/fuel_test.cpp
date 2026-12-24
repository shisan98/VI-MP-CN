// fuel_test: the petrol in a shared vehicle (fuel.h), no game.
#include <cstdio>

#include "fuel.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

using namespace fuel;

// A game: one vehicle whose tank burns, looked at once a second.
struct Game {
    Tank t;
    uint64_t veh = 1;
    float full = 1.0f;
    bool takes = true;
    int said = 0, filled = 0;
    // Returns true when it says something.
    bool second(bool ours, uint64_t now) {
        const Do d = t.step(veh, ours, full, now);
        if (d == Do::Fill) {
            ++filled;
            if (takes) full = unpack(t.said);
        }
        said += d == Do::Say;
        return d == Do::Say;
    }
};

int main() {
    uint16_t v = 9;
    CHECK((write(pack(0.0f)) == std::vector<uint8_t>{0, 0}));  // as proto's fuel()
    CHECK((write(pack(0.25f)) == std::vector<uint8_t>{0, 0x40}));
    CHECK((write(pack(2.0f)) == std::vector<uint8_t>{0xFF, 0xFF}));
    CHECK(read({0xFF, 0xFF}, v) && v == 65535 && !read({1}, v));
    CHECK(pack(NAN) == 0 && pack(-1.0f) == 0);

    // A burns 0.2 % a second for five minutes; B has the copy, whose own engine burns too.
    Game a, b;
    a.full = 0.8f;
    CHECK(!b.second(false, 1000) && b.full == 1.0f);  // nothing said yet: its own business
    float apart = 0.0f;
    uint64_t now = 1000;
    for (int s = 0; s < 300; ++s, now += 1000) {
        a.full -= 0.002f;
        b.full -= 0.001f;
        if (a.second(true, now)) b.t.heard(a.t.said, now);
        b.second(false, now);
        b.second(false, now);  // written on one look, seen on the next
        if (std::fabs(a.full - b.full) > apart) apart = std::fabs(a.full - b.full);
    }
    CHECK(a.said >= 40 && a.said <= 75);  // one a hundredth, not one a second
    CHECK(apart <= kSayStep + 2 * kSame);
    CHECK(a.filled == 0 && b.said == 0);

    // B takes the wheel: it starts with what was left, and says so only as it burns on.
    const float left = b.full;
    CHECK(!b.second(true, now) && std::fabs(b.full - left) < 0.0001f);
    b.full -= 0.02f;
    CHECK(b.second(true, now + 1000));
    a.t.heard(b.t.said, now + 1000);
    CHECK(!a.second(false, now + 1000) && std::fabs(a.full - b.full) < 0.0001f && a.filled == 1);

    // Handed over before its copy had been filled (it came into range a moment ago): filled first, never said as it was.
    Game c;
    c.t.heard(pack(0.3f), 5000);
    CHECK(!c.second(true, 5000) && c.filled == 1 && std::fabs(c.full - 0.3f) < 0.0001f);
    CHECK(!c.second(true, 6000) && c.said == 0);
    // A script fills it up at a pump: said at the next look, and left so.
    c.full = 1.0f;
    CHECK(c.second(true, 7000) && c.t.said == 65535 && !c.second(true, 8000) && c.full == 1.0f);
    // The last owner's word that was still on its way comes after: that is what the others have, so it is taken.
    c.t.heard(pack(0.29f), 8500);
    CHECK(!c.second(true, 9000) && std::fabs(c.full - 0.29f) < 0.0001f);

    // Slow burning is said too, just not often.
    Game d;
    d.full = 0.5f;
    CHECK(d.second(true, 0));
    int n = 0;
    for (uint64_t t = 1000; t <= 60000; t += 1000) {
        d.full -= 0.0003f;
        n += d.second(true, t);
    }
    CHECK(n >= 5 && n <= 6);
    // Run dry: said at once, however little was left, and a copy with a drop in it is emptied.
    d.full = 0.0005f;
    CHECK(d.second(true, 61000));
    d.full = 0.0f;
    CHECK(d.second(true, 62000) && d.t.said == 0 && !d.second(true, 90000));
    Game e;
    e.full = 0.001f;
    e.t.heard(0, 0);
    CHECK(!e.second(false, 0) && e.full == 0.0f);

    // A copy made again (out of range and back, the same number) is filled again.
    e.t.heard(pack(0.6f), 1000);
    CHECK(!e.second(false, 1000) && !e.second(false, 2000) && e.filled == 2);
    e.veh = 2, e.full = 1.0f;
    CHECK(!e.second(false, 3000) && e.filled == 3 && std::fabs(e.full - 0.6f) < 0.0001f);

    // A tank that does not take it is not written for ever; its owner goes on with what it has.
    Game f;
    f.takes = false;
    f.t.heard(pack(0.2f), 0);
    for (uint64_t t = 0; t < 60000; t += 1000) f.second(false, t);
    CHECK(f.filled == kTries && f.said == 0);
    CHECK(f.second(true, 61000) && f.t.said == 65535);

    std::printf("fuel_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
