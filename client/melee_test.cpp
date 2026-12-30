// melee_test: a fight between two players with no game: what the attacker's client says (anim::OurFight) and what the
// other's copy does with it (anim::CopyFight, moveStep, meleeAiFights), against a pretend fighter that does what the game
// was seen to do in December 2026: told a move between moves it plays it a frame later, told one during another it
// ignores it, a cut move is gone at once, and a move whose clips it was not given shows nothing. What the game draws is
// not here.
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include "anim.h"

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

constexpr uint32_t kJab = 0x6762E804, kHook = 0x3CFEF157;
struct Blow { uint64_t at; uint32_t move; uint64_t len; };
struct Sent { uint64_t at; Melee m; };

static uint32_t playing(const std::vector<Blow>& blows, uint64_t t) {
    for (const Blow& b : blows)
        if (t >= b.at && t < b.at + b.len) return b.move;
    return 0;
}

constexpr uint32_t kClips = 0x72B95DA7;  // a pretend set of animations for each move: the move ^ this
static uint64_t startOf(const std::vector<Blow>& blows, uint64_t t) {
    for (const Blow& b : blows)
        if (t >= b.at && t < b.at + b.len) return b.at;
    return 0;
}

// The attacker's client, one frame every `frameMs`: a fight from the first blow to `end`.
static std::vector<Sent> attack(const std::vector<Blow>& blows, uint64_t end, uint64_t frameMs, uint64_t clipsLate = 0) {
    OurFight f;
    std::vector<Sent> out;
    uint64_t last = 0;
    for (uint64_t t = 1000; t < end + 1000; t += frameMs) {
        const uint32_t move = playing(blows, t);
        const uint32_t clips = move && t >= startOf(blows, t) + clipsLate ? move ^ kClips : 0;
        const bool starts = f.starts(move, startOf(blows, t), clips, t);  // each blow has a task of its own
        if (!starts && t - last < 100) continue;
        last = t;
        bool in = t >= blows.front().at && t < end;
        uint32_t action = 0;
        OurFight::Say say = f.look(in, in ? 7 : 0, starts ? move : f.move, t, action);
        if (say == OurFight::Say::Nothing) continue;
        Melee m, back;
        m.phase = in;
        m.target = in ? 7 : 0;
        m.action = action;
        m.clips = action ? clips : 0;
        CHECK(readMelee(meleeData(m), back));
        out.push_back({t, back});
    }
    return out;
}

// The pretend fighter. `deaf`: how many orders it lets pass (it was getting up, say).
struct Fighter {
    uint32_t move = 0, told = 0;
    uint16_t toldAt = 0;
    uint64_t until = 0, len = 0;
    int deaf = 0;
    bool fights = false;  // still in its player's fight at the end
    std::vector<uint32_t> played;
    std::vector<uint16_t> at;  // whom each was thrown at
    void frame(uint64_t t) {
        if (move && t >= until) move = 0;
        if (!move && told) {
            move = told;
            until = t + len;
            played.push_back(move);
            at.push_back(toldAt);
        }
        told = 0;
    }
    void cut() { move = told = 0; }
    void tell(uint32_t m, uint16_t whom) {
        if (deaf && deaf--) return;
        if (!move) told = m, toldAt = whom;
    }
};

// The other's client: each event comes out `delay` ms after it was said, or once its copy can be driven again (not between
// `heldFrom` and `heldTo`: it lies on the ground, the game hangs). Its rival lies until `liesTo`: no blow begins at it.
static Fighter watched(const std::vector<Sent>& sent, uint64_t delay, uint64_t frameMs, uint64_t len, int deaf = 0,
                       uint64_t heldFrom = 0, uint64_t heldTo = 0, uint64_t liesTo = 0) {
    Fighter ped;
    ped.len = len;
    ped.deaf = deaf;
    CopyFight copy;
    size_t next = 0;
    for (uint64_t t = 1000; t < sent.back().at + delay + 3000; t += frameMs) {
        ped.frame(t);
        if (t >= heldFrom && t < heldTo) continue;
        for (; next < sent.size() && sent[next].at + delay <= t; ++next) {
            const Melee& m = sent[next].m;
            const uint32_t late = static_cast<uint32_t>(t - (sent[next].at + delay));
            if (!eventCounts(EVENT_MELEE, late)) continue;
            copy.hear(m, 3, t);
            if (!m.action || !blowCounts(late)) continue;
            copy.want(m.action, m.clips, t);
            CHECK(copy.moveClips == (m.action ^ kClips));  // its clips come with every blow
        }
        if (!copy.moveWant) continue;
        switch (moveStep(ped.move == copy.moveWant, ped.move, copy.moveAsks, t - copy.moveAt, t - copy.moveAskAt, true, t < liesTo)) {
            case MoveDo::Plays:
            case MoveDo::TooLate: copy.moveWant = 0; break;
            case MoveDo::Wait: break;
            case MoveDo::CutAndTell: ped.cut(); [[fallthrough]];
            case MoveDo::Tell: {
                const uint16_t whom = strikesAir(copy.moveAsks, t < liesTo) ? 0 : copy.moveTarget;
                ++copy.moveAsks;
                copy.moveAskAt = t;
                if (!whom || t >= liesTo) ped.tell(copy.moveWant, whom);
                break;
            }
        }
    }
    ped.fights = copy.meleeOn;
    return ped;
}
static std::vector<uint32_t> watch(const std::vector<Sent>& sent, uint64_t delay, uint64_t frameMs, uint64_t len) {
    return watched(sent, delay, frameMs, len).played;
}

static std::vector<uint32_t> moves(const std::vector<Blow>& b) {
    std::vector<uint32_t> v;
    for (const Blow& x : b) v.push_back(x.move);
    return v;
}

