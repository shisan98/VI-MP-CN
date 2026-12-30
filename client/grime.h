// Wet, sweaty and bloody clothes (L14) and a player on fire (W2), with no game: grime_test.exe checks it. The game side is grimesync.h.
//
// A player's own game says how wet it is (_GET_PED_WETNESS_AMOUNT: 0 dry, 1 soaked; it dries by itself, about 0.026 a
// second), whether it counts as bloody (_IS_BLOODY: its blood marks weighed against the game's threshold) and whether it
// burns (IS_ENTITY_ON_FIRE). They go in NODE_GRIME (25: u8 wet in steps 0..kWetSteps, u8 flags, bit 0 bloody, bit 1 on fire, bit 2 "I tell whether I burn"; the server passes it on as any node, an
// older client ignores it): when they change, at most every kSendMs, and every kAgainMs besides. A third byte, u8 sweat in
// the same steps (GET and SET_PED_SWEAT), comes from a game that can read it; without it the copy's sweat is left alone.
//
// The copy:
// - Wet: set to its player's (SET_PED_WETNESS_HEIGHT 1.0, then _SET_PED_WETNESS_AMOUNT, as the game's scripts soak a
//   ped) when the two are more than kSlack apart, at most every kFixMs; it then dries by itself as its player does. A
//   dry player (step 0) clears the copy's wetness (CLEAR_PED_WETNESS).
// - Blood: when its player turns bloody, the copy gets the game's blood damage pack (APPLY_PED_DAMAGE_PACK), unless
//   it is bloody already (a hit seen here), at most kBloodTries times kBloodTryMs apart. When its player is washed
//   (bloody, then not), the copy's blood goes (CLEAR_PED_BLOOD_DAMAGE). Only those two turns act on blood: a copy hit
//   here keeps its blood until its player's own game says the same.
// - Fire: set on fire while its player burns (START_ENTITY_FIRE), again if it went out, and put out (STOP_ENTITY_FIRE)
//   when its player does not burn: at once when we lit it, kFireAloneMs later when the fire is one seen only here.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace grime {

constexpr uint8_t NODE_GRIME = 25;
constexpr uint8_t kBloody = 1;  // flags bit 0
constexpr uint8_t kOnFire = 2;  // flags bit 1
constexpr uint8_t kTellsFire = 4;  // flags bit 2: without it (an older client) the copy's fire is left alone
constexpr int kWetSteps = 15;
constexpr uint64_t kSendMs = 500;
constexpr uint64_t kAgainMs = 10000;
constexpr float kSlack = 1.5f / kWetSteps;  // a copy this close to its player's wetness is left drying by itself
constexpr uint64_t kFixMs = 1000;
constexpr uint64_t kBloodTryMs = 5000;
constexpr int kBloodTries = 2;
constexpr uint64_t kFireTryMs = 1500;    // a copy that does not burn yet, or went out, is lit again this often
constexpr uint64_t kFireAloneMs = 1500;  // its player's own word is on its way: a fire here is left this long

struct State {
    uint8_t wet = 0;  // 0..kWetSteps
    bool bloody = false;
    bool onFire = false;
    bool tellsFire = false;
    bool tellsSweat = false;
    uint8_t sweat = 0;  // 0..kWetSteps, with tellsSweat
    bool operator==(const State& o) const {
        return wet == o.wet && bloody == o.bloody && onFire == o.onFire && tellsFire == o.tellsFire && tellsSweat == o.tellsSweat && sweat == o.sweat;
    }
    bool operator!=(const State& o) const { return !(*this == o); }
};

// A wetness amount (any float the game gives) in steps.
inline uint8_t wetStep(float amount) {
    if (!std::isfinite(amount) || amount <= 0) return 0;
    return static_cast<uint8_t>(std::lround(std::min(amount, 1.0f) * kWetSteps));
}

inline float wetAmount(uint8_t step) { return static_cast<float>(std::min<int>(step, kWetSteps)) / kWetSteps; }

inline std::vector<uint8_t> write(const State& s) {
    std::vector<uint8_t> d{static_cast<uint8_t>(std::min<int>(s.wet, kWetSteps)), static_cast<uint8_t>((s.bloody ? kBloody : 0) | (s.onFire ? kOnFire : 0) | (s.tellsFire ? kTellsFire : 0))};
    if (s.tellsSweat) d.push_back(static_cast<uint8_t>(std::min<int>(s.sweat, kWetSteps)));
    return d;
}

