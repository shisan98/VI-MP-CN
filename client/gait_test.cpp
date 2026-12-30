// gait_test: the gait from the buttons and the speed, and a running copy's order horizon (gait.h), no game.
#include "gait.h"
#include "turns.h"

#include <cstdio>
#include <initializer_list>

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

int main() {
    using namespace gait;
    check(!standingJumpLifts(0) && !standingJumpLifts(79) && standingJumpLifts(80), "the take-off keeps its own rise");
    check(standingJumpHeld(true, false, 0, 900) && standingJumpHeld(true, false, 0, 1399), "a standing jump is held until it lands");
    check(!standingJumpHeld(true, true, 0, 900) && !standingJumpHeld(false, false, 0, 900), "let go: landed, or it never jumped");
    check(!standingJumpHeld(true, false, 1.5f, 900) && !standingJumpHeld(true, false, 0, 1400), "let go: its player walks, or too long");
    check(!runJumpDue(0, 0) && !runJumpDue(0.02f, 449), "a running copy waits for its player to leave the ground");
    check(runJumpDue(0.021f, 0) && runJumpDue(-0.5f, 450), "it jumps when its player rises, or after 450 ms");
    check(!runJumpStale(500) && runJumpStale(700), "a jump it could not play in time is not played late");
    check(standingJumpGain(0) == 10 && standingJumpGain(3) * 3 == 1.5f, "bounded horizontal jump correction");
    check(standingJumpVz(0.25f, -0.4f) > 0, "late takeoff can still rise as sender starts descending");
    check(standingJumpVz(0.0f, 0.0f) == 0, "no lift at a matched apex");
    check(standingJumpVz(-0.2f, -1.0f) < -1.0f, "high copy catches up on descent");
    check(standingJumpVz(10, 10) == 5 && standingJumpVz(-10, -10) == -8, "bounded vertical corrections");
    check(fromInput(RUN, 5.4f, false) == SPRINT, "5.4 m/s said run (the staging log): a sprint");
    check(fromInput(RUN, 3.9f, true) == SPRINT, "sprint held at 3.9 m/s: a sprint");
    check(fromInput(RUN, 3.9f, false) == RUN, "3.9 m/s without the button: a run");
    check(fromInput(WALK, 1.5f, true) == WALK, "sprint held but walking pace: a walk");
    check(fromInput(WALK, 3.0f, false) == RUN, "said walk at 3 m/s: a run");
    check(fromInput(SPRINT, 2.0f, false) == SPRINT, "never lowered");
    check(fromInput(STILL, 0.2f, true) == STILL, "standing: as said");
    check(horizon(5.5f) == 44.0f, "a sprint looks 44 m ahead");
    check(horizon(0.8f) == kMinHorizonM, "a slow walk still looks 8 m ahead");
    check(horizon(5.5f) - 2 * 3.0f * 5.5f > 2.0f, "two renewals (every 3 s) come before the end of the first order");
    check(renewWhenLeft(16.5f) > 6.5f && renewWhenLeft(16.5f) < 6.7f, "renewed with 40 % left");
    {
        // A sprint at 5.5 m/s: how often a new order goes (along the way, from one renewal to the next).
        float h = horizon(5.5f), used = h - renewWhenLeft(h);
        float s = used / 5.5f;
        check(s > 1.7f, "a sprint renews its order every ~1.8 s, not every ~1.3 s");
    }
    check(blendFor(5.0f) > 1.85f && blendFor(5.0f) < 1.95f, "a run at 5.0 m/s is held at its own pace, not a sprint's");
    check(blendFor(5.55f) > 1.95f && blendFor(5.55f) < 2.0f, "so is a sprint at 5.55 m/s");
    check(blendFor(7.2f) == 3.0f && blendFor(9.0f) == 3.0f, "the top pace only at the top speed");
    check(blendFor(0.0f) == 0.0f && blendFor(0.2f) == 0.3f && blendFor(NAN) == 0.0f, "standing, crawling, no speed");
    {
        bool rises = true;
        for (float v = 0.6f; v < 7.2f; v += 0.05f) rises = rises && blendFor(v + 0.05f) > blendFor(v);
        check(rises, "a faster player always gets a faster pace");
    }
    check(orderPace(0.5f, WALK, true) == 3.0f && orderPace(0.5f, SPRINT, true) == 3.0f, "a start into a run is ordered at the top pace");
    check(orderPace(1.9f, SPRINT, false) == 1.9f, "an order renewed on the way keeps the pace");
    check(orderPace(0.5f, RUN, false) == kRunOrder, "a run stays a run while its player slows");
    check(startsRunning(0.0f, 0.3f, 0.7f, RUN), "a start into a run is known from the gait, before the speed");
    check(startsRunning(0.0f, 0.8f, 2.4f, WALK), "faster than any walk: a run");
    check(!startsRunning(0.0f, 1.4f, 1.4f, WALK), "a walk is not ordered as a run");
    check(!startsRunning(4.8f, 5.0f, 5.0f, SPRINT), "a copy at speed is not setting off");
    check(catchPace(5.0f, 0.5f) < 5.4f && catchPace(5.0f, 2.0f) > 7.2f, "a small gap is closed gently, 2 m at the top pace");
    check(walkCap(1.4f, 0.3f, 1.25f) < 1.8f && walkCap(1.4f, 1.0f, 1.25f) > 2.0f, "a walk well behind goes half as fast again");
    check(leaves(0.0f, 0.2f, 0.7f) && !leaves(0.0f, 0.4f, 0.2f) && !leaves(1.4f, 0.4f, 0.9f), "a standing copy leaves with the newest pose");
    check(easesInPlace(0.0f, 0.0f) && !easesInPlace(0.0f, 0.4f) && !easesInPlace(0.2f, 0.0f), "eased to its spot only while its player stands");
    check(lettingGo(STILL, 3.8f, 0, false) && lettingGo(RUN, 4.0f, 6, true) && !lettingGo(RUN, 5.0f, 0, false), "a player lets go of the stick: its gait, or it slows down");
    {
        // Speeds every 60 ms, the newest last, as lettingGo sees them.
        const auto goes = [](std::initializer_list<float> v) {
            Peaks p;
            int ago = static_cast<int>(v.size() - 1) * 60;
            for (float s : v) p.add(ago, s), ago -= 60;
            const float* e = v.end();
            return lettingGo(RUN, e[-1], (e[-3] - e[-1]) / 0.12f, slowsDown(p, e[-1]));
        };
        check(!goes({3.8f, 3.9f, 3.8f, 3.9f, 3.0f}) && !goes({3.9f, 3.8f, 3.9f, 3.0f, 3.3f}), "a runner's step is no stop (recorded)");
        check(!goes({5.6f, 6.1f, 5.4f, 5.1f, 5.7f, 5.2f}), "nor a sprinter's");
        check(goes({5.5f, 5.5f, 5.5f, 5.3f, 4.9f, 4.6f, 4.2f, 3.9f}), "a stop at 6 m/s2 is, about 0.3 s into it");
        check(goes({5.5f, 5.5f, 5.5f, 3.2f}), "a hard stop is at once");
        check(easedPace(7.0f, 5.0f, 4.6f) == 4.6f && easedPace(4.0f, 5.0f, 4.6f) == 4.0f && easedPace(7.0f, 5.0f, 1.0f) == 3.0f,
              "until it is known, the copy only drops to its player's pace");
        check(lettingGo(RUN, 0.2f, 0, false), "and so is a player who stands");
    }
    check(placesAtNewest(5.5f, 5.4f, 1.4f), "a running copy is placed at its player's newest pose");
    check(!placesAtNewest(5.5f, 1.0f, 1.0f) && !placesAtNewest(1.4f, 1.4f, 0.3f) && !placesAtNewest(5.5f, 5.5f, 9.0f), "not when its player stops, walks or was moved");
    check(!brakeNow(5.0f, 3.0f, true) && brakeNow(5.0f, 2.4f, true) && brakeNow(5.0f, 2.4f, false), "a copy brakes once its own way to stop is all that is left");
    check(!goesOn(4.0f, 3.6f, RUN, 5.0f) && goesOn(4.0f, 3.0f, RUN, 0.0f), "one uneven pose does not end a brake");
    check(goesOn(1.75f, 1.75f, WALK, 0.2f) && !goesOn(2.5f, 2.5f, WALK, 5.0f), "a run that became a walk ends the brake, once its pace is steady");
    check(!goesOn(1.75f, 1.75f, STILL, 0.2f), "a player letting go does not");
    check(brakeNow(1.7f, 0.9f, true) && !brakeNow(0.8f, 0.1f, true), "a walk brakes as soon as its player lets go, a crawl does not");
    check(!brakeNow(2.2f, 0.1f, false), "a run slowing down to a walk is not stopped");
    check(brakeTooLate(4.86f, 0.53f) && brakeTooLate(2.5f, 0.09f) && brakeTooLate(5.5f, -0.4f), "a spot it cannot stop at, or that it ran past, is no order to stop");
    check(!brakeTooLate(4.8f, 1.9f) && !brakeTooLate(2.9f, 0.7f) && !brakeTooLate(0.6f, -0.1f), "one that brakes in time is left to it, and one that hardly moves");
    check(!orderDead(0.0f, 700, true) && orderDead(0.0f, 1400, true), "a copy setting off has time to turn and go");
    check(orderDead(0.0f, 700, false) && !orderDead(1.0f, 5000, false), "an order that no longer moves a copy is given again");
    check(goToRepeats(200, 0.05f) && !goToRepeats(200, 1.0f) && !goToRepeats(1400, 0.05f), "a go-to its spot is not asked again at once");
    check(walkStart(0.35f, 0.0f, 0.5f, 0.8f) == kWalkStart && walkStart(0.7f, 1.3f, 1.4f, 1.4f) == 0.7f, "a walk sets off at a walk's pace, then goes at its own");
    {
        const float back[2] = {0.0f, -1.0f}, with[2] = {0.0f, 1.0f}, still[2] = {0.0f, 0.0f}, north[2] = {0.0f, 3.4f};
        check(ownAlong(back, north) == 0.0f && ownAlong(with, north) == 1.0f, "a copy that walks the other way has not set off");
        check(ownAlong(back, still) == 1.0f, "its player stands: its own speed");
        check(walkStart(0.57f, ownAlong(back, north), 1.1f, 1.3f) == kBriskStart, "it sets off at a walk's pace too");
    }
    check(tooSoonToTell(0.6f, 100, false) && !tooSoonToTell(1.1f, 100, false), "a walk's first order waits for its pace");
    check(!tooSoonToTell(0.6f, 100, true) && !tooSoonToTell(0.6f, 300, false) && !tooSoonToTell(0.0f, 0, false), "not a run's, not a slow walk's for long, none while its player stands");
    check(walkStart(0.3f, 0.0f, 0.1f, 0.1f) == 0.3f, "a copy whose player stands is not sent off");
    check(walkStart(0.35f, 0.0f, 0.5f, 1.2f) == kBriskStart && kBriskStart >= kRunOrder && walkStartBlend(0.8f) == kWalkStart, "a brisk walk sets off with the game's quick start, a slow one does not");
    check(orderTooSlow(0.6f, 1.9f) && !orderTooSlow(1.9f, 3.0f) && !orderTooSlow(-1.0f, 3.0f), "only a walk's order is given again for more pace");
    check(orderPace(0.8f, WALK, false) == 0.8f, "walking keeps its pace");
    check(orderSpeed(0.8f, RUN) == 4.0f && orderSpeed(0.8f, SPRINT) == 6.5f, "look past acceleration");
    check(orderSpeed(7.0f, SPRINT) == 7.0f, "do not shorten a faster sprint");
    {
        // A walk at 1.4 m/s and its turns (turns.h).
        using namespace turns;
        const float north[2] = {0.0f, 1.4f}, south[2] = {0.0f, -1.4f}, east[2] = {1.4f, 0.0f}, slight[2] = {0.2f, 1.4f};
        const float up[2] = {0.0f, 1.0f}, none[2] = {0.0f, 0.0f}, bad[2] = {NAN, NAN};
        check(newestLeads(north, south) && newestLeads(north, east) && !newestLeads(north, slight), "the newest pose leads once it goes another way");
        check(!newestLeads(north, none) && !newestLeads(none, south) && !newestLeads(north, bad), "not when its player stands, nor on a bad pose");
        check(leavesOrder(up, south, 60) && leavesOrder(up, east, 200) && !leavesOrder(up, slight, 200), "a turned player gets a new order at once");
        check(!leavesOrder(up, south, 59) && !leavesOrder(up, none, 200) && !leavesOrder(up, bad, 200), "not one every frame, none for a player who stands");

        const Way on = wayTo(none, north);
        check(near(on.mps, 1.4f) && near(on.dir[1], 1.0f) && !on.bends, "on its spot: its player's own way and pace");
        const float right[2] = {1.0f, 0.0f}, behind[2] = {0.0f, 1.0f}, ahead[2] = {0.0f, -5.0f}, farOff[2] = {30.0f, 0.0f};
        const Way side = wayTo(right, north);
        check(side.bends && side.dir[0] > 0.3f && side.dir[1] > 0.8f && side.mps > 1.4f, "1 m to the side: it closes in while it goes on");
        check(!wayTo(behind, north).bends && near(wayTo(behind, north).mps, 2.0f), "1 m behind: straight on, faster");
        check(near(wayTo(farOff, north).mps, gait::kWalkCatchFar * 1.4f), "never faster than a walk catches up");
        check(near(std::hypot(wayTo(ahead, north).dir[0], wayTo(ahead, north).dir[1]), 1.0f), "far ahead: still a way");
        const float level[2] = {0.0f, -1.4f / kCloseGain};
        check(near(wayTo(level, north).dir[1], 1.0f) && near(wayTo(level, north).mps, kSlowest * 1.4f), "ahead by just its player's pace: slowly on, its player's way");
        check(wayTo(right, none).mps == 0.0f && wayTo(right, bad).mps == 0.0f && !wayTo(bad, north).bends, "its player stands, or a bad pose: no way of its own");

        const float before[2] = {0.0f, 1.2f}, past[2] = {0.0f, -0.3f};
        check(shortOfCorner(up, before, south, 1.4f), "its player turned back 1.2 m on: the copy walks to the corner first");
        check(!shortOfCorner(up, past, south, 1.4f), "at the corner it turns");
        check(!shortOfCorner(up, before, north, 1.4f) && !shortOfCorner(up, before, south, 0.0f) && !shortOfCorner(up, before, none, 1.4f),
              "no corner without a turn back, a copy that stands or a player who does");

        check(near(walkLimit(1.4f, 0.0f), 1.4f) && walkLimit(1.4f, 1.0f) > 2.3f && walkLimit(1.4f, 9.0f) < 3.5f, "the limit grows with the gap, up to a top");
        check(near(walkLimit(1.4f, -9.0f), kSlowest * 1.4f), "ahead it slows, it does not stop");
        check(near(slowTo(3.5f, 1.4f, false), 0.4f) && slowTo(1.6f, 1.4f, false) == 1.0f, "out of a pivot at 3.5 m/s: back to its limit; a step's own swing is left");
        check(slowTo(3.5f, 1.4f, true) == 1.0f && slowTo(0.0f, 1.4f, false) == 1.0f && slowTo(NAN, 1.4f, false) == 1.0f, "not one about to turn, nor on a bad speed");
        check(slowTo(3.5f, 0.0f, false) > 0.14f, "never stopped dead");
        // Its player raised a weapon out of a run (aimStops).
        const float runs[2] = {5.5f, 0}, walks[2] = {1.4f, 0}, stands[2] = {0, 0}, far[2] = {3.0f, 0}, there[2] = {0.2f, 0}, over[2] = {-1.0f, 0};
        check(!aimStops(runs, stands, far), "3 m to go: it runs on");
        check(aimStops(runs, stands, there) && aimStops(runs, stands, over), "at its player's spot or past it: stopped");
        check(!aimStops(runs, runs, there), "its player still runs");
        check(!aimStops(walks, stands, over), "a walk ends by itself");
        const float odd[2] = {NAN, 0};
        check(!aimStops(odd, stands, there), "not on a bad speed");
    }
    {
        // Its player walks about in curves: a turn is not a new order for a copy that has not left yet.
        check(leaveToSetOff(0.0f, 300, 0.95f) && leaveToSetOff(0.1f, 1300, 0.3f), "not left yet, its player turned a little: left to set off");
        check(!leaveToSetOff(0.0f, 300, 0.0f), "its player turned right round: told again");
        check(!leaveToSetOff(0.0f, 1301, 0.95f) && !leaveToSetOff(0.8f, 300, 0.95f), "too long, or already going: told again");
        // The copy takes 0.6 s from the last order to move; its player turns 60 degrees a second.
        auto leftAfter = [](bool wait) {
            float way = 0, turned = 0;
            uint64_t at = 0;
            for (uint64_t t = 16; t < 5000; t += 16) {
                way = static_cast<float>(t) * 0.06f;
                const float c = std::cos((way - turned) * 0.0174533f);
                if (t - at >= 600) return t;
                if (c < std::cos(8 * 0.0174533f) && !(wait && leaveToSetOff(0, t - at, c))) at = t, turned = way;
            }
            return uint64_t{0};
        };
        check(leftAfter(false) == 0 && leftAfter(true) > 0 && leftAfter(true) < 700, "it leaves, where it stood for good");

        // Storey: its player on a car's roof, 2.2 m up. held: that car is here too.
        auto roof = [](bool held, float up, float beside, float vz, int& puts) {
            Storey s;
            float z = 0;
            uint64_t back = 0;
            puts = 0;
            for (uint64_t now = 1000; now < 16000; now += 20) {
                const float pose[3] = {10, 20, up}, off[3] = {beside, 0, up - z};
                if (s.step(pose, off, vz, now)) z = up, ++puts, back = now;
                if (!held && back && now - back > 400) z = 0;
            }
            return z;
        };
        int puts = 0;
        check(roof(true, 2.2f, 0.1f, 0, puts) == 2.2f && puts == 1, "put on the roof, once");
        check(roof(true, -1.3f, 0.1f, 0, puts) == -1.3f && puts == 1, "and down from one");
        check(roof(false, 2.2f, 0.1f, 0, puts) == 0 && puts == 2, "no roof here: tried twice, then left alone");
        roof(true, 0.5f, 0.1f, 0, puts), check(puts == 0, "a step is not a storey");
        roof(true, 2.2f, 2.0f, 0, puts), check(puts == 0, "it is not there yet");
        roof(true, 2.2f, 0.1f, 3, puts), check(puts == 0, "its player still goes up");
        roof(true, NAN, 0.1f, 0, puts), check(puts == 0, "no height");
        {
            Storey s;
            const float a[3] = {0, 0, 2}, b[3] = {5, 0, 2}, off[3] = {0, 0, 2};
            int n = 0;
            for (uint64_t now = 1000; now < 9000; now += 20) n += s.step(a, off, 0, now);
            check(n == 2, "left alone there");
            for (uint64_t now = 9000; now < 17000; now += 20) n += s.step(b, off, 0, now);
            check(n == 4, "tried again elsewhere");
        }

        // RunKick: a copy needs 1.5 s to get into a run (still slow after 1.4 s in the log), and is put at its player's place, standing, past 8 m.
        // From such a placing on, its player at full speed.
        auto sprint = [](float mps, bool kick, int& places) {
            RunKick k;
            float at = 0, player = 0, own = 0, worst = 0;
            uint64_t since = 0;
            places = 0;
            for (uint64_t now = 1000; now < 9000; now += 20) {
                const float sp = mps;
                player += sp * 0.02f;
                since += 20;
                own = since >= 1500 ? 7.2f : 0.8f;
                if (player < at) own = sp;
                at += own * 0.02f;
                if (kick && k.due(true, own, sp, sp, player - at, now)) since = 1500;
                if (player - at > 8.f) {
                    at = player, ++places, since = kick ? 1500 : 0;
                    if (kick) k.given(now);
                }
                if (now > 3000) worst = std::fmax(worst, player - at);
            }
            return worst;
        };
        int put = 0;
        check(sprint(7.0f, false, put) > 7.f && put >= 5, "without it a sprint is one placing after another");
        check(sprint(5.5f, false, put) < 7.f && put <= 1, "a slower run gets over it");
        check(sprint(7.0f, true, put) < 3.f && put == 0, "with it the copy keeps up");
        RunKick kick;
        check(!kick.due(false, 0.5f, 7, 7, 4, 1000), "nothing without an order to run");
        check(!kick.due(true, 0.5f, 3, 7, 4, 1000) && !kick.due(true, 0.5f, 7, 0.2f, 4, 1000), "nor when its player only sets off or stops");
        check(!kick.due(true, 0.5f, 7, 7, 1, 1000) && !kick.due(true, 5, 7, 7, 4, 1000) && !kick.due(true, NAN, 7, 7, 4, 1000), "nor when it is near or runs");
        check(kick.due(true, 0.5f, 7, 7, 3, 1000) && !kick.due(true, 0.5f, 7, 7, 3, 2000) && kick.due(true, 0.5f, 7, 7, 3, 2500), "at most every 1.5 s");
        check(!kick.looks(2600) && kick.looks(3000) && !kick.looks(3100), "looked at once, half a second on");

        // SlowRun: what the two copies did, and what must not count.
        auto run = [](SlowRun& s, float own, float player, uint64_t from, uint64_t ms, int out[3], bool told = true) {
            for (uint64_t t = from; t < from + ms; t += 16) ++out[s.step(told, own, player, t)];
        };
        int n[3] = {};
        SlowRun slow;
        run(slow, 2.7f, 5.5f, 1000, 5200, n);
        check(n[SlowRun::REST] == 0, "not judged while it gets going");
        run(slow, 2.7f, 5.5f, 6200, 400, n);
        check(n[SlowRun::REST] == 1 && n[SlowRun::REMAKE] == 0 && near(slow.ownMps, 2.7f) && near(slow.playerMps, 5.5f), "4 s at half its player's speed: rested");
        run(slow, 2.7f, 5.5f, 6600, 4200, n);
        check(n[SlowRun::REST] == 1 && n[SlowRun::REMAKE] == 1, "still slow 4 s later: made again");
        run(slow, 2.7f, 5.5f, 10800, 40000, n);
        check(n[SlowRun::REMAKE] == 1, "once a minute at most");
        int k[3] = {};
        SlowRun fine, stuck, brief, helped;
        run(fine, 5.0f, 5.5f, 1000, 30000, k);
        run(stuck, 0.2f, 5.5f, 1000, 30000, k);
        for (uint64_t t = 1000; t < 40000; t += 4000) run(brief, 2.7f, 5.5f, t, 3000, k);
        check(k[SlowRun::REST] == 0 && k[SlowRun::REMAKE] == 0, "one that keeps up, one held by a wall, or short runs: nothing");
        run(helped, 2.7f, 5.5f, 1000, 5400, k);
        run(helped, 5.5f, 5.5f, 6400, 9000, k);
        run(helped, 2.7f, 5.5f, 15400, 4000, k);
        check(k[SlowRun::REMAKE] == 0, "rested and running again: starts over");
        SlowRun odd;
        check(odd.step(true, NAN, 5, 1000) == SlowRun::NONE && odd.step(true, 3, NAN, 1016) == SlowRun::NONE, "not on a bad speed");
    }
    std::printf("gait_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