// Every blow of a fight reaches the copy once and in order, at every frame rate, whatever is between the blows.
static void everyBlowOnce() {
    for (uint64_t frame : {7, 16, 33, 50})
        for (uint64_t delay : {50, 100, 250})
            for (uint64_t gap : {60, 110, 300})
                for (uint64_t phase = 0; phase < 100; phase += 13) {
                    if (gap < 2 * frame) continue;  // no frame falls between the blows
                    std::vector<Blow> b;
                    uint64_t t = 2000 + phase;
                    for (uint32_t m : {kJab, kJab, kHook, kJab, kJab, kJab, kHook, kHook}) {
                        b.push_back({t, m, 500});
                        t += 500 + gap;
                    }
                    // The copy's move lasts a little longer than its player's: it is still in it when the next comes.
                    CHECK(watch(attack(b, t, frame), delay, frame, 500) == moves(b));
                    CHECK(watch(attack(b, t, frame), delay, frame, 700) == moves(b));
                    CHECK(watch(attack(b, t, frame, 30), delay, frame, 700) == moves(b));  // the clips named a little later
                }
}

// The same move thrown again with no gap (the last two of a knife's combo): only its task is new, and it is a blow too.
static void noGap() {
    for (uint64_t frame : {7, 16, 33, 50})
        for (uint64_t t = 2000; t < 2100; t += 13) {
            const std::vector<Blow> b = {{t, kJab, 782}, {t + 782, kJab, 1200}, {t + 1982, kHook, 500}, {t + 2482, kHook, 500}};
            CHECK(watch(attack(b, t + 2982, frame), 100, frame, 700) == moves(b));
            CHECK(watch(attack(b, t + 2982, frame, 30), 100, frame, 700) == moves(b));
        }
    OurFight f;
    uint32_t action = 0;
    CHECK(f.starts(kJab, 1, 5, 1000) && f.look(true, 7, kJab, 1000, action) == OurFight::Say::Starts && action == kJab);
    CHECK(!f.starts(kJab, 2, 5, 1034) && !f.starts(kJab, 2, 5, 1200));  // begun anew at once: one blow
    CHECK(f.starts(kJab, 3, 5, 1500) && f.look(true, 7, kJab, 1500, action) == OurFight::Say::Again && action == kJab);
    CHECK(!f.starts(kJab, 3, 5, 1516) && !f.starts(kJab, 3, 5, 1900));
}

// One jab and away: the fight is over before its copy could begin the blow (it let the first order pass, or start and end
// reached it in one frame). It is still thrown at its rival, not at the air.
static void itsOwnRival() {
    for (uint64_t end = 2020; end < 2600; end += 35) {
        const std::vector<Sent> s = attack({{2000, kJab, 500}}, end, 16);
        for (int deaf : {0, 1, 2}) {
            const Fighter f = watched(s, 100, 16, 500, deaf);
            CHECK(f.played == std::vector<uint32_t>{kJab} && f.at == std::vector<uint16_t>{7});
        }
        const Fighter f = watched(s, 100, 16, 500, 0, 2050, 2750);
        CHECK(f.played == std::vector<uint32_t>{kJab} && f.at == std::vector<uint16_t>{7});
    }

    CopyFight c;
    Melee m;
    m.phase = 1, m.target = 7, m.weapon = 5;
    CHECK(c.hear(m, 3, 1000) && c.meleeOn && c.meleeSince == 1000);
    m.weapon = 6;
    CHECK(!c.hear(m, 3, 1500) && c.melee.weapon == 6 && c.meleeAt == 1500 && c.meleeSince == 1000);
    c.want(kJab, 9, 1500);
    m.target = 8;  // it turns on somebody else: the blow under way was not for them
    CHECK(c.hear(m, 3, 1600) && c.meleeOn && c.melee.target == 8 && c.moveTarget == 7 && c.moveWant == kJab && c.moveClips == 9);
    c.want(kHook, 9, 1700);
    CHECK(c.moveTarget == 8);
    CHECK(c.hear(Melee{}, 3, 1800) && !c.meleeOn && !c.melee.target && c.moveTarget == 8 && c.moveWant == kHook);

    // One that names itself (a hostile client) fights no one.
    m.target = 3;
    CHECK(c.hear(m, 3, 2000) && c.meleeOn && !c.melee.target);
    c.want(kJab, 9, 2000);
    CHECK(!c.moveTarget && !c.hear(m, 3, 2100));
}

// Its rival has just fallen: the blow is thrown at the air. Up again by the second time it is told, or never down, it is
// struck, and so is one that lies when the game does begin the blow at it.
static void rivalLies() {
    const std::vector<Sent> s = attack({{2000, kJab, 500}}, 2600, 16);
    for (uint64_t liesTo : {2300, 2700, 4000}) {
        const Fighter f = watched(s, 100, 16, 500, 0, 0, 0, liesTo);
        CHECK(f.played == std::vector<uint32_t>{kJab} && f.at == std::vector<uint16_t>{0});
    }
    CHECK(watched(s, 100, 16, 500, 0, 0, 0, 2150).at == std::vector<uint16_t>{7});
    for (int deaf : {0, 1, 3}) CHECK(watched(s, 100, 16, 500, deaf).at == std::vector<uint16_t>{7});
    CHECK(moveStep(true, kJab, 1, 60, 16, true, true) == MoveDo::Plays);
    CHECK(moveStep(false, 0, 1, 60, kMeleeAirAskMs - 1, true, true) == MoveDo::Wait);
    CHECK(moveStep(false, 0, 1, 60, kMeleeAirAskMs, true, true) == MoveDo::CutAndTell);
    CHECK(moveStep(false, 0, 1, 60, kMeleeAirAskMs, true, false) == MoveDo::Wait);  // it stands: it may be the copy that lies
    CHECK(moveStep(false, 0, 2, 120, kMeleeAirAskMs, true, true) == MoveDo::Wait);
}

