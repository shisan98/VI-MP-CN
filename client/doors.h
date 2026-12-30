// The doors of houses, shops and gates that players open and shut (W7). No game here: doors_test.exe checks it; the game
// side is doorsync.h, docs/PROTOCOL.md "Doors of the map".
//
// The game names a door by 64 bits made from its place on the map, the same in every game. The game of the player who
// moves one says how far open it is, and how it stands in the end; the others open theirs as far.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace doors {

constexpr uint8_t KIND_DOOR = 88;
constexpr uint8_t OBJECTS_DOORS = 4;  // in HELLO_OBJECTS, both ways: DOOR is known
constexpr uint8_t AT_REST = 1;
constexpr size_t kBody = 25;
constexpr float kShut = 0.02f;  // no farther open than this: shut

struct Msg {
    uint64_t id = 0;
    float pos[3] = {};
    bool rest = false;
    float ratio = 0;  // -1 to 1, 0 shut, as the game has it
    bool shut() const { return std::fabs(ratio) < kShut; }
};

inline std::vector<uint8_t> write(const Msg& m) {
    std::vector<uint8_t> b(kBody);
    std::memcpy(b.data(), &m.id, 8);
    std::memcpy(b.data() + 8, m.pos, 12);
    b[20] = m.rest ? AT_REST : 0;
    std::memcpy(b.data() + 21, &m.ratio, 4);
    return b;
}
inline bool read(const std::vector<uint8_t>& b, Msg& m) {
    if (b.size() < kBody) return false;
    std::memcpy(&m.id, b.data(), 8);
    std::memcpy(m.pos, b.data() + 8, 12);
    m.rest = (b[20] & AT_REST) != 0;
    std::memcpy(&m.ratio, b.data() + 21, 4);
    for (float v : m.pos)
        if (!std::isfinite(v)) return false;
    return m.id != 0 && std::fabs(m.ratio) <= 1.0f;  // false for a NaN too
}

struct Params {
    float startR = 0.05f;      // this much from how it stood: someone moves it
    float stillR = 0.01f;
    float sendR = 0.03f;
    uint32_t sendMs = 150;
    uint32_t restMs = 700;     // still for this long: it stands
    uint32_t silentMs = 3000;  // another's door of which nothing more is said: let go
    uint32_t settleMs = 2500;  // the time ours takes to come to where theirs stands
    float onFootM = 3.0f;      // we may be what moves it, from this near on foot
    float byCarM = 10.0f;      // ... or at the wheel: gates
    float oursM = 25.0f;       // the one we moved last falls shut behind us: still ours to tell
};

// Ours to tell: near enough to have moved it, with no other player nearer; or falling shut after we opened it.
inline bool ourDoing(const Params& k, bool driving, bool last, float us, float nearestOther) {
    if (last && us <= k.oursM && nearestOther > k.onFootM) return true;
    return us <= (driving ? k.byCarM : k.onFootM) && us <= nearestOther;
}

// SET_DOOR_OPEN_RATIO opens a door away from our own player: the same 0.8 reads 0.8 with us behind the door and -0.8 with us
// on the side it faces (seen in the game, 2026-12-26, four doors from both sides). What a door reads is the same for
// everyone, so the number is turned over by the side we are on, or two players would see one door open two ways.
struct Swing {
    bool known = false;         // which way it faces, read while it was shut
    float at[2] = {}, faces[2] = {};
    float sent = 0;             // what the game was last given
    static constexpr float kEdgeM = 0.3f;  // nearer its plane than this, the side is a guess

    void shut(const float pos[3], float headingRad) {
        known = true;
        at[0] = pos[0], at[1] = pos[1];
        faces[0] = -std::sin(headingRad), faces[1] = std::cos(headingRad);
    }
    // What to give the game for the door to read `ratio`, with us at `us`.
    float order(float ratio, const float us[3]) {
        const float side = known ? (us[0] - at[0]) * faces[0] + (us[1] - at[1]) * faces[1] : 0.f;
        return sent = side > kEdgeM ? -ratio : ratio;
    }
    // `from`: how it stood; `want`: how it should read. True: it goes the wrong way, and `sent` is what to give it now.
    bool wrong(float from, float want, float now) {
        if (std::fabs(from) > 0.1f || std::fabs(want) < 0.2f || std::fabs(now) < 0.1f || (now > 0) == (want > 0)) return false;
        sent = -sent;
        return true;
    }
};

enum class Phase : uint8_t { Stands, Ours, Theirs };
enum class Say : uint8_t { Nothing, Moves, Rests };

// One door as our game has it.
struct Track {
    Phase phase = Phase::Stands;
    bool last = false;  // we were the last to move it
    float base = 0, at = 0, said = 0;
    uint64_t stillAt = 0, saidAt = 0, until = 0;

    explicit Track(float ratio = 0) : base(ratio), at(ratio) {}

    // `ours`: our doing, asked only when it starts to move.
    template <class Ours> Say step(const Params& k, float r, Ours&& ours, uint64_t now) {
        switch (phase) {
        case Phase::Theirs:
            if (now >= until) phase = Phase::Stands, base = r;
            return Say::Nothing;
        case Phase::Stands:
            if (std::fabs(r - base) < k.startR) return Say::Nothing;
            if (!ours()) {
                base = r;
                return Say::Nothing;
            }
            phase = Phase::Ours;
            last = true;
            at = r, stillAt = now;
            return say(r, Say::Moves, now);
        case Phase::Ours:
            if (std::fabs(r - at) > k.stillR) at = r, stillAt = now;
            if (now - stillAt >= k.restMs) {
                phase = Phase::Stands;
                base = r;
                return say(r, Say::Rests, now);
            }
            if (now - saidAt < k.sendMs || std::fabs(r - said) < k.sendR) return Say::Nothing;
            return say(r, Say::Moves, now);
        }
        return Say::Nothing;
    }
    // Another game moves it: ours follows, also when we were telling it.
    void theirs(const Params& k, bool rest, uint64_t now) {
        phase = Phase::Theirs;
        last = false;
        until = now + (rest ? k.settleMs : k.silentMs);
    }

private:
    Say say(float r, Say what, uint64_t now) {
        said = r, saidAt = now;
        return what;
    }
};

}  // namespace doors
