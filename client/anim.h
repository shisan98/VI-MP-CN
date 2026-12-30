// Animation sync: the pure decisions (no game calls), so anim_test.exe can check them without the game.
// vimp.cpp turns them into natives (docs/PROTOCOL.md: NODE_MOTION, NODE_CONTROLS, EVENT_MELEE).
//   - motion   : one exclusive movement state per player, sent beside the pose flags (which stay as they were).
//   - jump     : our own jump, from IS_PED_JUMPING or from how fast we rise on foot (IS_PED_JUMPING is not reliable).
//   - boarding : a remote player getting into or out of a vehicle with the animation (TASK_ENTER_VEHICLE /
//                TASK_LEAVE_VEHICLE), and when to stop waiting for it and seat it at once.
//   - seats    : the first free seat of a vehicle (jack guard).
//   - wire     : the bytes of the new node and event kinds.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace anim {

// ---- motion -------------------------------------------------------------------------------------
enum Motion : uint8_t {
    M_IDLE = 0, M_WALK = 1, M_RUN = 2, M_SPRINT = 3, M_JUMP = 4, M_FALL = 5, M_SWIM = 6, M_CLIMB = 7,
    M_RAGDOLL = 8, M_COVER = 9, M_VEHICLE = 10, M_DEAD = 11, M_PARACHUTE = 12,
};
constexpr int kMotionCount = 13;

inline const char* motionName(uint8_t m) {
    static const char* n[kMotionCount] = {"idle", "walk", "run", "sprint", "jump", "fall",
                                          "swim", "climb", "ragdoll", "cover", "vehicle", "dead", "parachute"};
    return m < kMotionCount ? n[m] : "?";
}

// What the game says about our ped this frame.
struct MotionIn {
    bool dead = false, inVehicle = false, ragdoll = false, climbing = false, swimming = false, cover = false;
    bool jumping = false;  // the jump detector's flag (IS_PED_JUMPING or rising fast)
    bool falling = false;
    int gait = 0;          // 0 still, 1 walk, 2 run, 3 sprint
};

// One state, the most telling first: dead over everything, then in a vehicle, ragdoll, climb, swim, jump, fall,
// then the gait.
inline uint8_t motionOf(const MotionIn& s) {
    if (s.dead) return M_DEAD;
    if (s.inVehicle) return M_VEHICLE;
    if (s.ragdoll) return M_RAGDOLL;
    if (s.climbing) return M_CLIMB;
    if (s.swimming) return M_SWIM;
    if (s.cover) return M_COVER;
    if (s.jumping) return M_JUMP;
    if (s.falling) return M_FALL;
    return static_cast<uint8_t>(s.gait < 0 ? 0 : s.gait > 3 ? 3 : s.gait);
}

// Persistent tasks belong to the materialized ped. Preserve the remote's desired
// MOTION / ACTIVITY nodes: they tell the next body whether it still needs a task.
inline void forgetPersistentTasks(uint8_t& stance, uint8_t& chute, uint32_t& scenario) {
    if (stance == 4 || stance == 5 || stance == 10 || stance == 11) stance = 0; // chute / scenario / emote / hands up
    chute = 0;
    scenario = 0;
}

// ---- jump detector ----------------------------------------------------------------------------
// A jump is IS_PED_JUMPING, or rising faster than `vz` m/s on foot (not swimming, climbing or in a vehicle). The flag is
// held `holdMs` after the last frame that said so, so the 20 Hz pose carries it; a new jump (the rising edge) only
// `rearmMs` after the last one started.
// Rising fast is not a jump for `settleMs` after the ped was in a vehicle, ragdolling or teleported (unsettle):
// getting out of a seat, getting up from a ragdoll and a teleport move the ped up at once (10.8, 15.5 and 30 m/s in a
// game on 2026-12-18), which the copies then played as a jump nobody made. IS_PED_JUMPING still counts then.
struct JumpDetector {
    float vz = 2.5f;          // 0: IS_PED_JUMPING only
    // vzAir: rising faster than this (1.2 m/s, as sixm's takeoff.rs) is also a jump, but only while the
    // ped is in the air and not ragdolling: a standing jump has IS_PED_JUMPING false and rises at 1.2-2.5 m/s, while
    // stairs and slopes make a grounded ped rise at about the same speed (so the ground check is what tells them apart).
    float vzAir = 0.0f;
    uint32_t holdMs = 300;
    uint32_t rearmMs = 700;
    uint32_t settleMs = 1000;
    uint64_t lastSeen = 0, lastStart = 0;
    uint64_t unsettledAt = 0;  // the last frame in a vehicle, ragdolling or teleported (0: never)
    bool held = false;
    int byNative = 0, bySpeed = 0;  // jumps started by each signal (the log)
    int settledOut = 0;             // frames of rising fast left out as no jump, by settleMs (the log)

    // The ped is in a vehicle, ragdolling or teleported this frame: rising fast is no jump until settleMs after it.
    void unsettle(uint64_t now) { unsettledAt = now; }
    bool settled(uint64_t now) const { return !unsettledAt || now - unsettledAt >= settleMs; }

    // Whether the caller should read inAir and ragdoll for this vertical speed (they cost a native call each).
    bool needsAirCheck(float verticalSpeed) const { return vzAir > 0 && verticalSpeed > vzAir && (vz <= 0 || verticalSpeed <= vz); }

    // true: a jump starts now (send EVENT_JUMP). `held` says whether the pose's jump flag is up.
    // `inAir` and `ragdoll` are read by the caller only when they matter (see needsAirCheck).
    bool step(uint64_t now, bool nativeJumping, float verticalSpeed, bool onFoot, bool climbing, bool inAir = false, bool ragdoll = false,
              bool swimming = false) {
        if (!onFoot) unsettle(now);
        // Surfacing can exceed either threshold. A swim is not a velocity-inferred jump;
        // a real native jump at the water edge still counts and keeps its normal hold.
        const bool inferFromRise = onFoot && !climbing && !swimming;
        bool fast = vz > 0 && inferFromRise && verticalSpeed > vz;
        if (!fast && vzAir > 0 && inferFromRise && inAir && !ragdoll && verticalSpeed > vzAir) fast = true;
        if (fast && !settled(now)) {
            fast = false;
            if (!held && !(nativeJumping && onFoot)) ++settledOut;
        }
        bool any = (nativeJumping && onFoot) || fast;
        bool start = false;
        if (any) {
            if (!held && (!lastStart || now - lastStart >= rearmMs)) {
                start = true;
                lastStart = now;
                if (nativeJumping) ++byNative;
                else ++bySpeed;
            }
            lastSeen = now;
            held = true;
        } else if (held && now - lastSeen >= holdMs) {
            held = false;
        }
        return start;
    }
};

// ---- boarding: a remote player getting in and out with the animation ---------------------------
enum Phase : uint8_t { P_NONE = 0, P_BOARDING = 1, P_LEAVING = 2 };

struct BoardState {
    Phase phase = P_NONE;
    uint64_t since = 0;
    uint16_t veh = 0;
    int8_t seat = 0;
    uint64_t outAt = 0;      // leaving: when the ped was first seen out of the vehicle
    uint16_t refused = 0;    // a vehicle we gave up animating into (no new boarding into it until the remote stops)
    bool leaveGaveUp = false;  // getting out timed out: the old way until its ped is out
    uint64_t bailAt = 0;       // when it was taken out of a car that goes fast (A_BAIL); 0 once it is out
};

struct BoardIn {
    uint16_t seatedNet = 0;  // the VEHICLE node: where the remote sits (0 on foot)
    int8_t seatedSeat = 0;
    bool entering = false;   // the MOTION node: the remote is getting into enterNet, seat enterSeat
    uint16_t enterNet = 0;
    int8_t enterSeat = 0;
    bool vehExists = false;  // a copy of the vehicle it gets into (or sits in) exists here
    float dist = 1e9f;       // from its ped to that vehicle
    bool drivesOff = false;  // that vehicle goes faster than kDrivesOffMps
    bool inTarget = false;   // its ped sits in that vehicle's seat here
    bool inAny = false;      // its ped is in some vehicle here
    bool leaving = false;    // the MOTION node: its player started to get out (MB_LEAVING), still seated there
    bool fast = false;       // the vehicle its ped is in here goes faster than kBailMps
    bool drawnSeated = false;  // the pose it is drawn at is still one in a vehicle (about 0.1 s behind the VEHICLE node)
    float awayM = 0.f;         // its player, out already, is this far from it
};

