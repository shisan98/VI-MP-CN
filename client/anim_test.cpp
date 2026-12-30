// anim_test: the pure decisions of anim.h (motion, the jump detector, boarding, seats, the new wire data), no game.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>

#include "anim.h"
#include "tumble.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(c)) {                                                               \
            ++g_failed;                                                           \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c);            \
        }                                                                         \
    } while (0)

using namespace anim;

static void motionTests() {
    MotionIn s;
    CHECK(motionOf(s) == M_IDLE);
    s.gait = 2;
    CHECK(motionOf(s) == M_RUN);
    s.falling = true;
    CHECK(motionOf(s) == M_FALL);
    s.jumping = true;
    CHECK(motionOf(s) == M_JUMP);
    s.swimming = true;
    CHECK(motionOf(s) == M_SWIM);
    s.climbing = true;
    CHECK(motionOf(s) == M_CLIMB);
    s.ragdoll = true;
    CHECK(motionOf(s) == M_RAGDOLL);
    s.inVehicle = true;
    CHECK(motionOf(s) == M_VEHICLE);
    s.dead = true;
    CHECK(motionOf(s) == M_DEAD);
    MotionIn w;
    w.gait = 9;
    CHECK(motionOf(w) == M_SPRINT);
    CHECK(std::string(motionName(M_CLIMB)) == "climb");
    CHECK(std::string(motionName(M_PARACHUTE)) == "parachute");
    MotionNode chute;
    chute.motion = M_PARACHUTE;
    chute.bits = MB_INJURED;
    MotionNode chuteBack;
    CHECK(readMotion(motionData(chute), chuteBack) && chuteBack == chute && (chuteBack.bits & MB_INJURED));
    // The chute open: its own bit, kept apart from the others and from a free fall.
    MotionNode open = chute;
    open.bits = MB_INJURED | MB_CHUTE_OPEN;
    MotionNode openBack;
    CHECK(readMotion(motionData(open), openBack) && openBack == open && (openBack.bits & MB_CHUTE_OPEN) && (openBack.bits & MB_INJURED));
    CHECK(open != chute && !(chuteBack.bits & MB_CHUTE_OPEN));
    // Under water: its own bit with the swim, apart from the ladder's and the duck's, and a swim without it stays one.
    MotionNode dive;
    dive.motion = M_SWIM;
    dive.bits = MB_UNDER;
    MotionNode diveBack;
    CHECK(readMotion(motionData(dive), diveBack) && diveBack == dive && (diveBack.bits & MB_UNDER));
    CHECK(!(diveBack.bits & (MB_LADDER | MB_DUCK)) && MB_UNDER != MB_LADDER && MB_UNDER != MB_CHUTE_OPEN);
    MotionNode surface;
    surface.motion = M_SWIM;
    MotionNode surfaceBack;
    CHECK(readMotion(motionData(surface), surfaceBack) && !(surfaceBack.bits & MB_UNDER) && surfaceBack != dive);
}

static void persistentTaskTests() {
    for (uint8_t phase : {1, 2}) {
        uint8_t stance = 4, chute = phase;
        uint32_t scenario = 0;
        forgetPersistentTasks(stance, chute, scenario);
        CHECK(stance == 0 && chute == 0); // same authoritative phase must start on the replacement
    }
    uint8_t stance = 5, chute = 0;
    uint32_t scenario = 0x12345678;
    forgetPersistentTasks(stance, chute, scenario);
    CHECK(stance == 0 && scenario == 0); // do not enter the already-playing branch
    stance = 6; // a ladder is not owned by the persistent-task reset
    forgetPersistentTasks(stance, chute, scenario);
    CHECK(stance == 6 && chute == 0 && scenario == 0);
}

