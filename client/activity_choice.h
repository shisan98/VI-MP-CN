// A resource's request is only a hint; replicate a scenario after the game confirms it.
#pragma once
#include <cstdint>

namespace activity_choice {

inline uint32_t hint(uint32_t requested, bool samePed, uint32_t requestSeq, uint32_t sessionStartSeq) {
    return samePed && requestSeq != sessionStartSeq ? requested : 0;
}

struct Scenario {
    uint32_t hash = 0;
    bool usedHint = false;
};

template <typename ReadActive, typename Confirm>
Scenario choose(bool usingScenario, uint32_t hintHash, ReadActive&& readActive, Confirm&& confirm) {
    if (!usingScenario) return {};
    if (const uint32_t active = readActive()) return {active, false};
    if (hintHash && confirm(hintHash)) return {hintHash, true};
    return {};
}

// Hands up on a player's copy (TASK_HANDS_UP). Asked for with -1 the game makes it 20 s; once it runs, a duration of 0
// keeps it until its tasks are cleared (game+0x469B3F0 counts nothing down then). One that something ended (a blow) is
// given again, a few times.
struct HandsUp {
    enum class Do { None, Start, Keep, GiveUp };
    uint64_t at = 0;
    int starts = 0;
    bool kept = false;
    void begin(uint64_t now) { at = now, starts = 1, kept = false; }
    // Whether the game has to be asked now if the copy still has them up.
    bool due(uint64_t now) const { return now - at >= 500; }
    Do step(uint64_t now, bool up) {
        at = now;
        if (up) return kept ? Do::None : (kept = true, Do::Keep);
        kept = false;
        if (starts >= 6) return Do::GiveUp;
        ++starts;
        return Do::Start;
    }
};

}  // namespace activity_choice
