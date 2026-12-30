// burst_test: automatic fire at its real rate (burst.h), no game.
#include "burst.h"
#include "vehgun.h"

#include <cstdio>

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

int main() {
    using namespace burst;
    {
        Count c;
        check(c.take() == 0 && !c.ready(500), "no pulse: no invented shot");
        check(c.sample(true) && c.ready(120) && c.take() == 1, "first rising edge is a shot");
        for (int i = 0; i < 500; ++i) c.sample(true);
        check(!c.ready(500) && c.take() == 0, "held flag cannot fabricate extra fire");
        c.sample(false);
        c.sample(true);
        c.sample(false);
        c.sample(true);
        check(!c.ready(119) && c.ready(120), "new edges wait for the transport interval");
        check(c.take() == 2 && c.pending == 0, "two distinct edges grouped, even while shooting");
        c.sample(false);
        c.sample(true);
        c.sample(false);
        check(c.ready(120) && c.take() == 1 && !c.ready(500), "trailing shot flushes once");
        for (int i = 0; i < 400; ++i) {
            c.sample(false);
            c.sample(true);
        }
        check(c.take() == kMaxCount, "sender matches receiver's count cap");
    }
    {
        // An automatic weapon at ~12 a second: a SHOOT every 120 ms that stands for 3 shots (0.3.5-beta.2: 144 for 43).
        Spread s;
        float at[3] = {1, 2, 3};
        s.start(3, 240, at, 1000);
        check(s.left == 2 && s.every == 80, "3 shots over 240 ms: 2 more, 80 ms apart");
        check(!s.due(1079), "not before its time");
        check(s.due(1080), "the second at 80 ms");
        check(!s.due(1100), "one at a time");
        check(s.due(1160), "the third at 160 ms");
        check(!s.due(5000), "no more");
        check(s.at[0] == 1 && s.at[2] == 3, "at its player's target");
    }
    {
        Spread s;
        float at[3] = {0, 0, 0};
        s.start(1, 120, at, 0);
        check(s.left == 0 && !s.due(1000), "one shot: nothing extra");
        s.start(0, 120, at, 0);
        check(s.left == 0, "no count byte (an older game): nothing extra");
        s.start(5, 0, at, 0);
        check(s.left == 4 && s.every == 60, "after a pause: spread over 300 ms");
        s.start(100, 120, at, 0);
        check(s.left == kMaxCount - 1 && s.every == kEveryMinMs, "a bad count: kept to 30, never faster than 30 ms");
        s.start(2, 290, at, 0);
        check(s.every == 145, "slow fire: 145 ms");
        s.start(2, 1000, at, 0);
        check(s.every == kEveryMaxMs, "never slower than 150 ms");
    }
    {
        Spread s;
        float at[3] = {0, 0, 0};
        s.start(4, 120, at, 1000);  // every 30 ms
        int fired = 0;
        for (int k = 0; k < 3; ++k) fired += s.due(1200) ? 1 : 0;  // a slow frame: one a frame
        check(fired == 3, "a slow frame catches up one a frame");
    }
    {
        Pending p;
        float a[3] = {1, 2, 3}, b[3] = {4, 5, 6};
        check(p.push(3, 120, a, 1000) == 0 && p.push(3, 120, b, 1000) == 0, "two groups in one input pump");
        check(p.size() == 4, "neither group overwrites the other's two pending slots");
        check(!p.step(1039).fire, "no early fire");
        auto first = p.step(1040);
        auto second = p.step(1041);
        check(first.fire && first.at[0] == 1 && second.fire && second.at[0] == 4, "two earliest slots keep their own positions");
        check(p.step(1080).fire && p.step(1081).fire && p.size() == 0, "all four extras play once");
        check(!p.step(1400).fire, "no trailing duplicate");
    }
    {
        Pending p;
        float at[3] = {};
        p.push(3, 120, at, 1000);
        const auto late = p.step(1221);
        check(late.expired == 1 && late.fire && p.size() == 0, "skip expired, but still fire in-budget");
        for (std::size_t i = 0; i < kQueuedGroups; ++i) p.push(2, 120, at, 2000);
        check(p.push(3, 120, at, 2000) == 2 && p.size() == kQueuedGroups, "queue bound reports the overflow");
        const auto expired = p.step(2400);
        check(expired.expired == kQueuedGroups && !expired.fire && p.size() == 0, "a stall explicitly expires all old slots");
    }
    {
        float shoot[3] = {10, 0, 1}, live[3] = {0, 10, 1}, out[3];
        shotTarget(shoot, true, live, out);
        check(out[0] == 0 && out[1] == 10, "an extra shot goes where its player aims now");
        shotTarget(shoot, false, live, out);
        check(out[0] == 10 && out[1] == 0, "no aim now: the SHOOT's point");
        float bad[3] = {NAN, 0, 0};
        shotTarget(shoot, true, bad, out);
        check(out[0] == 10, "a bad aim point: the SHOOT's point");
    }
    {
        using namespace vehgun;
        std::vector<uint8_t> d(13, 7);
        put(d, Shot{});
        check(d.size() == 13 && take(d).weapon == 0, "a shot from the hand: the message as it was");
        Shot s;
        s.weapon = 0x12345678;
        const float right[3] = {100, 100, 0}, near_[3] = {0, 0.2f, 0};
        check(!wayTo(near_, s.dir) && wayTo(right, s.dir), "a way needs a point off the vehicle");
        put(d, s);
        const Shot back = take(d);
        check(d.size() == kSize && d[12] == 7 && back.weapon == s.weapon && std::fabs(back.dir[0] - 0.7071f) < 1e-3f &&
                  std::fabs(back.dir[1] - 0.7071f) < 1e-3f && std::fabs(back.dir[2]) < 1e-3f,
              "a vehicle's weapon and its way go after the count, and back");
        d.pop_back();
        check(take(d).weapon == 0, "a cut one: a shot from the hand");
        d.assign(kSize, 0);
        d[kAt] = 1;
        check(take(d).weapon == 0, "no way: a shot from the hand");
        check(barrel(0, 5) == -1, "no gun bone");
        check(barrel(0b0011, 0) == 0 && barrel(0b0011, 1) == 1 && barrel(0b0011, 2) == 0, "two guns: one after the other");
        check(barrel(0b0101, 1) == 2, "the ones it has, whatever their letters");
        check(barrel(0x00F0, 5) == 5 && barrel(0x0013, 9) == 1, "the first set it has any of");
        Rounds r;
        const float from[3] = {0, 0, 100}, to[3] = {0, 200, 100}, hit[3] = {2, 150, 101}, off[3] = {30, 150, 100};
        r.fired(from, to, 0xAB, 1000);
        check(r.made(off, 1100) == 0 && !r.explosive(0xAB), "an explosion off its way is not a round's");
        check(r.made(hit, 2600) == 0, "nor one long after");
        check(r.made(hit, 1200) == 0xAB && r.explosive(0xAB) && !r.explosive(0xAC), "one on its way is, and its weapon is known from then on");
        check(r.made(hit, 1200) == 0xAB && r.known == 1, "known once");
    }
    std::printf("burst_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