static void jumpTests() {
    JumpDetector j;
    // Standing: nothing.
    CHECK(!j.step(1000, false, 0.f, true, false) && !j.held);
    // Rising fast on foot: a jump starts, the flag is held 300 ms after the last fast frame.
    CHECK(j.step(1050, false, 3.2f, true, false));
    CHECK(j.held);
    CHECK(!j.step(1100, false, 3.0f, true, false));  // the same jump
    CHECK(!j.step(1300, false, -1.f, true, false) && j.held);
    CHECK(!j.step(1401, false, -1.f, true, false) && !j.held);
    // Again within the rearm time (700 ms from 1050): not a new jump.
    CHECK(!j.step(1500, false, 3.0f, true, false));
    CHECK(!j.step(1900, false, 0.f, true, false) && !j.held);
    // After it: a new one, by IS_PED_JUMPING this time.
    CHECK(j.step(2000, true, 0.f, true, false));
    CHECK(j.bySpeed == 1 && j.byNative == 1);
    // In a vehicle or climbing, rising is no jump.
    JumpDetector k;
    CHECK(!k.step(1000, false, 8.f, false, false));
    CHECK(!k.step(1100, false, 8.f, true, true));
    // vz 0: IS_PED_JUMPING only.
    JumpDetector n;
    n.vz = 0;
    CHECK(!n.step(1000, false, 9.f, true, false));
    CHECK(n.step(1100, true, 0.f, true, false));
    // vzAir 1.2: a standing jump (IS_PED_JUMPING false, rising 1.8 m/s) counts only in the air; stairs do not.
    JumpDetector a;
    a.vzAir = 1.2f;
    CHECK(a.needsAirCheck(1.8f) && !a.needsAirCheck(1.0f) && !a.needsAirCheck(3.0f));  // 3.0 is a jump by vz anyway
    CHECK(!a.step(1000, false, 1.8f, true, false, false, false));  // climbing stairs: grounded
    CHECK(!a.step(1100, false, 1.8f, true, false, true, true));    // thrown up ragdolling
    CHECK(!a.step(1200, false, 1.0f, true, false, true, false));   // in the air but slow
    CHECK(a.step(1300, false, 1.8f, true, false, true, false) && a.bySpeed == 1);
    // Swimming wins the MOTION node, but EVENT_JUMP and the pose flag are determined separately.
    JumpDetector swimmer;
    swimmer.vzAir = 1.2f;
    CHECK(!swimmer.step(1000, false, 3.2f, true, false, false, false, true)); // fast ascent
    CHECK(!swimmer.step(1050, false, 1.8f, true, false, true, false, true));  // surface, in-air flag
    CHECK(!swimmer.held && swimmer.bySpeed == 0);
    CHECK(swimmer.step(1100, false, 3.2f, true, false)); // genuine land rise immediately after swimming
    JumpDetector waterEdge;
    CHECK(waterEdge.step(1000, true, 3.2f, true, false, false, false, true)); // native takeoff at water's edge
    CHECK(waterEdge.byNative == 1 && waterEdge.bySpeed == 0 && waterEdge.held);
    CHECK(!waterEdge.step(1200, false, 3.2f, true, false, false, false, true) && waterEdge.held);
    CHECK(!waterEdge.step(1300, false, 3.2f, true, false, false, false, true) && !waterEdge.held);
    JumpDetector off;  // default: off, as before
    CHECK(!off.step(1000, false, 1.8f, true, false, true, false));
    // Out of a car: the first frames on foot rise fast (10.8 m/s in a game), which is no jump for settleMs.
    JumpDetector car;
    CHECK(!car.step(1000, false, 0.f, false, false));   // seated
    CHECK(!car.step(1030, false, 10.8f, true, false));  // out: the ped moved up from the seat
    CHECK(!car.held && car.settledOut == 1 && car.bySpeed == 0);
    CHECK(car.step(1500, true, 0.f, true, false));      // IS_PED_JUMPING still counts at once
    CHECK(!car.step(1900, false, 0.f, true, false) && !car.held);
    CHECK(car.step(2300, false, 3.2f, true, false) && car.bySpeed == 1);  // 1300 ms after the seat: a jump again
    // Getting up from a ragdoll (15.5 m/s in a game): the caller unsettles while IS_PED_RAGDOLL says so.
    JumpDetector rag;
    rag.unsettle(5000);
    CHECK(!rag.step(5000, false, 0.f, true, false));
    rag.unsettle(5400);
    CHECK(!rag.step(5900, false, 15.5f, true, false) && rag.settledOut == 1);
    CHECK(rag.step(6400, false, 3.2f, true, false));  // 1000 ms after the last ragdoll frame
    // Never in a vehicle nor ragdolling: settled from the start, as before.
    JumpDetector fresh;
    CHECK(fresh.settled(0) && fresh.step(10, false, 3.2f, true, false));
}

static BoardIn entering(uint16_t net, int8_t seat, float dist) {
    BoardIn in;
    in.entering = true;
    in.enterNet = net;
    in.enterSeat = seat;
    in.vehExists = true;
    in.dist = dist;
    return in;
}

