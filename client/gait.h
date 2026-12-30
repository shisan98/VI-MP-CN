// How fast a player goes, told from its buttons and its speed, and how a running copy is kept going; no game
// (gait_test.exe checks it). The game side is vimp.cpp (stateFlags, keepStraight, drive).
//
// Why (staging, 2026-12-16, 0.3.3-beta.7): a player sprinting at 5.2-5.6 m/s was sent as "run" (IS_PED_SPRINTING
// never said it), so its copy was given a run's pace (blend 2.5) and went 2-3.6 m/s, fell 2-4 m behind and was placed
// ahead every few seconds: "it stops, then a cut, then it is somewhere else". And at that speed the copy's go-straight
// order (8 m ahead, renewed past half way) was renewed every 1-1.5 s, each one restarting its stride.
// - The sprint button held (INPUT_SPRINT, the joaat of V's name, as INPUT_VEH_EXIT already is) while
//   going over kSprintHeldMps, or going over kSprintMps whatever the buttons say, is a sprint.
// - A running copy's go-straight order looks kHorizonS of its speed ahead (at least 8 m) and is
//   renewed once less than kRenewPart of that is left, not at a fixed 4 m, or every 3 s.
// - The pace held on a running copy is the one that goes at its player's speed (blendFor), a sprint included. Before
//   (until 0.3.6-beta.5) a sprint's copy was always given blend 3, which goes 7.2 m/s, and anything over 4.8 m/s is a
//   sprint: a player running at 5.0 had a copy that wanted to go 7.2 and was moved back about 16 times a second. The
//   game loses the frame after each of those moves, so one frame in three stood still: "like 5 fps" (2026-12-20).
#pragma once
#include <cmath>
#include <cstdint>

