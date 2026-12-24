// indoors_test: rooms and interiors (indoors.h), no game.
#include <cstdio>

#include "indoors.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

int main() {
    using namespace indoors;
    uint32_t r = 0;
    CHECK(read(write(0xF1E2D3C4u), r) && r == 0xF1E2D3C4u);
    CHECK((write(0xF1E2D3C4u) == std::vector<uint8_t>{0xC4, 0xD3, 0xE2, 0xF1}));  // as proto's indoors()
    CHECK(!read({1, 2, 3}, r));

    // Ours: said once settled; a doorway that flickers says nothing.
    Sender s;
    CHECK(!s.step(0, 1000) && s.step(0, 1300) && !s.step(0, 5000));
    int said = 0;
    for (uint64_t t = 6000; t < 8000; t += 100) said += s.step(t / 100 % 2 ? 7u : 0u, t);
    CHECK(said == 0);
    for (uint64_t t = 8000; t < 9000; t += 100) said += s.step(7, t);
    CHECK(said == 1 && s.sent == 7);

    // A copy that goes in by itself is left alone.
    Copy c;
    CHECK(c.step(0, false, 1000) == Do::None);
    c.told(7);
    CHECK(c.step(0, true, 2000) == Do::None);
    CHECK(c.step(7, true, 2500) == Do::None && !c.wrongAt);
    // One that stays outside is put in after a second, three times at most.
    int in = 0;
    for (uint64_t t = 3000; t < 20000; t += 100) in += c.step(0, true, t) == Do::PutIn;
    CHECK(in == kTries);
    // Another room of the same interior is the game's to change.
    c.told(8);
    for (uint64_t t = 20000; t < 25000; t += 100) CHECK(c.step(7, true, t) == Do::None);
    // No interior there (not loaded, or its place is still outside): nothing, and no try is spent.
    Copy d;
    d.told(7);
    for (uint64_t t = 1000; t < 9000; t += 100) d.step(0, false, t);
    CHECK(d.tries == 0);
    CHECK(d.step(0, true, 9100) == Do::PutIn);
    // Its player went out: put out once it stands outside, not while it still walks to the door.
    d.told(0);
    for (uint64_t t = 10000; t < 15000; t += 100) CHECK(d.step(7, true, t) == Do::None);
    CHECK(d.step(7, false, 15100) == Do::PutOut);
    CHECK(d.step(0, false, 15200) == Do::None);

    std::printf("indoors_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