static void boardTests() {
    BoardParams k;
    {  // Near: the animation, held until it sits.
        BoardState s;
        BoardIn in = entering(7, -1, 4.f);
        BoardOut o = boardStep(k, s, in, 1000);
        CHECK(o.act == A_ENTER && o.veh == 7 && o.seat == -1 && o.hold && s.phase == P_BOARDING);
        o = boardStep(k, s, in, 2000);
        CHECK(o.act == A_NONE && o.hold);
        in.entering = false;
        in.seatedNet = 7;
        in.seatedSeat = -1;
        o = boardStep(k, s, in, 3000);  // its sender sits: ours still walks to it
        CHECK(o.act == A_NONE && o.hold);
        in.inTarget = in.inAny = true;
        o = boardStep(k, s, in, 3500);
        CHECK(o.act == A_DONE && !o.hold && s.phase == P_NONE);
    }
    {  // Far: no animation (the VEHICLE node seats it).
        BoardState s;
        CHECK(boardStep(k, s, entering(7, 0, 25.f), 1000).act == A_NONE);
        CHECK(s.phase == P_NONE);
    }
    {  // Too long: seated at once when its sender sits; cancelled when not.
        BoardState s;
        BoardIn in = entering(7, 0, 4.f);
        boardStep(k, s, in, 1000);
        in.entering = false;
        in.seatedNet = 7;
        in.seatedSeat = 0;
        BoardOut o = boardStep(k, s, in, 7001);
        CHECK(o.act == A_SEAT && o.seat == 0 && s.phase == P_NONE);
        // No new animation into the same car while it still sits there.
        o = boardStep(k, s, entering(7, 0, 4.f), 7100);
        CHECK(o.act == A_NONE);
        BoardState t;
        BoardIn e = entering(8, 1, 4.f);
        boardStep(k, t, e, 1000);
        o = boardStep(k, t, e, 7001);
        CHECK(o.act == A_CANCEL && t.phase == P_NONE);
    }
    {  // Its player sits and drives off: seated at once. Not for a car that moves before its player is in.
        BoardState s;
        BoardIn in = entering(7, 0, 4.f);
        boardStep(k, s, in, 1000);
        in.drivesOff = true;
        CHECK(boardStep(k, s, in, 1500).act == A_NONE && s.phase == P_BOARDING);
        in.entering = false;
        in.seatedNet = 7;
        in.seatedSeat = 0;
        in.drivesOff = false;
        CHECK(boardStep(k, s, in, 2000).act == A_NONE);
        in.drivesOff = true;
        BoardOut o = boardStep(k, s, in, 2500);
        CHECK(o.act == A_SEAT && o.seat == 0 && s.phase == P_NONE);
    }
    {  // Walks away from the car, or the car is gone.
        BoardState s;
        BoardIn in = entering(7, -1, 4.f);
        boardStep(k, s, in, 1000);
        in.dist = 16.f;
        CHECK(boardStep(k, s, in, 1500).act == A_CANCEL);
        BoardState t;
        BoardIn e = entering(7, -1, 4.f);
        boardStep(k, t, e, 1000);
        e.vehExists = false;
        CHECK(boardStep(k, t, e, 1200).act == A_CANCEL);
    }
    {  // Changes its mind: cancelled.
        BoardState s;
        BoardIn in = entering(7, -1, 4.f);
        boardStep(k, s, in, 1000);
        BoardIn none;
        none.vehExists = true;
        none.dist = 4.f;
        BoardOut o = boardStep(k, s, none, 1500);
        CHECK(o.act == A_CANCEL && !o.hold);
    }
    {  // The seat it tries changes: a new order to that seat.
        BoardState s;
        boardStep(k, s, entering(7, -1, 4.f), 1000);
        BoardOut o = boardStep(k, s, entering(7, 0, 4.f), 1200);
        CHECK(o.act == A_ENTER && o.seat == 0 && o.hold);
    }
    {  // Getting out: held until out and settled; too long: the old way.
        BoardState s;
        BoardIn in;
        in.inAny = true;
        BoardOut o = boardStep(k, s, in, 1000);
        CHECK(o.act == A_LEAVE && o.hold && s.phase == P_LEAVING);
        CHECK(boardStep(k, s, in, 2000).hold);
        in.inAny = false;
        CHECK(boardStep(k, s, in, 2500).hold);
        o = boardStep(k, s, in, 3100);
        CHECK(o.act == A_DONE && !o.hold);
        BoardState t;
        BoardIn stuck;
        stuck.inAny = true;
        boardStep(k, t, stuck, 1000);
        CHECK(boardStep(k, t, stuck, 5001).act == A_LEAVE_FAIL);
        // Then the old way: no new animated exit while it is still in.
        CHECK(boardStep(k, t, stuck, 5100).act == A_NONE && t.phase == P_NONE);
        stuck.inAny = false;
        boardStep(k, t, stuck, 6000);
        CHECK(!t.leaveGaveUp);
    }
    {  // It sits on while its player walks away: taken out to them, not 4 s later the old way. A normal exit is left alone.
        BoardState s;
        BoardIn in;
        in.inAny = true;
        CHECK(boardStep(k, s, in, 1000).act == A_LEAVE);
        in.awayM = 2.2f;
        CHECK(boardStep(k, s, in, 3300).hold);  // out by now, most of the time
        in.awayM = 6.f;
        CHECK(boardStep(k, s, in, 3500).act == A_NONE && s.phase == P_LEAVING);
        BoardOut o = boardStep(k, s, in, 3601);
        CHECK(o.act == A_BAIL && !o.hold && s.phase == P_NONE && std::strcmp(o.why, "its player walked off") == 0);
        BoardState seated;  // its player still sits there (only the key was pressed): never taken out
        in.leaving = true;
        in.seatedNet = 9;
        boardStep(k, seated, in, 1000);
        CHECK(boardStep(k, seated, in, 4000).act == A_NONE);
    }
    {  // MB_LEAVING: the copy starts getting out while its player still sits there, and is not seated back meanwhile.
        BoardState s;
        BoardIn in;
        in.inAny = true;
        in.seatedNet = 9;
        CHECK(boardStep(k, s, in, 1000).act == A_NONE && s.phase == P_NONE);  // seated, no bit: nothing
        in.leaving = true;
        BoardOut o = boardStep(k, s, in, 1100);
        CHECK(o.act == A_LEAVE && o.hold && s.phase == P_LEAVING && std::strcmp(o.why, "getting out") == 0);
        in.inAny = false;                       // the copy is out before its player's VEHICLE node says so
        CHECK(boardStep(k, s, in, 1800).hold);
        CHECK(boardStep(k, s, in, 2600).hold && s.phase == P_LEAVING);  // past settleMs, still held: seatedNet is 9
        in.seatedNet = 0;
        in.leaving = false;
        CHECK(boardStep(k, s, in, 2700).act == A_DONE);
    }
    {  // MB_LEAVING dropped while its player still sits (it did not get out): back in, the usual seating.
        BoardState s;
        BoardIn in;
        in.inAny = true;
        in.seatedNet = 9;
        in.leaving = true;
        CHECK(boardStep(k, s, in, 1000).act == A_LEAVE);
        in.inAny = false;
        in.leaving = false;
        BoardOut o = boardStep(k, s, in, 1500);
        CHECK(o.act == A_DONE && s.phase == P_NONE && std::strcmp(o.why, "got back in") == 0);
    }
}