// Its game drops a blow as it begins: thrown once more, at the air. Not one that was seen, that a blow it got ended, or that
// the next one follows.
static void brokenOff() {
    GoesOn g;
    CopyFight c;
    Melee m;
    m.phase = 1, m.target = 7;
    c.hear(m, 3, 900);
    c.want(kJab, 9, 1000);
    c.plays(1016, false);
    CHECK(!c.brokeOff(kJab, 1033) && !c.over(kJab, true, 1033, g));
    CHECK(!c.brokeOff(kHook, 1050));  // struck
    CHECK(c.brokeOff(0, 1050) && !c.over(0, false, 1050, g));
    CHECK(c.moveWant == kJab && c.moveClips == 9 && !c.moveTarget && !c.moveAsks && c.striking());
    c.plays(1066);
    CHECK(!c.brokeOff(0, 1083) && c.over(0, false, 1083, g));  // once
    c.want(kJab, 9, 2000);
    CHECK(c.moveTarget == 7);
    c.plays(2016);
    CHECK(!c.brokeOff(0, 2016 + kBrokeOffMs));
    c.want(kJab, 9, 3000);
    c.plays(3016);
    c.want(kHook, 9, 3030);
    CHECK(!c.brokeOff(0, 3033) && c.moveWant == kHook);
}

