// An animation a resource plays on its player (L9), with no game: emote_test.exe checks it. The game side is emotesync.h.
//
// TaskPlayAnim worked on peds a resource made, never on the player, and the others saw nothing. Now it plays on our own ped
// too and says so: NODE_EMOTE (32, on a player, about itself: u32 dictionary, u32 clip, u32 when it began on the server's
// clock, u32 how long in ms, 0 until stopped; empty: none). The others' copies load the dictionary and play the same clip
// from its beginning, for the time that is left (where in its parameters a clip's start goes is not known). The server passes it on as any node; an older client ignores it.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace emote {

constexpr uint8_t NODE_EMOTE = 32;
constexpr uint64_t kLookMs = 100;        // our own animation is looked at this often
constexpr uint64_t kStartMs = 1500;      // one the game has not begun by then never will
constexpr uint64_t kGoneMs = 300;        // ... and one not playing for this long is over (another clip blends in between)
constexpr uint64_t kLoadMs = 8000;       // a dictionary gets this long to load for a copy
constexpr uint64_t kCopyLookMs = 500;    // a copy's animation is looked at this often
constexpr int kAgain = 3;                // a copy that dropped it is given it again this many times
constexpr uint32_t kShortMs = 250;       // less than this left: not worth starting

struct Clip {
    uint32_t dict = 0, clip = 0;
    uint32_t at = 0;  // the server's clock when it began
    uint32_t ms = 0;  // 0: until stopped
    bool any() const { return dict && clip; }
    bool operator==(const Clip& o) const { return dict == o.dict && clip == o.clip && at == o.at && ms == o.ms; }
    bool operator!=(const Clip& o) const { return !(*this == o); }
};

inline std::vector<uint8_t> write(const Clip& c) {
    if (!c.any()) return {};
    std::vector<uint8_t> d(16);
    const uint32_t v[4] = {c.dict, c.clip, c.at, c.ms};
    std::memcpy(d.data(), v, 16);
    return d;
}
// false: not one (nothing changes). Empty: none.
inline bool read(const std::vector<uint8_t>& d, Clip& c) {
    c = Clip{};
    if (d.empty()) return true;
    if (d.size() < 16) return false;
    uint32_t v[4];
    std::memcpy(v, d.data(), 16);
    c.dict = v[0], c.clip = v[1], c.at = v[2], c.ms = v[3];
    return c.any();
}

// Ours: when the one we started is over.
struct Mine {
    Clip now;
    uint64_t since = 0, seenAt = 0;
    void start(const Clip& c, uint64_t t) { now = c, since = t, seenAt = 0; }
    // `plays`: the game says our ped plays it. `able`: alive, on foot, not knocked down.
    void look(bool plays, bool able, uint64_t t) {
        if (!now.any()) return;
        if (plays) seenAt = t ? t : 1;
        const bool over = seenAt ? t - seenAt >= kGoneMs : t - since >= kStartMs;
        if (!able || over) now = Clip{};
    }
};

// What the game and the network say of a player's copy.
struct In {
    uint64_t ped = 0;      // the copy's body: another one starts over
    uint32_t server = 0;   // the server's clock
    bool mayStart = false, mayGoOn = false;  // it stands (starts) / has not moved off, fallen, got in a car (goes on)
    bool exists = false;   // the game has such a dictionary: no other is ever asked for
    bool loaded = false, plays = false;
};

// Stop: end it on the copy. Over: it ended by itself.
enum class Do { None, Ask, Play, Stop, Over, GiveUp };

struct Theirs {
    Clip want;
    bool on = false;       // the copy plays it, or was told to
    int left = 0;          // for Play: ms to play, -1 until stopped
    Clip played;

    void heard(const Clip& c) {
        if (c == want) return;
        want = c;
        asked = done = false;
        again = 0;
    }
    // Whether the game has to be asked anything about it this frame.
    bool due(uint64_t now) const { return on ? (want != played || now - lookedAt >= kCopyLookMs) : want.any() && !done; }

    Do step(const In& in, uint64_t now) {
        if (in.ped != ped) {
            ped = in.ped;
            on = asked = false;
            again = 0;
        }
        const uint32_t age = in.server - want.at;
        const bool early = age > 0x80000000u;  // the clocks are a little apart
        const bool timeUp = want.any() && want.ms && !early && age + kShortMs >= want.ms;
        if (on) {
            if (want != played || !in.mayGoOn) {
                on = asked = false;
                return Do::Stop;
            }
            if (now - lookedAt < kCopyLookMs) return Do::None;
            lookedAt = now;
            if (in.plays) {
                again = 0;
                return Do::None;
            }
            if (timeUp || again >= kAgain) {
                on = false;
                done = true;
                return Do::Over;
            }
            ++again;
            return play(age, early, now);
        }
        if (!want.any() || done) return Do::None;
        if (timeUp || !in.exists) {
            done = true;
            return in.exists ? Do::None : Do::GiveUp;
        }
        if (!in.mayStart) return Do::None;
        if (!asked) {
            asked = true;
            askedAt = now;
            return Do::Ask;
        }
        if (in.loaded) return play(age, early, now);
        if (now - askedAt < kLoadMs) return Do::None;
        done = true;
        return Do::GiveUp;
    }

private:
    uint64_t ped = 0, askedAt = 0, lookedAt = 0;
    bool asked = false, done = false;
    int again = 0;
    Do play(uint32_t age, bool early, uint64_t now) {
        on = true;
        played = want;
        lookedAt = now;
        left = want.ms ? static_cast<int>(want.ms - (early ? 0 : age)) : -1;
        return Do::Play;
    }
};

}  // namespace emote
