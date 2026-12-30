// Loose objects of the map that a player knocks over or pushes: a cone, a box, a dumpster (W6, X7). No game here:
// moved_test.exe checks it; the game side is movedsync.h, docs/PROTOCOL.md "Loose objects".
//
// Every game has the same object at the same place of the map, and nobody owns it, so it is named by its model and the
// place where it first stood ("home"). The game of the player who moves one tells where it goes, ten times a second,
// and where it comes to rest; the others put theirs there. The server keeps the last place for who comes later.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace moved {

constexpr uint8_t KIND_OBJ_MOVED = 75;
constexpr uint8_t OBJECTS_MOVES = 2;  // in HELLO_OBJECTS, both ways: OBJ_MOVED is known
constexpr uint8_t AT_REST = 1;
constexpr size_t kBody = 41;

struct Msg {
    uint32_t model = 0;
    float home[3] = {};
    bool rest = false;
    float pos[3] = {};
    float rot[3] = {};  // radians, order 2
};

inline std::vector<uint8_t> write(const Msg& m) {
    std::vector<uint8_t> b(kBody);
    std::memcpy(b.data(), &m.model, 4);
    std::memcpy(b.data() + 4, m.home, 12);
    b[16] = m.rest ? AT_REST : 0;
    std::memcpy(b.data() + 17, m.pos, 12);
    std::memcpy(b.data() + 29, m.rot, 12);
    return b;
}
inline bool read(const std::vector<uint8_t>& b, Msg& m) {
    if (b.size() < kBody) return false;
    std::memcpy(&m.model, b.data(), 4);
    std::memcpy(m.home, b.data() + 4, 12);
    m.rest = (b[16] & AT_REST) != 0;
    std::memcpy(m.pos, b.data() + 17, 12);
    std::memcpy(m.rot, b.data() + 29, 12);
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(m.home[i]) || !std::isfinite(m.pos[i]) || !std::isfinite(m.rot[i])) return false;
    return m.model != 0;
}

// How often broken objects are told (W4): the server takes 8 a second from a player, 16 at once, and drops the rest. One
// past that was marked as told and never told again: it waits for the next look now.
struct Pace {
    float left = 12.f;
    uint64_t at = 0;
    bool take(uint64_t now, float perS = 6.f, float most = 12.f) {
        if (at) left = std::fmin(most, left + perS * static_cast<float>(now - at) / 1000.f);
        at = now;
        if (left < 1.f) return false;
        left -= 1.f;
        return true;
    }
};

struct Params {
    float startM = 0.25f;     // moved this far from where it stood: it was knocked
    float nudgeM = 0.05f;     // ... or this far, when it also turned tipRad (a cone that tips over)
    float tipRad = 0.35f;
    float stillM = 0.02f, stillRad = 0.03f;
    uint32_t homeMs = 1000;   // still for this long: it stands, and may be told once it moves
    uint32_t sendMs = 100;
    uint32_t restMs = 500;    // still for this long after moving: at rest
    uint32_t silentMs = 2000; // another's object of which nothing more is said: let go
    float matchM = 1.0f;      // the same object: same model, homes this near
    float onFootM = 3.0f;     // we may be what moves it, from this near on foot
    float byCarM = 8.0f;      // ... or at the wheel (from the car's middle)
    float perS = 20.f;        // messages a second (the server takes 40)
    int most = 16;            // of ours moving at once
};