// What was said while its copy could not be driven comes out at once. That the fight is over counts however late; a blow
// only while there is still time to begin it.
static void heldBack() {
    const std::vector<Sent> s = attack({{1200, kHook, 300}, {2000, kJab, 500}}, 2600, 16);
    for (uint64_t held = 150; held < 3900; held += 100) {  // from 1700 on; the jab is due at 2100, the end at 2700
        const Fighter f = watched(s, 100, 16, 300, 0, 1700, 1700 + held);
        const bool inTime = 1700 + held < 2100 + kMeleeMoveWaitMs;
        CHECK(!f.fights);
        CHECK(f.played == (inTime ? std::vector<uint32_t>{kHook, kJab} : std::vector<uint32_t>{kHook}));
    }
    CHECK(eventCounts(EVENT_MELEE, 60'000) && eventCounts(1, kEventLateMs) && !eventCounts(1, kEventLateMs + 1));
}

// A copy whose game starts nothing any more after a blow it got is made again. Not one that was told each move once at most,
// that began others instead (its player's are moves this game does not know), or that missed them before it was struck; nor
// the new body, for what the old one missed.
static void madeAgain() {
    constexpr uint32_t kFall = 0x0B51;
    // A blow told `asks` times and given up; meanwhile its copy began `other`.
    const auto misses = [](CopyFight& c, uint64_t t, int asks, uint32_t other = 0) {
        c.want(kJab, 0, t);
        c.moveAsks = asks;
        c.seen(other, false);
        c.missed(false, t + kMeleeMoveWaitMs);
        c.moveWant = 0;
        return c.frozen;
    };
    CopyFight c;
    CHECK(!misses(c, 1000, 5) && !misses(c, 2000, 5));
    c.seen(kFall, true);
    CHECK(!misses(c, 3000, 5));
    c.seen(kFall, true);
    CHECK(misses(c, 4000, 5));

    CopyFight other;
    other.seen(kFall, true);
    for (uint64_t t = 1000; t < 9000; t += 1000) CHECK(!misses(other, t, 5, kHook));
    for (uint64_t t = 9000; t < 12'000; t += 1000) CHECK(!misses(other, t, 1));
    CHECK(!misses(other, 12'000, 5) && misses(other, 13'000, 5));
    other.want(kHook, 0, 14'000);
    other.plays(14'050);
    CHECK(!other.frozen && !other.moveWant && other.movePlaying == kHook && !misses(other, 15'000, 5));

    CopyFight body;
    body.seen(kFall, true);
    CHECK(!misses(body, 1000, 5));
    body.want(kHook, 0, 2000);
    body.moveAsks = 3;
    body.meleeTasked = 1900;
    body.newBody();
    CHECK(!body.meleeTasked && body.moveWant == kHook);
    CHECK(moveStep(false, 0, body.moveAsks, 50, 50, true) == MoveDo::Tell);
    body.seen(kFall, true);
    CHECK(!misses(body, 3000, 5));
    body.missed(true, 4000);
    CHECK(!body.frozen);  // its player is dead
}

// A copy told to strike us at 1000 has hold of us from `from` to `to`: when it is stopped (0: never).
static uint64_t grabStoppedAt(uint64_t from, uint64_t to, bool proof) {
    GrabWatch g;
    for (uint64_t t = 1000; t < 20'000; t += 16) {
        if (!g.by(1000, t)) {
            g = {};
            continue;
        }
        g.look(t >= from && t < to, t);
        if (g.stop(proof, t)) return t;
    }
    return 0;
}
static void grabbed() {
    CHECK(!grabStoppedAt(1600, 3100, true) && !grabStoppedAt(1600, 4500, true));  // a throw lets go by itself
    for (uint64_t from = 1016; from < 1000 + kStrikeMs - 16; from += 100) {
        const uint64_t at = grabStoppedAt(from, 60'000, true);  // one that does not, though its player does nothing more
        CHECK(at >= from + kGrabMaxMs && at <= from + kGrabMaxMs + 32);
        const uint64_t open = grabStoppedAt(from, 60'000, false);
        CHECK(open >= from && open <= from + 16);
    }
    CHECK(!grabStoppedAt(1000 + kStrikeMs + 16, 60'000, true));  // long after its blow: somebody else's
    GrabWatch g;
    g.look(true, 1600);
    CHECK(g.sure(1, 1000) && !g.sure(2, 1000) && !g.sure(1, 2000));  // two at us; or it struck on while it held us
}

// A copy's blow at #7 lands on us too, `lands` ms after it was told (23-12: 157 ms), for `takes` of our `health`. What it
// takes is given back a frame later, a death is not. Did we die of it, and were we proof?
struct Beside { bool died, proof; };
static Beside besideThem(int health, int takes, uint64_t lands, float distM, bool byAi) {
    CopyFight copy;
    BlowProof is;
    bool bit = false;
    uint64_t until = 0;
    Beside r{false, false};
    for (uint64_t t = 2000 - 160; t < 4000; t += 16) {
        // As a frame goes: our proof, then what the copy is told, then the game.
        if (proofBeside(copy.striking(), distM, health)) until = t + kMeleeProofMs;
        if (is.due(t < until)) {
            const int to = is.step(false, t < until, bit);
            if (to >= 0) bit = to != 0;
        }
        r.proof = r.proof || bit;
        if (t == 2000) {
            Melee m;
            m.phase = 1;
            m.target = 7;
            copy.hear(m, 5, t);
            if (byAi) copy.meleeTasked = t;
            else copy.want(kJab, 0, t);
        }
        if (t == 2048 && copy.moveWant) copy.plays(t);
        if (t >= 2000 + lands && t < 2016 + lands && !bit) r.died = takes >= health;
    }
    return r;
}
// A blow of ours at `t` 2000 that lasts `lastsMs`; the copy reacts to it from the next frame on, and that takes 10 of our health
// `backMs` on. What is left of `health`?
static int afterStrikingBack(int health, uint64_t backMs, uint64_t lastsMs, float distM, bool copyReacts) {
    BlowProof is;
    bool bit = false;
    uint64_t until = 0;
    for (uint64_t t = 1840; t < 8000; t += 16) {
        const bool weStrike = t >= 2000 && t < 2000 + lastsMs, reacts = copyReacts && t >= 2016 && t < 2016 + lastsMs;
        if (proofStrikesBack(weStrike, reacts, distM)) until = t + kMeleeProofMs;
        if (is.due(t < until)) {
            const int to = is.step(false, t < until, bit);
            if (to >= 0) bit = to != 0;
        }
        if (t >= 2000 + backMs && t < 2016 + backMs && !bit) health -= 10;
    }
    CHECK(!bit);  // and it is over some time after the blow
    return health;
}
static void strikesBack() {
    for (int health : {5, 10, 60, 170})
        for (uint64_t back : {750u, 951u})
            for (uint64_t lasts : {500u, 760u, 1000u})  // our move may end first
                CHECK(afterStrikingBack(health, back, lasts, 1.2f, true) == health);
    // Not ours to stop: a copy that does not react to us, or is far off (the world's people can hurt us then).
    CHECK(afterStrikingBack(170, 750, 760, 1.2f, false) == 160 && afterStrikingBack(170, 750, 760, 6.0f, true) == 160);
    CHECK(!proofStrikesBack(false, true, 1.2f));  // it reacts to somebody else's
}
// A copy beside us strikes, or reacts to a blow of ours, from 1000 on; at 3000 its player dies, falls or gets into a car, and
// it is not driven any more: what it was doing stays as it was. We go on striking there. When are we proof for the last time?
static uint64_t proofUntil(int health, bool strikes) {
    CopyFight copy;
    uint64_t until = 0, last = 0;
    for (uint64_t t = 1000; t < 60'000; t += 16) {
        if (proofBeside(copy.strikesNow(t), 1.2f, health) || proofStrikesBack(true, copy.reactsNow(t), 1.2f)) until = t + kMeleeProofMs;
        if (t < until) last = t;
        if (t >= 3000) continue;
        copy.meleeSeenAt = t;
        if (t > 1000) continue;
        if (!strikes) copy.reactsAt = t;
        else copy.want(kJab, 0, t), copy.plays(t);
    }
    CHECK(strikes ? copy.striking() : copy.reactsAt != 0);
    return last;
}
static void leftAsItWas() {
    for (bool strikes : {false, true}) {
        const uint64_t last = proofUntil(20, strikes);
        CHECK(last >= 3000 + kMeleeProofMs - 32 && last <= 3000 + kMeleeSeenMs + kMeleeProofMs);
    }
    CHECK(proofUntil(170, false) >= 5900 && !proofUntil(170, true));  // with more health only for what strikes back
    CopyFight body;
    body.reactsAt = body.meleeSeenAt = 1000;
    CHECK(body.reactsNow(1000 + kMeleeSeenMs) && !body.reactsNow(1001 + kMeleeSeenMs) && !body.strikesNow(1000));
    body.newBody();
    CHECK(!body.reactsNow(1000));
}
static void besideUs() {
    for (int health : {1, 20, 31, 45})
        for (uint64_t lands = 32; lands < 1000; lands += 48)
            for (bool ai : {false, true}) CHECK(!besideThem(health, 45, lands, 1.2f, ai).died);
    CHECK(!besideThem(170, 31, 157, 1.2f, false).proof);  // given back: the world's people can still hurt us
    CHECK(!besideThem(20, 31, 157, 12.0f, false).proof);  // out of its reach
    CHECK(besideThem(20, 31, 157, 1.2f, false).proof && !CopyFight{}.striking());
}

static void whatIsSaid() {
    std::vector<Sent> s = attack({{2000, kJab, 500}}, 14'000, 16);
    CHECK(s.size() >= 4 && s.front().m.phase == 1 && s.front().m.action == kJab && s.back().m.phase == 0);
    // A blow goes out the frame it starts, not at the next of 10 looks a second; with its clips late, once they are known,
    // and without them after kMeleeClipsWaitMs.
    for (uint64_t at = 2000; at < 2100; at += 7) {
        for (const Sent& e : attack({{at, kJab, 500}}, 4000, 16))
            if (e.m.action) CHECK(e.at < at + 16);
        for (const Sent& e : attack({{at, kJab, 500}}, 4000, 16, 400))
            if (e.m.action) CHECK(e.at >= at + kMeleeClipsWaitMs && e.at < at + kMeleeClipsWaitMs + 32 && !e.m.clips);
    }
    int withMove = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        withMove += s[i].m.action != 0;
        if (i) CHECK(s[i].at - s[i - 1].at <= kMeleeSayAgainMs + 150);  // a receiver ends a fight silent for 8 s
    }
    CHECK(withMove == 1);  // said again, but the blow only once

    OurFight f;
    uint32_t a = 0;
    using Say = OurFight::Say;
    CHECK(f.look(false, 0, 0, 100, a) == Say::Nothing);
    CHECK(f.look(true, 3, 0, 200, a) == Say::Starts && !a);
    CHECK(f.look(true, 3, 0, 300, a) == Say::Nothing);
    CHECK(f.look(true, 4, kHook, 400, a) == Say::Changes && a == kHook && f.target == 4);
    CHECK(f.look(true, 4, kHook, 500, a) == Say::Nothing);  // one long move is one blow
    CHECK(f.look(true, 4, kJab, 600, a) == Say::Again && a == kJab);
    CHECK(f.look(false, 0, 0, 700, a) == Say::Ends && !a && !f.on);
}

static void blowProof() {
    BlowProof p;
    CHECK(p.due(false) && p.step(true, false, false) == -1);                              // a fresh game: nothing to take away
    CHECK(!p.due(false) && p.due(true) && p.step(false, true, false) == 1);               // a fight
    CHECK(p.on && p.step(false, true, true) == -1 && p.on);                               // ... goes on
    CHECK(p.due(false) && p.step(false, false, true) == 0 && !p.on && !p.due(false));     // ... and its end
    CHECK(p.step(false, true, true) == -1 && p.on && p.step(false, false, true) == -1);   // a script's own stays
    BlowProof r;  // loaded again in mid-fight: what was left goes, with a fight on or not
    CHECK(r.step(true, false, true) == 0 && !r.on);
    BlowProof f;
    CHECK(f.step(true, true, true) == -1 && f.on && f.step(false, false, true) == 0);
    BlowProof d;  // our ped changes in mid-fight, and the proof comes along or not
    d.step(true, false, false), d.step(false, true, false);
    BlowProof e = d;
    CHECK(d.due(false) && d.step(true, false, true) == 0 && !d.on);
    CHECK(e.due(true) && e.step(true, true, true) == -1 && e.on && e.step(false, false, true) == 0);
    BlowProof s;  // a script's proof on the new ped, no fight of ours: not looked at
    s.step(true, false, false);
    CHECK(!s.due(false));

    // A script takes it off in mid-fight, ours or its own: on again at the next frame, and off with the fight.
    for (bool own : {false, true}) {
        BlowProof c;
        bool bit = own;
        const auto frame = [&](bool want) {
            const int to = c.due(want) ? c.step(false, want, bit) : -1;
            if (to >= 0) bit = to != 0;
        };
        c.step(true, false, false);
        for (int i = 0; i < 60; ++i) {
            frame(true);
            CHECK(bit);
            if (i % 20 == 10) bit = false;
        }
        frame(false);
        CHECK(!bit && !c.on);
    }
}

// When a copy that begins `move` at 1000, its animation loaded at 1000 + `loadMs`, is let go, looked at every `frameMs`: ms
// since the animation began. Its own game keeps playing the move all along.
static uint64_t letGoAfter(const GoesOn& g, uint32_t move, uint64_t frameMs, uint64_t loadMs) {
    CopyFight copy;
    copy.want(move, 0, 1000);
    copy.plays(1000, loadMs == 0);
    uint64_t began = 0;
    for (uint64_t t = 1000 + frameMs;; t += frameMs) {
        const bool runs = t >= 1000 + loadMs;
        if (!began && runs) began = loadMs ? t : 1000;
        if (copy.over(move, runs, t, g)) return t - (began ? began : 1000);
        if (t > 9000) return 9000;
    }
}

// A blow from which the copy's game goes on by itself to a grab is over before it does, at any frame rate and however long
// its animation took to load. The others last as long as before.
static void goesOn() {
    GoesOn g;
    const std::pair<uint32_t, uint64_t> own[] = {
        {0x166DD667, 547}, {0x22ECD05B, 547}, {0x5F8ACE02, 709}, {0x081C98BD, 709}, {0x87A62352, 515}};
    for (uint64_t frame : {7, 16, 33, 66})
        for (uint64_t load : {0, 50, 200, 700}) {
            for (const auto& [move, at] : own) {
                const uint64_t ms = letGoAfter(g, move, frame, load);
                CHECK(ms + kGoesOnMarginMs < at && ms + 130 >= at);  // just before it: the blow has long landed
            }
            const uint64_t jab = letGoAfter(g, kJab, frame, load);
            CHECK(jab >= kMeleeMoveHoldMs && jab < kMeleeMoveHoldMs + frame);
        }
    CHECK(letGoAfter(g, kJab, 16, 5000) < kMeleeMoveHoldMs + 16);  // an animation that never comes

    // Another one that grabbed us is let go before it from then on. Not a grab its player tried, which goes on at once, nor a
    // blow that did it so soon that little of it would be left.
    g.saw(kJab, 480);
    CHECK(letGoAfter(g, kJab, 16, 0) < 480);
    g.saw(kJab, 440);
    g.saw(kJab, 520);
    CHECK(letGoAfter(g, kJab, 16, 0) < 440);
    g.saw(0x632CE0C1, 50);
    g.saw(0x8B87C320, 199);
    g.saw(0, 400);
    CHECK(letGoAfter(g, 0x632CE0C1, 16, 0) >= kMeleeMoveHoldMs && letGoAfter(g, 0x8B87C320, 16, 0) >= kMeleeMoveHoldMs);
    CHECK(g.at.size() == 6);

    // Told the next blow meanwhile, or gone on to another: as before.
    CopyFight copy;
    copy.want(0x166DD667, 0, 1000);
    copy.plays(1000);
    CHECK(!copy.over(0x166DD667, true, 1016, g) && copy.over(kHook, true, 1032, g));
    copy.want(kHook, 0, 1040);
    CHECK(!copy.over(0x166DD667, true, 1900, g));
}

static void steps() {
    const uint64_t never = 1'000'000;
    CHECK(!reactionCut(5000, 1.0f) && !reactionCut(kReactionKeepMs - 1, 4.0f) && reactionCut(kReactionKeepMs, 1.6f));
    CHECK(frozenCopy(true, kFrozenMisses, never) && !frozenCopy(true, kFrozenMisses - 1, never));
    CHECK(!frozenCopy(false, 50, never) && !frozenCopy(true, 50, kFrozenRemakeMs - 1));
    CHECK(moveStep(false, 0, 0, 0, never, true) == MoveDo::Tell);
    CHECK(moveStep(false, kHook, 0, 0, never, true) == MoveDo::CutAndTell);
    CHECK(moveStep(true, kJab, 0, 0, never, true) == MoveDo::CutAndTell);  // still in the same one from before
    CHECK(moveStep(true, 0, 0, 0, never, true) == MoveDo::CutAndTell);     // the move cannot be read, only asked about
    CHECK(moveStep(false, kHook, 1, 50, 50, true) == MoveDo::CutAndTell);  // the game began another instead: cut it too
    CHECK(moveStep(false, 0, 1, 50, 50, true) == MoveDo::Wait);            // told, about to begin: not told every frame
    CHECK(moveStep(false, 0, 1, 250, kMeleeMoveAskMs, true) == MoveDo::CutAndTell);  // it lies or gets up: cut first
    CHECK(moveStep(true, kJab, 1, 50, 50, true) == MoveDo::Plays);
    CHECK(moveStep(false, 0, 3, kMeleeMoveWaitMs + 1, 50, true) == MoveDo::TooLate);
    CHECK(moveStep(false, kHook, 0, 10, never, false) == MoveDo::Wait);
    CHECK(moveStep(false, kHook, kMeleeMoveAsks - 1, 200, 35, true) == MoveDo::CutAndTell);
    CHECK(moveStep(false, kHook, kMeleeMoveAsks, 200, 35, true) == MoveDo::TooLate);  // not a move of this game
    CHECK(moveStep(true, kJab, kMeleeMoveAsks, 200, 35, true) == MoveDo::Plays);

    CHECK(!moveOver(kJab, kJab, 100));
    CHECK(moveOver(kJab, kHook, 100) && moveOver(kJab, 0, 100));  // the game's own next move, or none
    CHECK(moveOver(kJab, kJab, kMeleeMoveHoldMs));                // the game keeps the hash long after the blow

    CHECK(ownMove(kHook, false, 0, kJab, false) && ownMove(kHook, false, kJab, 0, false) && ownMove(kHook, false, 0, 0, false));
    CHECK(!ownMove(kHook, true, 0, kJab, false));   // it was struck
    CHECK(!ownMove(kJab, false, 0, kJab, false) && !ownMove(kJab, false, kJab, 0, false) && !ownMove(0, false, 0, kJab, false));
    CHECK(!ownMove(kHook, false, 0, 0, true));      // an older client's fight, left to the AI

    // The clips go after the move: an older reader stops before them. A fight with no blow yet says that blows are told.
    Melee m, back;
    m.phase = 1;
    CHECK(meleeData(m).size() == 31 && readMelee(meleeData(m), back) && !back.action && !back.clips && back.movesCome);
    m.action = kJab;
    m.clips = 5;
    CHECK(meleeData(m).size() == 31 && readMelee(meleeData(m), back) && back.action == kJab && back.clips == 5);
    std::vector<uint8_t> old = meleeData(m);
    old.resize(27);
    CHECK(readMelee(old, back) && back.action == kJab && !back.clips && !back.movesCome);
    old.resize(23);
    CHECK(readMelee(old, back) && back.phase == 1 && !back.action && !back.movesCome);
    old.resize(2);
    CHECK(!readMelee(old, back));

    // One that cannot read its moves does not say that it tells them: the game fights for its copy, as for an older client's.
    CHECK(readMelee(meleeData(m, false), back) && back.phase == 1 && back.target == m.target && !back.action);
    CHECK(meleeData(m, false).size() == 23 && meleeAiFights(back.movesCome, kMeleeAiAfterMs));
}

// Its player struck: does it still stand there, or did it walk away? One frame each 16 ms.
static uint64_t walksAwayAt(uint64_t reactsAt, uint64_t from, uint64_t to, float mps, uint64_t gapAt = 0) {
    WalksOff w;
    for (uint64_t t = 1000; t < 6000; t += 16) {
        if (gapAt && t >= gapAt && t < gapAt + 400) continue;
        if (w.look(t >= from && t < to ? mps : 0.0f, t, t >= reactsAt ? reactsAt : 0)) return t;
    }
    return 0;
}

static void walksAway() {
    CHECK(!walksAwayAt(2000, 2000, 3083, 2.5f));  // the longest stagger that was seen
    CHECK(!walksAwayAt(2000, 2000, 3002, 4.4f));  // thrown
    CHECK(!walksAwayAt(2000, 2000, 6000, 0.9f));  // stepping about
    const uint64_t walks = walksAwayAt(2000, 2500, 6000, 1.5f), ran = walksAwayAt(2000, 1500, 6000, 5.0f);
    CHECK(walks >= 2500 + kWalksOffMs && walks < 2500 + kWalksOffMs + 40);
    CHECK(ran >= 2000 && ran < 2000 + kWalksOffMs + 40);
    WalksOff struck;  // struck as it runs: the reaction is given its time
    bool cut = false;
    for (uint64_t t = 1500; t < 2000 + kWalksOffMs; t += 16) cut = struck.look(5.0f, t, t >= 2000 ? 2000 : t) || cut;
    CHECK(!cut);
    const uint64_t gap = walksAwayAt(1, 2000, 6000, 1.5f, 2300);  // not drawn for a while: counted from there
    CHECK(gap >= 2700 + kWalksOffMs);
    // An older client's copy is the AI's only while its player stays in the fight.
    CHECK(meleeAiFights(false, kMeleeAiAfterMs) && !meleeAiFights(false, kMeleeAiAfterMs, true) && !meleeAiFights(true, 9000));
}

// A copy `off` m from its pose, carried away at `carried` m/s by its reaction for 1 s: how far off at the most and at the
// end, and its fastest step.
static void glide(float off, float carried, float player, float& most, float& end, float& fastest) {
    const float dt = 0.016f, k = 1.0f - std::exp(-8.0f * dt);
    most = fastest = 0;
    for (int i = 0; i < 62; ++i) {
        const float s = slides(off, 8.0f) ? slideStep(off, k, player, dt) : 0.0f;
        off += carried * dt - s;
        most = std::fmax(most, off), fastest = std::fmax(fastest, s / dt);
    }
    end = off;
}

static void glides() {
    float most, end, fastest;
    glide(0, 4.5f, 0, most, end, fastest);  // thrown: it stays by its player
    CHECK(most < 0.7f && fastest <= kSlideMps + 0.01f);
    glide(2.0f, 0, 0, most, end, fastest);  // 2 m off when struck: back within the second, no faster than a run
    CHECK(end < 0.05f && fastest <= kSlideMps + 0.01f);
    glide(1.0f, 7.0f, 7.0f, most, end, fastest);  // its player sprints on
    CHECK(end < 1.0f);
    glide(3.2f, 4.6f, 4.6f, most, end, fastest);  // struck 3 m behind its running player: it comes back to it
    CHECK(most < 3.3f && end < 1.0f);
    CHECK(!slides(8.1f, 8.0f));
}

static void headings() {
    const float deg = 0.01745329f;
    const auto near = [&](float a, float b) { return std::fabs(std::remainder(a - b, 6.2831853f)) < 0.001f; };
    CHECK(near(blowHeading(270 * deg, false, 90 * deg), 270 * deg));  // at another copy: as its player stood
    CHECK(near(blowHeading(270 * deg, true, 250 * deg), 250 * deg));  // at us: where we are here
    CHECK(near(blowHeading(350 * deg, true, 20 * deg), 20 * deg) && near(blowHeading(-170 * deg, true, 170 * deg), 170 * deg));
    CHECK(near(blowHeading(270 * deg, true, 90 * deg), 270 * deg));   // its player throws it backwards
    float h = 350 * deg;  // turned through north, never the long way round
    for (int i = 0; i < 60; ++i) {
        h = turnPart(h, 20 * deg, 0.12f);
        CHECK(std::fabs(std::remainder(h - 5 * deg, 6.2831853f)) < 16 * deg);
    }
    CHECK(std::fabs(std::remainder(h - 20 * deg, 6.2831853f)) < 0.1f * deg);
    CHECK(facesUs(0, 80 * deg) && !facesUs(0, 100 * deg) && facesUs(10 * deg, 300 * deg) && !facesUs(10 * deg, 200 * deg));
}

// A copy whose blow ended behind a player going at `mps`. It walks by itself from `walksAt` ms on, and only in a frame it
// was not slid in: the gap at `ms`.
static float handedOver(float mps, uint64_t walksAt, uint64_t ms, uint64_t& slidUntil) {
    HandOver h;
    h.begin(1000);
    const float vel[2] = {mps, 0};
    float copy = 0, player = 0;
    slidUntil = 0;
    for (uint64_t t = 0; t < ms; t += 16) {
        const float at[2] = {copy, 0};
        const bool slid = h.slides(at, vel, player - copy, false, 1000 + t);
        if (slid) copy += slideStep(player - copy, 0.12f, mps, 0.016f), slidUntil = t;
        else if (t >= walksAt) copy += mps * 0.016f;
        player += mps * 0.016f;
    }
    return player - copy;
}

static void handOver() {
    uint64_t until = 0;
    CHECK(handedOver(4.6f, 400, 700, until) < 1.2f);        // 1.8 m without
    CHECK(until > 300 && until < 520);                      // it walks: let go
    CHECK(handedOver(1.5f, 500, 700, until) < 0.4f);        // 0.75 m without
    handedOver(4.6f, 5000, 2000, until);                    // it never walks: not slid for good
    CHECK(until < HandOver::kMs);
    CHECK(handedOver(0.5f, 5000, 700, until) > 0.3f && until == 0);  // its player hardly moves: left alone
    HandOver none;
    const float at[2] = {}, vel[2] = {4.6f, 0};
    CHECK(!none.slides(at, vel, 0.4f, true, 5000));                     // no blow before it
}

// Running at 4.2 m/s for 3 s, in a fight or not, a copy that sets off after 0.6 s and then makes `share` of its player's
// speed: how far off it is at the most, and at the end.
static void runsAlong(bool fights, float share, float& most, float& end) {
    HandOver h;
    const float v = 4.2f, vel[2] = {v, 0};
    float copy = 0, player = 0;
    most = 0;
    for (uint64_t t = 0; t < 3000; t += 16) {
        const float at[2] = {copy, 0};
        if (h.slides(at, vel, player - copy, fights, 1000 + t)) copy += slideStep(player - copy, 0.18f, v, 0.016f);
        else if (t > 600) copy += share * v * 0.016f;
        player += v * 0.016f;
        most = std::fmax(most, player - copy);
    }
    end = player - copy;
}

static void keepsUp() {
    float most, end;
    runsAlong(false, 0.6f, most, end);
    CHECK(end > 4.0f);  // the game's own walk, out of a fight: follow.h's matter
    runsAlong(true, 0.6f, most, end);
    CHECK(most < 1.0f && end < 1.0f);
    HandOver h;
    const float at[2] = {}, runs[2] = {4.2f, 0}, stands[2] = {};
    CHECK(h.slides(at, runs, 0.6f, true, 1000) && h.slides(at, runs, 0.3f, true, 1016));
    CHECK(!h.slides(at, runs, 0.2f, true, 1032) && !h.slides(at, runs, 0.3f, true, 1048));  // near: it walks by itself
    CHECK(h.slides(at, runs, 0.6f, true, 2000) && !h.slides(at, runs, 0.6f, false, 2016));  // the fight is over
    CHECK(h.slides(at, runs, 0.6f, true, 3000) && !h.slides(at, stands, 0.6f, true, 3016));  // its player stands
}

// Its player stands and it runs on past them at 5.5 m/s for 1 s, whatever it was told: how far at the most, and at the end.
static void runsPast(bool fights, float& most, float& end) {
    HandOver h;
    const float stands[2] = {};
    float off = most = 0;
    for (uint64_t t = 0; t < 1200; t += 16) {
        const float at[2] = {off, 0};
        if (h.slides(at, stands, off, fights, 1000 + t)) off -= slideStep(off, 0.12f, 0, 0.016f);
        else if (t < 1000) off += 5.5f * 0.016f;
        most = std::fmax(most, off);
    }
    end = off;
}

static void comesBack() {
    float most, end;
    runsPast(false, most, end);
    CHECK(end > 5.0f);  // out of a fight: follow.h's matter
    runsPast(true, most, end);
    CHECK(most < 1.0f && end < 0.7f);
    CHECK(HandOver::holds(true, 0, 4.2f, 9000) && HandOver::holds(false, 6000, 0.0f, 9000));   // in the fight, and just after it
    CHECK(!HandOver::holds(false, 6000, 4.2f, 9000) && !HandOver::holds(false, 5000, 0.0f, 9000));  // it runs on; long over
    CHECK(!HandOver::holds(false, 0, 0.0f, 9000));                                             // it never fought
    HandOver h;
    const float at[2] = {}, stands[2] = {};
    for (int i = 0; i < 20; ++i) CHECK(!h.slides(at, stands, 1.6f - 0.03f * i, true, 1000 + 16 * i));  // it walks up to its player
    for (int i = 0; i < 20; ++i) CHECK(!h.slides(at, stands, 0.6f + 0.002f * i, true, 2000 + 16 * i));  // it drifts
}

static void oldOrder() {
    CHECK(oldOrderGoesOn(true, false));    // struck as it walked: that order is ended with the reaction
    CHECK(!oldOrderGoesOn(false, false));  // struck standing: nothing to end
    CHECK(!oldOrderGoesOn(true, true));    // the fighting AI's task is not ended
}

static void guardLeft() {
    GuardLeft g;
    CHECK(!g.due(false, true, 9000));                    // never struck
    g.at = 10000;
    CHECK(!g.due(false, true, 10000 + kGuardMs - 1));    // it may be getting up
    CHECK(!g.due(true, true, 20000) && !g.due(false, false, 20000));  // the fight goes on; it walks
    CHECK(g.due(false, true, 20016) && !g.due(false, true, 20032));   // let go, once
}

// A move that takes whoever it is at along is played at the air; one is learned by the same answer, soon after it, twice.
static void takenAlong() {
    Pulls p;
    CHECK(p.pulls(0x56E4BEE1) && p.pulls(0x9DD4F469) && !p.pulls(kJab) && !p.pulls(0));
    CHECK(!p.saw(0x56E4BEE1, 0x7DF3B37B, 30));  // known: nothing to learn
    CHECK(!p.saw(kJab, kHook, 40) && !p.pulls(kJab));
    CHECK(!p.saw(kJab, 0x1234, 40) && !p.pulls(kJab));  // another one: our player's own, by chance
    CHECK(!p.saw(kJab, 0x1234, kPullMs + 1) && !p.pulls(kJab));  // too late to be its answer
    CHECK(p.saw(kJab, 0x1234, 40) && p.pulls(kJab));
    CHECK(!p.saw(kJab, 0x1234, 40));  // said once
    CHECK(!p.saw(0, 0x1234, 10) && !p.saw(kHook, 0, 10) && !p.pulls(kHook));
}

// What is told of our own blows.
static void ourBlows() {
    OurBlows o;
    OurBlow b;
    o.begins(kJab, 7, 1.2f, 10.f, 1000);
    o.nears(7, 0.8f);
    o.nears(7, 1.0f);
    o.nears(8, 0.1f);  // somebody else
    o.answered(7, 0x7DF3B37B, false, 4, 1350);
    o.answered(7, 0x11, false, 0, 1400);  // the first one stays
    CHECK(!o.over(2499, b));
    CHECK(o.over(2500, b) && b.move == kJab && b.nearest == 0.8f && b.from == 1.2f && b.answer == 0x7DF3B37B && b.bars == 4 &&
          b.answerAt == 1350 && !b.reacts && b.damage == 0);
    CHECK(!o.over(9000, b));
    // Two in a row: the damage told just after the second began is the first one's; a reaction counts over another move.
    o.begins(kJab, 7, 1.f, 0.f, 1000);
    o.begins(kHook, 7, 1.f, 0.f, 1600);
    o.hit(7, 8, 1700);
    o.hit(9, 50, 1700);
    o.answered(7, 0x11, false, 0, 1700);
    o.answered(7, 0x22, true, 0, 2000);
    o.hit(7, 5, 2100);
    CHECK(o.over(2500, b) && b.move == kJab && b.damage == 8 && !b.answer);
    CHECK(!o.over(2500, b) && o.over(3100, b) && b.move == kHook && b.damage == 5 && b.answer == 0x22 && b.reacts);
}

int main() {
    everyBlowOnce();
    noGap();
    itsOwnRival();
    rivalLies();
    brokenOff();
    heldBack();
    madeAgain();
    grabbed();
    besideUs();
    strikesBack();
    leftAsItWas();
    whatIsSaid();
    blowProof();
    goesOn();
    steps();
    walksAway();
    headings();
    handOver();
    keepsUp();
    comesBack();
    oldOrder();
    guardLeft();
    glides();
    takenAlong();
    ourBlows();
    std::printf("melee_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
