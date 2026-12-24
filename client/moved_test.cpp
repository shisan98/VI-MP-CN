// moved_test: loose objects that a player moves (moved.h), no game.
#include <cstdio>

#include "moved.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace moved;

struct Obj {
    Params k;
    Track t;
    float p[3] = {10, 20, 30}, r[3] = {};
    bool ours = true;
    float budget = 20;
    uint64_t now = 1000;
    int moves = 0, rests = 0;
    Obj() { t.first(p, now); }
    void run(uint64_t ms, float vx = 0) {
        for (uint64_t end = now + ms; now < end;) {
            now += 50;
            p[0] += vx * 0.05f;
            const Say s = t.step(k, p, r, [&] { return ours; }, budget, now);
            moves += s == Say::Moves;
            rests += s == Say::Rests;
        }
    }
};

int main() {
    Msg m;
    m.model = 0x01020304;
    m.home[0] = 1, m.pos[1] = -2, m.rot[2] = 0.5f;
    m.rest = true;
    const auto b = write(m);
    CHECK(b.size() == 41 && b[0] == 4 && b[3] == 1 && b[16] == 1);  // as proto's obj_moved()
    Msg n;
    CHECK(read(b, n) && n.model == m.model && n.home[0] == 1 && n.pos[1] == -2 && n.rot[2] == 0.5f && n.rest);
    CHECK(!read({1, 2, 3}, n));
    m.pos[0] = NAN;
    CHECK(!read(write(m), n));

    {  // Knocked away: told while it moves, then once at rest; then it can be moved again. Its home stays.
        Obj o;
        o.run(1500);
        CHECK(o.t.phase == Phase::Stands && !o.moves);
        o.run(1000, 5);
        CHECK(o.moves >= 8 && o.moves <= 11 && !o.rests);
        o.run(1000);
        CHECK(o.rests == 1 && o.t.phase == Phase::Stands && o.t.home[0] == 10 && std::fabs(o.t.saidPos[0] - 15) < 0.01f);
        o.run(200, 5);
        o.run(1000);
        CHECK(o.rests == 2 && o.t.home[0] == 10);
    }
    {  // Tipped over where it stood; a tremble is nothing.
        Obj o;
        o.run(1500);
        o.p[0] += 0.04f;
        o.run(1000);
        CHECK(!o.moves);
        o.p[0] += 0.04f;
        o.r[1] = 1.5f;
        o.run(1000);
        CHECK(o.moves == 1 && o.rests == 1 && o.t.homeRot[1] == 0);
    }
    {  // Another player's doing: not told, and it stands where it ends.
        Obj o;
        o.ours = false;
        o.run(1500);
        o.run(1000, 5);
        o.run(2000);
        CHECK(!o.moves && !o.rests && o.t.phase == Phase::Stands && o.t.home[0] == 10);
        o.ours = true;
        o.run(500, 5);
        CHECK(o.moves > 0);
    }
    {  // Another game tells one we were telling: it follows, and is let go when nothing more comes.
        Obj o;
        o.run(1500);
        o.run(300, 5);
        const float h[3] = {10, 20, 30};
        o.t.theirs(h, o.now);
        const int was = o.moves;
        o.run(1500, 5);
        CHECK(o.moves == was && o.t.phase == Phase::Theirs);
        o.run(2500);
        CHECK(o.t.phase == Phase::Stands && o.moves == was && !o.rests);
    }
    {  // Still falling when it was first seen: its home is where it stood first.
        Obj o;
        o.run(500, 3);
        o.run(1500);
        CHECK(!o.moves && o.t.known && std::fabs(o.t.home[0] - 11.5f) < 0.01f);
    }
    {  // No messages left: only the last one goes.
        Obj o;
        o.run(1500);
        o.budget = 3;
        o.run(1000, 5);
        o.run(1000);
        CHECK(o.moves == 3 && o.rests == 1);
    }
    const Params k;
    CHECK(ourDoing(k, true, 6, 20) && !ourDoing(k, true, 6, 5) && !ourDoing(k, false, 6, 20) && ourDoing(k, false, 1, 1e9f));

    std::printf("moved_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