inline float apart(const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
inline float turned(const float a[3], const float b[3]) {
    float m = 0;
    for (int i = 0; i < 3; ++i) m = std::fmax(m, std::fabs(std::remainder(b[i] - a[i], 6.28318530718f)));
    return m;
}

// It is ours to tell when we are near enough to have moved it and no other player is nearer to it: their game tells it.
inline bool ourDoing(const Params& k, bool driving, float us, float nearestOther) {
    return us <= (driving ? k.byCarM : k.onFootM) && us <= nearestOther;
}

// Explosions and shots move objects far from anybody, so nearness does not tell whose doing it is. Each game knows which
// of them are its player's: what starts to move by one of ours is ours to tell, from however far, and by one of another
// player's it is theirs, also when it is at our feet.
enum class Whose : uint8_t { Nobodys, Ours, Theirs };
constexpr float kBlastM = 10.f, kShotM = 1.5f;       // how far from it an object is moved by it
constexpr uint64_t kBlastMs = 1500, kShotMs = 600;  // ... and for how long after
struct Causes {
    struct One {
        float p[3];
        float reach;
        uint64_t until;
        bool ours;
    };
    std::vector<One> all;

    void add(const float p[3], float reach, uint64_t ms, bool ours, uint64_t now) {
        size_t n = 0;
        for (const One& o : all)
            if (o.until > now) all[n++] = o;
        all.resize(n);
        if (all.size() >= 64) all.erase(all.begin());
        all.push_back({{p[0], p[1], p[2]}, reach, now + ms, ours});
    }
    // Of two that reach it, the nearer, by its reach.
    Whose of(const float p[3], uint64_t now) const {
        Whose who = Whose::Nobodys;
        float best = 1.f;
        for (const One& o : all) {
            const float d = apart(o.p, p) / o.reach;
            if (o.until <= now || d > best) continue;
            best = d;
            who = o.ours ? Whose::Ours : Whose::Theirs;
        }
        return who;
    }
};

enum class Phase : uint8_t { New, Stands, Ours, Theirs };
enum class Say : uint8_t { Nothing, Moves, Rests };

// One object as our game has it.
struct Track {
    Phase phase = Phase::New;
    bool known = false;  // `home` is its place on the map; before that, where it was first seen
    float home[3] = {}, homeRot[3] = {};
    float pos[3] = {}, rot[3] = {};  // Stands: where it stands. Otherwise: where it was last seen to move
    float saidPos[3] = {}, saidRot[3] = {};
    uint64_t stillAt = 0, saidAt = 0, heardAt = 0;

    void first(const float p[3], uint64_t now) {
        std::memcpy(home, p, 12);
        std::memcpy(pos, p, 12);
        stillAt = now;
    }
    // Reading how it is turned costs a native: only when it is needed.
    bool wantsTurn(const Params& k, const float p[3], uint64_t now) const {
        if (phase == Phase::Ours) return true;
        if (phase == Phase::Stands) return apart(pos, p) >= k.nudgeM;
        return phase == Phase::New && now - stillAt >= k.homeMs;
    }
    // `ours`: our doing, asked only when it starts to move. `budget`: messages we may still send.
    template <class Ours>
    Say step(const Params& k, const float p[3], const float r[3], Ours&& ours, float& budget, uint64_t now) {
        switch (phase) {
        case Phase::New:
            if (apart(pos, p) > k.stillM) {
                std::memcpy(pos, p, 12);
                if (!known) std::memcpy(home, p, 12);
                stillAt = now;
            } else if (now - stillAt >= k.homeMs) {
                std::memcpy(rot, r, 12);
                if (!known) std::memcpy(homeRot, r, 12);
                known = true;
                phase = Phase::Stands;
            }
            return Say::Nothing;
        case Phase::Stands: {
            const float d = apart(pos, p);
            if (d < k.nudgeM || (d < k.startM && turned(rot, r) < k.tipRad)) return Say::Nothing;
            if (budget < 1.f || !ours()) {
                settle(p, now);
                return Say::Nothing;
            }
            phase = Phase::Ours;
            stillAt = now;
            return say(p, r, Say::Moves, budget, now);
        }
        case Phase::Ours:
            if (apart(pos, p) > k.stillM || turned(rot, r) > k.stillRad) {
                std::memcpy(pos, p, 12);
                std::memcpy(rot, r, 12);
                stillAt = now;
            }
            if (now - stillAt >= k.restMs) {
                phase = Phase::Stands;
                return say(p, r, Say::Rests, budget, now);  // said even with no budget left: it is the last
            }
            if (now - saidAt < k.sendMs || budget < 1.f || (apart(saidPos, p) <= k.stillM && turned(saidRot, r) <= k.stillRad))
                return Say::Nothing;
            return say(p, r, Say::Moves, budget, now);
        case Phase::Theirs:
            if (now - heardAt >= k.silentMs) settle(p, now);
            return Say::Nothing;
        }
        return Say::Nothing;
    }
    // Another game says where it is: ours follows, also when we were telling it.
    void theirs(const float h[3], uint64_t now) {
        std::memcpy(home, h, 12);
        known = true;
        phase = Phase::Theirs;
        heardAt = now;
    }
    // It stands wherever it comes to rest from now, and nobody is told.
    void settle(const float p[3], uint64_t now) {
        phase = Phase::New;
        std::memcpy(pos, p, 12);
        stillAt = now;
    }

private:
    Say say(const float p[3], const float r[3], Say what, float& budget, uint64_t now) {
        std::memcpy(pos, p, 12);
        std::memcpy(rot, r, 12);
        std::memcpy(saidPos, p, 12);
        std::memcpy(saidRot, r, 12);
        saidAt = now;
        budget -= 1.f;
        return what;
    }
};

}  // namespace moved
