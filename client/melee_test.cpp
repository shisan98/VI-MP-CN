// melee_test: a fight between two players with no game: what the attacker's client says (anim::OurFight) and what the
// other's copy does with it (anim::moveStep, meleeAiFights), against a pretend fighter that does what the game was seen
// to do in December 2026: told a move between moves it plays it a frame later, told one during another it ignores it,
// a cut move is gone at once, and a move whose clips it was not given shows nothing. What the game draws is not here.
#include <cstdint>
#include <cstdio>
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
        const bool starts = f.starts(move, clips, t);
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

// The pretend fighter.
struct Fighter {
    uint32_t move = 0, told = 0;
    uint64_t until = 0, len = 0;
    std::vector<uint32_t> played;
    void frame(uint64_t t) {
        if (move && t >= until) move = 0;
        if (!move && told) {
            move = told;
            until = t + len;
            played.push_back(move);
        }
        told = 0;
    }
    void cut() { move = told = 0; }
    void tell(uint32_t m) { if (!move) told = m; }
};

// The other's client: each event played `delay` ms after it was said.
static std::vector<uint32_t> watch(const std::vector<Sent>& sent, uint64_t delay, uint64_t frameMs, uint64_t len) {
    Fighter ped;
    ped.len = len;
    size_t next = 0;
    uint32_t want = 0;
    uint64_t wantAt = 0;
    int asks = 0;
    uint64_t askAt = 0;
    for (uint64_t t = 1000; t < sent.back().at + delay + 3000; t += frameMs) {
        ped.frame(t);
        for (; next < sent.size() && sent[next].at + delay <= t; ++next) {
            if (const Melee& m = sent[next].m; m.action) {
                want = m.action, wantAt = t, asks = 0;
                CHECK(m.clips == (m.action ^ kClips));  // its clips come with every blow
            }
        }
        if (!want) continue;
        switch (moveStep(ped.move == want, ped.move, asks, t - wantAt, t - askAt, true)) {
            case MoveDo::Plays:
            case MoveDo::TooLate: want = 0; break;
            case MoveDo::Wait: break;
            case MoveDo::CutAndTell: ped.cut(); [[fallthrough]];
            case MoveDo::Tell: ++asks; askAt = t; ped.tell(want); break;
        }
    }
    return ped.played;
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
    CHECK(p.due(true, false) && p.step(true, false, false) == -1);                            // a fresh game: nothing to take away
    CHECK(!p.due(false, false) && p.due(false, true) && p.step(false, true, false) == 1);     // a fight
    CHECK(p.on && !p.due(false, true) && p.step(false, false, true) == 0 && !p.on);           // ... and its end
    CHECK(p.step(false, true, true) == -1 && p.on && p.step(false, false, true) == -1);       // a script's own stays
    BlowProof r;  // loaded again in mid-fight: what was left goes, with a fight on or not
    CHECK(r.step(true, false, true) == 0 && !r.on);
    BlowProof f;
    CHECK(f.step(true, true, true) == -1 && f.on && f.step(false, false, true) == 0);
    BlowProof d;  // our ped changes in mid-fight, and the proof comes along or not
    d.step(true, false, false), d.step(false, true, false);
    BlowProof e = d;
    CHECK(d.due(true, false) && d.step(true, false, true) == 0 && !d.on);
    CHECK(e.due(true, true) && e.step(true, true, true) == -1 && e.on && e.step(false, false, true) == 0);
    BlowProof s;  // a script's proof on the new ped, no fight of ours: not looked at
    s.step(true, false, false);
    CHECK(!s.due(true, false));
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
}

int main() {
    everyBlowOnce();
    whatIsSaid();
    blowProof();
    steps();
    std::printf("melee_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