// A copy still at the door while its player sits in the car and it drives off is seated at once: it ran after the car, up
// to enterMs, and in it was nobody.
constexpr float kDrivesOffMps = 2.0f;

enum Act : uint8_t {
    A_NONE = 0,
    A_ENTER,       // TASK_ENTER_VEHICLE into veh/seat
    A_SEAT,        // SET_PED_INTO_VEHICLE now (gave up the animation)
    A_CANCEL,      // CLEAR_PED_TASKS: it changed its mind
    A_LEAVE,       // TASK_LEAVE_VEHICLE
    A_BAIL,        // its player is out of a car that goes fast: taken out now, to its player's pose
    A_LEAVE_FAIL,  // still in after the time: the old way (TASK_LEAVE_ANY_VEHICLE)
    A_DONE,        // the phase ended normally (log only)
};

// A copy whose player is out of a car that still goes faster than kBailMps is taken out of it at once (A_BAIL), not told
// to get out. TASK_LEAVE_VEHICLE waits for the car to slow down whatever its flags: 4160 (GTA V's jump out), 4096, 0, 2,
// 8, 32, 128, 256, 512, 1024, 2048, 8192, 4198464 and 16 (put out at once) were given to a copy in a car at 5 to 10 m/s
// on 2026-12-22, and it sat there until the car had nearly stopped, 13 to 14 m past its player.
// A car shared as parked traffic is sent once a second. The game puts a traffic car's driver in a moment after the
// car, and a person may take a parked car: it then drove off still sent once a second and at 0 m/s, and its copies
// were put back in place every second, 7 to 16 m on (seen on 2026-12-18 in two players' logs). With a driver in it or
// moving, it is driven traffic from then on.
constexpr float kParkedMovesMps = 1.0f;
inline bool parkedCarDriven(bool hasDriver, float speedMps) { return hasDriver || speedMps >= kParkedMovesMps; }

// A copy fighting with the game's fighting AI (TASK_COMBAT_PED) is moved by that AI, not by its pose: in the synctest of
// 2026-12-21 the melee bot stood still 3 m from its target and its copy wandered up to 8 m away (6 m at the 95th
// percentile), the other way. Leashed: past kMeleeLeashM from its pose it walks back to it with the normal following,
// and fights again once within kMeleeBackM. Its player moves itself to whom it fights, so a real fight stays inside.
constexpr float kMeleeLeashM = 1.5f;
constexpr float kMeleeBackM = 0.6f;
inline bool meleeLeashed(bool leashed, float offPoseM) { return leashed ? offPoseM > kMeleeBackM : offPoseM > kMeleeLeashM; }

// A player's own moves on its copy. The fighting AI picks moves of its own first, and its copy ends up in another one
// (23-12: 3 of 12 of the player's played). So a move is put on the copy with no AI at all, and the AI only fights for a
// player whose moves never came (an older client), after kMeleeAiAfterMs.
constexpr uint64_t kMeleeAiAfterMs = 1500;
constexpr uint64_t kMeleeMoveWaitMs = 900;   // a move that has not started by then is dropped
constexpr uint64_t kMeleeMoveAskMs = 120;    // told and nothing plays yet: cut (it gets up from a fall) and told again after this
constexpr int kMeleeMoveAsks = 5;             // told this often: a move this game does not know (it plays others instead)
constexpr uint64_t kMeleeMoveHoldMs = 900;   // the blow is over by then; the game keeps the move for up to 2.8 s
// Not while its player walks or runs in the fight: the AI holds the copy at its rival, and it was left up to 6 m behind.
inline bool meleeAiFights(bool movesHeard, uint64_t sinceFightMs, bool walksOff = false) {
    return !movesHeard && sinceFightMs >= kMeleeAiAfterMs && !walksOff;
}
// The copy's move is over: the game went on to another of its own, or only holds the pose after the blow.
inline bool moveOver(uint32_t playing, uint32_t current, uint64_t sinceMs, uint64_t holdMs = kMeleeMoveHoldMs) {
    return current != playing || sinceMs >= holdMs;
}

// After some blows a copy's game goes on by itself to a grab, always at the same moment of the blow. Cut the frame it begins
// (ownMove), it already holds whoever it is at: our own player, grabbed by nobody, broke free for up to 1.4 s (7 times in 3
// fights, 2026-12-23). So these blows are let go just before that moment (ms since their animation began, as measured).
// Another blow that does it is learned the first time it holds us.
constexpr uint64_t kGoesOnMarginMs = 30;
constexpr uint64_t kGrabTryMs = 150;  // sooner than this it is the hold of a grab its player tried (50 ms after 0x632CE0C1)
// ... and sooner than this it is not learned: 0x8B87C320 caught us 199 ms on, once in 68 times. Let go before that, little
// would be seen of it all the other times.
constexpr uint64_t kGoesOnLearnMs = 300;
struct GoesOn {
    std::unordered_map<uint32_t, uint64_t> at{
        {0x166DD667u, 547}, {0x22ECD05Bu, 547}, {0x5F8ACE02u, 709}, {0x081C98BDu, 709}, {0x87A62352u, 515}};
    // How long `move` is held, looked at once a frame of `frameMs`.
    uint64_t hold(uint32_t move, uint64_t frameMs) const {
        const auto f = at.find(move);
        if (f == at.end()) return kMeleeMoveHoldMs;
        const uint64_t early = kGoesOnMarginMs + (frameMs < 100 ? frameMs : 100);
        return f->second > early ? f->second - early : 0;
    }
    // `move` went on to a grab `sinceMs` after it began.
    void saw(uint32_t move, uint64_t sinceMs) {
        if (!move || sinceMs < kGoesOnLearnMs || sinceMs >= kMeleeMoveHoldMs) return;
        const auto f = at.emplace(move, sinceMs).first;
        if (sinceMs < f->second) f->second = sinceMs;
    }
};

// Some moves come in pairs: the game puts whoever they are at in the other half, a frame or two later (0x56E4BEE1 brought
// 0x7DF3B37B or 0x538CC633 on 14 times, 19 to 40 ms after, players' logs of 2026-12-25). Played at us by a copy, they took
// our own player out of what it was doing, for a move nobody had asked for, which then went out as ours. So a copy plays
// these at the air. Another one is learned once it brought the same move on twice, this soon after it.
constexpr uint64_t kPullMs = 70;
struct Pulls {
    std::unordered_map<uint32_t, uint32_t> answers{  // the move, and the last move it brought on (0: known)
        {0x56E4BEE1u, 0}, {0x9DD4F469u, 0}, {0xF9887D4Eu, 0}, {0x2A6B39EAu, 0}};
    std::unordered_map<uint32_t, int> times;
    static constexpr int kTwice = 2;
    bool pulls(uint32_t move) const {
        const auto f = answers.find(move);
        if (f == answers.end()) return false;
        const auto n = times.find(move);
        return !f->second || (n != times.end() && n->second >= kTwice);
    }
    // Our own player began `ours` (no reaction to a blow) `sinceMs` after a copy began `move` at us. True: learned now.
    bool saw(uint32_t move, uint32_t ours, uint64_t sinceMs) {
        if (!move || !ours || sinceMs > kPullMs || pulls(move)) return false;
        uint32_t& last = answers[move];
        int& n = times[move];
        n = last == ours ? n + 1 : 1;
        last = ours;
        return n >= kTwice;
    }
};

