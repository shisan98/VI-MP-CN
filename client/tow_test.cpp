// tow_test: towing a trailer or a car on a tow truck's hook (tow.h), no game.
#include <cstdio>

#include "tow.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

int main() {
    using namespace tow;
    uint16_t t = 0;
    uint8_t how = 9;
    CHECK((write(0x0102, kTowHook) == std::vector<uint8_t>{2, 1, 1}));  // as proto's tow()
    CHECK(read(write(0x0102, kTowHook), t, how) && t == 0x0102 && how == kTowHook && !read({1}, t, how));
    CHECK(read({3, 1}, t, how) && t == 0x0103 && how == kTrailerHitch);     // an older client's: a trailer
    CHECK(read({3, 1, 77}, t, how) && how == kTrailerHitch);                // a newer one's we do not know

    bool ch = false;
    uint16_t say = 9;
    // A trailer nobody shares: shared, then said once it has its id.
    Driver d;
    In in;
    CHECK(d.step(in, 1000, ch, say) == Do::None && !ch);  // the truck has no id yet
    in.truck = 5;
    CHECK(d.step(in, 1100, ch, say) == Do::None && !ch);
    in.tows = true;
    CHECK(d.step(in, 1200, ch, say) == Do::Share);
    in.trailerOurs = true;
    CHECK(d.step(in, 1300, ch, say) == Do::None && !ch);
    in.trailer = 7;
    CHECK(d.step(in, 1400, ch, say) == Do::None && ch && say == 7);
    in.said = 7, in.saidHere = in.saidOurs = true;
    CHECK(d.step(in, 1500, ch, say) == Do::None && !ch);
    // One look without it is no unhooking; half a second is.
    in.tows = false, in.trailer = 0, in.trailerOurs = false;
    CHECK(d.step(in, 1600, ch, say) == Do::None && !ch);
    in.tows = true, in.trailer = 7, in.trailerOurs = true;
    CHECK(d.step(in, 1800, ch, say) == Do::None && !ch);
    in.tows = false, in.trailer = 0, in.trailerOurs = false;
    int hooks = 0;
    uint64_t offAt = 0;
    for (uint64_t now = 2000; now < 9000; now += 200) {
        hooks += d.step(in, now, ch, say) == Do::Hook;
        if (ch) {
            if (!offAt) offAt = now;
            CHECK(say == 0);
            in.said = 0, in.saidHere = in.saidOurs = false;
        }
    }
    CHECK(hooks == 0 && offAt >= 2500 && offAt <= 2700);  // we unhooked it: it is not hooked on again
    // Hooked to one another player shares: asked for once a second until it is ours.
    in.tows = true, in.trailer = 8;
    int asks = 0;
    for (uint64_t now = 10000; now < 13000; now += 200) asks += d.step(in, now, ch, say) == Do::Ask;
    CHECK(asks == 3);

    // We take the wheel of another's truck: the trailer is asked for, then hooked on, and the node stays.
    Driver w;
    In n;
    n.truck = 5, n.said = 7;
    CHECK(w.step(n, 1000, ch, say) == Do::None && !ch);  // not in our game yet
    n.saidHere = true;
    CHECK(w.step(n, 1200, ch, say) == Do::Ask && w.step(n, 1400, ch, say) == Do::None);
    n.saidOurs = true;
    CHECK(w.step(n, 1600, ch, say) == Do::Hook && w.step(n, 1800, ch, say) == Do::None && w.step(n, 2300, ch, say) == Do::Hook);
    n.tows = true, n.trailer = 7, n.trailerOurs = true;
    CHECK(w.step(n, 2500, ch, say) == Do::None && !ch);
    // One that never hooks on: given up after 12 s, and said.
    Driver g;
    n.tows = false, n.trailer = 0, n.trailerOurs = false;
    int tries = 0;
    offAt = 0;
    for (uint64_t now = 20000; now < 40000 && !offAt; now += 200) {
        tries += g.step(n, now, ch, say) == Do::Hook;
        if (ch) offAt = now;
    }
    CHECK(tries >= 12 && tries <= 18 && offAt >= 32000 && offAt <= 33000);
    // A tow truck hooks a car another player drives: let go of, never asked for. They get out: asked for.
    Driver h;
    In c;
    c.truck = 5, c.tows = true, c.trailer = 9, c.driven = true;
    CHECK(h.step(c, 1000, ch, say) == Do::LetGo && !ch && h.step(c, 1200, ch, say) == Do::LetGo);
    c.driven = false;
    CHECK(h.step(c, 1400, ch, say) == Do::Ask);
    c.trailerOurs = true;
    CHECK(h.step(c, 1600, ch, say) == Do::None && ch && say == 9);
    // Out of the truck and in again: a new start.
    g.left();
    CHECK(g.step(n, 50000, ch, say) == Do::Hook);

    std::printf("tow_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