// The slide of 2026-12-26 (tumble.h): 48 m/s, still after 4.3 s. The copy's ground holds it back more than its player's.
static void tumbleTests() {
    auto slide = [](bool pulled, bool obeys, uint32_t& places) {
        tumble::Roll r;
        r.start(1000);
        float at = 0, v = 48, pose = 0, worst = 0;
        for (uint64_t now = 1000; now < 5300; now += 33) {
            const float dt = 0.033f, player = std::max(0.f, 48.f - 11.2f * static_cast<float>(now - 1000) / 1000.f);
            pose += player * dt;
            v = std::max(0.f, v - 25.f * dt);
            at += v * dt;
            const float off[3] = {at - pose, 0, 0}, pv[3] = {player, 0, 0};
            float vel[3];
            if (pulled && tumble::Roll::fast(pv)) {
                const auto what = r.step(off, pv, now, vel);
                if (what == tumble::Do::PLACE) at = pose, v = vel[0];
                if (what == tumble::Do::STEER && obeys) v = vel[0];
            }
            worst = std::max(worst, std::fabs(at - pose));
        }
        places = r.places;
        return worst;
    };
    uint32_t places = 0;
    CHECK(slide(false, true, places) > 20.f);
    CHECK(slide(true, true, places) < 2.f && places == 0);
    CHECK(slide(true, false, places) < 30.f && places >= 1 && places <= 4);  // a push that does nothing: put there, now and then
    tumble::Roll r;
    r.start(1000);
    float vel[3];
    const float slow[3] = {2, 0, 0}, fast[3] = {20, 0, 0}, near0[3] = {0.4f, 0, 0}, far0[3] = {9, 0, 0}, bad[3] = {NAN, 0, 0};
    CHECK(!tumble::Roll::fast(slow) && tumble::Roll::fast(fast));
    CHECK(r.step(near0, fast, 3000, vel) == tumble::Do::LEAVE);
    CHECK(r.step(bad, fast, 3000, vel) == tumble::Do::LEAVE);
    CHECK(r.step(far0, fast, 3000, vel) == tumble::Do::PLACE && vel[0] == 20.f);
    CHECK(r.step(far0, fast, 3100, vel) == tumble::Do::STEER && vel[0] == 8.f);  // put there a moment ago: pulled, 12 m/s at most
}

