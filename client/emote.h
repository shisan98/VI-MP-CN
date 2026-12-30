// An animation a resource plays on its player (L9), with no game: emote_test.exe checks it. The game side is emotesync.h.
//
// TaskPlayAnim worked on peds a resource made, never on the player, and the others saw nothing. Now it plays on our own ped
// too and says so: NODE_EMOTE (32, on a player, about itself: u32 dictionary, u32 clip, u32 when it began on the server's
// clock, u32 how long in ms, 0 until stopped, u8 flags, u8 blend in, u8 blend out in hundredths of a second, u32 how long the
// clip runs once in ms, 0 not known yet; empty: none). A client older than the flags sends 16 bytes and reads the first 16.
// The others' copies load the dictionary and play the same clip, from where its player has it once its length is known, for
// the time that is left. The server passes it on as any node.
#pragma once
#include <cstdint>
#include <cstring>
#include <iterator>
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
constexpr uint64_t kOutMs = 300;         // a copy whose animation is over is left to ease out of it this long
constexpr uint64_t kMeasureMs[] = {400, 6000, 60000};  // our clip's length is told after this long, each time finer
constexpr uint8_t kLoop = 1, kHold = 2, kUpper = 16;   // as scriptpeds.h's

struct Clip {
    uint32_t dict = 0, clip = 0;
    uint32_t at = 0;  // the server's clock when it began
    uint32_t ms = 0;  // 0: until stopped
    uint8_t flags = kLoop, in = 25, out = 25;  // an older client's lasts as long as its player's: repeated
    uint32_t len = 0;                          // one run of the clip, ms; 0: not known
    bool any() const { return dict && clip; }
    bool upper() const { return (flags & kUpper) != 0; }
    bool ends() const { return !(flags & (kLoop | kHold)); }  // by itself, after one run
    // The same animation, begun at the same time (its length may have become known).
    bool same(const Clip& o) const {
        return dict == o.dict && clip == o.clip && at == o.at && ms == o.ms && flags == o.flags && in == o.in && out == o.out;
    }
    bool operator==(const Clip& o) const { return same(o) && len == o.len; }
    bool operator!=(const Clip& o) const { return !(*this == o); }
};

inline std::vector<uint8_t> write(const Clip& c) {
    if (!c.any()) return {};
    std::vector<uint8_t> d(23);
    const uint32_t v[4] = {c.dict, c.clip, c.at, c.ms};
    std::memcpy(d.data(), v, 16);
    d[16] = c.flags, d[17] = c.in, d[18] = c.out;
    std::memcpy(d.data() + 19, &c.len, 4);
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
    if (d.size() >= 23) {
        c.flags = d[16], c.in = d[17], c.out = d[18];
        std::memcpy(&c.len, d.data() + 19, 4);
    }
    return c.any();
}

// Ours: when the one we started is over.
struct Mine {
    Clip now;
    uint64_t since = 0, seenAt = 0;
    void start(const Clip& c, uint64_t t) { now = c, since = t, seenAt = 0, from = -1, told = 0; }
    // Where in the clip our ped is (0 to 1), at each look while it plays: how long one run takes.
    void phase(float p, uint64_t t) {
        if (!now.any() || told >= std::size(kMeasureMs) || !(p >= 0 && p <= 1)) return;
        if (from < 0) {
            from = last = p, fromAt = t, runs = 0;
            return;
        }
        if (p < last) ++runs;
        last = p;
        const float gone = static_cast<float>(runs) + p - from;
        if (t - fromAt < kMeasureMs[told] || gone < 0.02f || p >= 0.999f) return;
        ++told;
        now.len = static_cast<uint32_t>(static_cast<float>(t - fromAt) / gone + 0.5f);
    }
    // `plays`: the game says our ped plays it. `able`: alive, on foot, not knocked down.
    void look(bool plays, bool able, uint64_t t) {
        if (!now.any()) return;
        if (plays) seenAt = t ? t : 1;
        const bool over = seenAt ? t - seenAt >= kGoneMs : t - since >= kStartMs;
        if (!able || over) now = Clip{};
    }

private:
    float from = -1, last = 0;
    uint64_t fromAt = 0;
    int runs = 0;
    size_t told = 0;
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
    float from = 0;        // for Play: where in the clip to begin, 0 to 1
    Clip played;

    void heard(const Clip& c) {
        if (c.same(want)) {
            if (played.same(c)) played.len = c.len;
            want.len = c.len;
            return;
        }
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
        const uint32_t lasts = want.ends() && want.len && (!want.ms || want.len < want.ms) ? want.len : want.ms;
        const bool timeUp = want.any() && lasts && !early && age + kShortMs >= lasts;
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
            // One that ends by itself, its length not known: it has ended.
            if (timeUp || again >= kAgain || (want.ends() && !want.len)) {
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
        const uint32_t gone = early ? 0 : age;
        left = want.ms ? static_cast<int>(want.ms - gone) : -1;
        from = !want.len ? 0.0f : want.flags & kLoop ? static_cast<float>(gone % want.len) / want.len :
               gone >= want.len ? 0.999f : static_cast<float>(gone) / want.len;
        return Do::Play;
    }
};

}  // namespace emote