// What became of a move of ours at another player: told in the log, to know why a blow does not count. `nearest` and `off`
// are how near its copy came (m) and how far to the side it was as the move began (degrees); `answer` is the move the
// copy's game gave it, with the marks that move can be forbidden by (`bars`).
struct OurBlow {
    static constexpr uint64_t kWatchMs = 1500, kLandsMs = 250;
    uint32_t move = 0, answer = 0;
    uint16_t target = 0;
    uint64_t at = 0, answerAt = 0, bars = 0;
    float from = 0, nearest = 0, off = 0;
    bool reacts = false;
    int damage = 0;
};
struct OurBlows {
    std::vector<OurBlow> open;
    void begins(uint32_t move, uint16_t target, float from, float off, uint64_t now) {
        OurBlow b;
        b.move = move;
        b.target = target;
        b.at = now;
        b.from = b.nearest = from;
        b.off = off;
        open.push_back(b);
    }
    void nears(uint16_t target, float m) {
        for (OurBlow& b : open)
            if (b.target == target && m < b.nearest) b.nearest = m;
    }
    // The first move the copy's game gave it since the last blow began; a reaction counts over any other.
    void answered(uint16_t target, uint32_t move, bool reaction, uint64_t bars, uint64_t now) {
        if (!move) return;
        for (auto b = open.rbegin(); b != open.rend(); ++b) {
            if (b->target != target) continue;
            if (!b->answer || (reaction && !b->reacts)) {
                b->answer = move;
                b->reacts = reaction;
                b->bars = bars;
                b->answerAt = now;
            }
            return;
        }
    }
    // A hit is told up to kHitSumMs after it: it is the last blow's that had the time to land.
    void hit(uint16_t target, int damage, uint64_t now) {
        for (auto b = open.rbegin(); b != open.rend(); ++b)
            if (b->target == target && now - b->at >= OurBlow::kLandsMs) {
                b->damage += damage;
                return;
            }
    }
    // One whose time is up, taken out.
    bool over(uint64_t now, OurBlow& out) {
        if (open.empty() || now - open.front().at < OurBlow::kWatchMs) return false;
        out = open.front();
        open.erase(open.begin());
        return true;
    }
};

// A blow the copy's game began by itself: not one its player threw, not a reaction to a blow, and no fighting AI was asked
// for (`aiFights`: an older client's fight).
inline bool ownMove(uint32_t current, bool reaction, uint32_t wanted, uint32_t playing, bool aiFights) {
    return current && !reaction && current != wanted && current != playing && !aiFights;
}

// A copy knocked out here lies for up to 6 s (23-12), whatever its player does. After the longest of the other falls (2.6 s)
// it gets up at once if its player has gone from there, and follows.
constexpr uint64_t kReactionKeepMs = 2600;
inline bool reactionCut(uint64_t sinceMs, float offPoseM) { return sinceMs >= kReactionKeepMs && offPoseM > kMeleeLeashM; }

// Its player walks away by itself, whatever its copy still plays. A reaction moves a player too, but never this long: over
// 1 m/s for 1.08 s at most (a stagger; a throw of 4.5 m takes 1.0 s), measured on copies whose player stood still (2026-12-23).
constexpr float kWalksOffMps = 1.0f;
constexpr uint64_t kWalksOffMs = 1200;
struct WalksOff {
    uint64_t since = 0, last = 0;
    // Every frame, with the speed of the pose drawn. `from`: when the reaction began (0 none): what its player walked before
    // it does not count.
    bool look(float mps, uint64_t now, uint64_t from) {
        if (now - last > 250) since = 0;  // not looked at meanwhile
        last = now;
        if (mps <= kWalksOffMps) since = 0;
        else if (!since) since = now;
        return since && now - (since > from ? since : from) >= kWalksOffMs;
    }
};

// After a knock-out blow of ours that its player survives, a copy may stand and react, but its game starts none of the moves
// it is told (4 of 11 such blows on 23-12, once for 20 s): the game's wounded mark, now taken off it (combatsync.h,
// endWound). Should a copy stop for another reason, this is what is left: a copy struck since its last move that then
// misses this many in a row (CopyFight::missed) is made again. One not struck is not: its player's moves may be ones that
// no copy plays.
constexpr int kFrozenMisses = 2;
constexpr uint64_t kFrozenRemakeMs = 10'000;  // at most once per player in this long
inline bool frozenCopy(bool struck, int misses, uint64_t sinceRemakeMs) {
    return struck && misses >= kFrozenMisses && sinceRemakeMs >= kFrozenRemakeMs;
}

// A reaction ends by itself and the copy goes on with the order it had before the blow. Its player may stand by then, and
// a standing copy with no order of ours known gets none: it walked on to the old order's far end, 2.3 m past its player
// (2026-12-23). `ordered`: a walk order was running when it was struck. Under the fighting AI there is none of ours.
inline bool oldOrderGoesOn(bool ordered, bool fightingAi) { return ordered && !fightingAi; }

// From a blow or a reaction to its own walk. Its order goes at once, but a copy takes 0.3-1 s to set off, and up to 0.9 s to
// turn round first: half of all the gap of the fights on the move grew there, 2 m a time behind a runner (2026-12-23).
// So it is slid on until it goes by itself, for kMs at most. Whether it does is measured from where it is, in the two
// frames in six it is not slid: a ped moved every frame does not walk (follow.h).
struct HandOver {
    static constexpr uint64_t kMs = 600;
    static constexpr float kMovesMps = 1.0f;  // its player goes; slower, there is nothing to keep up with
    static constexpr float kOwnShare = 0.5f;  // this share of its player's speed is a walk of its own
    // In a fight also whenever it falls this far behind, until it is this near again: as its player sets off, and round a
    // bend. At 90 deg/s its walk order is renewed 4-5 times a second, and it made 0.55-0.66 of its player's speed (1.07
    // on a straight), 2 m off. A slid copy does set off: its own speed in the frames between was 0.04 of its player's
    // after 0.2 s, 0.17 after 0.3 and 0.42 after 0.5 (2026-12-23).
    static constexpr float kFarM = 0.5f, kNearM = 0.25f;
    // Its fight over, a copy whose player stands is still held for this long: half of the fights on the run ended with one that
    // went up to 3 m past its player in the first 1.5 s, turned round and walked back (2026-12-24).
    static constexpr uint64_t kAfterMs = 4000;
    static bool holds(bool fights, uint64_t overAt, float playerMps, uint64_t now) {
        return fights || (overAt && now - overAt < kAfterMs && playerMps < kMovesMps);
    }
    uint64_t began = 0, freeAt = 0;
    int frame = 0;
    bool lags = false, back = false;
    float freeFrom[2] = {};
    uint64_t seenAt = 0;
    float seenOff = 0;

    void begin(uint64_t now) { *this = {}, began = now; }
    // Every frame, with where the copy is, how fast its player goes, how far off it is and if they fight. True: slide it
    // this frame.
    bool slides(const float at[2], const float vel[2], float offM, bool fights, uint64_t now) {
        const float mps = std::hypot(vel[0], vel[1]);
        // It runs away from its player, who stands: every overrun of the fights was one (4.9 m at most), whatever became
        // of its order to stop. One that comes nearer is left to walk.
        const bool leaves = seenAt && now > seenAt && now - seenAt < 100 && (offM - seenOff) * 1000.0f >= kMovesMps * static_cast<float>(now - seenAt);
        seenAt = now, seenOff = offM;
        if (lags && (!fights || offM < kNearM || (mps < kMovesMps && !back))) return *this = {}, false;
        if (!lags && fights && offM > kFarM && (mps >= kMovesMps || leaves)) {
            if (!began) begin(now);
            lags = true;
            back = mps < kMovesMps;
        }
        if (!began) return false;
        if (!lags && now - began >= kMs) return began = 0, false;
        if (mps < kMovesMps && !back) return frame = 0, freeAt = 0, false;
        const int f = frame++ % 6;
        if (!lags && f == 0 && freeAt && now > freeAt) {
            const float own = ((at[0] - freeFrom[0]) * vel[0] + (at[1] - freeFrom[1]) * vel[1]) / mps * 1000.0f / static_cast<float>(now - freeAt);
            if (own >= kOwnShare * mps) return began = 0, false;
        }
        if (f == 4) freeAt = now, freeFrom[0] = at[0], freeFrom[1] = at[1];
        return f < 4;
    }
};