// Copies that fell through the map (tumble.h, Freeroam 2026-12-26): put, still standing, at the height of one who lies.
// A copy that lies or gets up away from its player, who stands by then (Freeroam, 2026-12-26).
static void besideTests() {
    using namespace tumble;
    for (float start : {0.7f, 2.2f, 2.7f, 7.9f})
        for (int ms : {8, 16, 33}) {
            Glide g;
            float off = start, top = 0;
            uint64_t now = 1000, near = 0;
            for (; now < 6000; now += ms) {
                const float go = g.step(off, 0.8f, 0.1f, now);
                CHECK(go >= 0 && go <= off);
                top = std::max(top, go * 1000.f / ms);
                off -= go;
                if (!near && off < 0.3f) near = now - 1000;
            }
            CHECK(near && near < (start < 3 ? 1300u : 2200u));
            CHECK(off < 0.06f && std::fabs(g.wentM + off - start) < 0.01f);
            CHECK(top <= 2.01f * (1.f + start));  // (the first frame is taken for 16 ms)
        }
    Glide g;
    CHECK(g.step(2, 0, 1.5f, 1000) == 0);  // its player walks off
    CHECK(g.step(2, 2, 0, 1016) == 0);     // on another floor
    CHECK(g.step(9, 0, 0, 1032) == 0);     // too far: that is for a placing
    CHECK(g.step(NAN, 0, 0, 1048) == 0 && g.wentM == 0);

    // Lying: it obeys its speed, or something holds it.
    for (bool held : {false, true}) {
        Roll r;
        r.start(1000);
        float off = 2.2f;
        int pushes = 0;
        for (uint64_t now = 1000; now < 9000; now += 16) {
            const float at[3] = {off, 0, 0};
            float v[3];
            if (!r.nearer(at, now, v)) continue;
            ++pushes;
            CHECK(v[0] < 0 && v[0] >= -Roll::kNearerMps - 0.001f && v[1] == 0 && v[2] == 0);
            if (!held) off += v[0] * 0.05f;
        }
        CHECK(pushes > 5 && pushes <= 31);  // for a moment, and no more
        CHECK(held ? off == 2.2f : off < kOffM);
    }
}

static void groundTests() {
    using namespace tumble;
    CHECK(std::fabs(standZ(3.4f, true, 3.27f) - 4.22f) < 0.001f);   // its player lies: stood on the ground there
    CHECK(standZ(4.22f, true, 3.27f) == 4.22f);                     // its player stands: as told
    CHECK(standZ(9.0f, true, 3.27f) == 9.0f);                       // thrown up: as told
    CHECK(std::fabs(standZ(3.1f, true, 3.27f) - 4.22f) < 0.001f);   // lying on a slope, a little under the ground found
    CHECK(standZ(-20.f, true, 3.27f) == -20.f);                     // that ground is a floor above
    CHECK(standZ(3.4f, false, 0) == 3.4f && standZ(3.4f, true, NAN) == 3.4f);
    Sunk s;
    CHECK(!s.due(3.4f, 4.22f, 0, 1000));   // it lies, its player stands
    CHECK(!s.due(2.0f, 4.22f, -8, 1000));  // its player falls: on its way
    CHECK(!s.due(NAN, 4.22f, 0, 1000));
    // A free fall under the map: told within 0.6 s and 2 m, not after 46 m.
    float worst = 0;
    uint64_t told = 0;
    for (uint64_t now = 1000; now < 4000 && !told; now += 20) {
        const float t = static_cast<float>(now - 1000) / 1000.f, z = 3.4f - 4.9f * t * t;
        worst = std::max(worst, 4.22f - z);
        if (s.due(z, 4.22f, 0, now)) told = now;
    }
    CHECK(told && told < 1600 && worst < 2.0f);
    CHECK(!s.due(-10.f, 4.22f, 0, told + 100) && s.due(-10.f, 4.22f, 0, told + kSunkMs));
}

static void seatTests() {
    CHECK(firstFreeSeat({false, false, false, false}) == -1);
    CHECK(firstFreeSeat({true, false, true, false}) == 0);
    CHECK(firstFreeSeat({true, true, true, false}) == 2);
    CHECK(firstFreeSeat({true, true}) == -2);
    CHECK(firstFreeSeat({false, false}, -1) == 0);
    CHECK(firstFreeSeat({}) == -2);
}

