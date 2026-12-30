// Whose game makes the people (npcsync.h) and the cars (trafficsync.h) where two players' areas meet, with no game:
// npcowner_test.exe checks it.
//
// Each game makes its own people around its player, and on the same save two games make much the same ones. Shared
// as they were, each game showed its own people and the other's copies of theirs: everyone twice (22 people within
// 150 m became 42 when a second player came near, 2026-12-16). So one game makes the people of a place: of the players
// who share people, the one with the lowest id whose keep range (npcsync's kShareRadius + kMargin, how far a game keeps sharing
// its people) reaches the place. Every other game there removes its own people from it, shares none of them, and
// shows that player's copies instead: also a game whose own range does not reach the place (its people further off
// are its own, not shared, and would stand beside the copies). A place only we reach is ours, and the game fills it
// as usual.
// Who shares is told by the people themselves: a player owns a shared person (ENTITY_PED) within kForgetMs, so an
// older game that shares nothing is never yielded to.
#pragma once
#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace npcowner {

constexpr float kMargin = 20.0f;      // npcsync keeps sharing a person up to its kShareRadius + 20 m from its player
constexpr uint64_t kForgetMs = 10000;

struct Sharer {
    uint16_t id = 0;
    float pos[3] = {};
};

inline bool reaches(const float from[3], const float at[3], float radius, float margin = kMargin) {
    const float keep = radius + margin;
    float dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2];
    return dx * dx + dy * dy + dz * dz <= keep * keep;
}

// Whether the people at `at` are another game's to make: a sharer keeps people there, and it has a lower id than
// `me` or our own keep range (from `mine`, where we are) does not reach the place. margin: how far past `radius` a
// game keeps sharing (20 m for people, 25 m for cars).
inline bool yields(int me, const float mine[3], const float at[3], const std::vector<Sharer>& others, float radius,
                   float margin = kMargin) {
    if (me < 0) return false;
    const bool ours = reaches(mine, at, radius, margin);
    for (const Sharer& s : others) {
        if (static_cast<int>(s.id) == me || !reaches(s.pos, at, radius, margin)) continue;
        if (!ours || static_cast<int>(s.id) < me) return true;
    }
    return false;
}

// Whether all the street around us is another game's to make: here and, on two circles, everywhere our game would put
// someone we see. Then ours makes none of its own there, instead of making them and removing them at once (some 1,900
// people a minute, 427 of them on screen, 24 Dec 2026).
inline bool yieldsAround(int me, const float mine[3], const std::vector<Sharer>& others, float radius, float margin = kMargin) {
    if (!yields(me, mine, mine, others, radius, margin)) return false;
    static constexpr float kAround[8][2] = {{1, 0}, {.7071f, .7071f}, {0, 1}, {-.7071f, .7071f},
                                            {-1, 0}, {-.7071f, -.7071f}, {0, -1}, {.7071f, -.7071f}};
    for (const float part : {0.35f, 0.7f})
        for (const auto& a : kAround) {
            const float at[3] = {mine[0] + a[0] * part * radius, mine[1] + a[1] * part * radius, mine[2]};
            if (!yields(me, mine, at, others, radius, margin)) return false;
        }
    return true;
}

// Whether another player is near enough that the people we do not share would be missing from its game. Our own are
// within `radius` of us, and it sees people as far from it as it sees players.
constexpr float kCompanyM = 300.0f;
inline bool company(const float mine[3], const float other[3], float radius) {
    return reaches(other, mine, radius + kCompanyM, 0.0f);
}

// How many times slower the poses of a person go when the nearest other player is this far from them (squared metres):
// a full street is some 250 people, and a step a third of a second late is not seen from 150 m.
inline int slower(float nearest2) { return nearest2 <= 60.0f * 60.0f ? 1 : nearest2 <= 120.0f * 120.0f ? 2 : 3; }

// The poses of our people a second, in all: the server takes 2000 a second from one player (vimp_flood_move; 1000 before
// 0.3.9-beta.3), cars and ourselves included, and each is a datagram. Over it everyone's go slower by the same.
constexpr double kPosesASecond = 700.0;
inline double stretch(double asked) { return asked > kPosesASecond ? asked / kPosesASecond : 1.0; }

// New ones shared in one look over the street, people (4 looks a second) and cars (2): each brings a few NODEs, and
// those over what the server takes a second (vimp_flood_node) are lost for good.
constexpr int kClaimsALook = 20;

// Players seen owning a shared person lately.
struct Sharers {
    std::unordered_map<uint16_t, uint64_t> seen;
    void saw(uint16_t owner, uint64_t now) {
        if (owner) seen[owner] = now;
    }
    bool is(uint16_t id, uint64_t now) const {
        auto it = seen.find(id);
        return it != seen.end() && now - it->second <= kForgetMs;
    }
    void forget(uint64_t now) {
        for (auto it = seen.begin(); it != seen.end();)
            it = now - it->second > kForgetMs ? seen.erase(it) : std::next(it);
    }
};

}  // namespace npcowner