// The game may leave a struck copy in its fighting stance, with nobody to fight and no order to end it: one copy stood in
// guard for 6 s after its fight, until it went (2026-12-23). Once its player's fight is over, a copy that stands is let go
// one time; not before this long after its last reaction, as it may still be getting up.
constexpr uint64_t kGuardMs = 1500;
struct GuardLeft {
    uint64_t at = 0;  // when its last reaction ended by itself; 0: nothing to end
    bool due(bool fights, bool stands, uint64_t now) {
        if (!at || fights || !stands || now - at < kGuardMs) return false;
        at = 0;
        return true;
    }
};

// Where a copy faces as it begins a blow (radians): as its player did. A reaction turns a copy up to 180 degrees and the
// move told next starts from there: it struck with its back to its rival for 1 to 1.6 s (2026-12-23). A blow at us goes
// where we are here, which is not quite where its player saw us; but not one its player throws backwards.
constexpr float kFacesUsRad = 1.5707963f;
inline bool facesUs(float heading, float toUs) { return std::fabs(std::remainder(toUs - heading, 6.2831853f)) <= kFacesUsRad; }
inline float blowHeading(float heading, bool atUs, float toUs) { return atUs && facesUs(heading, toUs) ? toUs : heading; }

// How far a copy `offM` from its pose is slid in this frame (`k`: the part of the way): no faster past its player's own
// speed than a person runs. It keeps up with a throw (4.5 m/s); 2 m left from before are glided over in 0.5 s.
constexpr float kSlideMps = 5.0f;
inline float slideStep(float offM, float k, float playerMps, float dt) { return std::fmin(offM * k, (kSlideMps + playerMps) * dt); }
// Slid from as far as it is not placed at once (teleportM). Up to 3 m only, a copy struck 3 m behind its running player
// stayed there for the whole reaction, and was 8 m behind at its end (2026-12-23).
inline bool slides(float offM, float placedM) { return offM <= placedM; }

// Part of the way (k, 0 to 1) from one heading to another, the short way round.
inline float turnPart(float from, float to, float k) { return from + std::remainder(to - from, 6.2831853f) * k; }

// The game begins no blow at a copy that was told to lie down: 31 of 32 told in its first 3 s down showed nothing,
// those told 3.4 s down waited until it was up (2026-12-23). Its player did throw it. So one that has not begun by
// kMeleeAirAskMs (a copy begins its move a frame or two after it is told) is told again at the air. One that the game does
// begin at someone who lies stays at them.
constexpr uint64_t kMeleeAirAskMs = 50;
inline bool strikesAir(int asks, bool rivalLies) { return asks > 0 && rivalLies; }

// Now and then the game ends a blow by itself a frame after its animation began, in the frame its rival's reaction begins
// (0x69EACF85 and 0x546D64DA, 4 times in a round, 2026-12-23; why is not known): the copy stood there with nothing thrown.
// One that ends this soon, not for a blow it got, is told once more, at the air.
constexpr uint64_t kBrokeOffMs = 100;

// What to do this frame with the move a copy is told. `plays`: it plays that move now; `current`: the move it plays (0
// between moves, or not known); `asks`: how many times it was told this one. A copy that plays the move before it was
// ever told is still in its player's previous one, the same (two jabs in a row): cut and told, like any other move. So is
// one that began another move after it was told. `sinceAskMs`: since it was last told.
enum class MoveDo { Wait, Tell, CutAndTell, Plays, TooLate };
inline MoveDo moveStep(bool plays, uint32_t current, int asks, uint64_t sinceMs, uint64_t sinceAskMs, bool ordersOk,
                       bool rivalLies = false) {
    if (plays && asks) return MoveDo::Plays;
    if (sinceMs > kMeleeMoveWaitMs || (asks >= kMeleeMoveAsks && current)) return MoveDo::TooLate;
    if (!ordersOk) return MoveDo::Wait;
    if (current || plays) return MoveDo::CutAndTell;
    if (!asks) return MoveDo::Tell;
    return sinceAskMs >= (rivalLies && asks == 1 ? kMeleeAirAskMs : kMeleeMoveAskMs) ? MoveDo::CutAndTell : MoveDo::Wait;
}

// A copy's blow at us takes real health here, up to all 170 at once (23-12); what it takes is given back a frame later
// (copy_hit_guard), a death cannot be. So our ped is proof against blows (`proof`) while copies strike it. Only if that
// failed does a copy fighting us just face us once we have this much health or less.
constexpr int kMeleeSafeHealth = 60;
constexpr int kMeleeProof = 16;             // SET_ENTITY_PROOFS: blows
constexpr uint64_t kMeleeProofMs = 3000;    // from the last blow told; a move lasts up to 2.8 s
constexpr uint64_t kGrabMaxMs = 3000;       // a throw lets go by itself (0.5 s, and 1.5 s on the ground: 5 of 5, 23-12)
constexpr uint64_t kGrabHoldMs = 5000;      // a copy that had to be stopped only faces us this long
// Whether our ped is proof against blows, and whose doing it is: a script's own proof is left as it was. A proof found the
// first time is one that this module, reloaded in mid-fight, left behind (23-12: still there 8 s after): it goes. So does
// ours when it came along to a new ped.
struct BlowProof {
    bool known = false, on = false, had = false;
    // Is there anything to do? Only then is the ped's proof read (`bit`) and `step` called: every frame of a fight, as a
    // script or the game may take it off meanwhile (spawn protection that ends, a god mode turned off).
    bool due(bool want) const { return !known || want || on; }
    // 1: make it proof, 0: take that away, -1: leave it.
    int step(bool newPed, bool want, bool bit) {
        const bool left = bit && (!known || (newPed && on && !had));
        const bool gone = on && !newPed;
        const bool hadIt = had;
        known = true;
        on = want;
        if (want && gone) {
            if (!bit) had = false;  // taken off in mid-fight: put on again, and now it is ours to take off
            return bit ? -1 : 1;
        }
        if (want) {
            had = bit && !left;
            return bit ? -1 : 1;
        }
        if (gone) return hadIt || !bit ? -1 : 0;
        return left ? 0 : -1;
    }
};
inline bool meleeAtUsSafe(bool proof, int health) { return proof || health > kMeleeSafeHealth; }
// A copy striking somebody else reaches us as well when we stand beside them (23-12: 21 times, 7 to 31 of health). With little
// health we are proof then too. With more it is only given back, or the world's people could not hurt us beside a friend
// who fights.
constexpr float kBlowNearM = 4.0f;
inline bool proofBeside(bool striking, float distM, int health) {
    return striking && distM < kBlowNearM && !meleeAtUsSafe(false, health);
}
// And a copy that we strike can strike back with its reaction, which nobody told: 0xB88438A0 and 0x73292DDB of ours cost us
// 10 health each, 750 and 951 ms on (23-12: 6 of 14; in the others we were proof already). Proof then with any health.
inline bool proofStrikesBack(bool weStrike, bool reacts, float distM) { return weStrike && reacts && distM < kBlowNearM; }
// A grab of a copy's is stopped at once if its blows can kill us, else only if it does not let go.
inline bool grabStops(bool proof, uint64_t heldMs) { return !proof || heldMs >= kGrabMaxMs; }
// A move told goes on, and can turn into a grab, after its player's fight ended (21-12: 1.1 s after it began).
constexpr uint64_t kStrikeMs = 3000;
inline bool strikes(uint64_t toldAt, uint64_t now) { return toldAt && (toldAt >= now || now - toldAt < kStrikeMs); }
struct GrabWatch {
    uint64_t since = 0;  // someone has had hold of us since then
    void look(bool held, uint64_t now) { since = !held ? 0 : since ? since : now; }
    // Can it be the copy told to strike us at `toldAt`? As it was when the grab began: one that does not let go lasts longer
    // than the blow it came from.
    bool by(uint64_t toldAt, uint64_t now) const { return strikes(toldAt, since ? since : now); }
    bool stop(bool proof, uint64_t now) const { return since && grabStops(proof, now - since); }
    // Is the last move told, at `toldAt`, the one that grabbed us? With several copies striking us, or a move told since,
    // it is not known.
    bool sure(int strikers, uint64_t toldAt) const { return strikers == 1 && toldAt <= since; }
};

