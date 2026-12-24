// ride_test: standing on something that moves (ride.h, F17 and X6), no game.
#include <cstdio>
#include "ride.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                               \
    do {                                                       \
        ++g_checks;                                            \
        if (!(c)) {                                            \
            ++g_failed;                                        \
            std::printf("FAILED line %d: %s\n", __LINE__, #c); \
        }                                                      \
    } while (0)

using namespace ride;

static Look on(uint16_t net, float x, float y, float z, float speed) {
    Look l;
    l.net = net;
    l.at.off[0] = x, l.at.off[1] = y, l.at.off[2] = z;
    l.speed = speed;
    return l;
}

// Looks every 100 ms from `t` for `ms`, the spot moving at `v` m/s along it; how many nodes went, the last in `n`.
static int run(Ours& o, const Params& k, Look l, float v, bool can, bool calm, uint64_t& t, uint64_t ms, Node& n) {
    int sent = 0;
    for (const uint64_t end = t + ms; t < end; t += k.lookMs) {
        Node m;
        if (o.step(k, l, can, calm, t, m)) {
            ++sent;
            n = m;
        }
        l.at.off[1] += v * static_cast<float>(k.lookMs) / 1000.f;
    }
    return sent;
}

int main() {
    const Params k;
    {  // The bytes.
        Node n;
        n.net = 0x0102;
        n.at.off[1] = 1.f;
        n.at.turn = -2.f;
        std::vector<uint8_t> b = write(n);
        CHECK(b.size() == 18 && b[0] == 2 && b[1] == 1 && b[8] == 0x80 && b[9] == 0x3F && b[17] == 0xC0);
        Node m;
        CHECK(read(b, m) && m.net == n.net && m.at.off[1] == 1.f && m.at.turn == -2.f);
        b.push_back(9);
        CHECK(read(b, m));
        b.resize(17);
        CHECK(!read(b, m));
        CHECK(write(Node{}).size() == 2 && read({0, 0}, m) && !m.net && !read({0}, m));
        n.at.off[0] = 41.f;
        CHECK(!read(write(n), m));
        n.at.off[0] = NAN;
        CHECK(!read(write(n), m));
    }
    {  // On the bed of a pickup that drives: told once, not again while they stand; then as they walk on it, and off.
        Ours o;
        Node n;
        uint64_t t = 1000;
        CHECK(run(o, k, on(7, 0, -2, 1.2f, 0), 0, true, true, t, 2000, n) == 0);  // it stands
        CHECK(run(o, k, on(7, 0, -2, 1.2f, 20), 0, true, true, t, 5000, n) == 1 && n.net == 7 && n.at.off[1] == -2.f);
        const int walked = run(o, k, on(7, 0, -2, 1.2f, 20), 1.0f, true, true, t, 2000, n);
        CHECK(walked >= 8 && walked <= 10 && n.at.off[1] > -0.4f);
        CHECK(run(o, k, on(7, 0, 0, 1.2f, 0.1f), 0, true, true, t, 900, n) <= 1 && o.on == 7);  // a short stop: still on it
        CHECK(run(o, k, on(7, 0, 0, 1.2f, 0.1f), 0, true, true, t, 400, n) == 1 && !n.net && !o.on);
    }
    {  // Jumped off, got in, or thrown off: told at once.
        for (int how = 0; how < 3; ++how) {
            Ours o;
            Node n;
            uint64_t t = 1000;
            CHECK(run(o, k, on(7, 0, -2, 1.2f, 20), 0, true, true, t, 1000, n) == 1);
            const int off = how == 0   ? run(o, k, on(7, 0, -2, 1.2f, 20), 0, false, true, t, 100, n)
                            : how == 1 ? run(o, k, on(0, 0, 0, 0, 0), 0, true, true, t, 100, n)
                                       : run(o, k, on(7, 0, -2, 1.2f, 20), -9.f, true, true, t, 500, n);
            CHECK(off >= 1 && !o.on && !n.net);
        }
    }
    {  // Not riding: running beside it as fast, walking by it, standing as it drives by, on the ground beside it.
        Ours o;
        Node n;
        uint64_t t = 1000;
        CHECK(run(o, k, on(7, 1.5f, 0, 1.0f, 5), 0, true, false, t, 3000, n) == 0);
        CHECK(run(o, k, on(7, 1.5f, 0, 1.0f, 3.6f), -1.8f, true, true, t, 3000, n) == 0);
        CHECK(run(o, k, on(7, 1.5f, 7, 1.0f, 10), -10.f, true, true, t, 1500, n) == 0);
        CHECK(run(o, k, on(7, 1.5f, 0, 0.4f, 10), 0, true, true, t, 3000, n) == 0);
        CHECK(run(o, k, on(7, 0, 9.f, 1.2f, 10), 0, true, true, t, 3000, n) == 0);
        // From one car to another: off the first, then on the other.
        CHECK(run(o, k, on(7, 0, 0, 2.f, 10), 0, true, true, t, 1000, n) == 1 && n.net == 7);
        CHECK(run(o, k, on(8, 0, 0, 2.f, 10), 0, true, true, t, 1000, n) == 2 && n.net == 8);
    }
    {  // The copy starts from where it is, eases to each spot, and is put there from far off.
        Copy c;
        Spot here, to;
        to.off[1] = 1.f;
        to.turn = 3.1f;
        here.turn = -3.1f;
        c.start(k, here, to);
        CHECK(c.placed && c.at.off[1] == 0.f);
        CHECK(c.step(k, to, 16) && c.at.off[1] > 0.05f && c.at.off[1] < 0.2f && c.at.turn < -3.1f);  // the short way round
        for (int i = 0; i < 60; ++i) c.step(k, to, 16);
        CHECK(!c.step(k, to, 16) && std::fabs(c.at.off[1] - 1.f) < 0.01f);
        to.off[1] = 5.f;
        CHECK(c.step(k, to, 16) && c.at.off[1] == 5.f);
        Copy far;
        far.start(k, here, to);
        CHECK(far.at.off[1] == 5.f);
    }
    std::printf("ride_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
