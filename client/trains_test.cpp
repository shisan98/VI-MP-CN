// trains_test: our trains follow another player's (trains.h), no game: a straight track along y, and what the game does
// with an order is played here (it puts a train down a second later, and a speed holds at once).
#include <cstdio>

#include "trains.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

using namespace trains;

static Train train(uint8_t slot, uint64_t model, float y, float speed) {
    Train t;
    t.slot = slot, t.model = model, t.cars = 4, t.pos[1] = y, t.speed = speed;
    return t;
}

static const float (&here(const Train& t))[3] { return t.pos; }  // our player stands by it

int main() {
    // The bytes proto/src/blob.rs checks too.
    Train a = train(3, 0x0102030405060708ull, 2.0f, -1.0f);
    std::vector<uint8_t> b = write(0x01020304, {a}), sent{7, 0};
    CHECK(b.size() == 5 + kTrainBytes && b[0] == 4 && b[4] == 1 && b[5] == 3 && b[6] == 8 && b[14] == 4);
    sent.insert(sent.end(), b.begin(), b.end());
    uint16_t from = 0;
    uint32_t at = 0;
    std::vector<Train> got;
    CHECK(read(sent, from, at, got) && from == 7 && at == 0x01020304 && got.size() == 1 && got[0].model == a.model &&
          got[0].pos[1] == 2.0f && got[0].speed == -1.0f && got[0].cars == 4);
    sent.pop_back();
    CHECK(!read(sent, from, at, got));

    // Theirs passes a station: 15 m/s, stops for 10 s, goes on. Ours starts 2 km off and is told every 250 ms, 150 ms late.
    Follower f;
    CHECK(!f.follows(1000));
    Train theirs = train(0, 1, 0, 15), mine = train(5, 1, -2000, 0);
    Train down{};
    uint64_t downAt = 0;
    struct Msg { uint64_t arrives; uint32_t at; Train t; };
    std::vector<Msg> wire;
    float worst = 0;
    for (uint64_t now = 0; now < 60000; now += 50) {
        const float want = now > 20000 && now < 40000 ? 0.0f : 15.0f;  // 1.5 m/s each second
        theirs.speed += std::clamp(want - theirs.speed, -0.075f, 0.075f);
        theirs.pos[1] += theirs.speed * 0.05f;
        mine.pos[1] += mine.speed * 0.05f;
        if (downAt && now >= downAt) mine.pos[1] = down.pos[1], downAt = 0;
        if (now % 250 == 0) wire.push_back({now + 150, static_cast<uint32_t>(now), theirs});
        while (!wire.empty() && wire[0].arrives <= now) f.heard(1, wire[0].at, {wire[0].t}, now), wire.erase(wire.begin());
        if (now % 100 || !f.follows(now)) continue;
        for (const Order& o : f.step(now, static_cast<uint32_t>(now), here(theirs), {{mine, false}})) {
            CHECK(o.slot == 5);
            if (o.put) down.pos[1] = o.pos[1], downAt = now + 1000;
            mine.speed = o.speed;
        }
        if (now > 12000) worst = std::max(worst, std::fabs(mine.pos[1] - theirs.pos[1]));
    }
    std::printf("off by %.2f m at worst, put %u time(s)\n", worst, f.puts);
    CHECK(worst < 1.5f && f.puts == 1 && f.gaveUp == 0);

    // Our player is on it: never put, however far.
    Follower h;
    h.heard(1, 0, {theirs}, 1);
    Train away = train(5, 1, -500, 0);
    for (uint64_t now = 1; now < 2500; now += 100)
        for (const Order& o : h.step(now, 0, here(theirs), {{away, true}})) CHECK(!o.put);
    // One the game will not put there: three tries, then a rest.
    h.heard(1, 0, {theirs}, 3000);
    int puts = 0;
    for (uint64_t now = 3000; now < 15000; now += 100)
        for (const Order& o : h.step(now, 0, here(theirs), {{away, false}})) puts += o.put;
    CHECK(puts == 3 && h.gaveUp == 1);

    // The one alike goes first, and stays paired when another comes nearer.
    Follower p;
    p.heard(1, 0, {train(0, 1, 0, 0), train(1, 2, 100, 0)}, 1);
    auto o = p.step(1, 0, {}, {{train(8, 2, 0, 0), false}});
    CHECK(o.size() == 1 && o[0].slot == 8 && o[0].pos[1] == 100.0f);
    o = p.step(100, 0, {}, {{train(8, 2, 100, 0), false}, {train(9, 2, 100, 0), false}});
    CHECK(o.size() == 2 && o[0].slot == 9 && o[1].slot == 8);
    // Standing where theirs stands: it stands. Turned the other way: put, not driven off.
    CHECK(o[1].speed == 0 && !o[1].put);
    Train back = train(8, 2, 100, 0);
    back.heading = 3.14159f;
    p.heard(1, 0, {train(1, 2, 100, 10)}, 2200);
    o = p.step(2200, 0, {}, {{back, false}});
    CHECK(o.size() == 1 && o[0].put && o[0].speed == 10.0f);
    // Theirs is far from our player: not put until it comes nearer.
    p.heard(1, 0, {train(1, 2, 900, 10)}, 5000);
    o = p.step(5000, 0, {}, {{back, false}});
    CHECK(o.size() == 1 && !o[0].put);
    p.heard(1, 0, {train(1, 2, 390, 10)}, 5100);
    CHECK(p.step(5100, 0, {}, {{back, false}})[0].put);
    // They have none and we do: ours runs on its own.
    p.heard(1, 0, {}, 5200);
    CHECK(p.step(5200, 0, {}, {{back, false}}).empty());
    CHECK(p.follows(8100) && !p.follows(8200));

    std::printf("trains_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