constexpr float kBailMps = 4.0f;
constexpr uint64_t kBailTookMs = 200;  // still in this long after A_BAIL: told to get out instead
inline bool carFast(float carSpeedMps) { return carSpeedMps > kBailMps; }

// Going down (its player's ragdoll, 250 ms on): the copy is first put at its player's pose when more than kDownPlaceM off,
// and given its player's speed when more than kDownThrowMps (run over, an explosion, a fall), so it is thrown the same
// way instead of dropping where it stood and being put 2.5 m further a second later.
constexpr float kDownPlaceM = 1.0f, kDownThrowMps = 2.0f;
constexpr uint64_t kDownTakesMs = 400;  // told to lie down, a copy does by then, or not at all
struct DownStart {
    bool place = false;
    bool thrown = false;
};
inline DownStart downStart(float offM, float speedMps) { return {offM > kDownPlaceM, speedMps > kDownThrowMps}; }

// Getting up. TASK_KNOCKED_OUT plays the game's own get-up when its time ends, so the copy is only told that its time is
// over and then left alone until it stands. Then, as before the get-up was played, its tasks are cleared at once: without
// that it often stood there and took no walk order.
// The native's last argument is "for good": with TRUE the ped lies on until its tasks are cleared, also once its time is set
// to 0, and stands without an animation. Seen in the game (24-12): with FALSE and a long time it starts to get up 0.1 s
// after its time is set to 0, or once its ragdoll lies still, and stands 3 to 5 s after it. Not the first time a ped is
// knocked out: it then lies on for good (11 of 11 peds; our own player's gets up), and now and then a later time too (2 of
// 12). Told to lie down again before its time ends, it gets up, the first time or not (19 falls, none lay on); told twice
// in the same frame it does not (0 of 2), so its time ends kAgainMs later.
constexpr int kKnockedMs = 3600000;    // lies until told, never this long
constexpr uint64_t kAgainMs = 40;      // two frames or more
constexpr uint64_t kUpStartMs = 2500;  // still lying this long, with no get-up playing: stood up at once
constexpr uint64_t kUpGraceMs = 200;   // neither lying nor getting up: between the two for a moment, or done
// Its get-up said to be over, it is often still half way up and goes on: over once its head has been up for a moment.
constexpr float kUpHeadM = 0.4f;         // the head over the ped's own position; 0.5 to 0.7 standing, below 0 on the ground
constexpr uint64_t kUpBlendMs = 400;
constexpr uint64_t kUpSettleMs = 1500;   // or this long after, wherever its head is
constexpr uint64_t kUpMaxMs = 6500;    // the whole of it, at most
constexpr float kUpLeaveM = 1.5f;      // its player went this far from where it got up: cut, or the copy stays behind
struct GetUp {
    enum Do : uint8_t { WAIT, STOOD, LEFT, NONE, LONG };  // all but WAIT: it is over now (and why)
    uint64_t at = 0, sinceNeither = 0;
    float from[2] = {};
    bool played = false;  // the get-up animation was seen

    void start(uint64_t now, float x, float y) {
        *this = GetUp{};
        at = now;
        from[0] = x;
        from[1] = y;
    }
    // Each frame: whether the copy lies (a ragdoll) or gets up, whether its head is up, and where its player is.
    Do step(uint64_t now, bool lies, bool gettingUp, bool headUp, float x, float y) {
        if (gettingUp) played = true;
        if (std::hypot(x - from[0], y - from[1]) > kUpLeaveM) return LEFT;
        if (now - at >= kUpMaxMs) return LONG;
        if (gettingUp || lies) {
            sinceNeither = 0;
            return !gettingUp && !played && now - at >= kUpStartMs ? NONE : WAIT;
        }
        if (!sinceNeither) sinceNeither = now;
        if (played) return now - sinceNeither >= (headUp ? kUpBlendMs : kUpSettleMs) ? STOOD : WAIT;
        return now - sinceNeither >= kUpGraceMs ? NONE : WAIT;
    }
};
inline const char* getUpText(GetUp::Do d) {
    return d == GetUp::STOOD ? "got up with the game's animation" : d == GetUp::LEFT ? "was stood up at once: its player walked off"
         : d == GetUp::NONE ? "was stood up at once: no get-up animation" : "was stood up at once: its get-up took too long";
}

// Opening a copy's parachute. The game opens it by itself once the ped wears one, falls and is asked to, which can take
// more than one try (its parachute is still being loaded): asked again every kChuteAgainMs until
// GET_PED_PARACHUTE_STATE says it is open (1 to 3; 0 free fall, -1 none).
// Seen in the game (24-12): put at its pose each frame, the free fall ends at once (state -1) and the chute never opens, or
// only at the second ask, 2.9 s on. Steered there by its speed instead (steer) the fall goes on, 0.05 m off its player, and
// the chute is open 1.0 s after the first ask, every time. So the copy is steered until it is open (frees).
constexpr uint64_t kChuteAgainMs = 1800;
constexpr float kChuteFarM = 12.0f;
constexpr float kChuteSteer = 2.0f;  // of what it is off, taken back per second
inline float steer(float playerMps, float offM) { return playerMps - offM * kChuteSteer; }
constexpr uint64_t kChuteEaseMs = 400;  // then what it fell off its place goes away over this
constexpr int kChuteTries = 3;
struct ChuteOpen {
    enum Do : uint8_t { WAIT, ASK, OPEN, REFUSED };  // OPEN and REFUSED are said once
    uint64_t at = 0, last = 0;
    int tries = 0;
    bool over = false;
    uint64_t heldAt = 0;  // the canopy open, its copy held at its place again
    float off[3] = {};    // where it was then, from its place

    // Whether the copy is steered this frame, not put at its pose: in free fall (not asked yet), or not open yet. Too far
    // from its place (offM) it is put there all the same: one that does not open would fall to the ground.
    bool frees(float offM) const { return !over && offM < kChuteFarM; }
    // Open: how much of `off` is still left, 1 to 0.
    float left(uint64_t now) const {
        return heldAt && now - heldAt < kChuteEaseMs ? 1.0f - static_cast<float>(now - heldAt) / kChuteEaseMs : 0.0f;
    }

    // The first try goes out as it starts.
    void start(uint64_t now) {
        *this = ChuteOpen{};
        at = last = now;
        tries = 1;
    }
    Do step(uint64_t now, int state) {
        if (over || !tries) return WAIT;
        if (state >= 1 && state <= 3) {
            over = true;
            return OPEN;
        }
        if (now - last < kChuteAgainMs) return WAIT;
        if (tries >= kChuteTries) {
            over = true;
            return REFUSED;
        }
        last = now;
        ++tries;
        return ASK;
    }
};

struct BoardOut {
    Act act = A_NONE;
    uint16_t veh = 0;
    int8_t seat = 0;
    bool hold = false;       // no walk order and no placing this frame
    const char* why = "";
};

struct BoardParams {
    float nearM = 10.f;      // start the animation only this near
    float farM = 15.f;       // and give up past this
    uint32_t enterMs = 6000, leaveMs = 4000;
    uint32_t settleMs = 600; // leaving: held this long after it is out, so the walk does not drag it off at once
    // Still sitting after this long with its player this far off: taken out to them. An exit takes 2.1 to 2.3 s here; one
    // that did not start left its copy in the seat for 6 s, then 11.6 m behind (2026-12-26).
    uint32_t stuckMs = 2600;
    float stuckM = 3.f;
};