static void wireTests() {
    MotionNode m;
    m.motion = M_SPRINT;
    m.bits = MB_DUCK | MB_ENTERING;
    m.enterNet = 0x1234;
    m.enterSeat = -1;
    std::vector<uint8_t> d = motionData(m);
    CHECK(d.size() == 5);
    MotionNode r;
    CHECK(readMotion(d, r) && r == m);
    CHECK(!readMotion({1}, r));
    CHECK(readMotion({4, 0}, r) && r.motion == M_JUMP && r.enterNet == 0);
    CHECK(!r.hasT);
    // 0.2.8: the time of the pose it goes with, after the 5 bytes an older client reads.
    MotionNode timed = m;
    timed.t = 0xDEADBEEFu;
    timed.hasT = true;
    d = motionData(timed);
    CHECK(d.size() == 9);
    CHECK(readMotion(d, r) && r == m && r.hasT && r.t == 0xDEADBEEFu);
    CHECK(timed == m);  // the same state at another time is no change: no node is sent for it
    std::vector<uint8_t> old(d.begin(), d.begin() + 5);
    CHECK(readMotion(old, r) && r == m && !r.hasT);

    Controls c{-1.f, 0.5f, 1.f, 0.f};
    d = controlsData(c);
    CHECK(d.size() == 4 && static_cast<int8_t>(d[0]) == -127 && d[1] == 128 && d[2] == 255 && d[3] == 0);
    Controls rc;
    CHECK(readControls(d, rc) && std::fabs(rc.steer + 1.f) < 0.01f && std::fabs(rc.throttle - 0.5f) < 0.01f);
    CHECK(controlsData(Controls{3.f, 2.f, -1.f, 0.f})[0] == 127);
    // Backing up: a throttle under 0, in a byte of its own at the end, which an older reader leaves.
    d = controlsData(Controls{0.f, -1.f, 0.f, 0.f});
    CHECK((d == std::vector<uint8_t>{0, 0, 0, 0, 255}));
    CHECK(readControls(d, rc) && rc.throttle == -1.f && rc.brake == 0.f && !burnoutPedals(rc));
    CHECK(readControls({0, 0, 0, 0}, rc) && rc.throttle == 0.f);
    CHECK(readControls({0, 255, 0, 0, 0}, rc) && rc.throttle == 1.f);
    CHECK(controlsChanged(controlsData(Controls{0, -1.f, 0, 0}), controlsData(Controls{})));
    CHECK(controlsChanged(controlsData(Controls{}), controlsData(Controls{0, -1.f, 0, 0})));
    CHECK(!controlsChanged(controlsData(Controls{0, -1.f, 0, 0}), controlsData(Controls{0, -0.99f, 0, 0})));
    CHECK(!controlsChanged(controlsData(Controls{0.10f, 0.5f, 0, 0}), controlsData(Controls{0.11f, 0.51f, 0, 0})));
    CHECK(controlsChanged(controlsData(Controls{0.10f, 0.5f, 0, 0}), controlsData(Controls{0.30f, 0.5f, 0, 0})));
    CHECK(controlsChanged(controlsData(Controls{0, 0.5f, 0, 0}), controlsData(Controls{0, 0.5f, 0, 1.f})));

    Melee me;
    me.phase = 1;
    me.target = 3;
    me.weapon = 0xA2719263ull;
    me.pos[0] = 1.5f;
    me.pos[2] = -2.f;
    d = meleeData(me);
    CHECK(d.size() == 31);
    Melee rm;
    CHECK(readMelee(d, rm) && rm.phase == 1 && rm.target == 3 && rm.weapon == me.weapon && rm.pos[0] == 1.5f && rm.pos[2] == -2.f);
    CHECK(rm.action == 0);
    me.action = 0x6762E804u;
    d = meleeData(me);
    CHECK(d.size() == 31);
    CHECK(readMelee(d, rm) && rm.action == 0x6762E804u && rm.weapon == me.weapon && rm.pos[2] == -2.f);
    d.resize(23);  // what an older reader looks at
    CHECK(readMelee(d, rm) && rm.action == 0 && rm.target == 3);
    CHECK(readMelee({0, 0, 0}, rm) && rm.phase == 0 && rm.target == 0);
    CHECK(!readMelee({1}, rm));
}

// motionDue: a node waits until the timeline reaches its moment; one that waited too long is played anyway.
static void timelineTests() {
    std::deque<TimedMotion> q;
    MotionNode a, b, shown;
    a.motion = M_RAGDOLL;
    b.motion = M_IDLE;
    b.bits = MB_DUCK;
    q.push_back({1000, 50, a});
    q.push_back({1200, 60, b});
    CHECK(!motionDue(q, 900, 100, shown) && q.size() == 2);  // drawn before both: nothing yet
    CHECK(motionDue(q, 1000, 120, shown) && shown == a && q.size() == 1);
    CHECK(!motionDue(q, 1100, 140, shown) && shown == a);
    CHECK(motionDue(q, 1300, 160, shown) && shown == b && q.empty());
    // The time wraps (u32 ms): 10 ms after the wrap is after 4294967290.
    q.push_back({4294967290u, 200, a});
    CHECK(motionDue(q, 10, 210, shown) && shown == a);
    // A clock far off: played after 1.5 s of waiting whatever its time says.
    q.push_back({50000, 300, b});
    CHECK(!motionDue(q, 1000, 1700, shown));
    CHECK(motionDue(q, 1000, 1801, shown) && shown == b);
    // An older sender: the newest pose we had when it came, else the shared clock then.
    CHECK(motionTime(a, true, 777, 999) == 777);
    CHECK(motionTime(a, false, 0, 999) == 999);
    MotionNode t = a;
    t.t = 555;
    t.hasT = true;
    CHECK(motionTime(t, true, 777, 999) == 555);
}

