// heldby_test: a player a script attached to someone or something (heldby.h, I4), no game.
#include <array>
#include <cstdio>
#include "heldby.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                               \
    do {                                                       \
        ++g_checks;                                            \
        if (!(c)) {                                            \
            ++g_failed;                                        \
            std::printf("FAILED line %d: %s\n", __LINE__, #c); \
        }                                                      \
    } while (0)

using namespace heldby;

static Held on(uint16_t net) {
    Held h;
    h.net = net;
    h.bone = -1;
    h.off[0] = 0.27f, h.off[1] = 0.15f, h.off[2] = 0.63f;
    h.rot[2] = 180.f;
    h.bits = 1 | 8;
    h.order = 2;
    return h;
}

int main() {
    // The bytes proto/src/lib.rs (held_bytes) checks too.
    const auto b = write(on(0x0102));
    CHECK(b.size() == 32 && b[0] == 2 && b[1] == 1 && b[2] == 0xFF && b[5] == 0xFF && b[28] == 0x34 && b[29] == 0x43 && b[30] == 9 && b[31] == 2);
    Held h;
    CHECK(read(b, h) && h == on(0x0102));
    auto longer = b;
    longer.push_back(7);
    CHECK(read(longer, h) && h == on(0x0102));
    CHECK(!read({b.begin(), b.begin() + 31}, h) && !h.net);
    CHECK(!read({}, h) && write(Held{}).size() == 2 && read(write(Held{}), h) && !h.net);

    // Nothing the game could not take: not a number, or far from what holds it.
    Held bad = on(3);
    bad.off[1] = NAN;
    CHECK(!read(write(bad), h) && !h.net);
    bad = on(3);
    bad.rot[0] = INFINITY;
    CHECK(!read(write(bad), h));
    bad = on(3);
    bad.off[2] = 41.f;
    CHECK(!read(write(bad), h));

    // Ours is told once when a script attaches us, again when it does so another way or to another, and when it ends.
    Ours o;
    CHECK(!o.step(Held{}));
    CHECK(o.step(on(3)) && !o.step(on(3)) && !o.step(on(3)));
    Held other = on(3);
    other.off[0] = 0.5f;
    CHECK(o.step(other) && o.step(on(4)) && o.said.net == 4);
    CHECK(o.step(bad) && !o.said.net);  // held where no one could show it: from our poses
    CHECK(!o.step(Held{}));

    // Never a ring.
    using Holds = std::map<uint16_t, uint16_t>;
    const auto held = [](std::initializer_list<std::array<int, 2>> l) {
        Holds m;
        for (const auto& e : l) m[static_cast<uint16_t>(e[0])] = static_cast<uint16_t>(e[1]);
        return m;
    };
    CHECK(!rings({}, 1, 2));
    CHECK(rings({}, 1, 1));
    CHECK(rings(held({{2, 1}}), 1, 2));
    CHECK(rings(held({{2, 3}, {3, 1}}), 1, 2));
    CHECK(!rings(held({{2, 3}, {3, 0}}), 1, 2));
    CHECK(!rings(held({{1, 2}, {2, 90}}), 1, 2));
    CHECK(rings(held({{2, 3}, {3, 2}}), 1, 2));

    std::printf("heldby_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