inline BoardOut boardStep(const BoardParams& k, BoardState& s, const BoardIn& in, uint64_t now) {
    BoardOut o;
    if (!in.entering && !in.seatedNet) s.refused = 0;
    if (!in.inAny) {
        s.leaveGaveUp = false;
        s.bailAt = 0;
    }
    // Out of a car that goes fast: no animation gets it out (kBailMps). Not before its player is: the key alone
    // (MB_LEAVING) comes a moment earlier, and it rides on until then. Nor before its drawn pose is out: taken out to
    // the seat's own spot, it came up through the car's roof.
    if (in.inAny && in.fast && !in.entering && s.phase != P_BOARDING && !(s.bailAt && now - s.bailAt >= kBailTookMs)) {
        if (!in.seatedNet) {
            if (in.drawnSeated) {
                o.hold = true;
                return o;
            }
            if (s.bailAt) return o;
            s.phase = P_NONE;
            s.bailAt = now;
            o.act = A_BAIL;
            o.why = "jumped out";
            return o;
        }
        if (s.phase == P_NONE) return o;
    }
    switch (s.phase) {
    case P_NONE:
        if (in.entering && in.enterNet && !in.inTarget && !in.inAny && in.vehExists && in.dist < k.nearM &&
            s.refused != in.enterNet) {
            s.phase = P_BOARDING;
            s.since = now;
            s.veh = in.enterNet;
            s.seat = in.enterSeat;
            o.act = A_ENTER;
            o.veh = s.veh;
            o.seat = s.seat;
            o.hold = true;
            o.why = "getting in near the car";
            return o;
        }
        // Out there, or getting out there (MB_LEAVING): the copy starts with its player, not a whole exit later.
        if ((!in.seatedNet || in.leaving) && !in.entering && in.inAny && !s.leaveGaveUp) {
            s.phase = P_LEAVING;
            s.since = now;
            s.outAt = 0;
            o.act = A_LEAVE;
            o.hold = true;
            o.why = in.seatedNet ? "getting out" : "got out";
            return o;
        }
        return o;
    case P_BOARDING: {
        o.veh = s.veh;
        o.seat = s.seat;
        if (in.inTarget || (in.inAny && in.seatedNet == s.veh)) {
            s.phase = P_NONE;
            o.act = A_DONE;
            o.why = "sat down with the animation";
            return o;
        }
        bool stillWants = (in.entering && in.enterNet == s.veh) || in.seatedNet == s.veh;
        if (!stillWants) {
            s.phase = P_NONE;
            o.act = A_CANCEL;
            o.why = in.seatedNet ? "it sits in another vehicle" : "it stopped getting in";
            return o;
        }
        const char* giveUp = !in.vehExists ? "the vehicle is gone" : in.dist > k.farM ? "too far from the vehicle"
                           : in.drivesOff && in.seatedNet == s.veh ? "its car drives off"
                           : now - s.since >= k.enterMs ? "took too long" : nullptr;
        if (giveUp) {
            s.phase = P_NONE;
            s.refused = s.veh;
            o.why = giveUp;
            if (in.seatedNet == s.veh && in.vehExists) {
                o.act = A_SEAT;
                o.seat = in.seatedSeat;
            } else {
                o.act = A_CANCEL;  // not seated yet by its sender: no animation; seated when the VEHICLE node says
            }
            return o;
        }
        // The seat the sender is trying may change while it walks round (the passenger side): follow it.
        if (in.entering && in.enterNet == s.veh && in.enterSeat != s.seat) {
            s.seat = in.enterSeat;
            o.act = A_ENTER;
            o.seat = s.seat;
            o.why = "another seat";
        }
        o.hold = true;
        return o;
    }
    case P_LEAVING: {
        if ((in.seatedNet && !in.leaving) || in.entering) {  // back in (or into another): the usual seating
            s.phase = P_NONE;
            o.act = A_DONE;
            o.why = "got back in";
            return o;
        }
        if (!in.inAny) {
            if (!s.outAt) s.outAt = now;
            // Out before its player is (it started on MB_LEAVING): held until its player's VEHICLE node says so too, or
            // the usual seating would put it back in.
            if (now - s.outAt >= k.settleMs && !in.seatedNet) {
                s.phase = P_NONE;
                o.act = A_DONE;
                o.why = "out with the animation";
                return o;
            }
            o.hold = true;
            return o;
        }
        if (!in.seatedNet && !in.drawnSeated && !s.bailAt && now - s.since >= k.stuckMs && in.awayM > k.stuckM) {
            s.phase = P_NONE;
            s.bailAt = now;
            o.act = A_BAIL;
            o.why = "its player walked off";
            return o;
        }
        if (now - s.since >= k.leaveMs) {
            s.phase = P_NONE;
            s.leaveGaveUp = true;
            o.act = A_LEAVE_FAIL;
            o.why = "still in after the time";
            return o;
        }
        o.hold = true;
        return o;
    }
    }
    return o;
}

// ---- getting out, told early --------------------------------------------------------------------
// The leave key (F) pressed while we sit, with the keyboard the game's (not the chat, a menu, the console or a page):
// MB_LEAVING goes on, so the others' copies start getting out with us instead of after our VEHICLE node says we are out
// (in a game on 2026-12-18 the key came 0.7-1.4 s before we were out). E, which larp's controls.ini also gives to
// getting in, is left out: in GTA V it is the horn in a car, and a honk must not get the copies out. The bit stays on
// until we are out, or `holdMs` if we are still sitting then (the leave did not happen): the copies then sit back down.
// 5 s, measured in the game on 2026-12-18 (Montagne, standing still): out 1.4 s after the key with room by the door,
// 3.5 s with the driver's door against a palm tree. With 3 s the copies got out, sat back down at 3 s and got out
// again half a second later.
struct LeaveSignal {
    uint32_t holdMs = 5000;
    uint64_t since = 0;  // when the key went down (0: not leaving)
    bool keyWas = false;
    bool step(uint64_t now, bool seated, bool keyDown, bool keyForGame) {
        const bool edge = keyDown && !keyWas;
        keyWas = keyDown;
        if (!seated) {
            since = 0;
            return false;
        }
        if (edge && keyForGame && !since) since = now;
        if (since && now - since >= holdMs) since = 0;
        return since != 0;
    }
};

// ---- seats ------------------------------------------------------------------------------------
// occupied[i] is seat i - 1 (index 0 the driver, -1): the first free one, from the driver on; -2 when none.
inline int firstFreeSeat(const std::vector<bool>& occupied, int except = -2) {
    for (size_t i = 0; i < occupied.size(); ++i) {
        int seat = static_cast<int>(i) - 1;
        if (seat != except && !occupied[i]) return seat;
    }
    return -2;
}

// ---- wire --------------------------------------------------------------------------------------
// NODE_MOTION (6): u8 motion, u8 bits (0 ducking, 1 getting into a vehicle), u16 that vehicle's net id, i8 its seat;
// then (0.2.8+) u32 t, the shared-clock time of the pose it goes with, so a receiver plays the state when its timeline
// reaches that pose and not up to the whole playback delay before (an older client reads the first 5 bytes and sends 5).
constexpr uint8_t NODE_MOTION = 6;
// NODE_CONTROLS (7), on a vehicle: i8 steering (-127 left .. 127 right as the game reads it), u8 throttle, u8 brake,
// u8 handbrake (0..255); then, after 0.3.9 and only while backing up, u8 how hard (0..255): the game says it as a throttle
// under 0. A receiver that does not know it reads the first 4 bytes: no throttle, as before.
constexpr uint8_t NODE_CONTROLS = 7;
// EVENT_MELEE (5): u8 phase (1 starts or changes target, 0 ends), u16 target's net id (0: no one, the air), u64
// weapon, f32 x y z where we are; then, only when we start a move, u32 its melee action hash (an older reader reads
// the first 23 bytes).
constexpr uint8_t EVENT_MELEE = 5;

// MB_CHUTE_OPEN (with M_PARACHUTE): the chute is open; without it, free fall. A receiver that does not know it reads
// any parachute motion as free fall.
// MB_LADDER (after 0.3.3-beta.10): on a ladder (_IS_PED_CLIMBING_LADDER). A receiver that does not know it plays the
// motion alone (a climb or a walk).
// MB_UNDER (after 0.3.4, with M_SWIM): wholly under water (IS_PED_SWIMMING_UNDER_WATER). A receiver that does not
// know it plays the swim alone (at the surface).
// MB_LEAVING (after 0.3.5-beta.7, with M_VEHICLE): the player pressed the leave key while seated (LeaveSignal). A
// receiver that knows it starts the copy getting out at once; one that does not waits for the VEHICLE node, as before.
enum : uint8_t {
    MB_DUCK = 1, MB_ENTERING = 2, MB_INJURED = 4, MB_CHUTE_OPEN = 8, MB_LADDER = 16, MB_UNDER = 32, MB_LEAVING = 64
};

