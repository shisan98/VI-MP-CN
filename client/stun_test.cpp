// stun_test: the stun gun's rules (stun.h), no game.
#include <cstdio>

#include "stun.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

int main() {
    using namespace stun;
    // The hash is the item's, in the low half of the u64 a HIT carries.
    CHECK(speclists::weaponOfItem(kStunGun) != nullptr);
    CHECK(isStunGun(kStunGun) && !isStunGun(0) && !isStunGun(0xA2719263u));

    // The line.
    const float from[3] = {0, 0, 1}, to[3] = {0, 20, 1};
    const float hit[3] = {0.2f, 8, 1}, beside[3] = {2, 8, 1}, behind[3] = {0, -2, 1}, far[3] = {0, 18, 1};
    CHECK(offLine(from, to, hit) > 0.19f && offLine(from, to, hit) < 0.21f);
    CHECK(offLine(from, to, beside) > 1.9f);
    CHECK(offLine(from, to, behind) < 0);
    CHECK(offLine(from, to, far) < 0);
    const float wall[3] = {0, 4, 1}, atWall[3] = {0, 4.5f, 1};
    CHECK(offLine(from, wall, hit) < 0);      // a wall between
    CHECK(offLine(from, wall, atWall) >= 0);  // the point aimed at is its front
    CHECK(offLine(from, from, hit) < 0);
    const float head[3] = {0, 8, 0.2f}, over[3] = {0, 8, -1.5f};  // its middle under the line: hit in the head, or shot over
    CHECK(offLine(from, to, head) <= kOnLineM && offLine(from, to, over) > kOnLineM);
    const float nan[3] = {NAN, 0, 0};
    CHECK(offLine(from, to, nan) < 0);

    // No health lost: told once, after the usual HIT would have gone.
    Fire f;
    f.shot(0.3f, false, 1000);
    int told = 0;
    for (uint64_t t = 1000; t < 4000; t += 16) told += f.step(false, false, t);
    CHECK(told == 1);
    // Its damage was told: not again.
    f.shot(0.3f, false, 5000);
    told = 0;
    for (uint64_t t = 5000; t < 7000; t += 16) told += f.step(true, t == 5000 + 16 * 13, t);
    CHECK(told == 0);
    // Off the line: only when the game says it is stunned, and was not before.
    for (int k = 0; k < 3; ++k) {  // 0 never stunned, 1 stunned by it, 2 stunned already
        f.shot(1.5f, k == 2, 10000);
        told = 0;
        for (uint64_t t = 10000; t < 12000; t += 16) told += f.step(k == 2 || (k == 1 && t > 10100), false, t);
        CHECK(told == (k == 1));
    }
    f.shot(-1, false, 20000);
    CHECK(!f.shotAt);
    f.shot(3.5f, false, 20000);
    CHECK(!f.shotAt);

    // Ours: down after the game had its chance, up 4 s later, spared for 3 s.
    Down d;
    CHECK(d.hit(1000));
    uint64_t downAt = 0, upAt = 0;
    int downs = 0;
    for (uint64_t t = 1000; t < 7000; t += 10) {
        d.hit(t);  // shot at all the time
        Do x = d.step(true, downAt && !upAt, t);
        if (x == Do::PutDown) downAt = t, ++downs;
        if (x == Do::GetUp) upAt = t;
    }
    CHECK(downs == 1 && downAt == 1150 && upAt == 1150 + kDownMs);
    CHECK(!d.hit(upAt + kSpareMs - 1) && d.hit(upAt + kSpareMs));
    // The game stunned it itself: nothing is ordered, and it is spared as long.
    Down g;
    g.hit(1000);
    CHECK(g.step(true, true, 1050) == Do::None && g.left == 1);
    CHECK(g.step(true, true, 3000) == Do::None);
    CHECK(!g.hit(1050 + kDownMs) && g.hit(1050 + kDownMs + kSpareMs));
    // Died, got in a car or came back as another ped while waiting or down: let go, no order.
    Down w;
    w.hit(1000);
    CHECK(w.step(false, false, 1200) == Do::None && !w.hitAt && !w.downAt);
    w.hit(2000);
    CHECK(w.step(true, false, 2200) == Do::PutDown);
    CHECK(w.step(false, false, 2300) == Do::None && !w.downAt && !w.hit(2400));

    std::printf("stun_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