// A copy whose player is out of a car that goes fast is taken out at once; slower, it gets out with the animation.
void bailTests() {
    CHECK(!carFast(0.0f) && !carFast(4.0f) && carFast(4.1f));
    BoardParams k;
    BoardState s;
    BoardIn in;
    in.inAny = in.fast = in.vehExists = true;
    in.seatedNet = 7;
    CHECK(boardStep(k, s, in, 1000).act == A_NONE);
    in.leaving = true;  // the key: it rides on until its player is out
    CHECK(boardStep(k, s, in, 1100).act == A_NONE && s.phase == P_NONE);
    in.leaving = false;
    in.seatedNet = 0;
    in.drawnSeated = true;  // out by its VEHICLE node, drawn in the car still
    CHECK(boardStep(k, s, in, 1300).act == A_NONE && boardStep(k, s, in, 1300).hold);
    in.drawnSeated = false;
    BoardOut o = boardStep(k, s, in, 1400);
    CHECK(o.act == A_BAIL && !o.hold && s.phase == P_NONE);
    CHECK(boardStep(k, s, in, 1420).act == A_NONE);  // once
    CHECK(boardStep(k, s, in, 1600).act == A_LEAVE);  // it did not take: told to get out
    in.inAny = in.fast = false;
    BoardState t;
    t.bailAt = 1400;
    CHECK(boardStep(k, t, in, 1420).act == A_NONE && t.bailAt == 0);
    // Told to get out while the car was slow, and the car went off before it was: taken out too.
    BoardState u;
    in.inAny = true;
    CHECK(boardStep(k, u, in, 2000).act == A_LEAVE && u.phase == P_LEAVING);
    in.fast = true;
    CHECK(boardStep(k, u, in, 2300).act == A_BAIL && u.phase == P_NONE);
}

// MB_LEAVING goes on when the leave key goes down while we sit, for the game, and off once out or after holdMs.
void leaveSignalTests() {
    LeaveSignal l;
    CHECK(!l.step(1000, true, false, true));
    CHECK(l.step(1100, true, true, true));    // the key goes down while seated
    CHECK(l.step(1500, true, false, true));   // let go: still getting out
    CHECK(!l.step(2200, false, false, true));  // out: off
    LeaveSignal held;  // the key held from getting in: no edge while seated, no leave
    CHECK(!held.step(1000, false, true, true));
    CHECK(!held.step(1100, true, true, true));
    LeaveSignal chat;  // typed in the chat (the keyboard is not the game's): no leave
    CHECK(!chat.step(1000, true, false, false));
    CHECK(!chat.step(1100, true, true, false));
    CHECK(!chat.step(1200, true, true, true));  // still down, no new edge
    LeaveSignal stay;  // pressed, but it never got out: off after holdMs
    CHECK(stay.step(1000, true, true, true));
    CHECK(stay.step(5999, true, false, true));
    CHECK(!stay.step(6000, true, false, true));
    CHECK(stay.step(6100, true, true, true));  // pressed again: on again
    LeaveSignal blocked;  // the door against a tree: out 3.5 s after the key (in the game, 2026-12-18), on all along
    CHECK(blocked.step(1000, true, true, true));
    CHECK(blocked.step(4499, true, false, true));
    CHECK(!blocked.step(4500, false, false, true));
}

// A copy going down starts at its player's pose when it is off, and with its player's speed when that is fast.
void downTests() {
    DownStart d = downStart(0.3f, 0.5f);
    CHECK(!d.place && !d.thrown);  // a stumble on the spot: as before
    d = downStart(1.5f, 0.5f);
    CHECK(d.place && !d.thrown);
    d = downStart(0.2f, 9.0f);  // run over: thrown with its player's speed
    CHECK(!d.place && d.thrown);
    d = downStart(kDownPlaceM, kDownThrowMps);  // at the limits: neither
    {
        using G = GetUp;
        G g;
        g.start(1000, 5, 5);
        CHECK(g.step(1016, true, false, false, 5, 5) == G::WAIT);   // still lies
        CHECK(g.step(1100, false, false, false, 5, 5) == G::WAIT);  // between lying and getting up
        CHECK(g.step(1150, true, true, false, 5, 5) == G::WAIT && g.played);
        CHECK(g.step(2600, false, true, false, 5.5f, 5) == G::WAIT);  // the animation is left alone
        // Said to be over with its head half way up: left until the head is up, and a moment more.
        CHECK(g.step(2616, false, false, false, 5.5f, 5) == G::WAIT && g.step(3100, false, false, false, 5.5f, 5) == G::WAIT);
        CHECK(g.step(3116, false, false, true, 5.5f, 5) == G::STOOD);
        g.start(1000, 5, 5);
        CHECK(g.step(2000, false, true, true, 5, 5) == G::WAIT && g.step(2016, false, false, true, 5, 5) == G::WAIT);
        CHECK(g.step(2415, false, false, true, 5, 5) == G::WAIT && g.step(2416, false, false, true, 5, 5) == G::STOOD);
        g.start(1000, 5, 5);  // its head never comes up
        CHECK(g.step(2000, false, true, false, 5, 5) == G::WAIT && g.step(2016, false, false, false, 5, 5) == G::WAIT);
        CHECK(g.step(3515, false, false, false, 5, 5) == G::WAIT && g.step(3516, false, false, false, 5, 5) == G::STOOD);
        g.start(1000, 5, 5);  // never gets up
        CHECK(!g.played && g.step(3499, true, false, false, 5, 5) == G::WAIT && g.step(3500, true, false, false, 5, 5) == G::NONE);
        g.start(1000, 5, 5);
        CHECK(g.step(1016, false, false, true, 5, 5) == G::WAIT && g.step(1215, false, false, true, 5, 5) == G::WAIT);
        CHECK(g.step(1216, false, false, true, 5, 5) == G::NONE);  // it stands already
        g.start(1000, 5, 5);  // its player walks off
        CHECK(g.step(1500, false, true, false, 6.4f, 5) == G::WAIT && g.step(1600, false, true, false, 6.6f, 5) == G::LEFT);
        g.start(1000, 5, 5);
        CHECK(g.step(7499, false, true, false, 5, 5) == G::WAIT && g.step(7500, false, true, false, 5, 5) == G::LONG);
    }
    CHECK(!d.place && !d.thrown);
}

