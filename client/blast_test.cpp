// Tests of blast.h: which HURT is an explosion's, and how it throws us.
#include <cstdio>

#include "blast.h"

int g_failed = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    ++g_failed;
    std::printf("FAIL %s\n", what);
}

int main() {
    const float at[3] = {10, 0, 0}, me[3] = {13, 4, 0};
    float v[3] = {};
    {
        blast::Blasts b;
        check(!b.hurt(5, 60, me, 1000, v), "a shot with no explosion throws no one");
        b.add(5, at, 1000);
        check(!b.hurt(6, 60, me, 1300, v), "another player's hit is not this explosion's");
        check(!b.hurt(5, 5, me, 1300, v), "a graze does not throw");
        const float far[3] = {40, 0, 0};
        check(!b.hurt(5, 60, far, 1300, v), "nor one out of its reach");
        check(b.hurt(5, 60, me, 1300, v), "the HURT just after it is");
        check(std::fabs(v[0] - 3.6f) < 0.01f && std::fabs(v[1] - 4.8f) < 0.01f && std::fabs(v[2] - 3.f) < 0.01f, "away from it, and up");
        check(!b.hurt(5, 60, me, 1400, v), "once for each explosion");
    }
    {
        blast::Blasts b;
        b.add(5, at, 1000);
        check(!b.hurt(5, 60, me, 2001, v), "a HURT long after it is something else");
        b.add(5, at, 3000);
        check(b.hurt(5, 5000, me, 3100, v) && std::hypot(v[0], v[1]) < blast::kMaxMps + 0.01f, "never faster than the most");
        b.add(5, at, 4000);
        check(b.hurt(5, 60, at, 4100, v) && v[0] == 0 && v[1] == 0 && v[2] > 0, "right on top of it: up");
        for (int i = 0; i < 100; ++i) b.add(5, at, 5000);
        check(b.shown.size() <= 32, "no more are kept than that");
        b.add(5, at, 7000);
        check(b.shown.size() == 1, "old ones are forgotten");
    }
    {
        blast::Down d;
        check(!d.up(true, 100), "not down: nothing to end");
        d.start(1000);
        check(!d.up(true, 1000 + blast::kDownMs - 1) && d.up(true, 1000 + blast::kDownMs) && !d.up(true, 9000), "up once, in time");
        d.start(1000);
        check(!d.up(false, 1100) && !d.up(true, 9000), "dead, or in a car: left alone");
    }
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed ? 1 : 0;
}
