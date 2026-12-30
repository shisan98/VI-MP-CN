// Particle effects a resource starts for everyone (W3), with no game: effects_test.exe checks it. The game side is
// effectsync.h.
//
// One that plays once is EVENT_EFFECT (12), on a player from its owner, at the moment it starts. The looped ones a player's
// scripts have going are NODE_EFFECTS (35), on that player: for each, u8 its number and the effect, so who comes near in
// the middle of one sees it too, and it ends with its script's or with its player. An effect is 41 bytes: u32 the asset,
// u32 the effect's name (hashes), u16 what it is on (a net id, 0: a place in the world), i16 the bone (-1: none), f32 x3
// where (or the offset), f32 x3 the turn in radians, f32 the scale, u8 the axes turned over.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace effects {

constexpr uint8_t NODE_EFFECTS = 35;
constexpr uint8_t EVENT_EFFECT = 12;
constexpr size_t kSize = 41;
constexpr size_t kMax = 8;             // looped ones a player shows the others at once
constexpr float kMaxScale = 100.0f;
constexpr uint64_t kLookMs = 100;      // ours are looked at this often
constexpr uint64_t kLoadMs = 8000;     // an asset gets this long to load for one of theirs
constexpr uint64_t kLateMs = 2000;     // one that plays once is not worth showing later than this
constexpr size_t kWaiting = 32;        // ... and no more of them than this wait for their asset
constexpr uint64_t kAgainMs = 1000;    // one the game dropped is started again after this
constexpr uint64_t kLivedMs = 5000;    // one that lasted this long was a good start: its tries begin again
constexpr int kTries = 3;
constexpr double kRate = 20, kBurst = 40;  // the ones that play once: told to the others this often a second, as the server takes them

struct Effect {
    uint32_t asset = 0, name = 0;
    uint16_t on = 0;
    int16_t bone = -1;
    float at[3] = {}, turn[3] = {}, scale = 1;
    uint8_t axes = 0;
    bool operator==(const Effect& o) const {
        return asset == o.asset && name == o.name && on == o.on && bone == o.bone && !std::memcmp(at, o.at, sizeof at) &&
               !std::memcmp(turn, o.turn, sizeof turn) && scale == o.scale && axes == o.axes;
    }
    // Something the game can be asked for.
    bool ok() const {
        const auto within = [](float v, float most) { return std::isfinite(v) && std::fabs(v) <= most; };
        for (int i = 0; i < 3; ++i)
            if (!within(at[i], on ? 1000.0f : 100000.0f) || !within(turn[i], 1000.0f)) return false;
        return asset && name && bone >= -1 && within(scale, kMaxScale) && scale > 0;
    }
};

inline void write(std::vector<uint8_t>& out, const Effect& e) {
    const size_t n = out.size();
    out.resize(n + kSize);
    uint8_t* p = out.data() + n;
    std::memcpy(p, &e.asset, 4), std::memcpy(p + 4, &e.name, 4);
    std::memcpy(p + 8, &e.on, 2), std::memcpy(p + 10, &e.bone, 2);
    std::memcpy(p + 12, e.at, 12), std::memcpy(p + 24, e.turn, 12), std::memcpy(p + 36, &e.scale, 4);
    p[40] = e.axes;
}
inline bool read(const uint8_t* p, size_t n, Effect& e) {
    if (n < kSize) return false;
    std::memcpy(&e.asset, p, 4), std::memcpy(&e.name, p + 4, 4);
    std::memcpy(&e.on, p + 8, 2), std::memcpy(&e.bone, p + 10, 2);
    std::memcpy(e.at, p + 12, 12), std::memcpy(e.turn, p + 24, 12), std::memcpy(&e.scale, p + 36, 4);
    e.axes = p[40] & 7;
    return e.ok();
}

// A looped effect and its number: the same effect started again has another.
struct Looped {
    uint8_t number = 0;
    Effect e;
    bool operator==(const Looped& o) const { return number == o.number && e == o.e; }
};
inline std::vector<uint8_t> writeAll(const std::vector<Looped>& all) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < all.size() && i < kMax; ++i) {
        out.push_back(all[i].number);
        write(out, all[i].e);
    }
    return out;
}
// One that makes no sense is left out, the others stand.
inline std::vector<Looped> readAll(const std::vector<uint8_t>& d) {
    std::vector<Looped> all;
    for (size_t at = 0; at + 1 + kSize <= d.size() && all.size() < kMax; at += 1 + kSize) {
        Looped l;
        l.number = d[at];
        if (read(d.data() + at + 1, kSize, l.e)) all.push_back(l);
    }
    return all;
}

// How many a second, with a burst.
struct Allowance {
    double left = kBurst;
    uint64_t at = 0;
    bool take(uint64_t now) {
        if (at && now > at) left = std::min(kBurst, left + static_cast<double>(now - at) * kRate / 1000.0);
        at = now ? now : 1;
        if (left < 1) return false;
        left -= 1;
        return true;
    }
};

// Ask: for its asset. Start: it is to begin (tell `started`). Stop: end it (it has no handle any more).
enum class Do { None, Ask, Start, Stop };
struct In {
    bool here = false;    // what it is on is in this game (a place always is)
    bool same = false;    // ... and is what it was started on
    bool loaded = false;  // its asset
    bool alive = false;   // the game still has it going
};

// One of another player's looped effects, here.
struct Copy {
    Looped want;
    int handle = 0;
    Do step(const In& in, uint64_t now) {
        if (handle) {
            if (!in.here || !in.same) {
                tries = 0, nextAt = 0;
                return Do::Stop;
            }
            if (in.alive) return Do::None;
            handle = 0;
            if (now - since >= kLivedMs) tries = 0;
            nextAt = now + kAgainMs;
            return Do::None;
        }
        if (!in.here || tries >= kTries || now < nextAt) return Do::None;
        if (in.loaded) return Do::Start;
        if (!asked) {
            asked = true;
            askedAt = now;
            return Do::Ask;
        }
        if (now - askedAt >= kLoadMs) tries = kTries;  // this game has no such asset
        return Do::None;
    }
    void started(int h, uint64_t now) {
        handle = h;
        since = now;
        ++tries;
        if (!h) nextAt = now + kAgainMs;
    }

private:
    uint64_t since = 0, nextAt = 0, askedAt = 0;
    int tries = 0;
    bool asked = false;
};

// What a player says now: the ones it still has stay as they are; the handles of the others, to end.
inline std::vector<int> heard(std::vector<Copy>& have, const std::vector<Looped>& says) {
    std::vector<Copy> now;
    for (const Looped& l : says) {
        const auto same = std::find_if(have.begin(), have.end(), [&](const Copy& c) { return c.want == l; });
        if (same == have.end()) {
            Copy c;
            c.want = l;
            now.push_back(c);
        } else {
            now.push_back(*same);
            have.erase(same);
        }
    }
    std::vector<int> over;
    for (const Copy& c : have)
        if (c.handle) over.push_back(c.handle);
    have = std::move(now);
    return over;
}

}  // namespace effects
