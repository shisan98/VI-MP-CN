// A player's wanted stars for the others (wanted.h), no game.
#include <cstdio>

#include "wanted.h"

static int fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++fails; } } while (0)

int main() {
    using namespace wanted;
    Info a, b;
    a.stars = 3; a.score = 0x01020304; a.pos[0] = 1; a.pos[2] = -2; a.flags = kRead;
    const std::vector<uint8_t> d = write(a);
    CHECK(d.size() == 18 && d[0] == 3 && d[1] == 4 && d[4] == 1 && d[17] == 1);  // the layout 0.3.x sends and reads
    CHECK(read(d, b) && b.stars == 3 && b.score == a.score && b.pos[2] == -2.0f && b.flags == kRead);
    CHECK(!read(std::vector<uint8_t>(17), b));

    CHECK(shown(a) == 3);
    a.flags = 0;
    CHECK(shown(a) == 0);  // an older game's stars are a guess
    a.flags = kRead; a.stars = 200;
    CHECK(shown(a) == kMaxStars);

    Sender s;
    CHECK(!s.due(0, 0, 1000));                              // nothing to say of a player nobody looks for
    CHECK(s.due(1, 40, 1500) && !s.due(1, 40, 2000));
    CHECK(!s.due(1, 55, 2500) && s.due(1, 60, 6500));       // the score alone waits
    CHECK(s.due(2, 61, 6600));                              // a star does not
    CHECK(s.due(0, 0, 7000) && !s.due(0, 0, 60000));        // nor losing them all

    float c[10][2];
    corners(c);
    for (auto& p : c) CHECK(p[0] >= 0 && p[0] <= 1 && p[1] >= 0 && p[1] <= 1);
    CHECK(c[0][1] < 0.05f);  // the first corner is the top

    if (!fails) std::printf("wanted_test: all pass\n");
    return fails != 0;
}
