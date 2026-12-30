// A player's wanted stars (P1, P4), for the others: the WANTED node (17), and what of it is shown. No game, no Windows:
// wanted_test.cpp. crimesync.h does the game's side.
//
// Up to 0.3.9 the stars sent were worked out from GET_WANTED_SCORE with a table of our own, not read from the game, and
// no game showed them. Now they are the game's (GET_PLAYER_WANTED_LEVEL), said with bit 0 of the flags: the stars of an
// older game, without it, are not shown.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace wanted {

constexpr uint8_t NODE_WANTED = 17;
constexpr uint8_t kRead = 1;       // flags bit 0: the stars are what the game itself shows its player
constexpr uint8_t kMaxStars = 6;   // more are not drawn

struct Info {
    uint8_t stars = 0;
    uint32_t score = 0;
    float pos[3] = {};
    uint8_t flags = 0;
};

inline std::vector<uint8_t> write(const Info& w) {
    std::vector<uint8_t> d(18, 0);
    d[0] = w.stars;
    std::memcpy(d.data() + 1, &w.score, 4);
    std::memcpy(d.data() + 5, w.pos, 12);
    d[17] = w.flags;
    return d;
}
inline bool read(const std::vector<uint8_t>& d, Info& w) {
    if (d.size() < 18) return false;
    w.stars = d[0];
    std::memcpy(&w.score, d.data() + 1, 4);
    std::memcpy(w.pos, d.data() + 5, 12);
    w.flags = d[17];
    return true;
}

// The stars drawn for it.
constexpr int shown(const Info& w) { return !(w.flags & kRead) ? 0 : w.stars > kMaxStars ? kMaxStars : w.stars; }

// Our own, looked at twice a second: a change of stars goes at once (0 too: they were lost, or the player was caught),
// one of the score alone at most every kScoreMs, for it moves all through a chase and no one sees it.
constexpr uint64_t kScoreMs = 5000;
struct Sender {
    int stars = 0;
    uint32_t score = 0;
    uint64_t at = 0;
    bool due(int nowStars, uint32_t nowScore, uint64_t now) {
        if (nowStars == stars && (nowScore == score || (at && now - at < kScoreMs))) return false;
        stars = nowStars;
        score = nowScore;
        at = now;
        return true;
    }
};

// A star's ten corners in a box of side 1, for the name tag.
inline void corners(float (&xy)[10][2]) {
    for (int i = 0; i < 10; ++i) {
        const float r = i % 2 ? 0.21f : 0.5f, a = 3.14159265f * (static_cast<float>(i) / 5.0f - 0.5f);
        xy[i][0] = 0.5f + r * std::cos(a);
        xy[i][1] = 0.53f + r * std::sin(a);
    }
}

}  // namespace wanted
