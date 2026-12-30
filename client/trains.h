// The game's trains (K7), with no game: trains_test.exe checks it. The game side is trainsync.h.
//
// Each game runs its own trains, each at its own place. Now, of the players near each other, the one with the lowest id
// has theirs shown: every game tells the server where its trains are (KIND_TRAINS), the server passes them to those who
// follow that player, and a game that follows moves its own trains there: put on the track beside theirs when far off,
// then kept there by their speed. Nobody makes a train: a game that has none yet shows it once its own appears.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace trains {

constexpr uint8_t KIND_HELLO_TRAINS = 86, KIND_TRAINS = 87;  // proto/src/blob.rs
constexpr size_t kMaxTrains = 8;       // told at once
constexpr size_t kTrainBytes = 30;
constexpr uint64_t kTellMs = 250;      // ours are told this often; 1 s with none
constexpr uint64_t kForgetMs = 3000;   // not heard for this long: our trains are the game's own again
constexpr float kPutM = 30.0f;         // further along the track than this: put there
constexpr float kAsideM = 8.0f;        // or on another track
constexpr uint64_t kPutMs = 2000;      // the game takes a moment to put one down
constexpr int kPuts = 3;               // tries in a row that did not bring it there; then not for kRestMs
constexpr uint64_t kRestMs = 15000;
constexpr float kPull = 0.5f, kPullMax = 10.0f;  // m/s for each metre off, and at most
constexpr float kPutNearM = 400.0f;    // no train is put further than this from our player: the game took such away at once
constexpr float kNearM = 0.5f;         // this close to one that stands: it stands

struct Train {
    uint8_t slot = 0;       // which one, for as long as its game has it
    uint64_t model = 0;     // the first car's
    uint8_t cars = 0;
    float pos[3] = {};      // the first car's
    float heading = 0;      // radians
    float speed = 0;        // m/s the way its first car faces; under 0: backwards
};