struct MotionNode {
    uint8_t motion = 0, bits = 0;
    uint16_t enterNet = 0;
    int8_t enterSeat = 0;
    uint32_t t = 0;      // the shared-clock time it happened at (hasT: the sender said; an older one does not)
    bool hasT = false;
    // The state only: the same state at another time is no change (a sender sends a node only when its state changes).
    bool operator==(const MotionNode& o) const {
        return motion == o.motion && bits == o.bits && enterNet == o.enterNet && enterSeat == o.enterSeat;
    }
    bool operator!=(const MotionNode& o) const { return !(*this == o); }
};

inline std::vector<uint8_t> motionData(const MotionNode& m) {
    std::vector<uint8_t> d{m.motion, m.bits, static_cast<uint8_t>(m.enterNet & 0xFF), static_cast<uint8_t>(m.enterNet >> 8),
                           static_cast<uint8_t>(m.enterSeat)};
    if (m.hasT)
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(m.t >> (8 * i)));
    return d;
}
inline bool readMotion(const std::vector<uint8_t>& d, MotionNode& m) {
    if (d.size() < 2) return false;
    m = MotionNode{};
    m.motion = d[0];
    m.bits = d[1];
    if (d.size() >= 5) {
        m.enterNet = static_cast<uint16_t>(d[2] | d[3] << 8);
        m.enterSeat = static_cast<int8_t>(d[4]);
    }
    if (d.size() >= 9) {
        m.t = static_cast<uint32_t>(d[5]) | static_cast<uint32_t>(d[6]) << 8 | static_cast<uint32_t>(d[7]) << 16 |
              static_cast<uint32_t>(d[8]) << 24;
        m.hasT = true;
    }
    return true;
}

// motionDue: when a MOTION node that came is played. Stances (down, ducking, climbing) act on the state its
// sender had when the receiver's timeline reaches it, at the place the copy is drawn then: applied as it came, a
// stance began up to the whole playback delay (70-400 ms) before the copy got there. Its time: the sender's (`t`),
// or for an older sender the newest pose we had when it came (it is sent in the same frame as a pose). One that waited
// longer than `maxWaitMs` (a clock far off) is played anyway.
struct TimedMotion {
    uint32_t t = 0;
    uint64_t came = 0;
    MotionNode m;
};

inline uint32_t motionTime(const MotionNode& m, bool haveNewest, uint32_t newestPoseT, uint32_t nowShared) {
    return m.hasT ? m.t : (haveNewest ? newestPoseT : nowShared);
}

// Pops what is due into `shown`; true when `shown` changed.
template <typename Q>
inline bool motionDue(Q& queue, uint32_t drawnAt, uint64_t now, MotionNode& shown, uint32_t maxWaitMs = 1500) {
    bool changed = false;
    while (!queue.empty() && (static_cast<int32_t>(drawnAt - queue.front().t) >= 0 || now - queue.front().came > maxWaitMs)) {
        changed = changed || queue.front().m != shown;
        shown = queue.front().m;
        queue.pop_front();
    }
    return changed;
}

struct Controls {
    float steer = 0, throttle = 0, brake = 0, handbrake = 0;  // -1..1, -1..1 (under 0: backing up), 0..1, 0..1
};
// The throttle against the brake with the handbrake off, as the game wants them for a burnout.
inline bool burnoutPedals(const Controls& c) { return c.throttle > 0.3f && c.brake > 0.3f && c.handbrake <= 0; }
inline uint8_t unit8(float v) { return static_cast<uint8_t>(std::lround((v < 0 ? 0 : v > 1 ? 1 : v) * 255.f)); }
inline std::vector<uint8_t> controlsData(const Controls& c) {
    float s = c.steer < -1 ? -1 : c.steer > 1 ? 1 : c.steer;
    std::vector<uint8_t> d{static_cast<uint8_t>(static_cast<int8_t>(std::lround(s * 127.f))), unit8(c.throttle), unit8(c.brake),
                           unit8(c.handbrake)};
    if (const uint8_t back = unit8(-c.throttle)) d.push_back(back);
    return d;
}
inline bool readControls(const std::vector<uint8_t>& d, Controls& c) {
    if (d.size() < 4) return false;
    c.steer = static_cast<int8_t>(d[0]) / 127.f;
    c.throttle = d.size() > 4 && d[4] ? d[4] / -255.f : d[1] / 255.f;
    c.brake = d[2] / 255.f;
    c.handbrake = d[3] / 255.f;
    return true;
}
// Worth sending again: a change a player would see (or 1 s passed, for a node lost with a late joiner: the server
// keeps the newest anyway).
inline bool controlsChanged(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.size() != b.size()) return true;
    if (std::abs(static_cast<int8_t>(a[0]) - static_cast<int8_t>(b[0])) > 3) return true;
    for (size_t i = 1; i < a.size(); ++i)
        if (std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])) > 8) return true;
    return false;
}

struct Melee {
    uint8_t phase = 0;
    uint16_t target = 0;
    uint64_t weapon = 0;
    float pos[3] = {0, 0, 0};
    uint32_t action = 0;  // the move it starts (melee action hash), 0: none said
    uint32_t clips = 0;   // the animations its game plays it with (the melee task's set id), 0: not known
    bool movesCome = false;  // read: it is from a client that says each move, so a fight with none yet has had no blow
};
// `movesTold`: we can read our moves. If not (another build of the game), none can be in it, and the move is left out: with
// it the others would take a fight of ours for one with no blow yet, and never let their game fight for our copy.
inline std::vector<uint8_t> meleeData(const Melee& m, bool movesTold = true) {
    std::vector<uint8_t> d(1 + 2 + 8 + 12 + (movesTold ? 4 + 4 : 0));
    d[0] = m.phase;
    std::memcpy(d.data() + 1, &m.target, 2);
    std::memcpy(d.data() + 3, &m.weapon, 8);
    std::memcpy(d.data() + 11, m.pos, 12);
    if (!movesTold) return d;
    std::memcpy(d.data() + 23, &m.action, 4);
    std::memcpy(d.data() + 27, &m.clips, 4);
    return d;
}
inline bool readMelee(const std::vector<uint8_t>& d, Melee& m) {
    if (d.size() < 3) return false;
    m = Melee{};
    m.phase = d[0];
    std::memcpy(&m.target, d.data() + 1, 2);
    if (d.size() >= 11) std::memcpy(&m.weapon, d.data() + 3, 8);
    if (d.size() >= 23) std::memcpy(m.pos, d.data() + 11, 12);
    if (d.size() >= 27) std::memcpy(&m.action, d.data() + 23, 4);
    m.movesCome = d.size() >= 31;
    if (m.movesCome) std::memcpy(&m.clips, d.data() + 27, 4);
    return true;
}

// What still counts of an event its copy could not play at its moment (it lay on the ground, the game hung): 2 s late
// nothing is played, but a MELEE still says whom its player fights, and that its fight is over.
constexpr uint32_t kEventLateMs = 2000;
constexpr bool eventCounts(uint8_t kind, uint32_t lateMs) { return lateMs <= kEventLateMs || kind == EVENT_MELEE; }

// A blow is begun within kMeleeMoveWaitMs of its moment, or not at all.
constexpr bool blowCounts(uint32_t lateMs) { return lateMs <= kMeleeMoveWaitMs; }

// What a copy's body does is looked at only while the copy is driven. Dead, knocked down or in a car it is not, and the blow
// or the reaction it was in stays as it was. Not looked at for this long, it is in neither: every blow of ours beside a
// player we had just knocked out made us proof for 3 s more, and the world's people could not hurt us there.
constexpr uint64_t kMeleeSeenMs = 250;

