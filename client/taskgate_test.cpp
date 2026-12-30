// taskgate_test: which copies are given no new order (taskgate.h), no game.
#include <cmath>
#include <cstdio>

#include "longfall.h"
#include "taskgate.h"

namespace {
int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}
}  // namespace

int main() {
    using namespace taskgate;
    check(block([](Cond) { return kNo; }) == nullptr, "a healthy standing ped is given orders");
    for (int c = 0; c < kConds; ++c) {
        bool only = block([c](Cond q) { return q == c ? kYes : kNo; }) != nullptr;
        check(only, "each condition blocks on its own");
        int calls = 0;
        block([&](Cond q) { ++calls; return q == c ? kYes : kNo; });
        check(calls == c + 1, "the checks stop at the first that blocks");
    }
    check(block([](Cond) { return kUnreadable; }) != nullptr, "an unreadable answer blocks");
    check(block([](Cond q) { return q == FALLING ? kYes : kNo; }, true) == nullptr, "fall_ok: a fall does not block");
    check(block([](Cond q) { return q == RAGDOLL ? kYes : kNo; }, true) != nullptr, "fall_ok: a ragdoll still does");
    {
        auto cutAfter = [](bool upright, float mps, unsigned long long blowAt) {  // ms, 0: never in 4 s
            UpCut u;
            for (unsigned long long t = 16; t < 4000; t += 16)
                if (u.due(upright, mps, blowAt && t >= blowAt, 1000 + t)) return t;
            return 0ull;
        };
        check(cutAfter(true, 4.2f, 0) >= 300 && cutAfter(true, 4.2f, 0) < 400, "a get-up with its player running off is cut");
        check(cutAfter(true, 0, 1400) >= 1400 && cutAfter(true, 0, 1400) < 1450, "and one that a blow would be lost to");
        check(!cutAfter(true, 0, 0), "one with nothing to do is left to end");
        check(!cutAfter(false, 4.2f, 100), "one whose player went down is not cut");
        UpCut u;
        check(!u.due(true, 4, false, 1000) && !u.due(true, 4, false, 1500), "two short ones are not one long one");
        check(u.due(true, 4, false, 1590) == false && u.due(true, 4, false, 1680) == false && u.due(true, 4, false, 1770) == false && u.due(true, 4, false, 1860), "each is timed from its start");
        check(!u.due(true, 4, false, 1876), "and it is cut once a second at most");
    }
    {
        using longfall::Do;
        // A fall of two peds, 60 frames a second: the player hangs for `hangS`, then falls from `top` m to 0; the copy falls at
        // once, under its own weight, and takes what longfall says. Both reach 60 m/s at most.
        struct Out { float worst = 0, end = 0, late = 0; int places = 0; };
        auto fall = [](float top, float hangS, bool follow) {
            longfall::Fall f;
            Out o;
            const float dt = 1.0f / 60.0f;
            float pz = top, pv = 0, cz = top, cv = 0, landed = -1, copyLanded = -1;
            for (int i = 1; i < 60 * 60; ++i) {
                const float t = i * dt;
                if (t > hangS && pz > 0) { pv = std::fmax(pv - 9.8f * dt, -60.0f); pz += pv * dt; }
                if (pz <= 0) { pz = 0; pv = 0; if (landed < 0) landed = t; }
                if (cz > 0) {
                    cv = std::fmax(cv - 9.8f * dt, -60.0f);
                    if (follow) {
                        const float off[3] = {0.1f, 0, cz - pz}, player[3] = {0, 0, pv};
                        float vel[3] = {};
                        const Do d = f.step(off, player, static_cast<uint64_t>(i) * 1000 / 60, vel);
                        if (d == Do::PLACE) { cz = pz; ++o.places; }
                        if (d != Do::LEAVE) cv = vel[2];
                    }
                    cz += cv * dt;
                }
                if (cz <= 0) { cz = 0; cv = 0; if (copyLanded < 0) copyLanded = t; }
                o.worst = std::fmax(o.worst, std::fabs(cz - pz));
            }
            o.end = std::fabs(cz - pz);
            o.late = copyLanded - landed;
            return o;
        };
        const Out alone = fall(800, 6, false), kept = fall(800, 6, true), step = fall(0.9f, 0, true), plain = fall(0.9f, 0, false);
        printf("     800 m, its player 6 s later: alone %.0f m off, landed %.1f s from its player; kept %.2f m, %.2f s, placed %d times\n", alone.worst, alone.late,
               kept.worst, kept.late, kept.places);
        check(alone.worst > 200 && alone.late < -5, "left alone it falls hundreds of metres under its player");
        check(kept.worst < 1.5f && std::fabs(kept.late) < 0.3f && kept.places == 0, "kept with them, and never moved at once");
        check(step.worst == plain.worst && step.places == 0, "a small fall is the game's own");
        longfall::Fall f;
        float vel[3] = {};
        const float under[3] = {0, 0, -40}, still[3] = {0, 0, 0}, falls[3] = {1, 0, -50}, near2[3] = {0, 0, -2}, over1[3] = {0.2f, 0, 1.5f};
        check(f.step(under, falls, 1000, vel) == Do::PLACE && vel[2] == -50 && vel[0] == 1, "40 m under: put there, falling as its player does");
        check(f.step(under, falls, 1100, vel) == Do::LEAVE && f.step(under, falls, 1250, vel) == Do::PLACE, "four times a second at most");
        check(f.step(near2, still, 1300, vel) == Do::STEER && vel[2] > 5, "its player stands in the air: it comes up to them");
        check(f.step(over1, still, 1400, vel) == Do::LEAVE && !f.on, "its player is down and it is just over them: the game lands it");
        const float aside[3] = {5, 0, 0}, bad[3] = {NAN, 0, 0}, fast[3] = {0, 0, -900};
        check(f.step(aside, falls, 1500, vel) == Do::STEER && vel[0] < 0, "beside them: brought back as it falls");
        check(f.step(bad, falls, 1600, vel) == Do::LEAVE, "a bad place is left");
        check(f.step(near2, fast, 1700, vel) == Do::STEER && vel[2] == -longfall::kTopMps, "a bad speed is cut");
    }
    printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
    return fails ? 1 : 0;
}
