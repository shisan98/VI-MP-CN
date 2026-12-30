// effects_test: the particle effects a resource starts for everyone (effects.h), no game.
#include <cstdio>
#include <limits>

#include "effects.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

using namespace effects;

static Effect some(uint32_t name, uint16_t on = 0) {
    Effect e;
    e.asset = 7, e.name = name, e.on = on, e.bone = on ? 12 : -1;
    e.at[0] = 1, e.at[1] = -2, e.at[2] = 3, e.turn[2] = 1.5f, e.scale = 2, e.axes = 5;
    return e;
}

// A game that takes 200 ms to load the asset.
struct Game {
    Copy c;
    In in;
    uint64_t now = 0, loadedAt = 200;
    int asks = 0, starts = 0, stops = 0, next = 0;
    bool takes = true;
    Game() { c.want = {1, some(9, 4)}, in.here = in.same = true; }
    void run(uint64_t ms) {
        for (const uint64_t to = now + ms; now < to; now += kLookMs) {
            in.loaded = asks && now >= loadedAt;
            const Do what = c.step(in, now);
            if (what == Do::Ask) ++asks;
            if (what == Do::Stop) ++stops, c.handle = 0;
            if (what == Do::Start) {
                ++starts;
                c.started(takes ? ++next : 0, now);
                in.alive = takes, in.same = true;
            }
        }
    }
};

int main() {
    // The wire: what goes in comes out, and nonsense does not.
    std::vector<uint8_t> d;
    write(d, some(9, 4));
    Effect e;
    CHECK(d.size() == kSize && read(d.data(), d.size(), e) && e == some(9, 4));
    CHECK(!read(d.data(), d.size() - 1, e));
    const auto refused = [](auto change) {
        Effect bad = some(9);
        change(bad);
        std::vector<uint8_t> b;
        write(b, bad);
        Effect out;
        return !read(b.data(), b.size(), out);
    };
    CHECK(refused([](Effect& x) { x.at[1] = std::numeric_limits<float>::quiet_NaN(); }));
    CHECK(refused([](Effect& x) { x.turn[0] = std::numeric_limits<float>::infinity(); }));
    CHECK(refused([](Effect& x) { x.scale = 0; }) && refused([](Effect& x) { x.scale = kMaxScale * 2; }));
    CHECK(refused([](Effect& x) { x.asset = 0; }) && refused([](Effect& x) { x.name = 0; }) && refused([](Effect& x) { x.bone = -2; }));
    CHECK(!refused([](Effect& x) { x.at[0] = 5000; }) && refused([](Effect& x) { x.at[0] = 5000, x.on = 3; }));  // an offset is short
    std::vector<Looped> all;
    for (uint8_t i = 0; i < 12; ++i) all.push_back({i, some(100u + i)});
    CHECK(readAll(writeAll(all)).size() == kMax && readAll(writeAll(all))[3] == all[3] && readAll({}).empty());
    d = writeAll({all[0], all[1]});
    d[1] = d[2] = d[3] = d[4] = 0;  // no asset in the first
    CHECK(readAll(d).size() == 1 && readAll(d)[0] == all[1]);

    // One starts once its asset is here and is left alone.
    Game g;
    g.run(10000);
    CHECK(g.asks == 1 && g.starts == 1 && g.stops == 0);
    // Its entity is another one now, or gone: ended, and started again when there is one.
    g.in.same = false;
    g.run(1000);
    CHECK(g.stops == 1 && g.starts == 2);
    g.in.here = false;
    g.run(3000);
    CHECK(g.stops == 2 && g.starts == 2);
    g.in.here = true;
    g.run(1000);
    CHECK(g.starts == 3);
    // The game dropped it after a while: again. One it drops at once, or never starts: three times, no more.
    g.run(6000);
    g.in.alive = false;
    g.run(2000);
    CHECK(g.starts == 4 && g.in.alive);
    Game h;
    h.takes = false;
    h.run(20000);
    CHECK(h.asks == 1 && h.starts == kTries);
    // An asset this game does not have: asked for once.
    Game m;
    m.loadedAt = ~0ull;
    m.run(20000);
    CHECK(m.asks == 1 && m.starts == 0);

    // What a player says next: the same ones go on, with their handles; the others end.
    std::vector<Copy> have;
    CHECK(heard(have, {all[0], all[1]}).empty() && have.size() == 2);
    have[0].handle = 5, have[1].handle = 6;
    CHECK(heard(have, {all[2], all[1]}) == std::vector<int>{5} && have.size() == 2 && have[0].handle == 0 && have[1].handle == 6);
    Looped again = all[1];
    again.number = 77;  // the same effect started again
    CHECK(heard(have, {again}) == std::vector<int>{6} && have.size() == 1);
    CHECK(heard(have, {}).empty() && have.empty());

    // Those that play once: a burst, then a rate.
    Allowance a;
    int took = 0;
    for (uint64_t t = 1000; t < 11000; t += 10) took += a.take(t);
    CHECK(took >= 230 && took <= 241);

    std::printf("effects_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