// A copy's side of its player's fight: whom it fights, as last told, the blow it is to begin, and what its body does of it.
// What needs the game is in animsync.h.
struct CopyFight {
    Melee melee;                 // the last EVENT_MELEE that changed the fight
    bool meleeOn = false;
    uint64_t meleeAt = 0;        // when the fight was last told
    uint64_t meleeSince = 0;     // when it started
    bool movesHeard = false;     // its player's moves come (meleeAiFights)
    // The blow its copy is told until it plays. It keeps the rival it was thrown at: before the copy can begin it, the fight
    // may be over (a jab and away), or go on with somebody else.
    uint32_t moveWant = 0;       // the move (melee action hash), 0 none
    uint32_t moveClips = 0;      // the set of animations its player's game played the last one from
    uint16_t moveTarget = 0;     // 0: at the air
    uint64_t moveAt = 0;         // since when it is wanted
    uint64_t moveAskAt = 0;      // when its copy was last told
    int moveAsks = 0;            // ... and how many times
    uint32_t movePlaying = 0;    // the move of its player's it is playing, since movePlayAt
    uint64_t movePlayAt = 0;
    uint64_t moveClipAt = 0;     // ... and since when its animation runs, 0: it is still loading
    uint64_t moveLookAt = 0;     // when that was last looked at (over)
    bool moveAgain = false;      // the move last wanted was told once more, at the air (brokeOff)
    uint64_t reactsAt = 0;       // it reacts to a blow since then
    uint64_t meleeSeenAt = 0;    // when its moves and reactions were last looked at (meleeRemote)
    uint64_t meleeTasked = 0;    // an older client's fight: when its copy was last given to the fighting AI
    bool meleeLeashed = false;   // ... and it walks back to its pose (anim::meleeLeashed)
    // Does its game still start moves on it (frozenCopy)?
    bool struck = false;         // it reacted to a blow since it last played a move of its player's
    bool moveBegan = false;      // told the move wanted, it began another: its game does start moves
    int moveMisses = 0;          // moves told since it was struck that it did nothing with
    bool frozen = false;         // it starts none any more: made again (combatsync.h)
    uint64_t frozenAt = 0;       // when that last happened

    // The MELEE of its player, `id`. True: the fight is another one now (it starts, ends, or has another rival). Its end
    // does not take back a blow not begun yet.
    bool hear(Melee m, uint16_t id, uint64_t now) {
        if (m.target == id) m.target = 0;  // named as its own rival: its copy would be told to strike itself
        meleeAt = now;
        if (meleeOn && m.phase && m.target == melee.target) {  // the same fight, said again (every 4 s) or a move
            melee.weapon = m.weapon;                           // a knife drawn or put away since the fight started
            return false;
        }
        if (m.phase && !meleeOn) meleeSince = now;
        melee = m;
        meleeOn = m.phase != 0;
        return true;
    }
    void want(uint32_t move, uint32_t clips, uint64_t now) {
        moveWant = move;
        moveClips = clips;
        moveTarget = melee.target;
        moveAt = now;
        moveAsks = 0;
        moveBegan = moveAgain = false;
    }
    // Every frame, before `over`. True: its game ended the blow as it had just begun, and it is wanted again, at the air.
    bool brokeOff(uint32_t current, uint64_t now) {
        if (!movePlaying || current || moveWant || moveAgain || now - (moveClipAt ? moveClipAt : movePlayAt) >= kBrokeOffMs) return false;
        moveWant = movePlaying;
        movePlaying = 0;
        moveTarget = 0;
        moveAt = now;
        moveAsks = 0;
        moveBegan = false;
        moveAgain = true;
        return true;
    }
    // It is in a blow, about to begin one, or left to the fighting AI.
    bool striking() const { return moveWant || movePlaying || meleeTasked; }
    // The same, and whether it reacts to a blow, as somebody else is to take it: only if it was seen just now.
    bool strikesNow(uint64_t now) const { return striking() && meleeSeenAt + kMeleeSeenMs >= now; }
    bool reactsNow(uint64_t now) const { return reactsAt && meleeSeenAt + kMeleeSeenMs >= now; }
    // The move its body plays this frame (0 none); `reaction`: to a blow it got.
    void seen(uint32_t move, bool reaction) {
        if (move && reaction && !struck) {
            struck = true;
            moveMisses = 0;
        }
        if (move && !reaction && move != moveWant && moveAsks) moveBegan = true;
    }
    void plays(uint64_t now, bool clipRuns = true) {
        movePlaying = moveWant;
        movePlayAt = now;
        moveClipAt = clipRuns ? now : 0;
        moveWant = 0;
        meleeTasked = 0;
        struck = frozen = false;
        moveMisses = 0;
    }
    // Every frame, with the move its body plays and whether that one's animation runs. True: its blow is over, or its game
    // is about to go on from it by itself.
    bool over(uint32_t current, bool clipRuns, uint64_t now, const GoesOn& goesOn) {
        const uint64_t frameMs = now - moveLookAt;
        moveLookAt = now;
        if (!movePlaying) return false;
        if (!moveClipAt && clipRuns && current == movePlaying) moveClipAt = now;
        if (moveWant) return false;
        return moveClipAt ? moveOver(movePlaying, current, now - moveClipAt, goesOn.hold(movePlaying, frameMs))
                          : moveOver(movePlaying, current, now - movePlayAt);
    }
    // The move wanted is given up, or another comes in its place. Told it once, its copy had no time to begin it.
    void missed(bool dead, uint64_t now) {
        if (moveAsks > 1 && !moveBegan) ++moveMisses;
        frozen = !dead && frozenCopy(struck, moveMisses, frozenAt ? now - frozenAt : kFrozenRemakeMs);
    }
    // Its copy has another body: the fight goes on, but what the old one was told, and did, does not count for it.
    void newBody() {
        moveAsks = moveMisses = 0;
        moveBegan = struck = frozen = meleeLeashed = false;
        movePlaying = 0;
        meleeTasked = reactsAt = 0;
    }
};

// Our own fight: which EVENT_MELEE goes out, and when. `starts` every frame with the move, the game's task that plays it
// and its clips read then, so a blow goes out the frame it starts and the same move twice in a row is two; `look` when it
// says so, and 10 times a second.
constexpr uint64_t kMeleeSayAgainMs = 4000;
// The game gives each move a task of its own (all 1264 of ours that came right after another, 2026-12-23). So the same move
// in a new task is thrown again with no gap: the last two blows of a knife's combo are, and nobody was told of the second.
// Begun anew sooner than this (the game does so with a reaction, 34 and 49 ms on) it is still the one already told.
constexpr uint64_t kMeleeSameAgainMs = 100;
constexpr uint64_t kMeleeClipsWaitMs = 50;  // the game names a move's clips a frame or two after the move
struct OurFight {
    enum class Say { Nothing, Starts, Changes, Again, Ends };
    bool on = false;
    uint16_t target = 0;
    uint64_t saidAt = 0;
    uint32_t move = 0;  // the move last seen on our ped, 0 between moves
    uint64_t task = 0;  // ... and its task
    uint64_t moveAt = 0;  // when a move was last said
    uint32_t next = 0;  // a move that started, not sent yet: its clips are not known yet
    uint64_t nextAt = 0;
    // True: `moveNow` just started and can be sent. Until then `look` is given `move`, what we already said.
    bool starts(uint32_t moveNow, uint64_t taskNow, uint32_t clips, uint64_t now) {
        if (moveNow && moveNow == move && taskNow != task && now - moveAt >= kMeleeSameAgainMs) move = next = 0;
        task = taskNow;
        if (moveNow != next) nextAt = now;
        next = moveNow;
        if (!moveNow) move = 0;
        return moveNow && moveNow != move && (clips || now - nextAt >= kMeleeClipsWaitMs);
    }
    // `action`: the move to send with it, 0 none.
    Say look(bool in, uint16_t targetNow, uint32_t moveNow, uint64_t now, uint32_t& action) {
        action = moveNow && moveNow != move ? moveNow : 0;
        if (action) moveAt = now;
        move = moveNow;
        Say say = Say::Nothing;
        if (in != on) say = in ? Say::Starts : Say::Ends;
        else if (in && targetNow != target) say = Say::Changes;
        else if (in && (action || now - saidAt >= kMeleeSayAgainMs)) say = Say::Again;
        if (say == Say::Nothing) return say;
        on = in;
        target = targetNow;
        saidAt = now;
        return say;
    }
};

}  // namespace anim