namespace gait {

constexpr uint8_t STILL = 0, WALK = 1, RUN = 2, SPRINT = 3;
constexpr float kSprintMps = 4.8f;      // faster than this on foot is a sprint, whatever the game says
constexpr float kSprintHeldMps = 3.0f;  // with the sprint button held, faster than this is a sprint
constexpr float kRunMps = 2.4f;         // the game said walk but it goes faster than this: a run
// Seconds of its speed. An order renewed on the way is now and then (3 of about 130, 2026-12-21) not taken until the one
// before ends: at 3 s that end was 1.7 s off, and the copy braked there, stood and was placed 6 m. At 8 s the next
// renewals come (every 3 s) well before the end.
constexpr float kHorizonS = 8.0f;
constexpr float kMinHorizonM = 8.0f;
constexpr float kRenewPart = 0.4f;

// The gait to send: what the game said (0-3), raised by the speed and the sprint button. Never lowered.
inline uint8_t fromInput(uint8_t said, float speedMps, bool sprintHeld) {
    if (speedMps < 0.5f) return said;
    uint8_t g = said;
    if (speedMps > kSprintMps || (sprintHeld && speedMps > kSprintHeldMps)) g = SPRINT;
    else if (speedMps > kRunMps && g < RUN) g = RUN;
    return g > said ? g : said;
}

// How far ahead a go-straight order looks at this speed, and how much of it may be left before a new one.
inline float horizon(float speedMps) { return std::fmax(kMinHorizonM, kHorizonS * speedMps); }
inline float renewWhenLeft(float horizonM) { return kRenewPart * horizonM; }

// The move blend ratio that makes a copy go at a speed (m/s), as measured on 1.0.2.1 with the default model: a copy
// under a go-straight order held at each ratio for 6 s on a flat runway (2026-12-20). It is steep between 1.7 and 2 and
// nearly flat above. The move rate override (0.8 to 1.15) did not change the speed at 2 or 3.
inline float blendFor(float speedMps) {
    constexpr float kMps[] = {1.9f, 2.1f, 2.3f, 2.7f, 3.4f, 4.4f, 4.75f, 5.05f, 5.4f, 5.7f, 6.1f, 6.45f, 6.9f, 7.2f};
    constexpr float kBlend[] = {1.0f, 1.2f, 1.4f, 1.55f, 1.7f, 1.8f, 1.85f, 1.9f, 1.95f, 2.0f, 2.25f, 2.5f, 2.75f, 3.0f};
    constexpr int n = sizeof kMps / sizeof kMps[0];
    if (!(speedMps > 0.05f)) return 0.0f;
    if (speedMps <= kMps[0]) return std::fmax(0.3f, speedMps / kMps[0]);
    for (int i = 1; i < n; ++i)
        if (speedMps <= kMps[i])
            return kBlend[i - 1] + (kBlend[i] - kBlend[i - 1]) * (speedMps - kMps[i - 1]) / (kMps[i] - kMps[i - 1]);
    return 3.0f;
}

// A copy setting off into a run gets one order, at the top pace: its player's newest pose says it is a run from the first
// one (the gait is the stick's), while the speed takes a second to grow. Orders went out at the speed of the first poses
// (a go-to at a walk, a go-straight at a walk 0.2 s later, one at a run 0.2 s after that), and the copy often walked a
// second before it ran and fell 6-7 m behind.
constexpr float kStartShare = 0.6f;     // of its player's speed: slower than this, the copy is setting off
constexpr float kStartRunMps = 1.9f;    // a pose over this is no walk, whatever its gait says
inline bool startsRunning(float ownMps, float drawnMps, float newestMps, uint8_t newestGait) {
    return ownMps < kStartShare * std::fmax(drawnMps, 0.5f) && (newestGait >= RUN || newestMps > kStartRunMps);
}
// A walk sets off at a walk's pace at least: ordered at its player's first poses (0.4 m/s, blend 0.35) the copy stood for
// up to 2 s and was 4 m behind a walk that catches up 0.3 m a second.
// Under blend 1.55 the game sets off slowly: over 1.05 m/s after 1.5 s, and the copy of a 1.75 m/s walk was 2 m behind.
// From 1.55 up it takes 0.9 s (a person 0.4), so a walk that is over 1 m/s sets off at 1.6. A slower one does not: its
// copy went 1.9 m ahead of a 0.8 m/s walk (measured in the game, 2026-12-21).
constexpr float kWalkStart = 0.9f, kBriskStart = 1.6f, kBriskMps = 1.0f, kStoodMps = 0.15f;
inline float walkStartBlend(float newestMps) { return newestMps > kBriskMps ? kBriskStart : kWalkStart; }
// How fast a copy goes the way its player goes (m/s), 0 when it goes another way: one still walking back to its spot at
// 1 m/s has not set off with its player.
inline float ownAlong(const float own[2], const float way[2]) {
    const float l = std::hypot(way[0], way[1]);
    return l > 0.05f ? std::fmax(0.0f, (own[0] * way[0] + own[1] * way[1]) / l) : std::hypot(own[0], own[1]);
}
// The first order decides how fast a copy sets off, and no later one mends it: given at its player's first poses (blend
// 0.4-0.9) and again at 1.6 or 3.0 0.2 s on, the copy walked at 1 m/s for 1.8 s, up to 5.6 m behind a 3.4 m/s walk. So a
// walk's first order waits until its player goes over kBriskMps, or for kFirstPosesMs (a slow walk). A run is known from
// its gait and does not wait: it would be 0.1-0.2 m later.
constexpr uint64_t kFirstPosesMs = 300;
inline bool tooSoonToTell(float newestMps, uint64_t sinceStoodMs, bool startsRun) {
    return !startsRun && newestMps > kStoodMps && newestMps <= kBriskMps && sinceStoodMs < kFirstPosesMs;
}
inline float walkStart(float blend, float ownMps, float drawnMps, float newestMps) {
    return drawnMps > 0.3f && ownMps < kStartShare * drawnMps ? std::fmax(blend, walkStartBlend(newestMps)) : blend;
}
// The speed a copy is to go at to close a gap along its way (m, 0 and up): 0.6 m/s a metre, and for a run 0.8 more for
// each metre over kCatchFromM: 2 m behind a run of 5.0 it was held at 6.2 while the game's top is 7.2. (No faster: a
// velocity written on a running copy, up to 9 m/s, changed nothing: 7.2 at most in 232 measures, 2026-12-21.)
constexpr float kCatchFromM = 0.6f, kWalkCatchFar = 1.5f;
inline float catchPace(float mps, float behindM) {
    return mps + 0.6f * behindM + (mps > kRunMps ? 0.8f * std::fmax(0.0f, behindM - kCatchFromM) : 0.0f);
}
// The most a walk speeds up to catch up: its catchup, and half as fast again when it is well behind.
inline float walkCap(float mps, float behindM, float walkCatchup) {
    return mps * (behindM > kCatchFromM ? std::fmax(walkCatchup, kWalkCatchFar) : walkCatchup);
}
// Its player's newest pose moves off while the one drawn still stands: the copy is told to go now. It takes 0.4-0.6 s to
// get going, and waiting until the drawn pose moved made it 1.2 m late for a walk.
inline bool leaves(float ownMps, float drawnMps, float newestMps) {
    return ownMps < 0.3f && drawnMps <= 0.5f && newestMps > 0.5f && newestMps > drawnMps + 0.1f;
}
// A standing copy is eased to its player's exact spot by moving it a little each frame, but only while its player stands
// too. Eased as its player set off, a copy out of the camera's view (the game updates those about every 90 ms) took 0.7 s
// to start instead of 0.1: 24 of 177 starts, 2 of 193 without it. In view it did not happen (0 of 176, 2026-12-21).
inline bool easesInPlace(float drawnMps, float newestMps) { return drawnMps <= 0.05f && newestMps <= 0.05f; }
// A copy that stands takes 0.5-1 s to get going, longer when it has to turn round first, and a new order starts that
// again: asked every 0.6 s (a run) or every 0.2 s (a go-to its spot) some never left. How long an order that has not
// moved the copy yet is left alone.
constexpr uint64_t kSetOffMs = 1300, kDeadOrderMs = 600;
inline bool orderDead(float ownMps, uint64_t sinceMs, bool starting) { return ownMps < 0.3f && sinceMs > (starting ? kSetOffMs : kDeadOrderMs); }
// And its player turning meanwhile is no reason for another one, up to kSetOffTurn (the cosine: 75 degrees): it leaves, and
// is turned as it goes. Each turn of over 8 degrees was, and the copy of someone walking about in small curves stood for
// 3 s at a time, 4.5 m behind (Freeroam, 2026-12-25: 8 orders in those 3 s, 0.0 m/s).
constexpr float kSetOffTurn = 0.26f;
inline bool leaveToSetOff(float ownMps, uint64_t sinceMs, float cosTurn) { return ownMps < 0.3f && sinceMs <= kSetOffMs && cosTurn > kSetOffTurn; }
inline bool goToRepeats(uint64_t sinceMs, float movedGoalM) { return sinceMs < kSetOffMs && movedGoalM < 0.3f; }
// The pace written in a go-straight order; the one held every frame (blendFor) sets the speed. Once a copy goes, a
// running order says the pace it needs: one renewed at 3 made the copy surge to 7 m/s.
constexpr float kRunOrder = 1.55f;      // an order from here up is a run's: more pace is held, not ordered again
inline float orderPace(float blend, uint8_t gait, bool starting) {
    return starting ? 3.0f : gait >= RUN ? std::fmax(kRunOrder, blend) : blend;
}
inline bool orderTooSlow(float ordered, float wanted) { return ordered >= 0.0f && ordered < kRunOrder && wanted - ordered > 0.5f; }
inline float orderSpeed(float speed, uint8_t gait) {
    return gait == RUN ? std::fmax(speed, 4.0f) : gait == SPRINT ? std::fmax(speed, 6.5f) : speed;
}

// A player lets go of the stick about 1 s and 2.3 m before standing still, and its poses say so: the gait falls to STILL
// while it still goes 3.5-4 m/s. Its copy is to brake then, with the game's own brake, over the same way.
// A runner's speed goes up and down with every step (3.9, 3.0, 3.6 m/s in 120 ms, testdata/rec-larp1.csv), and each way
// down was taken for a stop: 100 of 148 brakes of running copies were taken back 0.17 s later, the copy lost its stride
// and 15 of them ended in a placing (a full server, 2026-12-22). So slowing down counts once the fastest of its last
// kStrideMs is well under the fastest before that, or the newest pose is far under it. A real stop (6 m/s2) is known
// about 0.16 s later than before.
constexpr int kStrideMs = 130, kBeforeMs = 450;
constexpr float kDropMps = 0.8f, kHardDrop = 0.6f;
struct Peaks {
    float recent = 0.0f, before = 0.0f;
    void add(int agoMs, float mps) {  // each pose, agoMs before the newest
        if (agoMs < 0 || agoMs > kBeforeMs) return;
        float& top = agoMs <= kStrideMs ? recent : before;
        top = std::fmax(top, mps);
    }
};
inline bool slowsDown(const Peaks& p, float newestMps) {
    return p.before - p.recent > kDropMps || newestMps < kHardDrop * p.before;
}
// While it may be a stop and is not known yet, a copy near its place drops to its player's newest speed (no catching up,
// but never under 0.6 of the drawn one): the pace is held, not ordered, so a step taken for a stop costs no stride.
inline float easedPace(float paceMps, float drawnMps, float newestMps) {
    return std::fmin(paceMps, std::fmax(newestMps, 0.6f * drawnMps));
}
inline bool lettingGo(uint8_t newestGait, float newestMps, float brakeMps2, bool slowsDown) {
    return newestMps < 0.3f || newestGait == STILL || (brakeMps2 > 3.0f && slowsDown);
}
inline float brakePath(float mps) { return 0.08f * mps * mps; }  // measured on a player: 1.9 m from 4.8 m/s, 0.8 from 2.9
// wayM: from the copy to where its player will stand (its newest pose and brakePath from there).
// A walk brakes as soon as its player lets go: a walking copy takes as long to stop as its player, and one that waited
// went 1.1 m past the spot (1.4 at most) and walked back; braked at once it stands 0.14 m short of it. Only when the
// stick is let go (released), not when a run slows down to a walk: that player goes on.
constexpr float kWalkBrakeMps = 1.0f, kRunBrakeMps = 2.4f;
inline bool brakeNow(float ownMps, float wayM, bool released) {
    return ownMps > kRunBrakeMps ? wayM <= brakePath(ownMps) + 0.1f * ownMps : released && ownMps > kWalkBrakeMps;
}
// Too near the spot to stop at it with the go-to: that one passes it and runs on under the same order until its player
// moves again. Of the brakes watched for 0.7 s with under half of brakePath left, 22 of 25 runners went over 0.8 m past the
// spot, 4.8 m at most; with more left, 3 of 9 (fights, 2026-12-23). It is told to stand instead. leftM: along its way,
// under 0 once past.
inline bool brakeTooLate(float ownMps, float leftM) { return ownMps > kWalkBrakeMps && leftM < 0.5f * brakePath(ownMps); }
// Its player goes on after all: over the slowest it went since. (Any single pose that slows less is not that.)
// Or it slowed down to a walk and walks on at a steady pace (slowsMps2 under 1): that copy stopped with its brake and
// stood 2.5 s, until the brake timed out, 4 m behind. (With no brake at all for it, the copy went 1.5 m ahead.)
inline bool goesOn(float newestMps, float slowestMps, uint8_t newestGait, float slowsMps2) {
    return newestMps > slowestMps + 0.8f || (newestGait != STILL && newestMps > kBriskMps && slowsMps2 < 1.0f);
}

// A running copy that has to be placed is put at its player's newest pose, not at the one drawn (~0.25 s, 1.4 m, before
// it): it starts from a stand, takes 0.5-1 s to run again, and from the drawn pose it was often over the limit again and
// placed twice (11 of 49 placings within 3 s of the one before, 2026-12-22). Only while its player runs on, and never
// further than poses can be apart.
constexpr float kPlaceAheadMaxM = 3.0f;
inline bool placesAtNewest(float drawnMps, float newestMps, float apartM) {
    return drawnMps > kRunMps && newestMps > kRunMps && apartM <= kPlaceAheadMaxM;
}

// Close a standing jump's height error over about 100 ms. Limit the correction
// after missed poses and don't keep injecting upward speed at the apex.
inline float standingJumpVz(float heightError, float senderVz) {
    if (!std::isfinite(heightError) || !std::isfinite(senderVz)) return 0;
    const float correction = std::fmax(-3.5f, std::fmin(3.5f, heightError * 10.0f));
    return std::fmax(-8.0f, std::fmin(5.0f, senderVz + correction));
}

inline float standingJumpGain(float distance) {
    return distance > 0.15f ? 1.5f / distance : 10.0f;
}

// The copy's jump rises sooner after its order than its player does after IS_PED_JUMPING: ordered at once it was over
// before its player reached the top (12 cm of 17).
constexpr uint32_t kStandingJumpDelayMs = 120;
// A running player leaves the ground only about 0.35 s after IS_PED_JUMPING (it takes its last step first), and the copy
// rises at once when told: it was down again while its player was at the top. So a moving copy runs on, and is told to
// jump when its player's newest pose has risen this much over the lowest one since the event, or after this long.
constexpr float kRunJumpRiseM = 0.02f;
constexpr uint64_t kRunJumpWaitMs = 450;
// Not looked at for this long meanwhile (its copy climbed, fell or lay): that jump is over, it is not played late.
constexpr uint64_t kRunJumpStaleMs = kRunJumpWaitMs + 200;
inline bool runJumpStale(uint64_t sinceMs) { return sinceMs > kRunJumpStaleMs; }
inline bool runJumpDue(float riseM, uint64_t sinceMs) { return riseM > kRunJumpRiseM || sinceMs >= kRunJumpWaitMs; }
// From the first frame of the jump animation the way forward is held (standingJumpGain); the height is matched only
// from here on, so that the take-off keeps its own rise.
constexpr uint64_t kStandingJumpLiftMs = 80;
inline bool standingJumpLifts(uint64_t sinceAnimMs) { return sinceAnimMs >= kStandingJumpLiftMs; }
// A standing jump still in the air when kJumpHoldMs ends is held until it lands or its player moves off, 1.4 s at
// most: let go in the air it walked on, up to 0.8 m from its spot.
constexpr uint64_t kStandingJumpMaxMs = 1400;
inline bool standingJumpHeld(bool animated, bool landed, float senderMps, uint64_t sinceJumpMs) {
    return animated && !landed && senderMps < 0.5f && sinceJumpMs < kStandingJumpMaxMs;
}

// A copy walks to its player's place over the ground, and nothing looked at the height until it was 8 m off. So one whose player
// climbed on a parked car stayed on the ground under them: twice for about 15 s, 1.3 and 2.2 m down and 0.1 m beside (Freeroam,
// 2026-12-26). (On a car that drives, ride.h holds it.) One left on top while its player went down is the same.
// It is put at its player's height once it has been like that for a moment. What they stand on may not be here: a copy that does
// not stay up there is tried once more, and then left alone until its player has gone somewhere else.
struct Storey {
    static constexpr float kApartM = 0.8f, kMostM = 8.0f, kBesideM = 1.0f, kUpMps = 1.0f, kElsewhereM = 3.0f;
    static constexpr uint64_t kWaitMs = 600, kLookMs = 1000;
    static constexpr int kTries = 2;
    uint64_t since = 0, putAt = 0;
    int tries = 0;
    float at[3] = {};  // where it was put
    // Each frame that it stands or walks and its player does too. off: its player's place less its own. True: put it there.
    bool step(const float pose[3], const float off[3], float upMps, uint64_t now) {
        if (tries && std::hypot(std::hypot(pose[0] - at[0], pose[1] - at[1]), pose[2] - at[2]) > kElsewhereM) tries = 0;
        const float z = std::fabs(off[2]);
        if (!(z >= kApartM && z < kMostM) || !(std::hypot(off[0], off[1]) < kBesideM) || !(std::fabs(upMps) < kUpMps)) {
            since = 0;
            if (tries && z < kApartM && now - putAt >= kLookMs) tries = 0;  // it stayed
            return false;
        }
        if (!since) since = now;
        if (now - since < kWaitMs || tries >= kTries) return false;
        for (int i = 0; i < 3; ++i) at[i] = pose[i];
        putAt = now, since = 0;
        ++tries;
        return true;
    }
};

// A copy that stands takes a while to get into a run: one put at its player's place still went under 1 m/s 1.4 s later. It is
// put there when 8 m behind. A player at 5.5 m/s takes longer than that to be 8 m on again; at 7 m/s not, so it never ran: it
// went 0.4 to 1.2 m/s with the order for the top pace, was put 8 m on, and so on for the whole sprint (Freeroam, 2026-12-26, two
// players: 13 of the 25 seconds one of them sprinted on had such a placing, against 1 of 15 in a session of slower runs).
// So a copy put there while its player runs is given the running motion at once, with its player's speed; and so is one that
// has fallen this far behind while it still gets going, before it comes to a placing.
struct RunKick {
    static constexpr float kPlayerMps = 4.0f, kShare = 0.45f;  // its player's speed; the copy's share of it
    static constexpr float kBehindM = 2.0f;
    static constexpr uint64_t kAgainMs = 1500, kCheckMs = 500;
    uint64_t at = 0, checkAt = 0;
    static bool runs(float drawnMps, float newestMps) { return std::fmin(drawnMps, newestMps) > kPlayerMps; }
    void given(uint64_t now) { at = now, checkAt = now + kCheckMs; }
    // Once a frame. told: it has an order to run, and nothing else moves it.
    bool due(bool told, float own, float drawn, float newest, float behindM, uint64_t now) {
        if (!told || !std::isfinite(own + drawn + newest + behindM) || !runs(drawn, newest)) return false;
        if (behindM < kBehindM || own > kShare * drawn || (at && now - at < kAgainMs)) return false;
        given(now);
        return true;
    }
    // When to look how fast it goes after that (the log). Once.
    bool looks(uint64_t now) {
        if (!checkAt || now < checkAt) return false;
        checkAt = 0;
        return true;
    }
};

// A copy told to run as fast as it can that does not: after a fall from 800 m both copies of a session went 2.7 m/s for the
// next 30 s, whatever pace they were given (their players 5.5 and 6.8), and were put 8 m on every 2.5 s; before it, and once
// they had stood a while, they kept up (Freeroam, 2026-12-25). What slows them is not known: the log says what the game
// tells of it. First the copy is rested (its stamina is its own, and its player's is not in it); if that changes nothing
// it is made again, as the ones that kept up had not been through that fall.
struct SlowRun {
    enum Do : uint8_t { NONE, REST, REMAKE };
    static constexpr float kPlayerMps = 4.0f, kShare = 0.65f;
    static constexpr float kLeastMps = 1.0f;  // slower than this something is in its way: a new copy would stand there too
    static constexpr uint64_t kWatchMs = 4000, kGapMs = 300, kRemakeMs = 60000;
    uint64_t from = 0, last = 0, remadeAt = 0;
    float ownSum = 0, playerSum = 0, secs = 0;
    float ownMps = 0, playerMps = 0;  // of the last watch, for the log
    bool rested = false;

    // Once a frame. told: its player runs, it is behind and it has an order to run.
    Do step(bool told, float own, float player, uint64_t now) {
        if (!told || !std::isfinite(own) || !std::isfinite(player)) {
            if (last && now - last > kGapMs) from = last = 0;
            return NONE;
        }
        if (!from || now - last > kGapMs) {
            from = last = now;
            ownSum = playerSum = secs = 0;
        }
        const float dt = static_cast<float>(now - last) / 1000.0f;
        last = now;
        if (now - from < kSetOffMs) return NONE;  // it is still getting going
        ownSum += own * dt;
        playerSum += player * dt;
        secs += dt;
        if (secs * 1000.0f < static_cast<float>(kWatchMs)) return NONE;
        ownMps = ownSum / secs;
        playerMps = playerSum / secs;
        ownSum = playerSum = secs = 0;
        if (ownMps >= kShare * playerMps) {
            rested = false;
            return NONE;
        }
        if (ownMps < kLeastMps) return NONE;
        if (!rested) {
            rested = true;
            return REST;
        }
        if (remadeAt && now - remadeAt < kRemakeMs) return NONE;
        remadeAt = now;
        rested = false;
        from = last = 0;
        return REMAKE;
    }
};

}  // namespace gait