inline bool read(const std::vector<uint8_t>& d, State& s) {
    if (d.size() < 2) return false;
    s.wet = static_cast<uint8_t>(std::min<int>(d[0], kWetSteps));
    s.bloody = (d[1] & kBloody) != 0;
    s.onFire = (d[1] & kOnFire) != 0;
    s.tellsFire = (d[1] & kTellsFire) != 0;
    s.tellsSweat = d.size() > 2;
    s.sweat = s.tellsSweat ? static_cast<uint8_t>(std::min<int>(d[2], kWetSteps)) : uint8_t{0};
    return true;
}

struct Sender {
    bool sentOnce = false;
    State sent;
    uint64_t sentWhen = 0;
    bool due(const State& now, uint64_t ms) const {
        if (!sentOnce) return true;
        if (ms - sentWhen < kSendMs) return false;
        return now != sent || ms - sentWhen >= kAgainMs;
    }
    void done(const State& s, uint64_t ms) {
        sentOnce = true;
        sent = s;
        sentWhen = ms;
    }
};

// What to do to a copy's wetness.
enum class WetDo { None, Set, Clear };
inline WetDo wetFix(float copyAmount, uint8_t want) {
    if (!std::isfinite(copyAmount)) copyAmount = 0;
    if (want == 0) return copyAmount > kSlack ? WetDo::Clear : WetDo::None;
    return std::fabs(copyAmount - wetAmount(want)) > kSlack ? WetDo::Set : WetDo::None;
}

// Whether a copy's sweat is set to its player's.
inline bool sweatFix(float copyAmount, const State& want) {
    return want.tellsSweat && std::fabs((std::isfinite(copyAmount) ? copyAmount : 0) - wetAmount(want.sweat)) > kSlack;
}

// A copy's blood, moved only by its player's turns.
enum class BloodDo { None, Apply, Clear };
struct Blood {
    bool want = false;   // its player is bloody
    bool clear = false;  // its player was just washed
    int tries = 0;
    uint64_t triedAt = 0;
    void told(bool bloody) {
        if (bloody && !want) {
            tries = 0;
            triedAt = 0;
            clear = false;
        } else if (!bloody && want) {
            clear = true;
        }
        want = bloody;
    }
    // A new copy (respawned, streamed in again): its player's blood is put on it again.
    void fresh() {
        tries = 0;
        triedAt = 0;
        clear = false;
    }
    BloodDo step(bool copyBloody, uint64_t ms) {
        if (clear) {
            clear = false;
            return copyBloody ? BloodDo::Clear : BloodDo::None;
        }
        if (!want || tries >= kBloodTries) return BloodDo::None;
        if (copyBloody) {
            tries = kBloodTries;  // bloody already: nothing more to add
            return BloodDo::None;
        }
        if (triedAt && ms - triedAt < kBloodTryMs) return BloodDo::None;
        ++tries;
        triedAt = ms ? ms : 1;
        return BloodDo::Apply;
    }
};

// A copy's fire, as its player's. Not called for a player whose game does not tell (kTellsFire).
enum class FireDo { None, Light, PutOut };
struct Fire {
    bool lit = false;      // the fire on it is ours
    uint64_t litAt = 0;
    uint64_t aloneAt = 0;  // it burns here and its player does not, since then (0: no)
    FireDo step(bool playerBurns, bool copyBurns, uint64_t ms) {
        if (playerBurns) {
            aloneAt = 0;
            if (copyBurns || (litAt && ms - litAt < kFireTryMs)) return FireDo::None;
            lit = true;
            litAt = ms ? ms : 1;
            return FireDo::Light;
        }
        litAt = 0;
        if (!copyBurns) {
            lit = false;
            aloneAt = 0;
            return FireDo::None;
        }
        if (!aloneAt) aloneAt = ms ? ms : 1;
        if (!lit && ms - aloneAt < kFireAloneMs) return FireDo::None;
        lit = false;
        aloneAt = 0;
        return FireDo::PutOut;
    }
};

}  // namespace grime
