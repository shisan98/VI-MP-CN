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
    CHECK((write(c) == std::vector<uint8_t>{4, 3, 2, 1, 5, 0, 0, 0, 6, 0, 0, 0, 0, 1, 0, 0, 1, 25, 25, 0, 0, 0, 0}));
    Clip r;
    CHECK(read(write(c), r) && r == c && read({}, r) && !r.any() && !read({1, 2, 3}, r) && write(Clip{}).empty());

    // The first 16 bytes are proto's emote(), all an older client sends: repeated, as it always was here.
    CHECK(read({4, 3, 2, 1, 5, 0, 0, 0, 6, 0, 0, 0, 0, 1, 0, 0}, r) && r == c && r.flags == kLoop);
    Clip up = c;
    up.flags = kUpper | kHold, up.in = 12, up.out = 50, up.len = 70000;
    CHECK(read(write(up), r) && r == up && r.upper() && !r.ends() && r != c);

    // How long a clip of 2.5 s is, from where our ped is in it: told after 0.4, 6 and 60 s, each time finer.
    {
        Mine l;
        l.start(c, 0);
        int told = 0;
        uint32_t was = 0;
        for (uint64_t t = 100; t < 70000; t += 100) {
            l.phase(static_cast<float>((t + 8) % 2500) / 2500.0f, t);
            if (l.now.len != was) ++told, was = l.now.len;
            CHECK(l.now.any() && (t < 700 || (was > 2400 && was < 2600)));
        }
        CHECK(told >= 1 && told <= 3 && was >= 2498 && was <= 2502 && l.now.same(c));
        l.start(c, 80000);
        for (uint64_t t = 80100; t < 90000; t += 100) l.phase(0.999f, t);  // held on its last frame: says nothing
        CHECK(l.now.len == 0);
    }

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

    // Its length becomes known: nothing starts over. Who comes later begins where its player has it.
    Game h;
    Clip loop{1, 2, 1000, 0};
    h.t.heard(loop);
    h.run(1000);
    loop.len = 4000;
    h.t.heard(loop);
    h.run(1000);
    CHECK(h.plays == 1 && h.stops == 0 && h.t.on && h.t.from == 0);
    h.in.ped = 2, h.endsAt = 0;
    h.run(3000);
    CHECK(h.plays == 2 && h.t.from > 0.45f && h.t.from < 0.56f);
    // One that ends by itself is not played again when it has, its length known or not.
    for (const uint32_t len : {0u, 2000u}) {
        Game k;
        Clip once{1, 2, 1000, 0};
        once.flags = 0, once.len = len;
        k.t.heard(once);
        k.run(2000);
        k.endsAt = 0;
        k.run(3000);
        CHECK(k.plays == 1 && k.overs == 1 && !k.t.on);
    }
    // One that keeps its last frame: who comes later sees that frame.
    Game n;
    n.now = 9000;
    Clip hold{1, 2, 1000, 0};
    hold.flags = kHold, hold.len = 2000;
    n.t.heard(hold);
    n.run(1000);
    CHECK(n.plays == 1 && n.t.from > 0.99f && n.t.on);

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
