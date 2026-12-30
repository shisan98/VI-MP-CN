// The lines peds say (speech.h), no game.
#include <cstdio>

#include "speech.h"

static int fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++fails; } } while (0)

int main() {
    using namespace speech;
    // Read in the game by its players (finished) and written in the exe (unfinished): JUMP and CLIMB_SMALL.
    CHECK(finished(0x1DBD3E5Bu) == 0x2E90C5D5u && unfinished(0x2E90C5D5u) == 0x1DBD3E5Bu);
    CHECK(finished(0x3213D749u) == 0x268C47C3u && unfinished(0x268C47C3u) == 0x3213D749u);
    for (uint32_t i = 0, h = 1; i < 200000; ++i, h = h * 1664525u + 1013904223u) {
        if (unfinished(finished(h)) != h) { CHECK(!"the two undo each other"); break; }
    }

    CHECK(encode(0x2E90C5D5u) == (std::vector<uint8_t>{0xD5, 0xC5, 0x90, 0x2E}));
    CHECK(decode(encode(0x2E90C5D5u)) == 0x2E90C5D5u && decode({1, 2, 3}) == 0 && decode({}) == 0);
    CHECK(decode({1, 0, 0, 0, 9}) == 1);  // fields may come after it

    Watch w;
    CHECK(!w.begins(0) && w.begins(5) && !w.begins(5) && w.begins(6) && !w.begins(0) && w.begins(6));

    Gap g;
    CHECK(g.take(1000, kOwnGapMs) && !g.take(1100, kOwnGapMs) && g.take(1200, kOwnGapMs));

    if (!fails) std::printf("speech_test: all pass\n");
    return fails != 0;
}
