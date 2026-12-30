// Identity for work yielding across game frames. No engine or wire dependencies.
#pragma once
#include <cmath>
#include <cstdint>
#include <array>
#include <cstddef>

namespace player_spawn {
struct Stamp {
    uint64_t occurrence = 0;
    uint64_t appearance = 0;
    uint64_t life = 0;
    unsigned timeouts = 0;  // local retry policy, not part of identity

    void begin(uint64_t id) { *this = {id, 0, 0}; }
    void newAppearance() { ++appearance; timeouts = 0; }
    void revived() { ++life; }
    void timeout() { if (timeouts < 4) ++timeouts; }
    bool useFallback() const { return timeouts >= 4; }
};

enum class Outcome { waiting, adopt, discard };

inline Outcome complete(Stamp asked, Stamp current, bool present, bool done) {
    if (!done) return Outcome::waiting;
    if (!present || !asked.occurrence || asked.occurrence != current.occurrence ||
        asked.appearance != current.appearance || asked.life != current.life)
        return Outcome::discard;
    return Outcome::adopt;
}

enum class Load { ready, queued, retry };

// A small number of actively requested models; a ready model never waits behind
// them. Consulted on the game thread, before a creation slot is taken, so a model
// still streaming holds up nobody else's copy.
template<std::size_t N>
class Models {
    struct Slot { uint64_t model = 0, since = 0, asked = 0; };
    std::array<Slot, N> slots_{};
    static constexpr uint64_t waitMs = 15000;
    static constexpr uint64_t askAgainMs = 1000;

public:
    template<typename Request>
    Load poll(uint64_t model, bool ready, uint64_t now, Request request) {
        Slot* free = nullptr;
        for (Slot& s : slots_) {
            if (s.model == model && s.model) {
                if (ready) { s = {}; return Load::ready; }
                if (now - s.since >= waitMs) { s = {}; return Load::retry; }
                if (now - s.asked >= askAgainMs) {
                    s.asked = now;
                    request(model);
                }
                return Load::queued;
            }
            // Reclaim requests abandoned by a departure or appearance change.
            if (!s.model || now - s.since >= waitMs) free = &s;
        }
        if (ready) return Load::ready;
        if (free && model) {
            *free = {model, now, now};
            request(model);
        }
        return Load::queued;
    }
};

// Which copy is made first: the square of how far `at` (going at `atVel`) will be from us (at `me`, going at `myVel`)
// in kLeadS. At 100 km/h a car 100 m ahead comes before one 40 m behind; standing still it is the plain distance.
constexpr float kLeadS = 1.5f;
inline float leadDist2(const float me[3], const float myVel[3], const float at[3], const float atVel[3]) {
    float sum = 0;
    for (int k = 0; k < 3; ++k) {
        const float d = at[k] + atVel[k] * kLeadS - me[k] - myVel[k] * kLeadS;
        sum += d * d;
    }
    return sum;
}

// While the game makes no more cars (it stops at some number of copies, 63 to 96 on 24 Dec 2026), whether the farthest car
// copy goes for one still to be made: only for one a good deal nearer, or two at much the same distance would take turns.
constexpr float kNearerM = 30.0f;
inline bool givesWay(float farthest2, float wanting2) {
    return std::sqrt(farthest2) > std::sqrt(wanting2) + kNearerM;
}

// Copies are made kSlots at a time (the game takes 0.1 to 0.3 s for each); the last free slot is a player's.
// Eight, for a full street of vimp_worldsync (some 250 people and 100 cars): with four it took up to half a minute.
constexpr int kSlots = 8;
inline bool mayTakeSlot(int freeSlots, bool player) { return freeSlots >= (player ? 1 : 2); }
}  // namespace player_spawn
