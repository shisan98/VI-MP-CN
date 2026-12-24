// emote_test: an animation a resource plays on its player (emote.h), no game.
#include <cstdio>

#include "emote.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

using namespace emote;

// A copy in a game that takes 200 ms to load a dictionary and plays a clip for as long as it is told.
struct Game {
    Theirs t;
    In in;
    uint64_t now = 0, loadedAt = 0, endsAt = 0;
    uint32_t clockOff = 1000;  // the server's clock less ours
    int asks = 0, plays = 0, stops = 0, overs = 0, gaveUp = 0, lastMs = 0;
    Game() { in.ped = 1, in.mayStart = in.mayGoOn = in.exists = true; }
    void run(uint64_t ms) {
        for (const uint64_t to = now + ms; now < to; now += 20) {
            in.server = static_cast<uint32_t>(now) + clockOff;
            in.loaded = loadedAt && now >= loadedAt;
            in.plays = endsAt > now;
            switch (t.step(in, now)) {
            case Do::Ask: ++asks; if (!loadedAt) loadedAt = now + 200; break;
            case Do::Play: ++plays; lastMs = t.left; endsAt = t.left < 0 ? ~0ull : now + t.left; break;
            case Do::Stop: ++stops; endsAt = 0; break;
            case Do::Over: ++overs; break;
            case Do::GiveUp: ++gaveUp; break;
            default: break;
            }
        }
    }
};

int main() {
    const Clip c{0x01020304, 5, 6, 0x0100};
    CHECK((write(c) == std::vector<uint8_t>{4, 3, 2, 1, 5, 0, 0, 0, 6, 0, 0, 0, 0, 1, 0, 0}));  // as proto's emote()
    Clip r;
    CHECK(read(write(c), r) && r == c && read({}, r) && !r.any() && !read({1, 2, 3}, r) && write(Clip{}).empty());

    // Ours: begun a little later, over once the game no longer plays it.
    Mine m;
    m.start(c, 1000);
    m.look(false, true, 1100);
    CHECK(m.now.any());
    m.look(true, true, 1200);
    m.look(false, true, 1400);
    CHECK(m.now.any());
    m.look(false, true, 1500);
    CHECK(!m.now.any());
    m.start(c, 2000);
    m.look(true, false, 2100);  // knocked down
    CHECK(!m.now.any());
    m.start(c, 3000);
    m.look(false, true, 4400);
    CHECK(m.now.any());
    m.look(false, true, 4500);  // never begun: a clip that is not in the dictionary
    CHECK(!m.now.any());

    // Held until stopped: played once, stopped when its player's ends.
    Game a;
    a.t.heard({1, 2, 1000, 0});
    a.run(5000);
    CHECK(a.asks == 1 && a.plays == 1 && a.lastMs == -1 && a.t.on);
    a.t.heard(Clip{});
    a.run(1000);
    CHECK(a.stops == 1 && !a.t.on && a.plays == 1);

    // Two seconds long: the copy plays what is left and it ends by itself, and is not begun again.
    Game b;
    b.t.heard({1, 2, 1000, 2000});
    b.run(6000);
    CHECK(b.plays == 1 && b.lastMs > 1700 && b.lastMs < 1900 && b.overs == 1 && b.stops == 0 && !b.t.on);
    // The same clip again is a new one: it began later.
    b.t.heard({1, 2, 7000, 2000});
    b.run(4000);
    CHECK(b.plays == 2 && b.overs == 2);
    // Heard once it was over (someone who came late): not played.
    b.t.heard({1, 2, 1000, 2000});
    b.run(2000);
    CHECK(b.plays == 2);
    // The other's clock a little ahead of ours: whole.
    b.t.heard({1, 2, static_cast<uint32_t>(b.now) + b.clockOff + 40, 2000});
    b.run(3000);
    CHECK(b.plays == 3 && b.lastMs == 2000);

    // It walks off and stands again: stopped, then on again.
    Game d;
    d.t.heard({1, 2, 1000, 0});
    d.run(1000);
    d.in.mayStart = d.in.mayGoOn = false;
    d.run(1000);
    CHECK(d.stops == 1 && !d.t.on);
    d.in.mayStart = d.in.mayGoOn = true;
    d.run(1000);
    CHECK(d.plays == 2 && d.t.on);
    // One clip after another.
    d.t.heard({1, 3, 4000, 0});
    d.run(1000);
    CHECK(d.stops == 2 && d.plays == 3 && d.t.played.clip == 3);
    // The copy is made again: played on the new body.
    d.in.ped = 2, d.endsAt = 0;
    d.run(1000);
    CHECK(d.plays == 4 && d.t.on);
    // The game drops it now and then: given again each time. One that never plays (no such clip): a few times, then left.
    for (int i = 0; i < 20; ++i) d.endsAt = 0, d.run(1500);
    CHECK(d.plays == 4 + 20 && d.t.on);
    Game e;
    e.t.heard({1, 9, 1000, 0});
    for (int i = 0; i < 300; ++i) e.endsAt = 0, e.run(20);
    CHECK(e.plays == 1 + kAgain && e.overs == 1 && !e.t.on);

    // A dictionary this game does not have is never asked for; one that never loads is given up.
    Game f;
    f.in.exists = false;
    f.t.heard({7, 2, 1000, 0});
    f.run(10000);
    CHECK(f.asks == 0 && f.plays == 0 && f.gaveUp == 1);
    Game g;
    g.loadedAt = ~0ull;
    g.t.heard({7, 2, 1000, 0});
    g.run(20000);
    CHECK(g.asks == 1 && g.plays == 0 && g.gaveUp == 1);

    std::printf("emote_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