// A copy's parachute is asked for until the game says it is open, a few times at most, and its end is said once.
void chuteOpenTests() {
    using C = ChuteOpen;
    C c;
    CHECK(c.step(500, 0) == C::WAIT);  // not asked yet
    CHECK(c.frees(0.0f) && !c.frees(kChuteFarM));  // free fall: steered, unless far off
    CHECK(steer(-5.0f, 0.0f) == -5.0f && steer(-5.0f, 1.0f) < -5.0f && steer(-5.0f, -1.0f) > -5.0f);
    c.start(1000);
    CHECK(c.tries == 1 && c.step(1016, 0) == C::WAIT && c.step(999 + kChuteAgainMs, -1) == C::WAIT);
    CHECK(c.frees(0.0f) && c.frees(kChuteFarM - 1.0f) && !c.frees(kChuteFarM));  // falling by itself while it opens
    CHECK(c.step(1000 + kChuteAgainMs, 0) == C::ASK && c.tries == 2 && c.step(1016 + kChuteAgainMs, 0) == C::WAIT);
    CHECK(c.step(3000, 1) == C::OPEN && c.over && !c.frees(0.0f));
    CHECK(c.left(3000) == 0.0f);  // not held yet
    c.heldAt = 3000;
    CHECK(c.left(3000) == 1.0f && c.left(3000 + kChuteEaseMs / 2) == 0.5f && c.left(3000 + kChuteEaseMs) == 0.0f);
    CHECK(c.step(3016, 1) == C::WAIT && c.step(9000, 0) == C::WAIT);  // over: never asked again
    for (int open : {1, 2, 3}) {
        c.start(1000);
        CHECK(c.step(1050, open) == C::OPEN);
    }
    c.start(1000);
    int asked = 1;
    uint64_t now = 1000;
    C::Do d = C::WAIT;
    while (now < 20000 && d != C::REFUSED) {
        d = c.step(now += 50, -1);
        asked += d == C::ASK;
    }
    CHECK(d == C::REFUSED && asked == kChuteTries && now == 1000 + kChuteTries * kChuteAgainMs);
    CHECK(c.step(now + 5000, -1) == C::WAIT);
}

// A car shared as parked becomes driven traffic once someone drives it or it moves.
void parkedCarTests() {
    CHECK(!parkedCarDriven(false, 0.0f));
    CHECK(!parkedCarDriven(false, 0.9f));  // rocked by a bump
    CHECK(parkedCarDriven(false, 1.0f));
    CHECK(parkedCarDriven(true, 0.0f));    // its driver just got in
}
// A fighting copy walks back to its pose past the leash, and fights again only once it is close.
void meleeLeashTests() {
    CHECK(!meleeLeashed(false, 1.0f));
    CHECK(!meleeLeashed(false, kMeleeLeashM));
    CHECK(meleeLeashed(false, 1.6f));
    CHECK(meleeLeashed(true, 1.0f));   // walking back: not yet
    CHECK(!meleeLeashed(true, 0.5f));  // back: fights again
    // The fighting AI is only for a player whose moves never come (an older client), after a while.
    CHECK(!meleeAiFights(true, 60000));
    CHECK(!meleeAiFights(false, kMeleeAiAfterMs - 1));
    CHECK(meleeAiFights(false, kMeleeAiAfterMs));
    CHECK(meleeAtUsSafe(false, kMeleeSafeHealth + 1));
    CHECK(!meleeAtUsSafe(false, kMeleeSafeHealth));
    CHECK(!meleeAtUsSafe(false, 0));
    CHECK(meleeAtUsSafe(true, 1));  // proof against blows: shown to the last point of health
    CHECK(grabStops(false, 0) && !grabStops(true, 0) && !grabStops(true, 600) && grabStops(true, kGrabMaxMs));
}
int main() {
    meleeLeashTests();
    parkedCarTests();
    downTests();
    chuteOpenTests();
    bailTests();
    leaveSignalTests();
    timelineTests();
    motionTests();
    persistentTaskTests();
    jumpTests();
    boardTests();
    tumbleTests();
    groundTests();
    besideTests();
    seatTests();
    wireTests();
    std::printf("anim_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