inline std::vector<uint8_t> write(uint32_t at, const std::vector<Train>& list) {
    std::vector<uint8_t> b;
    auto put = [&](const void* p, size_t n) { b.insert(b.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
    const uint8_t n = static_cast<uint8_t>(std::min(list.size(), kMaxTrains));
    put(&at, 4), put(&n, 1);
    for (size_t i = 0; i < n; ++i) {
        const Train& t = list[i];
        put(&t.slot, 1), put(&t.model, 8), put(&t.cars, 1), put(t.pos, 12), put(&t.heading, 4), put(&t.speed, 4);
    }
    return b;
}
// What the server passes on: u16 whose, then as written. Longer data is read as far as it is known.
inline bool read(const std::vector<uint8_t>& b, uint16_t& from, uint32_t& at, std::vector<Train>& list) {
    list.clear();
    if (b.size() < 7 || b[6] > kMaxTrains || b.size() < 7 + b[6] * kTrainBytes) return false;
    std::memcpy(&from, &b[0], 2);
    std::memcpy(&at, &b[2], 4);
    for (size_t i = 0; i < b[6]; ++i) {
        const uint8_t* p = &b[7 + i * kTrainBytes];
        Train t;
        t.slot = p[0], t.cars = p[9];
        std::memcpy(&t.model, p + 1, 8);
        std::memcpy(t.pos, p + 10, 12);
        std::memcpy(&t.heading, p + 22, 4);
        std::memcpy(&t.speed, p + 26, 4);
        if (!std::isfinite(t.pos[0] + t.pos[1] + t.pos[2] + t.heading + t.speed)) return false;
        list.push_back(t);
    }
    return true;
}

// One of our game's trains. held: our player is in it or may stand on it, so it is never put anywhere.
struct Ours {
    Train t;  // slot: ours
    bool held = false;
};
struct Order {
    uint8_t slot = 0;  // which of ours
    bool put = false;
    float pos[3] = {};
    float heading = 0, speed = 0;
};

class Follower {
public:
    uint32_t puts = 0, gaveUp = 0;
    float offMax = 0;  // the furthest a train that follows was off, since it was last put (m)

    void heard(uint16_t who, uint32_t at, const std::vector<Train>& list, uint64_t now) {
        if (who != from_) pairs_.clear();
        from_ = who, at_ = at, heardAt_ = now ? now : 1;
        theirs_ = list;
    }
    bool follows(uint64_t now) const { return heardAt_ && now - heardAt_ < kForgetMs; }
    uint16_t whose() const { return from_; }
    size_t theirs() const { return theirs_.size(); }
    size_t paired() const { return pairs_.size(); }

    // Each look, while it follows. clock: the server's, as in KIND_TRAINS. me: where our player is. A train of ours with
    // none of theirs to follow gets no order: it runs on its own.
    std::vector<Order> step(uint64_t now, uint32_t clock, const float (&me)[3], const std::vector<Ours>& ours) {
        pair(ours);
        std::vector<Order> out;
        const float age = std::clamp(static_cast<float>(static_cast<int32_t>(clock - at_)) / 1000.0f, 0.0f, 2.0f);
        for (const Train& t : theirs_) {
            auto p = pairs_.find(t.slot);
            if (p == pairs_.end()) continue;
            const Ours* o = find(ours, p->second.ours);
            const float fx = -std::sin(t.heading), fy = std::cos(t.heading);
            Order r;
            r.slot = o->t.slot;
            r.heading = t.heading;
            r.pos[0] = t.pos[0] + fx * t.speed * age, r.pos[1] = t.pos[1] + fy * t.speed * age, r.pos[2] = t.pos[2];
            const float dx = r.pos[0] - o->t.pos[0], dy = r.pos[1] - o->t.pos[1], dz = r.pos[2] - o->t.pos[2];
            const float along = dx * fx + dy * fy, aside = std::hypot(dx - along * fx, dy - along * fy, dz);
            const bool turned = std::cos(o->t.heading - t.heading) < 0.0f;
            const bool lost = std::fabs(along) > kPutM || aside > kAsideM || turned;
            const bool inReach = std::hypot(r.pos[0] - me[0], r.pos[1] - me[1]) < kPutNearM;
            Pair& q = p->second;
            if (!lost) {
                q.tries = 0;
                offMax = std::max(offMax, std::hypot(along, aside));
            } else if (!o->held && inReach && now >= q.nextPut) {
                if (q.tries == kPuts) {
                    q.tries = 0;
                    q.nextPut = now + kRestMs;
                    ++gaveUp;
                } else {
                    ++q.tries, ++puts;
                    q.nextPut = now + kPutMs;
                    r.put = true;
                }
            }
            const float way = turned ? -1.0f : 1.0f;  // its first car faces the other way: so does its speed
            r.speed = t.speed;
            if (!lost && !(std::fabs(t.speed) < 0.2f && std::fabs(along) < kNearM)) r.speed += std::clamp(along * kPull, -kPullMax, kPullMax);
            else if (!lost) r.speed = 0;
            if (!r.put) r.speed *= way;
            out.push_back(r);
        }
        return out;
    }

private:
    struct Pair {
        uint8_t ours = 0;  // our slot
        int tries = 0;
        uint64_t nextPut = 0;
    };
    uint16_t from_ = 0;
    uint32_t at_ = 0;
    uint64_t heardAt_ = 0;
    std::vector<Train> theirs_;
    std::map<uint8_t, Pair> pairs_;  // theirs -> ours

    static const Ours* find(const std::vector<Ours>& v, uint8_t slot) {
        for (const Ours& o : v)
            if (o.t.slot == slot) return &o;
        return nullptr;
    }
    // Which of ours stands for each of theirs: one kept as long as both are there; a new one the most alike (the same
    // first car, then as many cars), then the nearest.
    void pair(const std::vector<Ours>& ours) {
        for (auto it = pairs_.begin(); it != pairs_.end();) {
            const bool there = std::any_of(theirs_.begin(), theirs_.end(), [&](const Train& t) { return t.slot == it->first; });
            it = there && find(ours, it->second.ours) ? std::next(it) : pairs_.erase(it);
        }
        for (int pass = 0; pass < 3; ++pass)
            for (const Train& t : theirs_) {
                if (pairs_.count(t.slot)) continue;
                const Ours* best = nullptr;
                float bestM = 0;
                for (const Ours& o : ours) {
                    if ((pass < 2 && o.t.model != t.model) || (pass < 1 && o.t.cars != t.cars)) continue;
                    if (std::any_of(pairs_.begin(), pairs_.end(), [&](const auto& p) { return p.second.ours == o.t.slot; })) continue;
                    const float d = std::hypot(o.t.pos[0] - t.pos[0], o.t.pos[1] - t.pos[1]);
                    if (!best || d < bestM) best = &o, bestM = d;
                }
                if (best) pairs_[t.slot] = Pair{best->t.slot};
            }
    }
};

}  // namespace trains
