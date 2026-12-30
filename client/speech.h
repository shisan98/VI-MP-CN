// W11, N11: a line a ped says (a grunt at a jump, a curse at a crash, a word to a passer-by), told to the other games so
// its copy says it too: EVENT_SPEECH (11), u32 the joaat of the line's context. No game, no Windows: speech_test.cpp.
//
// The context, not the recording: each game picks one of the copy's own voice for it, as it does for any ped.
#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

namespace speech {

constexpr uint8_t EVENT_SPEECH = 11;
constexpr uint64_t kOwnGapMs = 200;      // our own lines: at most 5 a second
constexpr uint64_t kPeopleGapMs = 250;   // the lines of all the people we share: at most 4 a second
constexpr float kHeardM = 60.0f;         // a copy farther than this from us says nothing
constexpr uint32_t kLateMs = 700;        // a line this late has nothing to do with what is seen any more

// The game reads a ped's context finished (joaat's last three steps done) and wants it unfinished to say it.
constexpr uint32_t finished(uint32_t h) {
    h *= 9u;
    h ^= h >> 11;
    return h * 32769u;
}
constexpr uint32_t unfinished(uint32_t h) {
    h *= 0x3FFF8001u;                      // the inverse of 32769 (mod 2^32)
    h = h ^ (h >> 11) ^ (h >> 22);         // undoes h ^= h >> 11
    return h * 0x38E38E39u;                // the inverse of 9
}

inline std::vector<uint8_t> encode(uint32_t context) {
    std::vector<uint8_t> d(4);
    std::memcpy(d.data(), &context, 4);
    return d;
}
// 0: not a line.
inline uint32_t decode(const std::vector<uint8_t>& d) {
    uint32_t c = 0;
    if (d.size() >= 4) std::memcpy(&c, d.data(), 4);
    return c;
}

// Whether a line that begins now goes out: `gap` ms after the last that did, at the soonest.
struct Gap {
    uint64_t at = 0;
    bool take(uint64_t now, uint64_t gap) {
        if (at && now - at < gap) return false;
        at = now;
        return true;
    }
};

// One ped's lines as its game reads them, a few times a second: true when another begins.
struct Watch {
    uint32_t now = 0;
    bool begins(uint32_t context) {
        const bool b = context && context != now;
        now = context;
        return b;
    }
};

}  // namespace speech
